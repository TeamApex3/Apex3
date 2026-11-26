#ifndef APEX3_COMMON_CACHE_H
#define APEX3_COMMON_CACHE_H

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "common/Fs.h"

namespace apex3 {
namespace scriptcache {

// Process-wide TTL cache exposed as `cache.*` in both engines. Values are
// stored as opaque strings so scripts can cache serialized data; the script
// layer converts to/from its native value representation.
class Cache {
private:
    typedef std::chrono::steady_clock Clock;
    typedef Clock::time_point TimePoint;
    struct Entry {
        std::string value;
        TimePoint expiresAt;
    };

public:
    void set(const std::string& key, const std::string& value, int ttlSeconds) {
        std::lock_guard<std::mutex> lock(mutex_);
        Entry entry;
        entry.value = value;
        entry.expiresAt = ttlSeconds <= 0
                              ? TimePoint::max()
                              : Clock::now() +
                                    std::chrono::seconds(ttlSeconds);
        entries_[key] = entry;
    }

    bool get(const std::string& key, std::string& out) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::map<std::string, Entry>::iterator it = entries_.find(key);
        if (it == entries_.end()) return false;
        if (Clock::now() >= it->second.expiresAt) {
            entries_.erase(it);
            return false;
        }
        out = it->second.value;
        return true;
    }

    bool has(const std::string& key) {
        std::string ignored;
        return get(key, ignored);
    }

    bool remove(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        return entries_.erase(key) != 0;
    }

    void clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        entries_.clear();
    }

    // Snapshot the live entries to a deterministic JSON file:
    //   [["key","value",ttlSeconds], ...]
    // Keys are sorted; expired entries are skipped; the third field mirrors
    // cache.ttl() (-1 = no expiry). No absolute timestamps are written, so two
    // engines with the same state always produce byte-identical files.
    bool save(const std::string& path) {
        std::map<std::string, Entry> snapshot;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            TimePoint now = Clock::now();
            for (std::map<std::string, Entry>::iterator it = entries_.begin();
                 it != entries_.end(); ++it) {
                if (now >= it->second.expiresAt) continue;
                snapshot[it->first] = it->second;
            }
        }
        std::string text = "[";
        bool first = true;
        for (std::map<std::string, Entry>::iterator it = snapshot.begin();
             it != snapshot.end(); ++it) {
            if (!first) text += ',';
            first = false;
            int remaining = ttlOf(it->second);
            text += "[" + quote(it->first) + "," + quote(it->second.value) +
                    "," + std::to_string(remaining) + "]";
        }
        text += "]";
        return fs::writeFileBytes(path, text);
    }

    // Replace the cache only when the whole snapshot parses successfully; a
    // failed read or malformed file leaves the current entries untouched.
    bool load(const std::string& path) {
        std::string text;
        if (!fs::readFileBytes(path, text)) return false;
        std::map<std::string, Entry> loaded;
        if (!parseSnapshot(text, loaded)) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        entries_.swap(loaded);
        return true;
    }

    std::vector<std::string> keys() {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::string> out;
        for (std::map<std::string, Entry>::iterator it = entries_.begin();
             it != entries_.end(); ++it) {
            if (Clock::now() < it->second.expiresAt) out.push_back(it->first);
        }
        return out;
    }

    std::size_t size() { return keys().size(); }

    // -1 = no expiry, otherwise whole seconds remaining (0 = expired/absent).
    int ttl(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::map<std::string, Entry>::iterator it = entries_.find(key);
        if (it == entries_.end()) return 0;
        return ttlOf(it->second);
    }

    // Atomic read-modify-write for live counters. A missing key starts at 0;
    // an existing non-integer value is rejected instead of silently becoming 0.
    bool incr(const std::string& key, long long delta, long long& out) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::map<std::string, Entry>::iterator it = entries_.find(key);
        long long current = 0;
        if (it != entries_.end()) {
            if (Clock::now() >= it->second.expiresAt) {
                entries_.erase(it);
                it = entries_.end();
            } else if (!parseInteger(it->second.value, current)) {
                return false;
            }
        }
        current += delta;
        out = current;
        if (it == entries_.end()) {
            Entry entry;
            entry.value = std::to_string(current);
            entry.expiresAt = TimePoint::max();
            entries_[key] = entry;
        } else {
            it->second.value = std::to_string(current);
        }
        return true;
    }

    // ttl <= 0 removes the expiry, matching cache.set(key, value, 0).
    bool expire(const std::string& key, int ttlSeconds) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::map<std::string, Entry>::iterator it = entries_.find(key);
        if (it == entries_.end()) return false;
        if (Clock::now() >= it->second.expiresAt) {
            entries_.erase(it);
            return false;
        }
        it->second.expiresAt = ttlSeconds <= 0
                                   ? TimePoint::max()
                                   : Clock::now() +
                                         std::chrono::seconds(ttlSeconds);
        return true;
    }

private:
    // Remaining seconds for ttl()/snapshots, -1 for no expiry. Round *up* so a
    // still-live entry with less than a second left is never reported as 0:
    // 0 means "expired" in both contracts, and loading a 0 snapshot used to
    // turn a short-lived value into a permanent one.
    int ttlOf(const Entry& entry) const {
        if (entry.expiresAt == TimePoint::max()) return -1;
        TimePoint now = Clock::now();
        if (now >= entry.expiresAt) return 0;
        const std::chrono::milliseconds remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                entry.expiresAt - now);
        const long long seconds = (remaining.count() + 999) / 1000;
        return seconds > 0 ? static_cast<int>(seconds) : 1;
    }

    static int hexDigit(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    static std::string quote(const std::string& value) {
        static const char kHex[] = "0123456789abcdef";
        std::string out = "\"";
        for (std::size_t i = 0; i < value.size(); ++i) {
            unsigned char c = static_cast<unsigned char>(value[i]);
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out += kHex[(c >> 4) & 0x0F];
                    out += kHex[c & 0x0F];
                } else {
                    out += static_cast<char>(c);
                }
            }
        }
        out += '"';
        return out;
    }

    static void skipJsonSpace(const std::string& text, std::size_t& pos) {
        while (pos < text.size() &&
               (text[pos] == ' ' || text[pos] == '\t' ||
                text[pos] == '\n' || text[pos] == '\r'))
            ++pos;
    }

    static bool parseQuoted(const std::string& text, std::size_t& pos,
                            std::string& out) {
        if (pos >= text.size() || text[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < text.size() && text[pos] != '"') {
            char c = text[pos++];
            if (c != '\\') {
                out += c;
                continue;
            }
            if (pos >= text.size()) return false;
            char esc = text[pos++];
            switch (esc) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
                if (pos + 4 > text.size()) return false;
                int code = 0;
                for (int i = 0; i < 4; ++i) {
                    int digit = hexDigit(text[pos + i]);
                    if (digit < 0) return false;
                    code = code * 16 + digit;
                }
                pos += 4;
                if (code > 0xFF) return false;
                out += static_cast<char>(code);
                break;
            }
            default: return false;
            }
        }
        if (pos >= text.size()) return false;
        ++pos;
        return true;
    }

    static bool parseSnapshot(const std::string& text,
                              std::map<std::string, Entry>& out) {
        std::size_t pos = 0;
        skipJsonSpace(text, pos);
        if (pos >= text.size() || text[pos++] != '[') return false;
        skipJsonSpace(text, pos);
        if (pos < text.size() && text[pos] == ']') {
            ++pos;
        } else {
            while (true) {
                skipJsonSpace(text, pos);
                if (pos >= text.size() || text[pos++] != '[') return false;
                skipJsonSpace(text, pos);
                std::string key;
                if (!parseQuoted(text, pos, key)) return false;
                skipJsonSpace(text, pos);
                if (pos >= text.size() || text[pos++] != ',') return false;
                skipJsonSpace(text, pos);
                std::string value;
                if (!parseQuoted(text, pos, value)) return false;
                skipJsonSpace(text, pos);
                if (pos >= text.size() || text[pos++] != ',') return false;
                skipJsonSpace(text, pos);
                std::size_t numberStart = pos;
                if (pos < text.size() && (text[pos] == '-' || text[pos] == '+')) ++pos;
                if (pos >= text.size() || text[pos] < '0' || text[pos] > '9')
                    return false;
                while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
                int remaining = std::atoi(
                    text.substr(numberStart, pos - numberStart).c_str());
                skipJsonSpace(text, pos);
                if (pos >= text.size() || text[pos++] != ']') return false;
                Entry entry;
                entry.value = value;
                if (remaining < 0) {
                    // -1 is the documented "no expiry" marker.
                    entry.expiresAt = TimePoint::max();
                } else if (remaining == 0) {
                    // 0 means already expired: do not resurrect it on load.
                    continue;
                } else {
                    entry.expiresAt =
                        Clock::now() + std::chrono::seconds(remaining);
                }
                out[key] = entry;
                skipJsonSpace(text, pos);
                if (pos < text.size() && text[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (pos < text.size() && text[pos] == ']') {
                    ++pos;
                    break;
                }
                return false;
            }
        }
        skipJsonSpace(text, pos);
        return pos == text.size();
    }

    static bool parseInteger(const std::string& text, long long& out) {
        if (text.empty()) return false;
        errno = 0;
        char* end = NULL;
        long long value = std::strtoll(text.c_str(), &end, 10);
        if (errno == ERANGE || end == text.c_str() || *end != '\0') return false;
        out = value;
        return true;
    }

    std::map<std::string, Entry> entries_;
    std::mutex mutex_;
};

inline Cache& scriptCache() {
    static Cache instance;
    return instance;
}

} // namespace scriptcache
} // namespace apex3

#endif // APEX3_COMMON_CACHE_H
