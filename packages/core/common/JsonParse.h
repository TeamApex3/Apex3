#ifndef APEX3_COMMON_JSON_PARSE_H
#define APEX3_COMMON_JSON_PARSE_H

#include <cerrno>
#include <cstdlib>
#include <limits>
#include <string>

namespace apex3 {
namespace jsonparse {

// Strict JSON lexical primitives shared by the tree interpreter and the VM.
// Keeping them in one place is important: `json.parse` and `req.json` must
// return the same value (or the same error) in both execution modes.

inline void appendUtf8(std::string& out, unsigned long cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xc0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3f));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xe0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
        out += static_cast<char>(0x80 | (cp & 0x3f));
    } else {
        out += static_cast<char>(0xf0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3f));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
        out += static_cast<char>(0x80 | (cp & 0x3f));
    }
}

inline bool hexDigit(char c, int& out) {
    if (c >= '0' && c <= '9') { out = c - '0'; return true; }
    if (c >= 'a' && c <= 'f') { out = c - 'a' + 10; return true; }
    if (c >= 'A' && c <= 'F') { out = c - 'A' + 10; return true; }
    return false;
}

inline bool readHex4(const std::string& text, std::size_t& pos,
                     unsigned long& out) {
    if (pos + 4 > text.size()) return false;
    out = 0;
    for (int i = 0; i < 4; ++i) {
        int digit = 0;
        if (!hexDigit(text[pos + static_cast<std::size_t>(i)], digit))
            return false;
        out = out * 16 + static_cast<unsigned long>(digit);
    }
    pos += 4;
    return true;
}

// Parses `"..."` at text[pos]; on success pos points past the closing quote.
// Surrogate pairs are combined into a single code point; lone surrogates and
// unescaped control characters (U+0000..U+001F) are rejected.
inline bool parseString(const std::string& text, std::size_t& pos,
                        std::string& out) {
    if (pos >= text.size() || text[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < text.size()) {
        unsigned char c = static_cast<unsigned char>(text[pos]);
        if (c == '"') { ++pos; return true; }
        if (c < 0x20) return false;
        if (c != '\\') {
            out += static_cast<char>(c);
            ++pos;
            continue;
        }
        ++pos;
        if (pos >= text.size()) return false;
        char esc = text[pos++];
        switch (esc) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
            unsigned long cp = 0;
            if (!readHex4(text, pos, cp)) return false;
            if (cp >= 0xd800 && cp <= 0xdbff) {
                // High surrogate must be followed by a low surrogate.
                if (pos + 6 > text.size() || text[pos] != '\\' ||
                    text[pos + 1] != 'u') {
                    return false;
                }
                std::size_t saved = pos;
                pos += 2;
                unsigned long low = 0;
                if (!readHex4(text, pos, low) || low < 0xdc00 || low > 0xdfff)
                    return false;
                cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                (void)saved;
            } else if (cp >= 0xdc00 && cp <= 0xdfff) {
                return false; // lone low surrogate
            }
            appendUtf8(out, cp);
            break;
        }
        default: return false;
        }
    }
    return false; // unterminated string
}

// Parses a JSON number at text[pos]. Rejects leading '+', leading zeros,
// dangling '.', dangling exponent and other non-standard forms accepted by
// atof/strtoll. Values beyond int64 fall back to double instead of saturating.
inline bool parseNumber(const std::string& text, std::size_t& pos,
                        bool& isFloat, long long& intValue,
                        double& floatValue) {
    std::size_t start = pos;
    if (pos >= text.size()) return false;
    if (text[pos] == '-') ++pos;
    if (pos >= text.size()) return false;
    if (text[pos] == '0') {
        ++pos;
        // `01` is invalid JSON.
        if (pos < text.size() && text[pos] >= '0' && text[pos] <= '9')
            return false;
    } else if (text[pos] >= '1' && text[pos] <= '9') {
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
    } else {
        return false;
    }
    isFloat = false;
    if (pos < text.size() && text[pos] == '.') {
        isFloat = true;
        ++pos;
        if (pos >= text.size() || text[pos] < '0' || text[pos] > '9')
            return false;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
    }
    if (pos < text.size() && (text[pos] == 'e' || text[pos] == 'E')) {
        isFloat = true;
        ++pos;
        if (pos < text.size() && (text[pos] == '+' || text[pos] == '-')) ++pos;
        if (pos >= text.size() || text[pos] < '0' || text[pos] > '9')
            return false;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
    }
    std::string token = text.substr(start, pos - start);
    if (isFloat) {
        floatValue = std::strtod(token.c_str(), NULL);
        return true;
    }
    errno = 0;
    char* end = NULL;
    long long value = std::strtoll(token.c_str(), &end, 10);
    if (errno == ERANGE || end != token.c_str() + token.size()) {
        // Out-of-range integers remain representable as double.
        isFloat = true;
        floatValue = std::strtod(token.c_str(), NULL);
        return true;
    }
    intValue = value;
    return true;
}

} // namespace jsonparse
} // namespace apex3

#endif // APEX3_COMMON_JSON_PARSE_H
