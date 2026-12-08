#include "test_framework.h"

#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <string>

#include "common/Diagnostics.h"
#include "common/Fs.h"
#include "common/Http.h"
#include "common/Source.h"
#include "lexer/Lexer.h"
#include "server/HttpRequest.h"
#include "server/Security.h"

using namespace apex3;

namespace {

// Deterministic PRNG so the corpus is identical on every platform and every
// CI run. A crash in any parser below is a regression, not a flaky test.
class Corpus {
public:
    explicit Corpus(std::uint32_t seed) : state_(seed) {}

    unsigned next() {
        state_ = state_ * 1664525u + 1013904223u;
        return state_ >> 16;
    }

    std::string text(std::size_t length) {
        static const char alphabet[] =
            "GET POST / HTTP/1.1\r\nHost: x\r\nContent-Length: 1\r\n"
            "Transfer-Encoding: chunked\r\nContent-Type: multipart/form-data; "
            "boundary=--x\r\n\r\n0\r\n\r\n1;abc\r\n--x\r\n..\\"
            "%00\x01<>\"'?&={}[]()|^*$\n\t fn let if return;:,'#/*";
        std::string out;
        out.reserve(length);
        for (std::size_t i = 0; i < length; ++i)
            out.push_back(alphabet[next() % (sizeof(alphabet) - 1)]);
        return out;
    }

private:
    std::uint32_t state_;
};

void feed(const std::string& input) {
    // Chunked decoding: decoded data can never be longer than the wire form.
    std::string decoded;
    std::string error;
    if (Http::decodeChunked(input, decoded, error) &&
        decoded.size() > input.size()) {
        apxtest::fail("decodeChunked expanded the body", __FILE__, __LINE__);
    }

    // Request parsing: a successful parse must at least have a method.
    server::HttpRequest request;
    if (server::parseHttpRequest(input, request, error) && request.method.empty()) {
        apxtest::fail("parseHttpRequest succeeded without a method",
                      __FILE__, __LINE__);
    }

    // Path and glob helpers must be total functions over arbitrary bytes.
    (void)fs::isSafeRelativePath(input);
    (void)fs::globMatch("*/*", input);
    (void)server::globMatch("*/*", input);
    (void)server::globMatch(input, "config.xml");

    // The lexer must terminate and produce a bounded token stream for the
    // small inputs used here.
    Diagnostics diagnostics;
    Source source("fuzz.apex3", input);
    Lexer lexer(source, Span(0, static_cast<int>(input.size())), diagnostics);
    std::size_t tokens = lexer.tokenize().size();
    if (tokens > input.size() + 2) {
        apxtest::fail("lexer produced too many tokens", __FILE__, __LINE__);
    }
}

} // namespace

APX_TEST(fuzz_parser_corpus) {
    const char* seeds[] = {
        "",
        "\r\n",
        "1\r\nAA\r\n0\r\n\r\n",
        "zz\r\nAA\r\n0\r\n\r\n",
        "ffffffffffffffff\r\nA\r\n0\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\nContent-Length: 2, 1\r\n\r\n",
        "GET / HTTP/1.1\r\nTransfer-Encoding: chunked\r\nContent-Length: 1\r\n\r\n0\r\n\r\n",
        "POST / HTTP/1.1\r\nContent-Type: multipart/form-data; boundary=x\r\n"
        "\r\n--x\r\nContent-Disposition: form-data; name=\"f\"; filename=\"../x\"\r\n"
        "\r\ndata\r\n--x--\r\n",
        "POST / HTTP/1.1\r\nContent-Type: multipart/form-data; boundary=x\r\n"
        "\r\n--x\r\nContent-Disposition: form-data; name=\"f\"\r\n\r\nvalue\r\n"
        "--x--\r\n",
        "POST / HTTP/1.1\r\nContent-Type: multipart/form-data; boundary=x\r\n"
        "\r\n--x-\r\nContent-Disposition: form-data; name=\"f\"\r\n\r\nvalue\r\n"
        "--x\r\n",
        "../../config.xml",
        "..\\..\\config.xml",
        "C:/Windows/win.ini",
        "*.sql",
        "fn let if return; /* unterminated",
    };
    for (std::size_t i = 0; i < sizeof(seeds) / sizeof(seeds[0]); ++i)
        feed(seeds[i]);

    Corpus corpus(0xA3E3C0DEu);
    for (int i = 0; i < 2000; ++i)
        feed(corpus.text(static_cast<std::size_t>(1 + corpus.next() % 256)));
}

APX_TEST(fuzz_chunked_invariants) {
    // Valid chunked bodies always decode to the exact payload, including
    // trailers and arbitrary binary bytes in the chunk data.
    std::string payload;
    for (int i = 0; i < 256; ++i)
        payload.push_back(static_cast<char>(i));
    char sizeLine[32];
    std::snprintf(sizeLine, sizeof(sizeLine), "%x\r\n",
                  static_cast<unsigned>(payload.size()));
    std::string raw = std::string(sizeLine) + payload + "\r\n0\r\nX-T: v\r\n\r\n";
    std::string out;
    std::string error;
    if (!Http::decodeChunked(raw, out, error) || out != payload) {
        apxtest::fail("valid chunked body did not round-trip: " + error,
                      __FILE__, __LINE__);
    }
}
