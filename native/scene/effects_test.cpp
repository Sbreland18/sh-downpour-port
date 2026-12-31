// The last steps to the picture and fog in layers: what their shaders are told, with things that are made here (no game data). The numbers for the
// monastery are those that the reference build gave the console's graphics chip there.

#include "finish.h"
#include "fog.h"

#include "test_words.h"

#include <cfloat>
#include <cmath>
#include <cstdio>

namespace
{
    using namespace TestPackage;
    using namespace Native::Scene;

    int g_failures = 0;
    void Expect(bool good, const char* what)
    {
        if (!good)
            g_failures++, std::printf("not so: %s\n", what);
    }
    bool Near(float a, float b) { return std::abs(a - b) <= 1e-5f * std::max(1.0f, std::abs(b)); }
    bool Near(const Color& a, const Color& b) { return Near(a[0], b[0]) && Near(a[1], b[1]) && Near(a[2], b[2]) && Near(a[3], b[3]); }

    // A shader that wants all of these, one after the other
    CompiledShader Wants(std::initializer_list<std::pair<std::string_view, uint16_t>> names)
    {
        CompiledShader shader;
        uint16_t at = 0;
        for (const auto& [name, registers] : names)
            shader.places.push_back({ name, { at, uint16_t(registers * 16), 0 } }), at = uint16_t(at + registers * 16);
        return shader;
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual();
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        t.Class("Object", 0, words("one: Outer"), root);
        words.Structure("Tint", "byte: B G R A");
        cls("HeightFogComponent", root, "flag: bAttached bEnabled real: Height Density LightBrightness Tint: LightColor real: ExtinctionDistance StartDistance FogNearPower FogClipDistance");
        cls("PostProcessChain", root, "things: Effects");
        const int32_t effect = cls("PostProcessEffect", root, "flag: bShowInGame");
        cls("FXAA3PostProcess", effect, ""), cls("BlurEffect", effect, "");
        cls("LocalPlayer", root, "one: PlayerPostProcess Actor"), cls("PlayerController", root, "one: PlayerCamera");
        cls("Camera", root, "flag: bEnableFading bEnableColorScaling Tint: FadeColor real: FadeAmount Vector: ColorScale");
        return m.Finish();
    }
    std::vector<uint8_t> More()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        Words words{ t, {} };
        words.Usual();
        t.Class("OurUberPostProcessEffect", m.Import("Engine", "PostProcessEffect"),
            words("flag: bEnableColorCorrections bEnableHDRTonemapper bEnableBloom bEnableDOF ShouldApplyWetLensTexture Vector: SceneShadows SceneHighLights SceneMidTones "
                  "real: SceneDesaturation DarkeningStrength DarkeningSize"));
        return m.Finish();
    }
}

int main()
try
{
    // The last picture
    {
        Finish how;
        Expect(how.ShaderKind() == "FOurUberPostProcessPixelShader00000", "a picture as it is");
        how.colors = how.film_tones = true;
        Expect(how.ShaderKind() == "FOurUberPostProcessPixelShader01001", "colors and film tones");
        how.film_tones = false, how.wet = how.blur = true, how.bloom = true;
        Expect(how.ShaderKind() == "FOurUberPostProcessPixelShader11110", "the others");

        const CompiledShader shader = Wants({ { "SceneShadowsAndDesaturation", 1 }, { "SceneInverseHighLights", 1 }, { "SceneMidTones", 1 }, { "SceneScaledLuminanceWeights", 1 }, { "GammaColorScaleAndInverse", 1 },
            { "GammaOverlayColor", 1 }, { "OverlayColor", 1 }, { "CoordTransform", 1 }, { "BorderDarkeningParams", 1 } });
        how.high = { 0.3f, 0.3f, 0.3f }, how.middle = { 1.1f, 1.1f, 1.1f }, how.less_color = 0.25f, how.dark_edges = 0.5f, how.dark_edges_size = 2;
        Constants out;
        how.Fill(shader, out);
        const auto& v = out.values;
        Expect(Near(v[0], { 0, 0, 0, 0.75f }) && Near(v[1], { 3.333333f, 3.333333f, 3.333333f, 0 }) && Near(v[2], { 1.1f, 1.1f, 1.1f, 0 }) && Near(v[3], { 0.075f, 0.1475f, 0.0275f, 0 }), "the monastery's tones");
        Expect(Near(v[4], { 1, 1, 1, 0.4545454f }) && v[5] == Color{} && v[6] == Color{} && v[7] == Color{ 1, 1, 1, 1 } && v[8] == Color{ 2, 0.5f, 0, 0 }, "and its curve");
        how.over = { 1, 0.5f, 0, 0.75f }, how.scale = { 1, 2, 0, 1 }, how.gamma = 0, how.Fill(shader, out);
        Expect(Near(v[4], { 0.25f, 0.5f, 0.0001f, 10000 }) && Near(v[5], { 3, 0.75f, 0, 0 }) && v[6] == how.over, "a camera that fades to a color");
        const auto ramp = ScreenRamp();
        const auto both = [&](size_t i, uint32_t value) { return ramp[i] == (value << 20 | value << 10 | value); };
        Expect(both(0, 0) && both(32, 66) && both(64, 194) && both(128, 463) && both(192, 742) && both(255, 1023), "the curve of the television");
    }

    // The two layers of the monastery, from where the traced picture was seen
    const CompiledShader corners = Wants({ { "ScreenPositionScaleBias", 1 }, { "FogMinHeight", 1 }, { "FogMaxHeight", 1 }, { "ScreenToWorld", 3 } });
    const CompiledShader pixels = Wants({ { "FogDistanceScale", 1 }, { "FogExtinctionDistance", 1 }, { "FogInScattering", 4 }, { "FogStartDistance", 1 }, { "FogNearPower", 1 }, { "FogMinStartDistance", 1 }, { "FogClipDistance", 1 } });
    const std::array<Color, 3> ways{ Color{ 1, 2, 3, 0 }, Color{ 4, 5, 6, 0 }, Color{ 7, 8, 9, 0 } };
    const auto monastery = [&](const Fog& fog) {
        Constants c, p;
        fog.Fill(corners, c, pixels, p, ways);
        const auto &a = c.values, &b = p.values;
        return fog.Count() == 2 && fog.CornerKind() == "THeightFogVertexShader<4>" && fog.PixelKind() == "THeightFogPixelShader<4>" && a[0] == Color{ 0.5f, -0.5f, 0.5f, 0.5f } && Near(a[1], { -262144, -483.852f, 0, 0 }) &&
               Near(a[2], { -483.852f, 2741.148f, 0, 0 }) && a[3] == ways[0] && a[5] == ways[2] && Near(b[0], { -0.0014434f, -0.000721562f, 0, 0 }) && b[1] == Color{ 1e8f, 1e8f, FLT_MAX, FLT_MAX } &&
               Near(b[2], { -0.00383017f, -0.00383017f, -0.00418254f, 0 }) && Near(b[3], { -0.00365398f, -0.00412914f, -0.00437865f, 0 }) && b[4] == Color{ 0, 0, 0, 1 } && b[5] == b[4] && b[6] == Color{} &&
               Near(b[7], { 0.005f, 1, 0.0025f, 0.0025f }) && b[8][0] == 0 && b[9][0] == 524288;
    };
    const auto light = [](float r, float g, float b, float strength) { const auto one = [&](float x) { return float(std::pow(double(x) / 255, 2.2)) * strength; }; return Vector{ one(r), one(g), one(b) }; };
    Fog::Layer low, high;
    low.height = 1402, low.density = 0.001f, low.end = 1e8f, low.near_power = 0.005f, low.light = light(49, 49, 51, 0.1f);
    high.height = 4627, high.density = 0.0005f, high.end = 1e8f, high.near_power = 1, high.light = light(35, 37, 38, 0.2f);
    const Vector eye{ -11134.304f, 41981.36f, 1885.852f };
    Expect(monastery(Fog({ low, high }, eye)) && monastery(Fog({ high, low }, eye)), "the fog of the monastery");
    {
        const auto look = [&](std::vector<float> heights, float from, Color to, float clip = 0, float start = 0) {
            std::vector<Fog::Layer> layers;
            for (const float h : heights)
                layers.push_back({ .height = h, .start = start, .near_power = 3, .clip = clip, .light = {} });
            const Fog fog(layers, { 0, 0, from });
            Constants c, p;
            fog.Fill(corners, c, pixels, p, ways);
            for (size_t i = 0; i < std::min(heights.size(), size_t(4)); i++)
                to[i] -= from;
            return Near(c.values[2], to) && p.values[7][0] == 1 && p.values[8][0] == std::max(start, 0.0f) && p.values[9][0] == (clip == 0 ? 524288.0f : std::min(clip, 131076.0f));
        };
        Expect(look({ 10, 40, 20, 30 }, 25, { 10, 20, 40, 30 }), "those below the eye come first, from the ground up; then those above, from the sky down");
        Expect(look({ 10, 40, 20, 30, 50 }, 0, { 50, 40, 30, 20 }) && look({ 10, 40, 20, 30, 50 }, 60, { 20, 30, 40, 50 }), "the four highest");
        Expect(look({ 10, 40, 20, 30 }, 0, { 40, 30, 20, 10 }, 100, 7) && look({ 10 }, 0, { 10 }, 1e9f, 5) && look({ 10 }, 0, { 10 }, 0, -5), "where it starts and ends");
        const Fog one({ low }, eye), none({}, eye);
        Expect(one.Count() == 1 && one.PixelKind() == "THeightFogPixelShader<1>" && one.CornerKind() == "THeightFogVertexShader<1>" && none.Count() == 0, "a single layer has shaders of its own");
    }

    // From the things of a level
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurEngine", More() } })
    {
        auto package = Package::Parse(bytes, error);
        if (!package || !program.Add(name, std::move(*package), error))
            return std::printf("FAIL: %s\n", error.c_str()), 1;
    }
    ObjectWorld world(program);
    ScriptMachine m(program, world);
    const auto make = [&](const char16_t* cls) -> ScriptObject& { return *m.Use(m.MakeObject(program.Find(cls), nullptr, u"", nullptr)); };
    const auto real = [&](ScriptObject& o, const char16_t* name) -> float& { return Field<float>(m, o, name); };
    const auto yes = [&](ScriptObject& o, const char16_t* name) -> bool& { return Field<bool>(m, o, name); };
    const auto in = [&](ScriptObject& o, const char16_t* name) -> ScriptObject*& { return Field<ScriptObject*>(m, o, name); };
    const auto tint = [&](ScriptObject& o, const char16_t* name, uint8_t r, uint8_t g, uint8_t b) {
        const Members c = Inside(m, o, name);
        c.Get<uint8_t>(u"R") = r, c.Get<uint8_t>(u"G") = g, c.Get<uint8_t>(u"B") = b;
    };
    for (int i = 0; i < 4; i++) // two that are there, one that is off and one that no actor has
    {
        ScriptObject& fog = make(u"Engine.HeightFogComponent");
        yes(fog, u"bEnabled") = i != 2, yes(fog, u"bAttached") = i != 3;
        const Fog::Layer& like = i == 0 ? low : high;
        real(fog, u"Height") = like.height, real(fog, u"Density") = like.density, real(fog, u"ExtinctionDistance") = like.end, real(fog, u"FogNearPower") = like.near_power;
        real(fog, u"LightBrightness") = i == 0 ? 0.1f : 0.2f, i == 0 ? tint(fog, u"LightColor", 49, 49, 51) : tint(fog, u"LightColor", 35, 37, 38);
    }
    Expect(monastery(FogOf(m, eye)), "the fog of a level");

    std::vector<std::string> troubles;
    const auto hear = [&](const std::string& what) { troubles.push_back(what); };
    Expect(FinishOf(m, hear).ShaderKind() == Finish{}.ShaderKind() && troubles.empty(), "without a player");
    ScriptObject &player = make(u"Engine.LocalPlayer"), &chain = make(u"Engine.PostProcessChain"), &uber = make(u"OurEngine.OurUberPostProcessEffect"), &smooth = make(u"Engine.FXAA3PostProcess"),
                 &other = make(u"Engine.BlurEffect"), &who = make(u"Engine.PlayerController"), &camera = make(u"Engine.Camera");
    ScriptArray& effects = Field<ScriptArray>(m, chain, u"Effects");
    for (ScriptObject* const one : { &uber, &smooth, &other, static_cast<ScriptObject*>(nullptr) })
    {
        InsertInArray(ElementOf(m, chain, u"Effects"), effects, effects.count, 1);
        reinterpret_cast<ScriptObject**>(effects.data)[effects.count - 1] = one;
    }
    in(player, u"PlayerPostProcess") = &chain, in(player, u"Actor") = &who, in(who, u"PlayerCamera") = &camera;
    yes(uber, u"bEnableColorCorrections") = yes(uber, u"bEnableBloom") = true, real(uber, u"SceneDesaturation") = 7, real(uber, u"DarkeningSize") = 3;
    Field<Vector>(m, uber, u"SceneMidTones") = { 1, 2, 3 }, real(camera, u"FadeAmount") = 2;
    Expect(!FinishOf(m, hear).colors && !FinishOf(m, hear).smooth && troubles.empty(), "effects that are not shown in the game");
    yes(uber, u"bShowInGame") = yes(smooth, u"bShowInGame") = yes(other, u"bShowInGame") = true;
    Finish how = FinishOf(m, hear);
    Expect(how.colors && how.smooth && !how.bloom && how.less_color == 1 && how.dark_edges_size == 3 && how.middle.y == 2 && how.over == Color{} && how.scale == Color{ 1, 1, 1, 1 }, "a player's effects");
    Expect(troubles.size() == 2 && troubles[0].find("Engine.BlurEffect") != std::string::npos && troubles[1].find("bloom") != std::string::npos, "what is not drawn yet is told");
    yes(camera, u"bEnableFading") = yes(camera, u"bEnableColorScaling") = true, tint(camera, u"FadeColor", 255, 51, 0), Field<Vector>(m, camera, u"ColorScale") = { 1, 0.5f, 2 };
    how = FinishOf(m, hear);
    Expect(Near(how.over, { 1, 0.2f, 0, 1 }) && how.scale == Color{ 1, 0.5f, 2, 1 }, "and those of the camera");

    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}
catch (const std::exception& e)
{
    std::printf("FAIL: %s\n", e.what());
    return 1;
}
