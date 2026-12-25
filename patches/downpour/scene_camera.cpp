// The scene's camera, for what works on the finished scene: upscalers, frame generation, ray tracing.
//
// sub_82840778 (r3 the scene renderer) draws a frame's 3D scene, on the render thread. Its views are an
// array at +72, their number at +76 (lwz r11,76(r27) / lwz r10,72(r27), 4176 bytes each). The picture's own
// scene comes from sub_828427F0; the other callers draw into textures. A view has, from its constructor
// sub_82823208 and the function that gives it to the shaders, sub_829C85C8:
//     addi r29,r31,160 ... memcpy 64           the projection
//     addi r5,r31,784 / addi r4,r31,448        the matrix of shader registers c0-c3, and the camera's place in the world
//     lfs f13,576(r3) / lfs f12,580(r3) / lfs f11,584(r3)    c5: what is added to a world position first
// The matrices are for row vectors (the translation is the last row).
//
// The projection puts the near plane at 0 and the far end at 1; the viewport turns that round (its z
// scale is -1, its offset 1), so the depth buffer has 1 at the near plane.
//
// The title's world is in centimetres (the player, 230 units away in the depth buffer, measures 77 units
// from head to belt); the port's camera and lights are in metres, as the ray tracing's distances are.
#include "guest_memory.h"
#include "kernel_video.h"

#include <ppc_recomp_shared.h>

#include <algorithm>
#include <bit>

extern "C" void __imp__sub_82840778(PPCContext& ctx, uint8_t* base);

namespace
{
    constexpr float kMetres = 0.01f; // a world unit

    void NoteSceneCamera(uint8_t* base, uint32_t view)
    {
        const auto load = [base](uint32_t at) { return std::bit_cast<float>(PPC_LOAD_U32(at)); };
        const auto read = [&](uint32_t matrix, float (&out)[16]) { // transposed: for column vectors
            for (uint32_t row = 0; row < 4; ++row)
                for (uint32_t column = 0; column < 4; ++column)
                    out[column * 4 + row] = load(matrix + (row * 4 + column) * 4);
        };
        Video::SceneCamera camera;
        read(view + 160, camera.view_to_clip);
        if (camera.view_to_clip[14] == 0.0f) // no perspective: not a camera in the world
            return;
        read(view + 448, camera.world_to_clip);
        const float move[3] = {load(view + 576), load(view + 580), load(view + 584)};
        for (int row = 0; row < 4; ++row)
            for (int axis = 0; axis < 3; ++axis)
                camera.world_to_clip[row * 4 + 3] += camera.world_to_clip[row * 4 + axis] * move[axis];
        for (int axis = 0; axis < 3; ++axis)
            camera.eye[axis] = load(view + 784 + axis * 4) * kMetres;
        for (int row = 0; row < 4; ++row)
        {
            camera.world_to_clip[row * 4 + 3] *= kMetres;
            camera.view_to_clip[row * 4 + 3] *= kMetres;
        }
        Video::SetSceneCamera(Video::SwapsIssued() + 1, camera);
        // Every material's pixel shader ends in oC0.xyz = r0.xyz * c0.x, and c0.x is 8 while the scene is drawn.
        Video::SetSceneLightScale(8.0f);
    }

    // The scene (the renderer's first word) keeps its lights in a sparse array at +16292, 64 bytes each: the
    // light at +0, at +4 the light environment it was made for (the engine's stand-ins for one character or
    // object: 87 of 100 beside the crashed bus), a sphere at +16, the colour at +32. A light has its kind in
    // the byte at +348 (seen: 0 sky, 1 spherical harmonics, 2 directional, 4 point, 6 spot), its axis in the
    // third column of the world-to-light matrix at +64, its place at +176. sub_82481A30 (does a spot light reach a sphere):
    //     lfs f11,784(r3) (the radius) / lfs f11,88(r3) / lfs f1,104(r3) / lfs f31,72(r3) (the axis)
    //     lfs f1,3140(r3) ... fmuls f12,f13,f1 / fmuls f1,f12,f1 / fcmpu cr6,f11,f1 (the outer cone's cosine)
    //
    // Which objects a light may touch are the bits at light + 224: sub_8281E968, its constructor, copies them from the
    // light component (lwz r7,296(r30) / stw r7,224(r31)), and sub_8281F868 (does this light affect this object)
    // compares the copies of both:
    //     lwz r11,52(r9) (the object's) / lwz r10,8(r27) (the light's) / and r9,r11,r10 / clrlwi r8,r9,1 (all but the
    //     first bit, "set") / cmplwi cr6,r8,0 / beq cr6,0x8281fae8 (no)
    // The engine's bits after the first are the level's shell, static and dynamic objects. Cutscene lights have
    // 98000000 or 80000080 (characters only), the crashed bus's sun B80C0000. Objects with channels of their own
    // (gameplay, cinematic) are not told apart.
    constexpr uint32_t kChannelsScenery = 0x60000000, kChannelsDynamic = 0x10000000;
    void NoteSceneLights(uint8_t* base, uint32_t scene)
    {
        const auto load = [base](uint32_t at) { return std::bit_cast<float>(PPC_LOAD_U32(at)); };
        const uint32_t lights = PPC_LOAD_U32(scene + 16292), count = PPC_LOAD_U32(scene + 16296);
        const uint64_t frame = Video::SwapsIssued() + 1;
        if (lights == 0 || count > 4096)
            return;
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t entry = lights + 64 * i, light = PPC_LOAD_U32(entry);
            const bool used = (PPC_LOAD_U32(PPC_LOAD_U32(scene + 16320) != 0 ? PPC_LOAD_U32(scene + 16320) + i / 32 * 4 : scene + 16304 + i / 32 * 4) >> (i % 32) & 1) != 0;
            if (!used || light == 0 || PPC_LOAD_U32(entry + 4) != 0)
                continue;
            const uint32_t channels = PPC_LOAD_U32(light + 224);
            Video::SceneLight out;
            out.scenery = (channels & kChannelsScenery) != 0;
            out.characters = (channels & kChannelsDynamic) != 0;
            if (!out.scenery && !out.characters)
                continue;
            for (uint32_t axis = 0; axis < 3; ++axis)
            {
                out.colour[axis] = load(entry + 32 + 4 * axis);
                out.position[axis] = load(light + 176 + 4 * axis) * kMetres;
                out.direction[axis] = load(light + 72 + 16 * axis);
            }
            if (std::max({out.colour[0], out.colour[1], out.colour[2]}) < 0.001f)
                continue;
            switch (PPC_LOAD_U8(light + 348))
            {
            case 2: case 3:
                out.type = Video::SceneLight::Type::Directional;
                break;
            case 4: case 5: case 6: case 7:
                out.type = PPC_LOAD_U8(light + 348) < 6 ? Video::SceneLight::Type::Point : Video::SceneLight::Type::Spot;
                if (!(load(light + 784) > 0))
                    continue;
                out.inv_radius = 1.0f / (load(light + 784) * kMetres);
                out.falloff = load(light + 792);
                out.cone[0] = load(light + 3136), out.cone[1] = load(light + 3140);
                break;
            default:
                continue;
            }
            Video::AddSceneLight(frame, out);
        }
    }
}

PPC_FUNC(sub_82840778)
{
    const uint32_t from = uint32_t(ctx.lr), renderer = ctx.r3.u32;
    if (from >= 0x828427F0 && from < 0x82842C00 && int32_t(PPC_LOAD_U32(renderer + 76)) > 0)
    {
        NoteSceneCamera(base, PPC_LOAD_U32(renderer + 72));
        if (Video::SceneLightsWanted())
            NoteSceneLights(base, PPC_LOAD_U32(renderer));
    }
    __imp__sub_82840778(ctx, base);
}
