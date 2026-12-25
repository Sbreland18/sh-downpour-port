// XenosRecomp's headers expect its precompiled header (be<>, fmt, Windows/DXC headers).
#include <pch.h>
#include <shader_recompiler.h>

#include "xenos_shader.h"
#include "xenos_shader_common.h"

namespace XenosShader
{
    bool Translate(const uint32_t* microcode, uint32_t dwords, bool pixel, uint32_t interpolator_count,
                   uint32_t sv_pos_register, Translation& out, std::string& error)
    {
        out = {};
        std::vector<uint8_t> container;
        if (!buildMicrocodeShaderContainer(microcode, dwords, pixel, interpolator_count, sv_pos_register, container))
        {
            error = "microcode could not be wrapped in a container (control flow, or more than 32 vertex fetches)";
            return false;
        }
        if (!pixel && !findMicrocodeVertexFetches(microcode, dwords, out.vertex_fetches))
        {
            error = "vertex fetches could not be listed";
            return false;
        }
        if (!findMicrocodeTextureFetches(microcode, dwords, out.texture_fetches))
        {
            error = "texture fetches could not be listed";
            return false;
        }
        ShaderRecompiler recompiler;
        recompiler.pixelShaderConstantCount = 256;
        // A shader that computes its fetch indices reads the vertex data itself; one without
        // fetches can only work from the index (generated geometry, tessellated patches).
        out.pulls_vertices = recompiler.pullsVertices = !pixel && microcodeComputesFetchIndex(microcode, dwords);
        out.reads_index = recompiler.readsVertexIndex = !pixel && (out.pulls_vertices || out.vertex_fetches.empty());
        // Vertex shaders have no derivatives: they sample level 0 (XENOS_VERTEX_STAGE).
        const std::string common = pixel ? std::string(kXenosShaderCommon) : "#define XENOS_VERTEX_STAGE\n" + std::string(kXenosShaderCommon);
        recompiler.recompile(container.data(), common);
        out.hlsl = std::move(recompiler.out);
        out.second_colour = pixel && out.hlsl.find("oC1 : SV_Target1") != std::string::npos;
        // Pixel shaders that sample a cube map record their position and the draw's
        // SPEC_CONSTANT_* bits for tfetchCube's ray-traced reflections (xenos_shader_common.h).
        if (pixel && out.hlsl.find("tfetchCube(s") != std::string::npos)
        {
            static const char kCubeData[] = "\tCubeMapData cubeMapData = (CubeMapData)0;\n";
            const size_t at = out.hlsl.find(kCubeData);
            if (at == std::string::npos)
            {
                error = "a cube map is sampled but there is no CubeMapData";
                return false;
            }
            out.hlsl.insert(at + sizeof(kCubeData) - 1, "\txenosRayBegin(iPos, g_SpecConstants());\n");
            out.samples_cube = true;
        }
        return true;
    }
}
