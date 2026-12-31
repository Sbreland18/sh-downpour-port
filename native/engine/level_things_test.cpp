// Things as they are stored in a level, on two small packages made here (no game data): actors whose components know of each other, and the lights
// of a collection. The comparison with the original is tools/check_levels.py.

#include "fields.h"
#include "level_start.h"
#include "test_words.h"

#include <bit>
#include <cmath>
#include <cstdio>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    std::vector<uint8_t> Core()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        t.Class("Object", 0, { One("Outer", root), Named("Name") }, root), t.Class("Component", root, {});
        return m.Finish();
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Import("Core", "Object");
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Structure("Plane", "real: X Y Z W"), words.Structure("Matrix", "Plane: XPlane YPlane ZPlane WPlane");
        const int32_t component = t.Class("ActorComponent", m.Import("Core", "Component"), {});
        const int32_t around = t.Class("LightEnvironmentComponent", component, words("flag: bEnabled"));
        const int32_t mesh = t.Class("MeshComponent", component, words("part: LightEnvironment ShadowParent whole: Count"));
        const int32_t light = t.Class("LightComponent", component, words("Matrix: WorldToLight LightToWorld")), point = t.Class("PointLightComponent", light, words("Matrix: CachedParentToWorld"));
        const int32_t sun = t.Class("DirectionalLightComponent", light, {});
        const int32_t actor = t.Class("Actor", root, words("one: Owner Base CollisionComponent things: Attached Children parts: Components AllComponents flag: bDeleteMe bCollideActors bBlockActors byte: CollisionType ReplicatedCollisionType"));
        const int32_t cart = t.Class("Cart", actor, words("part: Mesh Light"));
        const int32_t lights = t.Class("StaticLightCollectionActor", actor, words("parts: LightComponents"));

        const auto value = [&](Bytes& b, const char* name, const char* type, uint32_t size) { m.PutName(b, name), m.PutName(b, type), b.U32(size), b.U32(0); };
        const auto refer = [&](Bytes& b, const char* name, int32_t to) { value(b, name, "ComponentProperty", 4), b.U32(uint32_t(to)); };
        // The cart that the others are made from, with its two parts, of which one knows of the other
        const int32_t like = m.AddOf(cart, "LikeThis", 0);
        const auto part = [&](int32_t cls, const char* name, int32_t outer, int32_t from) {
            const int32_t object = m.AddOf(cls, name, outer, 0, from);
            m.Data(object).U32(0), m.Data(object).U32(0);
            return object;
        };
        const auto finish = [&](int32_t object) { m.PutName(m.Data(object), "None"); };
        const int32_t its_light = part(around, "MyLight", like, 0), its_mesh = part(mesh, "MyMesh", like, 0);
        refer(m.Data(its_mesh), "LightEnvironment", its_light), finish(its_mesh), finish(its_light);
        m.Data(like).U32(0), refer(m.Data(like), "Mesh", its_mesh), refer(m.Data(like), "Light", its_light), finish(like);
        // One with both parts stored, and one that only has its own mesh
        for (const bool both : { true, false })
        {
            const int32_t one = m.AddOf(cart, both ? "Both" : "Half", 0, 0, like);
            m.Data(one).U32(0);
            const int32_t own_mesh = part(mesh, "OwnMesh", one, its_mesh);
            value(m.Data(own_mesh), "Count", "IntProperty", 4), m.Data(own_mesh).U32(both ? 1 : 2), finish(own_mesh);
            if (both)
                finish(part(around, "OwnLight", one, its_light));
            finish(one);
        }

        const int32_t all = m.AddOf(lights, "Lights", 0);
        const int32_t first = part(sun, "Sun", all, 0), second = part(point, "Lamp", all, 0);
        finish(first), finish(second);
        Bytes& b = m.Data(all);
        b.U32(0), value(b, "LightComponents", "ArrayProperty", 12), b.U32(2), b.U32(uint32_t(first)), b.U32(uint32_t(second)), finish(all);
        for (const float up : { 100.0f, 200.0f })
            for (const float v : { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f, 10.0f, 20.0f, up, 1.0f }) // x is up
                b.U32(std::bit_cast<uint32_t>(v));
        return m.Finish();
    }
}

int main()
try
{
    ScriptProgram program;
    std::string error;
    for (const auto& [name, file] : { std::pair(u"Core", Core()), std::pair(u"Engine", Engine()) })
    {
        auto package = Package::Parse(file, error);
        if (!package || !program.Add(name, std::move(*package), error))
            return std::printf("FAIL: %s\n", error.c_str()), 1;
    }
    ObjectWorld world(program);
    ScriptMachine m(program, world);
    const auto thing = [&](const char16_t* path) -> ScriptObject& {
        ScriptObject* const o = world.Find(std::u16string(u"Engine.") + path);
        if (!o)
            throw ScriptError("a thing of the test is not there");
        return *m.Use(o);
    };
    const auto in = [&](ScriptObject& o, const char16_t* name) { return Field<ScriptObject*>(m, o, name); };

    ScriptObject& both = thing(u"Both"); // first its mesh, then the cart around it, as a level is read
    Expect(in(both, u"Mesh") == &thing(u"Both.OwnMesh") && in(both, u"Light") == &thing(u"Both.OwnLight"), "an actor's own parts are in the places of its template's");
    Expect(in(thing(u"Both.OwnMesh"), u"LightEnvironment") == in(both, u"Light") && !in(thing(u"Both.OwnMesh"), u"ShadowParent") && Field<int32_t>(m, thing(u"Both.OwnMesh"), u"Count") == 1, "and they know of each other");
    ScriptObject& mesh = thing(u"Half.OwnMesh");
    ScriptObject* const light = in(thing(u"Half"), u"Light");
    Expect(light && light != &thing(u"LikeThis.MyLight") && light->path.starts_with(u"Engine.Half.") && in(mesh, u"LightEnvironment") == light, "also of one that is made because it is not stored");
    Expect(in(thing(u"LikeThis.MyMesh"), u"LightEnvironment") == &thing(u"LikeThis.MyLight"), "the template keeps its own");

    ScriptObject& lights = thing(u"Lights");
    AfterLoading(m, lights);
    const auto& to = Field<Matrix>(m, thing(u"Lights.Sun"), u"WorldToLight").m;
    const auto& from = Field<Matrix>(m, thing(u"Lights.Sun"), u"LightToWorld").m;
    const auto near = [](float a, float b) { return std::fabs(a - b) < 0.0001f; };
    Expect(near(to[0][2], 0) && near(to[1][2], 0) && near(to[2][2], 1) && near(from[3][0], 10) && near(from[3][1], 20) && near(from[3][2], 100), "a light without a radius in a collection shines along its x axis");
    Expect(near(Field<Matrix>(m, thing(u"Lights.Lamp"), u"CachedParentToWorld").m[3][2], 200) && Field<Matrix>(m, thing(u"Lights.Lamp"), u"LightToWorld").m[3][2] == 0, "a lamp keeps the place for later");
    Expect(Field<ScriptArray>(m, lights, u"Components").count == 2 && Field<ScriptArray>(m, lights, u"LightComponents").count == 0, "they become its components");

    std::printf("%d failure(s)\n", g_failures);
    return g_failures != 0;
}
catch (const std::exception& e)
{
    std::printf("FAIL: %s\n", e.what());
    return 1;
}
