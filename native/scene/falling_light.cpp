#include "falling_light.h"

#include "light_environments.h"
#include "sequences.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Native::Scene
{
    using Steps::Is;

    namespace
    {
        // How much covers is a strength like the others here: 1 with a light of the strength 1.
        Color Shining(ScriptMachine& m, ScriptObject& light, const char16_t* color, const char16_t* strength, float last)
        {
            const Members of = Inside(m, light, color);
            const float by = Field<float>(m, light, strength);
            return { LightOf(of.Get<uint8_t>(u"R")) * by, LightOf(of.Get<uint8_t>(u"G")) * by, LightOf(of.Get<uint8_t>(u"B")) * by, last };
        }
    }

    // 823B8AE0, 82481E68
    std::pair<const char*, Color> ShiningLight::Where() const
    {
        if (kind == Directional)
            return { "LightDirection", { -axis.x, -axis.y, -axis.z, 0 } };
        return { "LightPositionAndInvRadius", { place.x, place.y, place.z, by_radius } };
    }

    ShiningLight ReadShiningLight(ScriptMachine& m, ScriptObject& light)
    {
        ShiningLight read;
        read.of = &light;
        read.before = IsStill(m, light) || Field<bool>(m, light, u"bCastCompositeShadow");
        const Matrix &to = Field<Matrix>(m, light, u"WorldToLight"), &at = Field<Matrix>(m, light, u"LightToWorld");
        read.axis = { to.m[0][2], to.m[1][2], to.m[2][2] };
        read.place = { at.m[3][0], at.m[3][1], at.m[3][2] };
        const bool has_place = Is(m, light, u"Engine.PointLightComponent");
        read.color = Shining(m, light, u"LightColor", u"Brightness", has_place ? Field<float>(m, light, u"FalloffExponent") : 0);
        if (!has_place)
            return read;
        read.kind = ShiningLight::Point, read.by_radius = 1 / Field<float>(m, light, u"Radius");
        if (Is(m, light, u"Engine.SpotLightComponent"))
        {
            constexpr float kRadians = std::numbers::pi_v<float> / 180;
            const float inner = std::clamp(Field<float>(m, light, u"InnerConeAngle"), 0.0f, 89.0f) * kRadians;
            const float outer = std::clamp(Field<float>(m, light, u"OuterConeAngle") * kRadians, inner + 0.001f, 89 * kRadians + 0.001f);
            read.kind = ShiningLight::Spot, read.edge = std::cos(outer), read.inside = 1 / (std::cos(inner) - read.edge);
        }
        return read;
    }

    void FallingLights::Begin()
    {
        ScriptMachine& m = m_machine;
        m_moving.clear(), m_still.clear();
        const auto gather = [&](const std::vector<ScriptObject*>& from, std::vector<Known>& to) {
            for (ScriptObject* const light : from)
            {
                if (light && Field<bool>(m, *light, u"bEnabled") && Field<float>(m, *light, u"Brightness") > 0 && IsInPicture(m, *light) && (Is(m, *light, u"Engine.DirectionalLightComponent") || Is(m, *light, u"Engine.PointLightComponent")))
                    to.push_back({ light, ReadShiningLight(m, *light) });
            }
        };
        gather(m_state.moving_lights.All(), m_moving), gather(m_state.still_lights.All(), m_still);
        gather(m_state.strongest_points.All(), m_still), gather(m_state.strongest_spots.All(), m_still), gather({ m_state.strongest_sun }, m_still);
    }

    FallingLight FallingLights::On(ScriptObject& component, bool is_stored)
    {
        ScriptMachine& m = m_machine;
        FallingLight all;
        if (!Field<bool>(m, component, u"bAcceptsLights"))
            return all;
        ScriptObject* around = m.Use(Field<ScriptObject*>(m, component, u"LightEnvironment"));
        if (around && Field<bool>(m, *around, u"bEnabled"))
        {
            const auto its = m_state.surroundings.find(around);
            if (its == m_state.surroundings.end())
                return all;
            for (ScriptObject* const light : its->second.lights)
            {
                if (!Field<bool>(m, *light, u"bAttached"))
                    continue;
                if (Is(m, *light, u"Engine.SkyLightComponent"))
                    all.sky = { Shining(m, *light, u"LightColor", u"Brightness", 1 + Field<float>(m, *light, u"Brightness")),
                                Shining(m, *light, u"LowerColor", u"LowerBrightness", 1 + Field<float>(m, *light, u"LowerBrightness")) };
                else if (Is(m, *light, u"Engine.SphericalHarmonicLightComponent"))
                {
                    const auto& numbers = Field<std::array<std::array<float, 12>, 3>>(m, *light, u"WorldSpaceIncidentLighting");
                    std::array<Color, 7>& waves = all.waves.emplace();
                    all.waves_before = Field<bool>(m, *light, u"bRenderBeforeModShadows");
                    for (size_t color = 0; color < 3; color++)
                    {
                        waves[0][color] = numbers[color][0];
                        std::copy_n(&numbers[color][1], 4, waves[1 + color * 2].begin()), std::copy_n(&numbers[color][5], 4, waves[2 + color * 2].begin());
                    }
                }
                else if (Field<float>(m, *light, u"Brightness") > 0) // else it only casts a shadow
                {
                    const ShiningLight read = ReadShiningLight(m, *light);
                    if (read.kind == ShiningLight::Directional && !all.directional)
                        all.directional = read;
                    else
                        all.more.push_back(read);
                }
            }
            return all;
        }
        const Members bounds = Inside(m, component, u"Bounds");
        const Vector& middle = bounds.Get<Vector>(u"Origin");
        const float size = bounds.Get<float>(u"SphereRadius");
        for (const std::vector<Known>* const from : { &m_moving, &m_still })
        {
            if (from == &m_still && is_stored)
                continue;
            for (const Known& one : *from)
            {
                const Vector& at = one.what.place;
                if (one.what.kind != ShiningLight::Directional && std::hypot(at.x - middle.x, at.y - middle.y, at.z - middle.z) > 1 / one.what.by_radius + size)
                    continue;
                if (!SharesChannels(m, *one.light, component) || !LightReaches(m, m_state, *one.light, component))
                    continue;
                all.more.push_back(one.what);
            }
        }
        return all;
    }
}
