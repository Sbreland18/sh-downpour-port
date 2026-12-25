// Loading a save sometimes never ended. While it loads, the title writes six files to temp:\ (T_TRANSIENT,
// T_PART_VISIBILITY, 20261225061117_01 to _04), each on a thread of its own, and waits until its list of
// save threads is empty. The threads take themselves out of that list without a lock: sub_82A68FA8, a save
// thread's Run, ends with
//   lwz r9,48(r29) / addi r4,r1,112 / lwz r11,44(r29) / addi r3,r11,4 / stw r9,112(r1) / bl 0x824acc50
// where sub_824ACC50 is the array's RemoveItem (it reads the count at +4, moves the items after the one
// it finds, and stores the count less one) and 44(r29) the save file system. The functions that start such
// threads, sub_82A692F0 and sub_82A68980, add to the same list the same way:
//   lwz r3,-28172(r11) / ... bctrl / addi r4,r1,80 / stw r11,48(r29) / addi r3,r26,4 / bl 0x82581108
// Two threads that end together can lose one of the two removals, and the list then never empties. All
// three now happen under one lock.
#include <mutex>

#include "ppc_recomp_shared.h"

namespace
{
    // Recursive: starting a thread may remove from another list on the way.
    std::recursive_mutex g_save_lists;
}

extern "C" void __imp__sub_824ACC50(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__sub_82A692F0(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__sub_82A68980(PPCContext& ctx, uint8_t* base);

PPC_FUNC(sub_824ACC50)
{
    // Only for the save file system's calls: the title uses the function for lists of its own everywhere.
    if (ctx.lr < 0x82A60000 || ctx.lr >= 0x82A6A000)
        return __imp__sub_824ACC50(ctx, base);
    std::lock_guard lock(g_save_lists);
    __imp__sub_824ACC50(ctx, base);
}

PPC_FUNC(sub_82A692F0)
{
    std::lock_guard lock(g_save_lists);
    __imp__sub_82A692F0(ctx, base);
}

PPC_FUNC(sub_82A68980)
{
    std::lock_guard lock(g_save_lists);
    __imp__sub_82A68980(ctx, base);
}
