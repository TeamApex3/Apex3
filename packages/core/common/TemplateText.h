#ifndef APEX3_COMMON_TEMPLATETEXT_H
#define APEX3_COMMON_TEMPLATETEXT_H

#include "common/Fs.h"

#include <string>
#include <utility>
#include <vector>

namespace apex3 {
namespace tpltext {

typedef std::vector<std::pair<std::string, std::string> > Values;

inline std::string escape(const std::string& value) {
    std::string out;
    for (std::size_t i = 0; i < value.size(); ++i) {
        switch (value[i]) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        default: out += value[i]; break;
        }
    }
    return out;
}

inline std::string render(const std::string& source, const Values& values,
                          bool doEscape = true) {
    std::string out;
    out.reserve(source.size());
    std::size_t pos = 0;
    while (pos < source.size()) {
        std::size_t start = source.find("{{", pos);
        if (start == std::string::npos) {
            out.append(source, pos, source.size() - pos);
            break;
        }
        std::size_t end = source.find("}}", start + 2);
        if (end == std::string::npos) {
            out.append(source, pos, source.size() - pos);
            break;
        }
        out.append(source, pos, start - pos);
        std::string key = source.substr(start + 2, end - start - 2);
        std::size_t trimStart = key.find_first_not_of(" \t\r\n");
        if (trimStart != std::string::npos) {
            std::size_t trimEnd = key.find_last_not_of(" \t\r\n");
            key = key.substr(trimStart, trimEnd - trimStart + 1);
        }
        bool found = false;
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (values[i].first == key) {
                // `content` is a rendered layout body: never escape it again.
                bool raw = !doEscape || key == "content";
                out += raw ? values[i].second : escape(values[i].second);
                found = true;
                break;
            }
        }
        if (!found) out.append(source, start, end + 2 - start);
        pos = end + 2;
    }
    return out;
}

inline bool readTemplate(const std::string& root, const std::string& name,
                         std::string& out) {
    std::string base = root.empty() ? fs::currentDir() : root;
    static const char* extensions[] = { "", ".apex3", ".apx3" };
    for (std::size_t i = 0; i < sizeof(extensions) / sizeof(extensions[0]); ++i) {
        std::string path = fs::join(base, name + extensions[i]);
        if (fs::readFileBytes(path, out)) return true;
    }
    return false;
}

} // namespace tpltext
} // namespace apex3

#endif
