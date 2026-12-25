#pragma once
// Host operating system services with real OS behaviour behind them, for Windows and POSIX
// (Linux, Steam Deck): host threads the kernel can suspend from another thread, the
// executable's folder, thread priority and the crash handler. host_os.cpp has both. The rest
// of the runtime calls these instead of Win32 or POSIX directly (Phase 6 milestone 6).

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace HostOs
{
    // The folder of the running executable; empty if it cannot be found.
    std::filesystem::path ExecutableDir();

    // Starts `exe` with `args` (not including the program name) as a separate process that
    // outlives this one, with this process's working directory and environment. False (with a
    // message in `error`) if it could not be started.
    bool StartProcess(const std::filesystem::path& exe, const std::vector<std::string>& args, std::string& error);

    // Lowers the calling thread's priority one step below normal (background work).
    void LowerCurrentThreadPriority();

    // A host thread with the given stack reservation. The body runs at once.
    class Thread
    {
    public:
        static std::unique_ptr<Thread> Start(size_t stack_size, std::function<void()> body);
        ~Thread(); // the thread is detached if still running (it ends with the process)

        // True once the body has returned; waits up to timeout_ms for that.
        bool Wait(uint32_t timeout_ms);
        // Stops the thread wherever it is until Resume (as Windows' SuspendThread). Not for
        // the calling thread itself. Pairs with Resume one to one.
        void Suspend();
        void Resume();

        struct State;

    private:
        Thread() = default;
        std::unique_ptr<State> m_state;
    };

    // A fault on any thread (access violation, illegal instruction, division by zero, stack
    // overflow): `report` gets what happened ("Access violation (write)", "Exception
    // 0xC000001D", ...), the faulting data address for an access violation (else nullptr),
    // the instruction's address and its offset in the executable. It is expected not to
    // return (it exits).
    using CrashReport = void (*)(const char* kind, const void* fault_address, const void* rip, uint64_t rip_offset);
    void InstallCrashHandler(CrashReport report);
}
