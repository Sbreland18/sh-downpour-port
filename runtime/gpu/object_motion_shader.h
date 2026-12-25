#pragma once
// Per-object motion vectors (docs/phase4-modern.md "Per-object motion vectors"): variants of the
// translated scene shaders that also give each pixel's motion. Host-side processing of
// XenosRecomp's HLSL (CLAUDE.md §8); nothing in /recomp/ or the translation itself changes.
//
// Vertex shader: the translated main runs once. The clip position it gave, before the viewport /
// jitter epilogue, is taken to the previous frame's clip space with one matrix per draw (this title
// places every object with one matrix, CommandProcessor::NoteObjectDraw). Both clip positions, after
// the epilogue, go to two extra interpolants (TEXCOORD16, TEXCOORD17). Both carry the same jitter
// (this frame's NDC offset), so it cancels in their difference.
// Pixel shader: the translated main runs unchanged (alpha test included) and the wrapper also
// writes SV_Target1 = (previous - current position in pixels, +y down; 1 = has object motion;
// arms), or (0, 0, 0, arms) where the draw was not found in the previous frame (the camera motion
// is used there). arms: 1 where the draw's near plane (clip w - z) is not the scene camera's
// (g_MotionParams.w), element_masks.h.

#include <cstdint>
#include <string>

namespace ObjectMotionShader
{
    // The variants' constants (b3 space4, Rhi::ConstantBlock::Previous).
    struct Block
    {
        float params[4]; // x: 1 if to_previous is the draw's, yz: viewport size (pixels), w: near plane
        float to_previous[16]; // row-major, column vectors
    };

    // False with a reason if the HLSL is not in the shape the variant relies on (then the draw
    // keeps the original shader and gets the camera's motion).
    bool MakeVariant(const std::string& hlsl, bool pixel, std::string& out, std::string& error);

    // Geometry capture variant of a translated vertex shader (scene_capture.h): the shader runs
    // unchanged, then its position (after the viewport epilogue, which the capture draw sets
    // to the identity, so the guest's clip position) is multiplied by g_ClipToWorld (b3
    // space4, four float4 rows: clip to world relative to the eye, homogeneous) and divided by
    // w. SV_Position then holds the vertex's eye-relative world position (w = 1), which stream
    // output captures.
    // uv: the interpolator whose .xy (uv_zw: .zw) goes to TEXCOORD0, which is captured too.
    bool MakeCaptureVariant(const std::string& hlsl, uint32_t uv, bool uv_zw, std::string& out, std::string& error);
}
