// This file Copyright (C) 2026 Mnemosyne LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosyne LLC.
// License text can be found in the licenses/ folder.

#pragma once

#ifndef __TRANSMISSION__
#error only libtransmission should #include this header.
#endif

#include <cstdint>
#include <string>
#include <string_view>

namespace tr::rpc_server
{

// Parses a single-range "bytes=start-end" HTTP Range header against a file
// of `file_size` bytes. Returns false on malformed or unsupported
// (multi-range) headers; out-params are set only on success. Supports the
// suffix form "bytes=-N" meaning the last N bytes.
[[nodiscard]] bool parse_byte_range(
    std::string_view range_header,
    uint64_t file_size,
    uint64_t& out_start,
    uint64_t& out_end_inclusive);

// Builds a Content-Disposition: attachment header value for `subpath`,
// using RFC 5987 percent-encoded UTF-8 for filename* plus a sanitized
// ASCII fallback in filename=.
[[nodiscard]] std::string content_disposition_for(std::string_view subpath);

} // namespace tr::rpc_server
