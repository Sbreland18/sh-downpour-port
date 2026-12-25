#pragma once
// Host compatibility for builds other than Windows (Phase 6 milestone 6: Linux / Steam Deck).
// CMake force-includes this header into the port's own sources when not building for Windows
// (condemned2_port_target in runtime/CMakeLists.txt). It gives the handful of Win32 and MSVC CRT
// names the runtime uses for plain host services real POSIX implementations, so those call
// sites stay as they are on Windows. Anything with real OS behaviour behind it (files,
// threads, guest memory, the crash handler) goes through host_os.h / host_file.h instead.
// On Windows this header is empty.

#ifndef _WIN32

#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <x86intrin.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#ifndef MAX_PATH
#define MAX_PATH 4096
#endif
#ifndef INFINITE
#define INFINITE 0xFFFFFFFFu
#endif

inline int _stricmp(const char* a, const char* b) { return strcasecmp(a, b); }
inline int _strnicmp(const char* a, const char* b, size_t n) { return strncasecmp(a, b, n); }

// MSVC CRT names with plain C / POSIX equivalents.
inline uint16_t _byteswap_ushort(uint16_t v) { return __builtin_bswap16(v); }
inline uint32_t _byteswap_ulong(uint32_t v) { return __builtin_bswap32(v); }
inline uint64_t _byteswap_uint64(uint64_t v) { return __builtin_bswap64(v); }
inline void* _aligned_malloc(size_t size, size_t alignment)
{
    return std::aligned_alloc(alignment, (size + alignment - 1) / alignment * alignment);
}
inline void _aligned_free(void* p) { std::free(p); }
inline int localtime_s(struct tm* out, const time_t* t) { return localtime_r(t, out) != nullptr ? 0 : 1; }
inline int fopen_s(FILE** out, const char* path, const char* mode)
{
    *out = std::fopen(path, mode);
    return *out != nullptr ? 0 : 1;
}

// A spin-wait hint, as Windows' YieldProcessor.
inline void YieldProcessor() { _mm_pause(); }

// Sleep(ms), as Windows' (whole milliseconds).
inline void Sleep(uint32_t milliseconds)
{
    timespec ts{time_t(milliseconds / 1000), long(milliseconds % 1000) * 1000000L};
    while (nanosleep(&ts, &ts) != 0)
    {
    }
}

// Ends the process at once, as ExitProcess does for this runtime: other threads (the guest's)
// are still running and are ended with it. stdio streams (the log file) are flushed first.
[[noreturn]] inline void ExitProcess(unsigned code)
{
    std::fflush(nullptr);
    std::_Exit(int(code));
}

// QueryPerformanceCounter / Frequency: CLOCK_MONOTONIC in nanoseconds.
#if __has_include("WinAdapter.h")
#include "WinAdapter.h"
#else
union LARGE_INTEGER
{
    struct
    {
        uint32_t LowPart;
        int32_t HighPart;
    };
    int64_t QuadPart;
};
#endif
inline int QueryPerformanceFrequency(LARGE_INTEGER* frequency)
{
    frequency->QuadPart = 1000000000LL;
    return 1;
}
inline int QueryPerformanceCounter(LARGE_INTEGER* counter)
{
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    counter->QuadPart = int64_t(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
    return 1;
}

// The time of day as Windows' FILETIME: 100 ns units since 1601-01-01 UTC.
#if !__has_include("WinAdapter.h")
struct FILETIME
{
    uint32_t dwLowDateTime;
    uint32_t dwHighDateTime;
};
#endif
inline void GetSystemTimeAsFileTime(FILETIME* ft)
{
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    const uint64_t t = uint64_t(ts.tv_sec) * 10000000ULL + uint64_t(ts.tv_nsec) / 100 + 116444736000000000ULL;
    ft->dwLowDateTime = uint32_t(t);
    ft->dwHighDateTime = uint32_t(t >> 32);
}

#endif
