#ifndef APEX3_COMMON_SESSIONSTORE_H
#define APEX3_COMMON_SESSIONSTORE_H

#include <chrono>
#include <cstddef>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace apex3 {
namespace sessionstore {

// Server-side session data keyed by the signed cookie's `_sid`. The cookie
// remains the session carrier; this store keeps larger/private values off the
// client while remaining dependency-free on every platform.
//
// Entries expire with the session cookie's max-age (default: one day) and are
// reaped on access. A hard entry cap stops an anonymous visitor from growing
// the process without bound.
class Store {
public:
    explicit Store(int ttlSeconds = 86400, std::size_t maxEntries = 10000)
        : ttl_(std::chrono::seconds(ttlSeconds > 0 ? ttlSeconds : 1)),
          maxEntries_(maxEntries > 0 ? maxEntries : 1) {}

    bool get(const std::string& id, const std::string& key, std::string& out) {
        std::lock_guard<std::mutex> lock(mutex_);
        reapLocked();
        std::map<std::string, Session>::iterator it = data_.find(id);
        if (it == data_.end()) return false;
        std::map<std::string, std::string>::iterator field =
            it->second.fields.find(key);
        if (field == it->second.fields.end()) return false;
        out = field->second;
        touchLocked(it->second);
        return true;
    }

    void set(const std::string& id, const std::string& key,
             const std::string& value) {
        std::lock_guard<std::mutex> lock(mutex_);
        reapLocked();
        std::map<std::string, Session>::iterator it = data_.find(id);
        if (it == data_.end() && data_.size() >= maxEntries_) {
            // Evict the entry closest to expiry (the least recently touched
            // one when entries use the same TTL) before accepting a new id.
            std::map<std::string, Session>::iterator victim = data_.end();
            for (std::map<std::string, Session>::iterator cur = data_.begin();
                 cur != data_.end(); ++cur) {
                if (victim == data_.end() ||
                    cur->second.expiresAt < victim->second.expiresAt) {
                    victim = cur;
                }
            }
            if (victim != data_.end()) data_.erase(victim);
        }
        Session& session = data_[id];
        session.fields[key] = value;
        touchLocked(session);
    }

    bool remove(const std::string& id, const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        reapLocked();
        std::map<std::string, Session>::iterator it = data_.find(id);
        if (it == data_.end()) return false;
        return it->second.fields.erase(key) != 0;
    }

    void clear(const std::string& id) {
        std::lock_guard<std::mutex> lock(mutex_);
        data_.erase(id);
    }

    std::size_t reap() {
        std::lock_guard<std::mutex> lock(mutex_);
        return reapLocked();
    }

    std::size_t size() {
        std::lock_guard<std::mutex> lock(mutex_);
        reapLocked();
        return data_.size();
    }

    std::vector<std::string> keys() {
        std::lock_guard<std::mutex> lock(mutex_);
        reapLocked();
        std::vector<std::string> out;
        for (std::map<std::string, Session>::const_iterator it = data_.begin();
             it != data_.end(); ++it)
            out.push_back(it->first);
        return out;
    }

private:
    typedef std::chrono::steady_clock Clock;
    typedef Clock::time_point TimePoint;

    struct Session {
        std::map<std::string, std::string> fields;
        TimePoint expiresAt = TimePoint::max();
    };

    void touchLocked(Session& session) {
        session.expiresAt = Clock::now() + ttl_;
    }

    std::size_t reapLocked() {
        const TimePoint now = Clock::now();
        std::size_t removed = 0;
        for (std::map<std::string, Session>::iterator it = data_.begin();
             it != data_.end();) {
            if (now >= it->second.expiresAt) {
                data_.erase(it++);
                ++removed;
            } else {
                ++it;
            }
        }
        return removed;
    }

    std::map<std::string, Session> data_;
    std::chrono::milliseconds ttl_;
    std::size_t maxEntries_;
    std::mutex mutex_;
};

inline Store& scriptStore() {
    static Store store;
    return store;
}

} // namespace sessionstore
} // namespace apex3

#endif
