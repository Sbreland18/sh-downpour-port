// Shared runner code for the headless runner (headless_main.cpp) and the windowed runner
// (runtime/condemned2_main.cpp): command line, logging, crash reporting, loading
// default_unpacked.xex into guest memory, installing the recompiled function table and
// import stubs, and the watchdog report.
//
// Options: [path\to\default_unpacked.xex] [--log boot.log] [--timeout seconds] [--trace]
//          [--game-dir source/downpour/game] [--save-dir dir] [--mods-dir dir] [--watch hexaddr] [--dump [*]hexaddr[+off][:count]]...
//          [--save-memory FILE] (the title's memory when the watchdog fires, for tools/live_objects.py)
//          [--trace-call hexaddr]... [--trace-lr hexaddr]... [--trace-lr-unique] [--exit-after-swaps N] [--exit-on-open text] [--census-registers]
//          [--press [PLAYER:]BUTTON[+BUTTON]@seconds[:hold]]... (debug input script, kernel_input.cpp)
//          [--mouse DX,DY@seconds[:over]]... (debug mouse motion in counts, kernel_input.cpp)
//          [--record-input FILE] [--replay-input FILE] (user 0's pad and look turns, kernel_input.cpp)
//          [--check-audio START:SECONDS[:WAV]] (measure the game's audio output, kernel_audio.cpp)
//
// Exit codes: 0 = guest main thread exited or a requested milestone (--exit-after-swaps,
// --exit-on-open) was reached; 1 = load failure; 2 = crash; 3 = unmapped indirect call;
// 4 = watchdog timeout; 7 = --check-audio heard no game audio; 77 = the xex does not exist (ctest: skipped, no local game data).

#include "process_exit.h"
#include "runner.h"
#include "achievements.h"
#include "audio_sink.h"
#include "guest_memory.h"
#include "imports.h"
#include "kernel_objects.h"
#include "kernel_video.h"
#include "vfs.h"
#include "host_os.h"
#include "log.h"

#include <ppc_recomp_shared.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#include <windows.h> // TerminateProcess, FILETIME (elsewhere: host_compat.h)
#endif



namespace
{
    void LogContext(const char* why)
    {
        uint32_t last_lr = 0;
        const char* last = Imports::LastImport(&last_lr);
        LOG_KERNEL(ERROR, "%s", why);
        LOG_KERNEL(ERROR, "  thread %u; last import on this thread: %s (lr=%08X); distinct stubs hit: %u",
                   Kernel::CurrentThreadId(), last != nullptr ? last : "(none)", last_lr, Imports::UniqueImportsHit());
        if (const PPCContext* c = Kernel::CurrentContext(); c != nullptr)
        {
            LOG_KERNEL(ERROR, "  ctx: lr=%08X ctr=%08X r1=%08X r3=%08X r4=%08X r5=%08X r13=%08X r31=%08X",
                       uint32_t(c->lr), c->ctr.u32, c->r1.u32, c->r3.u32, c->r4.u32, c->r5.u32, c->r13.u32, c->r31.u32);
        }
    }
    // Indirect call/branch to an address with no recompiled function.
    void UnmappedIndirectCall(PPCContext& ctx, uint8_t* base)
    {
        (void)base;
        LOG_KERNEL(ERROR, "Indirect call to unmapped guest address ctr=%08X (lr=%08X)", ctx.ctr.u32, uint32_t(ctx.lr));
        LogContext("Aborting: unmapped indirect call");
        Kernel::EndProcess(3);
    }

    // --trace-call ADDR: debugging aid. Replaces the indirect-call table entry of a guest
    // function with a logging wrapper, so calls through function pointers / vtables (bctrl,
    // ctr = target) are logged with thread, caller and arguments. Direct `bl` calls are
    // compiled as direct C++ calls and are not seen.
    std::vector<std::pair<uint32_t, PPCFunc*>> g_traced;
    std::atomic<uint32_t> g_traced_calls{0};
    void TracedCall(PPCContext& ctx, uint8_t* base)
    {
        const uint32_t target = ctx.ctr.u32;
        PPCFunc* original = nullptr;
        for (const auto& [addr, fn] : g_traced)
            if (addr == target)
                original = fn;
        if (g_traced_calls.fetch_add(1) < 2000)
            LOG_KERNEL(INFO, "CALL 0x%08X thread %u lr=%08X r3=%08X r4=%08X r5=%08X r6=%08X", target, Kernel::CurrentThreadId(),
                       uint32_t(ctx.lr), ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
        if (original == nullptr)
        {
            LOG_KERNEL(ERROR, "--trace-call wrapper reached with ctr=%08X, which is not traced", target);
            Kernel::EndProcess(3);
        }
        original(ctx, base);
    }

    // --trace-lr LR: debugging aid. Wraps every indirect-call target and logs the calls whose
    // return address is LR, with the target and the r3/f1 it returns. Finds which function a
    // given bctrl reaches when its vtable is not known statically.
    std::vector<uint32_t> g_trace_lrs;
    std::vector<PPCFunc*> g_lr_originals; // indexed by (guest - PPC_CODE_BASE) / 4
    std::atomic<uint32_t> g_trace_lr_calls{0};
    bool g_trace_lr_unique = false; // --trace-lr-unique: log each (lr, target) pair once
    void TraceLrCall(PPCContext& ctx, uint8_t* base)
    {
        const uint32_t target = ctx.ctr.u32;
        const uint32_t lr = uint32_t(ctx.lr);
        PPCFunc* original = g_lr_originals[(target - PPC_CODE_BASE) / 4];
        bool hit = false;
        for (uint32_t want : g_trace_lrs)
            hit |= want == lr;
        if (!hit)
            return original(ctx, base);
        const uint32_t in3 = ctx.r3.u32, in4 = ctx.r4.u32, in5 = ctx.r5.u32;
        original(ctx, base);
        if (g_trace_lr_unique)
        {
            // Log each (lr, target) pair once: shows which targets a call site reaches.
            static std::mutex m;
            static std::vector<uint64_t> seen;
            const uint64_t key = (uint64_t(lr) << 32) | target;
            std::lock_guard lock(m);
            if (std::find(seen.begin(), seen.end(), key) != seen.end())
                return;
            seen.push_back(key);
        }
        if (g_trace_lr_calls.fetch_add(1) < 2000)
            LOG_KERNEL(INFO, "LRCALL lr=%08X -> 0x%08X thread %u (r3=%08X r4=%08X r5=%08X) returned r3=%08X f1=%g", lr, target,
                       Kernel::CurrentThreadId(), in3, in4, in5, ctx.r3.u32, ctx.f1.f64);
    }

    // A host fault (HostOs::InstallCrashHandler): logged with the guest context, then exit 2.
    void CrashReport(const char* kind, const void* fault, const void* rip, uint64_t rip_offset)
    {
        char what[256];
        const auto* addr = static_cast<const uint8_t*>(fault);
        if (addr != nullptr && GuestMemory::IsGuestPointer(addr))
            snprintf(what, sizeof(what), "%s at guest 0x%08X, host rip %p", kind, GuestMemory::HostToGuest(addr), rip);
        else if (addr != nullptr)
            snprintf(what, sizeof(what), "%s at host %p (outside guest space), host rip %p", kind, fault, rip);
        else
            snprintf(what, sizeof(what), "%s at host rip %p", kind, rip);
        LOG_KERNEL(ERROR, "  host rip = exe+0x%llX (symbolize with llvm-symbolizer --obj=<the executable>)",
                   static_cast<unsigned long long>(rip_offset));
        LogContext(what);
        Kernel::LogAllThreads();
        Kernel::EndProcess(2);
    }
}

namespace
{
    uint32_t g_timeout_ms = 0;
    // --dump ADDR[:COUNT]: guest u32s logged when the watchdog fires. ADDR may be *ADDR+OFF
    // to follow a pointer first (e.g. *4010F278+0 dumps the object that word points to).
    std::vector<std::string> g_dumps;

    // --save-memory FILE: the image, every virtual allocation and the physical memory in use, each as big-endian address and size and then
    // its bytes. Raw memory holds the game's own data: such files belong in build/ (git-ignored) only.
    std::string g_memory_file;

    void SaveMemory(const std::string& path)
    {
        FILE* f = nullptr;
        if (fopen_s(&f, path.c_str(), "wb") != 0 || !f)
        {
            LOG_KERNEL(ERROR, "--save-memory: cannot write %s", path.c_str());
            return;
        }
        // Copied while the game stands still: a file written while it runs would hold older parts next to newer ones.
        std::vector<std::pair<uint32_t, uint32_t>> parts; // address and size
        const auto put = [&](uint32_t address, uint32_t size) { parts.push_back({ address, size }); };
        put(GuestMemory::XexImageInfo().base, GuestMemory::XexImageInfo().size);
        for (uint64_t a = GuestMemory::kSmallPageBegin; a < GuestMemory::kHeapEnd;)
        {
            uint32_t start = 0, size = 0;
            if (GuestMemory::FindAllocation(uint32_t(a), &start, &size) && size != 0)
            {
                put(start, size);
                a = (uint64_t(start) + size + 0xFFF) & ~0xFFFull;
            }
            else
                a += 0x1000;
        }
        // Physical memory through its first view: runs of 1 MB that are not all zero.
        constexpr uint32_t kRun = 1u << 20;
        for (uint32_t a = 0; a < GuestMemory::kPhysicalSize; a += kRun)
        {
            const uint8_t* p = GuestMemory::Base() + 0xA0000000u + a;
            if (p[0] != 0 || memcmp(p, p + 1, kRun - 1) != 0)
                put(0xA0000000u + a, kRun);
        }
        size_t total = 0;
        for (const auto& [address, size] : parts)
            total += size;
        std::vector<uint8_t> copy(total);
        Kernel::WhileAllThreadsStop([&] {
            uint8_t* to = copy.data();
            for (const auto& [address, size] : parts)
            {
                memcpy(to, GuestMemory::Base() + address, size);
                to += size;
            }
        });
        bool ok = true;
        const uint8_t* from = copy.data();
        for (const auto& [address, size] : parts)
        {
            uint8_t head[8];
            for (int i = 0; i < 4; i++)
            {
                head[i] = uint8_t(address >> (24 - 8 * i));
                head[4 + i] = uint8_t(size >> (24 - 8 * i));
            }
            ok = ok && fwrite(head, 1, sizeof(head), f) == sizeof(head) && fwrite(from, 1, size, f) == size;
            from += size;
        }
        ok = fclose(f) == 0 && ok;
        LOG_KERNEL(INFO, "--save-memory: %llu MB to %s%s", static_cast<unsigned long long>(total >> 20), path.c_str(), ok ? "" : " FAILED");
    }
}

int Runner::Load(int argc, char** argv, const char* runner_name, uint32_t default_timeout_s, uint32_t* entry_out)
{
    std::string xex = "source/default_unpacked.xex";
    std::string log_path;
    uint32_t timeout_s = default_timeout_s;
    std::string game_dir = "source/downpour/game";
    std::filesystem::path mods_dir; // default: mods\<disc>\ next to the executable, if it exists
    uint32_t watch = 0;
    std::string launch_data; // --launch-data FILE: what the previous executable passed (XamLoaderLaunchTitle)
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "--log") == 0 && i + 1 < argc)
            log_path = argv[++i];
        else if (strcmp(argv[i], "--game-dir") == 0 && i + 1 < argc)
            game_dir = argv[++i];
        else if (strcmp(argv[i], "--save-dir") == 0 && i + 1 < argc)
            Vfs::SetSaveDirectory(argv[++i]);
        else if (strcmp(argv[i], "--mods-dir") == 0 && i + 1 < argc)
            mods_dir = argv[++i];
        else if (strcmp(argv[i], "--watch") == 0 && i + 1 < argc)
            watch = uint32_t(strtoul(argv[++i], nullptr, 16));
        else if (strcmp(argv[i], "--dump") == 0 && i + 1 < argc)
            g_dumps.push_back(argv[++i]);
        else if (strcmp(argv[i], "--save-memory") == 0 && i + 1 < argc)
            g_memory_file = argv[++i];
        else if (strcmp(argv[i], "--trace-call") == 0 && i + 1 < argc)
            g_traced.emplace_back(uint32_t(strtoul(argv[++i], nullptr, 16)), nullptr);
        else if (strcmp(argv[i], "--trace-lr") == 0 && i + 1 < argc)
            g_trace_lrs.push_back(uint32_t(strtoul(argv[++i], nullptr, 16)));
        else if (strcmp(argv[i], "--trace-lr-unique") == 0)
            g_trace_lr_unique = true;
        else if (strcmp(argv[i], "--census-registers") == 0)
            Video::SetRegisterCensus(true);
        else if (strcmp(argv[i], "--exit-after-swaps") == 0 && i + 1 < argc)
            Kernel::SetExitAfterSwaps(strtoull(argv[++i], nullptr, 10));
        else if (strcmp(argv[i], "--exit-on-open") == 0 && i + 1 < argc)
            Kernel::SetExitOnOpen(argv[++i]);
        else if (strcmp(argv[i], "--check-audio") == 0 && i + 1 < argc)
        {
            if (!Kernel::SetAudioCheck(argv[++i]))
                return 1;
        }
        else if (strcmp(argv[i], "--press") == 0 && i + 1 < argc)
        {
            if (!Kernel::AddInputScriptPress(argv[++i]))
                return 1;
        }
        else if (strcmp(argv[i], "--record-input") == 0 && i + 1 < argc)
        {
            if (!Kernel::SetInputRecording(argv[++i]))
                return 1;
        }
        else if (strcmp(argv[i], "--replay-input") == 0 && i + 1 < argc)
        {
            if (!Kernel::SetInputReplay(argv[++i]))
                return 1;
        }
        else if (strcmp(argv[i], "--mouse") == 0 && i + 1 < argc)
        {
            if (!Kernel::AddInputScriptMouse(argv[++i]))
                return 1;
        }
        else if (strcmp(argv[i], "--trace") == 0)
            LogSetMinSeverity(LogSeverity::TRACE);
        else if (strcmp(argv[i], "--timeout") == 0 && i + 1 < argc)
            timeout_s = uint32_t(strtoul(argv[++i], nullptr, 10));
        else if (strcmp(argv[i], "--launch-data") == 0 && i + 1 < argc)
            launch_data = argv[++i];
        else
            xex = argv[i];
    }
    Kernel::SetLaunchXexPath(xex);
    g_timeout_ms = timeout_s == 0 ? INFINITE : timeout_s * 1000;
    // Without --log, the title's own log next to the executable (bigbumpin.log,
    // pocketbikeracer.log, sneakking.log), so a run is always identified by its title.
    if (log_path.empty() && argc > 0)
    {
        std::error_code ec;
        const std::filesystem::path exe = std::filesystem::absolute(argv[0], ec);
        log_path = ((ec ? std::filesystem::path() : exe.parent_path()) / (std::string(DOWNPOUR_GAME_ID) + ".log")).string();
    }
    if (!log_path.empty())
        LogOpenFile(log_path.c_str());

    LOG_KERNEL(INFO, "%s: %s", runner_name, xex.c_str());
    if (!launch_data.empty() && !Kernel::LoadLaunchDataFile(launch_data.c_str()))
        return 1;
    HostOs::InstallCrashHandler(CrashReport);

    std::error_code exists_ec;
    if (!std::filesystem::exists(xex, exists_ec))
    {
        LOG_KERNEL(ERROR, "%s not found (local game data, see docs); exiting with 77 (skip)", xex.c_str());
        return 77;
    }
    Vfs::SetGameDirectory(game_dir);
    if (mods_dir.empty())
    {
        const std::filesystem::path exe_dir = HostOs::ExecutableDir();
        std::error_code ec;
        // Each disc's mods in their own folder (mods/<disc>/, CLAUDE.md §4).
        if (!exe_dir.empty() && std::filesystem::is_directory(exe_dir / "mods" / DOWNPOUR_DISC_ID, ec))
            mods_dir = exe_dir / "mods" / DOWNPOUR_DISC_ID;
    }
    Vfs::SetModsDirectory(mods_dir);
    if (!GuestMemory::Init())
        return 1;
    const uint32_t entry = GuestMemory::LoadXex(xex);
    if (entry == 0)
        return 1;
    Achievements::Load();
    GuestMemory::InstallFunctionTable(PPCFuncMappings, UnmappedIndirectCall);
    Imports::InstallVariableImports();
    if (!g_trace_lrs.empty())
    {
        g_lr_originals.assign(PPC_CODE_SIZE / 4, nullptr);
        for (const PPCFuncMapping* m = PPCFuncMappings; m->host != nullptr; ++m)
        {
            g_lr_originals[(m->guest - PPC_CODE_BASE) / 4] = PPC_LOOKUP_FUNC(GuestMemory::Base(), m->guest);
            PPC_LOOKUP_FUNC(GuestMemory::Base(), m->guest) = TraceLrCall;
        }
        for (uint32_t lr : g_trace_lrs)
            LOG_KERNEL(INFO, "Tracing indirect calls returning to %08X", lr);
    }
    for (auto& [addr, fn] : g_traced)
    {
        fn = PPC_LOOKUP_FUNC(GuestMemory::Base(), addr);
        PPC_LOOKUP_FUNC(GuestMemory::Base(), addr) = TracedCall;
        LOG_KERNEL(INFO, "Tracing indirect calls to 0x%08X", addr);
    }
    if (watch != 0)
        Imports::SetWatch(watch);
    *entry_out = entry;
    return 0;
}

uint32_t Runner::TimeoutMs()
{
    return g_timeout_ms;
}

void Runner::ReportTimeoutAndExit()
{
    LogContext("Watchdog: guest main thread still running after timeout (hang or main loop?)");
    Kernel::LogAllThreads();
    Video::LogGpuState();
    for (const std::string& spec : g_dumps)
    {
        const char* s = spec.c_str();
        const bool deref = *s == '*';
        char* end = nullptr;
        uint32_t a = uint32_t(strtoul(deref ? s + 1 : s, &end, 16));
        if (deref)
        {
            a = GuestMemory::Read32(a);
            if (*end == '+')
                a += uint32_t(strtoul(end + 1, &end, 16));
        }
        const uint32_t count = *end == ':' ? uint32_t(strtoul(end + 1, nullptr, 10)) : 1;
        for (uint32_t k = 0; k < count && k < 256; k++)
            LOG_KERNEL(ERROR, "  dump [0x%08X] = %08X", a + 4 * k, GuestMemory::Read32(a + 4 * k));
    }
    if (!g_memory_file.empty())
        SaveMemory(g_memory_file);
    LOG_KERNEL(INFO, "Stopping after %u s", g_timeout_ms / 1000);
    Kernel::EndProcess(4);
}

int Runner::ReportExit()
{
    LOG_KERNEL(INFO, "Guest main thread exited; distinct stubs hit: %u", Imports::UniqueImportsHit());
    return 0;
}
namespace
{
    void (*g_exit_hook)(void*) = nullptr;
    void* g_exit_context = nullptr;
    std::atomic<bool> g_exiting{false};
}

void Kernel::SetExitHook(void (*hook)(void*), void* context)
{
    g_exit_context = context;
    g_exit_hook = hook;
}

[[noreturn]] void Kernel::EndProcess(unsigned code)
{
    // Once: a second thread ending the program at the same time waits for the first.
    if (g_exiting.exchange(true))
        for (;;)
            std::this_thread::sleep_for(std::chrono::seconds(1));
    if (g_exit_hook != nullptr)
        g_exit_hook(g_exit_context);
    std::fflush(nullptr);
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), code);
#endif
    std::_Exit(int(code));
}
