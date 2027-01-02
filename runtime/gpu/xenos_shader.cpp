// XenosRecomp's headers expect its precompiled header (be<>, fmt, Windows/DXC headers).
#include <pch.h>
#include <shader_recompiler.h>

#include "xenos_shader.h"
#include "xenos_shader_common.h"

#include <regex>

namespace
{
    // A shader that shades the scene by a shadow map: it reads the scene's depth at the pixel (s0), puts the
    // place in the shadow map's space with four constants, and compares nine texels round it. Given a ray to
    // the light for each texel (xenosShadowTap) it draws a traced shadow with its own blur, colour and fade.
    //     r1.x = tfetch2D(s0...).x;  r1.x = r1.y * r1.x + -C(2).y;            1 / the pixel's view depth
    //     r1.xyzw = r4.xxxx * C(14).xywz + C(15).xywz;                         rows x, y, z, 1 = C(12) .. C(15)
    void TraceShadowMap(XenosShader::Translation& out)
    {
        std::string& hlsl = out.hlsl;
        const size_t main_at = hlsl.rfind("main(");
        if (main_at == std::string::npos || hlsl.find("rcp(C(2).z)", main_at) == std::string::npos)
            return;
        std::string map; // the sampler read nine times
        for (uint32_t n = 1; n < 4 && map.empty(); ++n)
        {
            const std::string fetch = " = tfetch2D(s" + std::to_string(n) + "_";
            size_t count = 0;
            for (size_t at = main_at; (at = hlsl.find(fetch, at)) != std::string::npos; ++at)
                ++count;
            if (count == 9)
                map = fetch;
        }
        std::smatch rows;
        const std::string body = hlsl.substr(main_at);
        if (map.empty() || !std::regex_search(body, rows, std::regex(R"(r\d+\.xxxx \* C\((\d+)\)\.\w{4} \+ C\((\d+)\))")))
            return;
        const int z = std::stoi(rows[1]);
        const size_t depth = hlsl.find(" = tfetch2D(s0_", main_at);
        if (z < 2 || std::stoi(rows[2]) != z + 1 || depth == std::string::npos)
            return;
        for (size_t at = main_at, n = 0; (at = hlsl.find(map, at)) != std::string::npos; ++at, ++n)
        {
            const size_t end = hlsl.find(';', at);
            hlsl.insert(end, ")");
            hlsl.insert(at + 3, "xenosShadowTap(" + std::to_string(n) + ", ");
        }
        const size_t line = hlsl.rfind('\n', depth) + 1, end = hlsl.find('\n', depth);
        const auto row = [](int n) { return ", C(" + std::to_string(n) + ")"; };
        hlsl.insert(end + 1, "\txenosShadowBegin(iPos, g_SpecConstants(), " + hlsl.substr(line, depth - line) + ", C(2)" + row(z - 2) +
                                 row(z - 1) + row(z) + row(z + 1) + ");\n");
        out.shadow_map = true;
    }
}

namespace XenosShader
{
    bool Translate(const uint32_t* microcode, uint32_t dwords, bool pixel, uint32_t interpolator_count,
                   uint32_t sv_pos_register, Translation& out, std::string& error, bool corners_apart)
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
        out.pulls_vertices = recompiler.pullsVertices = !pixel && !corners_apart && microcodeComputesFetchIndex(microcode, dwords);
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
        // Before every end: the colour as the target takes it (xenosTargetColour)
        static const char kAlphaTest[] = "clip(xenosAlphaTest(oC0.w));\n";
        for (size_t at = 0; pixel && (at = out.hlsl.find(kAlphaTest, at)) != std::string::npos;)
        {
            at = out.hlsl.find('}', at);
            if (at == std::string::npos)
            {
                error = "the alpha test has no end";
                return false;
            }
            static const char kTarget[] = "\n\toC0 = xenosTargetColour(oC0);\n";
            out.hlsl.insert(at + 1, kTarget);
        }
        if (pixel)
            TraceShadowMap(out);
        return true;
    }
}
