#ifndef APEX3_COMMON_URLUTILS_H
#define APEX3_COMMON_URLUTILS_H

#include <cctype>
#include <string>
#include <utility>
#include <vector>

// Query-string / URL algorithms shared by the tree walker and the VM. Both
// engines only marshal values; the parsing rules live here so `qs.*` and
// `url.*` cannot drift apart.

namespace apex3 {
namespace urlutils {

typedef std::vector<std::pair<std::string, std::string> > Pairs;

inline int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Invalid percent escapes are kept verbatim instead of failing a whole
// request: a malformed query value must not take a live page down.
inline std::string decode(const std::string& value, bool plusAsSpace) {
    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (plusAsSpace && value[i] == '+') {
            out += ' ';
        } else if (value[i] == '%' && i + 2 < value.size() &&
                   hexValue(value[i + 1]) >= 0 && hexValue(value[i + 2]) >= 0) {
            int high = hexValue(value[i + 1]);
            int low = hexValue(value[i + 2]);
            out += static_cast<char>((high << 4) | low);
            i += 2;
        } else {
            out += value[i];
        }
    }
    return out;
}

inline std::string encode(const std::string& value, bool spaceAsPlus) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(value[i]);
        bool unreserved = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                          c == '.' || c == '~';
        if (unreserved) out += static_cast<char>(c);
        else if (spaceAsPlus && c == ' ') out += '+';
        else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 0x0F];
        }
    }
    return out;
}

// Node's querystring.parse shape, expressed with Apex3's pair-array objects.
// Empty segments are skipped; repeated keys stay in input order.
inline Pairs parseQuery(const std::string& text) {
    Pairs out;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t end = text.find('&', pos);
        if (end == std::string::npos) end = text.size();
        std::string item = text.substr(pos, end - pos);
        if (!item.empty()) {
            std::size_t eq = item.find('=');
            std::string key = eq == std::string::npos ? item : item.substr(0, eq);
            std::string value = eq == std::string::npos ? std::string()
                                                        : item.substr(eq + 1);
            out.push_back(std::make_pair(decode(key, true), decode(value, true)));
        }
        pos = end + 1;
    }
    return out;
}

inline std::string stringifyQuery(const Pairs& pairs) {
    std::string out;
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        if (i) out += '&';
        out += encode(pairs[i].first, true);
        out += '=';
        out += encode(pairs[i].second, true);
    }
    return out;
}

struct ParsedUrl {
    std::string scheme;
    std::string host;
    std::string port;
    std::string path;
    std::string query;
    std::string fragment;
};

inline std::string lowerAscii(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z')
            out[i] = static_cast<char>(out[i] - 'A' + 'a');
    }
    return out;
}

// Credentials are intentionally dropped: scripts should never be able to
// echo a password embedded in a proxied URL by accident.
inline bool parseUrl(const std::string& text, ParsedUrl& out) {
    out = ParsedUrl();
    std::string rest = text;

    std::size_t hash = rest.find('#');
    if (hash != std::string::npos) {
        out.fragment = rest.substr(hash + 1);
        rest.erase(hash);
    }
    std::size_t question = rest.find('?');
    if (question != std::string::npos) {
        out.query = rest.substr(question + 1);
        rest.erase(question);
    }

    std::size_t colon = rest.find(':');
    if (colon != std::string::npos && colon > 0) {
        bool schemeChars = true;
        for (std::size_t i = 0; i < colon; ++i) {
            unsigned char c = static_cast<unsigned char>(rest[i]);
            if (!(std::isalnum(c) || c == '+' || c == '-' || c == '.')) {
                schemeChars = false;
                break;
            }
        }
        if (schemeChars) {
            out.scheme = lowerAscii(rest.substr(0, colon));
            rest.erase(0, colon + 1);
        }
    }

    if (rest.size() >= 2 && rest[0] == '/' && rest[1] == '/') {
        rest.erase(0, 2);
        std::size_t slash = rest.find('/');
        std::string authority = slash == std::string::npos
                                    ? rest
                                    : rest.substr(0, slash);
        rest = slash == std::string::npos ? std::string() : rest.substr(slash);

        std::size_t at = authority.rfind('@');
        if (at != std::string::npos) authority.erase(0, at + 1);

        if (!authority.empty() && authority[0] == '[') {
            std::size_t close = authority.find(']');
            if (close != std::string::npos) {
                out.host = lowerAscii(authority.substr(0, close + 1));
                if (close + 1 < authority.size() && authority[close + 1] == ':')
                    out.port = authority.substr(close + 2);
            } else {
                out.host = lowerAscii(authority);
            }
        } else {
            std::size_t portColon = authority.rfind(':');
            if (portColon != std::string::npos) {
                out.host = lowerAscii(authority.substr(0, portColon));
                out.port = authority.substr(portColon + 1);
            } else {
                out.host = lowerAscii(authority);
            }
        }
        if (rest.empty()) rest = "/";
    }

    out.path = rest;
    return true;
}

inline Pairs toPairs(const ParsedUrl& url) {
    Pairs out;
    out.push_back(std::make_pair("scheme", url.scheme));
    out.push_back(std::make_pair("host", url.host));
    out.push_back(std::make_pair("port", url.port));
    out.push_back(std::make_pair("path", url.path));
    out.push_back(std::make_pair("query", url.query));
    out.push_back(std::make_pair("fragment", url.fragment));
    return out;
}

inline bool fromPairs(const Pairs& pairs, ParsedUrl& out) {
    out = ParsedUrl();
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        const std::string& key = pairs[i].first;
        const std::string& value = pairs[i].second;
        if (key == "scheme") out.scheme = lowerAscii(value);
        else if (key == "host") out.host = value;
        else if (key == "port") out.port = value;
        else if (key == "path") out.path = value;
        else if (key == "query") out.query = value;
        else if (key == "fragment") out.fragment = value;
        else return false;
    }
    return true;
}

inline std::string build(const ParsedUrl& url) {
    std::string out;
    if (!url.scheme.empty()) out += url.scheme + ":";
    if (!url.host.empty()) {
        out += "//";
        out += url.host;
        if (!url.port.empty()) out += ":" + url.port;
    }
    out += url.path;
    if (!url.query.empty()) out += "?" + url.query;
    if (!url.fragment.empty()) out += "#" + url.fragment;
    return out;
}

} // namespace urlutils
} // namespace apex3

#endif // APEX3_COMMON_URLUTILS_H
