#ifndef APEX3_COMMON_SHA256_H
#define APEX3_COMMON_SHA256_H

#include <string>

namespace apex3 {

// Returns the lowercase hex SHA-256 digest of `data`.
std::string sha256Hex(const std::string& data);

// Returns the lowercase hex SHA-256 digest of the file at `path`.
// On failure returns an empty string and sets `ok` to false.
std::string sha256HexFile(const std::string& path, bool& ok);

} // namespace apex3

#endif // APEX3_COMMON_SHA256_H
