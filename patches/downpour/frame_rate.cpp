// Unlocked frame rate and frame limits (graphics.ini UnlockFrameRate, FrameRateLimit, BackgroundFrameRate).
//
// Two things limit the title. Its world moves by the measured length of each frame (sub_829FE9E8 reads the
// timebase and stores the difference as a double at 0x83737500), so nothing else has to change with the rate.
//
// 1. Every picture is held for two vertical blanks (30 fps). sub_82D20CE0 is the graphics interrupt's swap
//    callback. Bits 8 to 11 of its argument are the number of blanks since the last swap to wait for, the low
//    byte how late a swap may still tear:
//        82D20CE0 mr r30,r3 / ... / rlwinm r29,r30,24,28,31 / clrlwi r27,r30,24 / rlwinm r30,r30,0,0,19
//        lwz r8,16960(r31) / lwz r10,16952(r31) / add r11,r8,r29 / cmplw cr6,r11,r10 / bgt cr6,0x82d20db8
//    The title passes 0x264 and 0x20A. With those four bits 0 the swap is due at once.
//
// 2. The engine's own cap (MaxSmoothedFrameRate, 62). sub_829FE9E8 waits out the rest of a frame of
//    1 / GetMaxTickRate, a virtual function of the engine object at 0x837A9AFC (vtable +304):
//        825C64A8 ... lfs f1,44(r8) (0: no cap) / cmplwi cr6,r11,0 / beqlr cr6 / lfs f1,1160(r3) / blr
//    Our limits are given as that value, so the engine's own wait keeps them.
#include "effects.h"
#include "game_pause.h"
#include "log.h"
#include "port_config.h"

#include <ppc_recomp_shared.h>

#include <mutex>

extern "C" void __imp__sub_82D20CE0(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__sub_825C64A8(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__sub_829FE9E8(PPCContext& ctx, uint8_t* base);

PPC_FUNC(sub_82D20CE0)
{
    if (Port::Config::Get().unlock_fps)
        ctx.r3.u64 = ctx.r3.u32 & ~0xF00u;
    __imp__sub_82D20CE0(ctx, base);
}

PPC_FUNC(sub_825C64A8)
{
    __imp__sub_825C64A8(ctx, base);
    const auto& config = Port::Config::Get();
    static std::once_flag logged;
    std::call_once(logged, [&] { LOG_PATCH(INFO, "Frame rate: the engine's own cap is %.0f fps, %s", ctx.f1.f64, config.unlock_fps ? "lifted" : "kept"); });
    if (config.unlock_fps)
        ctx.f1.f64 = 0.0;
    float limit = config.fps_limit;
    if (!Port::WindowFocused() && config.background_fps > 0 && (limit <= 0 || config.background_fps < limit))
        limit = config.background_fps;
    if (Kernel::ClocksStopped()) // Photo Mode: the engine would wait for a time that never comes
        limit = 0, ctx.f1.f64 = 0.0;
    if (limit > 0 && (ctx.f1.f64 <= 0 || limit < ctx.f1.f64))
        ctx.f1.f64 = limit;
}

PPC_FUNC(sub_829FE9E8)
{
    Kernel::WaitWhileGamePaused(); // PauseOnFocusLoss: the main loop is held here
    ApplyEffectSwitches(base);
    __imp__sub_829FE9E8(ctx, base);
}
