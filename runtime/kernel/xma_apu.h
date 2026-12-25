// XMA decoder registers (kernel_xma.cpp): the interface titles of the XAudio2-era XDK use
// instead of the XMA* kernel calls. See kernel_xma.cpp's top comment and patches/downpour/xma_apu.cpp.
#pragma once

#include <cstdint>

namespace Kernel
{
    // Physical address of the 320 XMA contexts (allocated on first use) after writing it to the
    // ContextArrayAddress register; 0 if they could not be allocated.
    uint32_t XmaContextArrayPhysical();
    // Guest address of decoder register `reg` (a word index, Xenia xma_register_table.inc).
    uint32_t XmaRegisterAddress(uint32_t reg);
    // Act on a write of `mask` (host order) to a kick, lock or clear register.
    void XmaRegisterWrite(uint32_t reg, uint32_t mask);
}
