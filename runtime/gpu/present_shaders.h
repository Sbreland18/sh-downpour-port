#pragma once
// The present pass's shaders, compiled by each RHI backend (DXIL on D3D12, SPIR-V on Vulkan), so
// that both put the same picture on the screen: the SDR blit with the colour matrix, the HDR10
// expansion and ST.2084 encode, and the overlay's blend. They read the bindless arrays and the
// shared constant block as the translated shaders do (xenos_shader_common.h's registers).

namespace Rhi::PresentShaders
{
// Present blit: a full-screen triangle sampling one bindless texture (indices in the shared
// constants block), on the same root signature as the translated shaders.
inline constexpr char kBlitCommon[] = R"HLSL(
cbuffer SharedConstants : register(b2, space4)
{
    uint g_Texture; uint g_Sampler; float g_PaperWhite; float g_Peak;
    float4 g_Color0, g_Color1, g_Color2; // present only: colour matrix rows (xyz); g_Color0.w = 1 when set;
                                         // HDR10: g_Color1.w black point, g_Color2.w = 1 for the test marks
    uint4 g_RampSet;                     // present only: x = 1 when the title set a gamma ramp
    uint4 g_Ramp[64];                    // its 256 entries, 10 bits each: red 20-29, green 10-19, blue 0-9
};
// The console's display controller looks each colour up in the title's gamma ramp on the way to the
// screen; in between two entries (an upscaled picture has such colours) the result is interpolated.
float3 GammaRamp(float3 c)
{
    if (g_RampSet.x == 0)
        return c;
    const float3 at = saturate(c) * 255.0;
    const uint3 low = uint3(at), high = min(low + 1, 255);
    const uint3 shift = uint3(20, 10, 0);
    float3 a, b;
    [unroll] for (uint k = 0; k < 3; k++)
    {
        a[k] = float((g_Ramp[low[k] >> 2][low[k] & 3] >> shift[k]) & 1023);
        b[k] = float((g_Ramp[high[k] >> 2][high[k] & 3] >> shift[k]) & 1023);
    }
    return lerp(a, b, at - float3(low)) / 1023.0;
}
float3 ColorMatrix(float3 lin)
{
    return g_Color0.w > 0.5 ? max(float3(dot(g_Color0.xyz, lin), dot(g_Color1.xyz, lin), dot(g_Color2.xyz, lin)), 0.0) : lin;
}
Texture2D<float4> g_Textures[] : register(t0, space0);
SamplerState g_Samplers[] : register(s0, space3);
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
)HLSL";
inline constexpr char kBlitVertex[] = R"HLSL(
V main(uint id : SV_VertexID)
{
    V o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
)HLSL";
inline constexpr char kBlitPixel[] = R"HLSL(
float4 main(V i) : SV_Target
{
    float3 c = GammaRamp(g_Textures[g_Texture].Sample(g_Samplers[g_Sampler], i.uv).rgb);
    if (g_Color0.w > 0.5) // in linear light (display gamma 2.2), back to the picture's encoding
        c = pow(saturate(ColorMatrix(pow(saturate(c), 2.2))), 1.0 / 2.2);
    return float4(c, 1.0);
}
)HLSL";

// HDR10 present (DeviceDesc::hdr): the title's picture is SDR (BT.709 primaries, display
// gamma 2.2, the Xbox 360's VdGetCurrentDisplayGamma power 2.22). Decoded to linear light,
// SDR white is placed at g_PaperWhite nits; luminance above a knee (0.75) is expanded
// smoothly so that full white reaches g_Peak nits (highlights: lamps, muzzle flashes), with
// the colour's ratios kept. Then Rec.709 -> Rec.2020 primaries and the ST.2084 (PQ) curve.
inline constexpr char kPq[] = R"HLSL(
float3 Pq(float3 nits)
{
    const float m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    float3 y = pow(saturate(nits / 10000.0), m1);
    return pow((c1 + c2 * y) / (1.0 + c3 * y), m2);
}
static const float3x3 kRec709To2020 = float3x3(0.6274040, 0.3292820, 0.0433136,
                                               0.0690970, 0.9195400, 0.0113612,
                                               0.0163916, 0.0880132, 0.8955950);
)HLSL";
inline constexpr char kBlitPixelHdr[] = R"HLSL(
// The black point (PC Settings > HDR calibration, g_Color1.w = b): the SDR code values are
// remapped so that b becomes black (b > 0 crushes the darkest shades) or black becomes -b
// (b < 0 lifts them); white stays white.
float3 BlackPoint(float3 sdr)
{
    const float b = g_Color1.w;
    return saturate((sdr - b) / (1.0 - b));
}
// The calibration marks (g_Color2.w = 1), below the PC Settings page, which ends
// higher while they show (achievement_popup.cpp), each a square in a pale frame like a print's border:
//   - left: a disc at the peak setting on a field at 10000 nits, which the display clips to
//     its own maximum. Raised to the display's peak, the disc disappears into the field.
//   - right: a disc at a near-black shade (SDR code 0.03 through the black point) on black.
//     It is just visible when the black point is right.
float3 TestMarks(float2 uv, float3 nits)
{
    const float2 size = float2(0.11, 0.2);
    const float2 origin[2] = {float2(0.37, 0.72), float2(0.52, 0.72)};
    [unroll] for (int k = 0; k < 2; k++)
    {
        const float2 p = (uv - origin[k]) / size; // 0..1 inside the square
        const float2 frame = float2(0.008, 0.008 * 16.0 / 9.0) / size; // border, the same width on both axes
        if (any(p < -frame) || any(p > 1.0 + frame))
            continue;
        if (any(p < 0.0) || any(p > 1.0))
            return g_PaperWhite * 0.6; // the print's border
        const float2 d = (p - 0.5) * float2(size.x / size.y * 16.0 / 9.0, 1.0); // square units
        const bool disc = dot(d, d) < 0.09;
        if (k == 0)
            return disc ? g_Peak : 10000.0;
        const float shade = pow(BlackPoint(0.03).x, 2.2) * g_PaperWhite;
        return disc ? shade : 0.0;
    }
    return nits;
}
float4 main(V i) : SV_Target
{
    float3 sdr = BlackPoint(GammaRamp(saturate(g_Textures[g_Texture].Sample(g_Samplers[g_Sampler], i.uv).rgb)));
    float3 lin = saturate(ColorMatrix(pow(sdr, 2.2)));
    float y = dot(lin, float3(0.2126, 0.7152, 0.0722));
    const float knee = 0.75;
    float t = saturate((y - knee) / (1.0 - knee));
    float ratio = max(g_Peak / g_PaperWhite, 1.0);
    float boost = 1.0 + (ratio - 1.0) * t * t;
    float3 nits = lin * g_PaperWhite * boost;
    if (g_Color2.w > 0.5)
        nits = TestMarks(i.uv, nits); // Rec.709 white and grey: the same in Rec.2020
    return float4(Pq(max(mul(kRec709To2020, nits), 0.0)), 1.0);
}
)HLSL";

// Frame generation's UI colour and alpha (DLSS Frame Generation's kBufferTypeUIColorAndAlpha):
// the source's colour drawn as the picture is (the SDR or HDR10 blit above, included before
// this with its main renamed PresentMain, so the HUD matches the presented frame), premultiplied
// by the source's alpha (the HUD mask, filtered to the back buffer's size).
inline constexpr char kUiPixel[] = R"HLSL(
float4 main(V i) : SV_Target
{
    const float a = g_Textures[g_Texture].Sample(g_Samplers[g_Sampler], i.uv).a;
    if (a <= 0.0)
        return 0.0;
    return float4(PresentMain(i).rgb * a, a);
}
)HLSL";

// The overlay (Dear ImGui, drawn into a transparent R8G8B8A8 target: colour premultiplied
// by coverage) blended over the presented picture. HDR10: its colours at paper white, like
// the picture's SDR white, without the highlight expansion.
inline constexpr char kOverlayPixel[] = R"HLSL(
float4 main(V i) : SV_Target
{
    float4 c = g_Textures[g_Texture].Sample(g_Samplers[g_Sampler], i.uv);
    return c.a > 0.0 ? float4(saturate(c.rgb / c.a), c.a) : 0.0;
}
)HLSL";
inline constexpr char kOverlayPixelHdr[] = R"HLSL(
float4 main(V i) : SV_Target
{
    float4 c = g_Textures[g_Texture].Sample(g_Samplers[g_Sampler], i.uv);
    if (c.a <= 0.0)
        return 0.0;
    float3 nits = pow(saturate(c.rgb / c.a), 2.2) * g_PaperWhite;
    return float4(Pq(max(mul(kRec709To2020, nits), 0.0)), c.a);
}
)HLSL";
}
