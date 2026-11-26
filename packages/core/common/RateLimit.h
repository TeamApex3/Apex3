#ifndef APEX3_COMMON_RATELIMIT_H
#define APEX3_COMMON_RATELIMIT_H

#include <chrono>
#include <map>
#include <mutex>
#include <string>

namespace apex3 {
namespace ratelimit {

// Fixed-window counter used by the script-level `rate.limit()` API. It is
// deliberately separate from the server's per-IP RateLimiter: scripts key on
// arbitrary strings (user id, API token, form name...), not on client IP.
class KeyedLimiter {
public:
    bool allow(const std::string& key, int limit, int windowSeconds) {
        if (limit <= 0 || windowSeconds <= 0) return true;
        const long long now = static_cast<long long>(
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                .count());
        std::lock_guard<std::mutex> lock(mutex_);
        Bucket& bucket = buckets_[key];
        if (now - bucket.windowStart >= windowSeconds) {
            bucket.windowStart = now;
            bucket.count = 0;
        }
        if (bucket.count >= limit) return false;
        ++bucket.count;
        return true;
    }

    int count(const std::string& key, int windowSeconds) {
        const long long now = static_cast<long long>(
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                .count());
        std::lock_guard<std::mutex> lock(mutex_);
        std::map<std::string, Bucket>::iterator it = buckets_.find(key);
        if (it == buckets_.end()) return 0;
        if (now - it->second.windowStart >= windowSeconds) return 0;
        return it->second.count;
    }

    // Alias used by `rate.peek()`; does not consume a token.
    int peek(const std::string& key, int windowSeconds) {
        return count(key, windowSeconds);
    }

    bool clear(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        return buckets_.erase(key) != 0;
    }

private:
    struct Bucket {
        long long windowStart = 0;
        int count = 0;
    };
    std::map<std::string, Bucket> buckets_;
    std::mutex mutex_;
};

inline KeyedLimiter& scriptLimiter() {
    static KeyedLimiter limiter;
    return limiter;
}

} // namespace ratelimit
} // namespace apex3

#endif
