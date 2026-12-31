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
        // `from`: the pictures by the names that the shader has for them. They are looked at between their dots only if `soft`
        void Draw(ScreenStep& step, std::initializer_list<std::pair<const char*, Rhi::Texture*>> from, Rhi::Texture& to, Constants& corner_values, Constants& values, bool soft = true);

    private:
        Rhi::Device& m_device;
        ShaderCache m_cache;
        ShaderPairs m_shaders;
        std::map<std::string, ScreenStep> m_steps;
        std::unique_ptr<Rhi::Buffer> m_corners;
    };

    // Draws them. `between` and `picture` are alike
    bool DrawFinish(Rhi::Device& device, ScreenSteps& steps, Rhi::Texture& scene, Rhi::Texture& between, Rhi::Texture& picture, const Finish& how, std::string& error);
}
