// Meshes, their stored light and materials for a graphics card, from a package that is made here (no game data).

#include "drawn_meshes.h"
#include "materials.h"
#include "poses.h"

#include "test_shaders.h"
#include "test_words.h"

#include <cmath>
#include <cstdio>
#include <random>

namespace
{
    using namespace TestPackage;
    using namespace Native::Scene;
    using TestShaders::Real;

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

    void Reals(Bytes& b, std::initializer_list<float> all)
    {
        for (const float v : all)
            Real(b, v);
    }
    void Junk(Bytes& b, uint32_t bytes) { b.data.insert(b.data.end(), bytes, 0xCD); }
    void Values(Bytes& b, uint32_t size, uint32_t count) { b.U32(size), b.U32(count), Junk(b, size * count); }

    constexpr const char* kPixels = "TBasePassPixelShaderFNoLightMapPolicyNoSkyLight";

    struct Made
    {
        Maker m;
        TestPackage::Builder build{ m };

        std::vector<uint8_t> Finish(uint32_t start)
        {
            const int32_t root = m.Add("Class", "Object", 0);
            Types t{ m, build, root };
            Words words{ t, {} };
            words.Usual();
            words.Structure("ScalarParameterValue", "name: ParameterName real: ParameterValue"), words.Structure("VectorParameterValue", "name: ParameterName LinearColor: ParameterValue");
            words.Structure("TextureParameterValue", "name: ParameterName one: ParameterValue");
            t.Class("Object", 0, words("one: Outer"), root);
            const int32_t surface = t.Class("Material", root, words("byte: BlendMode LightingModel flag: TwoSided TwoSidedSeparatePass bIsMasked bCastLitTranslucencyShadowAsMasked bDisableDepthTest bAllowFog bUsedWithDecals bUsesDistortion bUseOneLayerDistortion"));
            const int32_t instance = t.Class("MaterialInstance", root, words("one: Parent flag: bHasStaticPermutationResource"));
            const int32_t constant = t.Class("MaterialInstanceConstant", instance, words("list-ScalarParameterValue: ScalarParameterValues list-VectorParameterValue: VectorParameterValues list-TextureParameterValue: TextureParameterValues"));
            const int32_t component = t.Class("StaticMeshComponent", root, {});
            const int32_t picture = t.Class("Texture2D", root, {});
            const auto start_of = [&](Bytes& b, const char* name, const char* type, uint32_t size) { m.PutName(b, name), m.PutName(b, type), b.U32(size), b.U32(0); };
            const auto thing = [&](int32_t of, const char* name) -> std::pair<int32_t, Bytes&> {
                const int32_t object = m.AddOf(of, name, 0);
                m.Data(object).U32(0);
                return { object, m.Data(object) };
            };
            const int32_t bricks = thing(picture, "Bricks").first, tiles = thing(picture, "Tiles").first;
            m.PutName(m.Data(bricks), "None"), m.PutName(m.Data(tiles), "None");

            const auto [stone, s] = thing(surface, "Stone");
            for (const char* const flag : { "TwoSided", "TwoSidedSeparatePass", "bIsMasked" })
                start_of(s, flag, "BoolProperty", 0), s.U8(1);
            m.PutName(s, "None");
            s.U32(0), s.U32(0), s.U32(0);
            TestShaders::Writer w{ s, [&](const std::string& text) { m.PutName(s, text); } };
            w.PutIdentity(50), s.U32(0), s.U32(2), s.U32(uint32_t(bricks)), s.U32(0), Junk(s, 24), s.U32(0), s.U32(0);
            const auto [bare, none] = thing(surface, "Bare"); // nobody has shaders for it
            start_of(none, "TwoSided", "BoolProperty", 0), none.U8(1), m.PutName(none, "None");
            none.U32(0), none.U32(0), none.U32(0);
            TestShaders::Writer{ none, {} }.PutIdentity(60);
            none.U32(0), none.U32(0), Junk(none, 24), none.U32(0), none.U32(0);

            const auto [wet, x] = thing(constant, "Wet");
            start_of(x, "Parent", "ObjectProperty", 4), x.U32(uint32_t(stone));
            Bytes list;
            list.U32(1);
            start_of(list, "ParameterName", "NameProperty", 8), m.PutName(list, "depth");
            start_of(list, "ParameterValue", "FloatProperty", 4), Real(list, 9), m.PutName(list, "None");
            start_of(x, "ScalarParameterValues", "ArrayProperty", uint32_t(list.data.size())), x.Add(list);
            list.data.clear(), list.U32(1);
            start_of(list, "ParameterName", "NameProperty", 8), m.PutName(list, "Skin");
            start_of(list, "ParameterValue", "ObjectProperty", 4), list.U32(uint32_t(tiles)), m.PutName(list, "None");
            start_of(x, "TextureParameterValues", "ArrayProperty", uint32_t(list.data.size())), x.Add(list);
            m.PutName(x, "None");
            const auto [lost, l] = thing(constant, "Lost");
            m.PutName(l, "None");

            for (int wrong = 0; wrong < 4; wrong++)
                Mesh(("Rock" + std::to_string(wrong)).c_str(), wrong, stone);
            const int32_t skin = t.Class("SkeletalMesh", root, words("flag: bHasVertexColors"));
            for (int wrong = 0; wrong < 5; wrong++)
                Skin(skin, ("Man" + std::to_string(wrong)).c_str(), wrong, stone);
            for (const int kind : { 0, 1, 2, 3 })
            {
                Bytes& b = thing(component, ("Part" + std::to_string(kind)).c_str()).second;
                m.PutName(b, "None");
                b.U32(1), b.U32(1), b.U32(uint32_t(tiles)), b.U32(0), b.U32(uint32_t(kind));
                if (kind)
                    b.U32(1), Junk(b, 16);
                if (kind == 1)
                {
                    b.U32(0), b.U32(0), b.U32(1), b.U32(8), b.U32(0), b.U32(0x01020304), b.U32(0x05060708);
                    Reals(b, { 1, 2, 3, 4, 5, 6, 7, 8, 9 });
                    b.U32(0), b.U32(1), b.U32(4), b.U32(0), b.U32(0x090A0B0C);
                }
                if (kind == 2)
                {
                    for (int i = 0; i < 3; i++)
                        b.U32(uint32_t(i == 1 ? 0 : tiles)), Reals(b, { float(i), 0, 0 });
                    Reals(b, { 0.5f, 0.25f, 0.125f, 0 });
                }
                b.U8(1), b.U32(4), b.U32(1), b.U32(4), b.U32(1), b.U32(0x80102030);
            }

            const int32_t cache = m.Add("ShaderCache", "Shaders", 0);
            Bytes& c = m.Data(cache);
            TestShaders::Writer to{ c, [&](const std::string& text) { m.PutName(c, text); }, start };
            c.U32(0), to.name("None"), c.U8(2), c.U32(0), c.U32(0), c.U32(1);
            to.material = [&] { c.U32(2), c.U32(0), to.Place(16, 16), c.U32(1), to.Place(4 * 8, 8), c.U32(1), c.U32(0), to.Place(16 * 3, 12), c.U32(1), c.U32(0), to.Place(1, 1, 1), c.U32(0); };
            to.Shader(kPixels, 2, true, { 1, 2, 3 });
            c.U32(0), c.U32(1);
            const auto choices = [&] { to.PutIdentity(50), c.U32(0), c.U32(0), c.U32(0), c.U32(0); };
            choices(), c.U32(756), c.U32(0);
            const size_t end = to.Begin();
            to.Listed({ { "FScreenPixelShader", uint8_t(9) } }); // which is not there
            c.U32(1), to.Listed({ { kPixels, uint8_t(2) } }), to.name("FLocalVertexFactory");
            to.PutIdentity(50), c.Text("Stone"), choices();
            const auto value = [&](const char* kind) { to.name(std::string("FMaterialUniformExpression") + kind); };
            c.U32(1), value("VectorParameter"), to.name("Tint"), Reals(c, { 1, 2, 3, 4 });
            c.U32(5), value("ScalarParameter"), to.name("Depth"), Real(c, 5), value("Time"), value("RealTime"), value("Time"), value("ScalarParameter"), to.name("Other"), Real(c, 6);
            c.U32(1), value("TextureParameter"), to.name("Skin"), c.U32(0);
            c.U32(0), c.U32(0), c.U32(0), c.U32(2);
            to.End(end);
            return m.Finish();
        }

        // Two bones, of which the second is 5 along x from the first, which is turned a quarter round z; two groups of three corners, each with a triangle
        void Skin(int32_t cls, const char* name, int wrong, int32_t material)
        {
            const int32_t object = m.AddOf(cls, name, 0);
            Bytes& b = m.Data(object);
            b.U32(0);
            m.PutName(b, "bHasVertexColors"), m.PutName(b, "BoolProperty"), b.U32(0), b.U32(0), b.U8(1);
            m.PutName(b, "None");
            Reals(b, { 1, 2, 3, 4, 5, 6, 7 }), b.U32(1), b.U32(uint32_t(material)), Junk(b, 24);
            b.U32(2);
            Junk(b, 12), Reals(b, { 0, 0, std::sqrt(0.5f), std::sqrt(0.5f), 10, 0, 0 }), Junk(b, 4), b.U32(0), Junk(b, 4);
            Junk(b, 12), Reals(b, { 0, 0, 0, 2, 5, 0, 0 }), Junk(b, 4), b.U32(wrong == 1 ? 1 : 0), Junk(b, 4);
            Junk(b, 4), b.U32(1);
            const auto sections = [&](uint32_t parts) {
                b.U32(parts);
                for (uint32_t i = 0; i < parts; i++)
                    b.U16(i), b.U16(i), b.U32(i * 3), b.U16(1), b.U8(0);
            };
            sections(2);
            b.U32(2), b.U32(6);
            for (const uint32_t i : { 0, 2, 1, 3, wrong == 2 ? 0 : 5, 4 })
                b.U16(i);
            b.U32(1), b.U16(0);
            const auto groups = [&] {
                b.U32(2);
                for (uint32_t i = 0; i < 2; i++)
                    b.U32(i * 3), b.U32(1), Junk(b, 61), b.U32(1), Junk(b, 68), b.U32(1), b.U16(1 - i), b.U32(1), b.U32(2), b.U32(4);
            };
            groups();
            b.U32(0), b.U32(6), b.U32(2), b.U8(0), b.U8(1), b.U32(0), b.U32(2), b.U32(3), b.U32(0), Junk(b, 3);
            b.U32(1), b.U32(1), b.U32(0), b.U32(1), Reals(b, { 100, 200, 300, 7, 8, 9 }), b.U32(16 + 4 + 4), b.U32(6);
            for (uint32_t i = 0; i < 6; i++)
            {
                b.U32(0x01020304), b.U32(0xFF0080FF), b.U32(wrong == 3 ? 1 : 0), b.U32(0x000000FF);
                b.U32(i == 1 ? 0x001FFBFFu : i == 2 ? 0x00000400u : i == 3 ? 0x7FC00000u : 0u), b.U16(0x3C00), b.U16(0x3800);
            }
            b.U32(4), b.U32(wrong == 4 ? 5 : 6);
            for (uint32_t i = 0; i < (wrong == 4 ? 5u : 6u); i++)
                b.U32(0x11223344 + i);
            b.U32(1), b.U32(1), Junk(b, 8), b.U32(1), Junk(b, 8), b.U32(1), b.U16(3), sections(1), groups(), b.U32(1), b.U8(0), b.U8(0);
        }

        // Three corners with two sets of places on pictures, and one triangle
        void Mesh(const char* name, int wrong, int32_t material)
        {
            const int32_t object = m.Add("StaticMesh", name, 0);
            Bytes& b = m.Data(object);
            b.U32(0);
            m.PutName(b, "Other"), m.PutName(b, "BoolProperty"), b.U32(0), b.U32(0), b.U8(1);
            m.PutName(b, "Place"), m.PutName(b, "StructProperty"), b.U32(4), b.U32(0), m.PutName(b, "Vector"), Junk(b, 4);
            m.PutName(b, "LightMapCoordinateIndex"), m.PutName(b, "IntProperty"), b.U32(4), b.U32(0), b.U32(1);
            m.PutName(b, "None");
            Reals(b, { 1, 2, 3, 4, 5, 6, 7 }), b.U32(0), Values(b, 32, 1), Values(b, 8, 1), b.U32(18), b.U32(1);
            b.U32(0), b.U32(2), b.U32(2), b.U32(0), Junk(b, 2);
            b.U32(1), b.U32(uint32_t(material)), b.U32(1), b.U32(1), b.U32(0), b.U32(0), b.U32(wrong == 1 ? 2 : 1), b.U32(0), b.U32(2), b.U32(4), b.U32(1), Junk(b, 8), b.U8(0);
            b.U32(12), b.U32(3), b.U32(12), b.U32(3);
            for (float i = 0; i < 3; i++)
                Reals(b, { i, i + 0.5f, 9 });
            b.U32(2), b.U32(16), b.U32(3), b.U32(0), b.U32(16), b.U32(wrong == 2 ? 2 : 3);
            for (uint32_t i = 0; i < (wrong == 2 ? 2u : 3u); i++)
                b.U32(0x01020304 + i), b.U32(0xFF0080FF), b.U16(0x3C00), b.U16(0xC000), b.U16(0x3800 + i), b.U16(0);
            b.U32(4), b.U32(3), b.U32(4), b.U32(3);
            for (uint32_t i = 0; i < 3; i++)
                b.U32(0x11223344 + i);
            b.U32(3), b.U32(2), b.U32(3), b.U16(0), b.U16(2), b.U16(wrong == 3 ? 3 : 1), Values(b, 16, 0);
        }
    };

    UniformExpression Value(UniformExpression::Kind kind, std::vector<UniformExpression> parts = {}, int32_t option = 0)
    {
        UniformExpression e;
        e.kind = kind, e.parts = std::move(parts), e.option = option;
        return e;
    }
    UniformExpression Number(float x, float y = 0, float z = 0, float w = 0)
    {
        UniformExpression e;
        e.value = { x, y, z, w };
        return e;
    }
}

int main()
try
{
    std::string error;
    uint32_t start = 0;
    std::vector<uint8_t> file;
    for (int round = 0; round < 2; round++) // the first tells where the shaders are
    {
        file = Made{}.Finish(start);
        const auto package = Package::Parse(file, error);
        if (!package)
            return std::printf("FAIL: %s\n", error.c_str()), 1;
        start = package->Exports().back().offset;
    }
    ScriptProgram program;
    auto package = Package::Parse(file, error);
    if (!package || !program.Add(u"Engine", std::move(*package), error))
        return std::printf("FAIL: %s\n", error.c_str()), 1;
    ObjectWorld world(program);
    ScriptMachine m(program, world);
    const auto thing = [&](const char16_t* name) -> ScriptObject& {
        ScriptObject* const o = world.Find(std::u16string(u"Engine.") + name);
        if (!o)
            throw FormatError("a thing of the test is not there");
        return *m.Use(o);
    };

    Expect(SmallNumber(0x3C00) == 1 && SmallNumber(0xC000) == -2 && SmallNumber(1) == std::ldexp(1.0f, -24) && SmallNumber(0x7C00) == 65536 && SmallNumber(0) == 0, "numbers of 16 bits");
    const DrawnMesh rock = ReadDrawnMesh(m, thing(u"Rock0"));
    Expect(rock.middle.y == 2 && rock.half.x == 4 && rock.radius == 7 && rock.light_set == 1 && rock.levels.size() == 1, "a mesh");
    const DrawnLevel& level = rock.levels.at(0);
    Expect(level.corners == 3 && level.places.at(2).y == 2.5f && level.along.at(0) == std::array<uint8_t, 4>{ 4, 3, 2, 1 } && level.away.at(0) == std::array<uint8_t, 4>{ 0xFF, 0x80, 0, 0xFF }, "its corners");
    Expect(level.picture_sets == 2 && level.picture_places.size() == 6 && level.picture_places[0] == std::array{ 1.0f, -2.0f } && level.picture_places[1] == std::array{ 0.5f, 0.0f }, "places on pictures");
    Expect(level.colors.size() == 3 && level.colors[0] == std::array<uint8_t, 4>{ 0x22, 0x33, 0x44, 0x11 } && level.order == std::vector<uint16_t>{ 0, 2, 1 }, "colors and triangles");
    Expect(level.parts.size() == 1 && level.parts[0].material == &thing(u"Stone") && !level.parts[0].throws_shadow && level.parts[0].triangles == 1 && level.parts[0].number == 4, "its part");
    Expect(Refused([&] { ReadDrawnMesh(m, thing(u"Rock1")); }, "triangles that it does not have"), "too many triangles");
    Expect(Refused([&] { ReadDrawnMesh(m, thing(u"Rock2")); }, "do not fit together"), "too few corners");
    Expect(Refused([&] { ReadDrawnMesh(m, thing(u"Rock3")); }, "corner that its mesh does not have"), "a corner that is not there");
    Expect(Refused([&] { ReadDrawnMesh(m, ScriptObject{}); }, "in no package"), "a mesh of nowhere");

    const auto as_seen = [](const BoneAtom& bone, const Vector& place) { return Carried(bone, { {}, place, 1 }).place; };
    const DrawnMesh man = ReadDrawnSkin(m, thing(u"Man0"));
    const auto near = [](const Vector& a, const Vector& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) < 0.0001f; };
    Expect(man.middle.y == 2 && man.radius == 7 && man.levels.size() == 1 && man.to_bones.size() == 2, "a mesh with bones");
    Expect(near(as_seen(man.to_bones.at(0), { 10, 0, 0 }), {}) && near(as_seen(man.to_bones.at(1), { 10, 5, 0 }), {}) && near(as_seen(man.to_bones.at(1), { 10, 7, 0 }), { 2, 0, 0 }), "places as its bones see them");
    const DrawnLevel& body = man.levels.at(0);
    Expect(body.corners == 6 && body.along.at(1) == std::array<uint8_t, 4>{ 4, 3, 2, 1 } && body.weights.at(5) == std::array<uint8_t, 4>{ 255, 0, 0, 0 } && body.picture_places.at(5) == std::array{ 1.0f, 0.5f }, "its corners");
    Expect(near(body.places.at(1), { 1, 1, 0 }) && near(body.places.at(2), { -1, 0, 0 }) && near(body.places.at(3), { 0, 0, 1 }) && body.size.y == 200 && body.start.z == 9, "their places, packed");
    Expect(body.colors.size() == 6 && body.colors[0] == std::array<uint8_t, 4>{ 0x22, 0x33, 0x44, 0x11 } && body.order == std::vector<uint16_t>{ 0, 2, 1, 3, 5, 4 }, "their colors, and the triangles");
    Expect(body.parts.size() == 2 && body.parts[0].material == &thing(u"Stone") && !body.parts[1].material && body.parts[1].lowest == 3 && body.parts[1].highest == 5 && body.groups == std::vector<std::vector<uint16_t>>{ { 1 }, { 0 } }, "its parts");
    for (const auto& [name, why] : { std::pair(u"Man1", "before the one that carries it"), std::pair(u"Man2", "corner that its part does not have"), std::pair(u"Man3", "bone of another group"), std::pair(u"Man4", "colors of corners") })
        Expect(Refused([&] { ReadDrawnSkin(m, thing(name)); }, why), why);

    for (const char16_t* const name : { u"Part0", u"Part1", u"Part2" })
    {
        const auto levels = ReadComponentLevels(m, thing(name));
        Expect(levels.size() == 1 && levels[0].shadow_pictures.size() == 1 && levels[0].shadow_corners.empty() && levels[0].colors == std::vector<std::array<uint8_t, 4>>{ { 0x10, 0x20, 0x30, 0x80 } }, "what a component has");
        Expect(levels.at(0).light.kind == name[4] - u'0', "its kind of light");
    }
    const Native::Scene::StoredLight corners = ReadComponentLevels(m, thing(u"Part1")).at(0).light, pictures = ReadComponentLevels(m, thing(u"Part2")).at(0).light;
    Expect(corners.with_direction.size() == 1 && corners.with_direction[0] == std::array<uint8_t, 8>{ 2, 3, 4, 1, 6, 7, 8, 5 } && corners.plain.size() == 1 && corners.strength[2].z == 9, "light on corners");
    Expect(pictures.pictures[0] == &thing(u"Tiles") && !pictures.pictures[1] && pictures.strength[2].x == 2 && pictures.scale[1] == 0.25f && pictures.start[0] == 0.125f, "light on pictures");
    Expect(Refused([&] { ReadComponentLevels(m, thing(u"Part3")); }, "kind that is not known"), "light of another kind");
    Expect(ReadComponentLevels(m, ScriptObject{}).empty(), "a component of nowhere");

    Materials materials(m);
    const Material& stone = materials.Of(&thing(u"Stone"));
    Expect(stone.trouble.empty() && stone.shaders.size() == 1 && stone.two_sided && stone.holes && stone.apart && !stone.through && stone.pictures.size() == 2 && !stone.pictures[1], "a material");
    const Material& wet = materials.Of(&thing(u"Wet"));
    Expect(wet.base == stone.base && wet.shaders == stone.shaders && &wet == &materials.Of(&thing(u"Wet")), "one that is made from it");
    Expect(materials.Of(&thing(u"Bare")).trouble == "no package has shaders for it" && !materials.Of(&thing(u"Bare")).apart, "one without shaders");
    Expect(materials.Of(&thing(u"Lost")).trouble == "no material behind it" && materials.Of(nullptr).trouble == "the engine's default material is not there", "nothing behind it");
    {
        ScriptObject& usual = *world.Create(program.Find(u"Engine.Material"), u"EngineMaterials.DefaultMaterial");
        Materials others(m);
        Expect(others.Of(&thing(u"Lost")).base == &usual && others.Of(nullptr).worn == &usual, "the engine's default material where there is none");
    }
    const Material::Found found = wet.Find(kPixels, "FLocalVertexFactory");
    Expect(found.shader && !wet.Find(kPixels, "FOther").shader && !wet.Find("FScreenPixelShader", "").shader && !wet.Find("FOther", "").shader, "its shaders");
    if (!found.shader)
        return 1;
    const MaterialMoment now{ 2.5f, 7 };
    std::array<Color, 6> constants{};
    materials.Fill(found, wet, now, constants);
    Expect(constants[1] == Color{ 9, 2.5f, 7, 2.5f } && constants[2] == Color{ 6, 0, 0, 0 } && constants[3] == Color{ 1, 2, 3, 0 }, "its values");
    materials.Fill(found, stone, now, constants);
    Expect(constants[1][0] == 5, "the usual value");
    const UniformExpression& skin = found.list->pixel_textures.at(0);
    Expect(materials.PictureOf(skin, wet) == &thing(u"Tiles") && materials.PictureOf(skin, stone) == &thing(u"Bricks") && !materials.PictureOf(Value(UniformExpression::Texture, {}, 7), stone), "its pictures");

    using enum UniformExpression::Kind;
    const auto worth = [&](const UniformExpression& e) { return materials.Worth(e, stone, now); };
    const UniformExpression a = Number(-1.5f, 2.25f, 4, -3), b = Number(2, -1, 0.5f, 0);
    const std::pair<UniformExpression, Color> all[] = {
        { a, { -1.5f, 2.25f, 4, -3 } }, { Value(Time), { 2.5f, 0, 0, 1 } }, { Value(RealTime), { 7, 0, 0, 1 } }, { Value(Sine, { Number(0) }), { 0, 0, 0, 1 } }, { Value(Sine, { Number(0) }, 1), { 1, 0, 0, 1 } },
        { Value(SquareRoot, { Number(9) }), { 3, 0, 0, 1 } }, { Value(Folded, { a, b }, 0), { 0.5f, 1.25f, 4.5f, -3 } }, { Value(Folded, { a, b }, 1), { -3.5f, 3.25f, 3.5f, -3 } },
        { Value(Folded, { a, b }, 2), { -3, -2.25f, 2, -0.0f } }, { Value(Folded, { a, b }, 3), { -0.75f, -2.25f, 8, -3 / 1e-5f } }, { Value(Folded, { a, b }, 4), { -3.25f, -3.25f, -3.25f, -3.25f } },
        { Value(Periodic, { a }), { 0.5f, 0.25f, 0, 0 } }, { Value(Fraction, { a }), { 0.5f, 0.25f, 0, 0 } }, { Value(Floor, { a }), { -2, 2, 4, -3 } }, { Value(Ceiling, { a }), { -1, 3, 4, -3 } },
        { Value(Absolute, { a }), { 1.5f, 2.25f, 4, 3 } }, { Value(Append, { a, b }, 2), { -1.5f, 2.25f, 2, -1 } }, { Value(Smaller, { a, b }), { -1.5f, -1, 0.5f, -3 } }, { Value(Larger, { a, b }), { 2, 2.25f, 4, 0 } },
        { Value(Remainder, { a, Number(1, 2, 3, 2) }), { -0.5f, 0.25f, 1, -1 } }, { Value(Clamp, { a, Number(0, 0, 0, 0), Number(1, 1, 5, 1) }), { 0, 1, 4, 0 } },
    };
    {
        UniformExpression tint = Value(ColorParameter);
        tint.name = u"MeshEmitterVertexColor", tint.value = { 1, 2, 3, 4 };
        const std::pair<std::u16string_view, Color> given[] = { { u"other", {} }, { u"meshemittervertexcolor", { 5, 6, 7, 8 } } };
        MaterialMoment with = now;
        with.given = given;
        Expect(worth(tint) == Color{ 1, 2, 3, 4 } && materials.Worth(tint, stone, with) == Color{ 5, 6, 7, 8 }, "what a particle says in place of the material");
    }
    for (const auto& [e, result] : all)
        Expect(worth(e) == result, ("a step of the calculation: " + std::to_string(e.kind) + " " + std::to_string(e.option)).c_str());

    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}
catch (const std::exception& e)
{
    std::printf("FAIL: %s\n", e.what());
    return 1;
}
