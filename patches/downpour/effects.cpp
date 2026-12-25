// Effect switches (PC Settings > Effects; graphics.ini MotionBlur, DepthOfField, Bloom,
// AmbientOcclusion, LightShafts, LensFlares): the engine's own SystemSettings flags, which the
// renderer reads as it builds each frame. Off clears the flag; on gives back the title's value.
//
// The settings object is the r3 its loader sub_82486268 is called with, from sub_82579FD0:
//   lis r11,-31876 / addi r29,r11,1676 / mr r3,r29 / bl 0x82486268      (0x837C068C)
// The loader pairs each ini name with its field, e.g.
//   lis r28,-32240 / addi r10,r28,20736   the name "MotionBlur" (0x82105100)
//   addi r10,r3,52 / stw r10,732(r1)      its field, +52
// and the same way +64 AmbientOcclusion, +76 bAllowLightShafts and +96 LensFlares. The fields are
// 32-bit booleans.
//
// Depth of field and bloom are not switched there: with DepthOfField (+60) clear the engine leaves
// out its whole final pass, the colour grading with it, and Bloom (+68) alone changes nothing.
// They are switched in that pass's constructor, sub_823D6260 (r3 the pass, r5 the level's settings),
// the way it does itself when the level's settings have them off:
//   lwz r11,4(r5) / lfs f0,44(r10) / rlwinm r10,r11,0,4,4 / bne ... / stfs f0,24(r3) / stfs f0,20(r3)
//     no depth of field: the most blur near (+20) and far (+24) is 0
//   lwz r11,4(r5) / rlwinm r10,r11,0,3,3 / bnelr cr6 / stfs f0,56(r3)
//     no bloom: its scale (+56) is 0
#include "../../runtime/kernel/log.h"
#include "../../runtime/kernel/port_config.h"
#include "effects.h"

#include "ppc_recomp_shared.h"

namespace
{
    constexpr uint32_t kSystemSettings = 0x837C068C;
    struct Effect
    {
        const char* name;
        uint32_t offset;
        bool Port::Config::*on;
        bool off = false;    // cleared by the port
        uint32_t value = 0;  // the title's own
    };
    Effect g_effects[] = {
        {"motion blur", 52, &Port::Config::motion_blur},
        {"ambient occlusion", 64, &Port::Config::ambient_occlusion},
        {"light shafts", 76, &Port::Config::light_shafts},
        {"lens flares", 96, &Port::Config::lens_flares},
    };
}

void ApplyEffectSwitches(uint8_t* base)
{
    const auto& config = Port::Config::Get();
    for (Effect& e : g_effects)
    {
        const uint32_t address = kSystemSettings + e.offset;
        const uint32_t now = PPC_LOAD_U32(address);
        if (!(config.*e.on) && now != 0)
        {
            e.value = now;
            e.off = true;
            PPC_STORE_U32(address, 0);
            LOG_PATCH(INFO, "Effects: %s off", e.name);
        }
        else if (config.*e.on && e.off)
        {
            e.off = false;
            if (now == 0)
                PPC_STORE_U32(address, e.value);
            LOG_PATCH(INFO, "Effects: %s on", e.name);
        }
    }
}

extern "C" void __imp__sub_823D6260(PPCContext& ctx, uint8_t* base);

PPC_FUNC(sub_823D6260)
{
    const uint32_t pass = ctx.r3.u32;
    __imp__sub_823D6260(ctx, base);
    const auto& config = Port::Config::Get();
    if (!config.depth_of_field)
    {
        PPC_STORE_U32(pass + 20, 0); // 0.0f
        PPC_STORE_U32(pass + 24, 0);
    }
    if (!config.bloom)
        PPC_STORE_U32(pass + 56, 0);
}
