#ifndef APEX3_COMMON_PLATFORM_H
#define APEX3_COMMON_PLATFORM_H

#include <ctime>

namespace apex3 {
namespace platform {

// Common system abstraction: Windows and POSIX (Linux/macOS) code is gathered
// behind this small interface so the language and server layers remain
// platform-independent (Faz 18).

// Our own process ID (GetCurrentProcessId on Windows, getpid on POSIX).
// Used in temp directory names.
unsigned long processId();

// Sleeps for the given milliseconds (robust against EINTR / Windows intervals).
void sleepMs(int milliseconds);

// Monotonic clock in milliseconds. Uninterruptible and unaffected by clock
// changes: used for request duration and rate limiting.
// (Windows: GetTickCount64, POSIX: clock_gettime(CLOCK_MONOTONIC).)
long long monotonicMilliseconds();

// Bridges the gap between `localtime_s` (Windows) and `localtime_r` (POSIX).
// On failure `out` is zeroed.
void localTime(std::time_t now, std::tm& out);

// Name of the build target: "win64" / "win32" / "linux" / "macos" / "msys" /
// "posix". Shown on the info page (`Apex3 Info()`); each platform reports
// this value under its own name (Faz 18).
const char* name();

} // namespace platform
} // namespace apex3

#endif // APEX3_COMMON_PLATFORM_H
