#include "fog.h"

#include "engine.h"
#include "light_environments.h"
#include "sequences.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace Native::Scene
{
    // 82819BA8
    Fog::Fog(std::vector<Layer> layers, const Vector& eye)
    {
        m_end.fill(FLT_MAX), m_near_power.fill(0.0025f), m_light.fill({ 0, 0, 0, 1 }); // 8283C3C8
        std::ranges::stable_sort(layers, std::greater{}, &Layer::height); // 828307D0
        m_count = std::min(layers.size(), m_from.size()), m_eye = eye.z;
        // From the lowest one up to the eye, then from the highest one down to it
        std::array<size_t, 4> order{};
        size_t n = 0;
        for (size_t left = m_count; left > 0; left--)
        {
            if (layers[left - 1].height > eye.z)
            {
                for (size_t i = 0; i < left; i++)
                    order[n++] = i;
                break;
            }
            order[n++] = left - 1;
        }
        const float half = float(std::log(0.5));
        for (size_t i = 0; i < m_count; i++)
        {
            const Layer& one = layers[order[i]];
            m_scale[i] = float(std::log(1.0 - double(one.density))) / float(std::log(2.0));
            m_from[i] = order[i] + 1 < m_count ? layers[order[i] + 1].height - eye.z : -262144.0f;
            m_to[i] = one.height - eye.z;
            m_light[i] = { one.light.x / half, one.light.y / half, one.light.z / half, 0 };
            m_end[i] = one.end;
            m_start[i] = std::max(one.start, 0.0f);
            m_near_power[i] = std::clamp(one.near_power, 0.0f, 1.0f);
            m_clip = one.clip == 0 ? 524288.0f : std::min(one.clip, 131076.0f);
        }
    }

    void Fog::Fill(const CompiledShader& corners, Constants& corner_values, const CompiledShader& pixels, Constants& values, const std::array<Color, 3>& ways) const
    {
        const Color whole{ 0.5f, -0.5f, 0.5f, 0.5f };
        corner_values.Put(corners.Find("ScreenPositionScaleBias"), whole.data(), sizeof(whole)); // 82829358
        corner_values.Put(corners.Find("FogMinHeight"), m_from.data(), sizeof(m_from));
        corner_values.Put(corners.Find("FogMaxHeight"), m_to.data(), sizeof(m_to));
        corner_values.Put(corners.Find("ScreenToWorld"), ways.data(), sizeof(ways));
        const auto put = [&](const char* name, const auto& value) { values.Put(pixels.Find(name), value.data(), sizeof(value)); }; // 828297B8
        put("FogDistanceScale", m_scale), put("FogExtinctionDistance", m_end), put("FogInScattering", m_light), put("FogStartDistance", m_start), put("FogNearPower", m_near_power);
        const std::array<float, 1> first{ *std::min_element(m_start.begin(), m_start.begin() + (m_count == 1 ? 1 : 4)) }, clip{ m_clip };
        put("FogMinStartDistance", first), put("FogClipDistance", clip);
    }

    // 82819030. The heights are those of the world here, as the places of the corners are
    void Fog::FillThing(const CompiledShader& corners, Constants& values, bool allowed) const
    {
        const auto put = [&](const char* name, const auto& value) { values.Put(corners.Find(name), value.data(), sizeof(value)); };
        put("bUseExponentialHeightFog", std::array<float, 1>{}); // the levels of this game have none
        std::array<float, 4> from{}, to{}, scale{}, start{}, end;
        std::array<Color, 4> light;
        end.fill(FLT_MAX), light.fill({ 0, 0, 0, 1 });
        if (allowed)
        {
            from = m_from, to = m_to, scale = m_scale, start = m_start, end = m_end, light = m_light;
            for (size_t i = 0; i < from.size(); i++)
                from[i] += m_eye, to[i] += m_eye;
        }
        put("FogMinHeight", from), put("FogMaxHeight", to), put("FogInScattering", light);
        put("FogDistanceScale", scale), put("FogExtinctionDistance", end), put("FogStartDistance", start);
    }

    Fog FogOf(ScriptMachine& m, const Vector& eye)
    {
        std::vector<Fog::Layer> layers;
        const auto look = [&](ScriptObject& c) {
            if (!c.type || !c.data || !Steps::Is(m, c, u"Engine.HeightFogComponent") || !Field<bool>(m, c, u"bAttached") || !Field<bool>(m, c, u"bEnabled"))
                return;
            Fog::Layer& one = layers.emplace_back();
            one.height = Field<float>(m, c, u"Height"), one.density = Field<float>(m, c, u"Density"), one.end = Field<float>(m, c, u"ExtinctionDistance");
            one.start = Field<float>(m, c, u"StartDistance"), one.near_power = Field<float>(m, c, u"FogNearPower"), one.clip = Field<float>(m, c, u"FogClipDistance");
            const Members color = Inside(m, c, u"LightColor");
            const float strength = Field<float>(m, c, u"LightBrightness");
            const auto light = [&](const char16_t* part) { return LightOf(color.Get<uint8_t>(part)) * strength; };
            one.light = { light(u"R"), light(u"G"), light(u"B") };
        };
        for (const std::deque<ScriptObject>* const all : { &m.World().Objects(), &m.World().Made() })
        {
            for (const ScriptObject& c : *all)
                look(const_cast<ScriptObject&>(c));
        }
        return Fog(std::move(layers), eye);
    }
}
