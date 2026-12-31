#include "finish.h"

#include "engine.h"
#include "sequences.h"
#include "value_lines.h"

#include <algorithm>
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

    void Finish::Fill(const CompiledShader& pixels, Constants& values) const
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
    }

    Finish FinishOf(ScriptMachine& m, const std::function<void(const std::string&)>& trouble)
    {
        Finish how;
        const auto look = [&](const ScriptObject& each) {
            ScriptObject& player = const_cast<ScriptObject&>(each);
            if (!player.type || !player.data || player.path.find(u"Default__") != player.path.npos || !Is(m, player, u"Engine.LocalPlayer"))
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
                    else if (Is(m, *effect, u"OurEngine.OurUberPostProcessEffect"))
                    {
                        how.colors = Field<bool>(m, *effect, u"bEnableColorCorrections"), how.film_tones = Field<bool>(m, *effect, u"bEnableHDRTonemapper");
                        how.bloom = Field<bool>(m, *effect, u"bEnableBloom"), how.blur = Field<bool>(m, *effect, u"bEnableDOF");
                        how.wet = Field<bool>(m, *effect, u"ShouldApplyWetLensTexture");
                        how.shadows = Field<Vector>(m, *effect, u"SceneShadows"), how.high = Field<Vector>(m, *effect, u"SceneHighLights");
                        how.middle = Field<Vector>(m, *effect, u"SceneMidTones");
                        how.less_color = std::clamp(Field<float>(m, *effect, u"SceneDesaturation"), 0.0f, 1.0f);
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
        for (const auto& [on, what] : { std::pair(&how.film_tones, "film tones"), std::pair(&how.bloom, "bloom"), std::pair(&how.blur, "blur of what is out of focus"), std::pair(&how.wet, "drops on the lens") })
        {
            if (*on)
                trouble(std::string("a step of the last picture is not drawn yet: ") + what), *on = false;
        }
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
