#ifndef APEX3_COMMON_ENCODING_H
#define APEX3_COMMON_ENCODING_H

#include <cstddef>
#include <string>

namespace apex3 {
namespace encoding {

// Byte-oriented hex helpers shared by the tree and bytecode engines. Keeping
// them header-only avoids a new translation unit in the core library.
inline std::string hexEncode(const std::string& bytes) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(bytes[i]);
        out += digits[(c >> 4) & 0x0f];
        out += digits[c & 0x0f];
    }
    return out;
}

inline bool hexDecode(const std::string& text, std::string& out) {
    if (text.size() % 2 != 0) return false;
    out.clear();
    out.reserve(text.size() / 2);
    for (std::size_t i = 0; i < text.size(); i += 2) {
        int high = -1;
        int low = -1;
        char a = text[i];
        char b = text[i + 1];
        if (a >= '0' && a <= '9') high = a - '0';
        else if (a >= 'a' && a <= 'f') high = a - 'a' + 10;
        else if (a >= 'A' && a <= 'F') high = a - 'A' + 10;
        if (b >= '0' && b <= '9') low = b - '0';
        else if (b >= 'a' && b <= 'f') low = b - 'a' + 10;
        else if (b >= 'A' && b <= 'F') low = b - 'A' + 10;
        if (high < 0 || low < 0) return false;
        out += static_cast<char>((high << 4) | low);
    }
    return true;
}

} // namespace encoding
} // namespace apex3

#endif
