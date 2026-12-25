#pragma once
// HLSL prepended to every shader XenosRecomp translates for the runtime (its "shader common
// header"). It matches the generic interface of XenosRecomp's microcode containers
// (tools/XenosRecomp/XenosRecomp/microcode_container.h) and the root signature the RHI
// backend builds for them (docs/phase2-render.md):
//   b0 space4  VertexShaderConstants  float4 C[256], the vertex half of the ALU constants
//   b1 space4  PixelShaderConstants   float4 C[256], the pixel half
//   b2 space4  SharedConstants        texture/sampler descriptor indices for s0-s15 (c0-c15),
//                                     then the values below (c16-c19)
//   t0 space0-2, s0 space3            bindless 2D / 3D / cube textures and samplers
//   t0-t2 space5, b5 space4            ray-traced reflections (Rhi::RasterRayBindings), in pixel
//                                     shaders compiled for shader model 6.5 only
// Compiled for Vulkan (SPIR-V, runtime/gpu/vulkan/, docs/phase6-vulkan.md), XenosRecomp's
// output takes its __spirv__ branch: the three constant blocks are read through their buffer
// addresses (g_PushConstants, below), the rest is as above (DXC: register(xN, spaceM) -> set M,
// binding N).

constexpr char kXenosShaderCommon[] = R"HLSL(
#define SPEC_CONSTANT_R11G11B10_NORMAL (1 << 0)
#define SPEC_CONSTANT_ALPHA_TEST       (1 << 1)
#define SPEC_CONSTANT_RT_REFLECTIONS   (1 << 2)

#define FLT_MIN asfloat(0xff7fffff)
#define FLT_MAX asfloat(0x7f7fffff)

// c16-c27 of SharedConstants.
//   g_SpecConstantsValue  SPEC_CONSTANT_* bits for this draw
//   g_NdcScale/Offset     Xenos viewport transform folded into clip space (xyz)
//   g_VteFlags            PA_CL_VTE_CNTL formats: 1 = xy not divided by w, 2 = z not divided
//                         by w, 4 = w holds 1/w
//   g_LoopConstants       c20-c27: the 32 loop constants (SHADER_CONSTANT_LOOP_00-31, count in
//                         bits 0-7), for loops whose count the shader does not define itself
//                         (xenosLoopCount, emitted by XenosRecomp)
#define DEFINE_SHARED_CONSTANTS() \
    uint g_Booleans : packoffset(c16.x); \
    uint g_SwappedTexcoords : packoffset(c16.y); \
    float2 g_HalfPixelOffset : packoffset(c16.z); \
    float g_AlphaThreshold : packoffset(c17.x); \
    uint g_SpecConstantsValue : packoffset(c17.y); \
    uint g_VteFlags : packoffset(c17.z); \
    uint g_AlphaFunc : packoffset(c17.w); \
    float4 g_NdcScale : packoffset(c18); \
    float4 g_NdcOffset : packoffset(c19); \
    uint4 g_LoopConstants[8] : packoffset(c20);

#ifdef __spirv__
// The constant blocks' buffer addresses, pushed for each draw (XenosRecomp's SPIR-V branch reads
// C[] and the s0-s15 indices through them); the c16-c19 values at DEFINE_SHARED_CONSTANTS's
// offsets.
struct PushConstants
{
    uint64_t VertexShaderConstants;
    uint64_t PixelShaderConstants;
    uint64_t SharedConstants;
};
[[vk::push_constant]] ConstantBuffer<PushConstants> g_PushConstants;
#define g_Booleans vk::RawBufferLoad<uint>(g_PushConstants.SharedConstants + 256)
#define g_SwappedTexcoords vk::RawBufferLoad<uint>(g_PushConstants.SharedConstants + 260)
#define g_HalfPixelOffset vk::RawBufferLoad<float2>(g_PushConstants.SharedConstants + 264)
#define g_AlphaThreshold vk::RawBufferLoad<float>(g_PushConstants.SharedConstants + 272)
#define g_SpecConstantsValue vk::RawBufferLoad<uint>(g_PushConstants.SharedConstants + 276)
#define g_VteFlags vk::RawBufferLoad<uint>(g_PushConstants.SharedConstants + 280)
#define g_AlphaFunc vk::RawBufferLoad<uint>(g_PushConstants.SharedConstants + 284)
#define g_NdcScale vk::RawBufferLoad<float4>(g_PushConstants.SharedConstants + 288, 16)
#define g_NdcOffset vk::RawBufferLoad<float4>(g_PushConstants.SharedConstants + 304, 16)
#define g_LoopConstant(i) vk::RawBufferLoad<uint>(g_PushConstants.SharedConstants + 320 + 4 * (i))
#else
#define g_LoopConstant(i) g_LoopConstants[(i) / 4][(i) % 4]
#endif
// Loop constant (Xenia's ucode.h / shader translators): count bits 0-7, aL's start value bits
// 8-15, its step (signed) bits 16-23.
#define xenosLoopCount(i) int(g_LoopConstant(i) & 0xFF)
#define xenosLoopStart(i) int((g_LoopConstant(i) >> 8) & 0xFF)
#define xenosLoopStep(i) ((int(g_LoopConstant(i) << 8)) >> 24)

#define g_SpecConstants() g_SpecConstantsValue

// Alpha test (SPEC_CONSTANT_ALPHA_TEST): RB_COLORCONTROL alpha_func in g_AlphaFunc (bit 0 passes
// alpha below RB_ALPHA_REF, bit 1 equal to it, bit 2 above it: 5 is NOTEQUAL, 3 LEQUAL) against
// g_AlphaThreshold = RB_ALPHA_REF; XenosRecomp clips the pixel on the returned value.
float xenosAlphaTestValue(float alpha, float ref, uint func)
{
    const bool pass = ((func & 1) != 0 && alpha < ref) || ((func & 2) != 0 && alpha == ref) || ((func & 4) != 0 && alpha > ref);
    return pass ? 1.0 : -1.0;
}
#define xenosAlphaTest(alpha) xenosAlphaTestValue((alpha), g_AlphaThreshold, g_AlphaFunc)

float4 xenosPosition(float4 p, float4 scale, float4 offset, uint flags)
{
    // PA_CL_VTE_CNTL.vtx_w0_fmt (flag 4) set: W is as written; clear: the shader wrote 1/W.
    // vtx_xy_fmt / vtx_z_fmt (flags 1, 2) set: XY / Z were already divided by W (Xenia's
    // kSysFlag_WNotReciprocal / XYDividedByW / ZDividedByW).
    float w = (flags & 4) != 0 ? p.w : rcp(p.w);
    float2 xy = (flags & 1) != 0 ? p.xy * w : p.xy;
    float z = (flags & 2) != 0 ? p.z * w : p.z;
    z = z * scale.z + offset.z * w;
    // Geometry placed on the near or far plane (z == 0 or z == w) a rounding error outside it
    // is snapped onto it rather than clipped away: Sneak King's movie composite, a far-plane
    // quad, came out at z = w * (1 + 6e-8) and was clipped by the host, not by the console.
    const float tolerance = abs(w) * 1e-5;
    if (w > 0.0 && z < 0.0 && z > -tolerance)
        z = 0.0;
    else if (w > 0.0 && z > w && z < w + tolerance)
        z = w;
    return float4(xy * scale.xy + offset.xy * w, z, w);
}

#define XENOS_VS_EPILOGUE(pos) pos = xenosPosition(pos, g_NdcScale, g_NdcOffset, g_VteFlags)

Texture2D<float4> g_Texture2DDescriptorHeap[] : register(t0, space0);
Texture3D<float4> g_Texture3DDescriptorHeap[] : register(t0, space1);
TextureCube<float4> g_TextureCubeDescriptorHeap[] : register(t0, space2);
SamplerState g_SamplerDescriptorHeap[] : register(s0, space3);

uint2 getTexture2DDimensions(Texture2D<float4> texture)
{
    uint2 dimensions;
    texture.GetDimensions(dimensions.x, dimensions.y);
    return dimensions;
}

// Texel coordinates (tex_coord_denorm) to normalised ones.
float2 xenosDenormalize2D(uint resourceDescriptorIndex, float2 texCoord)
{
    return texCoord / float2(getTexture2DDimensions(g_Texture2DDescriptorHeap[resourceDescriptorIndex]));
}

float3 xenosDenormalize3D(uint resourceDescriptorIndex, float3 texCoord)
{
    uint3 dimensions;
    g_Texture3DDescriptorHeap[resourceDescriptorIndex].GetDimensions(dimensions.x, dimensions.y, dimensions.z);
    return texCoord / float3(dimensions);
}
float4 tfetch2D(uint resourceDescriptorIndex, uint samplerDescriptorIndex, float2 texCoord, float2 offset)
{
    Texture2D<float4> texture = g_Texture2DDescriptorHeap[resourceDescriptorIndex];
    return texture.Sample(g_SamplerDescriptorHeap[samplerDescriptorIndex], texCoord + offset / getTexture2DDimensions(texture));
}

float2 getWeights2D(uint resourceDescriptorIndex, uint samplerDescriptorIndex, float2 texCoord, float2 offset)
{
    Texture2D<float4> texture = g_Texture2DDescriptorHeap[resourceDescriptorIndex];
    return select(isnan(texCoord), 0.0, frac(texCoord * getTexture2DDimensions(texture) + offset - 0.5));
}

float4 tfetch3D(uint resourceDescriptorIndex, uint samplerDescriptorIndex, float3 texCoord)
{
    return g_Texture3DDescriptorHeap[resourceDescriptorIndex].Sample(g_SamplerDescriptorHeap[samplerDescriptorIndex], texCoord);
}

struct CubeMapData
{
    float3 cubeMapDirections[2];
    uint cubeMapIndex;
};

// Set at the top of each pixel shader that samples a cube map (xenos_shader.cpp inserts the
// call): the pixel's position and the draw's SPEC_CONSTANT_* bits, for tfetchCube.
static float4 g_XenosPixel;
static uint g_XenosSpecConstants;

void xenosRayBegin(float4 position, uint specConstants)
{
    g_XenosPixel = position;
    g_XenosSpecConstants = specConstants;
}

#if defined(__SHADER_TARGET_MAJOR) && (__SHADER_TARGET_MAJOR > 6 || (__SHADER_TARGET_MAJOR == 6 && __SHADER_TARGET_MINOR >= 5))
#define XENOS_RAY_QUERY 1

// Ray-traced reflections (docs/phase5-rt.md "Milestone 3: ray-traced reflections"). The game's
// reflective materials sample a cube map in the direction of the reflected view ray (a world
// direction) and use the colour as a texture that their lights then shade. With
// SPEC_CONSTANT_RT_REFLECTIONS the ray is traced instead, through the last frame's scene, and
// the colour is the texture of the surface it hits, at its texture coordinates; a miss (the
// sky, or beyond the ray's length) keeps the cube map. The hit is not lit (until the traced
// lighting milestones): its texture is scaled, per channel, so that its average has the colour
// of the cube map in that direction, which is how bright and what colour the game meant the
// reflection to be. Its night cube maps are dark and blue-grey: the lights then shade the
// reflection, and a red light on a blue reflection gives almost nothing. Unscaled textures, or
// textures scaled only to the cube map's brightness, lit the walls red where the police car's
// light falls.
//   g_RayScene     the scene's opaque geometry (instance mask 1)
//   g_RayVertices  its captured vertices: float4 position, float4 TEXCOORD0 (32 bytes each)
//   g_RayTable     uint per geometry (InstanceID + GeometryIndex): its first triangle; then from
//                  g_RayInfo.y, per draw: uint4 (first triangle, texture index, sampler index,
//                  flags: 1 it has a texture, 2 it is alpha-tested)
RaytracingAccelerationStructure g_RayScene : register(t0, space5);
ByteAddressBuffer g_RayVertices : register(t1, space5);
ByteAddressBuffer g_RayTable : register(t2, space5);
cbuffer RayConstants : register(b5, space4)
{
    float4 g_RayClipToWorld[4]; // this frame's clip -> the structures' world (relative to their eye)
    float4 g_RayScreen;         // xy: 2 / width, -2 / height (pixels -> NDC); z: ray start, w: ray length (units)
    float4 g_RayFootprint;      // x: a pixel's size per unit of distance; yzw: this frame's eye in that world
    uint4 g_RayInfo;            // x: draws, y: where they start in g_RayTable (uints)
};

// colour: the hit's texture; average: that texture's average (its last mip level).
bool xenosTraceReflection(float3 direction, out float3 colour, out float3 average)
{
    colour = 0.0;
    average = 0.0;
    const float4 clip = float4(g_XenosPixel.xy * g_RayScreen.xy + float2(-1.0, 1.0), g_XenosPixel.z, 1.0);
    const float4 p = float4(dot(g_RayClipToWorld[0], clip), dot(g_RayClipToWorld[1], clip), dot(g_RayClipToWorld[2], clip),
                            dot(g_RayClipToWorld[3], clip));
    RayDesc ray;
    ray.Origin = p.xyz / p.w;
    ray.Direction = normalize(direction);
    ray.TMin = g_RayScreen.z;
    ray.TMax = g_RayScreen.w;
    // A hit is not lit, so a car's own unlit inside would show as a dark streak in its paint: a
    // material with its own shadow rule (flag 4, a car) within a car's length is passed through.
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
    uint prim = 0;
    uint4 draw = 0;
    for (uint step = 0;; step++)
    {
        q.TraceRayInline(g_RayScene, RAY_FLAG_NONE, 1, ray);
        q.Proceed();
        if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
            return false;
        prim = g_RayTable.Load((q.CommittedInstanceID() + q.CommittedGeometryIndex()) * 4u) + q.CommittedPrimitiveIndex();
        uint lo = 0, hi = g_RayInfo.x; // the last draw whose first triangle is <= prim
        while (hi - lo > 1u)
        {
            const uint mid = (lo + hi) / 2u;
            if (g_RayTable.Load((g_RayInfo.y + mid * 4u) * 4u) <= prim)
                lo = mid;
            else
                hi = mid;
        }
        draw = g_RayTable.Load4((g_RayInfo.y + lo * 4u) * 4u);
        if ((draw.w & 4u) == 0u || q.CommittedRayT() >= 4.0)
            break;
        if (step == 7u)
            return false;
        ray.TMin = q.CommittedRayT() + 0.01;
    }
    if ((draw.w & 1u) == 0u)
        return false;
    const uint v = prim * 96u;
    const float3 pa = asfloat(g_RayVertices.Load3(v)), pb = asfloat(g_RayVertices.Load3(v + 32u)),
                 pc = asfloat(g_RayVertices.Load3(v + 64u));
    const float2 ta = asfloat(g_RayVertices.Load2(v + 16u)), tb = asfloat(g_RayVertices.Load2(v + 48u)),
                 tc = asfloat(g_RayVertices.Load2(v + 80u));
    const float2 bary = q.CommittedTriangleBarycentrics();
    const float2 uv = ta + bary.x * (tb - ta) + bary.y * (tc - ta);
    // Mip level: the ray's footprint (the pixel's size at the eye-to-surface-to-hit distance)
    // in texels, from the hit triangle's texels per unit of area.
    Texture2D<float4> texture = g_Texture2DDescriptorHeap[draw.y];
    const float2 size = float2(getTexture2DDimensions(texture));
    const float2 e1 = (tb - ta) * size, e2 = (tc - ta) * size;
    const float texels = abs(e1.x * e2.y - e1.y * e2.x) / max(length(cross(pb - pa, pc - pa)), 1e-6);
    const float distance = length(ray.Origin - g_RayFootprint.yzw) + q.CommittedRayT();
    const float level = 0.5 * log2(max(texels * distance * distance * g_RayFootprint.x * g_RayFootprint.x, 1.0));
    colour = texture.SampleLevel(g_SamplerDescriptorHeap[draw.z], uv, level).rgb;
    average = texture.SampleLevel(g_SamplerDescriptorHeap[draw.z], uv, 16.0).rgb;
    return true;
}
#endif

float4 tfetchCube(uint resourceDescriptorIndex, uint samplerDescriptorIndex, float3 texCoord, inout CubeMapData cubeMapData)
{
    const float3 direction = cubeMapData.cubeMapDirections[texCoord.z];
    const float4 cube = g_TextureCubeDescriptorHeap[resourceDescriptorIndex].Sample(g_SamplerDescriptorHeap[samplerDescriptorIndex], direction);
#ifdef XENOS_RAY_QUERY
    float3 traced, average;
    if ((g_XenosSpecConstants & SPEC_CONSTANT_RT_REFLECTIONS) != 0 && xenosTraceReflection(direction, traced, average))
    {
        const float3 scale = cube.rgb / max(average, 1.0 / 64.0);
        return float4(traced * min(scale, 4.0), cube.a);
    }
#endif
    return cube;
}

// Only used for NORMAL/TANGENT/BINORMAL inputs, which microcode containers never declare
// (every vertex input is a TEXCOORDn whose format the input layout converts).
float4 tfetchR11G11B10(uint4 value)
{
    return asfloat(value);
}

float4 tfetchTexcoord(uint swappedTexcoords, float4 value, uint semanticIndex)
{
    return (swappedTexcoords & (1u << semanticIndex)) != 0 ? value.yxwz : value;
}

float4 cube(float4 value, inout CubeMapData cubeMapData)
{
    uint index = cubeMapData.cubeMapIndex;
    cubeMapData.cubeMapDirections[index] = value.xyz;
    ++cubeMapData.cubeMapIndex;
    return float4(0.0, 0.0, 0.0, index);
}

float4 dst(float4 src0, float4 src1)
{
    float4 dest;
    dest.x = 1.0;
    dest.y = src0.y * src1.y;
    dest.z = src0.z;
    dest.w = src1.w;
    return dest;
}

float4 max4(float4 src0)
{
    return max(max(src0.x, src0.y), max(src0.z, src0.w));
}
)HLSL";
