// Part of script_test.cpp: what the original tells the graphics card while it works out fine ripples of water (828F67C0). A saved state has no card, so that these
// calls are only written down while `g_told` is set. Otherwise the original's own functions run.

struct ToldCard
{
    struct Drawing
    {
        std::vector<std::pair<uint32_t, std::vector<uint32_t>>> values;  // where in the shader's constants, and what
        std::vector<std::pair<uint32_t, uint32_t>> pictures;             // which sampler, and the picture
        std::array<float, 8> rectangle{};
        uint32_t into = 0;                                               // the surface that is resolved after it
    };
    std::vector<Drawing> drawings;
    Drawing next;
};
static ToldCard* g_told = nullptr;

#define TOLD_INSTEAD(address, ...)                                     \
    extern "C" void __imp__sub_##address(PPCContext& ctx, uint8_t* base); \
    PPC_FUNC(sub_##address)                                            \
    {                                                                  \
        if (!g_told)                                                   \
            return __imp__sub_##address(ctx, base);                    \
        __VA_ARGS__;                                                   \
    }

TOLD_INSTEAD(829C84A8, std::vector<uint32_t> all; for (uint32_t i = 0; i < ctx.r4.u32 / 4; i++) all.push_back(GuestMemory::Read32(ctx.r5.u32 + 4 * i)); g_told->next.values.emplace_back(ctx.r3.u32 & 0xFFFF, std::move(all))) // a shader's value
TOLD_INSTEAD(829C7F40, g_told->next.pictures.emplace_back(ctx.r3.u32 & 0xFFFF, ctx.r5.u32)) // a picture to look at
TOLD_INSTEAD(82837118, // draws a rectangle
    g_told->next.rectangle = { float(ctx.f1.f64), float(ctx.f2.f64), float(ctx.f3.f64), float(ctx.f4.f64), float(ctx.f5.f64), float(ctx.f6.f64), float(ctx.f7.f64), float(ctx.f8.f64) };
    g_told->drawings.push_back(std::exchange(g_told->next, {})))
TOLD_INSTEAD(829CCE98, if (!g_told->drawings.empty()) g_told->drawings.back().into = ctx.r3.u32) // a surface becomes a picture
TOLD_INSTEAD(829C8C88, (void)ctx)  // where to draw
TOLD_INSTEAD(829C7CB0, (void)ctx)  // the part of it
TOLD_INSTEAD(829CFB48, (void)ctx)  // how colors mix
TOLD_INSTEAD(829C8758, (void)ctx)  // which sides are seen
TOLD_INSTEAD(829C8A68, (void)ctx)  // depth
TOLD_INSTEAD(82484338, (void)ctx)  // the shaders
TOLD_INSTEAD(82D263F8, (void)ctx)  // clears
TOLD_INSTEAD(829CA038, (void)ctx)  // clears what is drawn into
TOLD_INSTEAD(829C85C8, (void)ctx)  // where the eye is
TOLD_INSTEAD(829C8388, (void)ctx)  // a corner shader's constants
TOLD_INSTEAD(829C8F08, (void)ctx)  // which colors are written
TOLD_INSTEAD(829C9F28, g_told->drawings.push_back(std::exchange(g_told->next, {}))) // draws corners that are given with the call
TOLD_INSTEAD(823D3200, (void)ctx)  // lets go of a surface
TOLD_INSTEAD(823D2BF8, GuestMemory::Write32(ctx.r3.u32, ctx.r4.u32)) // holds on to a picture
TOLD_INSTEAD(823A5A78, (void)ctx)  // lets go of something
#undef TOLD_INSTEAD
