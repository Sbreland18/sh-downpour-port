// Events, threads, waits, handle table and Ob*/Ke*/Nt* object calls. See kernel_objects.h.
//
// Signatures follow Xenia's xboxkrnl implementation. Verified against the game where
// noted (call sites shown with tools/show_code.py). Guest layouts:
//   DISPATCHER_HEADER (0x10): u8 type, u8 absolute, u8 size, u8 inserted, be32 signal_state,
//                             be32 wait_list_flink, be32 wait_list_blink
//   type: 0 = notification event (manual reset), 1 = synchronization event (auto reset),
//         2 = mutant, 5 = semaphore (be32 limit at +0x10), 6 = thread,
//         8 = notification timer, 9 = synchronization timer (Xenia's dispatcher types)
//   timeouts: be64, negative = relative in 100 ns units, positive = absolute FILETIME.

#include "process_exit.h"
#include "kernel_objects.h"
#include "guest_memory.h"
#include "host_os.h"
#include "imports.h"
#include "log.h"

#include <ppc_context.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <string>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#include <windows.h> // TerminateProcess, FILETIME (elsewhere: host_compat.h)
#endif

namespace
{
    constexpr uint32_t X_STATUS_SUCCESS = 0x00000000;
    constexpr uint32_t X_STATUS_TIMEOUT = 0x00000102;
    constexpr uint32_t X_STATUS_INVALID_HANDLE = 0xC0000008;
    constexpr uint32_t X_STATUS_INVALID_PARAMETER = 0xC000000D;
    constexpr uint32_t X_STATUS_NO_MEMORY = 0xC0000017;
    constexpr uint32_t X_STATUS_MUTANT_NOT_OWNED = 0xC0000046;

    constexpr uint8_t kTypeNotificationEvent = 0;
    constexpr uint8_t kTypeSynchronizationEvent = 1;
    constexpr uint8_t kTypeMutant = 2;
    constexpr uint8_t kTypeSemaphore = 5;
    constexpr uint8_t kTypeThread = 6;
    constexpr uint8_t kTypeNotificationTimer = 8;
    constexpr uint8_t kTypeSynchronizationTimer = 9;

    constexpr uint32_t kEventBodySize = 0x10;
    constexpr uint32_t kSemaphoreBodySize = 0x14; // header + limit
    constexpr uint32_t kMutantBodySize = 0x20;
    constexpr uint32_t kTimerBodySize = 0x28;
    constexpr uint32_t kThreadBodySize = 0x200;      // zeroed; header and thread id (+332) modelled
    constexpr uint32_t kPcrSize = 0x2000;            // r13 block, zeroed except the fields below
    // PCR + 268 (u8): number of the hardware thread the code runs on. The title's graphics
    // interrupt handler (sub_826CB210) does `lbz r10,268(r13)` and clears bit (1 << r10) of
    // the GPU interrupt mailbox, and the GPU raises that interrupt for the CPU mask given in
    // the PM4 INTERRUPT packet (mask 4 = hardware thread 2 in the boot log).
    constexpr uint32_t kPcrCurrentProcessor = 268;
    // PCR + 256 (u32): the current thread object (KTHREAD*). Verified from the title's use:
    // its SetLastError paths (sub_821747B8, sub_82179580) store and GetLastError
    // (sub_821795D0) loads a per-thread error code at *(r13+256)+352, and sub_826BCD68
    // returns *(r13+256)+332, which the GPU hang check (sub_826DEB98) compares with an owner
    // value saved in the device (+10376), i.e. a per-thread id. Both offsets are the last-error
    // and thread-id fields of Xenia's X_KTHREAD (0x160, 0x14C). The hang check also reads
    // *(r13+256)+88 as a millisecond time base (it reports a hang when it advances by 2000);
    // that field is not modelled and stays 0, so the check never fires.
    constexpr uint32_t kPcrCurrentThread = 256;
    constexpr uint32_t kThreadId = 332;
    // PCR + 0 (u32): the thread's TLS block (Xenia X_KPCR::tls_ptr). Verified from the title:
    // sub_82575828 does `lwz r30,0(r13)` then `stwx r29,r31,r30` with r31 = 4, a static TLS
    // variable. With PCR + 0 left 0, every thread shared guest page 0 as its TLS block, and
    // thread 1's value at address 4 (0x4019ACF0) was seen by every other thread.
    constexpr uint32_t kPcrTls = 0;
    // KTHREAD + 0x68: the TLS block too, as Xenia's XThread::InitializeGuestObject.
    constexpr uint32_t kThreadTls = 0x68;
    // Xenia's kDefaultTlsSlotCount when the xex has no TLS header.
    constexpr uint32_t kDefaultTlsSlots = 1024;

    // Lowest hardware thread allowed by an affinity mask (0 if none).
    uint8_t ProcessorFromAffinity(uint32_t affinity)
    {
        for (uint8_t i = 0; i < 6; i++)
            if (affinity & (1u << i))
                return i;
        return 0;
    }

    void SetPcrProcessor(uint32_t pcr, uint8_t processor)
    {
        if (uint8_t* p = GuestMemory::GuestToHost<uint8_t>(pcr + kPcrCurrentProcessor); pcr != 0 && p != nullptr)
            *p = processor;
    }
    constexpr uint32_t kMinGuestStack = 256 * 1024;
    constexpr size_t kHostStackSize = 64ull * 1024 * 1024;
    constexpr size_t kMainHostStackSize = 256ull * 1024 * 1024;
    constexpr uint32_t X_CREATE_SUSPENDED = 0x1;
    // ExCreateThread flag 0x80: return the thread object (KTHREAD*) instead of a handle, as in
    // Xenia's ExCreateThread (Condemned's GPU setup used it). Condemned 2 never sets it: its
    // per-CPU threads (sub_82844C00, bl at 0x82844E58) are created with flags 1 (suspended) |
    // affinity << 24 and a handle, which it turns into the object with ObReferenceObjectByHandle
    // before KeSetBasePriorityThread(15), KeResumeThread and ObDereferenceObject.
    constexpr uint32_t X_CREATE_RETURN_OBJECT = 0x80;

    struct Object
    {
        uint8_t type = 0;
        uint32_t guest_addr = 0;
        bool signaled = false;  // guarded by g_dispatch
        uint32_t stamp = 0;     // adopted objects: the serial written to the header (see Adopt)
        virtual ~Object() = default;
    };

    struct Event : Object
    {
        bool manual_reset = false;
    };

    struct Semaphore : Object
    {
        int32_t count = 0, limit = 0; // guarded by g_dispatch; count mirrors the signal state
    };

    struct Mutant : Object
    {
        uint32_t owner = 0;     // guest thread id, 0 = free (g_dispatch)
        uint32_t recursion = 0; // g_dispatch
    };

    struct Timer : Object
    {
        bool manual_reset = false;
        bool armed = false; // g_dispatch
        std::chrono::steady_clock::time_point due{};
        std::chrono::milliseconds period{0};
    };

    struct ThreadExit
    {
        uint32_t code;
    };

    struct Thread : Object
    {
        std::unique_ptr<HostOs::Thread> host;
        uint32_t id = 0;
        uint32_t entry = 0;
        uint32_t arg_r3 = 0, arg_r4 = 0;
        uint32_t stack = 0, stack_size = 0, pcr = 0;
        uint32_t tls = 0; // TLS block: static data, then the dynamic slots
        int suspend_count = 0;      // guarded by g_dispatch
        int host_suspends = 0;      // host->Suspend calls not yet resumed (g_dispatch)
        bool resume_pending = false; // resumed while running; its next self-suspend returns (g_dispatch)
        bool started = false;
        // Start gate (ExCreateThread without CREATE_SUSPENDED): the new thread waits until its
        // creator blocks or yields, sets its affinity, or kStartGateTimeout passes, as on the
        // console, where the creator keeps its hardware thread until then. Started at once, the
        // BlitzWare file workers read their PCR processor number before the creator's
        // KeSetAffinityThread, took queue index -1 and waited on the wrong event: the first
        // package load never finished (start-up stalls, docs/phase2-first-frame.md). g_dispatch.
        uint32_t gate_creator = 0; // creator's thread id while the gate is closed, 0 = open
        uint32_t affinity = 0, priority = 0, disable_boost = 0;
        uint32_t exit_code = 0;
        PPCContext* ctx = nullptr;
        std::function<void(PPCContext&, uint8_t*)> host_body; // runtime-driven thread (no guest entry)
        std::string name;
        // User-mode APCs queued by NtQueueApcThread (guarded by g_dispatch), delivered on the
        // thread itself at its next alertable wait, as on the console and in Xenia.
        struct Apc
        {
            uint32_t routine = 0, context = 0, arg1 = 0, arg2 = 0;
        };
        std::vector<Apc> apcs;
    };

    std::mutex g_dispatch;
    std::condition_variable g_dispatch_cv;
    constexpr auto kStartGateTimeout = std::chrono::milliseconds(50);
    std::vector<Thread*> g_gated; // threads whose start gate is closed (g_dispatch)

    // Open the start gates of the threads `creator` made (g_dispatch held): it is about to
    // block or yield.
    void OpenStartGatesLocked(uint32_t creator)
    {
        if (creator == 0 || g_gated.empty())
            return;
        bool opened = false;
        for (auto it = g_gated.begin(); it != g_gated.end();)
            if ((*it)->gate_creator == creator)
            {
                (*it)->gate_creator = 0;
                it = g_gated.erase(it);
                opened = true;
            }
            else
                ++it;
        if (opened)
            g_dispatch_cv.notify_all();
    }

    void OpenStartGateLocked(Thread* t)
    {
        if (t->gate_creator == 0)
            return;
        t->gate_creator = 0;
        g_gated.erase(std::remove(g_gated.begin(), g_gated.end(), t), g_gated.end());
        g_dispatch_cv.notify_all();
    }

    std::mutex g_table_mutex;
    std::unordered_map<uint32_t, std::shared_ptr<Object>> g_handles;   // handle -> object
    std::unordered_map<uint32_t, std::shared_ptr<Object>> g_by_guest;  // guest body -> object
    std::unordered_map<uint32_t, std::shared_ptr<Thread>> g_threads;   // thread id -> thread
    uint32_t g_next_handle = Kernel::kFirstObjectHandle;
    std::atomic<uint32_t> g_next_thread_id{1};
    HostOs::Thread* g_main_thread_host = nullptr; // host thread of the title's first guest thread (lives in g_threads)

    thread_local Thread* t_thread = nullptr;

    uint32_t CurrentThreadIdLocked()
    {
        return t_thread != nullptr ? t_thread->id : 0;
    }

    void WriteSignalState(const Object& o)
    {
        GuestMemory::Write32(o.guest_addr + 4, o.signaled ? 1 : 0);
    }

    uint32_t AllocBody(uint8_t type, uint32_t size)
    {
        const uint32_t addr = GuestMemory::Alloc(size, 16);
        if (addr != 0)
        {
            GuestMemory::Base()[addr] = type;
            GuestMemory::Base()[addr + 2] = uint8_t(size / 4);
        }
        return addr;
    }

    uint32_t AddHandle(const std::shared_ptr<Object>& o)
    {
        std::lock_guard lock(g_table_mutex);
        const uint32_t h = g_next_handle;
        g_next_handle += 4;
        g_handles.emplace(h, o);
        g_by_guest.emplace(o->guest_addr, o);
        return h;
    }

    std::shared_ptr<Object> FromHandle(uint32_t handle)
    {
        if (handle == Kernel::kCurrentThreadHandle && t_thread != nullptr)
        {
            std::lock_guard lock(g_table_mutex);
            auto it = g_threads.find(t_thread->id);
            return it == g_threads.end() ? nullptr : it->second;
        }
        std::lock_guard lock(g_table_mutex);
        auto it = g_handles.find(handle);
        return it == g_handles.end() ? nullptr : it->second;
    }

    // Objects the game initialises in its own memory are adopted on first use and stamped as
    // Xenia does (XObject::GetNativeObject): the header's wait-list words become
    // { serial, kAdoptedSignature }. Memory the game frees and re-initialises (its inline
    // KeInitializeEvent rewrites the header and wait list) loses the stamp, so the next use
    // adopts the new object from the header instead of reusing the old host state (an old
    // signaled event would satisfy a wait on the new one at once).
    constexpr uint32_t kAdoptedSignature = 0x58454E00; // 'XEN\0', Xenia's kXObjSignature
    uint32_t g_next_stamp = 1; // g_table_mutex

    // Caller holds g_table_mutex.
    void Adopt(uint32_t ptr, const std::shared_ptr<Object>& o)
    {
        o->stamp = g_next_stamp++;
        GuestMemory::Write32(ptr + 8, o->stamp);
        GuestMemory::Write32(ptr + 12, kAdoptedSignature);
        g_by_guest[ptr] = o;
    }

    // Object for a guest body pointer; game-initialised events and semaphores are adopted on
    // first use (and again after the game re-initialises the memory, see Adopt).
    std::shared_ptr<Object> FromPointer(uint32_t ptr)
    {
        if (ptr == 0)
            return nullptr;
        std::lock_guard lock(g_table_mutex);
        auto it = g_by_guest.find(ptr);
        if (it != g_by_guest.end())
        {
            const Object& o = *it->second;
            if (o.stamp == 0 ||
                (GuestMemory::Read32(ptr + 8) == o.stamp && GuestMemory::Read32(ptr + 12) == kAdoptedSignature))
                return it->second;
            LOG_KERNEL(TRACE, "Object at 0x%08X was re-initialised by the title (type %u -> %u): adopting it again", ptr,
                       o.type, GuestMemory::Base()[ptr]);
        }
        const uint8_t type = GuestMemory::Base()[ptr];
        if (type == kTypeSemaphore)
        {
            // Initialised by the game itself (KeInitializeSemaphore registers its own).
            auto sem = std::make_shared<Semaphore>();
            sem->type = type;
            sem->guest_addr = ptr;
            sem->count = int32_t(GuestMemory::Read32(ptr + 4));
            sem->limit = int32_t(GuestMemory::Read32(ptr + 0x10));
            Adopt(ptr, sem);
            return sem;
        }
        if (type != kTypeNotificationEvent && type != kTypeSynchronizationEvent)
        {
            LOG_KERNEL(WARN, "Object at 0x%08X has dispatcher type %u: not supported yet", ptr, type);
            g_by_guest.erase(ptr); // a stale adoption of earlier contents
            return nullptr;
        }
        auto ev = std::make_shared<Event>();
        ev->type = type;
        ev->guest_addr = ptr;
        ev->manual_reset = type == kTypeNotificationEvent;
        ev->signaled = GuestMemory::Read32(ptr + 4) != 0;
        Adopt(ptr, ev);
        return ev;
    }

    // Deadline from a guest timeout pointer; nullopt = infinite.
    std::optional<std::chrono::steady_clock::time_point> Deadline(uint32_t timeout_ptr)
    {
        if (timeout_ptr == 0)
            return std::nullopt;
        const int64_t t = int64_t((uint64_t(GuestMemory::Read32(timeout_ptr)) << 32) | GuestMemory::Read32(timeout_ptr + 4));
        int64_t relative_100ns;
        if (t <= 0)
        {
            relative_100ns = -t;
        }
        else
        {
            FILETIME now;
            GetSystemTimeAsFileTime(&now);
            const int64_t n = int64_t((uint64_t(now.dwHighDateTime) << 32) | now.dwLowDateTime);
            relative_100ns = t > n ? t - n : 0;
        }
        return std::chrono::steady_clock::now() + std::chrono::microseconds(relative_100ns / 10);
    }

    // ---- dispatcher state (all under g_dispatch) --------------------------------------

    void WriteState(Object& o)
    {
        if (auto* sem = dynamic_cast<Semaphore*>(&o))
            GuestMemory::Write32(o.guest_addr + 4, uint32_t(sem->count));
        else if (auto* m = dynamic_cast<Mutant*>(&o))
            GuestMemory::Write32(o.guest_addr + 4, m->owner == 0 ? 1 : 0);
        else
            WriteSignalState(o);
    }

    // Timers signal when their due time passes (checked whenever a waiter looks).
    void UpdateTimer(Timer& t, std::chrono::steady_clock::time_point now)
    {
        if (t.armed && !t.signaled && now >= t.due)
        {
            t.signaled = true;
            if (t.period.count() > 0)
                t.due += t.period;
            else
                t.armed = false;
            WriteSignalState(t);
        }
    }

    bool IsReady(Object& o, uint32_t self)
    {
        if (auto* sem = dynamic_cast<Semaphore*>(&o))
            return sem->count > 0;
        if (auto* m = dynamic_cast<Mutant*>(&o))
            return m->owner == 0 || m->owner == self;
        if (auto* t = dynamic_cast<Timer*>(&o))
            UpdateTimer(*t, std::chrono::steady_clock::now());
        return o.signaled;
    }

    // A wait on `o` was satisfied: consume what the wait consumes.
    void Satisfy(Object& o, uint32_t self)
    {
        if (auto* ev = dynamic_cast<Event*>(&o); ev != nullptr && !ev->manual_reset)
            ev->signaled = false;
        else if (auto* sem = dynamic_cast<Semaphore*>(&o))
            sem->count--;
        else if (auto* m = dynamic_cast<Mutant*>(&o))
        {
            m->owner = self;
            m->recursion++;
        }
        else if (auto* t = dynamic_cast<Timer*>(&o); t != nullptr && !t->manual_reset)
            t->signaled = false;
        WriteState(o);
    }

    // Earliest armed timer due time among `objs` (wakes a waiter whose timer fires).
    std::optional<std::chrono::steady_clock::time_point> NextTimerDue(const std::vector<std::shared_ptr<Object>>& objs)
    {
        std::optional<std::chrono::steady_clock::time_point> next;
        for (const auto& o : objs)
            if (auto* t = dynamic_cast<Timer*>(o.get()); t != nullptr && t->armed && !t->signaled)
                if (!next || t->due < *next)
                    next = t->due;
        return next;
    }

    // Wait for all (`wait_all`) or any of `objs`. Returns STATUS_WAIT_0 + index (any),
    // STATUS_SUCCESS (all) or STATUS_TIMEOUT. As Xenia's XObject::WaitMultiple.
    constexpr uint32_t X_STATUS_USER_APC = 0x000000C0;
    // Internal result of WaitObjects: an alertable wait found queued APCs (the caller delivers
    // them, then returns X_STATUS_USER_APC).
    constexpr uint32_t kWaitApcPending = 0xFFFFFFFFu;

    bool ApcPendingLocked(bool alertable)
    {
        return alertable && t_thread != nullptr && !t_thread->apcs.empty();
    }

    uint32_t WaitObjects(const std::vector<std::shared_ptr<Object>>& objs, bool wait_all, uint32_t timeout_ptr,
                         bool alertable = false)
    {
        const auto deadline = Deadline(timeout_ptr);
        std::unique_lock lock(g_dispatch);
        const uint32_t self = CurrentThreadIdLocked();
        OpenStartGatesLocked(self);
        for (;;)
        {
            if (ApcPendingLocked(alertable))
                return kWaitApcPending;
            if (wait_all)
            {
                bool all = true;
                for (const auto& o : objs)
                    all = all && IsReady(*o, self);
                if (all)
                {
                    for (const auto& o : objs)
                        Satisfy(*o, self);
                    return X_STATUS_SUCCESS;
                }
            }
            else
            {
                for (size_t i = 0; i < objs.size(); i++)
                    if (IsReady(*objs[i], self))
                    {
                        Satisfy(*objs[i], self);
                        return uint32_t(i); // STATUS_WAIT_0 + i
                    }
            }
            const auto now = std::chrono::steady_clock::now();
            if (deadline && now >= *deadline)
                return X_STATUS_TIMEOUT;
            auto wake = deadline;
            if (const auto timer = NextTimerDue(objs); timer && (!wake || *timer < *wake))
                wake = timer;
            if (wake)
                g_dispatch_cv.wait_until(lock, *wake);
            else
                g_dispatch_cv.wait(lock);
        }
    }

    uint32_t Wait(const std::shared_ptr<Object>& o, uint32_t timeout_ptr, bool alertable = false)
    {
        return WaitObjects({o}, true, timeout_ptr, alertable);
    }

    // Run the current thread's queued APCs (normal_routine(normal_context, arg1, arg2), as
    // Xenia's XThread::DeliverAPCs) on this thread, outside g_dispatch. Returns how many ran.
    size_t DeliverApcs(PPCContext& ctx, uint8_t* base)
    {
        size_t delivered = 0;
        for (;;)
        {
            Thread::Apc apc;
            {
                std::lock_guard lock(g_dispatch);
                if (t_thread == nullptr || t_thread->apcs.empty())
                    return delivered;
                apc = t_thread->apcs.front();
                t_thread->apcs.erase(t_thread->apcs.begin());
            }
            // The first deliveries at INFO (start-up file loading runs through APCs; Sneak
            // King's intermittent stall before its first frame, docs/phase2-first-frame.md).
            static std::atomic<uint32_t> logged{0};
            if (logged.fetch_add(1) < 400)
                LOG_KERNEL(INFO, "APC %08X(%08X, %08X, %08X) on thread %u", apc.routine, apc.context, apc.arg1, apc.arg2,
                           t_thread->id);
            else
                LOG_KERNEL(TRACE, "APC %08X(%08X, %08X, %08X) on thread %u", apc.routine, apc.context, apc.arg1, apc.arg2,
                           t_thread->id);
            const uint64_t lr = ctx.lr, ctr = ctx.ctr.u64;
            ctx.r3.u64 = apc.context;
            ctx.r4.u64 = apc.arg1;
            ctx.r5.u64 = apc.arg2;
            ctx.ctr.u64 = apc.routine;
            PPCFunc* fn = PPC_LOOKUP_FUNC(base, apc.routine);
            fn(ctx, base);
            ctx.lr = lr;
            ctx.ctr.u64 = ctr;
            delivered++;
        }
    }

    // Finish an alertable wait: deliver APCs if the wait was cut short for them.
    uint32_t FinishWait(uint32_t status, PPCContext& ctx, uint8_t* base)
    {
        if (status != kWaitApcPending)
            return status;
        DeliverApcs(ctx, base);
        return X_STATUS_USER_APC;
    }

    // Returns the previous state, or -1 if `o` is not an event.
    int SetEvent(const std::shared_ptr<Object>& o, bool state)
    {
        auto* ev = dynamic_cast<Event*>(o.get());
        if (ev == nullptr)
            return -1;
        std::lock_guard lock(g_dispatch);
        const int previous = ev->signaled ? 1 : 0;
        ev->signaled = state;
        WriteSignalState(*ev);
        if (state)
            g_dispatch_cv.notify_all();
        return previous;
    }

    // ---- threads -------------------------------------------------------------------

    void RunThreadBody(Thread* t)
    {
        uint8_t* base = GuestMemory::Base();
        auto* ctx = static_cast<PPCContext*>(_aligned_malloc(sizeof(PPCContext), alignof(PPCContext)));
        memset(static_cast<void*>(ctx), 0, sizeof(PPCContext));
        ctx->msr = 0x200A000; // memset cleared the default member initializer (ppc_context.h)
        ctx->r1.u64 = t->stack + t->stack_size - 0x100;
        ctx->r13.u64 = t->pcr;
        ctx->r3.u64 = t->arg_r3;
        ctx->r4.u64 = t->arg_r4;
        ctx->fpscr.loadFromHost();
        t->ctx = ctx;

        uint32_t exit_code = 0;
        if (t->host_body)
        {
            t->host_body(*ctx, base);
        }
        else if (t->entry < PPC_CODE_BASE || t->entry >= PPC_CODE_BASE + PPC_CODE_SIZE)
        {
            LOG_KERNEL(ERROR, "Thread %u: entry 0x%08X is outside the code range", t->id, t->entry);
        }
        else
        {
            try
            {
                ctx->ctr.u64 = t->entry; // as a bctrl would leave it (--trace-lr relies on ctr)
                PPCFunc* fn = PPC_LOOKUP_FUNC(base, t->entry);
                fn(*ctx, base);
                exit_code = ctx->r3.u32;
            }
            catch (const ThreadExit& e)
            {
                exit_code = e.code;
            }
        }
        LOG_KERNEL(INFO, "Thread %u (entry 0x%08X) exited with 0x%08X", t->id, t->entry, exit_code);
        std::lock_guard lock(g_dispatch);
        t->exit_code = exit_code;
        t->signaled = true;
        WriteSignalState(*t);
        g_dispatch_cv.notify_all();
    }

    void HostThreadProc(Thread* t)
    {
        t_thread = t;
        {
            std::unique_lock lock(g_dispatch);
            if (t->gate_creator != 0 && !g_dispatch_cv.wait_for(lock, kStartGateTimeout, [&] { return t->gate_creator == 0; }))
                OpenStartGateLocked(t); // the creator kept running: start anyway
            g_dispatch_cv.wait(lock, [&] { return t->suspend_count <= 0; });
            t->started = true;
        }
        RunThreadBody(t);
    }

    std::shared_ptr<Thread> CreateThreadObject(uint32_t entry, uint32_t r3, uint32_t r4, uint32_t stack_size,
                                               bool suspended, size_t host_stack, uint32_t affinity = 0, uint32_t gate_creator = 0)
    {
        auto t = std::make_shared<Thread>();
        t->type = kTypeThread;
        t->guest_addr = AllocBody(kTypeThread, kThreadBodySize);
        t->id = g_next_thread_id.fetch_add(1);
        t->entry = entry;
        t->arg_r3 = r3;
        t->arg_r4 = r4;
        t->stack_size = (stack_size > kMinGuestStack ? stack_size + 0xFFFF : kMinGuestStack) & ~0xFFFFu;
        t->stack = GuestMemory::Alloc(t->stack_size, 0x10000);
        t->pcr = GuestMemory::Alloc(kPcrSize, 0x1000);
        const GuestMemory::XexTls& tls = GuestMemory::XexTlsInfo();
        const uint32_t static_size = tls.slot_count != 0 ? tls.data_size : 0;
        t->tls = GuestMemory::Alloc(static_size + Kernel::TlsSlotCount() * 4, 16); // zeroed
        t->suspend_count = suspended ? 1 : 0;
        if (t->guest_addr == 0 || t->stack == 0 || t->pcr == 0 || t->tls == 0)
            return nullptr;
        // Static TLS starts as the xex template (Xenia copies raw_data_size bytes; the rest of
        // data_size stays zero).
        for (uint32_t k = 0; static_size != 0 && tls.raw_data_address != 0 && k < std::min<uint32_t>(tls.raw_data_size, static_size); k++)
            GuestMemory::Write8(t->tls + k, GuestMemory::Base()[tls.raw_data_address + k]);
        GuestMemory::Write32(t->pcr + kPcrTls, t->tls);
        GuestMemory::Write32(t->guest_addr + kThreadTls, t->tls);
        GuestMemory::Write32(t->pcr + kPcrCurrentThread, t->guest_addr);
        GuestMemory::Write32(t->guest_addr + kThreadId, t->id);
        // Affinity and the PCR processor number before the thread can run (they were set after
        // the host thread started, racing the thread's first PCR read).
        t->affinity = affinity;
        SetPcrProcessor(t->pcr, ProcessorFromAffinity(affinity));
        if (gate_creator != 0)
        {
            std::lock_guard lock(g_dispatch);
            t->gate_creator = gate_creator;
            g_gated.push_back(t.get());
        }
        {
            std::lock_guard lock(g_table_mutex);
            g_threads.emplace(t->id, t);
        }
        Thread* raw = t.get();
        t->host = HostOs::Thread::Start(host_stack, [raw] { HostThreadProc(raw); });
        if (t->host == nullptr)
            return nullptr; // logged by HostOs::Thread::Start
        return t;
    }

    std::shared_ptr<Thread> ThreadFromPointer(uint32_t ptr)
    {
        auto o = FromPointer(ptr);
        return std::dynamic_pointer_cast<Thread>(o);
    }
}

namespace Kernel
{
    uint32_t TlsSlotCount()
    {
        const uint32_t n = GuestMemory::XexTlsInfo().slot_count;
        return n != 0 ? n : kDefaultTlsSlots;
    }

    uint32_t CurrentTlsSlots()
    {
        if (t_thread == nullptr || t_thread->tls == 0)
            return 0;
        const GuestMemory::XexTls& tls = GuestMemory::XexTlsInfo();
        return t_thread->tls + (tls.slot_count != 0 ? tls.data_size : 0);
    }

    bool SetEventHandle(uint32_t handle)
    {
        auto o = FromHandle(handle);
        return o != nullptr && SetEvent(o, true) >= 0;
    }

    bool QueueApcToCurrentThread(uint32_t routine, uint32_t context, uint32_t arg1, uint32_t arg2)
    {
        std::lock_guard lock(g_dispatch);
        if (t_thread == nullptr)
            return false;
        t_thread->apcs.push_back({routine, context, arg1, arg2});
        g_dispatch_cv.notify_all();
        return true;
    }

    void QueueIoCompletionApc(uint32_t routine, uint32_t context, uint32_t io_status)
    {
        if ((routine & ~1u) == 0 || context == 0)
            return;
        if (!QueueApcToCurrentThread(routine & ~1u, context, io_status, 0))
            LOG_KERNEL(WARN, "I/O completion APC %08X: not on a guest thread, dropped", routine);
    }

    bool ResetEventHandle(uint32_t handle)
    {
        auto o = FromHandle(handle);
        return o != nullptr && SetEvent(o, false) >= 0;
    }

    uint32_t CreateEventHandle(bool manual_reset, bool initial_state)
    {
        auto ev = std::make_shared<Event>();
        ev->type = manual_reset ? kTypeNotificationEvent : kTypeSynchronizationEvent;
        ev->manual_reset = manual_reset;
        ev->signaled = initial_state;
        ev->guest_addr = AllocBody(ev->type, kEventBodySize);
        if (ev->guest_addr == 0)
            return 0;
        WriteSignalState(*ev);
        return AddHandle(ev);
    }

    bool CloseObjectHandle(uint32_t handle)
    {
        // The object (and its guest body) stays alive: Ke*/Ob* callers may still hold the
        // body pointer, and a thread keeps running after its handle is closed.
        std::lock_guard lock(g_table_mutex);
        return g_handles.erase(handle) != 0;
    }

    bool StartMainThread(uint32_t entry)
    {
        auto t = CreateThreadObject(entry, 0, 0, 1024 * 1024, false, kMainHostStackSize);
        if (t == nullptr)
            return false;
        AddHandle(t);
        g_main_thread_host = t->host.get();
        LOG_KERNEL(INFO, "Main thread %u: entry 0x%08X, stack 0x%08X-0x%08X, r13 placeholder 0x%08X (zeroed)", t->id,
                   entry, t->stack, t->stack + t->stack_size, t->pcr);
        return true;
    }

    bool WaitMainThread(uint32_t timeout_ms)
    {
        return g_main_thread_host == nullptr || g_main_thread_host->Wait(timeout_ms);
    }

    bool RunMainThread(uint32_t entry, uint32_t timeout_ms)
    {
        return !StartMainThread(entry) || WaitMainThread(timeout_ms);
    }

    void LogAllThreads()
    {
        std::lock_guard lock(g_table_mutex);
        for (const auto& [id, t] : g_threads)
        {
            const PPCContext* c = t->ctx;
            if (c == nullptr)
            {
                LOG_KERNEL(ERROR, "  thread %u: entry 0x%08X not started (suspend %d)", id, t->entry, t->suspend_count);
                continue;
            }
            LOG_KERNEL(ERROR, "  thread %u: entry 0x%08X %s lr=%08X ctr=%08X r1=%08X r3=%08X r4=%08X r31=%08X", id, t->entry,
                       t->signaled ? "exited" : "running", uint32_t(c->lr), c->ctr.u32, c->r1.u32, c->r3.u32, c->r4.u32,
                       c->r31.u32);
            // Guest back chain: 0(r1) = caller frame; functions save LR at -8 of the caller's
            // frame (stw r12,-8(r1) before stwu), so return addresses are at frame - 8.
            char chain[512];
            int len = 0;
            uint32_t frame = c->r1.u32;
            for (int i = 0; i < 16 && frame >= t->stack && frame < t->stack + t->stack_size; i++)
            {
                const uint32_t next = GuestMemory::Read32(frame);
                if (next <= frame || next >= t->stack + t->stack_size)
                    break;
                len += snprintf(chain + len, sizeof(chain) - len, " %08X", GuestMemory::Read32(next - 8));
                frame = next;
            }
            if (len > 0)
                LOG_KERNEL(ERROR, "    return addresses:%s", chain);
        }
    }

    void WhileAllThreadsStop(const std::function<void()>& what)
    {
        std::lock_guard lock(g_table_mutex);
        std::vector<Thread*> stopped;
        stopped.reserve(g_threads.size()); // now: a stopped thread may hold the heap's lock
        {
            // Under the lock, so that no thread stops while it holds it. One that the game has stopped already is left alone: off Windows a
            // thread's stops are not counted, and our resume would wake it.
            std::lock_guard dispatch(g_dispatch);
            for (const auto& [id, t] : g_threads)
                if (t->host && t->host_suspends == 0)
                {
                    t->host->Suspend();
                    stopped.push_back(t.get());
                }
        }
        what();
        for (Thread* t : stopped)
            t->host->Resume();
    }

    uint32_t StartRuntimeThread(const char* name, std::function<void(PPCContext&, uint8_t*)> body)
    {
        auto t = CreateThreadObject(0, 0, 0, 0, true, kHostStackSize);
        if (t == nullptr)
            return 0;
        t->name = name;
        t->host_body = std::move(body);
        {
            std::lock_guard lock(g_dispatch);
            t->suspend_count = 0;
            g_dispatch_cv.notify_all();
        }
        LOG_KERNEL(INFO, "Runtime thread %u: %s", t->id, name);
        return t->id;
    }

    void SetCurrentProcessor(uint8_t processor)
    {
        if (t_thread != nullptr)
            SetPcrProcessor(t_thread->pcr, processor);
    }

    PPCContext* CurrentContext()
    {
        return t_thread != nullptr ? t_thread->ctx : nullptr;
    }

    uint32_t CurrentThreadId()
    {
        return t_thread != nullptr ? t_thread->id : 0;
    }
}

// ---------------------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------------------

// NtCreateEvent(u32* handle_out, OBJECT_ATTRIBUTES* attrs, u32 event_type, u32 initial_state)
// event_type 0 = notification (manual reset), 1 = synchronization (auto reset).
PPC_FUNC(__imp__NtCreateEvent)
{
    (void)base;
    IMPORT_ENTER(NtCreateEvent);
    const uint32_t handle_out = ctx.r3.u32, attrs = ctx.r4.u32, type = ctx.r5.u32, initial = ctx.r6.u32;
    if (attrs != 0 && GuestMemory::Read32(attrs + 4) != 0)
        LOG_KERNEL(WARN, "NtCreateEvent: named events are not shared yet (attrs 0x%08X, lr=%08X)", attrs,
                   uint32_t(ctx.lr));
    auto ev = std::make_shared<Event>();
    ev->type = type == 0 ? kTypeNotificationEvent : kTypeSynchronizationEvent;
    ev->manual_reset = type == 0;
    ev->signaled = initial != 0;
    ev->guest_addr = AllocBody(ev->type, kEventBodySize);
    if (ev->guest_addr == 0)
    {
        ctx.r3.u64 = X_STATUS_NO_MEMORY;
        return;
    }
    WriteSignalState(*ev);
    const uint32_t h = AddHandle(ev);
    if (handle_out != 0)
        GuestMemory::Write32(handle_out, h);
    LOG_KERNEL(TRACE, "NtCreateEvent -> %08X (%s, initial %u)", h, ev->manual_reset ? "manual" : "auto", initial);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// NtSetEvent(u32 handle, u32* previous_state)
PPC_FUNC(__imp__NtSetEvent)
{
    (void)base;
    IMPORT_ENTER(NtSetEvent);
    const int previous = SetEvent(FromHandle(ctx.r3.u32), true);
    if (previous < 0)
    {
        LOG_KERNEL(WARN, "NtSetEvent: %08X is not an event (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    if (ctx.r4.u32 != 0)
        GuestMemory::Write32(ctx.r4.u32, uint32_t(previous));
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// NtClearEvent(u32 handle)
PPC_FUNC(__imp__NtClearEvent)
{
    (void)base;
    IMPORT_ENTER(NtClearEvent);
    if (SetEvent(FromHandle(ctx.r3.u32), false) < 0)
    {
        LOG_KERNEL(WARN, "NtClearEvent: %08X is not an event (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// KeSetEvent(KEVENT* event, u32 increment, u32 wait) -> previous state
PPC_FUNC(__imp__KeSetEvent)
{
    (void)base;
    IMPORT_ENTER(KeSetEvent);
    const int previous = SetEvent(FromPointer(ctx.r3.u32), true);
    if (previous < 0)
        LOG_KERNEL(WARN, "KeSetEvent: 0x%08X is not an event (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
    ctx.r3.u64 = previous < 0 ? 0 : uint32_t(previous);
}

// KeResetEvent(KEVENT* event) -> previous state
PPC_FUNC(__imp__KeResetEvent)
{
    (void)base;
    IMPORT_ENTER(KeResetEvent);
    const int previous = SetEvent(FromPointer(ctx.r3.u32), false);
    if (previous < 0)
        LOG_KERNEL(WARN, "KeResetEvent: 0x%08X is not an event (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
    ctx.r3.u64 = previous < 0 ? 0 : uint32_t(previous);
}

// ---------------------------------------------------------------------------------------
// Waits
// ---------------------------------------------------------------------------------------

// NtWaitForSingleObjectEx(u32 handle, u32 wait_mode, u32 alertable, u64* timeout)
PPC_FUNC(__imp__NtWaitForSingleObjectEx)
{
    IMPORT_ENTER(NtWaitForSingleObjectEx);
    auto o = FromHandle(ctx.r3.u32);
    if (o == nullptr)
    {
        LOG_KERNEL(WARN, "NtWaitForSingleObjectEx: invalid handle %08X (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    ctx.r3.u64 = FinishWait(Wait(o, ctx.r6.u32, ctx.r5.u32 != 0), ctx, base);
}

// KeWaitForSingleObject(void* object, u32 wait_reason, u32 processor_mode, u32 alertable, u64* timeout)
PPC_FUNC(__imp__KeWaitForSingleObject)
{
    IMPORT_ENTER(KeWaitForSingleObject);
    auto o = FromPointer(ctx.r3.u32);
    if (o == nullptr)
    {
        LOG_KERNEL(WARN, "KeWaitForSingleObject: unsupported object 0x%08X (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_PARAMETER;
        return;
    }
    ctx.r3.u64 = FinishWait(Wait(o, ctx.r7.u32, ctx.r6.u32 != 0), ctx, base);
}

// ---------------------------------------------------------------------------------------
// Semaphores, mutants, timers (new imports in Condemned 2; signatures and results as Xenia)
// ---------------------------------------------------------------------------------------

static void WarnNamed(const char* fn, uint32_t attrs, uint32_t lr)
{
    if (attrs != 0 && GuestMemory::Read32(attrs + 4) != 0)
        LOG_KERNEL(WARN, "%s: named objects are not shared yet (attrs 0x%08X, lr=%08X)", fn, attrs, lr);
}

static uint32_t ReleaseSemaphoreObject(Semaphore& sem, int32_t release, const char* fn, uint32_t lr)
{
    std::lock_guard lock(g_dispatch);
    const int32_t previous = sem.count;
    if (release <= 0 || int64_t(sem.count) + release > sem.limit)
        LOG_KERNEL(WARN, "%s: release %d on 0x%08X (count %d, limit %d) passes the limit (lr=%08X)", fn, release,
                   sem.guest_addr, sem.count, sem.limit, lr);
    sem.count = int32_t(std::min<int64_t>(int64_t(sem.count) + std::max<int32_t>(release, 0), sem.limit));
    WriteState(sem);
    g_dispatch_cv.notify_all();
    return uint32_t(previous);
}

// KeInitializeSemaphore(KSEMAPHORE* sem, s32 count, s32 limit)
PPC_FUNC(__imp__KeInitializeSemaphore)
{
    (void)base;
    IMPORT_ENTER(KeInitializeSemaphore);
    const uint32_t ptr = ctx.r3.u32;
    auto sem = std::make_shared<Semaphore>();
    sem->type = kTypeSemaphore;
    sem->guest_addr = ptr;
    sem->count = int32_t(ctx.r4.u32);
    sem->limit = int32_t(ctx.r5.u32);
    GuestMemory::Base()[ptr] = kTypeSemaphore;
    GuestMemory::Base()[ptr + 2] = uint8_t(kSemaphoreBodySize / 4);
    GuestMemory::Write32(ptr + 0x10, uint32_t(sem->limit));
    {
        std::lock_guard lock(g_dispatch);
        WriteState(*sem);
    }
    {
        std::lock_guard lock(g_table_mutex);
        Adopt(ptr, sem);
    }
    LOG_KERNEL(TRACE, "KeInitializeSemaphore 0x%08X count %d limit %d (lr=%08X)", ptr, sem->count, sem->limit,
               uint32_t(ctx.lr));
}

// KeReleaseSemaphore(KSEMAPHORE* sem, u32 increment, s32 adjustment, u32 wait) -> previous count
PPC_FUNC(__imp__KeReleaseSemaphore)
{
    (void)base;
    IMPORT_ENTER(KeReleaseSemaphore);
    auto sem = std::dynamic_pointer_cast<Semaphore>(FromPointer(ctx.r3.u32));
    if (sem == nullptr)
    {
        LOG_KERNEL(WARN, "KeReleaseSemaphore: 0x%08X is not a semaphore (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
        ctx.r3.u64 = 0;
        return;
    }
    ctx.r3.u64 = ReleaseSemaphoreObject(*sem, int32_t(ctx.r5.u32), "KeReleaseSemaphore", uint32_t(ctx.lr));
}

// NtCreateSemaphore(u32* handle_out, OBJECT_ATTRIBUTES* attrs, s32 count, s32 limit)
PPC_FUNC(__imp__NtCreateSemaphore)
{
    (void)base;
    IMPORT_ENTER(NtCreateSemaphore);
    const uint32_t handle_out = ctx.r3.u32;
    WarnNamed("NtCreateSemaphore", ctx.r4.u32, uint32_t(ctx.lr));
    const int32_t count = int32_t(ctx.r5.u32), limit = int32_t(ctx.r6.u32);
    if (limit <= 0 || count < 0 || count > limit)
    {
        if (handle_out != 0)
            GuestMemory::Write32(handle_out, 0);
        ctx.r3.u64 = X_STATUS_INVALID_PARAMETER;
        return;
    }
    auto sem = std::make_shared<Semaphore>();
    sem->type = kTypeSemaphore;
    sem->count = count;
    sem->limit = limit;
    sem->guest_addr = AllocBody(kTypeSemaphore, kSemaphoreBodySize);
    if (sem->guest_addr == 0)
    {
        ctx.r3.u64 = X_STATUS_NO_MEMORY;
        return;
    }
    GuestMemory::Write32(sem->guest_addr + 0x10, uint32_t(limit));
    {
        std::lock_guard lock(g_dispatch);
        WriteState(*sem);
    }
    const uint32_t h = AddHandle(sem);
    if (handle_out != 0)
        GuestMemory::Write32(handle_out, h);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// NtReleaseSemaphore(u32 handle, s32 release_count, s32* previous_count)
PPC_FUNC(__imp__NtReleaseSemaphore)
{
    (void)base;
    IMPORT_ENTER(NtReleaseSemaphore);
    auto sem = std::dynamic_pointer_cast<Semaphore>(FromHandle(ctx.r3.u32));
    uint32_t previous = 0;
    uint32_t status = X_STATUS_SUCCESS;
    if (sem == nullptr)
        status = X_STATUS_INVALID_HANDLE;
    else
        previous = ReleaseSemaphoreObject(*sem, int32_t(ctx.r4.u32), "NtReleaseSemaphore", uint32_t(ctx.lr));
    if (ctx.r5.u32 != 0)
        GuestMemory::Write32(ctx.r5.u32, previous);
    ctx.r3.u64 = status;
}

// NtCreateMutant(u32* handle_out, OBJECT_ATTRIBUTES* attrs, u32 initial_owner)
PPC_FUNC(__imp__NtCreateMutant)
{
    (void)base;
    IMPORT_ENTER(NtCreateMutant);
    const uint32_t handle_out = ctx.r3.u32;
    WarnNamed("NtCreateMutant", ctx.r4.u32, uint32_t(ctx.lr));
    auto m = std::make_shared<Mutant>();
    m->type = kTypeMutant;
    m->guest_addr = AllocBody(kTypeMutant, kMutantBodySize);
    if (m->guest_addr == 0)
    {
        ctx.r3.u64 = X_STATUS_NO_MEMORY;
        return;
    }
    {
        std::lock_guard lock(g_dispatch);
        if (ctx.r5.u32 != 0)
        {
            m->owner = CurrentThreadIdLocked();
            m->recursion = 1;
        }
        WriteState(*m);
    }
    const uint32_t h = AddHandle(m);
    if (handle_out != 0)
        GuestMemory::Write32(handle_out, h);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// NtReleaseMutant(u32 handle, u32 unknown) -> NTSTATUS
PPC_FUNC(__imp__NtReleaseMutant)
{
    (void)base;
    IMPORT_ENTER(NtReleaseMutant);
    auto m = std::dynamic_pointer_cast<Mutant>(FromHandle(ctx.r3.u32));
    if (m == nullptr)
    {
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    std::lock_guard lock(g_dispatch);
    if (m->owner != CurrentThreadIdLocked() || m->recursion == 0)
    {
        LOG_KERNEL(WARN, "NtReleaseMutant: %08X not owned by thread %u (owner %u, lr=%08X)", ctx.r3.u32,
                   CurrentThreadIdLocked(), m->owner, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_MUTANT_NOT_OWNED;
        return;
    }
    if (--m->recursion == 0)
    {
        m->owner = 0;
        g_dispatch_cv.notify_all();
    }
    WriteState(*m);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// NtCreateTimer(u32* handle_out, OBJECT_ATTRIBUTES* attrs, u32 timer_type)
// timer_type 0 = notification (manual reset), 1 = synchronization (auto reset).
PPC_FUNC(__imp__NtCreateTimer)
{
    (void)base;
    IMPORT_ENTER(NtCreateTimer);
    const uint32_t handle_out = ctx.r3.u32;
    WarnNamed("NtCreateTimer", ctx.r4.u32, uint32_t(ctx.lr));
    auto t = std::make_shared<Timer>();
    t->manual_reset = ctx.r5.u32 == 0;
    t->type = t->manual_reset ? kTypeNotificationTimer : kTypeSynchronizationTimer;
    t->guest_addr = AllocBody(t->type, kTimerBodySize);
    if (t->guest_addr == 0)
    {
        ctx.r3.u64 = X_STATUS_NO_MEMORY;
        return;
    }
    const uint32_t h = AddHandle(t);
    if (handle_out != 0)
        GuestMemory::Write32(handle_out, h);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// NtSetTimerEx(u32 handle, s64* due_time, void* apc_routine, u32 unk_one, void* apc_arg,
//              u32 resume, u32 period_ms, u32 unk_zero)
PPC_FUNC(__imp__NtSetTimerEx)
{
    (void)base;
    IMPORT_ENTER(NtSetTimerEx);
    auto t = std::dynamic_pointer_cast<Timer>(FromHandle(ctx.r3.u32));
    if (t == nullptr)
    {
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    if (ctx.r5.u32 != 0)
        LOG_KERNEL(WARN, "NtSetTimerEx: APC routine 0x%08X (arg 0x%08X) is not delivered yet (lr=%08X)", ctx.r5.u32,
                   ctx.r7.u32, uint32_t(ctx.lr));
    const auto due = Deadline(ctx.r4.u32);
    std::lock_guard lock(g_dispatch);
    t->due = due.value_or(std::chrono::steady_clock::now());
    t->period = std::chrono::milliseconds(ctx.r9.u32);
    t->armed = true;
    t->signaled = false;
    WriteSignalState(*t);
    g_dispatch_cv.notify_all();
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// NtCancelTimer(u32 handle, u32* current_state)
PPC_FUNC(__imp__NtCancelTimer)
{
    (void)base;
    IMPORT_ENTER(NtCancelTimer);
    auto t = std::dynamic_pointer_cast<Timer>(FromHandle(ctx.r3.u32));
    uint32_t status = X_STATUS_SUCCESS;
    if (t == nullptr)
        status = X_STATUS_INVALID_HANDLE;
    else
    {
        std::lock_guard lock(g_dispatch);
        t->armed = false;
    }
    if (ctx.r4.u32 != 0)
        GuestMemory::Write32(ctx.r4.u32, 0); // as Xenia
    ctx.r3.u64 = status;
}

// KeWaitForMultipleObjects(u32 count, void** objects, u32 wait_type, u32 wait_reason,
//                          u32 processor_mode, u32 alertable, u64* timeout, void* wait_blocks)
// wait_type 0 = WaitAll, 1 = WaitAny.
PPC_FUNC(__imp__KeWaitForMultipleObjects)
{
    IMPORT_ENTER(KeWaitForMultipleObjects);
    std::vector<std::shared_ptr<Object>> objs;
    for (uint32_t i = 0; i < ctx.r3.u32; i++)
    {
        auto o = FromPointer(GuestMemory::Read32(ctx.r4.u32 + i * 4));
        if (o == nullptr)
        {
            LOG_KERNEL(WARN, "KeWaitForMultipleObjects: object %u (0x%08X) unsupported (lr=%08X)", i,
                       GuestMemory::Read32(ctx.r4.u32 + i * 4), uint32_t(ctx.lr));
            ctx.r3.u64 = X_STATUS_INVALID_PARAMETER;
            return;
        }
        objs.push_back(std::move(o));
    }
    ctx.r3.u64 = FinishWait(WaitObjects(objs, ctx.r5.u32 == 0, ctx.r9.u32, ctx.r8.u32 != 0), ctx, base);
}

// NtWaitForMultipleObjectsEx(u32 count, u32* handles, u32 wait_type, u32 wait_mode,
//                            u32 alertable, u64* timeout)
PPC_FUNC(__imp__NtWaitForMultipleObjectsEx)
{
    IMPORT_ENTER(NtWaitForMultipleObjectsEx);
    std::vector<std::shared_ptr<Object>> objs;
    for (uint32_t i = 0; i < ctx.r3.u32; i++)
    {
        auto o = FromHandle(GuestMemory::Read32(ctx.r4.u32 + i * 4));
        if (o == nullptr)
        {
            LOG_KERNEL(WARN, "NtWaitForMultipleObjectsEx: handle %u (%08X) invalid (lr=%08X)", i,
                       GuestMemory::Read32(ctx.r4.u32 + i * 4), uint32_t(ctx.lr));
            ctx.r3.u64 = X_STATUS_INVALID_PARAMETER;
            return;
        }
        objs.push_back(std::move(o));
    }
    ctx.r3.u64 = FinishWait(WaitObjects(objs, ctx.r5.u32 == 0, ctx.r8.u32, ctx.r7.u32 != 0), ctx, base);
}

// NtDuplicateObject(u32 handle, u32* new_handle, u32 options): a new handle to the same
// object (handle -2 = the current thread). options 1 = DUPLICATE_CLOSE_SOURCE. As Xenia.
PPC_FUNC(__imp__NtDuplicateObject)
{
    (void)base;
    IMPORT_ENTER(NtDuplicateObject);
    auto o = FromHandle(ctx.r3.u32);
    if (o == nullptr)
    {
        LOG_KERNEL(WARN, "NtDuplicateObject: invalid handle %08X (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
        if (ctx.r4.u32 != 0)
            GuestMemory::Write32(ctx.r4.u32, 0xFFFFFFFF);
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    const uint32_t h = AddHandle(o);
    if (ctx.r4.u32 != 0)
        GuestMemory::Write32(ctx.r4.u32, h);
    if (ctx.r5.u32 == 1)
        Kernel::CloseObjectHandle(ctx.r3.u32);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// ---------------------------------------------------------------------------------------
// Threads
// ---------------------------------------------------------------------------------------

// ExCreateThread(u32* handle_out, u32 stack_size, u32* thread_id_out, u32 xapi_startup,
//                u32 start_routine, u32 start_context, u32 creation_flags)
// Verified at Condemned 2's XAPI CreateThread wrapper sub_82652340 (bl at 0x82652384): r6 = XAPI
// startup 0x82654118, r7 = start routine, r8 = context, r9 = flags (bit 0 = suspended, bits
// 24-31 = affinity, 1 << processor). The other caller, sub_82844C00, passes no startup (r6 = 0).
// With an XAPI startup routine the thread runs startup(start_routine, start_context).
PPC_FUNC(__imp__ExCreateThread)
{
    (void)base;
    IMPORT_ENTER(ExCreateThread);
    const uint32_t handle_out = ctx.r3.u32, stack_size = ctx.r4.u32, id_out = ctx.r5.u32;
    const uint32_t startup = ctx.r6.u32, routine = ctx.r7.u32, context = ctx.r8.u32, flags = ctx.r9.u32;
    const uint32_t entry = startup != 0 ? startup : routine;
    const uint32_t r3 = startup != 0 ? routine : context;
    const uint32_t r4 = startup != 0 ? context : 0;
    const bool suspended = (flags & X_CREATE_SUSPENDED) != 0;
    auto t = CreateThreadObject(entry, r3, r4, stack_size, suspended, kHostStackSize, flags >> 24,
                                suspended ? 0 : Kernel::CurrentThreadId());
    if (t == nullptr)
    {
        ctx.r3.u64 = X_STATUS_NO_MEMORY;
        return;
    }
    const uint32_t h = AddHandle(t); // also keeps the thread alive when the object is returned
    if (handle_out != 0)
        GuestMemory::Write32(handle_out, (flags & X_CREATE_RETURN_OBJECT) != 0 ? t->guest_addr : h);
    if (id_out != 0)
        GuestMemory::Write32(id_out, t->id);
    LOG_KERNEL(INFO, "ExCreateThread: thread %u handle %08X%s routine 0x%08X ctx 0x%08X%s stack 0x%X (lr=%08X)", t->id, h,
               (flags & X_CREATE_RETURN_OBJECT) != 0 ? " (object returned)" : "", routine, context,
               (flags & X_CREATE_SUSPENDED) ? " suspended" : "", t->stack_size, uint32_t(ctx.lr));
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// Resume `t` once; returns the previous suspend count.
static int ResumeThreadObject(const std::shared_ptr<Thread>& t, const char* caller, uint32_t lr)
{
    // A thread that suspended itself waits on g_dispatch_cv (NtSuspendThread); one
    // suspended by another thread was stopped with host->Suspend and is resumed here.
    std::lock_guard lock(g_dispatch);
    const int previous = t->suspend_count;
    LOG_KERNEL(INFO, "%s: thread %u (count %d -> %d) (lr=%08X)", caller, t->id, previous, previous > 0 ? previous - 1 : 0,
               lr);
    if (t->suspend_count > 0)
    {
        t->suspend_count--;
        if (t->host_suspends > 0)
        {
            t->host_suspends--;
            t->host->Resume();
        }
    }
    else if (t->started && t.get() != t_thread)
        t->resume_pending = true; // see NtSuspendThread
    g_dispatch_cv.notify_all();
    return previous;
}

// NtResumeThread(u32 handle, u32* previous_suspend_count)
PPC_FUNC(__imp__NtResumeThread)
{
    (void)base;
    IMPORT_ENTER(NtResumeThread);
    auto t = std::dynamic_pointer_cast<Thread>(FromHandle(ctx.r3.u32));
    if (t == nullptr)
    {
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    const int previous = ResumeThreadObject(t, "NtResumeThread", uint32_t(ctx.lr));
    if (ctx.r4.u32 != 0)
        GuestMemory::Write32(ctx.r4.u32, uint32_t(previous));
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// KeResumeThread(KTHREAD* thread) -> NTSTATUS. New in Condemned 2: the two threads created
// suspended right after KeInitializeSemaphore(0x829703B8) (lr 0x82844DA4; entries 0x82844870
// and 0x82844938) are started this way. As Xenia: STATUS_INVALID_HANDLE if not a thread.
PPC_FUNC(__imp__KeResumeThread)
{
    (void)base;
    IMPORT_ENTER(KeResumeThread);
    auto t = ThreadFromPointer(ctx.r3.u32);
    if (t == nullptr)
    {
        LOG_KERNEL(WARN, "KeResumeThread: 0x%08X is not a thread (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    ResumeThreadObject(t, "KeResumeThread", uint32_t(ctx.lr));
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// NtSuspendThread(u32 handle, u32* previous_suspend_count)
PPC_FUNC(__imp__NtSuspendThread)
{
    (void)base;
    IMPORT_ENTER(NtSuspendThread);
    auto t = std::dynamic_pointer_cast<Thread>(FromHandle(ctx.r3.u32));
    if (t == nullptr)
    {
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    int previous;
    const auto log = [&] {
        LOG_KERNEL(INFO, "NtSuspendThread: thread %u (count %d -> %d)%s (lr=%08X)", t->id, previous, previous + 1,
                   t.get() == t_thread ? " itself" : "", uint32_t(ctx.lr));
    };
    if (t.get() == t_thread)
    {
        // Suspending itself: block until the count drops back to 0. The count changes under
        // g_dispatch, so a resume from another thread can never be lost between the
        // increment and the wait (with a host SuspendThread after the increment, a resume in
        // between found the thread still running, did nothing, and the thread then stayed
        // suspended: the movie player's threads suspend themselves this way and the player
        // resumes them to shut them down).
        //
        // A resume that found the thread running is not lost either: the movie player's
        // threads (sub_82752958) set an "idle" event, check a stop flag and then suspend
        // themselves; the player sets the flag and resumes them. On the console the player
        // evidently never runs in the gap between the check and the suspend (presumably the
        // threads share a hardware thread); on the host it can, and its resume then found
        // nothing to resume (1 run in 6 hung after a movie). So such a resume makes the
        // thread's next self-suspend return at once (the player's threads re-check their flag
        // after every resume, so an early return only costs one more loop).
        std::unique_lock lock(g_dispatch);
        previous = t->suspend_count;
        if (t->resume_pending)
        {
            t->resume_pending = false;
            LOG_KERNEL(INFO, "NtSuspendThread: thread %u itself, already resumed: returns at once (lr=%08X)", t->id,
                       uint32_t(ctx.lr));
        }
        else
        {
            t->suspend_count++;
            log();
            g_dispatch_cv.wait(lock, [&] { return t->suspend_count <= 0; });
        }
    }
    else
    {
        // Another thread: stop it under the lock, so the resume that undoes this cannot run
        // before it.
        std::lock_guard lock(g_dispatch);
        previous = t->suspend_count++;
        log();
        if (t->started)
        {
            t->host->Suspend();
            t->host_suspends++;
        }
    }
    if (ctx.r4.u32 != 0)
        GuestMemory::Write32(ctx.r4.u32, uint32_t(previous));
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// ExTerminateThread(u32 exit_code): never returns.
PPC_FUNC(__imp__ExTerminateThread)
{
    (void)base;
    IMPORT_ENTER(ExTerminateThread);
    throw ThreadExit{ctx.r3.u32};
}

// KeDelayExecutionThread(u32 processor_mode, u32 alertable, u64* interval)
// An alertable delay returns X_STATUS_USER_APC after running queued APCs (the processor mode is
// not checked, as in Xenia).
PPC_FUNC(__imp__KeDelayExecutionThread)
{
    IMPORT_ENTER(KeDelayExecutionThread);
    const bool alertable = ctx.r4.u32 != 0;
    const auto deadline = Deadline(ctx.r5.u32);
    bool apc = false;
    {
        std::unique_lock lock(g_dispatch);
        OpenStartGatesLocked(CurrentThreadIdLocked());
        if (alertable)
        {
            if (deadline)
                g_dispatch_cv.wait_until(lock, *deadline, [&] { return ApcPendingLocked(true); });
            else
                g_dispatch_cv.wait(lock, [&] { return ApcPendingLocked(true); });
            apc = ApcPendingLocked(true);
        }
    }
    if (apc)
    {
        DeliverApcs(ctx, base);
        ctx.r3.u64 = X_STATUS_USER_APC;
        return;
    }
    if (!alertable)
    {
        if (!deadline || *deadline <= std::chrono::steady_clock::now())
            std::this_thread::yield();
        else
            std::this_thread::sleep_until(*deadline);
    }
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// void NtQueueApcThread(u32 thread_handle, void* routine, void* context, void* arg1, void* arg2),
// after Xenia (xboxkrnl_threading.cc, XThread::EnqueueApc): queue a user APC that runs
// routine(context, arg1, arg2) on that thread at its next alertable wait. Big Bumpin'
// (lr 0x820A98FC) and Sneak King (lr 0x820969D4) queue one to thread 2 during start-up;
// failing it left a callback pointer 0 that another thread called.
PPC_FUNC(__imp__NtQueueApcThread)
{
    (void)base;
    IMPORT_ENTER(NtQueueApcThread);
    auto t = std::dynamic_pointer_cast<Thread>(FromHandle(ctx.r3.u32));
    if (t == nullptr || ctx.r4.u32 == 0)
    {
        LOG_KERNEL(ERROR, "NtQueueApcThread: bad thread %08X or routine %08X (lr=%08X)", ctx.r3.u32, ctx.r4.u32,
                   uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    {
        std::lock_guard lock(g_dispatch);
        t->apcs.push_back({ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32});
        g_dispatch_cv.notify_all();
    }
    LOG_KERNEL(INFO, "NtQueueApcThread: thread %u, routine %08X(%08X, %08X, %08X) (lr=%08X)", t->id, ctx.r4.u32,
               ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, uint32_t(ctx.lr));
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// NtYieldExecution()
PPC_FUNC(__imp__NtYieldExecution)
{
    (void)base;
    IMPORT_ENTER(NtYieldExecution);
    {
        std::lock_guard lock(g_dispatch);
        OpenStartGatesLocked(CurrentThreadIdLocked());
    }
    std::this_thread::yield();
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// KeSetAffinityThread(KTHREAD* thread, u32 affinity) -> previous affinity.
// VERIFIED_NOOP (host scheduling): the mask is recorded and returned and the thread's PCR
// processor number follows it, but host scheduling is left to Windows (pinning guest
// hardware threads to host cores would only add contention).
PPC_FUNC(__imp__KeSetAffinityThread)
{
    (void)base;
    IMPORT_ENTER(KeSetAffinityThread);
    auto t = ThreadFromPointer(ctx.r3.u32);
    if (t == nullptr)
    {
        LOG_KERNEL(WARN, "KeSetAffinityThread: 0x%08X is not a thread (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
        ctx.r3.u64 = 0;
        return;
    }
    const uint32_t previous = t->affinity;
    t->affinity = ctx.r4.u32;
    SetPcrProcessor(t->pcr, ProcessorFromAffinity(t->affinity));
    {
        std::lock_guard lock(g_dispatch);
        OpenStartGateLocked(t.get()); // placed by its creator: it may start
    }
    ctx.r3.u64 = previous;
}

// KeSetBasePriorityThread(KTHREAD* thread, s32 increment) -> previous increment.
// VERIFIED_NOOP: recorded only; host priorities are not changed.
PPC_FUNC(__imp__KeSetBasePriorityThread)
{
    (void)base;
    IMPORT_ENTER(KeSetBasePriorityThread);
    auto t = ThreadFromPointer(ctx.r3.u32);
    if (t == nullptr)
    {
        LOG_KERNEL(WARN, "KeSetBasePriorityThread: 0x%08X is not a thread (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
        ctx.r3.u64 = 0;
        return;
    }
    const uint32_t previous = t->priority;
    t->priority = ctx.r4.u32;
    ctx.r3.u64 = previous;
}

// KeQueryBasePriorityThread(KTHREAD* thread) -> increment set by KeSetBasePriorityThread
PPC_FUNC(__imp__KeQueryBasePriorityThread)
{
    (void)base;
    IMPORT_ENTER(KeQueryBasePriorityThread);
    auto t = ThreadFromPointer(ctx.r3.u32);
    ctx.r3.u64 = t != nullptr ? t->priority : 0;
}

// KeSetDisableBoostThread(KTHREAD* thread, u32 disable) -> previous value.
// VERIFIED_NOOP: recorded only (no priority boosts on the host side).
PPC_FUNC(__imp__KeSetDisableBoostThread)
{
    (void)base;
    IMPORT_ENTER(KeSetDisableBoostThread);
    auto t = ThreadFromPointer(ctx.r3.u32);
    const uint32_t previous = t != nullptr ? t->disable_boost : 0;
    if (t != nullptr)
        t->disable_boost = ctx.r4.u32;
    ctx.r3.u64 = previous;
}

// ---------------------------------------------------------------------------------------
// Object manager
// ---------------------------------------------------------------------------------------

// ObReferenceObjectByHandle(u32 handle, u32 object_type, u32* object_out)
PPC_FUNC(__imp__ObReferenceObjectByHandle)
{
    (void)base;
    IMPORT_ENTER(ObReferenceObjectByHandle);
    auto o = FromHandle(ctx.r3.u32);
    if (o == nullptr)
    {
        LOG_KERNEL(WARN, "ObReferenceObjectByHandle: invalid handle %08X (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    if (ctx.r5.u32 != 0)
        GuestMemory::Write32(ctx.r5.u32, o->guest_addr);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// ObDereferenceObject(void* object)
// VERIFIED_NOOP: objects are never destroyed while the title runs (see CloseObjectHandle),
// so reference counts have nothing to release.
PPC_FUNC(__imp__ObDereferenceObject)
{
    (void)base;
    IMPORT_ENTER(ObDereferenceObject);
}

// ObLookupThreadByThreadId(u32 thread_id, u32* thread_out)
PPC_FUNC(__imp__ObLookupThreadByThreadId)
{
    (void)base;
    IMPORT_ENTER(ObLookupThreadByThreadId);
    std::shared_ptr<Thread> t;
    {
        std::lock_guard lock(g_table_mutex);
        auto it = g_threads.find(ctx.r3.u32);
        if (it != g_threads.end())
            t = it->second;
    }
    if (t == nullptr)
    {
        LOG_KERNEL(WARN, "ObLookupThreadByThreadId: no thread %u (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_PARAMETER;
        return;
    }
    if (ctx.r4.u32 != 0)
        GuestMemory::Write32(ctx.r4.u32, t->guest_addr);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// ---------------------------------------------------------------------------------------
// IRQL, spin locks, critical regions
// Spin locks are a guest u32: 0 = free, otherwise the owner's guest thread id.
// ---------------------------------------------------------------------------------------

namespace
{
    thread_local uint32_t t_irql = 0;

    std::atomic_ref<uint32_t> LockWord(uint32_t ptr)
    {
        return std::atomic_ref<uint32_t>(*reinterpret_cast<uint32_t*>(GuestMemory::Base() + ptr));
    }

    uint32_t OwnerValue()
    {
        const uint32_t id = Kernel::CurrentThreadId() != 0 ? Kernel::CurrentThreadId() : 0xFFFF;
        return _byteswap_ulong(id); // stored big-endian
    }

    void Acquire(uint32_t ptr)
    {
        auto word = LockWord(ptr);
        uint32_t expected = 0;
        while (!word.compare_exchange_weak(expected, OwnerValue(), std::memory_order_acquire))
        {
            expected = 0;
            YieldProcessor();
        }
    }

    void Release(uint32_t ptr)
    {
        LockWord(ptr).store(0, std::memory_order_release);
    }
}

// KfAcquireSpinLock(u32* lock) -> previous IRQL
PPC_FUNC(__imp__KfAcquireSpinLock)
{
    (void)base;
    IMPORT_ENTER(KfAcquireSpinLock);
    const uint32_t previous = t_irql;
    t_irql = 2; // DISPATCH_LEVEL
    Acquire(ctx.r3.u32);
    ctx.r3.u64 = previous;
}

// KfReleaseSpinLock(u32* lock, u32 old_irql)
PPC_FUNC(__imp__KfReleaseSpinLock)
{
    (void)base;
    IMPORT_ENTER(KfReleaseSpinLock);
    Release(ctx.r3.u32);
    t_irql = ctx.r4.u32;
}

// KeAcquireSpinLockAtRaisedIrql(u32* lock)
PPC_FUNC(__imp__KeAcquireSpinLockAtRaisedIrql)
{
    (void)base;
    IMPORT_ENTER(KeAcquireSpinLockAtRaisedIrql);
    Acquire(ctx.r3.u32);
}

// KeReleaseSpinLockFromRaisedIrql(u32* lock)
PPC_FUNC(__imp__KeReleaseSpinLockFromRaisedIrql)
{
    (void)base;
    IMPORT_ENTER(KeReleaseSpinLockFromRaisedIrql);
    Release(ctx.r3.u32);
}

// KeTryToAcquireSpinLockAtRaisedIrql(u32* lock) -> TRUE if acquired
PPC_FUNC(__imp__KeTryToAcquireSpinLockAtRaisedIrql)
{
    (void)base;
    IMPORT_ENTER(KeTryToAcquireSpinLockAtRaisedIrql);
    uint32_t expected = 0;
    ctx.r3.u64 = LockWord(ctx.r3.u32).compare_exchange_strong(expected, OwnerValue(), std::memory_order_acquire) ? 1 : 0;
}

// KeRaiseIrqlToDpcLevel() -> previous IRQL
PPC_FUNC(__imp__KeRaiseIrqlToDpcLevel)
{
    (void)base;
    IMPORT_ENTER(KeRaiseIrqlToDpcLevel);
    ctx.r3.u64 = t_irql;
    t_irql = 2;
}

// KfLowerIrql(u32 irql)
PPC_FUNC(__imp__KfLowerIrql)
{
    (void)base;
    IMPORT_ENTER(KfLowerIrql);
    t_irql = ctx.r3.u32;
}

// KeEnterCriticalRegion() / KeLeaveCriticalRegion()
// VERIFIED_NOOP: these only disable/enable normal kernel APC delivery, and APCs are not
// delivered by this runtime yet.
PPC_FUNC(__imp__KeEnterCriticalRegion)
{
    (void)base;
    IMPORT_ENTER(KeEnterCriticalRegion);
}

PPC_FUNC(__imp__KeLeaveCriticalRegion)
{
    (void)base;
    IMPORT_ENTER(KeLeaveCriticalRegion);
}

// ---------------------------------------------------------------------------------------
// Headless test milestones
// ---------------------------------------------------------------------------------------

namespace
{
    std::atomic<uint64_t> g_exit_after_swaps{0};
    std::string g_exit_on_open; // lower case; set before the title starts, read-only afterwards

    std::string ToLower(std::string s)
    {
        for (char& c : s)
            c = char(tolower(static_cast<unsigned char>(c)));
        return s;
    }

    [[noreturn]] void ExitMilestone(const char* what, const std::string& detail)
    {
        LOG_KERNEL(INFO, "Milestone reached: %s %s (thread %u); exiting with code 0", what, detail.c_str(),
                   Kernel::CurrentThreadId());
        Kernel::EndProcess(0);
    }
}

void Kernel::SetExitAfterSwaps(uint64_t swaps)
{
    g_exit_after_swaps = swaps;
}

void Kernel::SetExitOnOpen(const std::string& substring)
{
    g_exit_on_open = ToLower(substring);
}

void Kernel::NoteSwap(uint64_t swap_count)
{
    const uint64_t limit = g_exit_after_swaps.load();
    if (limit != 0 && swap_count >= limit)
        ExitMilestone("VdSwap count", std::to_string(swap_count));
}

void Kernel::NoteFileOpened(const std::string& guest_path)
{
    if (!g_exit_on_open.empty() && ToLower(guest_path).find(g_exit_on_open) != std::string::npos)
        ExitMilestone("file requested", guest_path);
}
