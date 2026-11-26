#ifndef APEX3_COMMON_SHA1_H
#define APEX3_COMMON_SHA1_H

#include <string>

namespace apex3 {
namespace hash {

// RFC 3174 SHA-1. Used by the WebSocket accept-key calculation so the
// handshake works in builds without OpenSSL/TLS as well.
void sha1(const std::string& data, unsigned char out[20]);
std::string sha1Hex(const std::string& data);

} // namespace hash
} // namespace apex3

#endif // APEX3_COMMON_SHA1_H
