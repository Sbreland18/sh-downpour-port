#include "fine_ripples.h"

#include <algorithm>
#include <cmath>

namespace Native::Scene
{
    namespace
    {
        constexpr Rhi::Format kHeights = Rhi::Format::R16_FLOAT, kSteepness = Rhi::Format::R16G16_FLOAT;
    }

    Rhi::Texture* FineRipples::Steepness(const ScriptObject& component) const
    {
        const auto it = m_surfaces.find(&component);
        return it == m_surfaces.end() ? nullptr : it->second.steepness.get();
    }

    bool FineRipples::Draw(const ScriptObject& component, std::span<const RippleStep> steps, std::string& error)
    {
        if (steps.empty())
            return true;
        Surface& surface = m_surfaces[&component];
        m_device.PushMarker("Fine ripples of water");
        const bool drawn = std::ranges::all_of(steps, [&](const RippleStep& step) { return Draw(surface, step, error); });
        m_device.PopMarker();
        return drawn;
    }

    bool FineRipples::Draw(Surface& surface, const RippleStep& step, std::string& error)
    {
        constexpr float kLevel[4] = { 0, 0, 0, 1 };
        if (surface.points != step.points) // 828F6148, 828F6458
        {
            Rhi::TextureDesc desc;
            desc.width = desc.height = step.points, desc.render_target = true, desc.format = kHeights, desc.name = "Ripples";
            std::ranges::copy(kLevel, desc.clear_color);
            for (std::unique_ptr<Rhi::Texture>& one : surface.heights)
                one = m_device.CreateTexture(desc);
            desc.format = kSteepness, desc.name = "How steep ripples are";
            surface.steepness = m_device.CreateTexture(desc);
            if (!surface.steepness || std::ranges::any_of(surface.heights, [](const auto& one) { return !one; }))
                return error = "no memory for ripples", surface.steepness.reset(), false;
            for (const std::unique_ptr<Rhi::Texture>& one : surface.heights)
                m_device.ClearTexture(*one, kLevel);
            m_device.ClearTexture(*surface.steepness, kLevel);
            surface.points = step.points;
        }
        constexpr const char* kKinds[] = { "FApplyForcePixelShader", "FFluidSimulatePixelShader", "FFluidNormalPixelShader" };
        ScreenStep* const how = m_steps.Of("FFluidVertexShader", kKinds[step.kind], error, step.kind == RippleStep::Steepness ? kSteepness : kHeights);
        if (!how)
            return false;
        Constants corners, values;
        const auto put = [&](const char* name, const auto& value) { values.Put(how->pixels->Find(name), &value, sizeof(value)); };
        const std::array<float, 2> cell{ 1.0f / float(step.points), 1.0f / float(step.points) };
        // The dots whose middles are in it
        const auto edge = [](float v) { return int32_t(std::ceil(v - 0.5f)); };
        const Rhi::Rect within{ edge(step.within[0]), edge(step.within[1]), edge(step.within[0] + step.within[2]), edge(step.within[1] + step.within[3]) };
        const auto picture = [&](int32_t which) { return surface.heights[size_t(which)].get(); };
        switch (step.kind)
        {
        case RippleStep::Push:
        {
            if (within.right <= within.left || within.bottom <= within.top)
                return true; // between the dots
            Rhi::Texture* const beside = m_steps.Between("Ripples that are pushed", step.points, step.points, kHeights); // no picture can be read while it is drawn into
            if (!beside)
                return error = "no memory for ripples", false;
            put("ForcePosition", step.place), put("ForceRadius", step.radius), put("ForceMagnitude", step.strength);
            m_steps.Draw(*how, { { "PreviousHeights1", picture(step.from) } }, *beside, corners, values, false, &within);
            const uint32_t left = uint32_t(within.left), top = uint32_t(within.top);
            m_device.CopyTexture(*picture(step.into), left, top, *beside, left, top, uint32_t(within.right) - left, uint32_t(within.bottom) - top);
            break;
        }
        case RippleStep::Spread:
            m_device.ClearTexture(*picture(step.into), kLevel);
            put("CellSize", cell), put("DampFactor", step.keeps), put("TravelSpeed", step.speed), put("PreviousOffset1", step.moved), put("PreviousOffset2", step.moved_older);
            m_steps.Draw(*how, { { "PreviousHeights1", picture(step.from) }, { "PreviousHeights2", picture(step.older) } }, *picture(step.into), corners, values, false, &within);
            break;
        default:
        {
            const float side = 0.3f; // over which they become level
            put("CellSize", cell), put("HeightScale", step.scale), put("SplineMargin", side);
            m_steps.Draw(*how, { { "HeightTexture", picture(step.from) } }, *surface.steepness, corners, values, false, &within);
        }
        }
        return true;
    }
}
