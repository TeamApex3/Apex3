#ifndef APEX3_COMMON_CSV_H
#define APEX3_COMMON_CSV_H

#include <sstream>
#include <string>
#include <vector>

namespace apex3 {
namespace csv {

// RFC 4180-style parser: quoted fields may contain commas, newlines and
// doubled quotes. Unquoted fields are trimmed of surrounding whitespace.
inline std::vector<std::vector<std::string> > parse(const std::string& text) {
    std::vector<std::vector<std::string> > rows;
    std::vector<std::string> row;
    std::string field;
    bool quoted = false;
    bool started = false;

    for (std::size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (quoted) {
            if (c == '"') {
                if (i + 1 < text.size() && text[i + 1] == '"') {
                    field += '"';
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                field += c;
            }
            continue;
        }
        if (c == '"' && !started) {
            quoted = true;
            started = true;
        } else if (c == ',') {
            row.push_back(field);
            field.clear();
            started = false;
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
            row.push_back(field);
            rows.push_back(row);
            row.clear();
            field.clear();
            started = false;
        } else {
            field += c;
            started = true;
        }
    }
    if (quoted || started || !field.empty() || !row.empty()) {
        row.push_back(field);
        rows.push_back(row);
    }
    return rows;
}

inline std::string field(const std::string& value) {
    if (value.find_first_of(",\"\r\n") == std::string::npos) return value;
    std::string out = "\"";
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '"') out += '"';
        out += value[i];
    }
    out += '"';
    return out;
}

inline std::string stringify(const std::vector<std::vector<std::string> >& rows) {
    std::ostringstream out;
    for (std::size_t r = 0; r < rows.size(); ++r) {
        for (std::size_t c = 0; c < rows[r].size(); ++c) {
            if (c) out << ',';
            out << field(rows[r][c]);
        }
        if (r + 1 < rows.size()) out << "\r\n";
    }
    return out.str();
}

} // namespace csv
} // namespace apex3

#endif // APEX3_COMMON_CSV_H
