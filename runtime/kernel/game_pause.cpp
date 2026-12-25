#include "game_pause.h"
#include "log.h"

#ifdef _WIN32
#include <intrin.h>
#else
#include <x86intrin.h>
#endif

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

namespace
{
    using Clock = std::chrono::steady_clock;

    std::mutex g_mutex;
    bool g_paused = false;        // the clocks are stopped: g_pause_reason or g_stop_reason
    bool g_pause_reason = false, g_stop_reason = false;
    std::atomic<bool> g_stopped_flag{false};
    std::atomic<bool> g_paused_flag{false};
    uint64_t g_pause_tsc = 0;   // at the start of the current pause
    Clock::time_point g_pause_time;
    uint64_t g_paused_tsc = 0;  // completed pauses
    Clock::duration g_paused_time{};
    const Clock::time_point g_start = Clock::now();

    // Paused TSC ticks / steady time up to `now`, the current pause included (g_mutex held).
    uint64_t PausedTsc(uint64_t now)
    {
        return g_paused_tsc + (g_paused ? now - g_pause_tsc : 0);
    }
    Clock::duration PausedTime(Clock::time_point now)
    {
        return g_paused_time + (g_paused ? now - g_pause_time : Clock::duration{});
    }
}

namespace Kernel
{
    // Stops or restarts the clocks when the reasons change (g_mutex held).
    static void UpdateClocks(const char* what)
    {
        const bool paused = g_pause_reason || g_stop_reason;
        if (paused == g_paused)
            return;
        const uint64_t tsc = __rdtsc();
        const Clock::time_point now = Clock::now();
        if (paused)
        {
            g_pause_tsc = tsc;
            g_pause_time = now;
            LOG_KERNEL(INFO, "Game clocks stopped (%s)", what);
        }
        else
        {
            g_paused_tsc += tsc - g_pause_tsc;
            g_paused_time += now - g_pause_time;
            LOG_KERNEL(INFO, "Game clocks restarted after %.1f s stopped (%.1f s in all; %s)",
                       std::chrono::duration<double>(now - g_pause_time).count(), std::chrono::duration<double>(g_paused_time).count(), what);
        }
        g_paused = paused;
    }

    void SetGamePaused(bool paused)
    {
        std::lock_guard lock(g_mutex);
        if (paused == g_pause_reason)
            return;
        g_pause_reason = paused;
        UpdateClocks(paused ? "window not focused" : "window focused");
        g_paused_flag = paused;
    }

    void SetClocksStopped(bool stopped)
    {
        std::lock_guard lock(g_mutex);
        if (stopped == g_stop_reason)
            return;
        g_stop_reason = stopped;
        UpdateClocks(stopped ? "Photo Mode on" : "Photo Mode off");
        g_stopped_flag = stopped;
    }

    bool ClocksStopped()
    {
        return g_stopped_flag.load();
    }

    bool GamePaused()
    {
        return g_paused_flag.load();
    }

    void WaitWhileGamePaused()
    {
        while (g_paused_flag.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    uint64_t HostTscHz()
    {
        static const uint64_t hz = [] {
            const Clock::time_point c0 = Clock::now();
            const uint64_t t0 = __rdtsc();
            Clock::time_point c1;
            do
                c1 = Clock::now();
            while (c1 - c0 < std::chrono::milliseconds(20));
            const uint64_t t1 = __rdtsc();
            const auto ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(c1 - c0).count());
            const uint64_t measured = (t1 - t0) / ns * 1000000000ull + (t1 - t0) % ns * 1000000000ull / ns;
            LOG_KERNEL(INFO, "Host TSC measured at %llu Hz; guest timebase %llu Hz",
                       static_cast<unsigned long long>(measured), static_cast<unsigned long long>(kTimebaseHz));
            return measured != 0 ? measured : 1;
        }();
        return hz;
    }

    uint64_t TscToTimebase(uint64_t tsc)
    {
        const uint64_t hz = HostTscHz();
        // (tsc * 50e6) / hz without overflow: the remainder term is < hz * 50e6 < 2^64.
        return tsc / hz * kTimebaseHz + tsc % hz * kTimebaseHz / hz;
    }

    uint64_t GuestTimebase()
    {
        std::lock_guard lock(g_mutex);
        const uint64_t now = __rdtsc();
        return now - PausedTsc(now);
    }

    uint64_t GuestMilliseconds()
    {
        std::lock_guard lock(g_mutex);
        const Clock::time_point now = Clock::now();
        return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(now - g_start - PausedTime(now)).count());
    }

    uint64_t PausedHundredNanoseconds()
    {
        std::lock_guard lock(g_mutex);
        return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(PausedTime(Clock::now())).count() / 100);
    }
}

// mftb for the recompiled code (recomp/indirect_call.h): the host TSC as a 50 MHz timebase,
// counted from process start (a console's timebase starts near 0 at boot; the host TSC carries
// the PC's uptime, ~8e13 ticks at 50 MHz after 18 days).
namespace
{
    const uint64_t g_tsc_origin = __rdtsc();
}

extern "C" uint64_t DOWNPOURGuestTimebase()
{
    return Kernel::TscToTimebase(__rdtsc() - g_tsc_origin);
}
