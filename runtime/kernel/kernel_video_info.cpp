// Display queries and video-setup calls (Vd*) that used to be logging stubs (docs/phase3-
// playable.md, "Stub audit"). Layouts and values follow Xenia's xboxkrnl_video.cc / xbox.h
// for a 1280x720 60 Hz widescreen HD output, the mode this runtime presents
// (kernel_video.cpp). The title's uses are named at each function.

#include "guest_memory.h"
#include "imports.h"
#include "kernel_video.h"
#include "log.h"
#include "port_config.h"

#include <ppc_context.h>

#include <bit>
#include <cstring>

namespace
{
    // The title's own mode, whatever the picture's size and shape: the renderer scales its surfaces
    // (CommandProcessor::SurfaceScale).
    uint32_t Width() { return Port::Config::kTitleWidth; }
    uint32_t Height() { return Port::Config::kTitleHeight; }
    constexpr float kRefreshRate = 60.0f;

    void Zero(uint32_t addr, uint32_t size)
    {
        for (uint32_t i = 0; i < size; i += 4)
            GuestMemory::Write32(addr + i, 0);
    }

    // X_VIDEO_MODE (0x30 bytes, BE): +0 width, +4 height, +8 interlaced, +0xC widescreen,
    // +0x10 hi-def, +0x14 refresh rate (float), +0x18 video standard (1 = NTSC),
    // +0x1C 0x4A, +0x20 0x01 (Xenia's unknown fields), +0x24 reserved.
    void WriteVideoMode(uint32_t mode)
    {
        Zero(mode, 0x30);
        GuestMemory::Write32(mode + 0x00, Width());
        GuestMemory::Write32(mode + 0x04, Height());
        GuestMemory::Write32(mode + 0x08, 0);
        GuestMemory::Write32(mode + 0x0C, 1);
        GuestMemory::Write32(mode + 0x10, 1);
        GuestMemory::Write32(mode + 0x14, std::bit_cast<uint32_t>(kRefreshRate));
        GuestMemory::Write32(mode + 0x18, 1);
        GuestMemory::Write32(mode + 0x1C, 0x4A);
        GuestMemory::Write32(mode + 0x20, 0x01);
    }
}

namespace Video
{
    void WriteVideoModeForXam(uint32_t mode)
    {
        WriteVideoMode(mode);
    }
}

// void VdQueryVideoMode(X_VIDEO_MODE* mode). sub_8266A728 (bl at 0x8266A7F0) stores the width
// into the device at +21540 and +21548 and the height at +21544; sub_8266DB50 (0x8266DB88) reads
// the mode too. A stub that wrote nothing would leave both reading uninitialised stack.
PPC_FUNC(__imp__VdQueryVideoMode)
{
    (void)base;
    IMPORT_ENTER(VdQueryVideoMode);
    WriteVideoMode(ctx.r3.u32);
}

// u32 VdQueryVideoFlags(): bit 0 widescreen, bit 1 width >= 1024, bit 2 width >= 1920 (Xenia)
// -> 3. sub_8266C580 (bl at 0x8266C63C): with bit 0 set it takes the device's height (+21544)
// instead of clamping the height it scaled.
PPC_FUNC(__imp__VdQueryVideoFlags)
{
    (void)base;
    IMPORT_ENTER(VdQueryVideoFlags);
    ctx.r3.u64 = 1 | (Width() >= 1024 ? 2 : 0) | (Width() >= 1920 ? 4 : 0);
}

// void VdGetCurrentDisplayInformation(X_DISPLAY_INFO* info), 0x58 bytes (Xenia):
// +0 front buffer width/height (u16), +8 scaler parameters (source rect 0,0,w,h; scaled output
// w,h; vertical and horizontal filter type 1), +0x40 overscan l/t/r/b (u16: 320,180,320,180),
// +0x48 display width/height (u16), +0x4C refresh rate (float), +0x56 actual display width.
// sub_8266AA60 (bl at 0x8266AAD8) copies +0x48, +0x4A and +0x56 into the device (+21540,
// +21544, +21548); sub_82670460 (0x826707B0) reads the byte at +5; sub_8266F718 (0x8266F8E8)
// also calls it.
PPC_FUNC(__imp__VdGetCurrentDisplayInformation)
{
    (void)base;
    IMPORT_ENTER(VdGetCurrentDisplayInformation);
    const uint32_t info = ctx.r3.u32;
    Zero(info, 0x58);
    GuestMemory::Write16(info + 0x00, Width());
    GuestMemory::Write16(info + 0x02, Height());
    GuestMemory::Write32(info + 0x08 + 0x08, Width());  // scaler source rect x2
    GuestMemory::Write32(info + 0x08 + 0x0C, Height()); // scaler source rect y2
    GuestMemory::Write32(info + 0x08 + 0x10, Width());  // scaled output width
    GuestMemory::Write32(info + 0x08 + 0x14, Height()); // scaled output height
    GuestMemory::Write32(info + 0x08 + 0x18, 1);       // vertical filter type
    GuestMemory::Write32(info + 0x08 + 0x28, 1);       // horizontal filter type
    GuestMemory::Write16(info + 0x40, 320);
    GuestMemory::Write16(info + 0x42, 180);
    GuestMemory::Write16(info + 0x44, 320);
    GuestMemory::Write16(info + 0x46, 180);
    GuestMemory::Write16(info + 0x48, Width());
    GuestMemory::Write16(info + 0x4A, Height());
    GuestMemory::Write32(info + 0x4C, std::bit_cast<uint32_t>(kRefreshRate));
    GuestMemory::Write16(info + 0x56, Width());
}

// void VdGetCurrentDisplayGamma(u32* type, float* power): type 2 (BT.709), power 2.22222233
// (Xenia's defaults). sub_82667758 (bl at 0x82667784) reads both and looks the type up in a
// table before building its gamma ramp.
PPC_FUNC(__imp__VdGetCurrentDisplayGamma)
{
    (void)base;
    IMPORT_ENTER(VdGetCurrentDisplayGamma);
    GuestMemory::Write32(ctx.r3.u32, 2);
    GuestMemory::Write32(ctx.r4.u32, std::bit_cast<uint32_t>(2.22222233f));
}

// void VdGetSystemCommandBuffer(void* buffer, u32* value): Xenia zeroes 0x94 bytes, writes
// 0xBEEF0000 to the first word and 0xBEEF0001 to *value. Its only caller, the D3D device setup
// sub_8265F2B0 (bl at 0x8265F4B4), reads *value back (r1+116) for the setup that follows.
PPC_FUNC(__imp__VdGetSystemCommandBuffer)
{
    (void)base;
    IMPORT_ENTER(VdGetSystemCommandBuffer);
    Zero(ctx.r3.u32, 0x94);
    GuestMemory::Write32(ctx.r3.u32, 0xBEEF0000);
    GuestMemory::Write32(ctx.r4.u32, 0xBEEF0001);
}

// BOOL VdPersistDisplay(u32, u32* buffer) -> 0, *buffer = 0. The console keeps the last frame
// on screen across a title switch; there is none here. sub_8265F2B0 (bl at 0x8265F774) frees
// *buffer with MmFreePhysicalMemory only when the result is non-zero, so 0 is the "nothing
// persisted" path. (Xenia returns 1 with a 64-byte allocation.)
PPC_FUNC(__imp__VdPersistDisplay)
{
    (void)base;
    IMPORT_ENTER(VdPersistDisplay);
    if (ctx.r4.u32 != 0)
        GuestMemory::Write32(ctx.r4.u32, 0);
    ctx.r3.u64 = 0;
}

// u32 VdInitializeScalerCommandBuffer(12 args, dest = arg 10, count = arg 11) -> dwords written.
// VERIFIED_NOOP: returns 0 and writes nothing. sub_8266E098 (bl at 0x8266E238) copies `result`
// dwords of its stack buffer (r1+192) into its command buffer (memcpy sub_8255D270, then the
// write pointer +48 moves on by as much), so 0 adds no scaler commands; this runtime presents
// through VdSwap and scales on the host. (Xenia returns the count after writing that many NOPs,
// the same commands in effect.)
PPC_FUNC(__imp__VdInitializeScalerCommandBuffer)
{
    (void)base;
    IMPORT_ENTER(VdInitializeScalerCommandBuffer);
    ctx.r3.u64 = 0;
}

// u32 VdGetGraphicsAsicID() -> 0. Not imported by Condemned 2 (absent from import_table.inc);
// kept for the shared runtime. (Xenia returns 0x11.)
PPC_FUNC(__imp__VdGetGraphicsAsicID)
{
    (void)base;
    IMPORT_ENTER(VdGetGraphicsAsicID);
    ctx.r3.u64 = 0;
}

// VERIFIED_NOOP: EDRAM training, display-mode and clock-gating calls have no PC counterpart.
// Results as Xenia: 0 (VdRetrainEDRAM, VdRetrainEDRAMWorker, VdSetDisplayMode,
// VdCallGraphicsNotificationRoutines); VdEnableDisableClockGating returns nothing the title
// reads. Callers in Condemned 2: VdRetrainEDRAM and VdRetrainEDRAMWorker sub_8266E318,
// VdSetDisplayMode sub_8266AA60, VdCallGraphicsNotificationRoutines sub_8266C720,
// VdEnableDisableClockGating sub_826618C0. VdInitializeEDRAM is not imported (kept for the
// shared runtime).
#define DOWNPOUR_VIDEO_NOOP(Name, result)  \
    PPC_FUNC(__imp__##Name)                  \
    {                                        \
        (void)base;                          \
        IMPORT_ENTER(Name);                  \
        ctx.r3.u64 = result;                 \
    }
DOWNPOUR_VIDEO_NOOP(VdRetrainEDRAM, 0)
DOWNPOUR_VIDEO_NOOP(VdRetrainEDRAMWorker, 0)
DOWNPOUR_VIDEO_NOOP(VdSetDisplayMode, 0)
DOWNPOUR_VIDEO_NOOP(VdCallGraphicsNotificationRoutines, 0)
DOWNPOUR_VIDEO_NOOP(VdInitializeEDRAM, 0)
DOWNPOUR_VIDEO_NOOP(VdEnableDisableClockGating, 0)
#undef DOWNPOUR_VIDEO_NOOP
