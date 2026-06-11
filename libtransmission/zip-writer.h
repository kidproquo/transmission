// This file Copyright (C) 2026 Mnemosyne LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosyne LLC.
// License text can be found in the licenses/ folder.

#pragma once

#ifndef __TRANSMISSION__
#error only libtransmission should #include this header.
#endif

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace tr::zip
{

// Streaming ZIP writer using compression method 0 (STORE). Output bytes
// are passed to a Sink callback as they are produced — the caller is
// responsible for draining them (e.g. into an HTTP chunked response).
//
// ZIP64 fields are emitted automatically when an entry's size or
// archive offset would not fit in 32 bits, so archives with multi-GiB
// files are handled correctly without buffering whole files in memory.
class StreamingStoreWriter
{
public:
    using Sink = std::function<void(std::byte const* data, std::size_t len)>;

    explicit StreamingStoreWriter(Sink sink)
        : sink_{ std::move(sink) }
    {
    }

    StreamingStoreWriter(StreamingStoreWriter const&) = delete;
    StreamingStoreWriter(StreamingStoreWriter&&) = delete;
    StreamingStoreWriter& operator=(StreamingStoreWriter const&) = delete;
    StreamingStoreWriter& operator=(StreamingStoreWriter&&) = delete;
    ~StreamingStoreWriter() = default;

    // Begin a new entry. archive_path uses '/' as the separator and is
    // stored verbatim. uncompressed_size is the exact total number of
    // bytes that will be passed to write_data() before close_entry().
    void open_entry(std::string_view archive_path, std::uint64_t uncompressed_size);

    // Feed bytes for the currently-open entry.
    void write_data(void const* data, std::size_t len);

    // Close the currently-open entry.
    void close_entry();

    // Close the archive. Writes the central directory + EOCD records.
    // The writer is left in a finalized state and must not be reused.
    void finalize();

    [[nodiscard]] std::uint64_t bytes_written() const noexcept
    {
        return bytes_written_;
    }

private:
    struct Entry
    {
        std::string archive_path;
        std::uint64_t local_header_offset = 0;
        std::uint64_t uncompressed_size = 0;
        std::uint32_t crc = 0;
        bool needs_zip64 = false;
    };

    void emit(void const* data, std::size_t len);

    Sink sink_;
    std::vector<Entry> entries_;
    Entry current_{};
    std::uint32_t current_crc_ = 0;
    std::uint64_t current_written_ = 0;
    std::uint64_t bytes_written_ = 0;
    bool entry_open_ = false;
    bool finalized_ = false;
};

} // namespace tr::zip
