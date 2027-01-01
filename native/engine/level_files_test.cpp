// What the file of a level says besides its variables, read from one made here (no game data), and how the samples of light are sorted into cubes.
// The comparison with the original is native/parity/level_files_parity.inl.

#include "level_files.h"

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
    void Place(Bytes& b, float x, float y, float z) { Real_(b, x), Real_(b, y), Real_(b, z); }
    void List(Bytes& b, const std::vector<int32_t>& all)
    {
        b.U32(uint32_t(all.size()));
        for (const int32_t one : all)
            b.U32(uint32_t(one));
    }
    void Values(Bytes& b, uint32_t size, uint32_t count) // as they are in memory
    {
        b.U32(size), b.U32(count);
        for (uint32_t i = 0; i < size * count; i++)
            b.U8(0xAB);
    }
    void Junk(Bytes& b, uint32_t bytes)
    {
        for (uint32_t i = 0; i < bytes; i++)
            b.U8(0xCD);
    }


    std::vector<uint8_t> Levels()
    {
        Maker m;
        TestPackage::Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        t.Class("Object", 0, words("one: Outer"), root);
        const int32_t actor = t.Class("Actor", root, words("flag: bStatic bDeleteMe bTickIsDisabled")), other = t.Class("Other", root, {});
        const auto plain = [&](int32_t cls, const char* name, std::initializer_list<const char*> flags = {}) {
            const int32_t o = m.AddOf(cls, name, 0);
            Bytes& b = m.Data(o);
            b.U32(0);
            for (const char* flag : flags)
                m.PutName(b, flag), m.PutName(b, "BoolProperty"), b.U32(0), b.U32(0), b.U8(1);
            return m.PutName(b, "None"), o;
        };
        const int32_t moves = plain(actor, "Moves"), still = plain(actor, "Still", { "bStatic" }), quiet = plain(actor, "Quiet", { "bTickIsDisabled" }), gone = plain(actor, "Gone", { "bDeleteMe" }), graph = plain(other, "Graph");
        const auto model = [&](const char* name, uint32_t planes) {
            const int32_t o = plain(other, name);
            Bytes& b = m.Data(o);
            Junk(b, 28), Values(b, 12, 2), Values(b, 12, 1), Values(b, 64, planes);
            return o;
        };
        const int32_t walls = model("Walls", 3), none = model("NoWalls", 0);
        const auto level = [&](const char* name, int32_t brushes, bool light) {
            const int32_t o = m.AddOf(other, name, 0);
            Bytes& b = m.Data(o);
            b.U32(0);
            m.PutName(b, "LightmapTotalSize"), m.PutName(b, "FloatProperty"), b.U32(4), b.U32(0), Real_(b, 12), m.PutName(b, "None");
            b.U32(uint32_t(o)), List(b, { moves, 0, still, quiet, gone });
            b.Text("unreal"), b.U32(0), b.Text("Map"), b.U32(0), b.U32(1), b.Text("option"), Junk(b, 8);
            b.U32(uint32_t(brushes)), List(b, { graph }), List(b, { graph, 0 });
            b.U32(2), Junk(b, 4), b.U32(1), Junk(b, 20), Junk(b, 4), b.U32(0); // where two pictures are seen
            b.U32(5), Junk(b, 5), Values(b, 1, 7);
            b.U32(1), Junk(b, 20), b.U32(2), b.U32(1), Values(b, 1, 3), b.U32(0); // shapes of a mesh, and one without any
            b.U32(0), b.U32(1), Values(b, 1, 9), Junk(b, 8), b.U32(1), Junk(b, 8), b.U32(0), Junk(b, 4);
            for (const int32_t mark : { still, quiet, 0, 0, gone, gone })
                b.U32(uint32_t(mark));
            List(b, { still }), b.U32(light);
            if (light)
            {
                Place(b, 0, 0, 0), Place(b, 100, 200, 40), b.U8(1), Real_(b, 50), b.U32(1);
                Place(b, 10, 20, 30), Real_(b, 5);
                for (int i = 0; i < 4 + 12; i++)
                    b.U8(uint32_t(i));
                b.U8(1);
            }
            Junk(b, 64);
        };
        level("Lit", walls, true), level("Dark", none, false), level("Open", 0, false);
        const int32_t odd = m.AddOf(other, "Odd", 0);
        m.Data(odd).U32(0), m.PutName(m.Data(odd), "Flag"), m.PutName(m.Data(odd), "NameProperty"), m.Data(odd).U32(8), m.Data(odd).U32(0), m.PutName(m.Data(odd), "None"), m.PutName(m.Data(odd), "None");
        return m.Finish();
    }

    void Reads()
    {
        std::string error;
        ScriptProgram program;
        std::vector<uint8_t> file = Levels();
        file[16 + file[15]] |= 1; // behind the folder's name: its light is its own
        auto package = Package::Parse(std::move(file), error);
        if (!package || !program.Add(u"Levels", std::move(*package), error))
            return Expect(false, error.c_str());
        ObjectWorld world(program);
        ScriptMachine m{ program, world };
        const auto find = [&](const char16_t* name) { return world.Find(std::u16string(u"Levels.") + name); };
        const Level lit = ReadLevel(m, *find(u"Lit"));
        using All = std::vector<ScriptObject*>;
        Expect(lit.object == find(u"Lit") && lit.actors == All{ find(u"Moves"), nullptr, find(u"Still"), find(u"Quiet"), find(u"Gone") } && lit.with_tick == All{ find(u"Moves") }, "its actors, and those of them that have a turn");
        Expect(lit.graphs == All{ find(u"Graph"), nullptr } && lit.has_walls && lit.across == All{ find(u"Still") }, "its event graphs and walls");
        Expect(lit.marks.first_point == find(u"Still") && lit.marks.last_point == find(u"Quiet") && !lit.marks.first_cover && !lit.marks.last_cover && lit.marks.first_pylon == find(u"Gone") && lit.marks.last_pylon == find(u"Gone"), "its marks");
        const bool one = lit.stored_light && lit.stored_light->cubes.size() == 1 && lit.stored_light->cubes[0].samples.size() == 1;
        Expect(one && lit.stored_light->centre == Vector{ 50, 100, 20 } && lit.stored_light->extent == 100, "and its light");
        if (one)
        {
            const LightSample& sample = lit.stored_light->cubes[0].samples[0];
            Expect(sample.place == Vector{ 10, 20, 30 } && sample.radius == 5 && sample.directions[3] == 3 && sample.colours[0][0] == 4 && sample.colours[2][3] == 15 && sample.in_shadow, "a place with its light");
        }
        const Level dark = ReadLevel(m, *find(u"Dark"));
        Expect(!dark.has_walls && !dark.stored_light && !ReadLevel(m, *find(u"Open")).has_walls, "one without walls and light");
        Expect(Fails([&] { ReadLevel(m, *find(u"Odd")); }, ""), "one that says something else");
        EngineState state;
        ReadLevel(m, state, *find(u"Open")), ReadLevel(m, state, *find(u"Dark"));
        Expect(state.own_light == std::vector<std::u16string>{ u"levels" }, "a package that leaves out the stored light of others, noted once");
        ScriptObject& made = *world.Create(program.Find(u"Levels.Other"), u"made");
        Expect(Fails([&] { ReadLevel(m, made); }, "no package"), "one that has no file");
    }

    void Sorts()
    {
        std::vector<LightSample> samples;
        const auto add = [&](float x, float y, float z, float radius) {
            LightSample one{};
            one.place = { x, y, z }, one.radius = radius;
            samples.push_back(one);
        };
        const auto sort = [&] { return SortLight({ -100, -100, -50 }, { 100, 100, 50 }, samples); };
        for (int i = 0; i < 4; i++)
            add(50, 50, 50, 1);
        StoredLight light = sort();
        Expect(light.cubes.size() == 1 && light.cubes[0].samples.size() == 4 && light.extent == 100 && light.centre == Vector{ 0, 0, 0 }, "a few are together");
        add(-50, 50, -50, 1), add(0, 0, 0, 90), add(50, -50, 50, 1);
        light = sort();
        const auto part = [&](size_t which) { return light.cubes[0].parts[which]; };
        Expect(light.cubes.size() == 4 && light.cubes[0].samples.size() == 1 && light.cubes[0].samples[0].radius == 90, "more are parted, but for one that is too large");
        Expect(part(7) != LightCube::kNone && light.cubes[part(7)].samples.size() == 4 && part(2) != LightCube::kNone && light.cubes[part(2)].samples[0].place.x == -50 && part(5) != LightCube::kNone && part(0) == LightCube::kNone, "each to its side");
        samples.clear();
        for (int i = 0; i < 200; i++)
            add(33.3f, 44.4f, -21.0f, 0);
        light = sort();
        size_t all = 0, most = 0;
        for (const LightCube& cube : light.cubes)
            all += cube.samples.size(), most = std::max(most, cube.samples.size());
        Expect(all == 200 && most == 200 && light.cubes.size() > 5 && light.cubes.size() < 20, "cubes do not get smaller for ever");
    }
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    try
    {
        Sorts(), Reads();
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
