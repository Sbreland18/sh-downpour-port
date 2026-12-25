// What the engine does to a level before the first tick, on a small package made here (no game data): event graphs inside each other
// with variables that stand for others, and actors and components after loading. The comparison with the original is tools/check_levels.py.

#include "level_start.h"
#include "test_package.h"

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
}

int main()
{
    Maker m;
    Builder build{ m };
    const int32_t root = m.Add("Class", "Object", 0);
    const auto element = [&](const char* kind, const char* name, int32_t detail) {
        std::vector<Member> one{ { name, kind, 0, detail } };
        return build.Variables(root, one, 0);
    };
    const auto structure = [&](const char* name, std::vector<Member> members) {
        const int32_t object = m.Add("ScriptStruct", name, root);
        build.Begin(object, false, build.Variables(object, members, 0), nullptr);
        m.Data(object).U32(0), m.PutName(m.Data(object), "None");
        return object;
    };
    const auto add = [&](const char* name, int32_t parent, std::vector<Member> variables, const std::vector<std::pair<const char*, int32_t>>& functions = {}, int32_t object = 0) {
        const Builder::Class c = build.AddClass(name, parent, variables, functions, 0, "None", object);
        m.PutName(m.Data(c.defaults), "None");
        return c.object;
    };
    const int32_t objects = element("ObjectProperty", "Objects_Element", root);
    const auto one = [&](const char* name) { return Member{ name, "ObjectProperty", 0, root }; };
    const auto list = [&](const char* name) { return Member{ name, "ArrayProperty", 0, objects }; };
    const auto flag = [](const char* name) { return Member{ name, "BoolProperty" }; };
    const int32_t link = structure("SeqVarLink", { list("LinkedVariables"), { "LinkVar", "NameProperty" } }), links = element("StructProperty", "Links_Element", link);
    const int32_t channels = structure("LightingChannelContainer", { flag("BSP"), flag("Static"), flag("Dynamic"), flag("CompositeDynamic") });

    add("Object", 0, { one("Outer"), { "Name", "NameProperty" } }, {}, root);
    // Event graphs.
    const int32_t part = add("SequenceObject", root, { one("ParentSequence"), { "ObjComment", "StrProperty" }, { "ObjColor", "IntProperty" } });
    const int32_t variable = add("SequenceVariable", part, { { "VarName", "NameProperty" } });
    add("SeqVar_External", variable, { one("ExpectedType") });
    add("SeqVar_Named", variable, { one("ExpectedType"), { "FindVarName", "NameProperty" } });
    const int32_t op = add("SequenceOp", part, { { "VariableLinks", "ArrayProperty", 0, links } });
    add("Sequence", op, { list("SequenceObjects"), list("NestedSequences") });
    add("SeqAct_Delay", op, { { "DefaultDuration", "FloatProperty" }, { "Duration", "FloatProperty" } });
    add("SeqAct_Interp", op, { flag("bIsPlaying") });
    const int32_t event = m.Add("Class", "SequenceEvent", 0);
    const Builder::Function told = build.Add(event, "RegisterEvent", 0, kDefined, {}, [](Code& c, const auto&) { c.Do(Op::Return).Do(Op::Nothing); });
    add("SequenceEvent", op, { one("Originator"), flag("bRegistered") }, { { "RegisterEvent", told.object } }, event);
    // Actors and components.
    const int32_t actor = add("Actor", root, { one("Owner"), one("Base"), list("Attached"), list("Children"), list("Components"), list("GeneratedEvents"), flag("bDeleteMe"), one("CollisionComponent"), { "CollisionType", "ByteProperty" },
                                               flag("bCollideActors"), flag("bBlockActors") });
    const int32_t streaming = add("LevelStreaming", root, { { "PackageName", "NameProperty" } });
    add("WorldInfo", actor, { list("StreamingLevels") });
    add("PrimitiveComponent", root, { flag("bUsePrecomputedShadows"), one("LightEnvironment"), flag("bEnabled"), { "LightingChannels", "StructProperty", 0, channels }, { "MaxDrawDistance", "FloatProperty" }, { "CachedMaxDrawDistance", "FloatProperty" } });
    static_cast<void>(streaming);

    std::string error;
    auto package = Package::Parse(m.Finish(), error);
    ScriptProgram program;
    if (!package || !program.Add(u"Engine", std::move(*package), error))
    {
        std::printf("FAIL: %s\n", error.c_str());
        return 1;
    }
    try
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        const auto name = [&](const char16_t* n) { return ScriptName{ world.Names().Index(n), 0 }; };
        const auto field = [&]<typename T>(ScriptObject& o, const char16_t* n, T*) -> T& { return *reinterpret_cast<T*>(o.data + o.type->by_name.at(name(n))->offset); };
        const auto ref = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return field(o, n, static_cast<ScriptObject**>(nullptr)); };
        const auto array = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return field(o, n, static_cast<ScriptArray*>(nullptr)); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return field(o, n, static_cast<float*>(nullptr)); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return field(o, n, static_cast<bool*>(nullptr)); };
        const auto named = [&](ScriptObject& o, const char16_t* n) -> ScriptName& { return field(o, n, static_cast<ScriptName*>(nullptr)); };
        const auto at = [](const ScriptArray& a, int32_t i) -> ScriptObject*& { return reinterpret_cast<ScriptObject**>(a.data)[i]; };
        const auto element_of = [&](ScriptObject& o, const char16_t* n) -> const ObjectVariable& { return *o.type->by_name.at(name(n))->element; };
        const auto put = [&](ScriptObject& o, const char16_t* n, ScriptObject* what) {
            ScriptArray& a = array(o, n);
            InsertInArray(element_of(o, n), a, a.count, 1);
            at(a, a.count - 1) = what;
        };
        const auto holds = [&](ScriptObject& o, const char16_t* n, std::vector<ScriptObject*> what) {
            const ScriptArray& a = array(o, n);
            bool same = size_t(a.count) == what.size();
            for (size_t i = 0; same && i < what.size(); i++)
                same = at(a, int32_t(i)) == what[i];
            return same;
        };
        const auto make = [&](const char16_t* cls, const char16_t* path) {
            ScriptObject* o = world.Create(program.Find(std::u16string(u"Engine.") + cls), path);
            const std::u16string whole = path;
            named(*o, u"Name") = name(whole.substr(whole.find_last_of(u'.') + 1).c_str());
            return o;
        };
        // Another link of an operation, to these variables.
        const auto connect = [&](ScriptObject& o, std::vector<ScriptObject*> what, const char16_t* link_var = nullptr) {
            ScriptArray& a = array(o, u"VariableLinks");
            const ObjectVariable& e = element_of(o, u"VariableLinks");
            InsertInArray(e, a, a.count, 1);
            std::byte* data = a.data + size_t(a.count - 1) * e.element_size;
            const ObjectVariable& variables = *e.structure->by_name.at(name(u"LinkedVariables"));
            ScriptArray& to = *reinterpret_cast<ScriptArray*>(data + variables.offset);
            for (ScriptObject* v : what)
            {
                InsertInArray(*variables.element, to, to.count, 1);
                at(to, to.count - 1) = v;
            }
            if (link_var)
                *reinterpret_cast<ScriptName*>(data + e.structure->by_name.at(name(u"LinkVar"))->offset) = name(link_var);
        };
        const auto linked = [&](ScriptObject& o, int32_t i, std::vector<ScriptObject*> what) {
            const ScriptArray& a = array(o, u"VariableLinks");
            if (i >= a.count)
                return false;
            const ObjectVariable& e = element_of(o, u"VariableLinks");
            const ScriptArray& to = *reinterpret_cast<const ScriptArray*>(a.data + size_t(i) * e.element_size + e.structure->by_name.at(name(u"LinkedVariables"))->offset);
            bool same = size_t(to.count) == what.size();
            for (size_t k = 0; same && k < what.size(); k++)
                same = at(to, int32_t(k)) == what[k];
            return same;
        };
        const auto inside = [&](ScriptObject& graph, std::vector<ScriptObject*> what) {
            for (ScriptObject* o : what)
            {
                put(graph, u"SequenceObjects", o);
                if (o)
                    ref(*o, u"ParentSequence") = &graph;
            }
        };

        // main { door, light(varname Lamp), use -> named Lamp; inner { act -> external Which, named Lamp } with inner.Which -> door }
        ScriptObject &main = *make(u"Sequence", u"main"), &inner = *make(u"Sequence", u"main.inner"), &door = *make(u"SequenceVariable", u"main.door"), &lamp = *make(u"SequenceVariable", u"main.lamp"),
                     &use = *make(u"SequenceOp", u"main.use"), &by_name = *make(u"SeqVar_Named", u"main.by_name"), &act = *make(u"SequenceOp", u"main.inner.act"), &which = *make(u"SeqVar_External", u"main.inner.Which"),
                     &far = *make(u"SeqVar_Named", u"main.inner.far"), &lost = *make(u"SeqVar_Named", u"main.inner.lost"), &touch = *make(u"SequenceEvent", u"main.touch"), &box = *make(u"Actor", u"box");
        named(lamp, u"VarName") = name(u"Lamp");
        for (ScriptObject* v : { &by_name, &far })
            ref(*v, u"ExpectedType") = &door, named(*v, u"FindVarName") = name(u"Lamp");
        ref(lost, u"ExpectedType") = &door, named(lost, u"FindVarName") = name(u"Nothing");
        inside(main, { &door, nullptr, &lamp, &use, &by_name, &touch, &inner });
        inside(inner, { &act, &which, &far, &lost });
        connect(use, {});
        connect(use, { &by_name, &door });
        connect(use, { nullptr });
        connect(inner, { &door, nullptr }, u"Which");
        connect(act, { &which, &far });
        connect(act, { &door, &which });
        connect(act, { &lost });
        ref(touch, u"Originator") = &box;
        put(inner, u"NestedSequences", &use);
        StartSequence(machine, main);
        Expect(array(main, u"SequenceObjects").count == 6 && holds(main, u"NestedSequences", { &inner }) && array(inner, u"NestedSequences").count == 0, "a graph knows those inside it, and has no empty places");
        Expect(array(use, u"VariableLinks").count == 1 && linked(use, 0, { &door, &lamp }), "links without variables go, and a name finds its variable");
        Expect(linked(act, 0, { &door, &lamp }) && linked(act, 1, { &door }) && linked(act, 2, {}), "variables of the graph around, by link and by name");
        Expect(holds(box, u"GeneratedEvents", { &touch }) && yes(touch, u"bRegistered"), "an actor knows its events");
        StartSequence(machine, main);
        Expect(array(box, u"GeneratedEvents").count == 1 && holds(main, u"NestedSequences", { &inner }) && linked(act, 0, { &door, &lamp }), "a second start changes nothing");

        ScriptObject &film = *make(u"SeqAct_Interp", u"main.film"), &level = *make(u"Sequence", u"level"), &stands = *make(u"SeqVar_External", u"level.stands"), &op_there = *make(u"SequenceOp", u"level.op");
        inside(level, { &stands, &op_there });
        connect(op_there, { &stands });
        JoinSequence(machine, level, main);
        StartSequence(machine, level);
        Expect(ref(level, u"ParentSequence") == &main && holds(main, u"NestedSequences", { &inner, &level }) && linked(op_there, 0, {}), "a streamed level's graph joins the world's");
        inside(level, { &film });
        StartSequence(machine, level);
        yes(film, u"bIsPlaying") = true;
        bool refused = false;
        try
        {
            StartSequence(machine, level);
        }
        catch (const NotWritten&)
        {
            refused = true;
        }
        Expect(refused, "a running film is not passed over in silence");

        ScriptObject &info = *make(u"WorldInfo", u"info"), &stream = *make(u"LevelStreaming", u"stream");
        named(stream, u"PackageName") = name(u"Cave");
        put(info, u"StreamingLevels", nullptr), put(info, u"StreamingLevels", &stream);
        Expect(Streams(machine, info, u"Cave") && !Streams(machine, info, u"Lake"), "which level streams another");

        // After loading.
        ScriptObject &new_graph = *make(u"Sequence", u"g"), &wait = *make(u"SeqAct_Delay", u"g.wait"), &from = *make(u"SeqAct_Delay", u"from");
        ref(wait, u"Outer") = &new_graph;
        wait.object_template = &from;
        field(wait, u"ObjComment", static_cast<std::u16string*>(nullptr)) = u"for the editor";
        real(from, u"DefaultDuration") = real(from, u"Duration") = real(wait, u"Duration") = 1.0f;
        real(wait, u"DefaultDuration") = 3.0f;
        put(new_graph, u"SequenceObjects", nullptr), put(new_graph, u"SequenceObjects", &wait), put(new_graph, u"SequenceObjects", nullptr);
        for (ScriptObject* o : { &new_graph, &wait })
            AfterLoading(machine, *o);
        Expect(ref(wait, u"ParentSequence") == &new_graph && field(wait, u"ObjComment", static_cast<std::u16string*>(nullptr)).empty() && real(wait, u"Duration") == 3.0f && holds(new_graph, u"SequenceObjects", { &wait }), "parts of an event graph after loading");
        ScriptObject& stands_for = *make(u"SeqVar_Named", u"g.v");
        ref(stands_for, u"ExpectedType") = world.Refer(program.Find(u"Engine.SeqAct_Delay").package, program.Find(u"Engine.SeqAct_Delay").object);
        field(*world.Load(u"Engine.Default__SeqAct_Delay"), u"ObjColor", static_cast<int32_t*>(nullptr)) = 77;
        AfterLoading(machine, stands_for);
        Expect(field(stands_for, u"ObjColor", static_cast<int32_t*>(nullptr)) == 77, "a variable has the colour of what it stands for");

        ScriptObject &cart = *make(u"Actor", u"cart"), &rider = *make(u"Actor", u"rider"), &gone = *make(u"Actor", u"gone"), &other = *make(u"Actor", u"other");
        ref(rider, u"Base") = ref(gone, u"Base") = &cart;
        yes(gone, u"bDeleteMe") = true;
        for (ScriptObject* o : { static_cast<ScriptObject*>(nullptr), &gone, &rider, &other })
            put(cart, u"Attached", o);
        ref(cart, u"Owner") = &box;
        AfterLoading(machine, cart);
        Expect(holds(cart, u"Attached", { &rider }) && holds(box, u"Children", { &cart }), "actors after loading");

        ScriptObject &mesh = *make(u"PrimitiveComponent", u"cart.mesh"), &light = *make(u"PrimitiveComponent", u"cart.light");
        const auto channel = [&](ScriptObject& o, const char16_t* n) -> bool& {
            const ObjectVariable& v = *o.type->by_name.at(name(u"LightingChannels"));
            return *reinterpret_cast<bool*>(o.data + v.offset + v.structure->by_name.at(name(n))->offset);
        };
        for (const char16_t* n : { u"BSP", u"Static", u"Dynamic", u"CompositeDynamic" })
            channel(mesh, n) = channel(light, n) = true;
        yes(light, u"bEnabled") = yes(mesh, u"bUsePrecomputedShadows") = true;
        ref(mesh, u"LightEnvironment") = &light;
        real(mesh, u"MaxDrawDistance") = 100.0f, real(mesh, u"CachedMaxDrawDistance") = 50.0f;
        real(light, u"MaxDrawDistance") = 100.0f;
        AfterLoading(machine, mesh), AfterLoading(machine, light);
        Expect(!yes(light, u"bEnabled") && channel(mesh, u"BSP") && channel(mesh, u"Static") && !channel(light, u"BSP") && !channel(light, u"Static") && !channel(light, u"CompositeDynamic") && channel(light, u"Dynamic"), "what a component is lit by");
        Expect(real(mesh, u"CachedMaxDrawDistance") == 50.0f && real(light, u"CachedMaxDrawDistance") == 100.0f, "how far a component is seen");
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
