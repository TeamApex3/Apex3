#ifndef APEX3_COMMON_CRON_H
#define APEX3_COMMON_CRON_H

#include <string>

namespace apex3 {
namespace cronutil {

// Accepts plain milliseconds ("500") or a suffixed duration ("500ms", "5s",
// "2m", "1h"). Shared by both engines so cron.every() cannot drift.
inline bool parseIntervalMs(const std::string& text, long long& out) {
    if (text.empty()) return false;
    std::size_t end = 0;
    while (end < text.size() && text[end] >= '0' && text[end] <= '9') ++end;
    if (end == 0) return false;
    long long value = 0;
    for (std::size_t i = 0; i < end; ++i) {
        value = value * 10 + (text[i] - '0');
        // The day cap applies to the final millisecond value, so no valid
        // suffix can make a larger digit sequence acceptable.
        if (value > 86400000LL) return false;
    }
    std::string suffix = text.substr(end);
    long long multiplier = 1;
    if (suffix.empty() || suffix == "ms") multiplier = 1;
    else if (suffix == "s") multiplier = 1000;
    else if (suffix == "m") multiplier = 60 * 1000;
    else if (suffix == "h") multiplier = 60 * 60 * 1000;
    else return false;
    out = value * multiplier;
    return out > 0 && out <= 86400000LL;
}

} // namespace cronutil
} // namespace apex3

#endif
