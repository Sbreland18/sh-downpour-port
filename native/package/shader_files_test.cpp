// Reads files with shaders that are made here (no game data): the shaders of a package and of the file for all, their code, materials' values, and damage.

#include "shader_code.h"
#include "test_shaders.h"

#include <cstdio>
#include <optional>
#include <random>

namespace
{
    using namespace Native;
    using namespace TestShaders;

    int g_failures = 0;
    void Expect(bool good, const char* what)
    {
        if (!good)
            g_failures++, std::printf("not so: %s\n", what);
    }
    bool Refused(const std::function<void()>& what, std::string_view why)
    {
        try
        {
            what();
        }
        catch (const FormatError& e)
        {
            return std::string_view(e.what()).find(why) != std::string_view::npos;
        }
        return false;
    }

    constexpr const char* kCorners = "TBasePassVertexShaderFNoLightMapPolicyFNoDensityPolicy";
    constexpr const char* kPixels = "TBasePassPixelShaderFNoLightMapPolicyNoSkyLight";
    constexpr const char* kShape = "FLocalVertexFactory";

    // `wrong` makes one thing of it impossible.
    std::vector<uint8_t> Shaders(Writer& w, int wrong)
    {
        Bytes& b = w.b;
        b.U8(wrong == 1 ? 3 : 2), b.U32(1), w.name(kCorners), b.U32(1);
        b.U32(1), w.name(kPixels); // the code that is packed
        b.U32(2);
        w.PutIdentity(1), b.U16(0), b.U16(0), b.U16(0), b.U16(4);
        w.PutIdentity(2), b.U16(1), b.U16(0), b.U16(2), b.U16(wrong == 2 ? 5 : 3);
        b.U32(2);
        for (const std::vector<uint8_t>& plain : { std::vector<uint8_t>{ 1, 2, 3, 4 }, std::vector<uint8_t>{ 5, 6, 7, 8, 9 } })
        {
            const std::vector<uint8_t> packed = Packed(plain);
            b.U32(uint32_t(plain.size()) + (wrong == 3)), b.U32(uint32_t(packed.size())), Put(b, packed);
        }
        b.U32(4);
        w.material = [&] { b.U32(1), b.U32(3), w.Place(800, 16), b.U32(1), b.U32(4), w.Place(816, 12); };
        w.Shader(kCorners, 1, false, {}, wrong == 4 ? "FNoShape" : kShape);
        w.material = [&] { b.U32(0), b.U32(0), b.U32(2), b.U32(0), w.Place(3, 1, 3), b.U32(1), w.Place(4, 1, 4), b.U32(1), b.U32(0), w.Place(5, 1, 5); };
        w.Shader(kPixels, 2, true, {});
        w.Shader("FScreenPixelShader", 3, true, { 9, 8, 7 });
        w.Shader("FMadeUpShader", 4, true, {});
        return b.data;
    }

    std::vector<uint8_t> ForAll(int wrong = 0)
    {
        Bytes b;
        Writer w{ b, [&](const std::string& text) { b.Text(text); } };
        b.U32(0x47534D42), b.U32(wrong == 9 ? 755 : 756), b.U32(0);
        return Shaders(w, wrong);
    }

    // The values of a material: one inside another, so that every kind is there
    void Value(Writer& w, const std::string& kind, const std::function<void()>& rest) { w.name("FMaterialUniformExpression" + kind), rest(); }

    void Choices(Writer& w)
    {
        Bytes& b = w.b;
        w.PutIdentity(50);
        b.U32(1), w.name("Wet"), b.U32(1), b.U32(0), w.PutIdentity(51);
        b.U32(1), w.name("Parts"), b.U32(1), b.U32(0), b.U32(0), b.U32(1), b.U32(1), w.PutIdentity(52);
        b.U32(1), w.name("Bumps"), b.U8(2), b.U32(0), w.PutIdentity(53);
        b.U32(1), w.name("Ground"), b.U32(uint32_t(-1)), b.U32(0), w.PutIdentity(54);
    }

    std::vector<uint8_t> InPackage(int wrong = 0)
    {
        std::vector<uint8_t> file;
        uint32_t start = 0;
        for (int round = 0; round < 2; round++) // the first tells where the object is
        {
            TestPackage::Maker m;
            const int32_t object = m.Add("ShaderCache", "Shaders", 0);
            Bytes& b = m.Data(object);
            Writer w{ b, [&](const std::string& text) { m.PutName(b, text); }, start };
            b.U32(0), w.name(wrong == 10 ? "Size" : "None");
            Shaders(w, wrong);
            b.U32(1), w.name(kShape), b.U32(2);
            b.U32(1), Choices(w), b.U32(756), b.U32(wrong == 11);
            const size_t end = w.Begin();
            w.Listed({ { "FScreenPixelShader", uint8_t(3) } });
            b.U32(1), w.Listed({ { kCorners, uint8_t(1) }, { kPixels, uint8_t(2) } }), w.name(kShape);
            w.PutIdentity(50), b.Text("Stone"), Choices(w);
            const auto constant = [&](float v) { Value(w, "Constant", [&] { Real(b, v), Real(b, 0), Real(b, 0), Real(b, 1), b.U8(1); }); };
            const auto time = [&] { Value(w, "Time", [] {}); };
            b.U32(3); // colors
            Value(w, "VectorParameter", [&] { w.name("Tint"), Real(b, 1), Real(b, 2), Real(b, 3), Real(b, 4); });
            Value(w, "AppendVector", [&] { time(), constant(3), b.U32(1); });
            Value(w, wrong == 12 ? "Guess" : "FoldedMath", [&] { constant(1), constant(2), b.U8(wrong == 13 ? 5 : 2); });
            b.U32(8); // numbers
            Value(w, "ScalarParameter", [&] { w.name("Depth"), Real(b, 5); });
            Value(w, "Sine", [&] { Value(w, "RealTime", [] {}), b.U32(wrong == 14 ? 2 : 1); });
            Value(w, "Clamp", [&] { time(), constant(0), constant(1); });
            Value(w, "Min", [&] { time(), Value(w, "Max", [&] { time(), constant(1); }); });
            Value(w, "Fmod", [&] { Value(w, "Periodic", time), constant(1); });
            Value(w, "SquareRoot", [&] { Value(w, "Floor", time); });
            Value(w, "Ceil", [&] { Value(w, "Frac", time); });
            Value(w, "Abs", time);
            b.U32(2); // textures
            Value(w, "Texture", [&] { b.U32(1); });
            Value(w, "TextureParameter", [&] { w.name("Skin"), b.U32(0); });
            b.U32(0), b.U32(0), b.U32(0);
            b.U32(wrong == 15 ? 1 : 2);
            w.End(end);
            if (wrong == 16)
                b.U8(0);
            file = m.Finish();
            std::string error;
            const auto package = Package::Parse(file, error);
            if (!package)
                throw FormatError(error);
            start = package->Exports().at(0).offset;
        }
        return file;
    }
    ShaderCache Read(std::vector<uint8_t> file)
    {
        std::string error;
        const auto package = Package::Parse(std::move(file), error);
        if (!package)
            throw FormatError(error);
        return ReadShaderCache(*package, package->Exports().at(0));
    }

    void Check(const ShaderCache& cache)
    {
        Expect(cache.shaders.size() == 3 && cache.left_out == 1, "three shaders, and one of a kind that nobody knows");
        const auto code = [&](uint8_t identity) { const auto c = cache.Code(Identity(identity)); return std::vector<uint8_t>(c.begin(), c.end()); };
        Expect(code(1) == std::vector<uint8_t>{ 1, 2, 3, 4 } && code(2) == std::vector<uint8_t>{ 7, 8, 9 } && code(3) == std::vector<uint8_t>{ 9, 8, 7 } && code(8).empty(), "the code of each");
        const CompiledShader& corners = cache.shaders.at(Identity(1));
        const CompiledShader& pixels = cache.shaders.at(Identity(2));
        Expect(corners.kind == kCorners && !corners.for_pixels && corners.instructions == 5 && corners.shape == kShape && pixels.for_pixels && pixels.shape.empty(), "what they are");
        const ShaderPlace* const world = corners.FindForShape("LocalToWorld");
        const ShaderPlace* const eye = corners.Find("CameraWorldPos");
        Expect(world && world->first == 0 && world->count == 16 && eye && eye->first % 16 == 0 && !corners.Find("LocalToWorld") && !corners.Find("Nothing"), "where values go");
        Expect(corners.numbers.size() == 1 && corners.numbers[0].value == 3 && corners.numbers[0].place.first == 800 && corners.colors.size() == 1 && corners.colors[0].place.count == 12 && corners.textures.empty(), "a material's values for corners");
        Expect(pixels.textures.size() == 2 && pixels.textures[1].place.extra == 4 && pixels.cubes.size() == 1 && pixels.Find("TwoSidedSign") && !pixels.Find("UNUSED"), "a material's values for pixels");
    }

    // A shader for the console's chip: 6 words of instructions, one fixed value, a loop
    std::vector<uint8_t> Code(bool pixels, int wrong = 0)
    {
        Bytes b;
        const uint32_t kFront = 144;
        b.U32(wrong == 1 ? 0x102A0E00 : 0x102A1100 + !pixels), b.U32(kFront), b.U32(wrong == 2 ? 400 : 40), b.U32(0), b.U32(0), b.U32(88), b.U32(28);
        b.U32(16), b.U32(wrong == 3 ? 20 : 24), b.U32(1u << 18), b.U32(3u << 8), b.U32(0), b.U32(2u << 5);
        if (pixels)
            b.U32(0), b.U32(17), b.U32(0x250), b.U32(0x1A1); // texture 0 in register 2, color 1 in 1
        else
            b.U32(1), b.U32(2), b.U32(0), b.U32(99), b.U32(0x0007), b.U32(wrong == 4 ? 0x1F009 : 0x15009), b.U32(0x50), b.U32(0xA1);
        b.data.resize(88);
        for (int i = 0; i < 5; i++)
            b.U32(0);
        b.U32((pixels ? wrong == 5 ? 3u : 259u : 3u) << 16 | 4), b.U32(0), b.U32(0);
        b.U32(uint32_t(8992 + (wrong == 6 ? 200 : 4)) << 16 | 1), b.U32(0x010203), b.U32(0);
        b.data.resize(kFront);
        for (const float v : { 1.0f, 2.0f, 3.0f, 4.0f })
            Real(b, v);
        for (uint32_t i = 0; i < 6; i++)
            b.U32(100 + i);
        return b.data;
    }

    template <class F>
    void Damage(const std::vector<uint8_t>& good, size_t from, int times, F&& read, const char* what)
    {
        std::mt19937 random(7);
        int other = 0;
        for (int i = 0; i < times; i++)
        {
            std::vector<uint8_t> bad = good;
            bad[from + random() % (bad.size() - from)] = uint8_t(random());
            if (i % 8 == 0)
                bad.resize(from + random() % (bad.size() - from));
            try
            {
                read(std::move(bad));
            }
            catch (const FormatError&)
            {
            }
            catch (const std::exception& e)
            {
                std::printf("%s\n", e.what()), other++;
            }
        }
        Expect(other == 0, what);
    }
}

int main()
try
{
    Check(ReadGlobalShaders(ForAll()));
    const ShaderCache cache = Read(InPackage());
    Check(cache);
    Expect(cache.materials.size() == 1, "one material");
    const MaterialShaders& stone = cache.materials.at(0);
    using E = UniformExpression;
    Expect(stone.name == u"Stone" && stone.material == Identity(50) && stone.shaders.at("FScreenPixelShader") == Identity(3) && stone.shapes.at(kShape).at(kPixels) == Identity(2), "its shaders");
    Expect(stone.choices.switches.at(0).on && !stone.choices.switches.at(0).chosen && stone.choices.masks.at(0).parts == std::array{ true, false, false, true } && stone.choices.normals.at(0).packing == 2 && stone.choices.layers.at(0).weight_map == -1, "its choices");
    Expect(stone.pixel_colors.size() == 3 && stone.pixel_colors[0].name == u"Tint" && stone.pixel_colors[0].value[2] == 3 && stone.pixel_colors[1].option == 1 && stone.pixel_colors[2].kind == E::Folded && stone.pixel_colors[2].parts.at(1).value[0] == 2, "its colors");
    Expect(stone.pixel_numbers.size() == 8 && stone.pixel_numbers[0].value[0] == 5 && stone.pixel_numbers[1].option == 1 && stone.pixel_numbers[2].parts.size() == 3 && stone.pixel_numbers[3].parts.at(1).kind == E::Larger, "its numbers");
    Expect(stone.pixel_textures.size() == 2 && stone.pixel_textures[0].option == 1 && stone.pixel_textures[1].name == u"Skin" && stone.pixel_cubes.empty(), "its pictures");
    MaterialChoices other = stone.choices;
    other.switches[0].chosen = true, other.masks[0].identity = {};
    Expect(SameChoices(stone.choices, other), "who chose does not matter");
    other.layers[0].weight_map = 0;
    Expect(!SameChoices(stone.choices, other), "another choice");

    const std::pair<int, const char*> both[] = { { 1, "another machine" }, { 2, "inside its block" }, { 3, "the code of shaders" }, { 4, "shape that is not known" } };
    for (const auto& [wrong, why] : both)
        Expect(Refused([&] { ReadGlobalShaders(ForAll(wrong)); }, why) && Refused([&] { Read(InPackage(wrong)); }, why), why);
    Expect(Refused([] { ReadGlobalShaders(ForAll(9)); }, "not a file"), "a file of another version");
    const std::pair<int, const char*> alone[] = { { 10, "stored values" }, { 11, "another version" }, { 12, "not known: FMaterialUniformExpressionGuess" }, { 13, "way to reckon" }, { 14, "neither yes nor no" }, { 15, "another machine" }, { 16, "ends at" } };
    for (const auto& [wrong, why] : alone)
        Expect(Refused([&] { Read(InPackage(wrong)); }, why), why);

    { // what a material's own object says
        for (const bool instance : { false, true })
        {
            TestPackage::Maker m;
            Bytes& b = m.Data(m.Add("Material", "Stone", 0));
            Writer w{ b, [&](const std::string& text) { m.PutName(b, text); } };
            b.U32(0xEE), b.U32(1), b.Text("too long"), b.U32(1), b.U32(1), b.U32(2), b.U32(9), w.PutIdentity(50), b.U32(1);
            b.U32(2), b.U32(1), b.U32(uint32_t(-2));
            for (int i = 0; i < 6; i++)
                b.U32(i);
            b.U32(1), b.U32(0), b.U32(0), b.U32(0), b.U32(0), b.U32(4);
            if (instance)
                Choices(w);
            std::string error;
            const auto package = Package::Parse(m.Finish(), error);
            const MaterialFile file = ReadMaterialFile(*package, package->Data(package->Exports()[0]), 4, instance);
            Expect(file.identity == Identity(50) && file.pictures == std::vector<ObjectReference>{ 1, -2 } && file.choices.has_value() == instance, "a material's own object");
            Expect(!instance || SameChoices(*file.choices, stone.choices), "and its choices");
        }
    }

    { // the code
        const ShaderCode pixels = ReadShaderCode(Code(true)), corners = ReadShaderCode(Code(false));
        Expect(pixels.for_pixels && pixels.instructions.size() == 6 && pixels.instructions[5] == 105 && pixels.targets == 17 && pixels.position_register == 3, "a shader for pixels");
        Expect(pixels.passed == std::vector<ShaderCode::Passed>{ { CornerValue::Texture, 0, 2 }, { CornerValue::Color, 1, 1 } }, "what it is given");
        Expect(!corners.for_pixels && corners.fetches.size() == 2 && corners.fetches[1].instruction == 9 && corners.fetches[1].what == CornerValue::Texture && corners.fetches[1].which == 1, "a shader for corners");
        Expect(corners.passed == std::vector<ShaderCode::Passed>{ { CornerValue::Texture, 0, 0 }, { CornerValue::Color, 1, 1 } }, "what it gives");
        for (const ShaderCode* const c : { &pixels, &corners })
            Expect(c->fixed.size() == 1 && c->fixed[0].place == 3 && c->fixed[0].value == std::array{ 1.0f, 2.0f, 3.0f, 4.0f } && c->loops.size() == 1 && c->loops[0].place == 1 && c->loops[0].value == 0x010203, "fixed values and loops");
        const std::pair<int, const char*> all[] = { { 1, "not a compiled" }, { 2, "cut off" }, { 3, "whole instructions" }, { 5, "outside the shader's registers" }, { 6, "loop that no shader has" } };
        for (const auto& [wrong, why] : all)
            Expect(Refused([&] { ReadShaderCode(Code(true, wrong)); }, why), why);
        Expect(Refused([] { ReadShaderCode(Code(false, 4)); }, "not known"), "a value of a corner that is not known");
        Damage(Code(false), 0, 20000, [](const std::vector<uint8_t>& bad) { ReadShaderCode(bad); }, "damaged code is refused");
    }

    Expect(!ShaderParameterNames("FMadeUpShader") && ShaderParameterNames("FNULLPixelShader") == "" && ShapeParameterNames("FNoShape").empty(), "names of nothing");
    Damage(ForAll(), 0, 4000, [](const std::vector<uint8_t>& bad) { ReadGlobalShaders(bad); }, "damaged files are refused");
    Damage(InPackage(), 200, 4000, [](std::vector<uint8_t> bad) { Read(std::move(bad)); }, "damaged packages are refused");
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}
catch (const std::exception& e)
{
    std::printf("FAIL: %s\n", e.what());
    return 1;
}
