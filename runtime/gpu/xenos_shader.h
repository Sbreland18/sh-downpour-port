#pragma once
// Translation of Xenos shader microcode to HLSL with the XenosRecomp fork
// (tools/XenosRecomp, branch condemned). The command processor only sees microcode, so the
// shader goes through XenosRecomp's synthesised-container path, which gives every shader the
// generic interface described in xenos_shader_common.h. API-neutral: compiling the HLSL is
// the RHI backend's job.

#include <microcode_container.h>

#include <cstdint>
#include <string>
#include <vector>

namespace XenosShader
{
    struct Translation
    {
        std::string hlsl;
        std::vector<MicrocodeVertexFetch> vertex_fetches; // vertex shaders: TEXCOORDn inputs
        std::vector<uint32_t> texture_fetches;            // texture fetch constants read (sampler sN = constant N)
        bool reads_index = false;                         // vertex shaders: r0 comes from the vertex index (g_VertexIndexing)
        bool pulls_vertices = false;                      // vertex shaders: vertex data read by index from textures (g_VertexPull)
        bool samples_cube = false;                        // pixel shaders: samples a cube map (tfetchCube)
        bool shadow_map = false;                          // pixel shaders: shades the scene by a shadow map (xenosShadowTap)
        bool second_colour = false;                       // pixel shaders: writes colour target 1 (oC1)
    };

    // interpolator_count: pixel shaders only (registers r0..r[n-1] receive TEXCOORD0..n-1).
    // sv_pos_register: pixel shader register that receives the pixel position, 0xFF for none.
    // corners_apart: vertex shaders that compute their fetch indices read inputs all the same, because
    // the caller has written out for each vertex what the shader would have fetched.
    bool Translate(const uint32_t* microcode, uint32_t dwords, bool pixel, uint32_t interpolator_count,
                   uint32_t sv_pos_register, Translation& out, std::string& error, bool corners_apart = false);
}
