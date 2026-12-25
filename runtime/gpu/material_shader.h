#pragma once
// What ray tracing needs to know about a pixel shader's material, read from its translated HLSL:
// which texture holds the colour, which texture channel cuts holes (a texkill on an interpolated
// texture's value), and which interpolator holds the material's texture coordinates. Shaders of
// objects with baked light have the light map's coordinates in TEXCOORD0 and the material's after it.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct MaterialShader
{
    struct Constant // C(index).component, times sign; index < 0: none (0)
    {
        int16_t index = -1;
        int8_t component = 0;
        float sign = 1.0f;
        float Value(const uint32_t* constants) const;
    };
    struct Colour
    {
        uint8_t sampler = 0;
        bool scaled = false; // its coordinates are the interpolator's times something
        bool doubled = false; // x + x: a normal map's unpacking
        Constant scale, bias; // set if used as texel * scale + bias (a normal map's: 2, -1)
        std::array<Constant, 3> tint; // its red, green and blue are multiplied by these (none: 1)
        void Tint(const uint32_t* constants, float (&out)[3]) const; // in [0, 4]
        bool IsNormalMap(const uint32_t* constants) const;
    };
    // The material's coordinates: TEXCOORDn (-1: not found, TEXCOORD0 taken), .xy or .zw.
    int8_t uv = -1;
    bool uv_zw = false;
    std::vector<Colour> colours; // best first
    // The hole test: a pixel is dropped where texel + add < limit.
    int8_t mask_sampler = -1;
    uint8_t mask_channel = 3;
    Constant mask_add, mask_limit;
    float MaskReference(const uint32_t* constants) const; // the texel's value from which it is solid, in [1/255, 1]

    static MaterialShader Read(const std::string& hlsl);
};
