#ifndef APEX3_COMMON_SESSIONSTORE_H
#define APEX3_COMMON_SESSIONSTORE_H

#include <map>
#include <mutex>
#include <string>

namespace apex3 {
namespace sessionstore {

// Server-side session data keyed by the signed cookie's `_sid`. The cookie
// remains the session carrier; this store keeps larger/private values off the
// client while remaining dependency-free on every platform.
class Store {
public:
    bool get(const std::string& id, const std::string& key, std::string& out) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::map<std::string, std::map<std::string, std::string> >::iterator it =
            data_.find(id);
        if (it == data_.end()) return false;
        std::map<std::string, std::string>::iterator field =
            it->second.find(key);
        if (field == it->second.end()) return false;
        out = field->second;
        return true;
    }

    void set(const std::string& id, const std::string& key,
             const std::string& value) {
        std::lock_guard<std::mutex> lock(mutex_);
        data_[id][key] = value;
    }

    bool remove(const std::string& id, const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::map<std::string, std::map<std::string, std::string> >::iterator it =
            data_.find(id);
        if (it == data_.end()) return false;
        return it->second.erase(key) != 0;
    }

    void clear(const std::string& id) {
        std::lock_guard<std::mutex> lock(mutex_);
        data_.erase(id);
    }

private:
    std::map<std::string, std::map<std::string, std::string> > data_;
    std::mutex mutex_;
};

inline Store& scriptStore() {
    static Store store;
    return store;
}

} // namespace sessionstore
} // namespace apex3

#endif
