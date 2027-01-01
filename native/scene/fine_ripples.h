#pragma once
// The pictures of fine ripples on water, which the graphics card draws by the steps of ripple_steps.h.

#include "rhi.h"
#include "ripple_steps.h"
#include "screen_steps.h"

#include <array>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>

namespace Native::Scene
{
    class FineRipples
    {
    public:
        FineRipples(Rhi::Device& device, ScreenSteps& steps) : m_device(device), m_steps(steps) {}
        bool Draw(const ScriptObject& component, std::span<const RippleStep> steps, std::string& error);
        Rhi::Texture* Steepness(const ScriptObject& component) const; // null without ripples

    private:
        struct Surface
        {
            std::array<std::unique_ptr<Rhi::Texture>, 3> heights;
            std::unique_ptr<Rhi::Texture> steepness;
            uint32_t points = 0;
        };
        bool Draw(Surface& surface, const RippleStep& step, std::string& error);

        Rhi::Device& m_device;
        ScreenSteps& m_steps;
        std::unordered_map<const ScriptObject*, Surface> m_surfaces;
    };
}
