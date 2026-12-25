// Mouse look. sub_829D7DB0 is the engine's per-frame controller update: for each connected pad it
// hands the sticks, as fractions of full deflection, to the viewport client's InputAxis (vtable +36):
//
//   829D7DB0 mflr r12 / ... / mr r27,r3 (the viewport) / fmr f30,f1 (the frame's seconds)
//   lhz r7,108(r1) (right stick X) / extsh r11,r7 / fcfid f7,f8 / lwz r3,52(r27) (the client) /
//   li r9,1 (gamepad) / ld r6,21592(r23) (the key's name) / mr r5,r31 (player) / lwz r10,0(r3) /
//   lwz r8,36(r10) / fmuls f1,f6,f29 / mtctr r8 / bctrl
//
// The mouse's turn is sent as a second call with the right stick's keys (0x837C5458 and 0x837C5460, the
// names those two calls load). The look commands add up the calls of a frame, and only the pad code
// limits a value to 1, so any speed gets through. Measured in the opening corridor (docs/phase3-playable.md):
// the camera turns 205 degrees a second sideways and 174 up or down for each 1.0 above the title's
// dead zone of 0.2. The title's own scaling (zoom) stays in effect.
//
// The PC build's mouse axes are still there (names at 0x837C50E8 and 0x837C50F0, made by sub_82576B40),
// but values sent to them do not turn the camera.

#include "input_provider.h"
#include "log.h"
#include "menu_mouse.h"

#include <ppc_recomp_shared.h>

#include <cmath>
#include <mutex>

extern "C" void __imp__sub_829D7DB0(PPCContext& ctx, uint8_t* base);

namespace
{
    constexpr uint32_t kRightXName = 0x837C5458, kRightYName = 0x837C5460;
    constexpr float kYawPerSecond = 205.0f, kPitchPerSecond = 174.0f, kDeadZone = 0.2f;
    // The title rounds each frame's turn down to a whole rotation unit, up to one unit lost a frame: at 150 fps a
    // slow movement of 2 degrees turned 1.1. Every turn is sent one unit larger.
    constexpr float kRotationUnit = 360.0f / 65536.0f;

    void InputAxis(const PPCContext& at, uint8_t* base, uint32_t viewport, uint64_t key, double value, double seconds)
    {
        PPCContext ctx = at;
        ctx.r1.u32 -= 256; // a frame of its own below the caller's
        const uint32_t client = PPC_LOAD_U32(viewport + 52);
        if (client == 0)
            return;
        ctx.r3.u64 = client;
        ctx.r4.u64 = viewport;
        ctx.r5.u64 = 0; // player 1
        ctx.r6.u64 = key;
        ctx.f1.f64 = value;
        ctx.f2.f64 = seconds;
        ctx.r9.u64 = 1; // a gamepad
        ctx.ctr.u64 = PPC_LOAD_U32(PPC_LOAD_U32(client) + 36);
        PPC_CALL_INDIRECT_FUNC(ctx.ctr.u32);
    }
}

PPC_FUNC(sub_829D7DB0)
{
    const PPCContext entry = ctx;
    __imp__sub_829D7DB0(ctx, base);
    const uint32_t viewport = entry.r3.u32;
    const float seconds = float(entry.f1.f64);
    Kernel::NoteDirectLook(!Port::MenuMouse::MenuUp()); // in the title's menus the camera is not free
    float yaw = 0, pitch = 0; // degrees since the last frame, right and up
    if (viewport == 0 || !(seconds > 0) || !Kernel::TakeLookDelta(yaw, pitch))
        return;
    const auto axis = [&](uint32_t name, float degrees, float per_second) {
        if (degrees != 0)
            InputAxis(entry, base, viewport, PPC_LOAD_U64(name),
                      std::copysign((std::abs(degrees) + kRotationUnit) / (per_second * seconds) + kDeadZone, degrees), seconds);
    };
    axis(kRightXName, yaw, kYawPerSecond);
    axis(kRightYName, -pitch, kPitchPerSecond); // the pad code sends stick up as a negative value
    if (yaw != 0 || pitch != 0)
    {
        static std::once_flag logged;
        std::call_once(logged, [&] { LOG_PATCH(INFO, "Mouse look: first turn, %.2f degrees right, %.2f up", yaw, pitch); });
    }
}
