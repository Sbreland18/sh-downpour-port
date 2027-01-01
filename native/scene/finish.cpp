#include "finish.h"

#include "engine.h"
#include "scalar_math.h"
#include "sequences.h"
#include "value_lines.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace Native::Scene
{
    using Steps::Is;

    namespace
    {
        constexpr float kLeast = 0.0001f; // -32244:17472 + 668
    }

    std::string Finish::ShaderKind() const
    {
        std::string kind = "FOurUberPostProcessPixelShader";
        for (const bool step : { wet, colors, blur, bloom, film_tones })
            kind += step ? '1' : '0';
        return kind;
    }

    std::vector<BlurTap> BlurTaps(float radius, float scale)
    {
        radius = std::clamp(radius, 1e-5f, 15.0f);
        const int32_t far_out = std::min(int32_t(std::ceil(radius)), 15);
        const float twice = radius * 2.0f, whole = 1.0f / (std::sqrt(radius) * std::sqrt(6.2831855f));
        const auto bell = [&](int32_t i) { return float(std::exp(double(-(float(i) * float(i) / twice)))); };
        std::vector<BlurTap> taps;
        float sum = 0;
        for (int32_t i = -far_out; i <= far_out; i += 2) // two dots with one look between them
        {
            const float second = bell(i + 1) * whole, both = MulAdd(whole, bell(i), second);
            taps.push_back({ both, (float(i) + (both > 0 ? second / both : 0.0f)) * scale }); // the original looks nowhere for a pair that counts nothing
            sum += both;
        }
        for (BlurTap& tap : taps)
            tap.weight *= 1.0f / sum;
        return taps;
    }

    float BlurRadius(float size, uint32_t width) { return std::min(size / 4, 16.0f) * (float(width / 4 * 4) * 0.00078125f); }

    std::vector<std::pair<float, float>> BloomPasses(float size)
    {
        const int32_t radius = int32_t(size / 4), wanted = (radius + 15) / 16;
        const int32_t count = wanted == 0 ? 1 : 1 + int32_t(std::bit_width(uint32_t(wanted - 1)));
        std::vector<std::pair<float, float>> passes;
        for (int32_t i = 0; i < count; i++)
            passes.emplace_back(float(uint32_t((count == 1 ? radius : 16) * 4)), float(1 << i));
        return passes;
    }

    std::vector<Color> TapPlaces(const std::vector<std::pair<float, float>>& places)
    {
        std::vector<Color> out((places.size() + 1) / 2);
        for (size_t i = 0; i < places.size(); i++)
            out[i / 2][i % 2 ? 3 : 0] = places[i].first, out[i / 2][i % 2 ? 2 : 1] = places[i].second;
        return out;
    }

    std::pair<float, float> Softness::Focus(const Vector& eye, const Vector& ahead) const
    {
        const float along = on_place ? (place.x - eye.x) * ahead.x + (place.y - eye.y) * ahead.y + (place.z - eye.z) * ahead.z : distance;
        const float away = std::max(along, 0.0f), behind = std::max(away, along + inner_radius);
        return { away, std::max(std::abs(behind - away), kLeast) };
    }

    std::vector<uint32_t> Finish::FilmTones() const
    {
        const std::array<float, 3> dark{ shadows.x, shadows.y, shadows.z }, bright{ high.x, high.y, high.z }, curve{ middle.x, middle.y, middle.z }, weights{ 0.3f, 0.59f, 0.11f };
        std::vector<uint32_t> out;
        for (uint32_t i = 0; i < 16 * 16 * 16; i++)
        {
            const std::array<uint32_t, 3> step{ i & 15, i >> 4 & 15, i >> 8 };
            std::array<float, 3> light;
            float grey = 0;
            for (size_t k = 0; k < 3; k++)
            {
                light[k] = std::pow(std::max(std::clamp(float(step[k]) / 15 - dark[k], 0.0f, 1.0f) / bright[k], 1e-8f), curve[k]);
                grey += light[k] * less_color * weights[k];
            }
            uint32_t color = 0; // the shader gives 0 for the fourth number
            for (size_t k = 0; k < 3; k++)
            {
                const float scaled = std::max(scale[k] * (1 - over[3]), kLeast), shown = (light[k] * (1 - less_color) + over[k] * (over[3] / scaled) + grey) * scaled;
                color |= uint32_t(std::clamp(shown, 0.0f, 1.0f) * 255 + 0.5f) << 8 * k;
            }
            out.push_back(color);
        }
        return out;
    }

    void Finish::Fill(const CompiledShader& pixels, Constants& values, uint32_t width, uint32_t height) const
    {
        const auto put = [&](const char* name, const Color& value) { values.Put(pixels.Find(name), value.data(), sizeof(value)); };
        put("SceneShadowsAndDesaturation", { shadows.x, shadows.y, shadows.z, 1 - less_color });
        put("SceneInverseHighLights", { 1 / high.x, 1 / high.y, 1 / high.z, 0 });
        put("SceneMidTones", { middle.x, middle.y, middle.z, 0 });
        put("SceneScaledLuminanceWeights", { less_color * 0.3f, less_color * 0.59f, less_color * 0.11f, 0 });
        Color scaled{};
        for (size_t i = 0; i < 3; i++)
            scaled[i] = std::max(scale[i] * (1 - over[3]), kLeast);
        scaled[3] = 1 / std::max(gamma, kLeast);
        put("GammaColorScaleAndInverse", scaled);
        put("GammaOverlayColor", { over[0] * (over[3] / scaled[0]), over[1] * (over[3] / scaled[1]), over[2] * (over[3] / scaled[2]), 0 });
        put("OverlayColor", over);
        put("CoordTransform", { 1, 1, 1, 1 }); // the scene fills its texture
        put("BorderDarkeningParams", { dark_edges_size, dark_edges, 0, 0 });
        put("BrightnessBoost", {}); // 2 for a picture with depth on a television
        put("BloomTintAndScreenBlendThreshold", { soft.bloom_tint.x * soft.bloom_scale, soft.bloom_tint.y * soft.bloom_scale, soft.bloom_tint.z * soft.bloom_scale, soft.blend_threshold });
        put("PackedParameters", { soft.distance, 1 / soft.inner_radius, soft.falloff, 0 }); // the distance, even if a place is what is sharp
        put("MinMaxBlurClamp", { soft.near_most, soft.far_most, 1 / float(width), 1 / float(height) });
        put("LowResTexturePixelSize", { 0, 0.75f / float(height / 4), 0, 0 });
    }

    Finish FinishOf(ScriptMachine& m, const std::function<void(const std::string&)>& trouble)
    {
        Finish how;
        bool mixed = false;
        Steps::OfKind is_player(m, u"Engine.LocalPlayer");
        const auto look = [&](const ScriptObject& each) {
            ScriptObject& player = const_cast<ScriptObject&>(each);
            if (!is_player(player.type) || !player.data || player.path.find(u"Default__") != player.path.npos)
                return false;
            if (ScriptObject* const chain = m.Use(Field<ScriptObject*>(m, player, u"PlayerPostProcess")))
            {
                const ScriptArray& effects = Field<ScriptArray>(m, *chain, u"Effects");
                for (int32_t i = 0; i < effects.count; i++)
                {
                    ScriptObject* const effect = m.Use(static_cast<ScriptObject**>(static_cast<void*>(effects.data))[i]);
                    if (!effect || !Field<bool>(m, *effect, u"bShowInGame"))
                        continue;
                    if (Is(m, *effect, u"Engine.FXAA3PostProcess"))
                        how.smooth = true;
                    else if (Is(m, *effect, u"Engine.MaterialEffect") && !mixed) // 826175C8
                    {
                        if (ScriptObject* const material = m.Use(Field<ScriptObject*>(m, *effect, u"Material")))
                            how.over_scene.push_back(material);
                    }
                    else if (Is(m, *effect, u"OurEngine.OurUberPostProcessEffect"))
                    {
                        mixed = true;
                        how.colors = Field<bool>(m, *effect, u"bEnableColorCorrections"), how.film_tones = Field<bool>(m, *effect, u"bEnableHDRTonemapper");
                        how.bloom = Field<bool>(m, *effect, u"bEnableBloom"), how.blur = Field<bool>(m, *effect, u"bEnableDOF");
                        how.wet = Field<bool>(m, *effect, u"ShouldApplyWetLensTexture");
                        how.shadows = Field<Vector>(m, *effect, u"SceneShadows"), how.high = Field<Vector>(m, *effect, u"SceneHighLights");
                        how.middle = Field<Vector>(m, *effect, u"SceneMidTones");
                        how.less_color = std::clamp(Field<float>(m, *effect, u"SceneDesaturation"), 0.0f, 1.0f);
                        Softness& soft = how.soft;
                        soft.falloff = Field<float>(m, *effect, u"FalloffExponent"), soft.size = Field<float>(m, *effect, u"BlurKernelSize");
                        soft.near_most = Field<float>(m, *effect, u"MaxNearBlurAmount"), soft.far_most = Field<float>(m, *effect, u"MaxFarBlurAmount");
                        soft.on_place = Field<uint8_t>(m, *effect, u"FocusType") == 1, soft.inner_radius = Field<float>(m, *effect, u"FocusInnerRadius");
                        soft.distance = Field<float>(m, *effect, u"FocusDistance"), soft.place = Field<Vector>(m, *effect, u"FocusPosition");
                        soft.bloom_size = Field<float>(m, *effect, u"BlurBloomKernelSize"), soft.bloom_scale = Field<float>(m, *effect, u"BloomScale");
                        soft.bloom_threshold = Field<float>(m, *effect, u"BloomThreshold"), soft.blend_threshold = Field<float>(m, *effect, u"BloomScreenBlendThreshold");
                        const Members tint = Inside(m, *effect, u"BloomTint");
                        const auto bright = [&](const char16_t* part) { return float(std::pow(tint.Get<uint8_t>(part) / 255.0, 2.2)); }; // -31885:28120
                        soft.bloom_tint = { bright(u"R"), bright(u"G"), bright(u"B") };
                        how.dark_edges = Field<float>(m, *effect, u"DarkeningStrength"), how.dark_edges_size = Field<float>(m, *effect, u"DarkeningSize");
                    }
                    else
                        trouble("an effect on the picture is not drawn yet: " + PlainText(m.Program().Path(effect->type->id)));
                }
            }
            ScriptObject* const who = m.Use(Field<ScriptObject*>(m, player, u"Actor"));
            ScriptObject* const camera = who ? m.Use(Field<ScriptObject*>(m, *who, u"PlayerCamera")) : nullptr;
            if (camera && Field<bool>(m, *camera, u"bEnableFading")) // 8269E950, 824046A8
            {
                const Members color = Inside(m, *camera, u"FadeColor");
                const auto light = [&](const char16_t* part) { return float(color.Get<uint8_t>(part)) / 255; };
                how.over = { light(u"R"), light(u"G"), light(u"B"), std::clamp(Field<float>(m, *camera, u"FadeAmount"), 0.0f, 1.0f) };
            }
            if (camera && Field<bool>(m, *camera, u"bEnableColorScaling"))
            {
                const Vector scale = Field<Vector>(m, *camera, u"ColorScale");
                how.scale = { scale.x, scale.y, scale.z, 1 };
            }
            return true;
        };
        if (std::ranges::none_of(m.World().Objects(), look))
            (void)std::ranges::any_of(m.World().Made(), look);
        if (how.wet)
            trouble("a step of the last picture is not drawn yet: drops on the lens"), how.wet = false;
        return how;
    }

    std::array<uint32_t, 256> ScreenRamp()
    {
        std::array<uint32_t, 256> ramp;
        for (uint32_t i = 0; i < 256; i++)
        {
            const double coded = i / 255.0, light = coded <= 0.04045 ? coded / 12.92 : std::pow((coded + 0.055) / 1.055, 2.4);
            const uint32_t shown = uint32_t((light < 0.018 ? 4.5 * light : 1.099 * std::pow(light, 0.45) - 0.099) * 1023 + 0.5);
            ramp[i] = shown << 20 | shown << 10 | shown;
        }
        return ramp;
    }
}
