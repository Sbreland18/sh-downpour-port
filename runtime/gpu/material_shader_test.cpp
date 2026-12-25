// MaterialShader::Read on hand-written shaders in the translator's shape.
#include "material_shader.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{
    int g_failed = 0;
    void Check(bool ok, const char* what)
    {
        if (!ok)
            g_failed++, std::printf("FAILED: %s\n", what);
    }
}

int main()
{
    uint32_t constants[1024] = {};
    const auto set = [&](int index, int component, float v) { std::memcpy(&constants[4 * index + component], &v, 4); };
    set(255, 0, 0.0f), set(255, 1, -0.25f), set(255, 2, 2.0f), set(255, 3, -1.0f);

    // Holes from the colour texture's alpha, read at TEXCOORD1; a light map at TEXCOORD0.
    const MaterialShader leaf = MaterialShader::Read("void main(\n\tin float4 iTexCoord0 : TEXCOORD0)\n{\n"
                                                     "\tfloat4 r0 = iTexCoord0;\n\tfloat4 r1 = iTexCoord1;\n\tfloat4 r2 = 0.0;\n"
                                                     "\tr3.xyzw = tfetch2D(s2_Texture2DDescriptorIndex, s2_SamplerDescriptorIndex, r1.xy, float2(0, 0)).xyzw;\n"
                                                     "\tps = C(255).y + r3.w;\n\tr0.z = ps;\n\tclip(any(C(255).x > r0.z) ? -1 : 1);\n"
                                                     "\tr4.xyz = tfetch2D(s0_Texture2DDescriptorIndex, s0_SamplerDescriptorIndex, r0.xy, float2(0, 0)).xyz;\n}\n");
    Check(leaf.uv == 1 && !leaf.uv_zw, "leaf: coordinates");
    Check(leaf.mask_sampler == 2 && leaf.mask_channel == 3, "leaf: hole texture");
    Check(std::abs(leaf.MaskReference(constants) - 0.25f) < 1e-6f, "leaf: reference");
    Check(leaf.colours.size() == 1 && leaf.colours[0].sampler == 2, "leaf: colour");

    // A normal map first, then the colour; a tiled detail texture; no holes.
    const MaterialShader wall = MaterialShader::Read("void main()\n{\n\tfloat4 r0 = iTexCoord0;\n"
                                                     "\tr1.xyz = tfetch2D(s0_Texture2DDescriptorIndex, s0_SamplerDescriptorIndex, r0.zw, float2(0, 0)).xyz;\n"
                                                     "\tr1.xyz = r1.xyz * C(255).zzz + C(255).www;\n"
                                                     "\tr2.xy = r0.zw * C(3).xx;\n"
                                                     "\tr3.xyz = tfetch2D(s1_Texture2DDescriptorIndex, s1_SamplerDescriptorIndex, r2.xy, float2(0, 0)).xyz;\n"
                                                     "\tr4.xyz = tfetch2D(s3_Texture2DDescriptorIndex, s3_SamplerDescriptorIndex, r0.zw, float2(0, 0)).zxy;\n}\n");
    Check(wall.uv == 0 && wall.uv_zw, "wall: coordinates");
    Check(wall.mask_sampler < 0, "wall: no holes");
    Check(wall.colours.size() == 3, "wall: textures");
    if (wall.colours.size() == 3)
    {
        Check(wall.colours[0].sampler == 0 && wall.colours[0].IsNormalMap(constants), "wall: normal map");
        Check(wall.colours[1].sampler == 3 && !wall.colours[1].IsNormalMap(constants), "wall: colour");
        Check(wall.colours[2].sampler == 1 && wall.colours[2].scaled, "wall: detail last");
    }

    // Coordinates moved by a height map and the view; a light map (the last two textures) after them.
    const MaterialShader road = MaterialShader::Read("void main()\n{\n\tfloat4 r0 = iTexCoord0;\n\tfloat4 r1 = iTexCoord1;\n\tfloat4 r2 = iTexCoord2;\n"
                                                     "\tr4.xy = r0.xy * C(3).ww;\n"
                                                     "\tr0.x = tfetch2D(s0_Texture2DDescriptorIndex, s0_SamplerDescriptorIndex, r4.xy, float2(0, 0)).x;\n"
                                                     "\tr4.zw = r2.xy * r0.xx;\n\tr1.zw = r4.xw + r4.zy;\n"
                                                     "\tr5.xyz = tfetch2D(s1_Texture2DDescriptorIndex, s1_SamplerDescriptorIndex, r1.zw, float2(0, 0)).xyz;\n"
                                                     "\tr6.xyz = r5.xyz * C(4).zzz + -r5.xyz;\n"
                                                     "\tr7.xyz = tfetch2D(s2_Texture2DDescriptorIndex, s2_SamplerDescriptorIndex, r1.xy, float2(0, 0)).xyz;\n"
                                                     "\tr8.xyz = tfetch2D(s3_Texture2DDescriptorIndex, s3_SamplerDescriptorIndex, r1.xy, float2(0, 0)).xyz;\n}\n");
    Check(road.uv == 0 && !road.uv_zw, "road: coordinates");
    Check(road.colours.size() == 1 && road.colours[0].sampler == 1 && !road.colours[0].IsNormalMap(constants), "road: colour");

    // Hair: its texture is a grey the shader tints, one channel at a time, by way of the scalar unit.
    const MaterialShader hair = MaterialShader::Read("void main()\n{\n\tfloat4 r0 = iTexCoord0;\n"
                                                     "\tr4.xyzw = tfetch2D(s2_Texture2DDescriptorIndex, s2_SamplerDescriptorIndex, r0.xy, float2(0, 0)).yzxw;\n"
                                                     "\tps = max(r4.z, r4.z);\n\tr0.y = ps;\n\tps = C(6).x * r0.y;\n\tr0.y = ps;\n"
                                                     "\tps = C(6).y * r4.x;\n\tr3.w = ps;\n\tps = C(6).z * r4.y;\n\tr2.z = ps;\n}\n");
    set(6, 0, 0.1f), set(6, 1, 0.08f), set(6, 2, 0.05f);
    float tint[3] = {};
    Check(hair.colours.size() == 1 && hair.colours[0].sampler == 2, "hair: colour");
    if (hair.colours.size() == 1)
        hair.colours[0].Tint(constants, tint);
    Check(std::abs(tint[0] - 0.1f) < 1e-6f && std::abs(tint[1] - 0.08f) < 1e-6f && std::abs(tint[2] - 0.05f) < 1e-6f, "hair: tint");

    // A kill on something other than a texture is no hole; nor a texture read at the screen's place.
    const MaterialShader fade = MaterialShader::Read("void main()\n{\n\tfloat4 r0 = iTexCoord0;\n\tfloat4 r1 = 0.0;\n"
                                                     "\tr2.x = dot(r0.xy, r0.xy);\n\tclip(any(C(255).x > r2.x) ? -1 : 1);\n"
                                                     "\tr3.x = tfetch2D(s0_Texture2DDescriptorIndex, s0_SamplerDescriptorIndex, r1.xy, float2(0, 0)).w;\n"
                                                     "\tclip(any(C(255).x > r3.x) ? -1 : 1);\n}\n");
    Check(fade.mask_sampler < 0 && fade.colours.empty() && fade.uv < 0, "fade: nothing");

    std::printf(g_failed == 0 ? "material_shader: all passed\n" : "material_shader: %d failed\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}
