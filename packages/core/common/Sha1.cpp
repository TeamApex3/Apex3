#include "common/Sha1.h"

#include <cstring>

namespace apex3 {
namespace hash {

namespace {

unsigned int rotateLeft(unsigned int value, int bits) {
    return (value << bits) | (value >> (32 - bits));
}

} // namespace

void sha1(const std::string& data, unsigned char out[20]) {
    unsigned int h0 = 0x67452301u;
    unsigned int h1 = 0xEFCDAB89u;
    unsigned int h2 = 0x98BADCFEu;
    unsigned int h3 = 0x10325476u;
    unsigned int h4 = 0xC3D2E1F0u;

    std::string msg = data;
    unsigned long long bitLength = static_cast<unsigned long long>(msg.size()) * 8ULL;
    msg += static_cast<char>(0x80);
    while ((msg.size() % 64) != 56) msg += static_cast<char>(0);
    for (int i = 7; i >= 0; --i)
        msg += static_cast<char>((bitLength >> (i * 8)) & 0xFF);

    unsigned int w[80];
    for (std::size_t offset = 0; offset < msg.size(); offset += 64) {
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<unsigned int>(static_cast<unsigned char>(msg[offset + i * 4])) << 24) |
                   (static_cast<unsigned int>(static_cast<unsigned char>(msg[offset + i * 4 + 1])) << 16) |
                   (static_cast<unsigned int>(static_cast<unsigned char>(msg[offset + i * 4 + 2])) << 8) |
                   (static_cast<unsigned int>(static_cast<unsigned char>(msg[offset + i * 4 + 3])));
        }
        for (int i = 16; i < 80; ++i)
            w[i] = rotateLeft(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

        unsigned int a = h0, b = h1, c = h2, d = h3, e = h4;
        for (int i = 0; i < 80; ++i) {
            unsigned int f = 0;
            unsigned int k = 0;
            if (i < 20) {
                f = (b & c) | ((~b) & d);
                k = 0x5A827999u;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1u;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCu;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6u;
            }
            unsigned int temp = rotateLeft(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotateLeft(b, 30);
            b = a;
            a = temp;
        }
        h0 += a;
        h1 += b;
        h2 += c;
        h3 += d;
        h4 += e;
    }

    const unsigned int digest[5] = { h0, h1, h2, h3, h4 };
    for (int i = 0; i < 5; ++i) {
        out[i * 4] = static_cast<unsigned char>((digest[i] >> 24) & 0xFF);
        out[i * 4 + 1] = static_cast<unsigned char>((digest[i] >> 16) & 0xFF);
        out[i * 4 + 2] = static_cast<unsigned char>((digest[i] >> 8) & 0xFF);
        out[i * 4 + 3] = static_cast<unsigned char>(digest[i] & 0xFF);
    }
}

std::string sha1Hex(const std::string& data) {
    unsigned char digest[20];
    sha1(data, digest);
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.reserve(40);
    for (int i = 0; i < 20; ++i) {
        out += digits[(digest[i] >> 4) & 0xF];
        out += digits[digest[i] & 0xF];
    }
    return out;
}

} // namespace hash
} // namespace apex3
