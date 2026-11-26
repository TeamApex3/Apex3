#ifndef APEX3_COMMON_APIEXTRAUTILS_H
#define APEX3_COMMON_APIEXTRAUTILS_H

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <regex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "Fs.h"
#include "RequestUtils.h"
#include "UrlUtils.h"

namespace apex3 {
namespace apiextra {

inline std::vector<std::string> splitSegments(const std::string& value) {
    std::vector<std::string> out;
    std::string current;
    for (std::size_t i = 0; i < value.size(); ++i) {
        const char c = value[i];
        if (c == '/' || c == '\\') {
            if (!current.empty() && current != ".") out.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    if (!current.empty() && current != ".") out.push_back(current);
    return out;
}

inline std::string joinSegments(const std::vector<std::string>& parts,
                                bool absolute) {
    std::string out;
    if (absolute) out += '/';
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i) out += '/';
        out += parts[i];
    }
    return out;
}

inline bool pathIsAbsolute(const std::string& path) {
    if (!path.empty() && (path[0] == '/' || path[0] == '\\')) return true;
    return path.size() >= 2 && std::isalpha(static_cast<unsigned char>(path[0])) &&
           path[1] == ':';
}

inline std::string pathRelative(const std::string& from,
                                const std::string& to) {
    const bool fromAbs = pathIsAbsolute(from);
    const bool toAbs = pathIsAbsolute(to);
    if (fromAbs != toAbs) return to;

    std::vector<std::string> a = splitSegments(from);
    std::vector<std::string> b = splitSegments(to);
    if (fromAbs && toAbs) {
        const std::string adrive = a.empty() ? std::string() : a[0];
        const std::string bdrive = b.empty() ? std::string() : b[0];
        if (!adrive.empty() && adrive.size() >= 2 && adrive[1] == ':' &&
            !bdrive.empty() && bdrive.size() >= 2 && bdrive[1] == ':' &&
            std::tolower(static_cast<unsigned char>(adrive[0])) !=
                std::tolower(static_cast<unsigned char>(bdrive[0]))) {
            return to;
        }
        if (!a.empty() && a[0].size() >= 2 && a[0][1] == ':') a.erase(a.begin());
        if (!b.empty() && b[0].size() >= 2 && b[0][1] == ':') b.erase(b.begin());
    }

    std::size_t common = 0;
    while (common < a.size() && common < b.size() && a[common] == b[common])
        ++common;
    std::vector<std::string> result;
    for (std::size_t i = common; i < a.size(); ++i) result.push_back("..");
    for (std::size_t i = common; i < b.size(); ++i) result.push_back(b[i]);
    return result.empty() ? std::string(".") : joinSegments(result, false);
}

inline std::string pathSeparator() {
#ifdef _WIN32
    return "\\";
#else
    return "/";
#endif
}

inline std::string urlJoin(const std::string& base, const std::string& relative) {
    if (relative.empty()) return base;
    if (relative.find("://") != std::string::npos || relative.compare(0, 2, "//") == 0)
        return relative;
    if (relative[0] == '?' || relative[0] == '#') {
        const std::size_t cut = base.find_first_of("?#");
        return (cut == std::string::npos ? base : base.substr(0, cut)) + relative;
    }

    std::string clean = base;
    const std::size_t cut = clean.find_first_of("?#");
    if (cut != std::string::npos) clean = clean.substr(0, cut);
    const std::size_t baseScheme = clean.find("://");
    const std::size_t basePath =
        baseScheme == std::string::npos ? 0 : clean.find('/', baseScheme + 3);
    const std::size_t dirSlash =
        baseScheme == std::string::npos || basePath != std::string::npos
            ? clean.find_last_of('/')
            : std::string::npos;
    const std::string prefix = dirSlash == std::string::npos
        ? clean + "/" : clean.substr(0, dirSlash + 1);
    std::string combined;
    if (relative[0] == '/') {
        // Root-relative references replace the base path, not just its last
        // segment: url.join('http://x/a/b', '/c') -> 'http://x/c'.
        const std::string origin = baseScheme == std::string::npos
            ? std::string()
            : (basePath == std::string::npos ? clean
                                             : clean.substr(0, basePath));
        combined = origin + relative;
    } else {
        combined = prefix + relative;
    }

    const std::size_t scheme = combined.find("://");
    const std::size_t pathStart = scheme == std::string::npos
        ? 0 : combined.find('/', scheme + 3);
    const std::string head = pathStart == std::string::npos
        ? combined : combined.substr(0, pathStart);
    const std::string tail = pathStart == std::string::npos
        ? std::string() : combined.substr(pathStart);
    std::vector<std::string> segments = splitSegments(tail);
    std::vector<std::string> normalized;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (segments[i] == "..") {
            if (!normalized.empty()) normalized.pop_back();
        } else {
            normalized.push_back(segments[i]);
        }
    }
    return head + joinSegments(normalized, !tail.empty() && tail[0] == '/');
}

inline std::string encodeQuery(
    const std::vector<std::pair<std::string, std::string> >& pairs) {
    std::string out;
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        if (i) out += '&';
        out += urlutils::encode(pairs[i].first, true);
        out += '=';
        out += urlutils::encode(pairs[i].second, true);
    }
    return out;
}

inline bool acceptsMime(const std::string& acceptHeader, const std::string& type) {
    if (acceptHeader.empty() || type.empty()) return false;
    std::string wanted = type;
    std::transform(wanted.begin(), wanted.end(), wanted.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::size_t start = 0;
    while (start <= acceptHeader.size()) {
        const std::size_t comma = acceptHeader.find(',', start);
        std::string part = acceptHeader.substr(
            start, comma == std::string::npos ? std::string::npos : comma - start);
        start = comma == std::string::npos ? acceptHeader.size() + 1 : comma + 1;
        std::string params;
        const std::size_t semi = part.find(';');
        if (semi != std::string::npos) {
            params = part.substr(semi + 1);
            part = part.substr(0, semi);
        }
        part.erase(std::remove_if(part.begin(), part.end(),
                                  [](unsigned char c) { return std::isspace(c) != 0; }),
                   part.end());
        std::transform(part.begin(), part.end(), part.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::transform(params.begin(), params.end(), params.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const std::size_t qpos = params.find("q=");
        if (qpos != std::string::npos) {
            const std::string qvalue = params.substr(qpos + 2);
            char* end = NULL;
            const double quality = std::strtod(qvalue.c_str(), &end);
            if (end != qvalue.c_str() && quality <= 0.0) continue;
        }
        if (part == "*/*" || part == wanted) return true;
        if (wanted.find('/') != std::string::npos &&
            part == wanted.substr(0, wanted.find('/')) + "/*")
            return true;
    }
    return false;
}

inline bool isJsonContentType(const std::string& contentType) {
    std::string value = contentType;
    const std::size_t semi = value.find(';');
    if (semi != std::string::npos) value = value.substr(0, semi);
    value.erase(std::remove_if(value.begin(), value.end(),
                               [](unsigned char c) { return std::isspace(c) != 0; }),
                value.end());
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (value == "application/json") return true;
    return value.size() >= 5 &&
           value.compare(value.size() - 5, 5, "+json") == 0;
}

inline std::string contentDispositionName(const std::string& name) {
    std::string out;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        if (c == '"' || c == '\\' || c == ';' || c < 0x20 || c == 0x7f)
            out += '_';
        else
            out += static_cast<char>(c);
    }
    return out;
}

inline std::string jsonPretty(const std::string& text) {
    std::string out;
    int depth = 0;
    bool inString = false;
    bool escaped = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (inString) {
            out += c;
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') inString = false;
            continue;
        }
        if (c == '"') {
            inString = true;
            out += c;
        } else if (c == '{' || c == '[') {
            std::size_t next = i + 1;
            while (next < text.size() && std::isspace(static_cast<unsigned char>(text[next])))
                ++next;
            out += c;
            if (next < text.size() && text[next] != '}' && text[next] != ']') {
                ++depth;
                out += '\n';
                out.append(static_cast<std::size_t>(depth) * 2, ' ');
            }
        } else if (c == '}' || c == ']') {
            if (!out.empty() && out[out.size() - 1] != '{' && out[out.size() - 1] != '[') {
                depth = depth > 0 ? depth - 1 : 0;
                out += '\n';
                out.append(static_cast<std::size_t>(depth) * 2, ' ');
            }
            out += c;
        } else if (c == ',') {
            out += c;
            out += '\n';
            out.append(static_cast<std::size_t>(depth) * 2, ' ');
        } else if (c == ':') {
            out += ": ";
        } else if (std::isspace(static_cast<unsigned char>(c))) {
            // Serialized JSON has no significant whitespace outside strings.
        } else {
            out += c;
        }
    }
    return out;
}

inline bool regexMatches(const std::string& text, const std::string& pattern,
                         std::vector<std::string>& groups, std::string& error) {
    try {
        std::regex re(pattern);
        std::smatch match;
        if (!std::regex_search(text, match, re)) return false;
        for (std::size_t i = 0; i < match.size(); ++i)
            groups.push_back(match[i].str());
        return true;
    } catch (const std::regex_error& e) {
        error = e.what();
        return false;
    }
}

inline bool regexReplace(const std::string& text, const std::string& pattern,
                         const std::string& replacement, std::string& out,
                         std::string& error) {
    try {
        std::regex re(pattern);
        out = std::regex_replace(text, re, replacement);
        return true;
    } catch (const std::regex_error& e) {
        error = e.what();
        return false;
    }
}

inline bool regexSplit(const std::string& text, const std::string& pattern,
                       std::vector<std::string>& parts, std::string& error) {
    try {
        std::regex re(pattern);
        std::sregex_token_iterator it(text.begin(), text.end(), re, -1);
        std::sregex_token_iterator end;
        for (; it != end; ++it) parts.push_back(it->str());
        return true;
    } catch (const std::regex_error& e) {
        error = e.what();
        return false;
    }
}

inline bool fsSafeWrite(const std::string& path, const std::string& data) {
    if (!fs::isSafeRelativePath(path)) return false;
    const std::string parent = fs::parent(path);
    if (!parent.empty() && !fs::createDirectories(parent)) return false;
    return fs::writeFileBytes(path, data);
}

// SQL identifiers are caller-controlled table/column names, so restrict them to
// a strict ASCII shape before building a statement. Prevents injection through
// db.upsert()'s convenience signature.
inline bool isSafeSqlIdentifier(const std::string& name) {
    if (name.empty()) return false;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        if (!(std::isalnum(c) || c == '_')) return false;
    }
    return true;
}

// `INSERT OR REPLACE` is the SQLite spelling used by the embedded driver. The
// statement is deterministic so the tree walker and the VM always issue the
// exact same SQL (and therefore produce identical diagnostics).
inline std::string upsertSql(const std::string& table,
                             const std::vector<std::string>& columns) {
    std::string sql = "INSERT OR REPLACE INTO " + table + " (";
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (i) sql += ',';
        sql += columns[i];
    }
    sql += ") VALUES (";
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (i) sql += ',';
        sql += '?';
    }
    sql += ')';
    return sql;
}

// Comparison used by arr.sortBy/min/max: numbers compare numerically, all
// other values compare by their generated string. Both engines stringify
// through their own engine but feed this shared comparator.
inline int compareText(const std::string& a, const std::string& b) {
    return a < b ? -1 : (a > b ? 1 : 0);
}

} // namespace apiextra
} // namespace apex3

#endif // APEX3_COMMON_APIEXTRAUTILS_H
