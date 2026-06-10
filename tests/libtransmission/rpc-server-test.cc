// This file Copyright (C) 2026 Mnemosyne LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosyne LLC.
// License text can be found in the licenses/ folder.

#include <cstdint>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include <libtransmission/rpc-server-internal.h>

using namespace std::literals;

namespace tr::test
{

namespace
{

constexpr uint64_t FileSize = 1000U;

[[nodiscard]] bool parse(std::string_view header, uint64_t& start, uint64_t& end, uint64_t file_size = FileSize)
{
    return tr::rpc_server::parse_byte_range(header, file_size, start, end);
}

} // namespace

TEST(RpcServerByteRange, RejectsHeaderWithoutBytesPrefix)
{
    auto start = uint64_t{};
    auto end = uint64_t{};
    EXPECT_FALSE(parse("0-99"sv, start, end));
    EXPECT_FALSE(parse("items=0-99"sv, start, end));
    EXPECT_FALSE(parse(""sv, start, end));
}

TEST(RpcServerByteRange, RejectsMultiRange)
{
    auto start = uint64_t{};
    auto end = uint64_t{};
    EXPECT_FALSE(parse("bytes=0-99,200-299"sv, start, end));
}

TEST(RpcServerByteRange, RejectsHeaderWithoutDash)
{
    auto start = uint64_t{};
    auto end = uint64_t{};
    EXPECT_FALSE(parse("bytes=42"sv, start, end));
}

TEST(RpcServerByteRange, ParsesExplicitRange)
{
    auto start = uint64_t{};
    auto end = uint64_t{};
    ASSERT_TRUE(parse("bytes=10-19"sv, start, end));
    EXPECT_EQ(10U, start);
    EXPECT_EQ(19U, end);
}

TEST(RpcServerByteRange, OpenEndedRangeClampsToFileEnd)
{
    auto start = uint64_t{};
    auto end = uint64_t{};
    ASSERT_TRUE(parse("bytes=500-"sv, start, end));
    EXPECT_EQ(500U, start);
    EXPECT_EQ(FileSize - 1U, end);
}

TEST(RpcServerByteRange, ExplicitEndPastFileSizeIsClampedNotRejected)
{
    auto start = uint64_t{};
    auto end = uint64_t{};
    ASSERT_TRUE(parse("bytes=0-9999"sv, start, end));
    EXPECT_EQ(0U, start);
    EXPECT_EQ(FileSize - 1U, end);
}

TEST(RpcServerByteRange, RejectsStartAtOrPastFileSize)
{
    auto start = uint64_t{};
    auto end = uint64_t{};
    EXPECT_FALSE(parse("bytes=1000-1099"sv, start, end));
    EXPECT_FALSE(parse("bytes=99999-99999"sv, start, end));
}

TEST(RpcServerByteRange, RejectsInvertedRange)
{
    auto start = uint64_t{};
    auto end = uint64_t{};
    EXPECT_FALSE(parse("bytes=500-499"sv, start, end));
}

TEST(RpcServerByteRange, SuffixFormReturnsLastNBytes)
{
    auto start = uint64_t{};
    auto end = uint64_t{};
    ASSERT_TRUE(parse("bytes=-100"sv, start, end));
    EXPECT_EQ(FileSize - 100U, start);
    EXPECT_EQ(FileSize - 1U, end);
}

TEST(RpcServerByteRange, SuffixLargerThanFileReturnsWholeFile)
{
    auto start = uint64_t{};
    auto end = uint64_t{};
    ASSERT_TRUE(parse("bytes=-9999"sv, start, end));
    EXPECT_EQ(0U, start);
    EXPECT_EQ(FileSize - 1U, end);
}

TEST(RpcServerByteRange, RejectsZeroSuffixLength)
{
    auto start = uint64_t{};
    auto end = uint64_t{};
    EXPECT_FALSE(parse("bytes=-0"sv, start, end));
}

TEST(RpcServerByteRange, RejectsSuffixOnZeroByteFile)
{
    auto start = uint64_t{};
    auto end = uint64_t{};
    EXPECT_FALSE(parse("bytes=-10"sv, start, end, /*file_size=*/0U));
}

TEST(RpcServerByteRange, RejectsNonNumeric)
{
    auto start = uint64_t{};
    auto end = uint64_t{};
    EXPECT_FALSE(parse("bytes=abc-def"sv, start, end));
    EXPECT_FALSE(parse("bytes=10-xyz"sv, start, end));
    EXPECT_FALSE(parse("bytes=-abc"sv, start, end));
}

// ---

TEST(RpcServerContentDisposition, AsciiNameRoundTripsInBothFields)
{
    auto const cd = tr::rpc_server::content_disposition_for("path/to/file.txt"sv);
    EXPECT_NE(std::string::npos, cd.find(R"(filename="file.txt")"));
    EXPECT_NE(std::string::npos, cd.find("filename*=UTF-8''file.txt"));
}

TEST(RpcServerContentDisposition, UsesBasenameNotFullPath)
{
    auto const cd = tr::rpc_server::content_disposition_for("dir/sub/leaf.bin"sv);
    EXPECT_NE(std::string::npos, cd.find(R"(filename="leaf.bin")"));
    EXPECT_EQ(std::string::npos, cd.find("dir/"));
}

TEST(RpcServerContentDisposition, NonAsciiBasenameIsPercentEncodedInUtf8Field)
{
    // "café.txt" — the 'é' (U+00E9) is two UTF-8 bytes: 0xC3 0xA9.
    auto const cd = tr::rpc_server::content_disposition_for("caf\xc3\xa9.txt"sv);
    EXPECT_NE(std::string::npos, cd.find("filename*=UTF-8''caf%C3%A9.txt"));
    // ASCII fallback replaces the non-ASCII bytes with '_'.
    EXPECT_NE(std::string::npos, cd.find(R"(filename="caf__.txt")"));
}

TEST(RpcServerContentDisposition, FallbackReplacesQuotesAndBackslashes)
{
    auto const cd = tr::rpc_server::content_disposition_for(R"(weird"name\here.bin)"sv);
    EXPECT_NE(std::string::npos, cd.find(R"(filename="weird_name_here.bin")"));
}

TEST(RpcServerContentDisposition, EmptyBasenameFallsBackToDownload)
{
    auto const cd = tr::rpc_server::content_disposition_for("dir/"sv);
    EXPECT_NE(std::string::npos, cd.find(R"(filename="download")"));
}

TEST(RpcServerContentDisposition, AnnouncesAsAttachment)
{
    auto const cd = tr::rpc_server::content_disposition_for("file.txt"sv);
    EXPECT_EQ(0U, cd.find("attachment;"));
}

} // namespace tr::test
