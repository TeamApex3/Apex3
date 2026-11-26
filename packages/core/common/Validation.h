#ifndef APEX3_COMMON_VALIDATION_H
#define APEX3_COMMON_VALIDATION_H

#include <cctype>
#include <cstdlib>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace apex3 {
namespace validation {

// Shared, engine-independent validation primitives. Both the tree interpreter
// and the VM call these so `check.*` behaves identically in every mode.

inline bool isRequired(const std::string& value) {
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (!std::isspace(static_cast<unsigned char>(value[i]))) return true;
    }
    return false;
}

inline bool isEmail(const std::string& value) {
    std::size_t at = value.find('@');
    if (at == std::string::npos || at == 0 || at + 1 >= value.size()) return false;
    if (value.find('@', at + 1) != std::string::npos) return false;
    std::size_t dot = value.find('.', at + 1);
    return dot != std::string::npos && dot > at + 1 && dot + 1 < value.size();
}

inline bool isInt(const std::string& value) {
    if (value.empty()) return false;
    std::size_t pos = (value[0] == '-' || value[0] == '+') ? 1 : 0;
    if (pos >= value.size()) return false;
    for (; pos < value.size(); ++pos) {
        if (!std::isdigit(static_cast<unsigned char>(value[pos]))) return false;
    }
    return true;
}

inline bool isUrl(const std::string& value) {
    std::size_t scheme = value.find("://");
    if (scheme == std::string::npos || scheme < 4) return false;
    std::string name = value.substr(0, scheme);
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (!std::isalpha(static_cast<unsigned char>(name[i]))) return false;
    }
    std::size_t host = scheme + 3;
    return host < value.size() && value[host] != '/' && value[host] != ' ';
}

inline bool isNumber(const std::string& value, double& out) {
    if (value.empty()) return false;
    std::istringstream stream(value);
    stream >> out;
    return stream.eof() && !stream.fail();
}

inline bool inRange(const std::string& value, double min, double max) {
    double number = 0;
    if (isNumber(value, number)) return number >= min && number <= max;
    return static_cast<double>(value.size()) >= min &&
           static_cast<double>(value.size()) <= max;
}

inline bool matchesRegex(const std::string& value, const std::string& pattern) {
    try {
        std::regex re(pattern);
        return std::regex_search(value, re);
    } catch (...) {
        return false;
    }
}

inline bool isOneOf(const std::string& value,
                    const std::vector<std::string>& choices) {
    for (std::size_t i = 0; i < choices.size(); ++i) {
        if (choices[i] == value) return true;
    }
    return false;
}

// Rule syntax: "required", "min:3", "max:12", "regex:^a", "oneOf:a|b",
// "email", "int", "url", "range:1|9".
inline bool parseNonNegativeInt(const std::string& text, std::size_t& out) {
    if (text.empty()) return false;
    long long value = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
        value = value * 10 + (text[i] - '0');
        if (value > 1000000000LL) return false;
    }
    out = static_cast<std::size_t>(value);
    return true;
}

inline bool applyRule(const std::string& value, const std::string& rule) {
    std::size_t colon = rule.find(':');
    std::string name = colon == std::string::npos ? rule : rule.substr(0, colon);
    std::string arg = colon == std::string::npos ? std::string()
                                                 : rule.substr(colon + 1);
    if (name == "required") return isRequired(value);
    if (name == "email") return isEmail(value);
    if (name == "int") return isInt(value);
    if (name == "url") return isUrl(value);
    std::size_t limit = 0;
    if (name == "min") {
        return parseNonNegativeInt(arg, limit) && value.size() >= limit;
    }
    if (name == "max") {
        return parseNonNegativeInt(arg, limit) && value.size() <= limit;
    }
    if (name == "regex") return matchesRegex(value, arg);
    if (name == "oneOf") {
        std::vector<std::string> choices;
        std::size_t start = 0;
        for (;;) {
            std::size_t bar = arg.find('|', start);
            choices.push_back(arg.substr(start, bar == std::string::npos
                                                    ? std::string::npos
                                                    : bar - start));
            if (bar == std::string::npos) break;
            start = bar + 1;
        }
        return isOneOf(value, choices);
    }
    if (name == "range") {
        std::size_t bar = arg.find('|');
        if (bar == std::string::npos) return false;
        double min = 0, max = 0;
        if (!isNumber(arg.substr(0, bar), min)) return false;
        if (!isNumber(arg.substr(bar + 1), max)) return false;
        return inRange(value, min, max);
    }
    return false;
}

inline std::vector<bool> collect(const std::string& value,
                                 const std::vector<std::string>& rules) {
    std::vector<bool> out;
    out.reserve(rules.size());
    for (std::size_t i = 0; i < rules.size(); ++i)
        out.push_back(applyRule(value, rules[i]));
    return out;
}

} // namespace validation
} // namespace apex3

#endif // APEX3_COMMON_VALIDATION_H
