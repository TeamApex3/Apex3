#ifndef APEX3_COMMON_HMAC_H
#define APEX3_COMMON_HMAC_H

#include <string>

namespace apex3 {

// HMAC-SHA256 of `message` under `key`, lowercase hex. Implemented on top of
// the one-shot sha256Hex() (H(K^opad || H(K^ipad || m))).
std::string hmacSha256Hex(const std::string& key, const std::string& message);

// `bytes` random bytes as lowercase hex (session secrets, CSRF tokens).
// Uses std::random_device; never fails in practice.
std::string randomHex(std::size_t bytes);

// Constant-time string comparison (prevents signature timing attacks).
bool constantTimeEquals(const std::string& a, const std::string& b);

// Percent-encodes everything outside the unreserved set (RFC 3986).
std::string percentEncode(const std::string& value);

} // namespace apex3

#endif // APEX3_COMMON_HMAC_H
