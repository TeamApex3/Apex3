#ifndef APEX3_COMMON_TIMER_H
#define APEX3_COMMON_TIMER_H

#include <chrono>
#include <map>
#include <mutex>
#include <string>

// Process-wide labels for log.time() / log.timeEnd(). `stop` removes the label
// so a stale timer can never be measured twice by two different requests.

namespace apex3 {
namespace scripttimer {

class TimerRegistry {
public:
    void start(const std::string& label) {
        std::lock_guard<std::mutex> lock(mutex_);
        starts_[label] = Clock::now();
    }

    // -1 = label not running. Otherwise whole elapsed milliseconds.
    long long stop(const std::string& label) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::map<std::string, TimePoint>::iterator it = starts_.find(label);
        if (it == starts_.end()) return -1;
        long long ms = static_cast<long long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() -
                                                                  it->second)
                .count());
        starts_.erase(it);
        return ms;
    }

private:
    typedef std::chrono::steady_clock Clock;
    typedef Clock::time_point TimePoint;
    std::map<std::string, TimePoint> starts_;
    std::mutex mutex_;
};

inline TimerRegistry& scriptTimers() {
    static TimerRegistry instance;
    return instance;
}

} // namespace scripttimer
} // namespace apex3

#endif // APEX3_COMMON_TIMER_H
