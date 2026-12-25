#pragma once
// 4 GB guest address space (CLAUDE.md §5.1). Guest address A lives at Base() + A.
// The recompiled code's indirect-call table sits right after the image
// (PPC_IMAGE_BASE + PPC_IMAGE_SIZE, 8 bytes per 4-byte code slot) inside the same
// reservation, as PPC_LOOKUP_FUNC in ppc_context.h expects.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

struct PPCFuncMapping;
struct PPCContext;
typedef void PPCFunc(PPCContext& __restrict__ ctx, uint8_t* base);

namespace GuestMemory
{
    constexpr uint64_t kSize = 0x100000000ull;

    // Reserve and commit the 4 GB space. Returns false on failure (logged).
    bool Init();
    uint8_t* Base();
    extern uint8_t* g_host_base; // Base(), for the inline loads and stores below (the GPU thread's registers)

    // Load an unencrypted, uncompressed XEX2 (default_unpacked.xex) at its load address.
    // Returns the entry point (0 on failure, logged).
    uint32_t LoadXex(const std::string& path);
    // Title id from the loaded XEX's execution info header (0x40006, +0xC); 0 if none.
    uint32_t TitleId();
    // XEX_HEADER_SYSTEM_FLAGS (0x00030000, value inline); 0 if absent.
    uint32_t XexSystemFlags();
    // The 0x18-byte execution info header (0x00040006) as stored in the file (big-endian);
    // empty if absent.
    const std::vector<uint8_t>& XexExecutionInfo();
    // XEX_HEADER_TLS_INFO (0x00020104, Xenia xex2_opt_tls_info): TLS slot count, address and
    // size of the static TLS template (raw data), and the static TLS size per thread.
    struct XexTls
    {
        uint32_t slot_count = 0, raw_data_address = 0, data_size = 0, raw_data_size = 0;
    };
    const XexTls& XexTlsInfo(); // all zero if the header is absent
    // Where the loaded XEX image sits (security info load address, image size, entry point);
    // all zero before LoadXex succeeds.
    struct XexImage
    {
        uint32_t base = 0, size = 0, entry = 0;
    };
    const XexImage& XexImageInfo();
    // A resource of the loaded XEX (XEX_HEADER_RESOURCE_INFO, 0x000002FF: u32 header size, then
    // 16-byte entries of an 8-character name, the guest address and the size). Condemned has
    // one, named after its title id ("534507D2"): the title's XDBF/SPA data. False if absent.
    bool FindXexResource(const std::string& name, uint32_t& address, uint32_t& size);

    // Fill the indirect-call table: every code slot gets `unmapped`, then each
    // recompiled function start gets its host function.
    size_t InstallFunctionTable(const PPCFuncMapping* mappings, PPCFunc* unmapped);

    // Guest virtual heap in [kHeapBegin, kHeapEnd): used by NtAllocateVirtualMemory and for
    // runtime-owned guest blocks (stacks, r13 block, import variables). First-fit over a
    // free list; `align` must be a power of 2. Freed memory is zero-filled on free, so new
    // allocations always start zeroed. Returns 0 on failure (logged).
    constexpr uint32_t kHeapBegin = 0x40000000;
    constexpr uint32_t kHeapEnd = 0x7F000000;
    uint32_t Alloc(uint32_t size, uint32_t align = 16);
    // Virtual memory in 4 KB pages, in [kSmallPageBegin, kHeapBegin): the console keeps 4 KB and
    // 64 KB virtual pages in separate ranges, and Downpour's allocator tells them apart by address
    // (sub_829C56B0: 829C56DC rlwinm r11,r4,0,0,1; 829C56E0 lis r10,16384; 829C56E4 cmplw).
    // AllocAt, Free and FindAllocation serve both ranges. The first 64 KB stay unused.
    constexpr uint32_t kSmallPageBegin = 0x00010000;
    uint32_t AllocSmallPages(uint32_t size, uint32_t align = 0x1000);
    // Allocate exactly [addr, addr+size) if it is entirely free. Returns false otherwise.
    bool AllocAt(uint32_t addr, uint32_t size);
    // Free the allocation starting at `addr`; returns its size (0 if `addr` is not an allocation start).
    uint32_t Free(uint32_t addr);
    // Start and size of the allocation containing `addr`; false if none.
    bool FindAllocation(uint32_t addr, uint32_t* start, uint32_t* size);

    // Physical memory (512 MB) seen through the console's views at 0xA0000000 (64 KB pages),
    // 0xC0000000 (16 MB pages) and 0xE0000000 (4 KB pages): guest = view_base + physical,
    // except that the 0xE0000000 view is one page lower: guest 0xE0000000 + x = physical
    // x + 0x1000 (Condemned 2's own inline conversion, sub_826CD088 at 0x826CD2A4:
    // phys = (va & 0x1FFFFFFF) + (((va >> 20) + 0x200) & 0x1000); Xenia's memory map agrees).
    // One allocator serves all views, so physical ranges never overlap. All three views map
    // the same memory (guest_memory.cpp, Init), so a page written through one is read back
    // through the others.
    constexpr uint32_t kPhysicalSize = 0x20000000;
    // Returns the guest address, 0 on failure. min/max bound the physical address.
    // The block is zeroed here, not when freed: the GPU may still use memory the title has just freed
    // (WriteMemory in kernel_video.cpp).
    uint32_t PhysicalAlloc(uint32_t view_base, uint32_t size, uint32_t align, uint32_t min_phys, uint32_t max_phys);
    uint32_t PhysicalFree(uint32_t guest_addr);  // size freed, 0 if not an allocation start
    uint32_t PhysicalSize(uint32_t guest_addr);  // size of the containing allocation, 0 if none
    uint64_t PhysicalUsedBytes();                 // bytes of live physical allocations
    // Guest address of a physical address, through the view its allocation was made in
    // (0 if the physical address is not allocated). Used for GPU-side addresses.
    uint32_t PhysicalToGuest(uint32_t phys);
    uint32_t GuestToPhysical(uint32_t guest_addr);

    template <typename T>
    T* GuestToHost(uint32_t guest_addr)
    {
        return guest_addr == 0 ? nullptr : reinterpret_cast<T*>(Base() + guest_addr);
    }

    bool IsGuestPointer(const void* host);
    uint32_t HostToGuest(const void* host);

    // Big-endian guest stores/loads for runtime code (never cast raw guest memory, §6).
    void Write8(uint32_t guest_addr, uint8_t value);
    void Write16(uint32_t guest_addr, uint16_t value);
    inline void Write32(uint32_t guest_addr, uint32_t value)
    {
        value = __builtin_bswap32(value);
        std::memcpy(g_host_base + guest_addr, &value, 4);
    }
    void Write64(uint32_t guest_addr, uint64_t value);
    uint16_t Read16(uint32_t guest_addr);
    inline uint32_t Read32(uint32_t guest_addr)
    {
        uint32_t v;
        std::memcpy(&v, g_host_base + guest_addr, 4);
        return __builtin_bswap32(v);
    }
    uint64_t Read64(uint32_t guest_addr);
    // count consecutive big-endian words from guest_addr into out (host order), in one pass.
    void Read32Array(uint32_t guest_addr, uint32_t count, uint32_t* out);
}
