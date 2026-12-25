// The scene's camera, for what works on the finished scene: upscalers, frame generation, ray tracing.
//
// sub_82840778 (r3 the scene renderer) draws a frame's 3D scene, on the render thread. Its views are an
// array at +72, their number at +76 (lwz r11,76(r27) / lwz r10,72(r27), 4176 bytes each). The picture's own
// scene comes from sub_828427F0; the other callers draw into textures. A view has, from its constructor
// sub_82823208 and the function that gives it to the shaders, sub_829C85C8:
//     addi r29,r31,160 ... memcpy 64           the projection
//     addi r5,r31,784 / addi r4,r31,448        the matrix of shader registers c0-c3, and the camera's place
//     lfs f13,576(r3) / lfs f12,580(r3) / lfs f11,584(r3)    c5: what is added to a world position first
// The matrices are for row vectors (the translation is the last row).
//
// The projection puts the near plane at 0 and the far end at 1; the viewport turns that round (its z
// scale is -1, its offset 1), so the depth buffer has 1 at the near plane.
#include "guest_memory.h"
#include "kernel_video.h"

#include <ppc_recomp_shared.h>

#include <bit>

extern "C" void __imp__sub_82840778(PPCContext& ctx, uint8_t* base);

namespace
{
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
            camera.eye[axis] = load(view + 784 + axis * 4) - move[axis];
        Video::SetSceneCamera(Video::SwapsIssued() + 1, camera);
    }
}

PPC_FUNC(sub_82840778)
{
    const uint32_t from = uint32_t(ctx.lr), renderer = ctx.r3.u32;
    if (from >= 0x828427F0 && from < 0x82842C00 && int32_t(PPC_LOAD_U32(renderer + 76)) > 0)
        NoteSceneCamera(base, PPC_LOAD_U32(renderer + 72));
    __imp__sub_82840778(ctx, base);
}
