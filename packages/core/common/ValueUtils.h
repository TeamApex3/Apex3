#ifndef APEX3_COMMON_VALUEUTILS_H
#define APEX3_COMMON_VALUEUTILS_H

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numeric>
#include <regex>
#include <string>
#include <utility>
#include <vector>

// Pure value algorithms shared by the tree walker and the bytecode VM.
// Keeping them here guarantees byte-identical results for the convenience
// APIs (text.*, math.*, arr.*, csv.*) without duplicating logic per engine.

namespace apex3 {
namespace valueutils {

inline bool isWordChar(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c >= 128;
}

inline std::vector<std::string> words(const std::string& text) {
    std::vector<std::string> out;
    std::string current;
    for (std::size_t i = 0; i < text.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (isWordChar(c)) {
            // Split camelCase boundaries so snake()/camel() are useful on
            // identifiers as well as on separated words.
            bool boundary = !current.empty() && c >= 'A' && c <= 'Z' &&
                            !(current[current.size() - 1] >= 'A' &&
                              current[current.size() - 1] <= 'Z');
            if (boundary) {
                out.push_back(current);
                current.clear();
            }
            current += static_cast<char>(c);
        } else if (!current.empty()) {
            out.push_back(current);
            current.clear();
        }
    }
    if (!current.empty()) out.push_back(current);
    return out;
}

inline std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out;
    std::size_t start = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n' || text[i] == '\r') {
            out.push_back(text.substr(start, i - start));
            if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
            start = i + 1;
        }
    }
    if (start < text.size()) out.push_back(text.substr(start));
    return out;
}

inline std::string lowerAscii(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') out[i] = static_cast<char>(out[i] - 'A' + 'a');
    }
    return out;
}

inline std::string upperFirst(const std::string& value) {
    if (value.empty()) return value;
    std::string out = value;
    if (out[0] >= 'a' && out[0] <= 'z') out[0] = static_cast<char>(out[0] - 'a' + 'A');
    return out;
}

inline std::string camel(const std::string& text) {
    std::vector<std::string> parts = words(text);
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        std::string part = lowerAscii(parts[i]);
        out += i == 0 ? part : upperFirst(part);
    }
    return out;
}

inline std::string snake(const std::string& text) {
    std::vector<std::string> parts = words(text);
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i) out += '_';
        out += lowerAscii(parts[i]);
    }
    return out;
}

// Reverse Unicode code points, not raw bytes, so UTF-8 text stays valid.
inline std::string reverse(const std::string& text) {
    std::string out;
    for (std::size_t i = text.size(); i > 0;) {
        unsigned char c = static_cast<unsigned char>(text[i - 1]);
        std::size_t width = 1;
        if (c >= 0xF0) width = 4;
        else if (c >= 0xE0) width = 3;
        else if (c >= 0xC0) width = 2;
        if (width > i) width = 1;
        out.append(text, i - width, width);
        i -= width;
    }
    return out;
}

// Replaces each `{}` with the next argument; returns false on a count mismatch.
inline bool format(const std::string& pattern,
                   const std::vector<std::string>& args, std::string& out) {
    out.clear();
    std::size_t arg = 0;
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == '{' && i + 1 < pattern.size() && pattern[i + 1] == '}') {
            if (arg >= args.size()) return false;
            out += args[arg++];
            ++i;
        } else {
            out += pattern[i];
        }
    }
    return arg == args.size();
}

inline double sum(const std::vector<double>& values) {
    double result = 0;
    for (std::size_t i = 0; i < values.size(); ++i) result += values[i];
    return result;
}

inline double average(const std::vector<double>& values) {
    return values.empty() ? 0 : sum(values) / static_cast<double>(values.size());
}

inline double median(const std::vector<double>& values) {
    if (values.empty()) return 0;
    std::vector<double> sorted(values);
    std::sort(sorted.begin(), sorted.end());
    std::size_t n = sorted.size();
    if (n % 2) return sorted[n / 2];
    return (sorted[n / 2 - 1] + sorted[n / 2]) / 2;
}

// Population variance / standard deviation (empty set -> 0).
inline double variance(const std::vector<double>& values) {
    if (values.empty()) return 0;
    double mean = average(values);
    double total = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        double delta = values[i] - mean;
        total += delta * delta;
    }
    return total / static_cast<double>(values.size());
}

inline double stddev(const std::vector<double>& values) {
    return std::sqrt(variance(values));
}

// Linear-interpolation percentile; p is in [0, 100].
inline double percentile(const std::vector<double>& values, double p) {
    if (values.empty()) return 0;
    std::vector<double> sorted(values);
    std::sort(sorted.begin(), sorted.end());
    if (p <= 0) return sorted.front();
    if (p >= 100) return sorted.back();
    double pos = (static_cast<double>(sorted.size()) - 1) * (p / 100.0);
    std::size_t lo = static_cast<std::size_t>(pos);
    std::size_t hi = lo + 1 < sorted.size() ? lo + 1 : lo;
    double fraction = pos - static_cast<double>(lo);
    return sorted[lo] + (sorted[hi] - sorted[lo]) * fraction;
}

inline long long gcd(long long a, long long b) {
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    while (b) {
        long long t = a % b;
        a = b;
        b = t;
    }
    return a;
}

inline long long lcm(long long a, long long b) {
    if (a == 0 || b == 0) return 0;
    long long d = gcd(a, b);
    long long result = (a / d) * b;
    return result < 0 ? -result : result;
}

inline double roundTo(double value, int digits) {
    double factor = std::pow(10.0, static_cast<double>(digits));
    return std::round(value * factor) / factor;
}

// Capitalise the first ASCII letter of every word.
inline std::string title(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    bool startOfWord = true;
    for (std::size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (startOfWord && c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        startOfWord = !isWordChar(static_cast<unsigned char>(c));
        out += c;
    }
    return out;
}

// Count non-overlapping occurrences of a non-empty needle.
inline std::size_t countOccurrences(const std::string& text,
                                    const std::string& needle) {
    if (needle.empty()) return 0;
    std::size_t count = 0;
    std::size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::string::npos) {
        ++count;
        pos += needle.size();
    }
    return count;
}

// All full regex matches (captures excluded), in input order.
inline std::vector<std::string> regexMatches(const std::string& text,
                                             const std::string& pattern) {
    std::vector<std::string> out;
    try {
        std::regex re(pattern);
        std::sregex_iterator it(text.begin(), text.end(), re);
        std::sregex_iterator end;
        for (; it != end; ++it) out.push_back(it->str());
    } catch (...) {
        // Invalid patterns behave like 'no match' in check.regex as well.
    }
    return out;
}

// Stable uniqueness by canonical string representation.
inline std::vector<std::string> uniqueStrings(
    const std::vector<std::string>& values) {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (std::find(out.begin(), out.end(), values[i]) == out.end())
            out.push_back(values[i]);
    }
    return out;
}

inline std::vector<std::string> unionStrings(const std::vector<std::string>& a,
                                             const std::vector<std::string>& b) {
    std::vector<std::string> combined(a);
    combined.insert(combined.end(), b.begin(), b.end());
    return uniqueStrings(combined);
}

inline std::vector<std::string> intersectStrings(
    const std::vector<std::string>& a, const std::vector<std::string>& b) {
    std::vector<std::string> uniqueA = uniqueStrings(a);
    std::vector<std::string> out;
    for (std::size_t i = 0; i < uniqueA.size(); ++i) {
        if (std::find(b.begin(), b.end(), uniqueA[i]) != b.end())
            out.push_back(uniqueA[i]);
    }
    return out;
}

inline std::vector<std::string> diffStrings(const std::vector<std::string>& a,
                                            const std::vector<std::string>& b) {
    std::vector<std::string> uniqueA = uniqueStrings(a);
    std::vector<std::string> out;
    for (std::size_t i = 0; i < uniqueA.size(); ++i) {
        if (std::find(b.begin(), b.end(), uniqueA[i]) == b.end())
            out.push_back(uniqueA[i]);
    }
    return out;
}

inline std::vector<long long> range(long long from, long long to) {
    std::vector<long long> out;
    if (from >= to) return out;
    // Guard against absurd ranges overwhelming the process.
    if (to - from > 1000000) to = from + 1000000;
    out.reserve(static_cast<std::size_t>(to - from));
    for (long long v = from; v < to; ++v) out.push_back(v);
    return out;
}

// Deterministic Fisher-Yates permutation of [0, n); used by arr.shuffle.
inline std::vector<std::size_t> shuffledIndices(std::size_t n,
                                                unsigned int seed) {
    std::vector<std::size_t> out(n);
    for (std::size_t i = 0; i < n; ++i) out[i] = i;
    unsigned int state = seed ? seed : 0x9E3779B9u;
    for (std::size_t i = n; i > 1; --i) {
        state = state * 1664525u + 1013904223u;
        std::size_t j = static_cast<std::size_t>(state) % i;
        std::swap(out[i - 1], out[j]);
    }
    return out;
}

} // namespace valueutils
} // namespace apex3

#endif // APEX3_COMMON_VALUEUTILS_H
