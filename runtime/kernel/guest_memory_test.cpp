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
    Expect(GuestMemory::Read32(0xC0000000 + phys + 0x100) == 0, "free zeroes the shared pages");
    Expect(GuestMemory::PhysicalToGuest(phys) == 0, "PhysicalToGuest forgets a freed allocation");
    const uint32_t a = GuestMemory::PhysicalAlloc(0xA0000000, 0x1000, 0x1000, phys, phys + 0xFFF);
    Expect(a == 0xA0000000 + phys && GuestMemory::PhysicalToGuest(phys + 0x10) == a + 0x10, "PhysicalToGuest finds the new view");
    Expect(GuestMemory::PhysicalToGuest(phys + 0x1000) == 0, "PhysicalToGuest stops at the allocation's end");
    return g_failures == 0 ? 0 : 1;
}
