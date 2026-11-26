#ifndef APEX3_COMMON_I18N_H
#define APEX3_COMMON_I18N_H

#include "common/Fs.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace apex3 {
namespace i18nutil {

typedef std::vector<std::pair<std::string, std::string> > Values;

inline std::map<std::string, std::string> loadCatalog(const std::string& path) {
    std::map<std::string, std::string> catalog;
    std::string text;
    if (!fs::readFileBytes(path, text)) return catalog;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
        if (line.empty() || line[0] == '#') continue;
        std::size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string value = line.substr(eq + 1);
        while (!key.empty() && (key[key.size() - 1] == ' ' || key[key.size() - 1] == '\t'))
            key.erase(key.size() - 1);
        catalog[key] = value;
    }
    return catalog;
}

inline std::string interpolate(const std::string& text, const Values& values) {
    std::string out;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t start = text.find('{', pos);
        if (start == std::string::npos || start + 1 >= text.size()) {
            out.append(text, pos, text.size() - pos);
            break;
        }
        std::size_t end = text.find('}', start + 1);
        if (end == std::string::npos) {
            out.append(text, pos, text.size() - pos);
            break;
        }
        out.append(text, pos, start - pos);
        std::string key = text.substr(start + 1, end - start - 1);
        bool found = false;
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (values[i].first == key) {
                out += values[i].second;
                found = true;
                break;
            }
        }
        if (!found) out.append(text, start, end + 1 - start);
        pos = end + 1;
    }
    return out;
}

} // namespace i18nutil
} // namespace apex3

#endif
