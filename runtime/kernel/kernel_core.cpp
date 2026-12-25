// First real xboxkrnl implementations, chosen from the Phase 1 boot log (docs/phase1-boot.md):
// virtual memory, critical sections, TLS, time, ANSI strings, process type, fatal exits.
//
// Calling conventions follow the Xbox 360 ABI (args r3.., result r3). Signatures and
// guest struct layouts are taken from Xenia's xboxkrnl implementation (the same project
// whose export tables name our imports) and cross-checked against the boot-log arguments
// where noted. Guest memory is only touched through GuestMemory's big-endian helpers.

#include "process_exit.h"
#include "game_pause.h"
#include "guest_memory.h"
#include "host_os.h"
#include "imports.h"
#include "kernel_objects.h"
#include "log.h"

#include <ppc_context.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <array>
#include <atomic>
#include <map>
#include <vector>
#include <thread>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#include <windows.h>
#endif

namespace
{
    constexpr uint32_t X_STATUS_SUCCESS = 0x00000000;
    constexpr uint32_t X_STATUS_INVALID_PARAMETER = 0xC000000D;
    constexpr uint32_t X_STATUS_NO_MEMORY = 0xC0000017;
    constexpr uint32_t X_STATUS_MEMORY_NOT_ALLOCATED = 0xC00000A0;

    constexpr uint32_t MEM_LARGE_PAGES_X = 0x20000000; // 64 KB pages
    constexpr uint32_t MEM_RELEASE_X = 0x8000;

    uint32_t AlignUp(uint32_t v, uint32_t a)
    {
        return (v + a - 1) & ~(a - 1);
    }

    [[noreturn]] void Fatal(const char* what, const PPCContext& ctx)
    {
        LOG_KERNEL(ERROR, "FATAL: %s (r3=%08X r4=%08X r5=%08X r6=%08X r7=%08X lr=%08X)", what, ctx.r3.u32, ctx.r4.u32,
                   ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, uint32_t(ctx.lr));
        Kernel::EndProcess(5);
    }

    // Guest-visible id for the calling host thread. Threads are not modelled yet, so each
    // host thread gets a small zeroed guest block whose address stands in for its thread
    // object (non-zero and unique, which is all owner checks need).
    uint32_t CurrentThreadId()
    {
        thread_local uint32_t id = GuestMemory::Alloc(0x10, 16);
        return id;
    }
}

// ---------------------------------------------------------------------------------------
// Virtual memory
// ---------------------------------------------------------------------------------------

// NtAllocateVirtualMemory(u32* base_ptr, u32* size_ptr, u32 alloc_type, u32 protect, u32 debug)
// Boot log: r5 = 0x60002000 / 0x60001000, r6 = 4 (PAGE_READWRITE), r3/r4 on the stack.
PPC_FUNC(__imp__NtAllocateVirtualMemory)
{
    (void)base;
    IMPORT_ENTER(NtAllocateVirtualMemory);
    const uint32_t base_ptr = ctx.r3.u32, size_ptr = ctx.r4.u32, type = ctx.r5.u32;
    if (base_ptr == 0 || size_ptr == 0)
    {
        ctx.r3.u64 = X_STATUS_INVALID_PARAMETER;
        return;
    }
    const uint32_t page = (type & MEM_LARGE_PAGES_X) ? 0x10000 : 0x1000;
    const uint32_t requested = GuestMemory::Read32(base_ptr);
    const uint32_t size = AlignUp(GuestMemory::Read32(size_ptr), page);
    if (size == 0)
    {
        ctx.r3.u64 = X_STATUS_INVALID_PARAMETER;
        return;
    }

    uint32_t addr = 0;
    if (requested != 0)
    {
        // Commit inside an existing allocation is a no-op: all guest memory is committed.
        uint32_t start = 0, len = 0;
        const uint32_t want = requested & ~(page - 1);
        if (GuestMemory::FindAllocation(want, &start, &len) && uint64_t(want) + size <= uint64_t(start) + len)
            addr = want;
        else if (GuestMemory::AllocAt(want, size))
            addr = want;
    }
    else
    {
        // 4 KB and 64 KB pages come from separate address ranges, as on the console.
        addr = (type & MEM_LARGE_PAGES_X) ? GuestMemory::Alloc(size, page) : GuestMemory::AllocSmallPages(size, page);
    }

    if (addr == 0)
    {
        LOG_KERNEL(WARN, "NtAllocateVirtualMemory: no memory for base=%08X size=0x%X type=%08X (lr=%08X)", requested,
                   size, type, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_NO_MEMORY;
        return;
    }
    GuestMemory::Write32(base_ptr, addr);
    GuestMemory::Write32(size_ptr, size);
    LOG_KERNEL(INFO, "NtAllocateVirtualMemory: 0x%08X size 0x%X type %08X protect %X (lr=%08X)", addr, size, type,
               ctx.r6.u32, uint32_t(ctx.lr));
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// NtFreeVirtualMemory(u32* base_ptr, u32* size_ptr, u32 free_type, u32 debug)
PPC_FUNC(__imp__NtFreeVirtualMemory)
{
    (void)base;
    IMPORT_ENTER(NtFreeVirtualMemory);
    const uint32_t base_ptr = ctx.r3.u32, size_ptr = ctx.r4.u32, type = ctx.r5.u32;
    if (base_ptr == 0)
    {
        ctx.r3.u64 = X_STATUS_INVALID_PARAMETER;
        return;
    }
    const uint32_t addr = GuestMemory::Read32(base_ptr);
    if (!(type & MEM_RELEASE_X))
    {
        // VERIFIED_NOOP: decommit only; guest memory stays committed for the whole run and
        // the range remains allocated, so there is nothing to undo.
        ctx.r3.u64 = X_STATUS_SUCCESS;
        return;
    }
    const uint32_t freed = GuestMemory::Free(addr);
    if (freed == 0)
    {
        LOG_KERNEL(WARN, "NtFreeVirtualMemory: 0x%08X is not an allocation (lr=%08X)", addr, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_MEMORY_NOT_ALLOCATED;
        return;
    }
    if (size_ptr != 0)
        GuestMemory::Write32(size_ptr, freed);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// ---------------------------------------------------------------------------------------
// Critical sections
// Guest RTL_CRITICAL_SECTION, 0x1C bytes (boot log: consecutive objects 0x1C apart):
//   0x00 dispatcher header (16 bytes, first byte = type)
//   0x10 be32 lock_count   (-1 when free)
//   0x14 be32 recursion_count
//   0x18 be32 owning_thread
// Mutual exclusion uses a host recursive mutex per guest address; the guest fields are
// kept up to date for code that inspects them.
// ---------------------------------------------------------------------------------------

namespace
{
    std::mutex g_cs_map_mutex;
    std::unordered_map<uint32_t, std::unique_ptr<std::recursive_mutex>> g_cs_map;

    std::recursive_mutex& HostLockFor(uint32_t cs, bool create_quietly)
    {
        std::lock_guard lock(g_cs_map_mutex);
        auto& slot = g_cs_map[cs];
        if (!slot)
        {
            slot = std::make_unique<std::recursive_mutex>();
            if (!create_quietly)
                LOG_KERNEL(WARN, "Critical section 0x%08X used before RtlInitializeCriticalSection", cs);
        }
        return *slot;
    }

    void InitCriticalSectionFields(uint32_t cs)
    {
        uint8_t* p = GuestMemory::Base() + cs;
        memset(p, 0, 0x1C);
        p[0] = 1; // dispatcher type: synchronization event
        GuestMemory::Write32(cs + 0x10, 0xFFFFFFFF);
    }

    void NoteAcquired(uint32_t cs)
    {
        const uint32_t lock_count = GuestMemory::Read32(cs + 0x10);
        GuestMemory::Write32(cs + 0x10, lock_count + 1);
        GuestMemory::Write32(cs + 0x14, GuestMemory::Read32(cs + 0x14) + 1);
        GuestMemory::Write32(cs + 0x18, CurrentThreadId());
    }
}

// RtlInitializeCriticalSection(RTL_CRITICAL_SECTION* cs)
PPC_FUNC(__imp__RtlInitializeCriticalSection)
{
    (void)base;
    IMPORT_ENTER(RtlInitializeCriticalSection);
    const uint32_t cs = ctx.r3.u32;
    InitCriticalSectionFields(cs);
    HostLockFor(cs, true);
}

// void ExRegisterTitleTerminateNotification(X_EX_TITLE_TERMINATE_REGISTRATION* reg, u32 create)
// New in Condemned 2 (2 calls during boot). VERIFIED_NOOP: the registration asks to be called
// back when the title is terminated by the system; the port ends the process itself
// (Kernel::EndProcess) and never runs such callbacks. Xenia also only records it; nothing is
// written back to the caller.
PPC_FUNC(__imp__ExRegisterTitleTerminateNotification)
{
    (void)base;
    IMPORT_ENTER(ExRegisterTitleTerminateNotification);
    LOG_KERNEL(INFO, "ExRegisterTitleTerminateNotification(0x%08X, %u): recorded only (lr=%08X)", ctx.r3.u32,
               ctx.r4.u32, uint32_t(ctx.lr));
}

// RtlInitializeCriticalSectionAndSpinCount(RTL_CRITICAL_SECTION* cs, u32 spin_count) -> NTSTATUS
// New in Condemned 2 (callers lr 0x82891E2C and 0x825792D0 in the first boot log). As Xenia:
// the header's "absolute" byte keeps the spin count / 256 (rounded up, at most 255); the
// host lock does not spin, so the value is only stored for code that reads it back.
PPC_FUNC(__imp__RtlInitializeCriticalSectionAndSpinCount)
{
    (void)base;
    IMPORT_ENTER(RtlInitializeCriticalSectionAndSpinCount);
    const uint32_t cs = ctx.r3.u32;
    const uint32_t spin = std::min<uint32_t>((ctx.r4.u32 + 255) >> 8, 255);
    InitCriticalSectionFields(cs);
    GuestMemory::Base()[cs + 1] = uint8_t(spin);
    HostLockFor(cs, true);
    ctx.r3.u64 = 0; // X_STATUS_SUCCESS
}

// RtlEnterCriticalSection(RTL_CRITICAL_SECTION* cs)
PPC_FUNC(__imp__RtlEnterCriticalSection)
{
    (void)base;
    IMPORT_ENTER(RtlEnterCriticalSection);
    const uint32_t cs = ctx.r3.u32;
    HostLockFor(cs, false).lock();
    NoteAcquired(cs);
}

// RtlTryEnterCriticalSection(RTL_CRITICAL_SECTION* cs) -> BOOL
PPC_FUNC(__imp__RtlTryEnterCriticalSection)
{
    (void)base;
    IMPORT_ENTER(RtlTryEnterCriticalSection);
    const uint32_t cs = ctx.r3.u32;
    const bool ok = HostLockFor(cs, false).try_lock();
    if (ok)
        NoteAcquired(cs);
    ctx.r3.u64 = ok ? 1 : 0;
}

// RtlLeaveCriticalSection(RTL_CRITICAL_SECTION* cs)
PPC_FUNC(__imp__RtlLeaveCriticalSection)
{
    (void)base;
    IMPORT_ENTER(RtlLeaveCriticalSection);
    const uint32_t cs = ctx.r3.u32;
    const uint32_t recursion = GuestMemory::Read32(cs + 0x14);
    if (recursion == 0)
    {
        LOG_KERNEL(ERROR, "RtlLeaveCriticalSection(0x%08X) without matching enter (lr=%08X)", cs, uint32_t(ctx.lr));
        return;
    }
    GuestMemory::Write32(cs + 0x14, recursion - 1);
    GuestMemory::Write32(cs + 0x10, GuestMemory::Read32(cs + 0x10) - 1);
    if (recursion == 1)
        GuestMemory::Write32(cs + 0x18, 0);
    HostLockFor(cs, false).unlock();
}

// ---------------------------------------------------------------------------------------
// Thread-local storage: per host thread, 64 slots (slot count is a runtime choice).
// ---------------------------------------------------------------------------------------

// Dynamic TLS slots live in each guest thread's TLS block after its static TLS
// (Kernel::CurrentTlsSlots, laid out as Xenia's XThread); the slot count is the xex's.
namespace
{
    std::mutex g_tls_mutex;
    std::vector<bool> g_tls_used; // g_tls_mutex; sized on first use

    // Guest address of slot `i` for the calling thread, or 0 (not a guest thread / out of range).
    uint32_t TlsSlotAddress(uint32_t i)
    {
        const uint32_t slots = Kernel::CurrentTlsSlots();
        return slots != 0 && i < Kernel::TlsSlotCount() ? slots + i * 4 : 0;
    }
}

// KeTlsAlloc() -> index, or 0xFFFFFFFF when none is free. As Xenia, the new slot is zeroed for
// the calling thread (other threads' blocks start zeroed).
PPC_FUNC(__imp__KeTlsAlloc)
{
    (void)base;
    IMPORT_ENTER(KeTlsAlloc);
    std::lock_guard lock(g_tls_mutex);
    g_tls_used.resize(Kernel::TlsSlotCount());
    for (uint32_t i = 0; i < g_tls_used.size(); i++)
    {
        if (!g_tls_used[i])
        {
            g_tls_used[i] = true;
            if (const uint32_t a = TlsSlotAddress(i); a != 0)
                GuestMemory::Write32(a, 0);
            ctx.r3.u64 = i;
            return;
        }
    }
    LOG_KERNEL(WARN, "KeTlsAlloc: all %zu slots in use (lr=%08X)", g_tls_used.size(), uint32_t(ctx.lr));
    ctx.r3.u64 = 0xFFFFFFFF;
}

// KeTlsFree(u32 index) -> BOOL
PPC_FUNC(__imp__KeTlsFree)
{
    (void)base;
    IMPORT_ENTER(KeTlsFree);
    const uint32_t i = ctx.r3.u32;
    std::lock_guard lock(g_tls_mutex);
    const bool ok = i < g_tls_used.size() && g_tls_used[i];
    if (ok)
        g_tls_used[i] = false;
    ctx.r3.u64 = ok ? 1 : 0;
}

// KeTlsGetValue(u32 index) -> value
PPC_FUNC(__imp__KeTlsGetValue)
{
    (void)base;
    IMPORT_ENTER(KeTlsGetValue);
    const uint32_t a = TlsSlotAddress(ctx.r3.u32);
    ctx.r3.u64 = a != 0 ? GuestMemory::Read32(a) : 0;
}

// KeTlsSetValue(u32 index, u32 value) -> BOOL
PPC_FUNC(__imp__KeTlsSetValue)
{
    (void)base;
    IMPORT_ENTER(KeTlsSetValue);
    const uint32_t a = TlsSlotAddress(ctx.r3.u32);
    if (a == 0)
    {
        ctx.r3.u64 = 0;
        return;
    }
    GuestMemory::Write32(a, ctx.r4.u32);
    ctx.r3.u64 = 1;
}

// ---------------------------------------------------------------------------------------
// Time
// ---------------------------------------------------------------------------------------

// KeQuerySystemTime(u64* time): FILETIME (100 ns since 1601), big-endian.
PPC_FUNC(__imp__KeQuerySystemTime)
{
    (void)base;
    IMPORT_ENTER(KeQuerySystemTime);
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    if (ctx.r3.u32 != 0)
        GuestMemory::Write64(ctx.r3.u32, (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime);
}

// KeQueryPerformanceFrequency() -> u64 ticks per second: the Xenon's 50 MHz timebase, which
// mftb in the recompiled code counts (Kernel::kTimebaseHz, game_pause.h; Xenia returns the same).
PPC_FUNC(__imp__KeQueryPerformanceFrequency)
{
    (void)base;
    IMPORT_ENTER(KeQueryPerformanceFrequency);
    Kernel::HostTscHz(); // logs the measured host rate once
    ctx.r3.u64 = Kernel::kTimebaseHz;
}

// ---------------------------------------------------------------------------------------
// Strings
// ---------------------------------------------------------------------------------------

// RtlInitAnsiString(ANSI_STRING* dest, const char* src)
// ANSI_STRING: be16 Length, be16 MaximumLength, be32 Buffer.
PPC_FUNC(__imp__RtlInitAnsiString)
{
    IMPORT_ENTER(RtlInitAnsiString);
    const uint32_t dest = ctx.r3.u32, src = ctx.r4.u32;
    uint16_t len = 0;
    if (src != 0)
        len = uint16_t(strnlen(reinterpret_cast<const char*>(base + src), 0xFFFE));
    GuestMemory::Write16(dest, len);
    GuestMemory::Write16(dest + 2, src != 0 ? uint16_t(len + 1) : 0);
    GuestMemory::Write32(dest + 4, src);
}

// ---------------------------------------------------------------------------------------
// Process / fatal
// ---------------------------------------------------------------------------------------

// KeGetCurrentProcessType() -> 1 (user/title process; 0 = idle, 2 = system).
PPC_FUNC(__imp__KeGetCurrentProcessType)
{
    (void)base;
    IMPORT_ENTER(KeGetCurrentProcessType);
    ctx.r3.u64 = 1;
}

// KeBugCheck(u32 code): never returns on the console.
PPC_FUNC(__imp__KeBugCheck)
{
    (void)base;
    IMPORT_ENTER(KeBugCheck);
    Fatal("KeBugCheck", ctx);
}

// KeBugCheckEx(u32 code, u32 p1, u32 p2, u32 p3, u32 p4): never returns.
PPC_FUNC(__imp__KeBugCheckEx)
{
    (void)base;
    IMPORT_ENTER(KeBugCheckEx);
    Fatal("KeBugCheckEx", ctx);
}

// HalReturnToFirmware(u32 routine): the title asks to leave to the dashboard/reboot.
PPC_FUNC(__imp__HalReturnToFirmware)
{
    (void)base;
    IMPORT_ENTER(HalReturnToFirmware);
    Fatal("HalReturnToFirmware", ctx);
}

// ---------------------------------------------------------------------------------------
// Physical memory
// ---------------------------------------------------------------------------------------

namespace
{
    constexpr uint32_t X_MEM_LARGE_PAGES = 0x20000000; // 64 KB pages -> 0xA0000000 view
    constexpr uint32_t X_MEM_16MB_PAGES = 0x80000000;  // 16 MB pages -> 0xC0000000 view

    // Protection of each physical allocation (start -> size, protect), for MmQueryAddressProtect.
    struct PhysicalRegion
    {
        uint32_t size;
        uint32_t protect;
    };
    std::mutex g_physical_mutex;
    std::map<uint32_t, PhysicalRegion> g_physical_regions;

    uint32_t AllocPhysical(const char* api, uint32_t size, uint32_t protect, uint32_t min_phys, uint32_t max_phys,
                           uint32_t alignment, uint32_t lr)
    {
        uint32_t view = 0xE0000000, page = 0x1000;
        if (protect & X_MEM_16MB_PAGES)
        {
            view = 0xC0000000;
            page = 0x1000000;
        }
        else if (protect & X_MEM_LARGE_PAGES)
        {
            view = 0xA0000000;
            page = 0x10000;
        }
        const uint32_t align = alignment > page ? alignment : page;
        const uint32_t rounded = AlignUp(size, page);
        const uint32_t addr = GuestMemory::PhysicalAlloc(view, rounded, align, min_phys, max_phys);
        if (addr == 0)
            LOG_KERNEL(WARN, "%s: no memory for size 0x%X protect %08X range %08X-%08X align 0x%X (lr=%08X)", api, size,
                       protect, min_phys, max_phys, alignment, lr);
        else
        {
            LOG_KERNEL(INFO, "%s: 0x%08X size 0x%X protect %08X range %08X-%08X align 0x%X (lr=%08X)", api, addr,
                       rounded, protect, min_phys, max_phys, alignment, lr);
            std::lock_guard lock(g_physical_mutex);
            g_physical_regions[addr] = {rounded, protect};
        }
        return addr;
    }
}

// MmAllocatePhysicalMemoryEx(u32 flags, u32 size, u32 protect, u32 min_phys, u32 max_phys, u32 alignment)
// -> guest address or 0. Arguments verified at the XAPI caller sub_826BB7A8 (r4 = size,
// r5 = protect, r6/r7 = range or 0/-1, r8 = alignment).
PPC_FUNC(__imp__MmAllocatePhysicalMemoryEx)
{
    (void)base;
    IMPORT_ENTER(MmAllocatePhysicalMemoryEx);
    ctx.r3.u64 = AllocPhysical("MmAllocatePhysicalMemoryEx", ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32,
                               ctx.r8.u32, uint32_t(ctx.lr));
}

// MmAllocatePhysicalMemory(u32 flags, u32 size, u32 protect) -> guest address or 0
PPC_FUNC(__imp__MmAllocatePhysicalMemory)
{
    (void)base;
    IMPORT_ENTER(MmAllocatePhysicalMemory);
    ctx.r3.u64 = AllocPhysical("MmAllocatePhysicalMemory", ctx.r4.u32, ctx.r5.u32, 0, 0xFFFFFFFF, 0, uint32_t(ctx.lr));
}

// MmFreePhysicalMemory(u32 type, u32 address)
PPC_FUNC(__imp__MmFreePhysicalMemory)
{
    (void)base;
    IMPORT_ENTER(MmFreePhysicalMemory);
    const uint32_t addr = ctx.r4.u32;
    {
        std::lock_guard lock(g_physical_mutex);
        g_physical_regions.erase(addr);
    }
    if (GuestMemory::PhysicalFree(addr) == 0)
        LOG_KERNEL(WARN, "MmFreePhysicalMemory: 0x%08X is not an allocation (lr=%08X)", addr, uint32_t(ctx.lr));
}

// MmQueryAllocationSize(u32 address) -> size of the allocation containing it (virtual or physical)
PPC_FUNC(__imp__MmQueryAllocationSize)
{
    (void)base;
    IMPORT_ENTER(MmQueryAllocationSize);
    const uint32_t addr = ctx.r3.u32;
    uint32_t start = 0, size = 0;
    if (addr >= 0xA0000000)
        size = GuestMemory::PhysicalSize(addr);
    else if (!GuestMemory::FindAllocation(addr, &start, &size))
        size = 0;
    if (size == 0)
        LOG_KERNEL(WARN, "MmQueryAllocationSize: 0x%08X is not allocated (lr=%08X)", addr, uint32_t(ctx.lr));
    ctx.r3.u64 = size;
}

// NTSTATUS MmQueryStatistics(MM_STATISTICS* stats), after Xenia xboxkrnl_memory.cc: the caller
// sets stats->size to 104 (else X_STATUS_BUFFER_TOO_SMALL; null -> X_STATUS_INVALID_PARAMETER);
// the struct is zeroed and filled with Xenia's values (512 MB in 4 KB pages, 0x300 kernel pages),
// with the title's available pages = total - live physical allocations. Layout (big-endian u32):
// +0 size, +4 total_physical_pages, +8 kernel_pages, +0xC title section (11 u32: available,
// total VM bytes, reserved VM bytes, physical, pool, stack, image, heap, virtual, page table,
// cache pages), +0x38 system section (11 u32, all 0 in Xenia), +0x64 highest_physical_page.
// Big Bumpin' (lr 0x8212F424) and Sneak King (lr 0x820D36F4) call it during start-up, then
// exit to the dashboard when it fails.
PPC_FUNC(__imp__MmQueryStatistics)
{
    (void)base;
    IMPORT_ENTER(MmQueryStatistics);
    constexpr uint32_t kSize = 104;
    constexpr uint32_t kTotalPages = 0x00020000;
    const uint32_t stats = ctx.r3.u32;
    if (stats == 0)
    {
        ctx.r3.u64 = 0xC000000D; // X_STATUS_INVALID_PARAMETER
        return;
    }
    if (GuestMemory::Read32(stats) != kSize)
    {
        LOG_KERNEL(WARN, "MmQueryStatistics: size field %u, expected %u (lr=%08X)",
                   GuestMemory::Read32(stats), kSize, uint32_t(ctx.lr));
        ctx.r3.u64 = 0xC0000023; // X_STATUS_BUFFER_TOO_SMALL
        return;
    }
    for (uint32_t off = 0; off < kSize; off += 4)
        GuestMemory::Write32(stats + off, 0);
    uint64_t used_pages = GuestMemory::PhysicalUsedBytes() / 4096;
    if (used_pages >= kTotalPages)
        used_pages = kTotalPages - 1;
    GuestMemory::Write32(stats + 0x00, kSize);
    GuestMemory::Write32(stats + 0x04, kTotalPages);
    GuestMemory::Write32(stats + 0x08, 0x00000300);
    const uint32_t title[11] = {uint32_t(kTotalPages - used_pages), 0x2FFF0000, 0x00160000, 0x00001000,
                                0x10, 0x100, 0x100, 0x100, 0x100, 0x100, 0x100};
    for (uint32_t i = 0; i < 11; i++)
        GuestMemory::Write32(stats + 0x0C + i * 4, title[i]);
    GuestMemory::Write32(stats + 0x64, 0x0001FFFF);
    ctx.r3.u64 = 0;
}

// MmQueryAddressProtect(u32 address) -> X_PAGE_* protection of the page, 0 if not mapped
// (Xenia xboxkrnl_memory.cc: NOACCESS 1, READONLY 2, READWRITE 4, plus NOCACHE 0x200 and
// WRITECOMBINE 0x400). Heap allocations and the loaded image are read-write; a physical
// allocation reports the cache flags it was allocated with. The title's caller sub_82B2E278
// (0x82B2E2F8) asks for the source and destination of a copy and takes its cached path only
// when both are non-zero without 0x600; the old stub's 0 sent every copy down the uncached path.
PPC_FUNC(__imp__MmQueryAddressProtect)
{
    (void)base;
    IMPORT_ENTER(MmQueryAddressProtect);
    constexpr uint32_t X_PAGE_READWRITE = 0x4, X_PAGE_CACHE_FLAGS = 0x600;
    const uint32_t addr = ctx.r3.u32;
    uint32_t result = 0, start = 0, size = 0;
    if (addr >= 0xA0000000)
    {
        std::lock_guard lock(g_physical_mutex);
        auto it = g_physical_regions.upper_bound(addr);
        if (it != g_physical_regions.begin())
        {
            --it;
            if (addr - it->first < it->second.size)
                result = X_PAGE_READWRITE | (it->second.protect & X_PAGE_CACHE_FLAGS);
        }
    }
    else if ((addr >= PPC_IMAGE_BASE && addr < PPC_IMAGE_BASE + PPC_IMAGE_SIZE) ||
             GuestMemory::FindAllocation(addr, &start, &size))
        result = X_PAGE_READWRITE;
    if (result == 0)
        LOG_KERNEL(WARN, "MmQueryAddressProtect: 0x%08X is not mapped (lr=%08X)", addr, uint32_t(ctx.lr));
    ctx.r3.u64 = result;
}

// MmGetPhysicalAddress(u32 address) -> physical address (see GuestMemory::GuestToPhysical)
PPC_FUNC(__imp__MmGetPhysicalAddress)
{
    (void)base;
    IMPORT_ENTER(MmGetPhysicalAddress);
    ctx.r3.u64 = GuestMemory::GuestToPhysical(ctx.r3.u32);
}

// KeTimeStampBundle (variable import, ord 0x0AD). Layout as the title reads it: +16 is a
// u32 millisecond tick count (sub_826BBCA0 returns *(*(0x83240B44) + 16), used as the frame
// limiter's clock in sub_82273600 / sub_8217B530). The u64s at +0 (interrupt time) and +8
// (system time, FILETIME) follow the kernel's KTIME_STAMP_BUNDLE order; nothing in the
// title has been seen reading them yet. A host thread refreshes the block every millisecond.
// The tick and the interrupt time leave out time the game spent paused (game_pause.h).
namespace Kernel
{
    void StartTimeStampBundle(uint32_t block)
    {
        static std::atomic<bool> started{false};
        if (block == 0 || started.exchange(true))
            return;
        std::thread([block] {
            const uint64_t start_ms = Kernel::GuestMilliseconds();
            LARGE_INTEGER freq, t0;
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&t0);
            for (;;)
            {
                LARGE_INTEGER now;
                QueryPerformanceCounter(&now);
                const uint64_t interrupt_100ns =
                    static_cast<uint64_t>((now.QuadPart - t0.QuadPart) * 10000000.0 / static_cast<double>(freq.QuadPart)) -
                    Kernel::PausedHundredNanoseconds();
                FILETIME ft;
                GetSystemTimeAsFileTime(&ft);
                GuestMemory::Write64(block + 0, interrupt_100ns);
                GuestMemory::Write64(block + 8, (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime);
                GuestMemory::Write32(block + 16, static_cast<uint32_t>(Kernel::GuestMilliseconds() - start_ms));
                Sleep(1);
            }
        }).detach();
        LOG_KERNEL(INFO, "KeTimeStampBundle at 0x%08X: millisecond tick (+16) and times updated by a host thread", block);
    }
}
// ---------------------------------------------------------------------------------------
// Pool, virtual memory queries and loader exits (stub audit, second batch: imports the title
// has not reached in play, given real behaviour so a later caller gets correct outputs)
// ---------------------------------------------------------------------------------------

// void* ExAllocatePool(u32 size), ExAllocatePoolWithTag(u32 size, u32 tag) -> guest block or 0;
// void ExFreePool(void*). Served by the guest heap (Xenia uses its system heap; blocks of
// 4 KB and more are page aligned). Callers: sub_82B5ADD0 and sub_82C3EBE8 check for 0.
namespace
{
    uint32_t PoolAlloc(uint32_t size)
    {
        return GuestMemory::Alloc(size == 0 ? 1 : size, size >= 0x1000 ? 0x1000 : 16);
    }
}

PPC_FUNC(__imp__ExAllocatePool)
{
    (void)base;
    IMPORT_ENTER(ExAllocatePool);
    ctx.r3.u64 = PoolAlloc(ctx.r3.u32);
}

PPC_FUNC(__imp__ExAllocatePoolWithTag)
{
    (void)base;
    IMPORT_ENTER(ExAllocatePoolWithTag);
    ctx.r3.u64 = PoolAlloc(ctx.r3.u32);
}

PPC_FUNC(__imp__ExFreePool)
{
    (void)base;
    IMPORT_ENTER(ExFreePool);
    if (ctx.r3.u32 != 0 && GuestMemory::Free(ctx.r3.u32) == 0)
        LOG_KERNEL(WARN, "ExFreePool: 0x%08X is not a pool block (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
}

// NTSTATUS NtQueryVirtualMemory(u32 address, MEMORY_BASIC_INFORMATION* info): seven BE u32s
// (base, allocation base, allocation protect, region size, state, protect, type), as Xenia:
// committed heap or physical allocations report their start and size, MEM_COMMIT 0x1000,
// PAGE_READWRITE (plus a physical block's cache flags) and MEM_PRIVATE 0x20000; other heap
// addresses are MEM_FREE 0x10000. The caller sub_82176CB0 checks the status first.
PPC_FUNC(__imp__NtQueryVirtualMemory)
{
    (void)base;
    IMPORT_ENTER(NtQueryVirtualMemory);
    const uint32_t addr = ctx.r3.u32, info = ctx.r4.u32;
    uint32_t start = 0, size = 0, protect = 0x4, state = 0x1000;
    bool found = false;
    if (addr >= 0xA0000000)
    {
        std::lock_guard lock(g_physical_mutex);
        auto it = g_physical_regions.upper_bound(addr);
        if (it != g_physical_regions.begin() && addr - std::prev(it)->first < std::prev(it)->second.size)
        {
            --it;
            start = it->first, size = it->second.size, protect |= it->second.protect & 0x600;
            found = true;
        }
    }
    else if (GuestMemory::FindAllocation(addr, &start, &size))
        found = true;
    else if (addr >= GuestMemory::kSmallPageBegin && addr < GuestMemory::kHeapEnd)
    {
        start = addr & ~0xFFFu, size = 0x1000, protect = 0, state = 0x10000;
        found = true;
    }
    if (!found)
    {
        LOG_KERNEL(WARN, "NtQueryVirtualMemory: 0x%08X is outside the heap and physical memory (lr=%08X)", addr,
                   uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_PARAMETER;
        return;
    }
    const uint32_t values[7] = {start, state == 0x10000 ? 0 : start, protect, size, state, protect,
                                state == 0x10000 ? 0 : 0x20000u};
    for (int i = 0; i < 7; i++)
        GuestMemory::Write32(info + 4 * i, values[i]);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// VERIFIED_NOOP: MmSetAddressProtect(address, size, protect). Guest memory is always read-write
// on the host; the only caller (sub_826BB8A8) ignores the result.
PPC_FUNC(__imp__MmSetAddressProtect)
{
    (void)base;
    IMPORT_ENTER(MmSetAddressProtect);
}

// VERIFIED_NOOP: KeLockL2 / KeUnlockL2 lock and unlock part of the L2 cache for the GPU
// (XPS); the host has nothing to lock. The callers (sub_826DED38, sub_826DED90 / 0x826DF910)
// do not read a result.
PPC_FUNC(__imp__KeLockL2)
{
    (void)base;
    IMPORT_ENTER(KeLockL2);
    ctx.r3.u64 = 0;
}

PPC_FUNC(__imp__KeUnlockL2)
{
    (void)base;
    IMPORT_ENTER(KeUnlockL2);
}

// void RtlInitUnicodeString(UNICODE_STRING* dest, const wchar* src): be16 Length (bytes),
// be16 MaximumLength (Length + 2), be32 Buffer; all zero for a null source (Xenia).
PPC_FUNC(__imp__RtlInitUnicodeString)
{
    (void)base;
    IMPORT_ENTER(RtlInitUnicodeString);
    const uint32_t dest = ctx.r3.u32, src = ctx.r4.u32;
    uint32_t chars = 0;
    if (src != 0)
        while (chars < 0x7FFE && GuestMemory::Read16(src + 2 * chars) != 0)
            chars++;
    GuestMemory::Write16(dest, uint16_t(chars * 2));
    GuestMemory::Write16(dest + 2, src != 0 ? uint16_t(chars * 2 + 2) : 0);
    GuestMemory::Write32(dest + 4, src);
}

// NTSTATUS RtlUnicodeStringToAnsiString(ANSI_STRING* dest, const UNICODE_STRING* src, BOOL alloc)
// Characters above 0xFF become '?', as RtlUnicodeToMultiByteN. alloc: a new buffer of
// length + 1 from the pool (freed with RtlFreeAnsiString). Otherwise copies what fits in
// MaximumLength - 1 and returns STATUS_BUFFER_OVERFLOW (0x80000005) when truncated (Xenia).
// The caller sub_826BD010 checks the status (mr. r31,r3; bge).
PPC_FUNC(__imp__RtlUnicodeStringToAnsiString)
{
    (void)base;
    IMPORT_ENTER(RtlUnicodeStringToAnsiString);
    const uint32_t dest = ctx.r3.u32, src = ctx.r4.u32, alloc = ctx.r5.u32;
    const uint32_t chars = GuestMemory::Read16(src) / 2u, src_buf = GuestMemory::Read32(src + 4);
    if (chars > 0xFFFE)
    {
        ctx.r3.u64 = 0xC00000F0; // STATUS_INVALID_PARAMETER_2
        return;
    }
    uint32_t buffer = 0, capacity = 0, status = X_STATUS_SUCCESS;
    if (alloc != 0)
    {
        capacity = chars + 1;
        buffer = PoolAlloc(capacity);
        if (buffer == 0)
        {
            ctx.r3.u64 = X_STATUS_NO_MEMORY;
            return;
        }
        GuestMemory::Write16(dest + 2, uint16_t(capacity));
        GuestMemory::Write32(dest + 4, buffer);
    }
    else
    {
        capacity = GuestMemory::Read16(dest + 2);
        buffer = GuestMemory::Read32(dest + 4);
        if (capacity == 0 || buffer == 0)
        {
            ctx.r3.u64 = 0x80000005; // STATUS_BUFFER_OVERFLOW
            return;
        }
    }
    uint32_t n = chars;
    if (n + 1 > capacity)
    {
        n = capacity - 1;
        status = 0x80000005; // STATUS_BUFFER_OVERFLOW
    }
    for (uint32_t i = 0; i < n; i++)
    {
        const uint16_t c = GuestMemory::Read16(src_buf + 2 * i);
        GuestMemory::Write8(buffer + i, c < 0x100 ? uint8_t(c) : uint8_t('?'));
    }
    GuestMemory::Write8(buffer + n, 0);
    GuestMemory::Write16(dest, uint16_t(n));
    ctx.r3.u64 = status;
}

// void RtlFreeAnsiString(ANSI_STRING* str): frees the buffer (allocated above) and zeroes the
// string (Xenia).
PPC_FUNC(__imp__RtlFreeAnsiString)
{
    (void)base;
    IMPORT_ENTER(RtlFreeAnsiString);
    const uint32_t str = ctx.r3.u32;
    if (const uint32_t buffer = GuestMemory::Read32(str + 4); buffer != 0)
        GuestMemory::Free(buffer);
    GuestMemory::Write32(str, 0);
    GuestMemory::Write32(str + 4, 0);
}

// Launch data (XamLoaderSetLaunchData / GetLaunchDataSize / GetLaunchData), after Xenia's
// xam_info.cc: one process-wide buffer. It holds what the previous executable set before
// XamLoaderLaunchTitle (--launch-data). Otherwise, until the title sets some itself, both
// getters return X_ERROR_NOT_FOUND (0x490), as Xenia does.
namespace
{
    constexpr uint32_t kXErrorNotFound = 0x490;
    constexpr uint32_t kXErrorInvalidParameter = 0x57;
    std::mutex g_launch_data_mutex;
    std::vector<uint8_t> g_launch_data;
    bool g_launch_data_present = false;

    std::vector<std::string> g_launch_args; // argv as the runner was started
    std::string g_launch_xex;

    // The first 32 bytes of launch data as hex, for the log.
    std::string LaunchDataHex(const std::vector<uint8_t>& data)
    {
        static constexpr char kDigits[] = "0123456789ABCDEF";
        std::string out;
        for (size_t i = 0; i < data.size() && i < 32; i++)
        {
            if (i != 0)
                out += ' ';
            out += kDigits[data[i] >> 4];
            out += kDigits[data[i] & 15];
        }
        if (data.size() > 32)
            out += " ...";
        return out;
    }
}

void Kernel::SetLaunchArguments(int argc, char** argv)
{
    g_launch_args.assign(argv, argv + argc);
}

void Kernel::SetLaunchXexPath(const std::string& xex)
{
    g_launch_xex = xex;
}

bool Kernel::LoadLaunchDataFile(const char* path)
{
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    std::FILE* f = nullptr;
    if (ec || size > (1u << 20) || fopen_s(&f, path, "rb") != 0)
        f = nullptr;
    if (f == nullptr)
    {
        LOG_KERNEL(ERROR, "--launch-data %s: cannot be read", path);
        return false;
    }
    std::vector<uint8_t> data(static_cast<size_t>(size));
    const bool ok = std::fread(data.data(), 1, data.size(), f) == data.size();
    std::fclose(f);
    std::filesystem::remove(path, ec);
    if (!ok)
    {
        LOG_KERNEL(ERROR, "--launch-data %s: short read", path);
        return false;
    }
    std::lock_guard lock(g_launch_data_mutex);
    g_launch_data = std::move(data);
    g_launch_data_present = true;
    LOG_KERNEL(INFO, "Launch data from the previous executable: %zu bytes (%s)", g_launch_data.size(),
               LaunchDataHex(g_launch_data).c_str());
    return true;
}

// u32 XamLoaderSetLaunchData(const void* data, u32 size) -> 0.
PPC_FUNC(__imp__XamLoaderSetLaunchData)
{
    (void)base;
    IMPORT_ENTER(XamLoaderSetLaunchData);
    const uint32_t data = ctx.r3.u32;
    const uint32_t size = ctx.r4.u32;
    std::lock_guard lock(g_launch_data_mutex);
    g_launch_data_present = size != 0;
    g_launch_data.resize(size);
    for (uint32_t i = 0; i < size; i++)
        g_launch_data[i] = GuestMemory::Base()[data + i];
    LOG_KERNEL(INFO, "XamLoaderSetLaunchData: %u bytes (%s) (lr=%08X)", size, LaunchDataHex(g_launch_data).c_str(),
               uint32_t(ctx.lr));
    ctx.r3.u64 = 0;
}

// u32 XamLoaderGetLaunchDataSize(u32* size) -> 0, X_ERROR_NOT_FOUND (*size = 0) or
// X_ERROR_INVALID_PARAMETER for a null pointer.
PPC_FUNC(__imp__XamLoaderGetLaunchDataSize)
{
    (void)base;
    IMPORT_ENTER(XamLoaderGetLaunchDataSize);
    const uint32_t size_ptr = ctx.r3.u32;
    if (size_ptr == 0)
    {
        ctx.r3.u64 = kXErrorInvalidParameter;
        return;
    }
    std::lock_guard lock(g_launch_data_mutex);
    GuestMemory::Write32(size_ptr, g_launch_data_present ? uint32_t(g_launch_data.size()) : 0);
    LOG_KERNEL(INFO, "XamLoaderGetLaunchDataSize -> %s, %zu bytes (lr=%08X)", g_launch_data_present ? "found" : "not found",
               g_launch_data_present ? g_launch_data.size() : size_t(0), uint32_t(ctx.lr));
    ctx.r3.u64 = g_launch_data_present ? 0 : kXErrorNotFound;
}

// u32 XamLoaderGetLaunchData(void* buffer, u32 buffer_size) -> 0 (copies min(size, buffer_size)
// bytes) or X_ERROR_NOT_FOUND.
PPC_FUNC(__imp__XamLoaderGetLaunchData)
{
    (void)base;
    IMPORT_ENTER(XamLoaderGetLaunchData);
    const uint32_t buffer = ctx.r3.u32;
    const uint32_t buffer_size = ctx.r4.u32;
    std::lock_guard lock(g_launch_data_mutex);
    if (!g_launch_data_present)
    {
        ctx.r3.u64 = kXErrorNotFound;
        return;
    }
    const uint32_t count = (std::min)(uint32_t(g_launch_data.size()), buffer_size); // () guards windows.h min
    for (uint32_t i = 0; i < count; i++)
        GuestMemory::Base()[buffer + i] = g_launch_data[i];
    LOG_KERNEL(INFO, "XamLoaderGetLaunchData: %u of %zu bytes into %08X (lr=%08X)", count, g_launch_data.size(), buffer,
               uint32_t(ctx.lr));
    ctx.r3.u64 = 0;
}

// void XamLoaderTerminateTitle() and XamLoaderLaunchTitle(path, flags): the title leaves for
// the dashboard or another executable. Leaving for the dashboard (XamLoaderTerminateTitle, or
// an empty path) ends the program: logged, then exit code 6 ("the title quit to the
// dashboard"), so a boot test that ends there fails instead of passing with 0. Big Bumpin' and
// Sneak King both did this from their XAPI start-up checks during their first boots.
//
// A path naming an executable on the same disc starts that executable's own recompiled program
// instead, then this process ends with 0. DOWNPOUR_LAUNCH_MAP (xex stem -> program name, from the
// top-level DOWNPOUR_TITLES) names the program. It gets this process's folders and options, the
// matching <stem>_unpacked.xex next to this one, and the launch data in a file. Big Bumpin's
// Create Character works this way: sub_825F7EF0 goes through sub_820A03B8, which calls
// XamLoaderSetLaunchData("default.xex", 12) and then XamLoaderLaunchTitle(0x82711200 =
// "CharacterTool.xex", 0). CharacterTool.xex launches default.xex to come back.
namespace
{
    // `path`'s file name without its extension, lower case ("game:\\CharacterTool.xex" ->
    // "charactertool").
    std::string LaunchStem(std::string path)
    {
        const size_t slash = path.find_last_of("\\/:");
        if (slash != std::string::npos)
            path.erase(0, slash + 1);
        if (const size_t dot = path.rfind('.'); dot != std::string::npos)
            path.erase(dot);
        for (char& c : path)
            c = char(std::tolower(static_cast<unsigned char>(c)));
        return path;
    }

    // The program for a launched xex stem (DOWNPOUR_LAUNCH_MAP "default=BigBumpin,CharacterTool=...,"),
    // and the stem as the map spells it; empty if the disc has no such executable.
    std::string LaunchProgram(const std::string& stem, std::string& map_stem)
    {
        const std::string map = DOWNPOUR_LAUNCH_MAP;
        size_t at = 0;
        while (at < map.size())
        {
            size_t end = map.find(',', at);
            if (end == std::string::npos)
                end = map.size();
            const std::string entry = map.substr(at, end - at);
            at = end + 1;
            const size_t eq = entry.find('=');
            if (eq == std::string::npos)
                continue;
            if (LaunchStem(entry.substr(0, eq)) == stem)
            {
                map_stem = entry.substr(0, eq);
                return entry.substr(eq + 1);
            }
        }
        return {};
    }

    // Starts the program for `path`; false (logged) if there is none or it cannot be started.
    bool LaunchExecutable(const std::string& path)
    {
        std::string map_stem;
        const std::string program = LaunchProgram(LaunchStem(path), map_stem);
        if (program.empty() || g_launch_args.empty())
        {
            LOG_KERNEL(ERROR, "XamLoaderLaunchTitle(\"%s\"): no recompiled program for it on this disc (%s)", path.c_str(),
                       DOWNPOUR_LAUNCH_MAP);
            return false;
        }
        // This runner's kind (Headless or Recomp) and the executable's extension carry over.
        const std::filesystem::path self(g_launch_args[0]);
        const std::string self_stem = self.stem().string();
        const char* kind = self_stem.size() >= 8 && self_stem.compare(self_stem.size() - 8, 8, "Headless") == 0 ? "Headless" : "Recomp";
        std::filesystem::path exe = HostOs::ExecutableDir() / (program + kind);
        exe += self.extension();
        const std::filesystem::path xex = std::filesystem::path(g_launch_xex).parent_path() / (map_stem + "_unpacked.xex");
        std::error_code ec;
        if (!std::filesystem::exists(exe, ec) || !std::filesystem::exists(xex, ec))
        {
            LOG_KERNEL(ERROR, "XamLoaderLaunchTitle(\"%s\"): %s or %s is missing (it is built with %s's switch)", path.c_str(),
                       exe.string().c_str(), xex.string().c_str(), DOWNPOUR_DISC_ID);
            return false;
        }
        // The player's folders and display options carry over. Test-only options (scripted
        // input, frame checks, captures, timeouts) and the log do not.
        std::vector<std::string> args{xex.string()};
        static constexpr const char* kWithValue[] = {"--game-dir", "--save-dir", "--mods-dir", "--config-dir"};
        static constexpr const char* kFlags[] = {"--mute", "--no-pause-unfocused", "--gpu-validation", "--no-streamline"};
        auto listed = [](const auto& list, const std::string& a) {
            return std::find_if(std::begin(list), std::end(list), [&](const char* l) { return a == l; }) != std::end(list);
        };
        for (size_t i = 1; i < g_launch_args.size(); i++)
        {
            const std::string& a = g_launch_args[i];
            if (listed(kWithValue, a) && i + 1 < g_launch_args.size())
            {
                args.push_back(a);
                args.push_back(g_launch_args[++i]);
            }
            else if (listed(kFlags, a))
                args.push_back(a);
        }
        {
            std::lock_guard lock(g_launch_data_mutex);
            if (g_launch_data_present)
            {
                const std::filesystem::path file =
                    std::filesystem::temp_directory_path(ec) /
                    ("downpour_launch_" + std::to_string(uint64_t(std::chrono::steady_clock::now().time_since_epoch().count())) + ".bin");
                std::FILE* f = nullptr;
                if (fopen_s(&f, file.string().c_str(), "wb") != 0)
                    f = nullptr;
                const bool ok = f != nullptr && std::fwrite(g_launch_data.data(), 1, g_launch_data.size(), f) == g_launch_data.size();
                if (f != nullptr)
                    std::fclose(f);
                if (!ok)
                {
                    LOG_KERNEL(ERROR, "XamLoaderLaunchTitle: launch data could not be written to %s", file.string().c_str());
                    return false;
                }
                args.push_back("--launch-data");
                args.push_back(file.string());
            }
        }
        std::string error;
        if (!HostOs::StartProcess(exe, args, error))
        {
            LOG_KERNEL(ERROR, "XamLoaderLaunchTitle(\"%s\"): %s could not be started: %s", path.c_str(), exe.string().c_str(),
                       error.c_str());
            return false;
        }
        LOG_KERNEL(INFO, "XamLoaderLaunchTitle(\"%s\"): started %s; this program ends", path.c_str(), exe.string().c_str());
        return true;
    }
}

PPC_FUNC(__imp__XamLoaderTerminateTitle)
{
    (void)base;
    IMPORT_ENTER(XamLoaderTerminateTitle);
    LOG_KERNEL(ERROR, "XamLoaderTerminateTitle: the title asked to exit (lr=%08X)", uint32_t(ctx.lr));
    Kernel::EndProcess(6);
}

PPC_FUNC(__imp__XamLoaderLaunchTitle)
{
    (void)base;
    IMPORT_ENTER(XamLoaderLaunchTitle);
    std::string path;
    for (uint32_t addr = ctx.r3.u32; addr != 0 && path.size() < 260; addr++)
    {
        const char c = char(GuestMemory::Base()[addr]);
        if (c == 0)
            break;
        path.push_back(c);
    }
    LOG_KERNEL(INFO, "XamLoaderLaunchTitle(%08X \"%s\", flags %08X) (lr=%08X)", ctx.r3.u32, path.c_str(), ctx.r4.u32,
               uint32_t(ctx.lr));
    if (path.empty())
    {
        LOG_KERNEL(INFO, "XamLoaderLaunchTitle: no path, so the title leaves for the dashboard (Quit); exiting");
        Kernel::EndProcess(0);
    }
    if (LaunchExecutable(path))
        Kernel::EndProcess(0);
    LOG_KERNEL(ERROR, "XamLoaderLaunchTitle: the other executable could not be started; exiting");
    Kernel::EndProcess(6);
}

// ---------------------------------------------------------------------------------------
// Interlocked singly linked lists. The push is compiled into the title (sub_8326E9B0), which
// gives the 8-byte header: be32 next, be16 depth, be16 sequence.
//   8326E9BC ldarx r6,0,r5 / rldicl r3,r6,32,32 (old next) / stw r3,0(r4) (entry->next)
//   addis r7,r6,1 (depth + 1) / addi r6,r6,1 (sequence + 1) / rldimi r6,r4,32,0 / stdcx.
// The recompiled ldarx/stdcx. is a host compare-and-swap on the same 8 bytes, so these are too.
// ---------------------------------------------------------------------------------------

namespace
{
    std::atomic_ref<uint64_t> SListHeader(uint32_t list)
    {
        return std::atomic_ref<uint64_t>(*reinterpret_cast<uint64_t*>(GuestMemory::Base() + list));
    }
}

// SLIST_ENTRY* InterlockedPopEntrySList(SLIST_HEADER* list) -> first entry, or 0 when empty.
PPC_FUNC(__imp__InterlockedPopEntrySList)
{
    (void)base;
    IMPORT_ENTER(InterlockedPopEntrySList);
    const std::atomic_ref<uint64_t> header = SListHeader(ctx.r3.u32);
    uint64_t raw = header.load(std::memory_order_acquire);
    for (;;)
    {
        const uint64_t value = __builtin_bswap64(raw);
        const uint32_t entry = uint32_t(value >> 32);
        if (entry == 0)
        {
            ctx.r3.u64 = 0;
            return;
        }
        // The sequence changes with every pop as well, so an entry that was popped and pushed
        // back between the load and the swap cannot be mistaken for the old list.
        const uint32_t depth = uint32_t(value >> 16) & 0xFFFF, sequence = uint32_t(value) & 0xFFFF;
        const uint64_t next = (uint64_t(GuestMemory::Read32(entry)) << 32) | (uint64_t((depth - 1) & 0xFFFF) << 16) |
                              ((sequence + 1) & 0xFFFF);
        if (header.compare_exchange_weak(raw, __builtin_bswap64(next), std::memory_order_acq_rel, std::memory_order_acquire))
        {
            ctx.r3.u64 = entry;
            return;
        }
    }
}

// SLIST_ENTRY* InterlockedFlushSList(SLIST_HEADER* list) -> the whole chain; the list is left empty.
PPC_FUNC(__imp__InterlockedFlushSList)
{
    (void)base;
    IMPORT_ENTER(InterlockedFlushSList);
    const std::atomic_ref<uint64_t> header = SListHeader(ctx.r3.u32);
    uint64_t raw = header.load(std::memory_order_acquire);
    uint64_t value;
    do
        value = __builtin_bswap64(raw);
    while (!header.compare_exchange_weak(raw, __builtin_bswap64((value + 1) & 0xFFFF), std::memory_order_acq_rel,
                                         std::memory_order_acquire));
    ctx.r3.u64 = value >> 32;
}

// void KeInitializeDpc(KDPC* dpc, routine, context), after Xenia: be16 type 0x13, two processor
// bytes, a list entry (+4), routine (+0xC), context (+0x10), two arguments (+0x14, +0x18).
// sub_82D2B178 passes `addi r3,r30,-36` and then stores the processor itself:
// 82D2B2F0 stb r11,-33(r30), byte +3.
PPC_FUNC(__imp__KeInitializeDpc)
{
    (void)base;
    IMPORT_ENTER(KeInitializeDpc);
    const uint32_t dpc = ctx.r3.u32;
    for (uint32_t k = 0; k < 0x1C; k += 4)
        GuestMemory::Write32(dpc + k, 0);
    GuestMemory::Write16(dpc, 0x13);
    GuestMemory::Write32(dpc + 0x0C, ctx.r4.u32);
    GuestMemory::Write32(dpc + 0x10, ctx.r5.u32);
}

// VERIFIED_NOOP: FscSetCacheElementCount(device type, count) sizes the console's file cache;
// the host's file system does its own caching. 0 = success, as Xenia.
PPC_FUNC(__imp__FscSetCacheElementCount)
{
    (void)base;
    IMPORT_ENTER(FscSetCacheElementCount);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// void* MmMapIoSpace(u32 kind, physical address, u32 size, u32 protect) -> an address for the same
// memory. sub_82D4E880 maps each XMA context uncached: 82D4E904 lwz r3,0(r30) (the context) /
// bl MmGetPhysicalAddress / 82D4E910 li r6,1028 / li r5,64 / li r3,2 / bl MmMapIoSpace /
// 82D4E920 stw r3,92(r31). Host memory is coherent, so the normal view serves (Xenia returns the
// address it was given).
PPC_FUNC(__imp__MmMapIoSpace)
{
    (void)base;
    IMPORT_ENTER(MmMapIoSpace);
    const uint32_t phys = ctx.r4.u32;
    const uint32_t guest = GuestMemory::PhysicalToGuest(phys);
    if (guest == 0)
        LOG_KERNEL(WARN, "MmMapIoSpace: physical 0x%08X is not allocated (lr=%08X)", phys, uint32_t(ctx.lr));
    ctx.r3.u64 = guest;
}
