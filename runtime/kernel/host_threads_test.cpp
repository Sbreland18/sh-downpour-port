// Stopping and resuming host threads (kernel/host_os.h): over and over, right after the start, close to the end and after it.
// A stop or a resume that gets lost hangs, so a watchdog ends the test then.

#include "host_os.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

namespace
{
    using namespace std::chrono_literals;

    std::atomic<const char*> g_doing{ "" };
    std::atomic<bool> g_done{ false };

    void Watch()
    {
        for (int i = 0; i < 600 && !g_done; i++)
            std::this_thread::sleep_for(100ms);
        if (g_done)
            return;
        std::printf("FAIL: hangs: %s\n", g_doing.load());
        std::fflush(stdout);
        std::_Exit(1);
    }

    void Begin(const char* what)
    {
        g_doing = what;
        std::printf("%s\n", what);
        std::fflush(stdout);
    }
}

int main()
{
    std::thread watchdog(Watch);

    Begin("a running thread goes on after each of many stops");
    {
        std::atomic<uint64_t> beats{ 0 };
        std::atomic<bool> end{ false };
        const auto thread = HostOs::Thread::Start(1 << 20, [&] {
            while (!end)
                beats++;
        });
        for (int i = 0; i < 50000; i++)
        {
            thread->Suspend();
            thread->Resume();
            if (i % 100 == 0)
                for (const uint64_t before = beats; beats == before;)
                    std::this_thread::yield();
        }
        end = true;
        while (!thread->Wait(1000)) {}
    }

    Begin("a thread that is stopped stands still");
    {
        std::atomic<uint64_t> beats{ 0 };
        std::atomic<bool> end{ false };
        const auto thread = HostOs::Thread::Start(1 << 20, [&] {
            while (!end)
                beats++;
        });
        while (beats == 0)
            std::this_thread::yield();
        thread->Suspend();
        const uint64_t before = beats;
        std::this_thread::sleep_for(50ms);
        const bool still = beats == before;
        thread->Resume();
        end = true;
        while (!thread->Wait(1000)) {}
        if (!still)
        {
            std::printf("FAIL: it went on\n");
            std::fflush(stdout);
            std::_Exit(1);
        }
    }

    Begin("threads that are stopped as they start and as they end");
    for (int i = 0; i < 2000; i++)
    {
        const auto thread = HostOs::Thread::Start(1 << 20, [] {});
        for (int k = 0; k < 4; k++)
        {
            thread->Suspend();
            thread->Resume();
        }
        while (!thread->Wait(1000)) {}
    }

    Begin("threads that have ended");
    {
        std::vector<std::unique_ptr<HostOs::Thread>> threads;
        for (int i = 0; i < 8; i++)
        {
            threads.push_back(HostOs::Thread::Start(64 << 20, [] {})); // large stacks, which the system takes back at once
            while (!threads.back()->Wait(1000)) {}
        }
        std::this_thread::sleep_for(100ms);
        for (const auto& thread : threads)
        {
            thread->Suspend();
            thread->Resume();
        }
    }

    g_done = true;
    watchdog.join();
    std::printf("ok\n");
    return 0;
}
