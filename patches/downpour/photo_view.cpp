// Photo Mode's free camera (photo_mode.h).
//
// sub_8269E2E0 sets up the player's view (widescreen.cpp). It asks for the camera's place and angles, then for
// its field of view, and builds the view, its culling planes and the listener's place from those:
//     8269E4A8 mr r5,r29 / lwz r3,64(r28) (the player's controller) / mr r4,r23 / bl 0x825cc808
//     8269E4B8 lwz r3,64(r28) / bl 0x826a2f00 / lwz r11,64(r28) / fmr f31,f1
// r23 is the place (three floats; later lfs f9,0(r23) / lfs f6,4(r23) / lfs f8,8(r23), negated: the view's
// translation), r29 the angles (three integers, 65536 to a turn: pitch, yaw, roll), f1 the horizontal field of
// view in degrees. The free camera answers those two calls in the controller's stead.
//
// The title's world has +Z up, yaw from +X towards +Y, and a unit is a centimetre (scene_camera.cpp); Photo
// Mode's has +Y up and yaw from +Z towards +X: x, y, z here are its z, x, y. Roll turns the other way.
//
// The frozen world: with the clocks stopped a frame still lasts 0.0005 s for sub_8260B890, the world's tick:
//     8260BC50 lfs f0,2808(r15) (0.0005) / fcmpu cr6,f31,f0 / blt cr6,0x8260bc68 / ... / fmr f31,f0
//     8260BC6C stfs f31,928(r29) / mr r3,r23 / bl 0x8260a848 / cmplwi cr6,r3,0 / bne cr6,0x8260bc8c
// sub_8260A848(world) is asked there and elsewhere whether the game is paused, and a paused world skips its
// actors. In Photo Mode it says so.
#include "photo_mode.h"

#include <ppc_recomp_shared.h>

#include <algorithm>
#include <bit>
#include <cmath>

extern "C" void __imp__sub_825CC808(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__sub_8260A848(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__sub_826A2F00(PPCContext& ctx, uint8_t* base);

namespace
{
    constexpr float kTurn = 65536.0f / 360.0f;
    constexpr float kWorldScale = 1.27f; // units to Photo Mode's inch, halved: 2 m a second and up to 38 m away suit the title's rooms
    float g_fov_scale = 0.0f; // the free camera has this view (the game thread sets and reads it)

    bool FromPlayerView(uint32_t lr) { return lr >= 0x8269E2E0 && lr < 0x8269EE60; }
}

PPC_FUNC(sub_8260A848)
{
    __imp__sub_8260A848(ctx, base);
    if (Port::Photo::Active())
        ctx.r3.u64 = 1;
}

PPC_FUNC(sub_825CC808)
{
    const uint32_t from = uint32_t(ctx.lr), place = ctx.r4.u32, angles = ctx.r5.u32;
    __imp__sub_825CC808(ctx, base);
    if (!FromPlayerView(from))
        return;
    const auto load = [base](uint32_t at) { return std::bit_cast<float>(PPC_LOAD_U32(at)); };
    const auto degrees = [base](uint32_t at) { return float(int16_t(PPC_LOAD_U32(at))) / kTurn; }; // whole turns dropped
    Port::Photo::SetWorldScale(kWorldScale);
    float eye[3] = {load(place + 4), load(place + 8), load(place)};
    float turned[3] = {degrees(angles + 4), degrees(angles), -degrees(angles + 8)};
    float scale = 1.0f;
    g_fov_scale = 0.0f;
    if (!Port::Photo::ResolveAngles(true, eye, turned, &scale))
        return;
    g_fov_scale = scale;
    PPC_STORE_U32(place, std::bit_cast<uint32_t>(eye[2]));
    PPC_STORE_U32(place + 4, std::bit_cast<uint32_t>(eye[0]));
    PPC_STORE_U32(place + 8, std::bit_cast<uint32_t>(eye[1]));
    PPC_STORE_U32(angles, uint32_t(int32_t(std::lround(turned[1] * kTurn))));
    PPC_STORE_U32(angles + 4, uint32_t(int32_t(std::lround(turned[0] * kTurn))));
    PPC_STORE_U32(angles + 8, uint32_t(int32_t(std::lround(-turned[2] * kTurn))));
}

PPC_FUNC(sub_826A2F00)
{
    const uint32_t from = uint32_t(ctx.lr);
    __imp__sub_826A2F00(ctx, base);
    if (!FromPlayerView(from) || g_fov_scale <= 0.0f)
        return;
    constexpr double kHalf = 3.14159265358979 / 360.0; // degrees, halved, in radians
    ctx.f1.f64 = float(std::clamp(std::atan(std::tan(ctx.f1.f64 * kHalf) * g_fov_scale) / kHalf, 5.0, 160.0));
}
