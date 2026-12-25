// Wide and tall pictures (AspectRatio in graphics.ini).
//
// The title draws a 1280x720 screen, always. The renderer stretches that screen over the picture's real
// shape (CommandProcessor::SurfaceScale); the hooks here undo the stretch: the camera sees more to the sides
// on a picture wider than 16:9 (Hor+) and more above and below on a taller one (Vert+).
//
// sub_8269E2E0 sets up the player's view, and is the only place where the picture's camera is made. It builds the projection
// with sub_826A2E30 (r3 matrix, f1 half the field of view, f2 width, f3 height, f4 near plane), once for a
// camera with a fixed shape and once for any other:
//     8269E738 (about) ... lfs f2,492(r9) / bl 0x826a2e30
//     fmuls f1,f31,f0 / bl 0x826a2e30 / li r11,8 / addi r10,r1,344
// which stores
//     stfs f10,0(r31)     1 / tan(half the field of view): the x scale
//     stfs f30,20(r31)    the y scale
// The view's culling planes are taken from this matrix afterwards, so what the wider picture shows is drawn.
#include "log.h"
#include "port_config.h"

#include <ppc_recomp_shared.h>

#include <bit>
#include <cmath>
#include <mutex>

extern "C" void __imp__sub_826A2E30(PPCContext& ctx, uint8_t* base);

namespace
{
    // The picture's shape over the title's 16:9: above 1 wider, below 1 taller.
    float Stretch()
    {
        const auto& c = Port::Config::Get();
        return float(c.render_width) * float(Port::Config::kTitleHeight) / (float(c.render_height) * float(Port::Config::kTitleWidth));
    }

    void Scale(uint8_t* base, uint32_t address, float by)
    {
        PPC_STORE_U32(address, std::bit_cast<uint32_t>(std::bit_cast<float>(PPC_LOAD_U32(address)) * by));
    }
}

PPC_FUNC(sub_826A2E30)
{
    const uint32_t matrix = ctx.r3.u32, from = uint32_t(ctx.lr);
    __imp__sub_826A2E30(ctx, base);
    const float k = Stretch();
    if (from < 0x8269E2E0 || from >= 0x8269EE60 || std::abs(k - 1.0f) < 0.002f)
        return;
    if (k > 1.0f)
        Scale(base, matrix, 1.0f / k);
    else
        Scale(base, matrix + 20, k);
    static std::once_flag logged;
    std::call_once(logged, [&] { LOG_PATCH(INFO, "Widescreen: the camera shows %.2f times the title's %s", k > 1 ? k : 1 / k, k > 1 ? "width" : "height"); });
}
