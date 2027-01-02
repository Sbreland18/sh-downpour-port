// Meshes, their stored light and materials for a graphics card, from a package that is made here (no game data).

#include "drawn_ground.h"
#include "drawn_water.h"
#include "drawn_marks.h"
#include "drawn_meshes.h"
#include "fields.h"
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
            words.Structure("Plane", "real: W X Y Z"), words.Structure("Matrix", "Plane: XPlane YPlane ZPlane WPlane");
            t.Class("Object", 0, words("one: Outer"), root);
            const int32_t surface = t.Class("Material", root, words("byte: BlendMode LightingModel flag: bUsedWithFogVolumes TwoSided TwoSidedSeparatePass bIsMasked bCastLitTranslucencyShadowAsMasked bDisableDepthTest bAllowFog bUsedWithDecals bUsesDistortion bUseOneLayerDistortion bUsesPartialPostProcess bOverwriteDestTargetAlpha things: Expressions"));
            t.Class("MaterialExpressionVectorParameter", root, words("name: ParameterName LinearColor: DefaultValue")), t.Class("MaterialExpressionScalarParameter", root, words("name: ParameterName real: DefaultValue"));
            t.Class("MaterialExpressionTextureSampleParameter", root, words("name: ParameterName one: Texture"));
            t.Class("TerrainMaterial", root, words("one: Material"));
            const int32_t ground = t.Class("Terrain", root, words("Vector: DrawScale3D Location real: TesselationDistanceScale whole: StaticLightingResolution flag: bMorphingEnabled bUseWorldOriginTextureUVs"));
            const int32_t piece = t.Class("TerrainComponent", root, words("whole: TrueSectionSizeX TrueSectionSizeY Matrix: LocalToWorld"));
            const int32_t pool = t.Class("FluidSurfaceComponent", root, words("real: GridSpacingLowRes LightingContrast FluidHeightScale GPUTessellationFactor Matrix: LocalToWorld"));
            t.Class("DecalComponent", root, words("Vector: HitLocation HitNormal HitTangent HitBinormal real: Width Height TileX TileY OffsetX OffsetY FarPlane flag: bProjectOnTerrain"));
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
            // Ground: its heights and places, how much of things is where, its pictures of that, and two materials for what lies together
            for (const bool whole : { true, false })
            {
                Bytes& land = thing(ground, whole ? "Land" : "Moor").second;
                m.PutName(land, "None");
                land.U32(2), Junk(land, 4), land.U32(2), Junk(land, 2), land.U32(1), land.U32(3), Junk(land, 3), land.U32(2), land.U32(uint32_t(tiles)), land.U32(uint32_t(bricks));
                land.U32(2);
                for (uint32_t i = 0; whole && i < 2; i++)
                {
                    land.U32(0), land.U32(0), land.U32(0);
                    TestShaders::Writer{ land, {} }.PutIdentity(i ? 50 : 60);
                    land.U32(0), land.U32(1), land.U32(uint32_t(i ? bricks : tiles)), Junk(land, 24), land.U32(0), land.U32(0);
                    land.U32(0), land.U32(2), land.U32(0), land.U32(2 + i), land.U32(1), Junk(land, 16), Junk(land, 16);
                }
            }
            Bytes& lit = thing(piece, "Square").second; // three lists that only the game's own checks need, and its light
            m.PutName(lit, "None");
            lit.U32(1), Junk(lit, 12), lit.U32(1), Junk(lit, 37), lit.U32(0), lit.U32(2), lit.U32(0);
            for (int i = 0; i < 3; i++)
                lit.U32(uint32_t(i == 1 ? 0 : bricks)), Reals(lit, { float(i), 0, 0 });
            Reals(lit, { 0.5f, 0.25f, 0.125f, 0 });

            Bytes& pond = thing(pool, "Pond").second; // only its light
            m.PutName(pond, "None");
            pond.U32(2), pond.U32(0);
            for (int i = 0; i < 3; i++)
                pond.U32(uint32_t(i == 1 ? 0 : bricks)), Reals(pond, { float(i), 0, 0 });
            Reals(pond, { 1, 2, 0.25f, 0 });

            // Walls: a side that is seen from both, one that nobody sees and a plain one, and what shows them
            const int32_t walls = t.Class("Model", root, {}), shows = t.Class("ModelComponent", root, {});
            for (uint32_t wrong = 0; wrong < 6; wrong++) // 1 is not wrong, but shows both zones
            {
                const auto [tower, b] = thing(walls, ("Tower" + std::to_string(wrong)).c_str());
                m.PutName(b, "None");
                Junk(b, 28), Values(b, 12, 1), Values(b, 12, 2), b.U32(64), b.U32(3);
                for (uint32_t i = 0; i < 3; i++)
                    Junk(b, 20), b.U32(wrong == 2 ? 3 : i), b.U32(i == 0 ? 0 : 4 + i * 4), Junk(b, 24), b.U8(2), b.U8(1), b.U8(4), b.U8(0), Junk(b, 8);
                b.U32(0), b.U32(3);
                for (const uint32_t flags : { 0x100u, 0x04000000u, 0u })
                    b.U32(0), b.U32(flags), Junk(b, 52);
                Values(b, 16, 1), b.U32(4), b.U32(1), Junk(b, 24), b.U32(0), Values(b, 4, 3), Values(b, 4, 1), Junk(b, 8), Values(b, 4, 0), b.U32(16);
                const uint32_t corners = wrong == 3 ? 12 : 16;
                b.U32(36), b.U32(corners);
                for (uint32_t i = 0; i < corners; i++)
                    Reals(b, { float(i), 2, 3 }), b.U32(0x01020304), b.U32(0xFF0080FF), Reals(b, { 0.25f, 0.5f, 0.75f, float(i) });

                Bytes& hall = thing(shows, ("Hall" + std::to_string(wrong)).c_str()).second;
                m.PutName(hall, "None");
                hall.U32(wrong == 4 ? 0 : uint32_t(tower)), hall.U32(wrong == 1 ? 0xFFFFFFFF : 1), hall.U32(1), hall.U32(2), hall.U32(0);
                for (int i = 0; i < 3; i++)
                    hall.U32(uint32_t(i == 1 ? 0 : bricks)), Reals(hall, { float(i), 0, 0 });
                Reals(hall, { 0.75f, 1, 0, 0 });
                hall.U32(0), hall.U32(uint32_t(stone)), hall.U32(3);
                for (uint32_t i = 0; i < 3; i++)
                    hall.U16(wrong == 5 ? 3 : i);
                hall.U32(1), hall.U32(uint32_t(tiles)), hall.U32(1), Junk(hall, 16), hall.U16(0), hall.U32(0);
            }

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

    const DrawnWalls hall = ReadDrawnWalls(m, thing(u"Hall0")), both_zones = ReadDrawnWalls(m, thing(u"Hall1"));
    const DrawnLevel& sides = hall.mesh.levels.at(0);
    Expect(sides.corners == 16 && sides.places.at(5).x == 5 && sides.along.at(0) == std::array<uint8_t, 4>{ 4, 3, 2, 1 } && sides.picture_places.at(7) == std::array{ 0.75f, 3.0f } && hall.mesh.light_set == 1, "walls");
    Expect(sides.order == std::vector<uint16_t>{ 0, 2, 1, 0, 3, 2, 12, 14, 13, 12, 15, 14 }, "their triangles, without what nobody sees");
    Expect(sides.parts.size() == 1 && sides.parts[0].material == &thing(u"Stone") && sides.parts[0].triangles == 4 && sides.parts[0].lowest == 0 && sides.parts[0].highest == 15, "their part");
    Expect(hall.light.size() == 1 && hall.light[0].light.pictures[0] == &thing(u"Bricks") && hall.light[0].light.scale[0] == 0.75f && hall.light[0].shadow_pictures[0] == &thing(u"Tiles"), "their light");
    Expect(both_zones.mesh.levels.at(0).order.size() == 18 && both_zones.mesh.levels.at(0).order.at(6) == 4, "walls seen from behind too");
    for (const auto& [name, why] : { std::pair(u"Hall2", "without a surface"), std::pair(u"Hall3", "corners that its walls do not have"), std::pair(u"Hall4", "without the walls"), std::pair(u"Hall5", "a side that walls do not have") })
        Expect(Refused([&] { ReadDrawnWalls(m, thing(name)); }, why), why);
    ScriptObject nowhere;
    Expect(Refused([&] { ReadDrawnWalls(m, nowhere); }, "in no package"), "walls of nowhere");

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
    {
        ScriptObject& base = *m.Use(stone.base);
        uint8_t& blend = Field<uint8_t>(m, base, u"BlendMode");
        const uint8_t before = blend;
        Field<bool>(m, base, u"bUseOneLayerDistortion") = true;
        std::string covering;
        for (const uint8_t one : { 0, 1, 2, 3, 4, 5 })
        {
            blend = one;
            Materials others(m);
            covering += others.Of(&base).covers ? 'x' : '-';
        }
        Expect(covering == "--xxx-", "what bends the picture behind it covers it, when it can be seen through");
        blend = before, Field<bool>(m, base, u"bUseOneLayerDistortion") = false;
        for (const bool is : { true, false })
        {
            Field<bool>(m, base, u"bUsesPartialPostProcess") = Field<bool>(m, base, u"bOverwriteDestTargetAlpha") = is;
            Materials others(m);
            const Material& one = others.Of(&base);
            Expect(one.darkens == is && one.keeps_alpha == is, "what takes light away, and what hides what it is drawn on");
        }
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

    {
        const auto made = [&](const char16_t* cls, const std::u16string& name) -> ScriptObject& { return *world.Create(program.Find(std::u16string(u"Engine.") + cls), u"Made." + name); };
        ScriptObject &land = thing(u"Land"), &square = thing(u"Square"), &moss = made(u"TerrainMaterial", u"Moss"), &mud = made(u"TerrainMaterial", u"Mud");
        Native::Field<ScriptObject*>(m, square, u"Outer") = &land;
        Native::Field<Vector>(m, land, u"DrawScale3D") = { 2, 4, 1 }, Native::Field<Vector>(m, land, u"Location") = { 10, 20, 30 };
        Native::Field<int32_t>(m, square, u"TrueSectionSizeX") = 4, Native::Field<int32_t>(m, square, u"TrueSectionSizeY") = 2;
        Native::Field<int32_t>(m, land, u"StaticLightingResolution") = 2, Native::Field<float>(m, land, u"TesselationDistanceScale") = 3;
        Native::Ground ground{ 5, 3, 2 };
        for (int32_t i = 0; i < 15; i++)
            ground.heights.push_back(uint16_t(32768 + 100 * (i % 5) + (i == 6 ? 8 : 0)));
        ground.places.assign(15, 0), ground.places[2] = 1, ground.places[3] = 2, ground.places[1] = 2;
        ground.layers = { { &moss, 5, std::vector<uint8_t>(15) }, { &mud, 5, std::vector<uint8_t>(15) } };
        ground.layers[1].weights[14] = 1;
        Native::GroundPart part{ &ground, 0, 0, 4 };
        const DrawnGround flat = GroundToDraw(m, square, part);
        Expect(flat.places.size() == 15 && flat.places[6] == std::array<float, 4>{ 1, 1, 108, 128 } && flat.places[13] == std::array<float, 4>{ 3, 2, 44, 129 } && flat.coarser.empty(), "the corners of ground");
        Expect(flat.slopes[0] == std::array{ 25.0f, 0.0f } && flat.slopes[2] == std::array{ 50.0f, 0.0f } && flat.slopes[1] == std::array{ 50.0f, 1.0f } && flat.slopes[4] == std::array{ 25.0f, 0.0f }, "how steep it is");
        Expect(flat.order.size() == 24 && std::vector(flat.order.begin(), flat.order.begin() + 12) == std::vector<uint16_t>{ 0, 5, 6, 0, 6, 1, 1, 6, 2, 2, 6, 7 }, "its triangles, without those of a hole");
        Expect(flat.covered == 2 && flat.far_scale == 3 && flat.steep[1] == 0.25f && flat.whole[0] == 5 && flat.on_light == std::array{ 2.0f / 17, 2.0f / 13, 2 * (2.0f / 13), 2 * (2.0f / 17) } && flat.shift.x == 0, "what its shaders hear");
        Native::Field<bool>(m, land, u"bMorphingEnabled") = true, Native::Field<bool>(m, land, u"bUseWorldOriginTextureUVs") = true;
        const DrawnGround melts = GroundToDraw(m, square, part);
        Expect(melts.coarser.size() == 15 && melts.coarser[6] == std::array<float, 4>{ 1, 0, 100, 128 } && melts.coarser[2] == std::array<float, 4>{ 0, 0, 200, 128 } && melts.shift.x == 5 && melts.shift.y == 5, "ground that melts into coarser ground");
        Native::CompiledShader shader;
        for (const std::string_view name : { "LocalToView", "TerrainLightmapCoordinateScaleBias", "TessellationInterpolation", "InvMaxTesselationLevel_ZScale", "InvTerrainSize_SectionBase", "TessellationDistanceScale", "TessInterpDistanceValues", "TerrainLayerCoordinateOffset" })
            shader.shape_places.push_back({ name, { uint16_t(shader.shape_places.size() * 80), 80, 0 } });
        Native::Scene::Constants heard;
        const Matrix to_eye = Matrix::FromRotationAndOrigin({}, { 7, 8, 9 });
        FillGround(shader, heard, melts, to_eye);
        Expect(std::memcmp(heard.values.data(), &to_eye, sizeof(to_eye)) == 0 && heard.values[5] == melts.on_light && heard.values[10][0] == 1 && heard.values[15] == Color{ 1, 1.0f / 128, melts.steep[0], 0.25f }
                   && heard.values[20] == Color{ 0.2f, 1.0f / 3, 0, 0 } && heard.values[25][0] == 3 && heard.values[30] == Color{ 0, -1, 0, 0 } && heard.values[34][1] == 4096 && heard.values[35][1] == 5, "where the shaders hear it");
        Native::Field<int32_t>(m, square, u"TrueSectionSizeX") = 300;
        Expect(Refused([&] { GroundToDraw(m, square, part); }, "of a size that cannot be") && Refused([&] { GroundToDraw(m, square, {}); }, "that is not there"), "ground that cannot be");
        const auto light = ReadGroundLight(m, square);
        Expect(light.size() == 1 && light[0].light.kind == Native::Scene::StoredLight::Pictures && light[0].light.pictures[0] == &thing(u"Bricks") && light[0].light.start[0] == 0.125f && ReadGroundLight(m, ScriptObject{}).empty(), "the light of ground");

        Native::Field<ScriptObject*>(m, moss, u"Material") = &thing(u"Stone"), Native::Field<ScriptObject*>(m, mud, u"Material") = &thing(u"Wet");
        Materials covers(m);
        const Material& both = covers.OfGround(land, ground, 3);
        Expect(both.shaders.size() == 1 && both.worn == &land && both.several.size() == 2 && both.weights.size() == 2 && both.pictures == std::vector<ScriptObject*>{ &thing(u"Bricks") }, "the material of ground");
        const Material::Found its = both.Find(kPixels, "FLocalVertexFactory");
        covers.Fill(its, both, now, constants);
        Expect(constants[1][0] == 9 && covers.PictureOf(its.list->pixel_textures.at(0), both) == &thing(u"Tiles"), "the first covering that says something of a value");
        UniformExpression where = Value(UniformExpression::TextureParameter);
        where.name = u"TWeightMap1";
        Expect(covers.PictureOf(where, both) == &thing(u"Bricks"), "the picture of how much is where");
        ScriptObject &number = made(u"MaterialExpressionScalarParameter", u"Number"), &other = made(u"MaterialExpressionVectorParameter", u"Other");
        Native::Field<ScriptName>(m, number, u"ParameterName") = { world.Names().Index(u"depth"), 0 }, Native::Field<float>(m, number, u"DefaultValue") = 4;
        ScriptArray& steps = Native::Field<ScriptArray>(m, thing(u"Stone"), u"Expressions");
        Native::ResizeArray(Native::ElementOf(m, thing(u"Stone"), u"Expressions"), steps, 2);
        static_cast<ScriptObject**>(static_cast<void*>(steps.data))[0] = &other, static_cast<ScriptObject**>(static_cast<void*>(steps.data))[1] = &number;
        covers.Fill(its, both, now, constants);
        Expect(constants[1][0] == 4, "what the first covering has without saying it");
        Expect(covers.OfGround(land, ground, 2).trouble == covers.Of(nullptr).trouble && covers.OfGround(land, ground, 1).shaders.empty() && covers.OfGround(thing(u"Moor"), ground, 3).shaders.empty(), "what lies together nowhere");

        ScriptObject& mark = made(u"DecalComponent", u"Blood");
        Native::Field<Matrix>(m, square, u"LocalToWorld") = Matrix::FromRotationAndOrigin({ 0, 16384, 0 }, { 5, 6, 7 });
        Native::Field<Vector>(m, mark, u"HitLocation") = { 1, 2, 3 }, Native::Field<Vector>(m, mark, u"HitTangent") = { 0, 1, 0 }, Native::Field<Vector>(m, mark, u"HitBinormal") = { 1, 0, 0 }, Native::Field<Vector>(m, mark, u"HitNormal") = { 0, 0, 1 };
        for (const char16_t* const size : { u"Width", u"Height", u"TileX", u"TileY", u"FarPlane" })
            Native::Field<float>(m, mark, size) = size[0] == u'T' ? 2.0f : 8.0f;
        Expect(MarkOnGround(m, mark, square).far_side == 0, "a mark that is not for ground");
        Native::Field<bool>(m, mark, u"bProjectOnTerrain") = true;
        const DrawnMark blood = MarkOnGround(m, mark, square);
        Expect(blood.far_side == 8 && blood.place.z == 3 && blood.onto.m[1][0] == 0.25f && blood.onto.m[0][1] == 0.25f && near(blood.across, { 1, 0, 0 }) && near(blood.up, { 0, -1, 0 }), "a mark on ground");
    }

    {
        using Native::Scene::DrawnWater;
        ScriptObject& pond = thing(u"Pond");
        const auto alike = [](const DrawnWater::Corner& corner, float x, float y) { return corner.height == 0 && std::fabs(corner.place[0] - x) < 1e-5f && std::fabs(corner.place[1] - y) < 1e-5f; };
        Native::Field<float>(m, pond, u"GridSpacingLowRes") = 50, Native::Field<float>(m, pond, u"LightingContrast") = 2;
        Native::Field<float>(m, pond, u"FluidHeightScale") = 0.5f, Native::Field<float>(m, pond, u"GPUTessellationFactor") = 4;
        Native::Field<Matrix>(m, pond, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, {});
        Native::Water water;
        water.points = { 5, 5 }, water.all_points = { 10, 10 }, water.size = { 100, 50 }, water.step = { 4, 4 }, water.row = 8, water.waves = true;
        water.now = 1, water.begins[1] = { 2, 3 }, water.ripples_near = { 10, 5 }, water.ripples_size = 20;
        for (std::vector<float>& heights : water.heights)
            heights.assign(8 * 6, 0.0f);
        water.heights[1][2 * 8 + 3] = 1, water.heights[1][4 * 8 + 1] = -1e6f, water.heights[1][4 * 8 + 4] = 0x1p-20f;

        const DrawnWater still = WaterToDraw(m, pond, water, { 1, 0, 0 });
        Expect(!still.waves && still.corners.size() == 6 && alike(still.corners[1], 0.5f, 0) && alike(still.corners[5], 1, 1) && still.order == std::vector<uint16_t>{ 1, 0, 3, 1, 3, 4, 2, 1, 4, 2, 4, 5 }, "still water");
        Expect(still.grid == Color{ 100, 50, 0, 0 } && still.fine_size == Color{ 5, 2.5f, 0, 1 } && still.fine_start == Color{ 0.5f, 0.4f, 0, 1 }, "what its shaders hear");

        water.seen = true;
        const DrawnWater moves = WaterToDraw(m, pond, water, { 1, 1.5f, 0 });
        Expect(moves.waves && moves.corners.size() == 16 && moves.order.size() == 24 && moves.order[6] == 5, "four strips around the waves");
        Expect(alike(moves.corners[1], 0.22f, 0) && alike(moves.corners[3], 0.22f, 0.8f) && alike(moves.corners[4], 0, 0.78f) && alike(moves.corners[7], 0.7f, 1), "on the left and below");
        Expect(alike(moves.corners[8], 0.68f, 0.3f) && alike(moves.corners[11], 1, 1) && alike(moves.corners[12], 0.2f, 0) && alike(moves.corners[15], 1, 0.32f), "on the right and above");
        const auto dot = [&](size_t x, size_t y) { return moves.heights.at(y * 6 + x); };
        using Dot = std::array<uint16_t, 4>;
        Expect(moves.across == 6 && moves.down == 6 && dot(2, 2) == Dot{ 0x3C00, 0x3C00, 0, 0 } && dot(3, 2) == Dot{ 0, 0xBC00, 0, 0 } && dot(2, 1) == Dot{ 0, 0x3C00, 0x4000, 0 } && dot(2, 3) == Dot{ 0, 0x3C00, 0xC000, 0 }, "the picture of waves");
        Expect(dot(0, 4)[0] == 0xFFFF && dot(3, 4)[0] == 0x0010 && dot(2, 0) == Dot{} && dot(2, 5) == Dot{}, "heights that are large, small, or at the side");
        Expect(moves.grid[2] == 0.25f && moves.pieces == 4 && moves.patches == std::array<int32_t, 2>{ 5, 5 } && moves.on_heights == Color{ 0.5f, 0.5f, 0.2f, 0.3f }, "how the waves are divided");
        Expect(moves.other_way && moves.first == Color{ -0.2f, 0, 0, 0 } && moves.second == Color{ 0, -0.2f, 1, 1 } && moves.division == Color{ 0.5f, 5, 0.2f, 0.2f }, "where the first patch is");

        Native::CompiledShader shader;
        for (const std::string_view name : { "GridSize", "TessellationParameters", "TessellationFactors1", "TessellationFactors2", "TexcoordScaleBias", "SplineParameters" })
            shader.shape_places.push_back({ name, { uint16_t(shader.shape_places.size() * 16), 16, 0 } });
        Native::Scene::Constants flat, tall;
        FillWater(shader, flat, moves, false), FillWater(shader, tall, moves, true);
        Expect(flat.values[0] == moves.grid && flat.values[1] == Color{} && tall.values[1] == moves.division && tall.values[4] == moves.on_heights && tall.values[5] == Color{ 0.4f, 10, 0, 0 }, "which shader hears what");

        const auto light = ReadWaterLight(m, pond);
        Expect(light.size() == 1 && light[0].light.kind == Native::Scene::StoredLight::Pictures && light[0].light.pictures[0] == &thing(u"Bricks") && light[0].light.start[0] == 0.25f, "the light of water");
    }

    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}
catch (const std::exception& e)
{
    std::printf("FAIL: %s\n", e.what());
    return 1;
}
