#include "scene_shaders.h"

#include "xenos_shader.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <string_view>

namespace Native::Scene
{
    namespace
    {
        constexpr uint32_t kPassed = 16;

        // A shader for corners writes its values by numbers of its own, and the one for pixels finds each in a register. Direct3D on the console brought them together by
        // what they are, when both were set; here the names of what is written are changed for that.
        std::string Joined(const std::string& code, const std::vector<ShaderCode::Passed>& from, const std::vector<ShaderCode::Passed>& to)
        {
            std::array<int, kPassed> place;
            std::array<bool, kPassed> taken{};
            place.fill(-1);
            for (const ShaderCode::Passed& one : from)
            {
                const auto wanted = std::ranges::find_if(to, [&](const ShaderCode::Passed& p) { return p.what == one.what && p.which == one.which; });
                if (wanted != to.end() && one.place < kPassed && wanted->place < kPassed)
                    place[one.place] = wanted->place, taken[wanted->place] = true;
            }
            // What nobody writes stays 0 and goes to those that are wanted and not there; the others take the rest.
            auto next = [&, at = 0u]() mutable {
                while (at < kPassed && taken[at])
                    at++;
                return int(at++);
            };
            for (const bool written : { false, true })
            {
                for (uint32_t i = 0; i < kPassed; i++)
                {
                    if (place[i] < 0 && std::ranges::any_of(from, [&](const ShaderCode::Passed& p) { return p.place == i; }) == written)
                        place[i] = next();
                }
            }
            constexpr std::string_view kName = "oTexCoord";
            const size_t body = code.find("\n{", code.rfind("void main("));
            std::string joined = code.substr(0, body);
            for (size_t at = body; at < code.size();)
            {
                size_t found = code.find(kName, at);
                if (found == std::string::npos)
                {
                    joined += code.substr(at);
                    break;
                }
                found += kName.size();
                joined += code.substr(at, found - at);
                uint32_t number = 0;
                for (at = found; at < code.size() && std::isdigit(uint8_t(code[at])); at++)
                    number = number * 10 + uint32_t(code[at] - '0');
                joined += std::to_string(number < kPassed ? uint32_t(place[number]) : number);
            }
            return joined;
        }
    }

    const ShaderPair& ShaderPairs::Of(const ShaderCache& corner_cache, const ShaderIdentity& corners, const ShaderCache& pixel_cache, const ShaderIdentity& pixels)
    {
        const auto [it, is_new] = m_pairs.try_emplace({ corners, pixels });
        ShaderPair& pair = it->second;
        if (!is_new)
            return pair;
        pair.corner_code = ReadShaderCode(corner_cache.Code(corners));
        pair.pixel_code = ReadShaderCode(pixel_cache.Code(pixels));
        const auto translate = [&](const ShaderCode& code, XenosShader::Translation& out) {
            uint32_t values = 0;
            if (code.for_pixels)
            {
                for (const ShaderCode::Passed& one : code.passed)
                    values = std::max(values, one.place + 1u);
            }
            return XenosShader::Translate(code.instructions.data(), uint32_t(code.instructions.size()), code.for_pixels, values, code.position_register, out, pair.error);
        };
        auto& [pixel_bytes, pictures] = m_pixels[pixels];
        if (pixel_bytes.empty())
        {
            XenosShader::Translation made;
            if (!translate(pair.pixel_code, made) || !m_device.CompileShader(made.hlsl, true, pixel_bytes, pair.error))
                return pair.error = "pixels: " + pair.error, pair;
            pictures = made.texture_fetches;
        }
        pair.pixels = pixel_bytes, pair.pictures = pictures;
        XenosShader::Translation made;
        if (!translate(pair.corner_code, made))
            return pair.error = "corners: " + pair.error, pair;
        if (made.pulls_vertices)
            return pair.error = "corners that a shader fetches by numbers of its own", pair;
        pair.by_number = made.reads_index;
        const std::string code = Joined(made.hlsl, pair.corner_code.passed, pair.pixel_code.passed);
        std::vector<uint8_t>& corner_bytes = m_corners[code];
        if (corner_bytes.empty() && !m_device.CompileShader(code, false, corner_bytes, pair.error))
            return pair.error = "corners: " + pair.error, pair;
        pair.corners = corner_bytes;
        for (const MicrocodeVertexFetch& fetch : made.vertex_fetches)
        {
            const auto one = std::ranges::find(pair.corner_code.fetches, fetch.address, &ShaderCode::Fetch::instruction);
            if (one == pair.corner_code.fetches.end())
                return pair.error = "a shader fetches something without a name", pair;
            pair.inputs.push_back({ one->what, one->which, fetch.usageIndex });
        }
        pair.error.clear();
        return pair;
    }
}
