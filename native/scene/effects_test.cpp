// The last steps to the picture and fog in layers: what their shaders are told, with things that are made here (no game data). The numbers for the
// monastery are those that the reference build gave the console's graphics chip there.

#include "finish.h"
#include "fog.h"
#include "thrown_shadow.h"

#include "test_words.h"

#include <algorithm>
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
        cls("FXAA3PostProcess", effect, ""), cls("BlurEffect", effect, ""), cls("MaterialEffect", effect, "one: Material"), cls("Material", root, "");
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
        words.Usual(), words.Structure("Tint", "byte: B G R A");
        t.Class("OurUberPostProcessEffect", m.Import("Engine", "PostProcessEffect"),
            words("flag: bEnableColorCorrections bEnableHDRTonemapper bEnableBloom bEnableDOF ShouldApplyWetLensTexture Vector: SceneShadows SceneHighLights SceneMidTones "
                  "real: SceneDesaturation DarkeningStrength DarkeningSize FalloffExponent BlurKernelSize MaxNearBlurAmount MaxFarBlurAmount FocusInnerRadius FocusDistance BlurBloomKernelSize BloomScale BloomThreshold "
                  "BloomScreenBlendThreshold byte: FocusType Vector: FocusPosition Tint: BloomTint"));
        return m.Finish();
    }

    std::array<float, 4> Times(const std::array<float, 4>& v, const Matrix& by)
    {
        std::array<float, 4> out{};
        for (size_t c = 0; c < 4; c++)
            for (size_t r = 0; r < 4; r++)
                out[c] += v[r] * by.m[r][c];
        return out;
    }

    void Shadows()
    {
        const ShadowBounds box{ { 200, 20, -30 }, { 10, 20, 5 }, 23 };
        const auto space = SpaceOfShadow({ { 0, 0, 0 }, 500 }, box);
        Expect(space.has_value() && space->from == Vector{} && space->ratio >= 1, "a thing before a lamp throws a shadow");
        float left = 9, right = -9, low = 9, high = -9, nearest = 9, farthest = -9;
        for (int i = 0; i < 8; i++)
        {
            const Vector p{ box.middle.x + (i & 1 ? 10.0f : -10.0f), box.middle.y + (i & 2 ? 20.0f : -20.0f), box.middle.z + (i & 4 ? 5.0f : -5.0f) };
            const auto at = Times({ p.x, p.y, p.z, 1 }, space->thrower);
            left = std::min(left, at[0] / at[3]), right = std::max(right, at[0] / at[3]), low = std::min(low, at[1] / at[3]), high = std::max(high, at[1] / at[3]);
            nearest = std::min(nearest, at[2] / at[3]), farthest = std::max(farthest, at[2] / at[3]);
        }
        const auto about = [](float a, float b) { return std::abs(a - b) < 1e-3f; };
        Expect(about(right - left, 2) && about(high - low, 2) && std::abs(left + 1) < 0.05f && std::abs(low + 1) < 0.05f, "the picture is just as wide as the thing, though the original does not put it quite in the middle");
        Expect(nearest >= -1e-3f && nearest < 0.01f && about(farthest, 1) && space->depth > 0, "and as deep");
        const auto close = SpaceOfShadow({ { 195, 20, -30 }, 500 }, box), inside = SpaceOfShadow({ box.middle, 500 }, box);
        Expect(close && about(close->from.x, 200 - 1.1f * 23) && about(close->from.y, 20), "a lamp in the thing counts as farther away");
        Expect(!SpaceOfShadow({ { 0, 0, 0 }, 500 }, { { 200, 0, 0 }, {}, 0 }), "what has no size throws none");
        static_cast<void>(inside);

        ShadowSize size = SizeOfShadow(*space, 23, 800, 300, 0, 0, 0);
        Expect(size.shown && size.width == 64 && size.height <= size.width, "how sharp a shadow is");
        Expect(!SizeOfShadow(*space, 23, 800, 5000, 0, 0, 0).shown && SizeOfShadow(*space, 23, 800, 1, 0, 0, 0).width == 512 && SizeOfShadow(*space, 23, 800, 1, 0, 128, 0).width == 64, "far away there is none, and near by there is a limit");
        Expect(Near(ShadowBias(size), 0.096f), "the thing itself stays out of it");
        Expect(size.strength > 1.0f / 256 && Near(ShadowBias(size, true), 0.096f * 0.6f), "less so in the shadow of a whole room");

        // A lamp that shines along y, onto everything up to 400 away
        RoomLamp lamp;
        lamp.from_lamp.m = { { { 0, 0, 1, 0 }, { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 10, 20, 30, 1 } } }, lamp.to_lamp = lamp.from_lamp.Inverse(), lamp.reach = 400;
        const ShadowSpace cone = SpaceOfCone(lamp, 0.5f);
        const auto from_lamp = [](const ShadowSpace& by, const Vector& p) { // as the shaders get it: from the lamp
            const auto at = Times({ p.x, p.y, p.z, 1 }, by.thrower);
            return Vector{ at[0] / at[3], at[1] / at[3], at[3] > 0 ? at[2] / at[3] : -1 };
        };
        const float wide = 100 * std::tan(0.5f);
        const Vector middle = from_lamp(cone, { 0, 100, 0 }), edge = from_lamp(cone, { wide, 100, 0 }), far_end = from_lamp(cone, { 0, 400, 0 });
        Expect(cone.whole && cone.ratio == 1 && Near(cone.from.x, 10) && Near(cone.from.z, 30), "the cone of a spot begins at the lamp");
        Expect(about(middle.x, 0) && about(middle.y, 0) && about(std::abs(edge.x) + std::abs(edge.y), 1) && about(far_end.z, 1) && std::abs(cone.depth - 400) < 0.5f, "and fills the picture as far as it reaches");
        Expect(from_lamp(cone, { 0, -100, 0 }).z < 0, "there is nothing behind it");
        const auto around = SpacesAround(lamp, 32);
        int missed = 0;
        for (int i = 0; i < 200; i++)
        {
            const Vector p{ std::sin(i * 1.7f) * 150, std::cos(i * 2.9f) * 150, std::sin(i * 0.37f + 1) * 150 };
            missed += std::ranges::none_of(around, [&](const ShadowSpace& one) {
                const Vector at = from_lamp(one, p);
                return at.z >= 0 && at.z <= 1 && std::abs(at.x) <= 1 && std::abs(at.y) <= 1;
            });
        }
        Expect(missed == 0, "six pictures hold everything around a lamp");

        // A place in the world, seen by an eye, comes to the same dot as from the lamp itself
        const Vector eye{ 50, -300, 40 }, place{ 205, 30, -28 };
        Matrix look, lens;
        look.m = { { { 1, 0, 0, 0 }, { 0, 0, 1, 0 }, { 0, 1, 0, 0 }, { 0, 0, 0, 1 } } }, lens.m = { { { 1.2f, 0, 0, 0 }, { 0, 2, 0, 0 }, { 0, 0, 0.999f, 1 }, { 0, 0, -9.99f, 0 } } };
        const Matrix all = look * lens;
        const auto seen = Times({ place.x - eye.x, place.y - eye.y, place.z - eye.z, 1 }, all);
        const auto dot = Times({ seen[0], seen[1], seen[3], 1 }, FromScreenToShadow(*space, size, lens, all.Inverse(), eye)), straight = Times({ place.x, place.y, place.z, 1 }, space->thrower);
        const float x = (kShadowEdge + 0.5f + float(size.width) * (straight[0] / straight[3] + 1) / 2) / kShadowPicture, y = (kShadowEdge + 0.5f + float(size.height) * (1 - straight[1] / straight[3]) / 2) / kShadowPicture;
        Expect(about(dot[0] / dot[3], x) && about(dot[1] / dot[3], y) && about(dot[2] / dot[3], straight[2] / straight[3] / space->depth), "from the screen into the shadow's picture");
    }
}

int main()
try
{
    Shadows();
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

    // What the original gave its shaders in a recorded frame of the prison (5224): sharp at 400, blurred and shining
    {
        Finish how;
        how.colors = how.blur = how.bloom = true;
        Softness& soft = how.soft;
        soft.distance = 400, soft.inner_radius = 300, soft.falloff = 4, soft.bloom_scale = 0;
        const CompiledShader last = Wants({ { "PackedParameters", 1 }, { "MinMaxBlurClamp", 1 }, { "LowResTexturePixelSize", 1 }, { "BloomTintAndScreenBlendThreshold", 1 } });
        Constants out;
        how.Fill(last, out, 1280, 720);
        const auto& v = out.values;
        Expect(Near(v[0], { 400, 0.00333333f, 4, 0 }) && Near(v[1], { 1, 1, 0.00078125f, 0.00138889f }) && Near(v[2], { 0, 0.00416667f, 0, 0 }) && v[3] == Color{ 0, 0, 0, 10 }, "the prison's last step");
        const auto alike = [](const std::vector<BlurTap>& taps, float dot, const std::vector<BlurTap>& wanted) { // to the six digits that were written down
            return std::ranges::equal(taps, wanted, [&](const BlurTap& a, const BlurTap& b) { return std::abs(a.weight - b.weight) < 1e-6f && std::abs(a.along * dot - b.along) < 1e-7f; });
        };
        Expect(BlurRadius(3, 1280) == 0.75f && BlurRadius(100, 1280) == 16 && BlurRadius(16, 640) == 2, "how far a blur reaches");
        Expect(alike(BlurTaps(0.75f, 1), 1 / 320.0f, { { 0.721941f, -0.00106014f }, { 0.278059f, 0.00349751f } }), "what is out of focus along a line");
        Expect(alike(BlurTaps(BlurRadius(16, 1280), 1), 1 / 320.0f, { { 0.0930779f, -0.0102944f }, { 0.301303f, -0.00439792f }, { 0.38092f, 0.00146497f }, { 0.188424f, 0.00733952f }, { 0.0362755f, 0.0132659f } }), "what shines");
        const std::vector<BlurTap> none = BlurTaps(0, 2);
        Expect(none.size() == 2 && none[0].weight == 1 && none[0].along == 0 && none[1].weight == 0 && none[1].along == 2 && BlurTaps(99, 1).size() == 16, "no blur, and the most there is");
        using Passes = std::vector<std::pair<float, float>>;
        Expect(BloomPasses(16) == Passes{ { 16, 1 } } && BloomPasses(64) == Passes{ { 64, 1 } } && BloomPasses(72) == Passes{ { 64, 1 }, { 64, 2 } } && BloomPasses(400) == Passes{ { 64, 1 }, { 64, 2 }, { 64, 4 }, { 64, 8 } } &&
                   BloomPasses(0) == Passes{ { 0, 1 } }, "how often it is blurred");
        Expect(TapPlaces({ { 1, 2 }, { 3, 4 }, { 5, 6 } }) == std::vector<Color>{ { 1, 2, 4, 3 }, { 5, 6, 0, 0 } }, "two places in each number of the corners");
        Expect(soft.Focus({}, { 1, 0, 0 }) == std::pair(400.0f, 300.0f), "sharp at a distance");
        soft.on_place = true, soft.place = { 10, 50, 7 };
        Expect(soft.Focus({ 0, 30, 0 }, { 0, 1, 0 }) == std::pair(20.0f, 300.0f) && soft.Focus({ 0, 150, 0 }, { 0, 1, 0 }) == std::pair(0.0f, 200.0f) && soft.Focus({ 0, 950, 0 }, { 0, 1, 0 }) == std::pair(0.0f, 0.0001f),
            "at a place, also one behind the lens");
    }

    // The colors of film with the numbers of the main menu in a recorded frame (1285)
    {
        Finish how;
        how.high = { 1.1f, 0.9f, 0.8f }, how.middle = { 1.3f, 1.2f, 1.2f }, how.less_color = 0.2f;
        const std::vector<uint32_t> colors = how.FilmTones();
        Expect(colors.size() == 4096 && colors[0] == 0 && colors[15] == 0xe0ec2 && colors[7 + 16 * 8 + 256 * 9] == 0xa9865c && colors[3 + 16 * 12 + 256] == 0x26cd32 && colors[4095] == 0xffffeb, "the menu's colors");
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
    // On what is seen through: draws 1567 to 1572 of the same picture, whose places are counted from the eye
    const CompiledShader thing = Wants({ { "FogDistanceScale", 1 }, { "FogExtinctionDistance", 1 }, { "FogInScattering", 4 }, { "FogStartDistance", 1 }, { "FogMinHeight", 1 }, { "FogMaxHeight", 1 }, { "bUseExponentialHeightFog", 1 } });
    Constants on, off;
    off.values.fill({ 9, 9, 9, 9 });
    FogOf(m, eye).FillThing(thing, on, true), FogOf(m, eye).FillThing(thing, off, false);
    const auto &a = on.values, &b = off.values;
    const float z = eye.z;
    Expect(Near(a[0], { -0.0014434f, -0.000721562f, 0, 0 }) && a[1] == Color{ 1e8f, 1e8f, FLT_MAX, FLT_MAX } && Near(a[2], { -0.00383017f, -0.00383017f, -0.00418254f, 0 }) && Near(a[3], { -0.00365398f, -0.00412914f, -0.00437865f, 0 }) &&
               a[4] == Color{ 0, 0, 0, 1 } && a[6] == Color{} && Near(a[7], { z - 262144, z - 483.852f, z, z }) && Near(a[8], { z - 483.852f, z + 2741.148f, z, z }) && a[9][0] == 0,
           "fog on what is seen through");
    Expect(b[0] == Color{} && b[1] == Color{ FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX } && b[2] == Color{ 0, 0, 0, 1 } && b[5] == b[2] && b[6] == Color{} && b[7] == b[6] && b[8] == b[6] && b[9][0] == 0, "no fog on what does not take it");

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
    yes(uber, u"bEnableColorCorrections") = yes(uber, u"bEnableBloom") = true, tint(uber, u"BloomTint", 255, 128, 0), real(uber, u"SceneDesaturation") = 7, real(uber, u"DarkeningSize") = 3;
    Field<Vector>(m, uber, u"SceneMidTones") = { 1, 2, 3 }, real(camera, u"FadeAmount") = 2;
    Expect(!FinishOf(m, hear).colors && !FinishOf(m, hear).smooth && troubles.empty(), "effects that are not shown in the game");
    yes(uber, u"bShowInGame") = yes(smooth, u"bShowInGame") = yes(other, u"bShowInGame") = true;
    Finish how = FinishOf(m, hear);
    const Softness& soft = how.soft;
    Expect(!soft.on_place && soft.bloom_scale == 0 && Near({ soft.bloom_tint.x, soft.bloom_tint.y, soft.bloom_tint.z, 0 }, { 1, 0.2195197f, 0, 0 }), "how it shines");
    Expect(how.colors && how.smooth && how.bloom && how.less_color == 1 && how.dark_edges_size == 3 && how.middle.y == 2 && how.over == Color{} && how.scale == Color{ 1, 1, 1, 1 }, "a player's effects");
    Expect(troubles.size() == 1 && troubles[0].find("Engine.BlurEffect") != std::string::npos, "what is not drawn yet is told");
    // A material over the whole picture counts only if it comes before the other effects
    ScriptObject &edges = make(u"Engine.MaterialEffect"), &paint = make(u"Engine.Material");
    in(edges, u"Material") = &paint, yes(edges, u"bShowInGame") = true;
    reinterpret_cast<ScriptObject**>(effects.data)[2] = &edges, troubles.clear();
    how = FinishOf(m, hear);
    Expect(how.over_scene.empty() && troubles.size() == 1, "a material after the other effects is not drawn yet");
    reinterpret_cast<ScriptObject**>(effects.data)[0] = &edges, reinterpret_cast<ScriptObject**>(effects.data)[2] = &uber, troubles.clear();
    how = FinishOf(m, hear);
    Expect(how.over_scene == std::vector<ScriptObject*>{ &paint } && how.colors && troubles.empty(), "a material over the scene");
    reinterpret_cast<ScriptObject**>(effects.data)[0] = &uber, reinterpret_cast<ScriptObject**>(effects.data)[2] = &other;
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
