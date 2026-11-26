#include "common/Hmac.h"

#include <cstdint>
#include <random>

#include "common/Sha256.h"

namespace apex3 {

namespace {

std::string hexByte(unsigned char byte) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    out += digits[(byte >> 4) & 0x0f];
    out += digits[byte & 0x0f];
    return out;
}

int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Lowercase hex -> raw bytes. Returns empty string on invalid input.
std::string hexDecode(const std::string& hex) {
    std::string out;
    out.reserve(hex.size() / 2);
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
        int high = hexNibble(hex[i]);
        int low = hexNibble(hex[i + 1]);
        if (high < 0 || low < 0) return std::string();
        out += static_cast<char>((high << 4) | low);
    }
    return out;
}

} // namespace

std::string hmacSha256Raw(const std::string& key, const std::string& message) {
    const std::size_t kBlockSize = 64; // SHA-256 block size

    std::string padded = key;
    // A key longer than the block size is replaced by its RAW 32-byte digest
    // (RFC 2104) — not by the hex spelling of it.
    if (padded.size() > kBlockSize) padded = hexDecode(sha256Hex(padded));
    padded.resize(kBlockSize, '\0');

    std::string inner(kBlockSize, '\0');
    std::string outer(kBlockSize, '\0');
    for (std::size_t i = 0; i < kBlockSize; ++i) {
        unsigned char byte = static_cast<unsigned char>(padded[i]);
        inner[i] = static_cast<char>(byte ^ 0x36);
        outer[i] = static_cast<char>(byte ^ 0x5c);
    }

    // RFC 2104: H(K^opad || H(K^ipad || m)), consuming RAW digests.
    std::string innerDigest = hexDecode(sha256Hex(inner + message));
    return hexDecode(sha256Hex(outer + innerDigest));
}

std::string hmacSha256Hex(const std::string& key, const std::string& message) {
    std::string raw = hmacSha256Raw(key, message);
    std::string out;
    out.reserve(raw.size() * 2);
    for (std::size_t i = 0; i < raw.size(); ++i) {
        out += hexByte(static_cast<unsigned char>(raw[i]));
    }
    return out;
}

std::string pbkdf2Sha256(const std::string& password, const std::string& salt,
                         int iterations, std::size_t dklen) {
    // 4-byte big-endian block index.
    auto int32BE = [](std::uint32_t value) -> std::string {
        std::string out(4, '\0');
        for (int i = 3; i >= 0; --i) {
            out[i] = static_cast<char>(value & 0xFF);
            value >>= 8;
        }
        return out;
    };

    // XOR two equal-length byte strings in place (into `a`).
    auto xorBytes = [](std::string& a, const std::string& b) {
        for (std::size_t i = 0; i < a.size(); ++i) {
            a[i] = static_cast<char>(static_cast<unsigned char>(a[i]) ^
                                     static_cast<unsigned char>(b[i]));
        }
    };

    std::size_t blockSize = 32; // HMAC-SHA256 output size
    std::size_t blocks = (dklen + blockSize - 1) / blockSize;
    std::string derived;
    derived.reserve(dklen);

    for (std::size_t block = 1; block <= blocks; ++block) {
        // U_1 = HMAC(password, salt || INT32_BE(block))
        std::string u = hmacSha256Raw(password, salt + int32BE(static_cast<std::uint32_t>(block)));
        std::string t = u;
        for (int c = 2; c <= iterations; ++c) {
            u = hmacSha256Raw(password, u);
            xorBytes(t, u);
        }
        derived += t;
    }
    derived.resize(dklen);
    return derived;
}

std::string randomHex(std::size_t bytes) {
    std::random_device device;
    std::mt19937_64 generator(device());
    std::uniform_int_distribution<unsigned int> distribution(0, 255);

    std::string out;
    out.reserve(bytes * 2);
    for (std::size_t i = 0; i < bytes; ++i) {
        out += hexByte(static_cast<unsigned char>(distribution(generator)));
    }
    return out;
}

bool constantTimeEquals(const std::string& a, const std::string& b) {
    std::size_t length = a.size() > b.size() ? a.size() : b.size();
    unsigned char diff = static_cast<unsigned char>(a.size() ^ b.size());
    for (std::size_t i = 0; i < length; ++i) {
        unsigned char ca = i < a.size() ? static_cast<unsigned char>(a[i]) : 0;
        unsigned char cb = i < b.size() ? static_cast<unsigned char>(b[i]) : 0;
        diff = static_cast<unsigned char>(diff | (ca ^ cb));
    }
    return diff == 0;
}

std::string percentEncode(const std::string& value) {
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    for (std::size_t i = 0; i < value.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(value[i]);
        bool unreserved = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                          c == '.' || c == '~';
        if (unreserved) {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += digits[(c >> 4) & 0x0f];
            out += digits[c & 0x0f];
        }
    }
    return out;
}

} // namespace apex3
