#ifndef APEX3_COMMON_HMAC_H
#define APEX3_COMMON_HMAC_H

#include <string>

namespace apex3 {

// HMAC-SHA256 of `message` under `key`, lowercase hex. Implemented on top of
// the one-shot sha256Hex() (H(K^opad || H(K^ipad || m))).
std::string hmacSha256Hex(const std::string& key, const std::string& message);

// HMAC-SHA256 of `message` under `key`, raw 32-byte output. Used as the PRF
// for PBKDF2 password hashing.
std::string hmacSha256Raw(const std::string& key, const std::string& message);

// PBKDF2-HMAC-SHA256: derives `dklen` bytes from `password`/`salt` using
// `iterations` of HMAC-SHA256. Returns the raw derived key.
std::string pbkdf2Sha256(const std::string& password, const std::string& salt,
                         int iterations, std::size_t dklen);

// `bytes` random bytes as lowercase hex (session secrets, CSRF tokens).
// Uses std::random_device; never fails in practice.
std::string randomHex(std::size_t bytes);

// RFC 4122 version 4 UUID from 16 random bytes.
inline std::string uuidV4() {
    std::string hex = randomHex(16);
    if (hex.size() < 32) return hex;
    // Set version (4) and variant (10xx) bits.
    hex[12] = '4';
    char c = hex[16];
    int nibble = (c >= '0' && c <= '9') ? c - '0'
               : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : 0;
    nibble = (nibble & 0x3) | 0x8;
    hex[16] = (char)(nibble < 10 ? '0' + nibble : 'a' + nibble - 10);
    return hex.substr(0, 8) + "-" + hex.substr(8, 4) + "-" +
           hex.substr(12, 4) + "-" + hex.substr(16, 4) + "-" +
           hex.substr(20, 12);
}

// Constant-time string comparison (prevents signature timing attacks).
bool constantTimeEquals(const std::string& a, const std::string& b);

// Percent-encodes everything outside the unreserved set (RFC 3986).
std::string percentEncode(const std::string& value);

} // namespace apex3

#endif // APEX3_COMMON_HMAC_H
