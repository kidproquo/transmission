// This file Copyright (C) 2026 Mnemosyne LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosyne LLC.
// License text can be found in the licenses/ folder.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <libtransmission/zip-writer.h>

using namespace std::literals;

namespace tr::test
{

namespace
{

class Buffer
{
public:
    void operator()(std::byte const* data, std::size_t len)
    {
        bytes_.insert(std::end(bytes_), data, data + len);
    }

    [[nodiscard]] std::string_view view() const
    {
        return { reinterpret_cast<char const*>(std::data(bytes_)), std::size(bytes_) };
    }

    [[nodiscard]] std::size_t size() const
    {
        return std::size(bytes_);
    }

    [[nodiscard]] std::uint16_t u16_at(std::size_t off) const
    {
        return static_cast<std::uint16_t>(static_cast<std::uint8_t>(bytes_[off])) |
            (static_cast<std::uint16_t>(static_cast<std::uint8_t>(bytes_[off + 1U])) << 8);
    }

    [[nodiscard]] std::uint32_t u32_at(std::size_t off) const
    {
        std::uint32_t v = 0;
        for (auto i = 0U; i < 4U; ++i)
        {
            v |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes_[off + i])) << (i * 8);
        }
        return v;
    }

private:
    std::vector<std::byte> bytes_;
};

constexpr std::uint32_t SigLfh = 0x04034b50U;
constexpr std::uint32_t SigCdh = 0x02014b50U;
constexpr std::uint32_t SigEocd = 0x06054b50U;
constexpr std::uint32_t SigDd = 0x08074b50U;

} // namespace

TEST(ZipWriter, EmptyArchiveProducesOnlyEocd)
{
    auto buf = Buffer{};
    {
        auto w = tr::zip::StreamingStoreWriter{ std::ref(buf) };
        w.finalize();
    }
    // 22-byte EOCD record, nothing else.
    ASSERT_EQ(22U, buf.size());
    EXPECT_EQ(SigEocd, buf.u32_at(0U));
    EXPECT_EQ(0U, buf.u16_at(8U)); // total entries
    EXPECT_EQ(0U, buf.u32_at(12U)); // cd size
    EXPECT_EQ(0U, buf.u32_at(16U)); // cd offset
}

TEST(ZipWriter, SingleEntryWritesLfhDataDdAndCd)
{
    auto buf = Buffer{};
    auto const payload = "hello world"sv;
    {
        auto w = tr::zip::StreamingStoreWriter{ std::ref(buf) };
        w.open_entry("dir/hello.txt"sv, std::size(payload));
        w.write_data(std::data(payload), std::size(payload));
        w.close_entry();
        w.finalize();
    }

    EXPECT_EQ(SigLfh, buf.u32_at(0U));
    // Name length 13, no ZIP64 extra
    EXPECT_EQ(13U, buf.u16_at(26U));
    EXPECT_EQ(0U, buf.u16_at(28U));

    // Payload sits right after the 30-byte LFH + 13-byte name.
    auto const payload_off = std::size_t{ 30U + 13U };
    EXPECT_EQ(payload, buf.view().substr(payload_off, std::size(payload)));

    // Data descriptor immediately after payload.
    auto const dd_off = payload_off + std::size(payload);
    EXPECT_EQ(SigDd, buf.u32_at(dd_off));
    EXPECT_EQ(static_cast<std::uint32_t>(std::size(payload)), buf.u32_at(dd_off + 8U));
    EXPECT_EQ(static_cast<std::uint32_t>(std::size(payload)), buf.u32_at(dd_off + 12U));

    // Central directory header.
    auto const cdh_off = dd_off + 16U;
    EXPECT_EQ(SigCdh, buf.u32_at(cdh_off));
    EXPECT_EQ(0U, buf.u32_at(cdh_off + 42U)); // local header offset

    // EOCD at the end.
    auto const eocd_off = buf.size() - 22U;
    EXPECT_EQ(SigEocd, buf.u32_at(eocd_off));
    EXPECT_EQ(1U, buf.u16_at(eocd_off + 8U)); // total entries
}

TEST(ZipWriter, MultipleEntriesShareEocd)
{
    auto buf = Buffer{};
    auto const a = "alpha"sv;
    auto const b = "bravo!"sv;
    {
        auto w = tr::zip::StreamingStoreWriter{ std::ref(buf) };
        w.open_entry("a.txt"sv, std::size(a));
        w.write_data(std::data(a), std::size(a));
        w.close_entry();
        w.open_entry("sub/b.txt"sv, std::size(b));
        w.write_data(std::data(b), std::size(b));
        w.close_entry();
        w.finalize();
    }

    auto const eocd_off = buf.size() - 22U;
    EXPECT_EQ(SigEocd, buf.u32_at(eocd_off));
    EXPECT_EQ(2U, buf.u16_at(eocd_off + 8U));
}

TEST(ZipWriter, EmptyEntryEmitsValidDataDescriptor)
{
    auto buf = Buffer{};
    {
        auto w = tr::zip::StreamingStoreWriter{ std::ref(buf) };
        w.open_entry("empty.bin"sv, 0U);
        w.close_entry();
        w.finalize();
    }
    auto const lfh_name_len = buf.u16_at(26U);
    EXPECT_EQ(9U, lfh_name_len);
    auto const dd_off = std::size_t{ 30U + 9U };
    EXPECT_EQ(SigDd, buf.u32_at(dd_off));
    EXPECT_EQ(0U, buf.u32_at(dd_off + 8U));
    EXPECT_EQ(0U, buf.u32_at(dd_off + 12U));
}

TEST(ZipWriter, IdenticalPayloadsHaveIdenticalCrc)
{
    auto buf_a = Buffer{};
    auto buf_b = Buffer{};
    auto const payload = "deterministic crc check"sv;
    {
        auto w = tr::zip::StreamingStoreWriter{ std::ref(buf_a) };
        w.open_entry("x"sv, std::size(payload));
        w.write_data(std::data(payload), std::size(payload));
        w.close_entry();
        w.finalize();
    }
    {
        auto w = tr::zip::StreamingStoreWriter{ std::ref(buf_b) };
        w.open_entry("x"sv, std::size(payload));
        // Stream in two chunks to verify CRC32 accumulates correctly.
        w.write_data(std::data(payload), 5U);
        w.write_data(std::data(payload) + 5U, std::size(payload) - 5U);
        w.close_entry();
        w.finalize();
    }
    // Whole archives must be byte-identical: same headers, same CRC, same payload.
    EXPECT_EQ(buf_a.view(), buf_b.view());
}

TEST(ZipWriter, ChunkedSinkSeesAllBytesInOrder)
{
    auto chunks = std::vector<std::string>{};
    auto sink = [&](std::byte const* data, std::size_t len)
    {
        chunks.emplace_back(reinterpret_cast<char const*>(data), len);
    };
    auto const payload = "abcdefghij"sv;
    {
        auto w = tr::zip::StreamingStoreWriter{ sink };
        w.open_entry("a"sv, std::size(payload));
        for (auto const ch : payload)
        {
            w.write_data(&ch, 1U);
        }
        w.close_entry();
        w.finalize();
    }
    auto joined = std::string{};
    for (auto const& c : chunks)
    {
        joined += c;
    }
    // Locate payload region: after the 30-byte LFH + 1-byte name.
    EXPECT_EQ(payload, std::string_view{ joined }.substr(31U, std::size(payload)));
}

TEST(ZipWriter, BytesWrittenMatchesSinkSize)
{
    auto buf = Buffer{};
    auto w = tr::zip::StreamingStoreWriter{ std::ref(buf) };
    w.open_entry("a"sv, 4U);
    w.write_data("data", 4U);
    w.close_entry();
    w.finalize();
    EXPECT_EQ(buf.size(), w.bytes_written());
}

} // namespace tr::test
