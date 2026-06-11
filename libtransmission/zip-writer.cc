// This file Copyright (C) 2026 Mnemosyne LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosyne LLC.
// License text can be found in the licenses/ folder.

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <utility>

#include <libdeflate.h>

#include "libtransmission/zip-writer.h"

namespace tr::zip
{

namespace
{

constexpr std::uint32_t SigLocalFileHeader = 0x04034b50U;
constexpr std::uint32_t SigDataDescriptor = 0x08074b50U;
constexpr std::uint32_t SigCentralDirHeader = 0x02014b50U;
constexpr std::uint32_t SigEocd = 0x06054b50U;
constexpr std::uint32_t SigZip64EocdRecord = 0x06064b50U;
constexpr std::uint32_t SigZip64EocdLocator = 0x07064b50U;

constexpr std::uint16_t VersionStandardStore = 20U; // 2.0 — STORE compression
constexpr std::uint16_t VersionZip64 = 45U; // 4.5 — ZIP64

constexpr std::uint16_t GpFlagDataDescriptor = 0x0008U; // bit 3
constexpr std::uint16_t GpFlagUtf8 = 0x0800U; // bit 11

constexpr std::uint16_t CompressionStore = 0U;

constexpr std::uint32_t Max32 = 0xFFFFFFFFU;
constexpr std::uint16_t Zip64ExtraId = 0x0001U;

void put_u16(std::byte* out, std::uint16_t v) noexcept
{
    out[0] = static_cast<std::byte>(v & 0xFFU);
    out[1] = static_cast<std::byte>((v >> 8) & 0xFFU);
}

void put_u32(std::byte* out, std::uint32_t v) noexcept
{
    out[0] = static_cast<std::byte>(v & 0xFFU);
    out[1] = static_cast<std::byte>((v >> 8) & 0xFFU);
    out[2] = static_cast<std::byte>((v >> 16) & 0xFFU);
    out[3] = static_cast<std::byte>((v >> 24) & 0xFFU);
}

void put_u64(std::byte* out, std::uint64_t v) noexcept
{
    for (auto i = 0; i < 8; ++i)
    {
        out[i] = static_cast<std::byte>((v >> (i * 8)) & 0xFFU);
    }
}

// DOS time/date — we don't track per-file mtime in the daemon, so emit
// a fixed sentinel that means "1980-01-01 00:00:00".
constexpr std::uint16_t DosTime = 0U;
constexpr std::uint16_t DosDate = 0x0021U; // 1980-01-01

} // namespace

void StreamingStoreWriter::emit(void const* data, std::size_t len)
{
    if (len == 0U)
    {
        return;
    }
    sink_(static_cast<std::byte const*>(data), len);
    bytes_written_ += len;
}

void StreamingStoreWriter::open_entry(std::string_view archive_path, std::uint64_t uncompressed_size)
{
    assert(!entry_open_);
    assert(!finalized_);

    current_ = Entry{};
    current_.archive_path.assign(archive_path);
    current_.uncompressed_size = uncompressed_size;
    current_.local_header_offset = bytes_written_;
    current_.needs_zip64 = uncompressed_size > Max32 || bytes_written_ > Max32;
    current_crc_ = 0U;
    current_written_ = 0U;
    entry_open_ = true;

    // Local File Header
    auto const name_len = static_cast<std::uint16_t>(std::size(current_.archive_path));
    auto const zip64_extra_len = current_.needs_zip64 ? std::uint16_t{ 2U + 2U + 8U + 8U } : std::uint16_t{ 0U };
    auto const version_needed = current_.needs_zip64 ? VersionZip64 : VersionStandardStore;
    auto const gp_flag = static_cast<std::uint16_t>(GpFlagDataDescriptor | GpFlagUtf8);
    auto const size_field = current_.needs_zip64 ? Max32 : static_cast<std::uint32_t>(uncompressed_size);

    auto lfh = std::array<std::byte, 30>{};
    put_u32(&lfh[0], SigLocalFileHeader);
    put_u16(&lfh[4], version_needed);
    put_u16(&lfh[6], gp_flag);
    put_u16(&lfh[8], CompressionStore);
    put_u16(&lfh[10], DosTime);
    put_u16(&lfh[12], DosDate);
    put_u32(&lfh[14], 0U); // crc, unknown — supplied via data descriptor
    put_u32(&lfh[18], 0U); // compressed size, unknown
    put_u32(&lfh[22], 0U); // uncompressed size, unknown
    put_u16(&lfh[26], name_len);
    put_u16(&lfh[28], zip64_extra_len);
    emit(std::data(lfh), std::size(lfh));
    emit(std::data(current_.archive_path), name_len);
    if (current_.needs_zip64)
    {
        // ZIP64 extra field, with placeholder 0 sizes — the real values
        // ride in the trailing data descriptor.
        auto extra = std::array<std::byte, 20>{};
        put_u16(&extra[0], Zip64ExtraId);
        put_u16(&extra[2], std::uint16_t{ 16U });
        put_u64(&extra[4], 0U);
        put_u64(&extra[12], 0U);
        emit(std::data(extra), std::size(extra));
    }
}

void StreamingStoreWriter::write_data(void const* data, std::size_t len)
{
    assert(entry_open_);
    if (len == 0U)
    {
        return;
    }
    current_crc_ = libdeflate_crc32(current_crc_, data, len);
    emit(data, len);
    current_written_ += len;
}

void StreamingStoreWriter::close_entry()
{
    assert(entry_open_);
    assert(current_written_ == current_.uncompressed_size);

    current_.crc = current_crc_;

    if (current_.needs_zip64)
    {
        // ZIP64 data descriptor: sig + crc(4) + compressed(8) + uncompressed(8) = 24 bytes
        auto dd = std::array<std::byte, 24>{};
        put_u32(&dd[0], SigDataDescriptor);
        put_u32(&dd[4], current_.crc);
        put_u64(&dd[8], current_.uncompressed_size);
        put_u64(&dd[16], current_.uncompressed_size);
        emit(std::data(dd), std::size(dd));
    }
    else
    {
        // Classic data descriptor: sig + crc(4) + compressed(4) + uncompressed(4) = 16 bytes
        auto dd = std::array<std::byte, 16>{};
        put_u32(&dd[0], SigDataDescriptor);
        put_u32(&dd[4], current_.crc);
        put_u32(&dd[8], static_cast<std::uint32_t>(current_.uncompressed_size));
        put_u32(&dd[12], static_cast<std::uint32_t>(current_.uncompressed_size));
        emit(std::data(dd), std::size(dd));
    }

    entries_.push_back(std::move(current_));
    current_ = Entry{};
    entry_open_ = false;
}

void StreamingStoreWriter::finalize()
{
    assert(!entry_open_);
    assert(!finalized_);
    finalized_ = true;

    auto const cd_start = bytes_written_;

    for (auto const& e : entries_)
    {
        auto const name_len = static_cast<std::uint16_t>(std::size(e.archive_path));

        // Central directory extra: ZIP64 holds (uncompressed, compressed, offset) — emit only
        // those that don't fit in 32 bits, in that fixed order.
        auto const size_needs_zip64 = e.uncompressed_size > Max32;
        auto const offset_needs_zip64 = e.local_header_offset > Max32;
        auto const cd_needs_zip64 = size_needs_zip64 || offset_needs_zip64;
        std::uint16_t extra_payload_len = 0U;
        if (cd_needs_zip64)
        {
            if (size_needs_zip64)
            {
                extra_payload_len += 16U; // uncompressed(8) + compressed(8)
            }
            if (offset_needs_zip64)
            {
                extra_payload_len += 8U; // local header offset(8)
            }
        }
        auto const extra_len = cd_needs_zip64 ? std::uint16_t{ static_cast<std::uint16_t>(4U + extra_payload_len) } :
                                                std::uint16_t{ 0U };

        auto const size_field = size_needs_zip64 ? Max32 : static_cast<std::uint32_t>(e.uncompressed_size);
        auto const offset_field = offset_needs_zip64 ? Max32 : static_cast<std::uint32_t>(e.local_header_offset);
        auto const version_needed = e.needs_zip64 ? VersionZip64 : VersionStandardStore;
        auto const gp_flag = static_cast<std::uint16_t>(GpFlagDataDescriptor | GpFlagUtf8);

        auto cdh = std::array<std::byte, 46>{};
        put_u32(&cdh[0], SigCentralDirHeader);
        put_u16(&cdh[4], VersionStandardStore); // version made by — 2.0 / MS-DOS
        put_u16(&cdh[6], version_needed);
        put_u16(&cdh[8], gp_flag);
        put_u16(&cdh[10], CompressionStore);
        put_u16(&cdh[12], DosTime);
        put_u16(&cdh[14], DosDate);
        put_u32(&cdh[16], e.crc);
        put_u32(&cdh[20], size_field); // compressed (== uncompressed for STORE)
        put_u32(&cdh[24], size_field);
        put_u16(&cdh[28], name_len);
        put_u16(&cdh[30], extra_len);
        put_u16(&cdh[32], 0U); // file comment length
        put_u16(&cdh[34], 0U); // disk number start
        put_u16(&cdh[36], 0U); // internal file attributes
        put_u32(&cdh[38], 0U); // external file attributes
        put_u32(&cdh[42], offset_field);
        emit(std::data(cdh), std::size(cdh));
        emit(std::data(e.archive_path), name_len);
        if (cd_needs_zip64)
        {
            auto header = std::array<std::byte, 4>{};
            put_u16(&header[0], Zip64ExtraId);
            put_u16(&header[2], extra_payload_len);
            emit(std::data(header), std::size(header));
            if (size_needs_zip64)
            {
                auto sizes = std::array<std::byte, 16>{};
                put_u64(&sizes[0], e.uncompressed_size);
                put_u64(&sizes[8], e.uncompressed_size);
                emit(std::data(sizes), std::size(sizes));
            }
            if (offset_needs_zip64)
            {
                auto offset = std::array<std::byte, 8>{};
                put_u64(&offset[0], e.local_header_offset);
                emit(std::data(offset), std::size(offset));
            }
        }
    }

    auto const cd_end = bytes_written_;
    auto const cd_size = cd_end - cd_start;
    auto const entry_count = entries_.size();

    // Emit ZIP64 records when any field would overflow.
    auto const archive_needs_zip64 = entry_count > 0xFFFFU || cd_size > Max32 || cd_start > Max32;
    if (archive_needs_zip64)
    {
        auto z64_eocd = std::array<std::byte, 56>{};
        put_u32(&z64_eocd[0], SigZip64EocdRecord);
        put_u64(&z64_eocd[4], std::uint64_t{ 44U }); // size of this record minus 12
        put_u16(&z64_eocd[12], VersionStandardStore);
        put_u16(&z64_eocd[14], VersionZip64);
        put_u32(&z64_eocd[16], 0U); // this disk number
        put_u32(&z64_eocd[20], 0U); // disk with start of CD
        put_u64(&z64_eocd[24], static_cast<std::uint64_t>(entry_count));
        put_u64(&z64_eocd[32], static_cast<std::uint64_t>(entry_count));
        put_u64(&z64_eocd[40], cd_size);
        put_u64(&z64_eocd[48], cd_start);
        emit(std::data(z64_eocd), std::size(z64_eocd));

        auto z64_locator = std::array<std::byte, 20>{};
        put_u32(&z64_locator[0], SigZip64EocdLocator);
        put_u32(&z64_locator[4], 0U);
        put_u64(&z64_locator[8], cd_end);
        put_u32(&z64_locator[16], 1U);
        emit(std::data(z64_locator), std::size(z64_locator));
    }

    auto const eocd_entry_count = entry_count > 0xFFFFU ? std::uint16_t{ 0xFFFFU } : static_cast<std::uint16_t>(entry_count);
    auto const eocd_cd_size = cd_size > Max32 ? Max32 : static_cast<std::uint32_t>(cd_size);
    auto const eocd_cd_offset = cd_start > Max32 ? Max32 : static_cast<std::uint32_t>(cd_start);

    auto eocd = std::array<std::byte, 22>{};
    put_u32(&eocd[0], SigEocd);
    put_u16(&eocd[4], 0U); // this disk number
    put_u16(&eocd[6], 0U); // disk with start of CD
    put_u16(&eocd[8], eocd_entry_count);
    put_u16(&eocd[10], eocd_entry_count);
    put_u32(&eocd[12], eocd_cd_size);
    put_u32(&eocd[16], eocd_cd_offset);
    put_u16(&eocd[20], 0U); // comment length
    emit(std::data(eocd), std::size(eocd));
}

} // namespace tr::zip
