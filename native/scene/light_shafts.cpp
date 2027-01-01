#include "light_shafts.h"

#include "fields.h"
#include "light_environments.h"
#include "sequences.h"
#include "scalar_math.h"

#include <cmath>
#include <limits>

namespace Native::Scene
{
    using Steps::Is;

    namespace
    {
        constexpr float kFarther = 200, kTimesItsReach = 5;
        constexpr uint32_t kSmaller = LightShafts::kSmaller;
    }

    void LightShafts::Fill(const CompiledShader& pixels, Constants& values) const
    {
        const auto put = [&](const char* name, const Color& value) { values.Put(pixels.Find(name), value.data(), sizeof(value)); };
        put("TextureSpaceBlurOrigin", middle), put("WorldSpaceBlurOriginAndRadius", place), put("WorldSpaceCameraPositionAndDistance", eye), put("UVMinMax", inside);
        put("AspectRatioAndInvAspectRatio", shape), put("LightShaftParameters", how), put("BloomTintAndThreshold", tint);
        put("BloomScreenBlendThreshold", { least }), put("DistanceFade", { faded });
    }

    std::optional<LightShafts> ShaftsOf(ScriptMachine& m, ScriptObject& light, const Vector& eye, const Matrix& onto_screen, uint32_t width, uint32_t height)
    {
        if (!Field<bool>(m, light, u"bRenderLightShafts") || Is(m, light, u"Engine.SkyLightComponent") || Is(m, light, u"Engine.SphericalHarmonicLightComponent"))
            return std::nullopt;
        const float strength = Field<float>(m, light, u"BloomScale"), darkness = Field<float>(m, light, u"OcclusionMaskDarkness");
        if (!(strength > 0.001f) && darkness >= 1)
            return std::nullopt;
        LightShafts shafts;
        shafts.has_place = Is(m, light, u"Engine.PointLightComponent");
        Vector at;
        if (shafts.has_place)
        {
            const Matrix& to_world = Field<Matrix>(m, light, u"LightToWorld");
            at = { to_world.m[3][0], to_world.m[3][1], to_world.m[3][2] };
        }
        else // 823BA1D8
        {
            const Matrix& to_light = Field<Matrix>(m, light, u"WorldToLight");
            const float away = Field<float>(m, light, u"TraceDistance");
            at = { -to_light.m[0][2] * away, -to_light.m[1][2] * away, -to_light.m[2][2] * away };
        }
        const auto& s = onto_screen.m;
        const float depth = MulAdd(s[1][3], at.y, MulAdd(s[0][3], at.x, s[2][3] * at.z)) + s[3][3];
        if (depth < 0)
            return std::nullopt;
        const float x = eye.x - at.x, y = eye.y - at.y, z = eye.z - at.z;
        const float distance = std::sqrt(MulAdd(y, y, MulAdd(x, x, z * z))) + kFarther;
        const float reach = shafts.has_place ? Field<float>(m, light, u"Radius") : 3.4e38f; // 82446198, 823AB158
        if (shafts.has_place && distance >= reach * kTimesItsReach)
            return std::nullopt;

        // The original's pictures are always as large as for the whole screen; here they are as large as what is seen
        const float wide = float(width / kSmaller), high = float(height / kSmaller);
        const float seen_wide = std::floor(float(width) * (1 / float(kSmaller))), seen_high = std::floor(float(height) * (1 / float(kSmaller)));
        const float across = wide * (seen_high / high);
        shafts.shape = { seen_wide / wide, across / high, 1 / (seen_wide / wide), high / across };
        const float near_by = 1 / depth;
        const float right = MulAdd(s[0][0], at.x, MulAdd(s[2][0], at.z, s[1][0] * at.y)) + s[3][0], up = MulAdd(s[1][1], at.y, MulAdd(s[0][1], at.x, s[2][1] * at.z)) + s[3][1];
        shafts.middle = { MulAdd(0.5f * near_by, right, 0.5f) * shafts.shape[2], MulAdd(-0.5f * near_by, up, 0.5f) * shafts.shape[3] };
        shafts.place = { at.x, at.y, at.z, reach }, shafts.eye = { eye.x, eye.y, eye.z, distance };
        shafts.inside = { 0, 0, (seen_wide - 1) / wide, (seen_high - 1) / high };
        shafts.how = { 1 / Field<float>(m, light, u"OcclusionDepthRange"), strength, Field<float>(m, light, u"RadialBlurPercent") * 0.01f, darkness };
        const Members tint = Inside(m, light, u"BloomTint");
        shafts.tint = { LightOf(tint.Get<uint8_t>(u"R")), LightOf(tint.Get<uint8_t>(u"G")), LightOf(tint.Get<uint8_t>(u"B")), Field<float>(m, light, u"BloomThreshold") };
        shafts.least = Field<float>(m, light, u"BloomScreenBlendThreshold");
        if (shafts.has_place)
        {
            const float part = distance / (reach * kTimesItsReach);
            shafts.faded = part < 0 ? 0.0f : part < 1 ? part : 1.0f;
        }
        return shafts;
    }
}
