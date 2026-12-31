#pragma once
// The code of one compiled shader (ShaderCache::Code): instructions for the console's graphics chip, with what its Direct3D needs to connect them.
//
//   container  u32 0x102A1100 for pixels or 0x102A1101 for corners, u32 size of this part, u32 size of the part behind it, u32, u32 place of the names (0),
//              u32 place of the fixed values, u32 place of the shader
//   shader     u32 place of the instructions in the part behind, u32 their size, u32 SQ_PROGRAM_CNTL, u32 SQ_CONTEXT_MISC, u32,
//              u32 (bits 5 to 9: how many values go from the corners to the pixels)
//              pixels: u32, u32 which targets are written, then the values that come
//              corners: u32 how many words come first, u32 count of what a corner has, u32, those words, what a corner has, then the values that go
//   what a corner has   bits 0-11 the instruction that fetches it, 12-15 what it is, 16-19 which of those
//   a value             bits 0-3 which, 4-7 what it is, 8-11 its register
//   fixed values        5 words, then for each u16 register, u16 count of numbers, u32 place in the part behind; 0; then the counts of loops; 0

#include "byte_reader.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace Native
{
    enum class CornerValue : uint8_t { Place, BlendWeight, BlendIndices, Normal, PointSize, Texture, Tangent, Binormal, Tessellation, PlaceOnScreen, Color, Fog, Depth, Sample };

    struct ShaderCode
    {
        struct Fetch
        {
            uint32_t instruction = 0;
            CornerValue what = CornerValue::Place;
            uint8_t which = 0;
        };
        struct Passed
        {
            CornerValue what = CornerValue::Texture;
            uint8_t which = 0, place = 0; // corners: the number that the instructions write to; pixels: the register that has it at the beginning
            bool operator==(const Passed&) const = default;
        };
        struct Fixed
        {
            uint32_t place = 0; // of 256 for corners, or pixels
            std::array<float, 4> value{};
        };
        struct Loop
        {
            uint32_t place = 0, value = 0;
        };
        bool for_pixels = false;
        std::vector<uint32_t> instructions;
        std::vector<Fetch> fetches;
        std::vector<Passed> passed;
        std::vector<Fixed> fixed;
        std::vector<Loop> loops;
        uint32_t position_register = 0xFF; // pixels: where the place on the screen comes, 0xFF if it does not
        uint32_t targets = 0;              // pixels: 1, 2, 4, 8 for the colors, 16 for the depth
    };

    // Throws FormatError.
    ShaderCode ReadShaderCode(std::span<const uint8_t> container);
}
