#pragma once
// What the translated shaders are told on the port's graphics layer.

#include "materials.h"
#include "shader_files.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace Native::Scene
{
    struct Shared // xenos_shader_common.h
    {
        uint32_t flat[16] = {}, deep[16] = {}, cube[16] = {}, samplers[16] = {};
        uint32_t booleans = 0, swapped = 0;
        float half_pixel[2] = {};
        float alpha_threshold = 0;
        uint32_t choices = 0, w_format = 4, alpha_test = 7;
        float scale[4] = { 1, 1, 1, 1 }, offset[4] = {};
        uint32_t loops[32] = {}, switches[8] = {};
        uint32_t more_flat[16] = {}, more_deep[16] = {}, more_cube[16] = {}, more_samplers[16] = {};
        uint32_t pull[32] = {}, indexing[4] = {};
    };
    static_assert(sizeof(Shared) == 55 * 16);

    // Shared::choices: pixels go into what stands for the original's picture of 10-bit floats, which holds 0 to 31.875 (xenosTargetColour)
    inline constexpr uint32_t kIntoSmallFloats = 1 << 5;

    struct Constants
    {
        std::array<Color, 256> values{};
        void Put(const ShaderPlace* place, const void* from, size_t bytes)
        {
            if (place && place->first < sizeof(values))
                std::memcpy(reinterpret_cast<std::byte*>(values.data()) + place->first, from, std::min({ bytes, size_t(place->count), sizeof(values) - place->first }));
        }
    };
}
