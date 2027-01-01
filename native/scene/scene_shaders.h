#pragma once
// The game's shaders for the port's graphics layer: a pair of them, for corners and for pixels, translated and joined.

#include "rhi.h"
#include "shader_code.h"
#include "shader_files.h"

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Native::Scene
{
    // The places of constants in both kinds of shaders that every shader finds its view at
    enum CornerRegister : uint32_t { kCornerViewProjection = 0, kCornerEye = 4, kCornerFromWorld = 5 };
    enum PixelRegister : uint32_t { kPixelColorScale = 0, kPixelScreenPlace = 1, kPixelDepthRange = 2 };

    struct ShaderPair
    {
        struct Input
        {
            CornerValue what = CornerValue::Place;
            uint8_t which = 0;
            uint32_t semantic = 0; // TEXCOORDn of the graphics layer
        };
        std::vector<uint8_t> corners, pixels; // for the graphics card
        std::vector<Input> inputs;
        ShaderCode corner_code, pixel_code;   // for their fixed values
        std::vector<uint32_t> pictures;       // the places that the pixels' shader reads
        bool by_number = false;               // the corners' shader reads nothing but which corner of which patch it works on
        std::string error;                    // empty when all went well
    };

    class ShaderPairs
    {
    public:
        explicit ShaderPairs(Rhi::Device& device) : m_device(device) {}
        const ShaderPair& Of(const ShaderCache& corner_cache, const ShaderIdentity& corners, const ShaderCache& pixel_cache, const ShaderIdentity& pixels);

    private:
        Rhi::Device& m_device;
        std::map<std::pair<ShaderIdentity, ShaderIdentity>, ShaderPair> m_pairs;
        std::map<ShaderIdentity, std::pair<std::vector<uint8_t>, std::vector<uint32_t>>> m_pixels;
        std::map<std::string, std::vector<uint8_t>> m_corners;
    };
}
