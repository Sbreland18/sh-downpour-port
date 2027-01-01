#pragma once
// Steps that draw over the whole picture, with those of the game's shaders that belong to no material.

#include "finish.h"
#include "rhi.h"
#include "scene_shaders.h"
#include "shader_values.h"

#include <initializer_list>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <utility>

namespace Native::Scene
{
    struct ScreenStep
    {
        const ShaderPair* pair = nullptr;
        const CompiledShader *corners = nullptr, *pixels = nullptr;
        std::unique_ptr<Rhi::Pipeline> pipeline;
    };

    class ScreenSteps
    {
    public:
        ScreenSteps(Rhi::Device& device, ShaderCache shaders); // those of GlobalShaderCache-Xbox360.bin
        enum class Mix : uint8_t { Replace, WeighedByAlpha }; // the second: what the shader gives, and what was there times its fourth number
        // One draws always into pictures of one format and mixes in one way. Null, and `error`, if there is none
        ScreenStep* Of(const std::string& corners, const std::string& pixels, std::string& error, Rhi::Format format = Rhi::Format::R8G8B8A8_UNORM, Mix mix = Mix::Replace);
        // `from`: the pictures by the names that the shader has for them. They are looked at between their dots only if `soft`, and never
        // the one named `by_dots`
        void Draw(ScreenStep& step, std::initializer_list<std::pair<const char*, Rhi::Texture*>> from, Rhi::Texture& to, Constants& corner_values, Constants& values, bool soft = true, const Rhi::Rect* within = nullptr,
                  const char* by_dots = nullptr);

        // Two of the shaders for something else than a whole picture: without a pipeline
        ScreenStep Shaders(const std::string& corners, const std::string& pixels, std::string& error);

        // A picture that such steps hand on to each other: the same as long as its size is the same. Null if there is no memory
        Rhi::Texture* Between(const char* name, uint32_t width, uint32_t height, Rhi::Format format, float empty = 0); // `empty`: what it is cleared to

        // Along the lines, then down the columns: 82837CA8, 82838168. `other` is like `picture`, and only what is `inside` counts
        bool Blur(Rhi::Texture& picture, Rhi::Texture& other, Rhi::Format format, const std::vector<BlurTap>& taps, const Color& inside, std::string& error);

        // 16 x 16 x 16 colors, for a step that looks one up. Null if there is no memory
        Rhi::Texture* Tones(const std::vector<uint32_t>& colors);

    private:
        Rhi::Device& m_device;
        ShaderCache m_cache;
        ShaderPairs m_shaders;
        std::map<std::string, ScreenStep> m_steps;
        std::unique_ptr<Rhi::Buffer> m_corners;
        std::map<std::string, std::unique_ptr<Rhi::Texture>> m_between;
        std::unique_ptr<Rhi::Texture> m_tones;
        std::vector<uint32_t> m_tone_colors;
    };

    struct Seen // what the lens saw
    {
        Rhi::Texture* depth = nullptr;
        Color depth_range{};
        Vector eye, ahead{ 1, 0, 0 };
    };

    // Draws them. `between` and `picture` are alike
    bool DrawFinish(Rhi::Device& device, ScreenSteps& steps, Rhi::Texture& scene, const Seen& seen, Rhi::Texture& between, Rhi::Texture& picture, const Finish& how, std::string& error);
}
