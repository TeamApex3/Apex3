#ifndef APEX3_COMMON_TIMEUTILS_H
#define APEX3_COMMON_TIMEUTILS_H

#include <cstring>
#include <ctime>
#include <string>
#include <vector>

// Shared date/time helpers for the `clock.*` convenience APIs. Both engines
// call these directly so the observable results stay byte-identical.
namespace apex3 {
namespace timeutils {

// Parses `text` with a small strftime-compatible subset (%Y %m %d %H %M %S).
// Returns false on a mismatch or when a field is out of range.
inline bool parse(const std::string& text, const std::string& format,
                  std::time_t& out) {
    std::tm parsed;
    std::memset(&parsed, 0, sizeof(parsed));
    parsed.tm_isdst = -1;
    std::size_t ti = 0;
    std::size_t fi = 0;
    while (fi < format.size()) {
        if (format[fi] == '%' && fi + 1 < format.size()) {
            char code = format[fi + 1];
            fi += 2;
            int digits = (code == 'Y') ? 4 : 2;
            long long value = 0;
            int read = 0;
            while (read < digits && ti < text.size() && text[ti] >= '0' &&
                   text[ti] <= '9') {
                value = value * 10 + (text[ti] - '0');
                ++ti;
                ++read;
            }
            if (read != digits) return false;
            switch (code) {
            case 'Y': parsed.tm_year = static_cast<int>(value) - 1900; break;
            case 'm': parsed.tm_mon = static_cast<int>(value) - 1; break;
            case 'd': parsed.tm_mday = static_cast<int>(value); break;
            case 'H': parsed.tm_hour = static_cast<int>(value); break;
            case 'M': parsed.tm_min = static_cast<int>(value); break;
            case 'S': parsed.tm_sec = static_cast<int>(value); break;
            default: return false;
            }
            continue;
        }
        if (ti >= text.size() || text[ti] != format[fi]) return false;
        ++ti;
        ++fi;
    }
    if (ti != text.size()) return false;
    std::time_t result = std::mktime(&parsed);
    if (result == static_cast<std::time_t>(-1)) return false;
    out = result;
    return true;
}

inline bool parseDefault(const std::string& text, std::time_t& out) {
    return parse(text, "%Y-%m-%d %H:%M:%S", out);
}

// Accepts both the default local format and the ISO UTC form emitted by iso().
inline bool parseFlexible(const std::string& text, std::time_t& out) {
    if (parseDefault(text, out)) return true;
    if (text.size() == 20 && text[10] == 'T' && text[19] == 'Z')
        return parseDefault(text.substr(0, 10) + " " + text.substr(11, 8), out);
    return false;
}

inline std::string format(std::time_t t, const std::string& pattern) {
    std::tm* local = std::localtime(&t);
    if (!local) return std::string();
    std::vector<char> buffer(128);
    if (std::strftime(buffer.data(), buffer.size(), pattern.c_str(), local) == 0)
        return std::string();
    return std::string(buffer.data());
}

inline std::string formatDefault(std::time_t t) {
    return format(t, "%Y-%m-%d %H:%M:%S");
}

inline long long diff(std::time_t a, std::time_t b) {
    return static_cast<long long>(b) - static_cast<long long>(a);
}

// `unit` accepts s/m/h/d. Returns false for an unknown unit.
inline bool add(std::time_t t, long long amount, const std::string& unit,
                std::time_t& out) {
    long long seconds = amount;
    if (unit == "s" || unit == "sec" || unit == "second") seconds = amount;
    else if (unit == "m" || unit == "min" || unit == "minute") seconds = amount * 60;
    else if (unit == "h" || unit == "hour") seconds = amount * 3600;
    else if (unit == "d" || unit == "day") seconds = amount * 86400;
    else return false;
    out = static_cast<std::time_t>(static_cast<long long>(t) + seconds);
    return true;
}

// 0 = Sunday ... 6 = Saturday.
inline int weekday(std::time_t t) {
    std::tm* local = std::localtime(&t);
    return local ? local->tm_wday : -1;
}

// ISO 8601 in UTC, e.g. "2026-11-21T12:34:56Z".
inline std::string iso(std::time_t t) {
    std::tm* utc = std::gmtime(&t);
    if (!utc) return std::string();
    std::vector<char> buffer(64);
    if (std::strftime(buffer.data(), buffer.size(), "%Y-%m-%dT%H:%M:%SZ", utc) == 0)
        return std::string();
    return std::string(buffer.data());
}

} // namespace timeutils
} // namespace apex3

#endif // APEX3_COMMON_TIMEUTILS_H
