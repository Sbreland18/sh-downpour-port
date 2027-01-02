// What the files of meshes, brushes, ground and animations say besides their variables, read from ones made here (no game data).
// The comparison with the original is native/parity/object_files_parity.inl.

#include "object_files.h"

#include "test_words.h"

#include <bit>
#include <cstdio>
#include <functional>

namespace
{
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok" : "FAIL", what);
        g_failures += !ok;
    }
    bool Fails(const std::function<void()>& what, const char* text)
    {
        try
        {
            what();
        }
        catch (const std::exception& e)
        {
            return std::string(e.what()).find(text) != std::string::npos;
        }
        return false;
    }

    void Real_(Bytes& b, float v) { b.U32(std::bit_cast<uint32_t>(v)); }
    void Reals(Bytes& b, std::initializer_list<float> all)
    {
        for (const float v : all)
            Real_(b, v);
    }
    void Half(Bytes& b, uint32_t v) { b.U8(v >> 8), b.U8(v & 0xFF); }
    void Junk(Bytes& b, uint32_t bytes)
    {
        for (uint32_t i = 0; i < bytes; i++)
            b.U8(0xCD);
    }
    void Values(Bytes& b, uint32_t size, uint32_t count) { b.U32(size), b.U32(count), Junk(b, size * count); }
    void Small(Bytes& b, std::initializer_list<uint32_t> all)
    {
        b.U32(uint32_t(all.size()));
        for (const uint32_t v : all)
            b.U8(v);
    }
    void Bulk(Bytes& b, bool elsewhere)
    {
        b.U32(elsewhere), b.U32(3), b.U32(3), b.U32(0);
        if (!elsewhere)
            Junk(b, 3);
    }

    std::vector<uint8_t> Files()
    {
        Maker m;
        TestPackage::Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual(), words.Structure("BoxSphereBounds", "Vector: Origin BoxExtent real: SphereRadius");
        words.Structure("FilterLimit", "flag: Enabled real: Base"), words.Structure("TerrainLayer", "one: Setup whole: AlphaMapIndex flag: Hidden");
        words.Structure("TerrainFilteredMaterial", "flag: UseNoise FilterLimit: MinHeight MaxHeight MinSlope MaxSlope real: Alpha one: Material");
        t.Class("Object", 0, words("one: Outer"), root);
        const auto cls = [&](const char* name, const char* members = "") { return t.Class(name, root, words(members)); };
        const int32_t other = cls("Other"), still = cls("StaticMesh"), model = cls("Model"), polygons = cls("Polys"), sequence = cls("AnimSequence", "bytes: CompressedByteStream");
        const int32_t bones = cls("SkeletalMesh", "BoxSphereBounds: Bounds things: Materials Vector: Origin Rotator: RotOrigin whole: SkeletalDepth flag: bHasVertexColors wholes: ClothToGraphicsVertMap");
        const int32_t ground = cls("Terrain", "list-TerrainLayer: Layers whole: NumVerticesX NumVerticesY MaxTesselationLevel"), pairs = cls("PhysicsAssetInstance");
        const int32_t part = cls("TerrainComponent", "whole: SectionBaseX SectionBaseY TrueSectionSizeX");
        const int32_t painted = cls("Material", ""), copied = cls("MaterialInstance", "flag: bHasStaticPermutationResource"), placed = cls("StaticMeshComponent"), walls = cls("ModelComponent"), pool = cls("FluidSurfaceComponent");
        const int32_t setup = cls("TerrainLayerSetup", "list-TerrainFilteredMaterial: Materials");
        const auto make = [&](int32_t of, const char* name, std::initializer_list<std::pair<const char*, int32_t>> values = {}, int32_t outer = 0) -> std::pair<int32_t, Bytes&> {
            const int32_t o = m.AddOf(of, name, outer);
            Bytes& b = m.Data(o);
            b.U32(0);
            for (const auto& [value, number] : values)
                if (value[0] == 'N' || value[0] == 'M' || value[0] == 'S' || value[0] == 'T')
                    m.PutName(b, value), m.PutName(b, "IntProperty"), b.U32(4), b.U32(0), b.U32(uint32_t(number));
                else
                    m.PutName(b, value), m.PutName(b, "BoolProperty"), b.U32(0), b.U32(0), b.U8(uint32_t(number));
            m.PutName(b, "None");
            return { o, b };
        };
        const int32_t stone = make(other, "Stone").first, props = make(other, "Props").first;

        for (const char* const name : { "Setup0", "Setup1", "Setup2" })
            make(setup, name);

        const auto mesh = [&](const char* name, bool detail, uint32_t corners, bool extra) {
            Bytes& b = make(still, name, { { "UseSimpleLineCollision", 0 }, { "bCanBecomeDynamic", 1 }, { "Something", 7 } }).second;
            Reals(b, { 1, 2, 3, 4, 5, 6, 7 }), b.U32(uint32_t(detail ? props : 0));
            b.U32(32), b.U32(1), Reals(b, { 0, 1, 2, 3, 4, 5 }), b.U32(1), Half(b, 8), Half(b, 9);
            b.U32(8), b.U32(1), Half(b, 0), Half(b, 2), Half(b, 1), Half(b, 5);
            b.U32(18), b.U32(detail);
            if (!detail)
                return;
            Bulk(b, extra), b.U32(1), b.U32(uint32_t(stone)), Junk(b, 28), b.U32(4), b.U32(1), Junk(b, 8), b.U8(extra);
            b.U32(12), b.U32(corners), b.U32(12), b.U32(corners);
            for (uint32_t i = 0; i < corners; i++)
                Reals(b, { float(i), float(i) + 0.5f, 9 });
            Junk(b, 20);
        };
        mesh("Rock", true, 4, false), mesh("Nothing", false, 0, false), mesh("Foreign", true, 4, true), mesh("Torn", true, 2, false);

        const int32_t faces = make(polygons, "Faces").first;
        {
            Bytes& b = m.Data(faces);
            b.U32(2), b.U32(2), b.U32(0);
            for (float i = 0; i < 2; i++)
                Junk(b, 48), b.U32(2), Reals(b, { i, 0, 0, i, 1, 0 }), Junk(b, 36 + 36 + 8);
        }
        const auto brush = [&](const char* name, uint32_t planes, int32_t from) {
            Bytes& b = make(model, name).second;
            Junk(b, 28), Values(b, 12, 2), b.U32(12), b.U32(1), Reals(b, { 10, 20, 30 });
            b.U32(64), b.U32(planes);
            for (uint32_t i = 0; i < planes; i++)
                Reals(b, { 0, 0, 1, float(i) }), b.U32(0), Junk(b, 16), b.U32(5), b.U32(6), Junk(b, 10), b.U8(i != 1), b.U8(i == 2 ? 0x11 : 0x10), Junk(b, 8);
            b.U32(0), b.U32(1), b.U32(uint32_t(stone)), b.U32(8), Junk(b, 24), Reals(b, { 0, 1, 0 }), Junk(b, 16), b.U32(16), b.U32(1), b.U32(0), Junk(b, 12), Junk(b, 4), b.U32(1), Junk(b, 24), b.U32(uint32_t(from)), Values(b, 4, 1), Values(b, 4, 0), b.U32(1);
        };
        brush("Walls", 3, faces), brush("Bare", 0, 0);

        for (const bool coloured : { false, true })
        {
            Bytes& b = make(bones, coloured ? "Coat" : "Skin", { { "bHasVertexColors", coloured } }).second;
            Reals(b, { 1, 2, 3, 4, 5, 6, 7 }), b.U32(2), b.U32(uint32_t(stone)), b.U32(0), Reals(b, { 7, 8, 9 }), b.U32(100), b.U32(200), b.U32(uint32_t(-300));
            b.U32(2);
            m.PutName(b, "Root"), b.U32(0), Reals(b, { 0, 0, 3, 4, 1, 2, 3 }), b.U32(1), b.U32(0), b.U32(0);
            m.PutName(b, "Hand"), b.U32(0), Reals(b, { 0, 0, 0, 0, 4, 5, 6 }), b.U32(0), b.U32(0), b.U32(0);
            b.U32(2), b.U32(1);
            const auto chunks = [&] { b.U32(1), Junk(b, 4), b.U32(1), Junk(b, 61), b.U32(1), Junk(b, 68), b.U32(1), Junk(b, 2), Junk(b, 12); };
            const auto sections = [&] { b.U32(1), Junk(b, 11); };
            sections(), Values(b, 2, 3), b.U32(1), Junk(b, 2), chunks(), Junk(b, 8), Small(b, { 0, 1 }), Bulk(b, false), Junk(b, 4), Junk(b, 36), Values(b, 16, 2);
            if (coloured)
                Values(b, 4, 2);
            b.U32(2);
            for (const uint32_t whole : { 1u, 0u })
                b.U32(1), Junk(b, 8), b.U32(1), Junk(b, 8), b.U32(1), Junk(b, 2), sections(), chunks(), Small(b, { whole }), b.U8(whole);
            b.U32(1), Junk(b, 12), b.U32(coloured), Junk(b, 9);
        }

        const auto pictures = [&](Bytes& b, int32_t first, int32_t second, int32_t third) { // light that was worked out before
            b.U32(2), b.U32(1), Junk(b, 16);
            for (const int32_t one : { first, second, third })
                b.U32(uint32_t(one)), Junk(b, 12);
            Junk(b, 16);
        };
        const int32_t land = make(ground, "Land", { { "NumVerticesX", 2 }, { "NumVerticesY", 2 }, { "MaxTesselationLevel", 4 } }).first;
        {
            Bytes& b = m.Data(land);
            b.U32(4), Junk(b, 8), Small(b, { 0, 1, 2, 0 }), b.U32(2), Small(b, { 0, 255, 51, 0 }), Small(b, { 0, 0, 255, 102 }), b.U32(2), b.U32(uint32_t(props)), b.U32(0);
            Bytes& c = make(part, "Piece", { { "SectionBaseX", 1 }, { "SectionBaseY", 2 }, { "TrueSectionSizeX", 1 } }, land).second;
            c.U32(1), Reals(c, { 1, 2, 3 }), c.U32(1), Reals(c, { 0, 0, 0, 5, 6, 7 }), c.U8(1), c.U32(1), Half(c, 1), Half(c, 2), Half(c, 3), Half(c, 4);
            c.U32(1), Junk(c, 12), pictures(c, stone, 0, props);
        }
        const auto calculated = [&](Bytes& b) {
            b.U32(2), b.U32(2), Junk(b, 2), b.U32(uint32_t(-3)), Junk(b, 6); // what went wrong, as text of both kinds
            b.U32(1), b.U32(uint32_t(props)), Junk(b, 4), Junk(b, 24), b.U32(2), b.U32(uint32_t(stone)), b.U32(0);
        };
        calculated(make(painted, "Paint").second), calculated(make(copied, "Special", { { "bHasStaticPermutationResource", 1 } }).second), Junk(make(copied, "Plain").second, 3);
        pictures(make(pool, "Pool").second, props, props, stone);
        make(pool, "Dark").second.U32(0);
        {
            Bytes& b = make(placed, "Placed").second;
            b.U32(3);
            b.U32(1), b.U32(uint32_t(stone)), b.U32(1), b.U32(uint32_t(props)), b.U32(0), b.U8(1), Junk(b, 4), b.U32(2), Values(b, 4, 2);
            b.U32(0), b.U32(0), b.U32(1), b.U32(1), Junk(b, 16), Junk(b, 4), Bulk(b, false), Junk(b, 36), Bulk(b, true), b.U8(1), Junk(b, 4), b.U32(0);
            b.U32(0), b.U32(0), pictures(b, 0, 0, stone), b.U8(0);
        }
        Bytes& wall = make(walls, "Wall").second;
        wall.U32(uint32_t(stone)), Junk(wall, 4), wall.U32(1), wall.U32(0), wall.U32(uint32_t(props)), wall.U32(uint32_t(stone)), wall.U32(1), Junk(wall, 2), wall.U32(1), wall.U32(uint32_t(props)), wall.U32(1), Junk(wall, 16), wall.U16(0), wall.U32(2), wall.U16(4), wall.U16(7);
        Bytes& walk = make(sequence, "Walk").second;
        walk.U32(0), Small(walk, { 1, 2, 3 });
        Bytes& raw = make(sequence, "Raw").second;
        raw.U32(1), Junk(raw, 40);
        Bytes& joined = make(pairs, "Joined", {}, stone).second;
        joined.U32(1), joined.U32(3), joined.U32(5), joined.U32(0);
        return m.Finish();
    }

    void Reads()
    {
        std::string error;
        ScriptProgram program;
        auto package = Package::Parse(Files(), error);
        if (!package || !program.Add(u"Engine", std::move(*package), error))
            return Expect(false, error.c_str());
        ObjectWorld world(program);
        ScriptMachine m{ program, world };
        EngineState state;
        const auto find = [&](const char16_t* name) { return m.Use(world.Find(std::u16string(u"Engine.") + name)); };
        const auto read = [&](const char16_t* name) -> ScriptObject* {
            ScriptObject* const o = find(name);
            return ReadObjectFile(m, state, *o), o;
        };

        const MeshShape& rock = state.meshes[read(u"Rock")];
        Expect(rock.has_simple && !rock.simple_for_lines && rock.simple_for_boxes && rock.simple_for_solids && rock.can_come_loose && rock.can_be_drawn && rock.bodies == find(u"Props"), "a mesh");
        Expect(rock.bounds.box.centre == Vector{ 1, 2, 3 } && rock.bounds.box.extent == Vector{ 4, 5, 6 } && rock.bounds.radius == 7, "how large it is");
        Expect(rock.nodes.size() == 1 && rock.nodes[0].high == Vector{ 3, 4, 5 } && rock.nodes[0].leaf && rock.nodes[0].first == 8 && rock.nodes[0].second == 9, "the boxes in it");
        Expect(rock.triangles.size() == 1 && rock.triangles[0].corners[1] == 2 && rock.triangles[0].material == 5 && rock.points.size() == 3 && rock.points[2] == Vector{ 2, 2.5f, 9 }, "its triangles");
        Expect(rock.parts.size() == 1 && rock.parts[0].number == 4 && rock.parts[0].material == find(u"Stone"), "and what they are made of");
        const MeshShape& nothing = state.meshes[read(u"Nothing")];
        Expect(!nothing.has_simple && !nothing.can_be_drawn && nothing.points.empty() && nothing.triangles.size() == 1, "one that nobody can see");
        Expect(Fails([&] { read(u"Foreign"); }, "another console") && Fails([&] { read(u"Torn"); }, "corners"), "and two that are not right");

        ScriptObject* const walls = read(u"Walls");
        const BrushTree& tree = state.walls[walls];
        Expect(tree.nodes.size() == 3 && tree.nodes[2].distance == 2 && tree.nodes[0].back == 5 && tree.nodes[0].front == 6 && tree.outside_is_free, "the planes of a brush");
        Expect(tree.nodes[0].is_wall && !tree.nodes[1].is_wall && !tree.nodes[2].is_wall, "which of them keep things out");
        Expect(tree.surfaces.size() == 1 && tree.surfaces[0].material == find(u"Stone") && tree.surfaces[0].not_solid && tree.surfaces[0].normal == Vector{ 0, 1, 0 }, "what covers it");
        Expect(tree.hulls.size() == 1 && !tree.corners.empty() && tree.nodes[0].count != 0 && tree.nodes[0].first == 0, "its parts and their corners");
        Expect(tree.centre == Vector{ 10, 20, 30 }, "the middle of their corners");
        Expect(state.brushes[walls].size() == 4 && state.brushes[walls][3] == Vector{ 1, 1, 0 }, "and its corners");
        ScriptObject* const bare = read(u"Bare");
        Expect(state.walls.at(bare).nodes.empty() && state.walls.at(bare).centre == Vector{} && !state.brushes.contains(bare), "one without any");

        ScriptObject* const skin = read(u"Skin");
        const Skeleton& skeleton = state.skeletons[skin];
        Expect(skeleton.bones == std::vector<ScriptName>{ m.NameFrom(u"Root"), m.NameFrom(u"Hand") } && skeleton.parents == std::vector<int32_t>{ 0, 0 }, "the bones of a mesh");
        Expect(std::abs(skeleton.rest[0].turn.w - 0.8f) < 1e-6f && std::abs(skeleton.rest[0].turn.z - 0.6f) < 1e-6f && skeleton.rest[1].turn.w == 1 && skeleton.rest[1].place == Vector{ 4, 5, 6 }, "how they rest");
        using Order = std::vector<uint8_t>;
        Expect(skeleton.details.size() == 1 && skeleton.details[0].bones == Order{ 0, 1 } && skeleton.details[0].of_weights == std::vector<Order>{ { 1 }, { 0 } } && skeleton.details[0].whole_weights, "which of them move it");
        Expect(Field<Vector>(m, *skin, u"Origin") == Vector{ 7, 8, 9 } && Inside(m, *skin, u"RotOrigin").Get<int32_t>(u"Roll") == -300 && Field<int32_t>(m, *skin, u"SkeletalDepth") == 2, "its variables");
        const ScriptArray& materials = Field<ScriptArray>(m, *skin, u"Materials");
        Expect(materials.count == 2 && reinterpret_cast<ScriptObject**>(materials.data)[0] == find(u"Stone") && Inside(m, *skin, u"Bounds").Get<float>(u"SphereRadius") == 7, "and materials");
        Expect(!skeleton.each_with_triangles && state.skeletons[read(u"Coat")].each_with_triangles, "one with colours and triangles");

        ScriptObject* const land = find(u"Land");
        ScriptArray& layers = Field<ScriptArray>(m, *land, u"Layers");
        ResizeArray(ElementOf(m, *land, u"Layers"), layers, 3);
        ScriptObject *const stone = find(u"Stone"), *const props = find(u"Props");
        ScriptObject* setups[3];
        for (int32_t i = 0; i < 3; i++)
        {
            setups[i] = find((u"Setup" + std::u16string(1, char16_t(u'0' + i))).c_str());
            const Members layer = InList(m, *land, u"Layers", layers, i);
            layer.Get<ScriptObject*>(u"Setup") = setups[i], layer.Get<int32_t>(u"AlphaMapIndex") = i - 1;
            ScriptArray& all = Field<ScriptArray>(m, *setups[i], u"Materials");
            ResizeArray(ElementOf(m, *setups[i], u"Materials"), all, 2);
            const Members one = InList(m, *setups[i], u"Materials", all, 0);
            one.Get<ScriptObject*>(u"Material") = i == 1 ? props : stone, one.Get<float>(u"Alpha") = 1.0f; // the second is of nothing
        }
        const GroundPart& piece = state.ground_parts[read(u"Land.Piece")]; // which has the ground read
        const Ground& ground = state.grounds[land];
        Expect(piece.ground == &ground && piece.x == 1 && piece.y == 2 && piece.width == 1 && piece.points == std::vector<Vector>{ { 1, 2, 3 } }, "a part of the ground");
        Expect(piece.nodes.size() == 1 && piece.nodes[0].leaf && piece.nodes[0].high == Vector{ 5, 6, 7 } && piece.nodes[0].parts[3] == 4, "the boxes in that");
        Expect(ground.width == 2 && ground.height == 2 && ground.detail == 4 && ground.places == Order{ 0, 1, 2, 0 } && ground.alphas.size() == 2, "and all of it");
        Expect(ground.layers.size() == 2 && ground.layers[0].material == stone && ground.layers[0].weights == Order{ 255, 0, 255, 255 } && ground.layers[1].weights == Order{ 0, 255, 0, 0 }, "what covers it");
        InList(m, *land, u"Layers", layers, 2).Get<bool>(u"Hidden") = true;
        InList(m, *setups[1], u"Materials", Field<ScriptArray>(m, *setups[1], u"Materials"), 0).Get<float>(u"Alpha") = 0.5f;
        Ground again = ground;
        CoverGround(m, *land, again);
        Expect(again.layers.size() == 2 && again.layers[0].material == props && again.layers[0].weights[1] == 127 && again.layers[1].weights[1] == 128, "half of one thing over another");
        InList(m, *setups[0], u"Materials", Field<ScriptArray>(m, *setups[0], u"Materials"), 0).Inside(u"MaxSlope").Get<bool>(u"Enabled") = true;
        Expect(Fails([&] { CoverGround(m, *land, again); }, "slopes"), "and what no ground of the title does");

        const ScriptArray& keys = Field<ScriptArray>(m, *read(u"Walk"), u"CompressedByteStream");
        Expect(keys.count == 3 && keys.data[2] == std::byte(3) && Fails([&] { read(u"Raw"); }, "keys"), "the keys of an animation");
        read(u"Stone.Joined");
        Expect(state.apart[stone] == std::vector<std::pair<int32_t, int32_t>>{ { 3, 5 } }, "bodies that pass through each other");
        using Used = std::vector<ScriptObject*>;
        Expect(state.uses[land] == Used{ props } && state.uses[find(u"Land.Piece")] == Used{ stone, props }, "what the ground needs besides");
        Expect(state.uses[read(u"Paint")] == Used{ props, stone } && state.uses[read(u"Special")] == Used{ props, stone } && !state.uses.contains(read(u"Plain")), "the pictures of a material");
        Expect(state.uses[read(u"Pool")] == Used{ props, props, stone } && !state.uses.contains(read(u"Dark")), "the light on a pool");
        Expect(state.uses[read(u"Placed")] == Used{ stone, props, stone } && state.uses[read(u"Wall")] == Used{ stone, props, stone, props }, "and on meshes and walls");
        const WallPart& shown = state.wall_parts.at(find(u"Wall"));
        Expect(shown.model == stone && shown.nodes == std::vector<uint16_t>{ 4, 7 }, "which sides of the walls are shown");
        const size_t before = state.meshes.size();
        ReadObjectFile(m, state, *stone), ReadObjectFile(m, state, *setups[0]);
        Expect(state.meshes.size() == before, "nothing is read for others");
    }
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    try
    {
        Reads();
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
