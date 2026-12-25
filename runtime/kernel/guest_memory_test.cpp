// guest_memory.h: the three physical views (0xA0000000, 0xC0000000, 0xE0000000) share one
// 512 MB of physical memory, with the 0xE0000000 view one page on (guest 0xE0000000 + x =
// physical x + 0x1000). A word written through any view is read back through the other two.
// Big Bumpin' and Sneak King write command lists through 0xE0000000 and read them through
// 0xC0000000 (docs/phase1-boot.md). No game data needed. Exit code 0 on success.

#include "guest_memory.h"

#include <cstdio>

namespace
{
    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
}

int main()
{
    if (!GuestMemory::Init())
    {
        std::printf("FAIL: GuestMemory::Init\n");
        return 1;
    }
    const uint32_t e = GuestMemory::PhysicalAlloc(0xE0000000, 0x10000, 0x1000, 0, 0x1FFFFFFF);
    Expect(e >= 0xE0000000, "0xE0000000 allocation");
    const uint32_t phys = GuestMemory::GuestToPhysical(e);
    Expect(phys == e - 0xE0000000 + 0x1000, "0xE0000000 view is one page on");
    GuestMemory::Write32(e + 0x100, 0x81000000);
    Expect(GuestMemory::Read32(0xC0000000 + phys + 0x100) == 0x81000000, "E write seen through 0xC0000000");
    Expect(GuestMemory::Read32(0xA0000000 + phys + 0x100) == 0x81000000, "E write seen through 0xA0000000");
    GuestMemory::Write32(0xC0000000 + phys + 0x200, 0x12345678);
    Expect(GuestMemory::Read32(e + 0x200) == 0x12345678, "C write seen through 0xE0000000");
    Expect(GuestMemory::PhysicalToGuest(phys) == e, "PhysicalToGuest returns the allocating view");
    GuestMemory::Write32(0xFFFFF000, 0xCAFEF00D);
    Expect(GuestMemory::Read32(0xFFFFF000) == 0xCAFEF00D, "last page of 0xE0000000 is writable");
    Expect(GuestMemory::PhysicalFree(e) == 0x10000, "free");
    Expect(GuestMemory::Read32(0xC0000000 + phys + 0x100) == 0x81000000, "the GPU still sees freed memory");
    Expect(GuestMemory::PhysicalToGuest(phys) == 0, "PhysicalToGuest forgets a freed allocation");
    const uint32_t a = GuestMemory::PhysicalAlloc(0xA0000000, 0x1000, 0x1000, phys, phys + 0xFFF);
    Expect(a == 0xA0000000 + phys && GuestMemory::PhysicalToGuest(phys + 0x10) == a + 0x10, "PhysicalToGuest finds the new view");
    Expect(GuestMemory::Read32(a + 0x100) == 0, "a new allocation is zeroed");
    Expect(GuestMemory::PhysicalToGuest(phys + 0x1000) == 0, "PhysicalToGuest stops at the allocation's end");

    // 4 KB and 64 KB virtual pages in separate ranges.
    const uint32_t s4 = GuestMemory::AllocSmallPages(0x5000), s64 = GuestMemory::Alloc(0x10000, 0x10000);
    uint32_t start = 0, size = 0;
    Expect(s4 >= GuestMemory::kSmallPageBegin && s4 + 0x5000 <= 0x40000000 && (s4 & 0xFFF) == 0, "4 KB pages lie below 0x40000000");
    Expect((s64 & 0xC0000000) == 0x40000000, "64 KB pages lie at 0x40000000");
    Expect(GuestMemory::FindAllocation(s4 + 0x4FFF, &start, &size) && start == s4 && size == 0x5000, "4 KB pages are found");
    Expect(!GuestMemory::AllocAt(s4 + 0x1000, 0x1000), "4 KB pages in use are not handed out again");
    GuestMemory::Write32(s4, 1);
    Expect(GuestMemory::Free(s4) == 0x5000 && GuestMemory::Read32(s4) == 0, "4 KB pages are freed and zeroed");
    Expect(GuestMemory::AllocAt(s4, 0x1000) && GuestMemory::Free(s4) == 0x1000, "4 KB pages at a given address");
    return g_failures == 0 ? 0 : 1;
}
