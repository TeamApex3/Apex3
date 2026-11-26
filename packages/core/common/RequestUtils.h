#ifndef APEX3_COMMON_REQUESTUTILS_H
#define APEX3_COMMON_REQUESTUTILS_H

#include <string>
#include <utility>
#include <vector>

#include "common/ValueUtils.h"

// Header-derived request metadata used by `req.*` in both engines. Keeping it
// here makes proxy-aware protocol/host detection identical for VM and tree,
// including the "first value wins" rule for comma-separated proxy headers.

namespace apex3 {
namespace requestutils {

typedef std::vector<std::pair<std::string, std::string> > Headers;

inline bool header(const Headers& headers, const std::string& name,
                   std::string& out) {
    std::string wanted = valueutils::lowerAscii(name);
    for (std::size_t i = 0; i < headers.size(); ++i) {
        if (valueutils::lowerAscii(headers[i].first) == wanted) {
            out = headers[i].second;
            return true;
        }
    }
    return false;
}

inline std::string firstToken(const std::string& value) {
    std::size_t comma = value.find(',');
    std::string token = comma == std::string::npos ? value : value.substr(0, comma);
    std::size_t start = 0;
    while (start < token.size() && token[start] == ' ') ++start;
    std::size_t end = token.size();
    while (end > start && token[end - 1] == ' ') --end;
    return token.substr(start, end - start);
}

inline std::string protocol(const Headers& headers) {
    std::string value;
    if (header(headers, "x-forwarded-proto", value) && !value.empty())
        return valueutils::lowerAscii(firstToken(value));
    return "http";
}

inline std::string host(const Headers& headers) {
    std::string value;
    if (header(headers, "x-forwarded-host", value) && !value.empty())
        return firstToken(value);
    if (header(headers, "host", value) && !value.empty()) return firstToken(value);
    return std::string();
}

inline bool secure(const Headers& headers) { return protocol(headers) == "https"; }

// req.url() follows Node's request.url: path plus raw query, no host prefix.
inline std::string url(const std::string& path, const std::string& query) {
    if (query.empty()) return path;
    return path + "?" + query;
}

} // namespace requestutils
} // namespace apex3

#endif // APEX3_COMMON_REQUESTUTILS_H
