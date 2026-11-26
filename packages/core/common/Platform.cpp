#include "common/Platform.h"

#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#endif

namespace apex3 {
namespace platform {

unsigned long processId() {
#ifdef _WIN32
    return static_cast<unsigned long>(::GetCurrentProcessId());
#else
    return static_cast<unsigned long>(::getpid());
#endif
}

void sleepMs(int milliseconds) {
    if (milliseconds <= 0) return;
#ifdef _WIN32
    ::Sleep(static_cast<DWORD>(milliseconds));
#else
    struct timespec remaining;
    remaining.tv_sec = milliseconds / 1000;
    remaining.tv_nsec =
        static_cast<long>((milliseconds % 1000) * 1000000L);
    // Previously slept time is returned (EINTR): continue with remaining time.
    while (::nanosleep(&remaining, &remaining) != 0) {
    }
#endif
}

long long monotonicMilliseconds() {
#ifdef _WIN32
    return static_cast<long long>(::GetTickCount64());
#else
    struct timespec ts;
    if (::clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return static_cast<long long>(ts.tv_sec) * 1000LL +
           static_cast<long long>(ts.tv_nsec / 1000000L);
#endif
}

void localTime(std::time_t now, std::tm& out) {
#ifdef _WIN32
    if (::localtime_s(&out, &now) != 0) {
        std::memset(&out, 0, sizeof(out));
    }
#else
    if (::localtime_r(&now, &out) == NULL) {
        std::memset(&out, 0, sizeof(out));
    }
#endif
}

const char* name() {
#if defined(_WIN64)
    return "win64";
#elif defined(_WIN32)
    return "win32";
#elif defined(__linux__)
    return "linux";
#elif defined(__APPLE__)
    return "macos";
#elif defined(__MSYS__) || defined(__CYGWIN__)
    // MSYS2/Cygwin: POSIX arayuzleri kullanilir, ikili Windows PE'dir; bu
    // yuzden kendi adiyla anilir ("linux" demek yanlis olurdu).
    return "msys";
#else
    return "posix";
#endif
}

} // namespace platform
} // namespace apex3
