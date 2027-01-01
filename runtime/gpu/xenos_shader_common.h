#pragma once
// HLSL prepended to every shader XenosRecomp translates for the runtime (its "shader common
// header"). It matches the generic interface of XenosRecomp's microcode containers
// (tools/XenosRecomp/XenosRecomp/microcode_container.h) and the root signature the RHI
// backend builds for them (docs/phase2-render.md):
//   b0 space4  VertexShaderConstants  float4 C[256], the vertex half of the ALU constants
//   b1 space4  PixelShaderConstants   float4 C[256], the pixel half
//   b2 space4  SharedConstants        texture/sampler descriptor indices for s0-s15 (c0-c15) and s16-s31 (c30-c45),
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
#define SPEC_CONSTANT_RT_SHADOW        (1 << 3) // shadow map comparisons are rays
#define SPEC_CONSTANT_RT_SHADOW_ALL    (1 << 4) // ... that everything stops, not only the objects in the map (bits 20-31: its number)
#define SPEC_CONSTANT_FLOAT10_TARGET   (1 << 5) // colours go into 10-bit floats

#define FLT_MIN asfloat(0xff7fffff)
#define FLT_MAX asfloat(0x7f7fffff)

// c16-c29 of SharedConstants.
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
    uint4 g_LoopConstants[8] : packoffset(c20); \
    uint4 g_BoolConstants[2] : packoffset(c28); \
    uint4 g_VertexPull[8] : packoffset(c46); \
    uint4 g_VertexIndexing : packoffset(c54);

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
#define g_BoolConstant(i) vk::RawBufferLoad<uint>(g_PushConstants.SharedConstants + 448 + 4 * (i))
#define g_VertexPullIndex(i) vk::RawBufferLoad<uint>(g_PushConstants.SharedConstants + 736 + 4 * (i))
#define g_VertexIndexing vk::RawBufferLoad<uint2>(g_PushConstants.SharedConstants + 864)
#else
#define g_LoopConstant(i) g_LoopConstants[(i) / 4][(i) % 4]
#define g_BoolConstant(i) g_BoolConstants[(i) / 4][(i) % 4]
#define g_VertexPullIndex(i) g_VertexPull[(i) / 4][(i) % 4]
#endif
// Loop constant (Xenia's ucode.h / shader translators): count bits 0-7, aL's start value bits
// 8-15, its step (signed) bits 16-23.
#define xenosLoopCount(i) int(g_LoopConstant(i) & 0xFF)
#define xenosLoopStart(i) int((g_LoopConstant(i) >> 8) & 0xFF)
#define xenosLoopStep(i) ((int(g_LoopConstant(i) << 8)) >> 24)
// Boolean register i (SHADER_CONSTANT_BOOL_000_031 + i / 32): 0-127 vertex, 128-255 pixel.
#define xenosBool(i) ((g_BoolConstant((i) / 32) & (1u << ((i) % 32))) != 0)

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

// What a k_2_10_10_10_FLOAT target takes, before it is blended: 0 to 31.875, and alpha 0 to 1
// (Xenia's render_target_cache, 7e3 colours). The host's target is 16-bit float: without this a
// colour below 0 would darken what is behind it. max gives 0 for what is not a number.
float4 xenosTargetColourValue(float4 colour, uint specConstants)
{
    return (specConstants & SPEC_CONSTANT_FLOAT10_TARGET) != 0 ? min(max(colour, 0.0), float4(31.875, 31.875, 31.875, 1.0)) : colour;
}
#define xenosTargetColour(colour) xenosTargetColourValue((colour), g_SpecConstants())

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
// A texture's descriptor index carries the fetch constant's exponent (exp_adjust, signed) in its top
// six bits (command_processor_draw.cpp): the texel is multiplied by 2^n.
#define xenosTextureIndex(i) ((i) & 0x7FFFF)
#define xenosTextureScale(i) exp2(float(asint(i) >> 26))
// Bit 24: the colour is gamma encoded. The Xenos curve is four line segments (Xenia,
// PWLGammaToLinear): slopes 1, 2, 4 and 8 from 0, 64, 96 and 192 of 255, to 1023.
float3 xenosGammaToLinear(float3 g)
{
    g = saturate(g) * 255.0;
    const float3 low = select(g < 64.0, g, 2.0 * g - 64.0);
    const float3 high = select(g < 192.0, 4.0 * g - 256.0, 512.0 + (g - 192.0) * (511.0 / 63.0));
    return select(g < 96.0, low, high) / 1023.0;
}
float4 xenosTextureValue(uint i, float4 value)
{
    if ((i & (1u << 24)) != 0)
        value.rgb = xenosGammaToLinear(value.rgb);
    return value * xenosTextureScale(i);
}
float2 xenosDenormalize2D(uint resourceDescriptorIndex, float2 texCoord)
{
    resourceDescriptorIndex = xenosTextureIndex(resourceDescriptorIndex);
    return texCoord / float2(getTexture2DDimensions(g_Texture2DDescriptorHeap[resourceDescriptorIndex]));
}

float3 xenosDenormalize3D(uint resourceDescriptorIndex, float3 texCoord)
{
    resourceDescriptorIndex = xenosTextureIndex(resourceDescriptorIndex);
    uint3 dimensions;
    g_Texture3DDescriptorHeap[resourceDescriptorIndex].GetDimensions(dimensions.x, dimensions.y, dimensions.z);
    return texCoord / float3(dimensions);
}
#ifdef XENOS_VERTEX_STAGE
#define XENOS_SAMPLE(texture, sampler, texCoord) (texture).SampleLevel(sampler, texCoord, 0)
#else
#define XENOS_SAMPLE(texture, sampler, texCoord) (texture).Sample(sampler, texCoord)
#endif

float4 tfetch2D(uint resourceDescriptorIndex, uint samplerDescriptorIndex, float2 texCoord, float2 offset)
{
    Texture2D<float4> texture = g_Texture2DDescriptorHeap[xenosTextureIndex(resourceDescriptorIndex)];
    return xenosTextureValue(resourceDescriptorIndex,
                             XENOS_SAMPLE(texture, g_SamplerDescriptorHeap[samplerDescriptorIndex], texCoord + offset / getTexture2DDimensions(texture)));
}

float2 getWeights2D(uint resourceDescriptorIndex, uint samplerDescriptorIndex, float2 texCoord, float2 offset)
{
    Texture2D<float4> texture = g_Texture2DDescriptorHeap[xenosTextureIndex(resourceDescriptorIndex)];
    return select(isnan(texCoord), 0.0, frac(texCoord * getTexture2DDimensions(texture) + offset - 0.5));
}

float4 tfetch3D(uint resourceDescriptorIndex, uint samplerDescriptorIndex, float3 texCoord)
{
    // A stacked 2D texture, its slices side by side in a 2D one (BindStack): the third coordinate
    // blends between slices, whose centres are at (n + 0.5) / slices, as in a 3D texture.
    if ((resourceDescriptorIndex & (1u << 25)) != 0)
    {
        Texture2D<float4> stack = g_Texture2DDescriptorHeap[resourceDescriptorIndex & 0x7FFFF];
        const float slices = float(((resourceDescriptorIndex >> 19) & 0x3F) + 1);
        const float2 size = float2(getTexture2DDimensions(stack)) / float2(slices, 1.0);
        const float2 uv = clamp(texCoord.xy, 0.5 / size, 1.0 - 0.5 / size);
        const float slice = clamp(texCoord.z * slices - 0.5, 0.0, slices - 1.0);
        const float low = floor(slice);
        SamplerState linearOrPoint = g_SamplerDescriptorHeap[samplerDescriptorIndex];
        const float4 a = stack.SampleLevel(linearOrPoint, float2((low + uv.x) / slices, uv.y), 0);
        const float4 b = stack.SampleLevel(linearOrPoint, float2((min(low + 1.0, slices - 1.0) + uv.x) / slices, uv.y), 0);
        return xenosTextureScale(resourceDescriptorIndex) * lerp(a, b, slice - low);
    }
    return xenosTextureValue(resourceDescriptorIndex, XENOS_SAMPLE(g_Texture3DDescriptorHeap[xenosTextureIndex(resourceDescriptorIndex)], g_SamplerDescriptorHeap[samplerDescriptorIndex], texCoord));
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
//                  flags: 1 it has a texture, 2 it is alpha-tested, 16 it is drawn into a shadow map)
RaytracingAccelerationStructure g_RayScene : register(t0, space5);
ByteAddressBuffer g_RayVertices : register(t1, space5);
ByteAddressBuffer g_RayTable : register(t2, space5);
cbuffer RayConstants : register(b5, space4)
{
    float4 g_RayClipToWorld[4]; // this frame's clip -> the structures' world (relative to their eye)
    float4 g_RayScreen;         // xy: 2 / width, -2 / height (pixels -> NDC); z: ray start, w: ray length (units)
    float4 g_RayFootprint;      // x: a pixel's size per unit of distance; yzw: this frame's eye in that world
    uint4 g_RayInfo;            // x: draws, y: where they start in g_RayTable (uints), z: lights' radius (float, 0: hard shadows)
};

// colour: the hit's texture; average: that texture's average (its last mip level).
// turn: how much the direction changes from one pixel to the next (radians).
bool xenosTraceReflection(float3 direction, float turn, out float3 colour, out float3 average)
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
    uint prim = 0, index = 0;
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
        index = lo;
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
    const float width = distance * g_RayFootprint.x + q.CommittedRayT() * turn;
    const float level = 0.5 * log2(max(texels * width * width, 1.0));
    colour = texture.SampleLevel(g_SamplerDescriptorHeap[draw.z & 0xFFFu], uv, level).rgb;
    average = texture.SampleLevel(g_SamplerDescriptorHeap[draw.z & 0xFFFu], uv, 16.0).rgb;
    const uint tint = g_RayTable.Load((g_RayInfo.y + g_RayInfo.x * 8u + index) * 4u); // after the draws and their materials
    const float3 scale = float3(float(tint & 0x3FFu), float(tint >> 10 & 0x3FFu), float(tint >> 20 & 0x3FFu)) * (4.0 / 1023.0);
    colour *= scale;
    average *= scale;
    return true;
}

// Traced shadows for the title's shadow map shaders (xenos_shader.cpp, TraceShadowMap).
static float3 g_ShadowFrom, g_ShadowTo; // the pixel's place in the structures' world, the light's way: to the light, or its direction
static bool g_ShadowFar;                // a direction
static bool g_ShadowOn = false;

// A place given as (ndc.x * z, ndc.y * z, z, 1) with z the view depth (times any factor): homogeneous world.
// Clip z = z - c2.z * (1 + c2.y * z), from how the shaders turn the depth texture into 1 / z.
float4 xenosShadowWorld(float4 v, float4 c2)
{
    const float4 clip = float4(v.xy, v.z * (1.0 - c2.z * c2.y) - c2.z * v.w, v.z);
    return float4(dot(g_RayClipToWorld[0], clip), dot(g_RayClipToWorld[1], clip), dot(g_RayClipToWorld[2], clip),
                  dot(g_RayClipToWorld[3], clip));
}

// raw: the depth texture there; x, y, z, t: the shadow map's x, y, depth, w for each of (ndc.x * z, ndc.y * z, z, 1).
void xenosShadowBegin(float4 position, uint specConstants, float raw, float4 c2, float4 x, float4 y, float4 z, float4 t)
{
    g_XenosPixel = position;
    g_XenosSpecConstants = specConstants;
    if ((specConstants & SPEC_CONSTANT_RT_SHADOW) == 0)
        return;
    const float inverse = raw / c2.z - c2.y;
    if (inverse <= 0.0)
        return;
    const float2 ndc = position.xy * g_RayScreen.xy + float2(-1.0, 1.0);
    const float depth = 1.0 / inverse;
    const float4 p = xenosShadowWorld(float4(ndc * depth, depth, 1.0), c2);
    g_ShadowFrom = p.xyz / p.w;
    // The light is where the map's x, y and w are all 0.
    const float3 rx = float3(x.x, y.x, z.x), ry = float3(x.y, y.y, z.y), rw = float3(x.w, y.w, z.w);
    const float3 yw = cross(ry, rw), wx = cross(rw, rx), xy = cross(rx, ry);
    const float det = dot(rx, yw);
    const float4 light = float4(-(t.x * yw + t.y * wx + t.w * xy), det);
    const float4 to = xenosShadowWorld(light, c2);
    g_ShadowFar = abs(to.w) < 1e-6 * length(to.xyz);
    g_ShadowTo = g_ShadowFar ? to.xyz : to.xyz / to.w - g_ShadowFrom;
    if (g_ShadowFar && dot(float3(x.z, y.z, z.z), light.xyz) > 0.0) // the map's depth grows away from the light
        g_ShadowTo = -g_ShadowTo;
    g_ShadowOn = true;
}

// Whether something stops the ray.
bool xenosShadowRay(RayDesc ray, bool all)
{
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(g_RayScene, RAY_FLAG_NONE, 3, ray);
    while (q.Proceed())
    {
        const uint prim = g_RayTable.Load((q.CandidateInstanceID() + q.CandidateGeometryIndex()) * 4u) + q.CandidatePrimitiveIndex();
        uint lo = 0, hi = g_RayInfo.x;
        while (hi - lo > 1u)
        {
            const uint mid = (lo + hi) / 2u;
            if (g_RayTable.Load((g_RayInfo.y + mid * 4u) * 4u) <= prim)
                lo = mid;
            else
                hi = mid;
        }
        const uint4 draw = g_RayTable.Load4((g_RayInfo.y + lo * 4u) * 4u);
        if (!all && draw.w >> 20 != g_XenosSpecConstants >> 20)
            continue;
        if ((draw.w & 3u) == 3u)
        {
            const uint v = prim * 96u;
            const float2 ta = asfloat(g_RayVertices.Load2(v + 16u)), tb = asfloat(g_RayVertices.Load2(v + 48u)),
                         tc = asfloat(g_RayVertices.Load2(v + 80u));
            const float2 bary = q.CandidateTriangleBarycentrics();
            const float4 texel = g_Texture2DDescriptorHeap[draw.z >> 12 != 0u ? draw.z >> 12 : draw.y].SampleLevel(
                g_SamplerDescriptorHeap[draw.z & 0xFFFu], ta + bary.x * (tb - ta) + bary.y * (tc - ta), 1.0);
            const uint reference = draw.w >> 8 & 0xFFu;
            if (texel[3u - (draw.w >> 16 & 3u)] < (reference != 0u ? reference / 255.0 : 0.5))
                continue;
        }
        q.CommitNonOpaqueTriangleHit();
    }
    if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
        return true;
    if (!all)
        return false;
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> kept;
    kept.TraceRayInline(g_RayScene, RAY_FLAG_NONE, 4, ray); // the scenery out of the picture
    kept.Proceed();
    return kept.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}

// Shadow map comparison n of 9: the texel, or with traced shadows one far behind the pixel (lit) or before it.
float xenosShadowTap(uint n, float texel)
{
    if (!g_ShadowOn)
        return texel;
    const bool all = (g_XenosSpecConstants & SPEC_CONSTANT_RT_SHADOW_ALL) != 0;
    const float distance = g_ShadowFar ? 100.0 : length(g_ShadowTo);
    const float3 way = normalize(g_ShadowTo);
    // The light as a disc: of its radius, but for a character's shadow at least of the soft sky light's width.
    const float radius = asfloat(g_RayInfo.z);
    const float width = radius <= 0.0 ? 0.0 : all ? radius / max(distance, 0.1) : max(radius / max(distance, 0.1), 0.04);
    const float noise = frac(52.9829189 * frac(dot(floor(g_XenosPixel.xy), float2(0.06711056, 0.00583715))));
    float s, c;
    sincos(6.2831853 * (float(n) * 0.618034 + noise), s, c);
    const float3 side = normalize(abs(way.z) < 0.9 ? cross(way, float3(0, 0, 1)) : cross(way, float3(1, 0, 0))), up = cross(way, side);
    RayDesc ray;
    ray.Direction = normalize(way + (side * c + up * s) * (width * sqrt((float(n) + 0.5) / 9.0)));
    ray.Origin = g_ShadowFrom;
    ray.TMin = 0.02 + 0.002 * length(g_ShadowFrom - g_RayFootprint.yzw);
    ray.TMax = max(distance - 0.3, ray.TMin); // the light's own fixture surrounds it
    return xenosShadowRay(ray, all) ? -1e6 : 1e6;
}
#else
void xenosShadowBegin(float4 position, uint specConstants, float raw, float4 c2, float4 x, float4 y, float4 z, float4 t) {}
float xenosShadowTap(uint n, float texel) { return texel; }
#endif

float4 tfetchCube(uint resourceDescriptorIndex, uint samplerDescriptorIndex, float3 texCoord, inout CubeMapData cubeMapData)
{
    const float3 direction = cubeMapData.cubeMapDirections[texCoord.z];
    const float4 cube = xenosTextureValue(resourceDescriptorIndex,
                                          XENOS_SAMPLE(g_TextureCubeDescriptorHeap[xenosTextureIndex(resourceDescriptorIndex)],
                                                       g_SamplerDescriptorHeap[samplerDescriptorIndex], direction));
#ifdef XENOS_RAY_QUERY
    if ((g_XenosSpecConstants & SPEC_CONSTANT_RT_REFLECTIONS) != 0)
    {
        // Where the normal map turns the reflection from one pixel to the next, the surface is rough at
        // this size: single rays would be grain, and the title's own blurred cube map is right.
        const float3 way = normalize(direction);
        const float turn = max(length(ddx(way)), length(ddy(way)));
        const float share = 1.0 - smoothstep(0.02, 0.12, turn);
        float3 traced, average;
        if (share > 0.0 && xenosTraceReflection(way, turn, traced, average))
        {
            const float3 scale = cube.rgb / max(average, 1.0 / 64.0);
            return float4(lerp(cube.rgb, traced * min(scale, 4.0), share), cube.a);
        }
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

// r0 of a vertex shader that works from the vertex index. g_VertexIndexing.x is VGT_INDX_OFFSET;
// g_VertexIndexing.y, when not 0, the segments along each edge of a tessellated quad patch: the
// draw then has 6 vertices for each cell of each patch, r0.x is the patch's index and r0.yz the
// position on it (r1.x, which says at which corner that starts, stays 0).
// (Macros: Direct3D's constant block is declared after this header.)
float4 xenosVertexInputAt(uint id, uint first, uint segments)
{
    if (segments == 0)
        return float4(id + first, 0.0, 0.0, 0.0);
    const uint cell = id / 6, corner = id % 6, patch_index = cell / (segments * segments);
    const uint at = cell % (segments * segments);
    const uint2 corners[6] = {uint2(0, 0), uint2(1, 0), uint2(0, 1), uint2(0, 1), uint2(1, 0), uint2(1, 1)};
    const uint2 grid = uint2(at % segments, at / segments) + corners[corner];
    return float4(patch_index + first, float2(grid) / float(segments), 0.0);
}
#define xenosVertexInput(id) xenosVertexInputAt((id), g_VertexIndexing.x, g_VertexIndexing.y)

// Vertex fetch n at an index the shader computed: the element's values, converted to float4 by
// the renderer, are the texels of a 4096-wide texture (reads past the end give 0).
float4 xenosFetchVertexAt(uint descriptor, int index)
{
    return g_Texture2DDescriptorHeap[descriptor].Load(int3(index & 4095, index >> 12, 0));
}
#define xenosFetchVertex(n, index) xenosFetchVertexAt(g_VertexPullIndex(n), (index))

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
