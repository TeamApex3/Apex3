#include "test_framework.h"

#include "common/Http.h"

using namespace apex3;

APX_TEST(http_decode_chunked_valid) {
    std::string out;
    std::string error;
    const std::string raw =
        "5;ext=1\r\nhello\r\n6\r\n world\r\n0\r\nX-Trace: ok\r\n\r\n";
    APX_CHECK(Http::decodeChunked(raw, out, error));
    APX_CHECK_EQ(out, std::string("hello world"));
    APX_CHECK(error.empty());
}

APX_TEST(http_decode_chunked_rejects_malformed) {
    std::string out;
    std::string error;

    APX_CHECK(!Http::decodeChunked("5\r\nhi", out, error));
    APX_CHECK_EQ(error, std::string("truncated chunk data"));

    APX_CHECK(!Http::decodeChunked("5x\r\nhello\r\n0\r\n\r\n", out, error));
    APX_CHECK_EQ(error, std::string("invalid chunk size"));

    APX_CHECK(!Http::decodeChunked("5\r\nhello!!0\r\n\r\n", out, error));
    APX_CHECK_EQ(error, std::string("missing CRLF after chunk data"));

    APX_CHECK(!Http::decodeChunked("0\r\n", out, error));
    APX_CHECK_EQ(error, std::string("unterminated chunk trailers"));

    APX_CHECK(!Http::decodeChunked("0\r\n\r\njunk", out, error));
    APX_CHECK_EQ(error, std::string("trailing bytes after chunked body"));
}
