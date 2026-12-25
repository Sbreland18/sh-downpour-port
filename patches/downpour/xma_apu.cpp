// XMA decoder registers (APU MMIO). The title's audio engine imports only XMACreateContext and
// XMAReleaseContext and drives the decoder through its registers at 0x7FEA0000 + 4 * index
// (kernel_xma.cpp decodes). Recompiled code writes them to plain guest memory, so the functions
// that touch them are wrapped. They are all the places where Downpour's code forms such an
// address (lis rX,32746 or addis rX,rX,8187, a word index shifted left by 2):
//
//   sub_82D4E820  reads the context array's physical address (register 0x600) into 0x83745DE0:
//                   82D4E820 lis r11,32746 / lis r10,-31884 / ori r11,r11,6144 /
//                   lwbrx r11,0,r11 / stw r11,24032(r10) / blr
//   sub_82D4E880  after XMACreateContext, clear bits (register 0x6A0 + n):
//                   lwz r11,24032(r24) / subf r11,r11,r3 / srawi r11,r11,6 / ... /
//                   addis r9,r9,8187 / slw r11,r10,r11 / addi r9,r9,-31072 (0x86A0) /
//                   rlwinm r10,r9,2,0,29 / stwbrx r11,0,r10 / eieio
//   sub_82D4F0A8  lock (disable) bits (register 0x690 + n), for every voice:
//                   lhz r11,80(r11) / ... / addis r7,r7,8187 / slw r11,r10,r11 /
//                   addi r7,r7,-31088 (0x8690) / rlwinm r10,r7,2,0,29 / stwbrx r11,0,r10
//                 It also writes 2 << 24 and 3 << 24 to 0x7FEA1804 around that (stwx r10,0,r11);
//                 Xenia leaves that register unhandled, and so does this file.
//   sub_82D4F218  copies a voice's changed fields into its context, then kick (enable) bits
//                 (register 0x650 + n):
//                   lhz r11,80(r11) / ... / addis r9,r9,8187 / slw r11,r10,r11 /
//                   addi r9,r9,-31152 (0x8650) / rlwinm r10,r9,2,0,29 / stwbrx r11,0,r10
//
// The writes: each ends in eieio, which XenonRecomp turns into PPC_MM_STORE_U32, and
// recomp/indirect_call.h sends those to Kernel::XmaRegisterWrite one by one. (Taking the words after
// a writer returns would lose bits: the loops over voices write one register several times.)
// The read: sub_82D4E820 is wrapped so that the register is filled first.

#include "log.h"
#include "xma_apu.h"

#include <ppc_recomp_shared.h>

#include <mutex>

extern "C" void __imp__sub_82D4E820(PPCContext& ctx, uint8_t* base);

PPC_FUNC(sub_82D4E820)
{
    const uint32_t contexts = Kernel::XmaContextArrayPhysical(); // allocates them on first use
    static std::once_flag logged;
    std::call_once(logged, [&] { LOG_PATCH(INFO, "XMA decoder registers: the title reads the context array address (%08X)", contexts); });
    __imp__sub_82D4E820(ctx, base);
}
