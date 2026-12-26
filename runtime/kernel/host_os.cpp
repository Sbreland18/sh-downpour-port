// Host operating system services (host_os.h): Win32 on Windows, POSIX elsewhere.

#include "host_os.h"
#include "log.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#include <windows.h>

std::filesystem::path HostOs::ExecutableDir()
{
    wchar_t exe[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
        return {};
    return std::filesystem::path(exe).parent_path();
}

namespace
{
    // One argument for CreateProcessW's command line, quoted by the rules CommandLineToArgvW
    // reads back: backslashes double only before a quote or the closing quote.
    void AppendQuoted(std::wstring& line, const std::wstring& arg)
    {
        line.push_back(L'"');
        size_t backslashes = 0;
        for (const wchar_t c : arg)
        {
            if (c == L'\\')
            {
                backslashes++;
                continue;
            }
            line.append(c == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
            backslashes = 0;
            line.push_back(c);
        }
        line.append(backslashes * 2, L'\\');
        line.push_back(L'"');
    }
}

bool HostOs::StartProcess(const std::filesystem::path& exe, const std::vector<std::string>& args, std::string& error)
{
    std::wstring line;
    AppendQuoted(line, exe.wstring());
    for (const std::string& a : args)
    {
        line.push_back(L' ');
        AppendQuoted(line, std::filesystem::path(std::u8string(a.begin(), a.end())).wstring());
    }
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.wstring().c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
    {
        error = "CreateProcessW failed with error " + std::to_string(GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

void HostOs::LowerCurrentThreadPriority() { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); }

struct HostOs::Thread::State
{
    HANDLE handle = nullptr;
    std::function<void()> body;
};

namespace
{
    DWORD WINAPI ThreadProc(LPVOID param)
    {
        static_cast<HostOs::Thread::State*>(param)->body();
        return 0;
    }
}

std::unique_ptr<HostOs::Thread> HostOs::Thread::Start(size_t stack_size, std::function<void()> body)
{
    auto t = std::unique_ptr<Thread>(new Thread());
    t->m_state = std::make_unique<State>();
    t->m_state->body = std::move(body);
    t->m_state->handle = CreateThread(nullptr, stack_size, ThreadProc, t->m_state.get(), STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (t->m_state->handle == nullptr)
    {
        LOG_KERNEL(ERROR, "CreateThread failed (%lu)", GetLastError());
        return nullptr;
    }
    return t;
}

HostOs::Thread::~Thread()
{
    // The state (the body) must outlive a running thread: it is left to the process then.
    if (m_state != nullptr && m_state->handle != nullptr)
    {
        const bool done = WaitForSingleObject(m_state->handle, 0) == WAIT_OBJECT_0;
        CloseHandle(m_state->handle);
        if (!done)
            (void)m_state.release(); // VERIFIED_NOOP: freed with the process, as the thread still uses it
    }
}

bool HostOs::Thread::Wait(uint32_t timeout_ms) { return WaitForSingleObject(m_state->handle, timeout_ms) != WAIT_TIMEOUT; }
void HostOs::Thread::Suspend()
{
    SuspendThread(m_state->handle);
    CONTEXT context{ .ContextFlags = CONTEXT_CONTROL };
    GetThreadContext(m_state->handle, &context); // returns once the thread really stands still
}
void HostOs::Thread::Resume() { ResumeThread(m_state->handle); }

namespace
{
    HostOs::CrashReport g_report = nullptr;

    LONG CALLBACK CrashHandler(EXCEPTION_POINTERS* info)
    {
        const EXCEPTION_RECORD* r = info->ExceptionRecord;
        const DWORD code = r->ExceptionCode;
        // Only real faults; C++ exceptions, debug output etc. are left alone. A breakpoint is one:
        // the recompiler writes a trap where it cannot translate an instruction.
        if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_STACK_OVERFLOW &&
            code != EXCEPTION_INT_DIVIDE_BY_ZERO && code != EXCEPTION_PRIV_INSTRUCTION && code != EXCEPTION_BREAKPOINT)
            return EXCEPTION_CONTINUE_SEARCH;
        char kind[192];
        const void* fault = nullptr;
        if (code == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2)
        {
            const ULONG_PTR op = r->ExceptionInformation[0];
            snprintf(kind, sizeof(kind), "Access violation (%s)", op == 0 ? "read" : op == 1 ? "write" : "execute");
            fault = reinterpret_cast<const void*>(r->ExceptionInformation[1]);
        }
        else if (code == EXCEPTION_BREAKPOINT)
            snprintf(kind, sizeof(kind), "Breakpoint (a trap in the code)");
        else
            snprintf(kind, sizeof(kind), "Exception 0x%08lX", code);
        const auto rip = reinterpret_cast<uintptr_t>(r->ExceptionAddress);
        const auto exe = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        // A fault inside a DLL (a driver's, an SDK's): its name and offset, as the exe offset
        // means nothing there.
        HMODULE in = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               static_cast<LPCWSTR>(r->ExceptionAddress), &in) &&
            in != nullptr && reinterpret_cast<uintptr_t>(in) != exe)
        {
            wchar_t path[MAX_PATH] = {};
            GetModuleFileNameW(in, path, MAX_PATH);
            const wchar_t* name = wcsrchr(path, L'\\') != nullptr ? wcsrchr(path, L'\\') + 1 : path;
            const size_t used = strlen(kind);
            snprintf(kind + used, sizeof(kind) - used, " in %ls+0x%llX", name,
                     static_cast<unsigned long long>(rip - reinterpret_cast<uintptr_t>(in)));
        }
        g_report(kind, fault, r->ExceptionAddress, uint64_t(rip - exe));
        return EXCEPTION_CONTINUE_SEARCH;
    }
}

void HostOs::InstallCrashHandler(CrashReport report)
{
    g_report = report;
    AddVectoredExceptionHandler(1, CrashHandler);
}

#else // POSIX

#include <dlfcn.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <vector>

extern char** environ;
extern "C" char __executable_start; // the executable's first byte (GNU ld and lld define it)

bool HostOs::StartProcess(const std::filesystem::path& exe, const std::vector<std::string>& args, std::string& error)
{
    std::vector<std::string> owned;
    owned.push_back(exe.string());
    owned.insert(owned.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (std::string& a : owned)
        argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = 0;
    const int result = posix_spawn(&pid, owned[0].c_str(), nullptr, nullptr, argv.data(), environ);
    if (result != 0)
    {
        error = std::string("posix_spawn failed: ") + strerror(result);
        return false;
    }
    return true;
}

std::filesystem::path HostOs::ExecutableDir()
{
    std::error_code ec;
    const std::filesystem::path exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::filesystem::path() : exe.parent_path();
}

void HostOs::LowerCurrentThreadPriority()
{
    // Linux threads have their own nice value (the thread id as the process id).
    const pid_t tid = pid_t(syscall(SYS_gettid));
    errno = 0;
    const int nice = getpriority(PRIO_PROCESS, id_t(tid));
    if (errno == 0)
        setpriority(PRIO_PROCESS, id_t(tid), nice + 2);
}

namespace
{
    // Suspension from another thread (Windows' SuspendThread), with two signals: SIGUSR1
    // stops the target in its handler, which acknowledges and waits there until its resume
    // flag is set and SIGUSR2 wakes it.
    constexpr int kSuspendSignal = SIGUSR1;
    constexpr int kResumeSignal = SIGUSR2;

    struct SuspendState
    {
        sem_t stopped;                       // posted by the target once it has stopped
        volatile sig_atomic_t resume = 0;    // set before kResumeSignal is sent
    };
    thread_local SuspendState* t_suspend = nullptr;

    void OnSuspend(int)
    {
        SuspendState* s = t_suspend;
        if (s == nullptr)
            return;
        const int saved = errno;
        sigset_t wait_mask;
        pthread_sigmask(SIG_SETMASK, nullptr, &wait_mask);
        sigdelset(&wait_mask, kResumeSignal);
        s->resume = 0;
        sem_post(&s->stopped);
        while (s->resume == 0)
            sigsuspend(&wait_mask);
        errno = saved;
    }

    void OnResume(int) {} // only wakes sigsuspend

    void InstallSuspendSignals()
    {
        static std::once_flag once;
        std::call_once(once, [] {
            struct sigaction sa{};
            sa.sa_handler = OnSuspend;
            sigemptyset(&sa.sa_mask);
            // Held back outside sigsuspend: a resume between the handler's look at its flag and
            // sigsuspend would otherwise be lost, and the thread would stay stopped.
            sigaddset(&sa.sa_mask, kResumeSignal);
            sa.sa_flags = SA_RESTART;
            sigaction(kSuspendSignal, &sa, nullptr);
            sa.sa_handler = OnResume;
            sigaction(kResumeSignal, &sa, nullptr);
        });
    }

    void InstallAltStack(); // the crash handler's own stack (stack overflows), per thread
}

struct HostOs::Thread::State
{
    pthread_t thread{};
    std::function<void()> body;
    SuspendState suspend;
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    std::atomic<bool> owner_gone{false};
};

namespace
{
    void* ThreadMain(void* param)
    {
        auto* s = static_cast<HostOs::Thread::State*>(param);
        t_suspend = &s->suspend;
        InstallAltStack();
        // Start held it back: a stop that came before t_suspend was set takes effect here.
        sigset_t stops;
        sigemptyset(&stops);
        sigaddset(&stops, kSuspendSignal);
        pthread_sigmask(SIG_UNBLOCK, &stops, nullptr);
        s->body();
        {
            std::lock_guard lock(s->mutex);
            s->done = true;
        }
        s->cv.notify_all();
        return nullptr;
    }
}

std::unique_ptr<HostOs::Thread> HostOs::Thread::Start(size_t stack_size, std::function<void()> body)
{
    InstallSuspendSignals();
    auto t = std::unique_ptr<Thread>(new Thread());
    t->m_state = std::make_unique<State>();
    t->m_state->body = std::move(body);
    sem_init(&t->m_state->suspend.stopped, 0, 0);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    if (stack_size != 0)
        pthread_attr_setstacksize(&attr, stack_size);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    // The new thread inherits the mask, and ThreadMain lifts it.
    sigset_t stops, before;
    sigemptyset(&stops);
    sigaddset(&stops, kSuspendSignal);
    pthread_sigmask(SIG_BLOCK, &stops, &before);
    const int rc = pthread_create(&t->m_state->thread, &attr, ThreadMain, t->m_state.get());
    pthread_sigmask(SIG_SETMASK, &before, nullptr);
    pthread_attr_destroy(&attr);
    if (rc != 0)
    {
        LOG_KERNEL(ERROR, "pthread_create failed (%s)", strerror(rc));
        return nullptr;
    }
    return t;
}

HostOs::Thread::~Thread()
{
    if (m_state == nullptr)
        return;
    bool done;
    {
        std::lock_guard lock(m_state->mutex);
        done = m_state->done;
    }
    if (!done)
        (void)m_state.release(); // VERIFIED_NOOP: freed with the process, as the thread still uses it
    else
        sem_destroy(&m_state->suspend.stopped);
}

bool HostOs::Thread::Wait(uint32_t timeout_ms)
{
    std::unique_lock lock(m_state->mutex);
    return m_state->cv.wait_for(lock, std::chrono::milliseconds(timeout_ms), [&] { return m_state->done; });
}

void HostOs::Thread::Suspend()
{
    // The lock is held until the thread has stopped: it cannot end in between (it is detached,
    // so its pthread_t is gone then), nor stop while it holds the lock itself.
    std::lock_guard lock(m_state->mutex);
    if (m_state->done)
        return;
    if (pthread_kill(m_state->thread, kSuspendSignal) == 0)
        while (sem_wait(&m_state->suspend.stopped) != 0 && errno == EINTR)
        {
        }
}

void HostOs::Thread::Resume()
{
    std::lock_guard lock(m_state->mutex);
    if (m_state->done)
        return; // it had ended before Suspend
    m_state->suspend.resume = 1;
    pthread_kill(m_state->thread, kResumeSignal);
}

namespace
{
    HostOs::CrashReport g_report = nullptr;

    void InstallAltStack()
    {
        static thread_local std::vector<uint8_t> stack;
        if (!stack.empty())
            return;
        stack.resize(64 * 1024);
        stack_t ss{};
        ss.ss_sp = stack.data();
        ss.ss_size = stack.size();
        sigaltstack(&ss, nullptr);
    }

    void OnFault(int signal, siginfo_t* info, void* context)
    {
        const auto* uc = static_cast<const ucontext_t*>(context);
#if defined(__x86_64__)
        const auto rip = reinterpret_cast<const void*>(uc->uc_mcontext.gregs[REG_RIP]);
        const bool write = (uc->uc_mcontext.gregs[REG_ERR] & 2) != 0;
#else
        const void* rip = nullptr;
        const bool write = false;
        (void)uc;
#endif
        char kind[64];
        const void* fault = nullptr;
        if (signal == SIGSEGV || signal == SIGBUS)
        {
            snprintf(kind, sizeof(kind), "Access violation (%s)", write ? "write" : "read");
            fault = info->si_addr;
        }
        else
            snprintf(kind, sizeof(kind), "Signal %d (%s)", signal, signal == SIGILL ? "illegal instruction" : signal == SIGTRAP ? "a trap in the code" : "arithmetic");
        const uint64_t offset = uint64_t(reinterpret_cast<uintptr_t>(rip) - reinterpret_cast<uintptr_t>(&__executable_start));
        g_report(kind, fault, rip, offset);
        // Not handled: the default action (core dump) follows when the fault repeats.
        ::signal(signal, SIG_DFL);
    }
}

void HostOs::InstallCrashHandler(CrashReport report)
{
    g_report = report;
    InstallAltStack();
    struct sigaction sa{};
    sa.sa_sigaction = OnFault;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int signal : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP})
        sigaction(signal, &sa, nullptr);
}

#endif
