// Looking up and down at any frame rate. The title multiplies the up/down look by the frame's length twice,
// so holding the stick for 0.3 s turned 40 degrees at its own 30 fps, 20 at 60 and 10 at 120 (left/right is
// right at every rate; docs/phase4-modernization.md). Both the pad's and the mouse's values pass through the
// viewport client's InputAxis, sub_82697D38 (r5 player, r6 the axis name, f1 value, f2 seconds, r9 gamepad):
//
//   82697D38 mflr r12 / ... / fmr f31,f1 / mr r21,r3 / fmr f30,f2 / ... / mr r28,r5 / mr r27,r6 / mr r26,r9
//
// The part of XboxTypeS_RightY (name at 0x837C5460) beyond the title's dead zone of 0.2 is scaled by 1/30 s
// over the frame's length, which gives the speed the title has at 30 fps.
#include "port_config.h"

#include <ppc_recomp_shared.h>

#include <algorithm>
#include <cmath>

extern "C" void __imp__sub_82697D38(PPCContext& ctx, uint8_t* base);

PPC_FUNC(sub_82697D38)
{
    constexpr uint32_t kRightYName = 0x837C5460;
    constexpr double kDeadZone = 0.2, kTitleFrame = 1.0 / 30.0;
    const double value = ctx.f1.f64, seconds = ctx.f2.f64;
    if (Port::Config::Get().unlock_fps && seconds > 0 && std::abs(value) > kDeadZone && ctx.r6.u64 == PPC_LOAD_U64(kRightYName))
    {
        const double scale = std::min(kTitleFrame / seconds, 100.0);
        ctx.f1.f64 = float(std::copysign((std::abs(value) - kDeadZone) * scale + kDeadZone, value));
    }
    __imp__sub_82697D38(ctx, base);
}
