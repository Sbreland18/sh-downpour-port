// game_pause.h: the title's clocks stand still while paused and continue without a jump.
// Portable, no game data needed. Exit code 0 on success.
//
// Every check compares the clocks with the time that really passed, measured around the reads
// (steady_clock, which GuestMilliseconds counts from, and the TSC, which GuestTimebase counts),
// not with how long a sleep was asked to last: under load (ctest running the suite in parallel)
// a sleep can last much longer, and a fixed bound then failed at random.

#include "game_pause.h"

#ifdef _WIN32
#include <intrin.h>
#else
#include <x86intrin.h>
#endif

#include <chrono>
#include <cstdio>
#include <thread>

namespace
{
    using Clock = std::chrono::steady_clock;
    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    // The TSC, not reordered with the reads around it (rdtsc alone may run early or late).
    uint64_t Tsc()
    {
        _mm_lfence();
        const uint64_t t = __rdtsc();
        _mm_lfence();
        return t;
    }

    // A read of both guest clocks with the real time and TSC just before and just after it.
    struct Reading
    {
        Clock::time_point before, after;
        uint64_t tsc_before = 0, tsc_after = 0;
        uint64_t ms = 0, tb = 0;
    };
    Reading Read()
    {
        Reading r;
        r.before = Clock::now();
        r.tsc_before = Tsc();
        r.ms = Kernel::GuestMilliseconds();
        r.tb = Kernel::GuestTimebase();
        r.tsc_after = Tsc();
        r.after = Clock::now();
        return r;
    }
    int64_t Ms(Clock::duration d) { return int64_t(std::chrono::duration_cast<std::chrono::milliseconds>(d).count()); }

    // While the clocks run, each advances by the real time between two reads: at least the time
    // from the end of the first to the start of the second, at most the time from the start of
    // the first to the end of the second (the millisecond clock rounds down: 1 ms either way).
    bool MsAdvancedAsReal(const Reading& a, const Reading& b)
    {
        const int64_t d = int64_t(b.ms - a.ms);
        return b.ms >= a.ms && d >= Ms(b.before - a.after) - 1 && d <= Ms(b.after - a.before) + 1;
    }
    bool TbAdvancedAsReal(const Reading& a, const Reading& b)
    {
        return b.tb >= a.tb && b.tb - a.tb >= b.tsc_before - a.tsc_after && b.tb - a.tb <= b.tsc_after - a.tsc_before;
    }
}

int main()
{
    using namespace std::chrono;

    const Reading r0 = Read();
    std::this_thread::sleep_for(milliseconds(100));
    const Reading r1 = Read();
    Expect(r1.ms - r0.ms >= 90 && MsAdvancedAsReal(r0, r1), "clocks run while not paused (ms)");
    Expect(TbAdvancedAsReal(r0, r1), "clocks run while not paused (timebase)");

    Kernel::SetGamePaused(true);
    const Clock::time_point paused_at = Clock::now(); // after the clocks stopped
    Expect(Kernel::GamePaused(), "paused flag set");
    const Reading r2 = Read();
    std::this_thread::sleep_for(milliseconds(300));
    const Reading r3 = Read();
    Expect(r3.ms == r2.ms, "millisecond clock stands still while paused");
    Expect(r3.tb == r2.tb, "timebase stands still while paused");
    const Clock::time_point counted_at = Clock::now(); // before the paused time is read
    const uint64_t paused_100ns = Kernel::PausedHundredNanoseconds();
    Expect(paused_100ns >= 2'900'000 && paused_100ns >= uint64_t(duration_cast<nanoseconds>(counted_at - paused_at).count() / 100),
           "paused time counted (100 ns units)");

    // After the resume, each clock has moved on by at most the real time since the resume began:
    // the 300 ms and more of the pause are not added.
    const Clock::time_point resume_at = Clock::now();
    const uint64_t resume_tsc = Tsc();
    Kernel::SetGamePaused(false);
    Expect(!Kernel::GamePaused(), "paused flag cleared");
    const Reading r4 = Read();
    Expect(r4.ms >= r3.ms && int64_t(r4.ms - r3.ms) <= Ms(r4.after - resume_at) + 1, "millisecond clock continues without a jump");
    Expect(r4.tb >= r3.tb && r4.tb - r3.tb <= r4.tsc_after - resume_tsc, "timebase continues without a jump");
    std::this_thread::sleep_for(milliseconds(100));
    const Reading r5 = Read();
    Expect(r5.ms - r4.ms >= 90 && MsAdvancedAsReal(r4, r5) && TbAdvancedAsReal(r4, r5), "clocks run again after resume");

    // WaitWhileGamePaused returns once resumed from another thread, and not before.
    Kernel::SetGamePaused(true);
    Clock::time_point resumed_by_thread{};
    std::thread resume([&resumed_by_thread] {
        std::this_thread::sleep_for(milliseconds(100));
        resumed_by_thread = Clock::now(); // just before the resume
        Kernel::SetGamePaused(false);
    });
    const auto w0 = Clock::now();
    Kernel::WaitWhileGamePaused();
    const auto w1 = Clock::now();
    resume.join();
    Expect(w1 >= resumed_by_thread && Ms(w1 - w0) >= 100 && Ms(w1 - resumed_by_thread) < 1000, "WaitWhileGamePaused blocks until resumed");

    // Photo Mode's stopped clocks: they stand still without the paused flag, and a focus pause
    // that starts and ends inside them restarts nothing.
    Kernel::SetClocksStopped(true);
    Expect(Kernel::ClocksStopped() && !Kernel::GamePaused(), "clocks stopped without the paused flag");
    const Reading r6 = Read();
    Kernel::SetGamePaused(true);
    std::this_thread::sleep_for(milliseconds(100));
    Kernel::SetGamePaused(false);
    std::this_thread::sleep_for(milliseconds(100));
    const Reading r6b = Read();
    Expect(r6b.ms == r6.ms && r6b.tb == r6.tb, "clocks still while stopped, across a pause");
    const Clock::time_point restart_at = Clock::now();
    Kernel::SetClocksStopped(false);
    Expect(!Kernel::ClocksStopped(), "stopped flag cleared");
    const Reading r7 = Read();
    Expect(r7.ms >= r6.ms && int64_t(r7.ms - r6.ms) <= Ms(r7.after - restart_at) + 1, "clocks continue without a jump after being stopped");

    // The 50 MHz guest timebase (mftb, KeQueryPerformanceFrequency).
    const uint64_t hz = Kernel::HostTscHz();
    Expect(Kernel::TscToTimebase(hz) == Kernel::kTimebaseHz, "one second of TSC is 50,000,000 timebase ticks");
    Expect(Kernel::TscToTimebase(0x0014D888E2BA7403ull) / Kernel::kTimebaseHz ==
               0x0014D888E2BA7403ull / hz, "a large TSC (18 days of uptime) scales without overflow");
    const uint64_t three_and_half = Kernel::TscToTimebase(hz * 3 + hz / 2); // hz / 2 rounds down
    Expect(three_and_half + 1 >= Kernel::kTimebaseHz * 7 / 2 && three_and_half <= Kernel::kTimebaseHz * 7 / 2,
           "fractions of a second scale");
    std::printf("%s\n", g_failures == 0 ? "all passed" : "FAILED");
    return g_failures == 0 ? 0 : 1;
}
