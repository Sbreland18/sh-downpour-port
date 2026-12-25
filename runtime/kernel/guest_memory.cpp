#include "guest_memory.h"
#include "log.h"
#include "range_heap.h"

#include <ppc_context.h>

#include <atomic>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#include <cerrno>
#endif

namespace
{
    uint8_t* g_base = nullptr;
    RangeHeap g_virtual(GuestMemory::kHeapBegin, GuestMemory::kHeapEnd);
    RangeHeap g_virtual_small(GuestMemory::kSmallPageBegin, GuestMemory::kHeapBegin);
    RangeHeap& VirtualHeapFor(uint32_t addr)
    {
        return addr < GuestMemory::kHeapBegin ? g_virtual_small : g_virtual;
    }
    // Physical memory offsets [0, 512 MB). 0xA0000000/0xC0000000 alias each other (Init);
    // the 0xE0000000 view maps the same memory one page on (guest 0xE0000000 + x = physical x + 0x1000).
    RangeHeap g_physical(0, GuestMemory::kPhysicalSize);
    std::mutex g_views_mutex;
    uint32_t g_title_id = 0;
    struct XexResource
    {
        std::string name;
        uint32_t address = 0, size = 0;
    };
    std::vector<XexResource> g_xex_resources;
    uint32_t g_xex_system_flags = 0;
    std::vector<uint8_t> g_xex_execution_info;
    GuestMemory::XexTls g_xex_tls;
    GuestMemory::XexImage g_xex_image;
    std::map<uint32_t, uint32_t> g_physical_views; // physical start -> view base
    std::atomic<uint32_t> g_physical_changes{1};   // raised by every physical allocation and free

    uint32_t BE32(const uint8_t* p)
    {
        uint32_t v;
        std::memcpy(&v, p, 4);
        return __builtin_bswap32(v); // one load and bswap (the GPU thread reads registers per draw)
    }
    uint16_t BE16(const uint8_t* p)
    {
        return uint16_t((p[0] << 8) | p[1]);
    }
}

// Handler for indirect calls outside the code range (recomp/indirect_call.h); set with the
// function table. Defined here so host-only builds without Condemned2Recomp also link.
extern "C" void (*g_downpour_unmapped_indirect)(PPCContext& ctx, uint8_t* base);
void (*g_downpour_unmapped_indirect)(PPCContext& ctx, uint8_t* base) = nullptr;

namespace GuestMemory
{
#ifdef _WIN32
    static uint8_t* ReserveGuestSpace()
    {
        // Layout (CLAUDE.md §5.1): one 4 GB host reservation. The 0xA0000000 and 0xC0000000
        // physical views are two mappings of one 512 MB section, so a physical page written
        // through one is seen through the other (the title does this: it hands the GPU a
        // physical address of an 0xA0000000 allocation and later reads the same memory back
        // as 0xC0000000 + physical, e.g. the GPU callback argument 0xC0028180 in the boot log).
        // The 0xE0000000 view maps the same section from offset 0x1000 (guest 0xE0000000 + x =
        // physical x + 0x1000, as on the console and in Xenia): the 64 KB alignment rule on the
        // offset does not apply with MEM_REPLACE_PLACEHOLDER. Its last page (0xFFFFF000) would be
        // physical 512 MB, which does not exist: it is plain memory. Big Bumpin' and Sneak King
        // write command lists through 0xE0000000 and read them back through 0xC0000000.
        // Everything else is committed up front; Windows backs untouched pages lazily.
        using VirtualAlloc2Fn = PVOID(WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
        using MapViewOfFile3Fn = PVOID(WINAPI*)(HANDLE, HANDLE, PVOID, ULONG64, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
        HMODULE kernelbase = GetModuleHandleW(L"kernelbase.dll");
        auto virtual_alloc2 = kernelbase ? reinterpret_cast<VirtualAlloc2Fn>(GetProcAddress(kernelbase, "VirtualAlloc2")) : nullptr;
        auto map_view3 = kernelbase ? reinterpret_cast<MapViewOfFile3Fn>(GetProcAddress(kernelbase, "MapViewOfFile3")) : nullptr;
        if (virtual_alloc2 == nullptr || map_view3 == nullptr)
        {
            LOG_KERNEL(ERROR, "VirtualAlloc2/MapViewOfFile3 unavailable (Windows 10 1803+ required)");
            return nullptr;
        }
        auto* base = static_cast<uint8_t*>(virtual_alloc2(nullptr, nullptr, kSize, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER,
                                                         PAGE_NOACCESS, nullptr, 0));
        if (base == nullptr)
        {
            LOG_KERNEL(ERROR, "Reserving the 4 GB guest space failed (error %lu)", GetLastError());
            return nullptr;
        }
        // Split the placeholder into [0, A0000000) [A0000000, C0000000) [C0000000, E0000000)
        // [E0000000, FFFFF000) [FFFFF000, 4 GB).
        constexpr uint64_t kViewA = 0xA0000000, kViewC = 0xC0000000, kViewE = 0xE0000000;
        constexpr uint64_t kViewEOffset = 0x1000, kViewEEnd = kViewE + kPhysicalSize - kViewEOffset;
        for (uint64_t split : {kViewA, kViewC, kViewE, kViewEEnd})
        {
            if (!VirtualFree(base + split, kSize - split, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER))
            {
                LOG_KERNEL(ERROR, "Splitting the guest reservation at 0x%llX failed (error %lu)",
                           static_cast<unsigned long long>(split), GetLastError());
                return nullptr;
            }
        }
        auto commit = [&](uint64_t begin, uint64_t end) {
            return virtual_alloc2(nullptr, base + begin, end - begin, MEM_RESERVE | MEM_COMMIT | MEM_REPLACE_PLACEHOLDER,
                                  PAGE_READWRITE, nullptr, 0) != nullptr;
        };
        HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, kPhysicalSize, nullptr);
        bool ok = section != nullptr && commit(0, kViewA) && commit(kViewEEnd, kSize);
        for (uint64_t view : {kViewA, kViewC})
            ok = ok && map_view3(section, GetCurrentProcess(), base + view, 0, kPhysicalSize, MEM_REPLACE_PLACEHOLDER,
                                 PAGE_READWRITE, nullptr, 0) != nullptr;
        ok = ok && map_view3(section, GetCurrentProcess(), base + kViewE, kViewEOffset, kPhysicalSize - kViewEOffset,
                             MEM_REPLACE_PLACEHOLDER, PAGE_READWRITE, nullptr, 0) != nullptr;
        if (!ok)
        {
            LOG_KERNEL(ERROR, "Mapping the guest space failed (error %lu)", GetLastError());
            return nullptr;
        }
        // The section handle is no longer needed: the views keep the section alive.
        CloseHandle(section);
        return base;
    }
#else
    // POSIX (Linux, Steam Deck): the same layout. A 4 GB PROT_NONE reservation; [0, A0000000)
    // and the last page [FFFFF000, 4 GB) are anonymous memory, and one 512 MB memfd is mapped at
    // 0xA0000000 and 0xC0000000, and from offset 0x1000 at 0xE0000000, so all three physical
    // views share their pages. Pages are backed lazily (MAP_NORESERVE), as on Windows.
    static uint8_t* ReserveGuestSpace()
    {
        void* reservation = mmap(nullptr, kSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (reservation == MAP_FAILED)
        {
            LOG_KERNEL(ERROR, "Reserving the 4 GB guest space failed (%s)", strerror(errno));
            return nullptr;
        }
        auto* base = static_cast<uint8_t*>(reservation);
        constexpr uint64_t kViewA = 0xA0000000, kViewC = 0xC0000000, kViewE = 0xE0000000;
        auto commit = [&](uint64_t begin, uint64_t end) {
            return mmap(base + begin, end - begin, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE,
                        -1, 0) != MAP_FAILED;
        };
        constexpr uint64_t kViewEOffset = 0x1000, kViewEEnd = kViewE + kPhysicalSize - kViewEOffset;
        const int section = memfd_create("downpour-guest-physical", MFD_CLOEXEC);
        bool ok = section >= 0 && ftruncate(section, off_t(kPhysicalSize)) == 0 && commit(0, kViewA) && commit(kViewEEnd, kSize);
        for (uint64_t view : {kViewA, kViewC})
            ok = ok && mmap(base + view, kPhysicalSize, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, section, 0) != MAP_FAILED;
        ok = ok && mmap(base + kViewE, kPhysicalSize - kViewEOffset, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, section,
                        off_t(kViewEOffset)) != MAP_FAILED;
        if (!ok)
        {
            LOG_KERNEL(ERROR, "Mapping the guest space failed (%s)", strerror(errno));
            munmap(base, kSize);
            if (section >= 0)
                close(section);
            return nullptr;
        }
        // The mappings keep the memfd's pages alive.
        close(section);
        return base;
    }
#endif

    bool Init()
    {
        uint8_t* base = ReserveGuestSpace();
        if (base == nullptr)
            return false;
        g_base = base;
        g_host_base = base;
        LOG_KERNEL(INFO, "Guest memory: 4 GB at host %p (0xA0000000, 0xC0000000 and 0xE0000000 views share 512 MB physical)",
                   static_cast<void*>(g_base));
        return true;
    }
    uint8_t* g_host_base = nullptr;

    uint8_t* Base()
    {
        return g_base;
    }

    const XexImage& XexImageInfo()
    {
        return g_xex_image;
    }

    uint64_t PhysicalUsedBytes()
    {
        return g_physical.UsedBytes();
    }

    bool FindXexResource(const std::string& name, uint32_t& address, uint32_t& size)
    {
        for (const XexResource& r : g_xex_resources)
            if (r.name == name)
            {
                address = r.address, size = r.size;
                return true;
            }
        return false;
    }

    uint32_t TitleId()
    {
        return g_title_id;
    }

    uint32_t XexSystemFlags()
    {
        return g_xex_system_flags;
    }

    const std::vector<uint8_t>& XexExecutionInfo()
    {
        return g_xex_execution_info;
    }

    const XexTls& XexTlsInfo()
    {
        return g_xex_tls;
    }

    uint32_t LoadXex(const std::string& path)
    {
        std::ifstream f(path, std::ios::binary);
        if (!f)
        {
            LOG_KERNEL(ERROR, "Cannot open %s", path.c_str());
            return 0;
        }
        std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (d.size() < 0x200 || memcmp(d.data(), "XEX2", 4) != 0)
        {
            LOG_KERNEL(ERROR, "%s is not an XEX2 file", path.c_str());
            return 0;
        }

        const uint32_t pe_offset = BE32(&d[0x08]);
        const uint32_t security_offset = BE32(&d[0x10]);
        const uint32_t header_count = BE32(&d[0x14]);

        uint32_t entry = 0, image_base = 0, file_format = 0;
        for (uint32_t i = 0; i < header_count; i++)
        {
            const uint32_t key = BE32(&d[0x18 + i * 8]);
            const uint32_t value = BE32(&d[0x18 + i * 8 + 4]);
            if (key == 0x00010100) entry = value;
            else if (key == 0x00010201) image_base = value;
            else if (key == 0x000003FF) file_format = value;
            // Execution info (Xenia xex2_opt_execution_info): media id, version, base version,
            // title id (+0xC), ...
            else if (key == 0x00040006 && value + 0x18 <= d.size())
            {
                g_title_id = BE32(&d[value + 0xC]);
                g_xex_execution_info.assign(d.begin() + value, d.begin() + value + 0x18);
            }
            else if (key == 0x00030000) g_xex_system_flags = value;
            else if (key == 0x00020104 && value + 16 <= d.size())
            {
                g_xex_tls = {BE32(&d[value]), BE32(&d[value + 4]), BE32(&d[value + 8]), BE32(&d[value + 12])};
                LOG_KERNEL(INFO, "XEX TLS: %u slots, static data %u bytes (template 0x%08X, %u bytes)",
                           g_xex_tls.slot_count, g_xex_tls.data_size, g_xex_tls.raw_data_address, g_xex_tls.raw_data_size);
            }
            else if (key == 0x000002FF && value + 4 <= d.size())
            {
                const uint32_t length = BE32(&d[value]);
                for (uint32_t at = value + 4; at + 16 <= value + length && at + 16 <= d.size(); at += 16)
                {
                    XexResource r;
                    for (int c = 0; c < 8 && d[at + c] != 0; c++)
                        r.name.push_back(char(d[at + c]));
                    r.address = BE32(&d[at + 8]);
                    r.size = BE32(&d[at + 12]);
                    LOG_KERNEL(INFO, "XEX resource \"%s\": %08X, %u bytes", r.name.c_str(), r.address, r.size);
                    g_xex_resources.push_back(std::move(r));
                }
            }
        }

        LOG_KERNEL(INFO, "XEX title id %08X, system flags %08X", g_title_id, g_xex_system_flags);
        const uint32_t image_size = BE32(&d[security_offset + 0x4]);
        const uint32_t load_address = BE32(&d[security_offset + 0x110]);
        if (image_base == 0)
            image_base = load_address;
        g_xex_image = {image_base, image_size, entry};

        if (file_format != 0)
        {
            const uint16_t encryption = BE16(&d[file_format + 4]);
            const uint16_t compression = BE16(&d[file_format + 6]);
            if (encryption != 0 || compression > 1)
            {
                LOG_KERNEL(ERROR, "XEX must be unencrypted and uncompressed (enc %u, comp %u): use default_unpacked.xex",
                           encryption, compression);
                return 0;
            }
            if (compression == 1)
            {
                // Basic compression: (data size, zero size) block list after the header.
                const uint32_t info_size = BE32(&d[file_format]);
                const uint32_t blocks = (info_size - 8) / 8;
                uint32_t src = pe_offset, dst = image_base;
                for (uint32_t b = 0; b < blocks; b++)
                {
                    const uint32_t data_size = BE32(&d[file_format + 8 + b * 8]);
                    const uint32_t zero_size = BE32(&d[file_format + 12 + b * 8]);
                    memcpy(g_base + dst, &d[src], data_size);
                    src += data_size;
                    dst += data_size + zero_size; // memory is already zero
                }
                LOG_KERNEL(INFO, "Loaded %s (basic blocks: %u) at 0x%08X, image size 0x%X, entry 0x%08X",
                           path.c_str(), blocks, image_base, image_size, entry);
                return entry;
            }
        }

        const size_t available = d.size() - pe_offset;
        memcpy(g_base + image_base, &d[pe_offset], available < image_size ? available : image_size);
        LOG_KERNEL(INFO, "Loaded %s at 0x%08X, image size 0x%X, entry 0x%08X", path.c_str(), image_base, image_size, entry);
        return entry;
    }

    size_t InstallFunctionTable(const PPCFuncMapping* mappings, PPCFunc* unmapped)
    {
        g_downpour_unmapped_indirect = unmapped;
        // Every 4-byte code slot first points at `unmapped`, so an indirect call to an
        // address the recompiler did not see as a function start is caught and logged.
        for (uint64_t a = PPC_CODE_BASE; a < PPC_CODE_BASE + PPC_CODE_SIZE; a += 4)
            PPC_LOOKUP_FUNC(g_base, a) = unmapped;
        size_t n = 0;
        for (const PPCFuncMapping* m = mappings; m->host != nullptr; m++)
        {
            if (m->guest < PPC_CODE_BASE || m->guest >= PPC_CODE_BASE + PPC_CODE_SIZE)
                continue;
            PPC_LOOKUP_FUNC(g_base, m->guest) = m->host;
            n++;
        }
        LOG_KERNEL(INFO, "Indirect-call table: %zu functions", n);
        return n;
    }

    uint32_t Alloc(uint32_t size, uint32_t align)
    {
        if (size == 0)
            size = 1;
        uint32_t addr = 0;
        if (!g_virtual.Alloc(size, align, kHeapBegin, kHeapEnd - 1, &addr))
        {
            LOG_KERNEL(ERROR, "Guest heap exhausted (request 0x%X, align 0x%X)", size, align);
            return 0;
        }
        return addr;
    }

    uint32_t AllocSmallPages(uint32_t size, uint32_t align)
    {
        if (size == 0)
            size = 1;
        uint32_t addr = 0;
        if (!g_virtual_small.Alloc(size, align, kSmallPageBegin, kHeapBegin - 1, &addr))
        {
            LOG_KERNEL(ERROR, "Guest 4 KB page range exhausted (request 0x%X, align 0x%X)", size, align);
            return 0;
        }
        return addr;
    }

    bool AllocAt(uint32_t addr, uint32_t size)
    {
        return VirtualHeapFor(addr).AllocAt(addr, size);
    }

    uint32_t Free(uint32_t addr)
    {
        const uint32_t size = VirtualHeapFor(addr).Free(addr);
        if (size != 0)
            memset(g_base + addr, 0, size);
        return size;
    }

    bool FindAllocation(uint32_t addr, uint32_t* start, uint32_t* size)
    {
        return VirtualHeapFor(addr).Find(addr, start, size);
    }

    uint32_t PhysicalAlloc(uint32_t view_base, uint32_t size, uint32_t align, uint32_t min_phys, uint32_t max_phys)
    {
        if (max_phys > kPhysicalSize - 1)
            max_phys = kPhysicalSize - 1;
        uint32_t phys = 0;
        // The 0xE0000000 view is offset by one page: guest 0xE0000000 + x = physical x + 0x1000.
        const uint32_t view_offset = view_base == 0xE0000000 ? 0x1000 : 0;
        if (min_phys < view_offset)
            min_phys = view_offset;
        if (size == 0 || min_phys > max_phys || !g_physical.Alloc(size, align, min_phys, max_phys, &phys))
            return 0;
        std::lock_guard lock(g_views_mutex);
        g_physical_views[phys] = view_base;
        g_physical_changes.fetch_add(1, std::memory_order_release);
        return view_base + phys - view_offset;
    }

    uint32_t PhysicalFree(uint32_t guest_addr)
    {
        const uint32_t size = g_physical.Free(GuestToPhysical(guest_addr));
        g_physical_changes.fetch_add(1, std::memory_order_release);
        if (size != 0)
            memset(g_base + guest_addr, 0, size);
        return size;
    }

    uint32_t GuestToPhysical(uint32_t guest_addr)
    {
        return (guest_addr & (kPhysicalSize - 1)) + (guest_addr >= 0xE0000000 ? 0x1000 : 0);
    }

    uint32_t PhysicalToGuest(uint32_t phys)
    {
        // The GPU thread asks this several times a draw: each thread remembers the allocation last
        // found for each 64 KB (hashed), until any allocation or free.
        struct Known
        {
            uint32_t changes = 0, start = 0, size = 0, view = 0;
        };
        thread_local Known known[1024];
        const uint32_t changes = g_physical_changes.load(std::memory_order_acquire); // before the look-up
        Known& k = known[(phys >> 16) & 1023];
        if (k.changes == changes && phys - k.start < k.size)
            return k.view + phys - (k.view == 0xE0000000 ? 0x1000 : 0);
        uint32_t start = 0, size = 0;
        if (!g_physical.Find(phys, &start, &size))
            return 0;
        std::lock_guard lock(g_views_mutex);
        auto it = g_physical_views.find(start);
        if (it == g_physical_views.end())
            return 0;
        k = {changes, start, size, it->second};
        return it->second + phys - (it->second == 0xE0000000 ? 0x1000 : 0);
    }

    uint32_t PhysicalSize(uint32_t guest_addr)
    {
        uint32_t start = 0, size = 0;
        if (!g_physical.Find(GuestToPhysical(guest_addr), &start, &size))
            return 0;
        return size;
    }

    bool IsGuestPointer(const void* host)
    {
        const auto* p = static_cast<const uint8_t*>(host);
        return g_base != nullptr && p >= g_base && p < g_base + kSize;
    }

    uint32_t HostToGuest(const void* host)
    {
        return uint32_t(static_cast<const uint8_t*>(host) - g_base);
    }

    void Write8(uint32_t guest_addr, uint8_t value)
    {
        g_base[guest_addr] = value;
    }

    uint16_t Read16(uint32_t guest_addr)
    {
        return uint16_t(uint16_t(g_base[guest_addr]) << 8 | g_base[guest_addr + 1]);
    }

    void Write16(uint32_t guest_addr, uint16_t value)
    {
        g_base[guest_addr] = uint8_t(value >> 8);
        g_base[guest_addr + 1] = uint8_t(value);
    }

    void Write64(uint32_t guest_addr, uint64_t value)
    {
        Write32(guest_addr, uint32_t(value >> 32));
        Write32(guest_addr + 4, uint32_t(value));
    }

    void Read32Array(uint32_t guest_addr, uint32_t count, uint32_t* out)
    {
        const uint8_t* p = g_base + guest_addr;
        // memcpy + bswap per word: the compiler turns the loop into vector byte shuffles.
        for (uint32_t i = 0; i < count; i++)
        {
            uint32_t v;
            std::memcpy(&v, p + 4 * size_t(i), 4);
            out[i] = __builtin_bswap32(v);
        }
    }

    uint64_t Read64(uint32_t guest_addr)
    {
        return (uint64_t(BE32(g_base + guest_addr)) << 32) | BE32(g_base + guest_addr + 4);
    }
}
