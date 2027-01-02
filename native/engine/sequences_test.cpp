// Event graphs at work, on a small package made here (no game data): impulses and delays, variables, graphs inside each other, what
// steps do to actors, and those that fade the picture, play sounds and load parts of the world. The comparison with the original is
// native/parity/script_test.cpp.

#include "sequences.h"
#include "test_package.h"

#include <cstdio>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    constexpr uint64_t kOut = 0x100, kOptional = 0x10;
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
    const auto element = [&](const char* kind, const std::string& name, int32_t detail) {
        const int32_t object = m.Add(kind, name, root);
        Bytes& b = m.Data(object);
        b.U32(0), m.PutName(b, "None"), b.U32(0), b.U32(1), b.U32(0), b.U32(0);
        if (detail || std::strcmp(kind, "ByteProperty") == 0)
            b.U32(uint32_t(detail));
        return object;
    };
    const auto structure = [&](const char* name, std::vector<Member> members) {
        const int32_t object = m.Add("ScriptStruct", name, root);
        build.Begin(object, false, build.Variables(object, members, 0), nullptr);
        m.Data(object).U32(0), m.PutName(m.Data(object), "None");
        return object;
    };
    const int32_t objects = element("ObjectProperty", "Objects_Element", root), numbers = element("IntProperty", "Ints_Element", 0), reals = element("FloatProperty", "Floats_Element", 0), names = element("NameProperty", "Names_Element", 0);
    const auto one = [&](const char* name) { return Member{ name, "ObjectProperty", 0, root }; };
    const auto list = [&](const char* name, int32_t of = 0) { return Member{ name, "ArrayProperty", 0, of ? of : objects }; };
    const auto flag = [](const char* name) { return Member{ name, "BoolProperty" }; };
    const auto whole = [](const char* name) { return Member{ name, "IntProperty" }; };
    const auto real = [](const char* name) { return Member{ name, "FloatProperty" }; };
    const auto text = [](const char* name) { return Member{ name, "StrProperty" }; };
    const auto named = [](const char* name) { return Member{ name, "NameProperty" }; };
    const auto byte = [](const char* name) { return Member{ name, "ByteProperty" }; };
    const auto list_of = [&](const char* name, std::vector<Member> members) { return element("StructProperty", std::string(name) + "_Element", structure(name, std::move(members))); };
    const int32_t vector = structure("Vector", { real("X"), real("Y"), real("Z") }), pair = structure("Vector2D", { real("X"), real("Y") });
    const auto place = [&](const char* name) { return Member{ name, "StructProperty", 0, vector }; };

    struct Function
    {
        const char* name;
        std::vector<Member> parameters;
        bool native = false, answers = false;
        int32_t calls = 0; // a function that gets its parameter
    };
    const auto add = [&](const char* name, int32_t parent, std::vector<Member> variables = {}, std::vector<Function> functions = {}, int32_t object = 0) {
        if (!object)
            object = m.Add("Class", name, 0);
        std::vector<std::pair<const char*, int32_t>> all;
        int32_t last = 0;
        for (Function& f : functions)
        {
            for (Member& p : f.parameters)
                p.flags |= kParameter;
            if (f.answers)
                f.parameters.push_back({ "ReturnValue", "BoolProperty", kParameter | kResult });
            const int32_t calls = f.calls ? last : 0;
            last = build.Add(object, f.name, 0, kDefined | (f.native ? kNative : 0), f.parameters, [&](Code& c, const std::vector<Member>& v) {
                if (calls)
                    c.Variable(Op::FinalFunction, calls).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters);
                c.Do(Op::Return).Do(f.answers ? Op::False : Op::Nothing);
            }).object;
            all.push_back({ f.name, last });
        }
        const Builder::Class c = build.AddClass(name, parent, variables, all, 0, "None", object);
        m.PutName(m.Data(c.defaults), "None");
        return c.object;
    };
    const auto out = [](Member v) { return v.flags |= kOut, v; };
    const auto result = [](Member v) { return v.flags |= kResult, v; };

    add("Object", 0, { one("Outer"), named("Name") }, {}, root);
    const int32_t part = add("SequenceObject", root, { one("ParentSequence"), text("ObjComment"), whole("ObjInstanceVersion"), flag("bOutputObjCommentToScreen") },
        { { "GetObjClassVersion", { { "ReturnValue", "IntProperty", kResult } }, true } });
    const int32_t follow = list_of("SeqOpOutputInputLink", { one("LinkedOp"), whole("InputLinkIdx") });
    const int32_t inputs = list_of("SeqOpInputLink", { text("LinkDesc"), flag("bHasImpulse"), flag("bDisabled"), whole("QueuedActivations"), one("LinkedOp"), real("ActivateDelay") });
    const int32_t outputs = list_of("SeqOpOutputLink", { list("Links", follow), text("LinkDesc"), flag("bHasImpulse"), flag("bDisabled"), one("LinkedOp"), real("ActivateDelay") });
    const int32_t variables = list_of("SeqVarLink", { one("ExpectedType"), list("LinkedVariables"), text("LinkDesc"), named("PropertyName"), flag("bAllowAnyType"), flag("bModifiesLinkedObject") });
    const int32_t events = list_of("SeqEventLink", { list("LinkedEvents"), text("LinkDesc") });
    const int32_t op = add("SequenceOp", part,
        { flag("bActive"), flag("bLatentExecution"), flag("bAutoActivateOutputLinks"), whole("ActivateCount"), whole("PlayerIndex"), byte("GamepadID"), list("InputLinks", inputs), list("OutputLinks", outputs),
            list("VariableLinks", variables), list("EventLinks", events) },
        { { "Activated", {} }, { "Deactivated", {} }, { "HasLinkedOps", { { "bConsiderInputLinks", "BoolProperty", kOptional } }, true, true }, { "GetObjectVars", { out(list("objVars")), text("inDesc") }, true },
            { "GetBoolVars", { out(list("boolVars", element("ByteProperty", "Bytes_Element", 0))), text("inDesc") }, true }, { "ActivateNamedOutputLink", { text("LinkDesc") }, true, true }, { "PopulateLinkedVariableValues", {}, true },
            { "PublishLinkedVariableValues", {}, true }, { "ForceActivateInput", { whole("InputIdx") }, true } });
    const int32_t later = list_of("ActivateOp", { one("ActivatorOp"), one("Op"), whole("InputIdx"), real("RemainingDelay") });
    const int32_t queued = list_of("QueuedActivationInfo", { one("ActivatedEvent"), one("InOriginator"), one("InInstigator"), list("ActivateIndices", numbers), flag("bPushTop") });
    add("Sequence", op, { flag("bEnabled"), list("SequenceObjects"), list("NestedSequences"), list("ActiveSequenceOps"), list("UnregisteredEvents"), list("DelayedActivatedOps", later), list("QueuedActivations", queued) },
        { { "SetEnabled", { flag("bInEnabled") }, true }, { "FindSeqObjectsByClass", { one("DesiredClass"), flag("bRecursive"), out(list("OutputObjects")) }, true } });
    const int32_t event = add("SequenceEvent", op,
        { one("Originator"), one("Instigator"), whole("TriggerCount"), whole("MaxTriggerCount"), real("ActivationTime"), real("ReTriggerDelay"), flag("bEnabled"), flag("bPlayerOnly"), flag("bClientSideOnly"), list("DuplicateEvts") },
        { { "Toggled", {} }, { "CheckActivate", { one("InOriginator"), one("InInstigator"), flag("bTest"), out(list("ActivateIndices", numbers)), flag("bPushTop") }, true, true } });
    add("SeqEvent_SequenceActivated", event), add("SeqEvent_RemoteEvent", event, { named("EventName") });
    add("SeqEvent_Touch", event, { list("ClassProximityTypes"), list("IgnoredClassProximityTypes"), list("TouchedList"), flag("bForceOverlapping"), flag("bUseInstigator"), flag("bAllowDeadPawns") }), add("SeqEvent_Used", event);

    const int32_t variable = add("SequenceVariable", part);
    add("SeqVar_Bool", variable, { whole("bValue") });
    const int32_t a_number = add("SeqVar_Int", variable, { whole("IntValue") }), a_real = add("SeqVar_Float", variable, { real("FloatValue") });
    add("SeqVar_RandomInt", a_number, { whole("Min"), whole("Max") }), add("SeqVar_RandomFloat", a_real, { real("Min"), real("Max") });
    add("SeqVar_String", variable, { text("StrValue") }), add("SeqVar_Vector", variable, { place("VectValue") });
    const int32_t an_object = add("SeqVar_Object", variable, { one("ObjValue"), place("ActorLocation") });
    add("SeqVar_ObjectList", an_object, { list("ObjList") }), add("SeqVar_Player", an_object, { list("Players"), flag("bAllPlayers"), whole("PlayerIdx") }), add("SeqVar_Character", an_object, { one("PawnClass") }), add("SeqVar_Group", an_object);

    const int32_t action = add("SequenceAction", op, { named("HandlerName"), flag("bCallHandler"), list("Targets") });
    add("SeqAct_Toggle", action), add("SeqAct_ActivateRemoteEvent", action, { one("Instigator"), named("EventName") }), add("SeqAct_FinishSequence", action), add("SeqAct_AndGate", action), add("SeqAct_Interp", action);
    add("SeqAct_SetBool", action, { flag("DefaultValue") }), add("SeqAct_SetInt", action, { list("Value", numbers), whole("Target") }), add("SeqAct_Delay", action, { real("Duration"), real("RemainingTime"), real("LastUpdateTime"), flag("bDelayActive"), flag("bStartWillRestart") });
    add("SeqAct_Gate", action, { flag("bOpen"), whole("AutoCloseCount"), whole("CurrentCloseCount") }), add("SeqAct_Switch", action, { list("Indices", numbers), whole("IncrementAmount"), flag("bLooping"), flag("bAutoDisableLinks") });
    add("SeqAct_Values", action, { real("Sum"), list("Reals", reals), text("Words"), place("Where"), one("Thing"), list("Things"), flag("bAll"), whole("Count") });
    const int32_t latent = add("SeqAct_Latent", action, { list("LatentActors"), flag("bAborted") }, { { "Update", { real("DeltaTime") }, false, true } });
    add("SeqAct_ActorFactory", latent, { flag("bEnabled"), flag("bIsSpawning"), one("Factory"), list("SpawnPoints"), list("SpawnLocations"), whole("SpawnCount"), whole("SpawnedCount"), real("RemainingDelay") });
    add("SeqAct_CameraFade", action, { whole("FadeColor"), { "FadeAlpha", "StructProperty", 0, pair }, real("FadeOpacity"), real("FadeTime"), flag("bPersistFade"), real("FadeTimeRemaining"), list("CachedPCs") });
    add("SeqAct_PlaySound", latent, { one("PlaySound"), real("ExtraDelay"), real("SoundDuration"), real("FadeInTime"), real("FadeOutTime"), real("VolumeMultiplier"), real("PitchMultiplier"), flag("bSuppressSubtitles"), flag("bStopped") });
    for (const char* name : { "SeqAct_LevelStreaming", "SeqAct_LevelVisibility" })
        add(name, latent, { one("Level"), named("LevelName"), flag("bMakeVisibleAfterLoad"), flag("bShouldBlockOnLoad") });
    add("SeqAct_MultiLevelStreaming", latent, { list("Levels", list_of("LevelStreamingNameCombo", { one("Level"), named("LevelName") })), flag("bMakeVisibleAfterLoad"), flag("bShouldBlockOnLoad"), flag("bUnloadAllOtherLevels") });
    add("SeqAct_WaitForLevelsVisible", latent, { list("LevelNames", names), flag("bShouldBlockOnLoad") });
    const int32_t condition = add("SequenceCondition", op);
    add("SeqCond_CompareBool", condition, { flag("bResult") }), add("SeqCond_CompareInt", condition, { whole("ValueA"), whole("ValueB") }), add("SeqCond_CompareFloat", condition, { real("ValueA"), real("ValueB") });
    add("SeqCond_Increment", condition, { whole("ValueA"), whole("ValueB"), whole("IncrementAmount") });

    const int32_t actor = add("Actor", root, { one("Owner"), flag("bStatic"), flag("bTearOff"), flag("bDeleteMe"), flag("bPendingDelete"), flag("bForceAllowKismetModification"), byte("RemoteRole"), list("LatentActions"), place("Location"), whole("Turned") },
        { { "Note", { one("What") }, true }, { "OnToggle", { one("Action") }, false, false, 1 }, { "OnLatent", { one("Action") } }, { "GetALocalPlayerController", { result(one("ReturnValue")) }, true } });
    const int32_t controller = add("Controller", actor, { one("Pawn"), one("NextController"), flag("bIsPlayer") }, { { "Note", { one("What") }, true }, { "OnValues", { one("Action") }, false, false, 1 } });
    const std::vector<Member> status{ one("Level"), flag("bLoaded"), flag("bVisible"), flag("bBlock") };
    add("PlayerController", controller, { one("PlayerCamera") },
        { { "ClientMessage", { text("S") }, true }, { "ClientSetCameraFade", { flag("bOn"), whole("Color"), { "Alpha", "StructProperty", 0, pair }, real("Time") }, true },
            { "Kismet_ClientPlaySound", { one("Sound"), one("Source"), real("Volume"), real("Pitch"), real("FadeIn"), flag("bQuiet"), flag("bEverywhere") }, true },
            { "Kismet_ClientStopSound", { one("Sound"), one("Source"), real("FadeOut") }, true }, { "LevelStreamingStatusChanged", status, true },
            { "ClientUpdateLevelStreamingStatus", { named("PackageName"), flag("bLoaded"), flag("bVisible"), flag("bBlock") }, true } });
    add("Volume", actor, {}), add("Projectile", actor, { one("Instigator") }), add("Pawn", actor, { one("Controller"), one("NextPawn"), one("DrivenVehicle"), whole("Health") }), add("Camera", actor, { real("FadeAmount") });
    add("WorldInfo", actor, { one("ControllerList"), one("PawnList"), real("TimeSeconds"), real("TimeDilation"), byte("NetMode"), flag("bBegunPlay"), flag("bRequestedBlockOnAsyncLoading"), list("StreamingLevels") });
    const int32_t engine = add("Engine", root, { list("GamePlayers"), flag("bOnScreenKismetWarnings"), flag("bUseBackgroundLevelStreaming") });
    add("GameEngine", engine, { flag("bShouldCommitPendingMapChange"), list("PendingLevelStreamingStatusUpdates", list_of("LevelStreamingStatus", { named("PackageName"), flag("bShouldBeLoaded"), flag("bShouldBeVisible") })) }), add("LocalPlayer", root, { one("Actor"), whole("ControllerId") });
    add("LevelStreaming", root, { named("PackageName"), one("LoadedLevel"), flag("bIsVisible"), flag("bHasUnloadRequestPending"), flag("bShouldBeLoaded"), flag("bShouldBeVisible"), flag("bShouldBlockOnLoad") });
    const int32_t node = add("SoundNode", root, { list("ChildNodes") });
    add("SoundNodeWave", node, { real("Duration") }), add("SoundCue", root, { one("FirstNode"), real("Duration") }, { { "GetCueDuration", { result(real("ReturnValue")) }, true } });

    std::string error;
    auto package = Package::Parse(m.Finish(), error);
    ScriptProgram program;
    if (!package || !program.Add(u"Engine", std::move(*package), error))
    {
        std::printf("FAIL: %s\n", error.c_str());
        return 1;
    }
    // Steps of the game's own packages
    for (auto [owner, name, variables] : { std::tuple{ u"OurGameFramework", "SeqAct_ActivatePostProcess", std::vector<Member>{ byte("CurrentState") } }, std::tuple{ u"SHGame", "SeqAct_ModifyDynamicLightEnvironment", std::vector<Member>{} } })
    {
        Maker own;
        Builder own_build(own);
        const auto cls = [&](const char* called, const char* parent, std::vector<Member> its) { own.PutName(own.Data(own_build.AddClass(called, own.Import("Engine", parent), its, {}, 0, "None", own.Add("Class", called, 0)).defaults), "None"); };
        cls(name, "SequenceAction", variables);
        if (owner == std::u16string_view(u"SHGame"))
            cls("SeqEvent_Shockwave", "SequenceEvent", {});
        auto parsed = Package::Parse(own.Finish(), error);
        if (!parsed || !program.Add(owner, std::move(*parsed), error))
        {
            std::printf("FAIL: %s\n", error.c_str());
            return 1;
        }
    }
    try
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        EngineState state;
        RegisterEngineFunctions(machine, state);
        const auto name = [&](const char16_t* n) { return ScriptName{ world.Names().Index(n), 0 }; };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto count = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto size = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto call_it = [&](ScriptObject& o, const char16_t* n, auto... values) { // with a first result of 8 bytes at most
            uint64_t result = 0;
            const ScriptFunction* f = machine.FindFunction(o, name(n));
            alignas(16) std::byte block[256]{};
            size_t i = 0;
            ((*reinterpret_cast<decltype(values)*>(block + f->parameters.at(i++)->offset) = values), ...);
            machine.Call(o, *f, block, f->result ? reinterpret_cast<std::byte*>(&result) : nullptr);
            return result;
        };
        int made = 0;
        const auto make = [&](const char16_t* cls) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(std::u16string(u"Engine.") + cls), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto put = [&]<typename T>(ScriptObject& o, const char16_t* n, T what) {
            ScriptArray& a = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            reinterpret_cast<T*>(a.data)[a.count - 1] = what;
        };
        const auto link = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& a = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            return InList(machine, o, n, a, a.count - 1);
        };
        const auto inside_list = [&](const Members& of, const char16_t* n) -> std::byte* {
            ScriptArray& a = of.Get<ScriptArray>(n);
            const ObjectVariable& e = *of.Type().by_name.at(name(n))->element;
            InsertInArray(e, a, a.count, 1);
            return a.data + size_t(a.count - 1) * e.element_size;
        };
        // A step in a graph, with so many inputs and outputs.
        const auto step = [&](ScriptObject* graph, const char16_t* cls, int in_links = 1, int out_links = 1) -> ScriptObject& {
            ScriptObject& o = make(cls);
            for (int i = 0; i < in_links; i++)
                link(o, u"InputLinks");
            for (int i = 0; i < out_links; i++)
                link(o, u"OutputLinks");
            if (graph)
                put(*graph, u"SequenceObjects", &o), in(o, u"ParentSequence") = graph;
            return o;
        };
        const auto lead = [&](ScriptObject& from, int32_t output, ScriptObject& to, int32_t input = 0, float delay = 0) {
            const Members o = Steps::Output(machine, from, output);
            o.Get<float>(u"ActivateDelay") = delay;
            const Members f(machine, *o.Type().by_name.at(name(u"Links"))->element->structure, inside_list(o, u"Links"));
            f.Get<ScriptObject*>(u"LinkedOp") = &to, f.Get<int32_t>(u"InputLinkIdx") = input;
        };
        const auto use = [&](ScriptObject& o, const char16_t* description, const char16_t* type, std::vector<ScriptObject*> what, const char16_t* property = nullptr) {
            const Members l = link(o, u"VariableLinks");
            const DefinitionId id = program.Find(std::u16string(u"Engine.") + type);
            l.Get<ScriptObject*>(u"ExpectedType") = world.Refer(id.package, id.object);
            l.Get<std::u16string>(u"LinkDesc") = description;
            if (property)
                l.Get<ScriptName>(u"PropertyName") = name(property);
            for (ScriptObject* v : what)
                *reinterpret_cast<ScriptObject**>(inside_list(l, u"LinkedVariables")) = v;
        };
        const auto start = [&](ScriptObject& o, int32_t input = 0) { call_it(o, u"ForceActivateInput", input); };
        const auto fired = [&](ScriptObject& o) { return count(o, u"ActivateCount"); }; // how often it ran
        const auto refused = [&](const auto& what) {
            try
            {
                what();
            }
            catch (const NotWritten&)
            {
                return true;
            }
            catch (const ScriptError&)
            {
                return true;
            }
            return false;
        };

        // The world: a player with a pawn, and an enemy.
        ScriptObject &info = make(u"WorldInfo"), &player = make(u"PlayerController"), &pawn = make(u"Pawn"), &enemy = make(u"Controller"), &beast = make(u"Pawn"), &engine_object = make(u"GameEngine"), &local = make(u"LocalPlayer");
        Level first;
        first.object = &make(u"Object"), first.actors = { &info };
        state.levels.push_back(first);
        state.engine = &engine_object;
        in(info, u"ControllerList") = &enemy, in(enemy, u"NextController") = &player, in(info, u"PawnList") = &beast, in(beast, u"NextPawn") = &pawn;
        in(enemy, u"Pawn") = &beast, in(beast, u"Controller") = &enemy, in(player, u"Pawn") = &pawn, in(pawn, u"Controller") = &player, in(pawn, u"Owner") = &player;
        yes(player, u"bIsPlayer") = yes(info, u"bBegunPlay") = true;
        size(info, u"TimeDilation") = 1.0f;
        put(engine_object, u"GamePlayers", &local);
        in(local, u"Actor") = &player, count(local, u"ControllerId") = 3;

        std::vector<std::pair<ScriptObject*, ScriptObject*>> notes; // who was told, and by which step
        std::string told;
        int32_t version = 1;
        for (const char16_t* path : { u"Engine.Actor.Note", u"Engine.Controller.Note" })
            machine.Register(path, [&](NativeCall& c) { notes.push_back({ c.self, c.Get<ScriptObject*>(0) }); });
        machine.Register(u"Engine.SequenceObject.GetObjClassVersion", [&](NativeCall& c) { c.Return(version); });
        machine.Register(u"Engine.PlayerController.ClientMessage", [&](NativeCall& c) { const std::u16string& s = c.Get<std::u16string>(0); told += std::string(s.begin(), s.end()) + ";"; });
        struct Pair
        {
            float a, b;
        };
        std::vector<std::vector<float>> fades, sounds;
        std::vector<ScriptObject*> sources, parts;
        machine.Register(u"Engine.PlayerController.ClientSetCameraFade", [&](NativeCall& c) { fades.push_back({ float(c.Get<bool>(0)), float(c.Get<int32_t>(1)), c.Get<Pair>(2).a, c.Get<Pair>(2).b, c.Get<float>(3) }); });
        machine.Register(u"Engine.PlayerController.Kismet_ClientPlaySound", [&](NativeCall& c) {
            sources.push_back(c.Get<ScriptObject*>(1));
            sounds.push_back({ c.Get<float>(2), c.Get<float>(3), c.Get<float>(4), float(c.Get<bool>(5)), float(c.Get<bool>(6)) });
        });
        machine.Register(u"Engine.PlayerController.Kismet_ClientStopSound", [&](NativeCall& c) { sources.push_back(c.Get<ScriptObject*>(1)), sounds.push_back({ c.Get<float>(2) }); });
        machine.Register(u"Engine.PlayerController.LevelStreamingStatusChanged", [&](NativeCall& c) { parts.push_back(c.Get<ScriptObject*>(0)); });

        ScriptObject& main = make(u"Sequence");
        yes(main, u"bEnabled") = true;
        const auto tick = [&](float seconds = 0.25f) {
            size(info, u"TimeSeconds") += seconds;
            UpdateSequence(machine, state, main, seconds);
        };

        // An event, a pause, and a step that is told of; an impulse with a delay of its own.
        ScriptObject &enter = step(&main, u"SequenceEvent", 0), &pause = step(&main, u"SeqAct_Delay", 3), &after = step(&main, u"SeqAct_SetInt"), &slow = step(&main, u"SeqAct_SetInt"), &box = make(u"Actor");
        yes(enter, u"bEnabled") = yes(pause, u"bLatentExecution") = true;
        yes(after, u"bAutoActivateOutputLinks") = true;
        size(pause, u"Duration") = 0.5f;
        lead(enter, 0, pause), lead(pause, 0, after), lead(after, 0, slow, 0, 0.3f);
        yes(engine_object, u"bOnScreenKismetWarnings") = yes(enter, u"bOutputObjCommentToScreen") = true;
        Field<std::u16string>(machine, enter, u"ObjComment") = u"in";
        const auto happens = [&](ScriptObject& e, ScriptObject* by, bool test = false) { return call_it(e, u"CheckActivate", static_cast<ScriptObject*>(&box), by, test) != 0; };
        Expect(happens(enter, &pawn, true) && count(enter, u"TriggerCount") == 0, "asking whether an event would happen");
        Expect(happens(enter, &pawn) && count(enter, u"TriggerCount") == 1 && in(enter, u"Instigator") == &pawn && told == "in;", "an event happens, and shows its remark");
        tick(), tick();
        const bool waits = fired(pause) == 1 && fired(after) == 0;
        tick();
        const bool goes_on = fired(after) == 1 && fired(slow) == 0;
        tick(), tick();
        Expect(waits && goes_on && fired(slow) == 1 && !yes(enter, u"bActive") && !yes(pause, u"bActive"), "a pause, then an impulse that takes its time");
        start(pause), tick(), start(pause, 2), tick(), tick(), tick();
        Expect(fired(after) == 1 && yes(pause, u"bActive"), "a pause that is halted");
        start(pause, 1), tick();
        Expect(!yes(pause, u"bActive") && fired(after) == 1, "and stopped");
        yes(pause, u"bStartWillRestart") = true;
        start(pause), tick(0.4f), start(pause), tick(0.4f);
        const bool begins_again = fired(after) == 1;
        tick(0.4f), tick(0.4f);
        Expect(begins_again && fired(after) == 2, "and begun again");
        start(pause, 7), start(pause, -1);

        // When events do not happen.
        yes(enter, u"bPlayerOnly") = true;
        const bool by_enemy = happens(enter, &beast), by_player = happens(enter, &pawn, true);
        count(enter, u"MaxTriggerCount") = 1;
        const bool too_often = happens(enter, &pawn);
        count(enter, u"MaxTriggerCount") = 0, size(enter, u"ReTriggerDelay") = 100;
        const bool too_soon = happens(enter, &pawn);
        size(enter, u"ReTriggerDelay") = 0;
        call_it(main, u"SetEnabled", false);
        const bool in_dead_graph = happens(enter, &pawn);
        UpdateSequence(machine, state, main, 1);
        call_it(main, u"SetEnabled", true);
        const bool by_nobody = happens(enter, nullptr);
        Field<uint8_t>(machine, info, u"NetMode") = 3;
        const bool elsewhere = happens(enter, &pawn);
        Field<uint8_t>(machine, info, u"NetMode") = 0;
        Expect(!by_enemy && by_player && !too_often && !too_soon && !in_dead_graph && !by_nobody && !elsewhere, "when an event does not happen");
        ScriptObject &near_by = step(&main, u"SeqEvent_Touch", 0), &used = step(&main, u"SeqEvent_Used", 0);
        yes(near_by, u"bEnabled") = yes(used, u"bEnabled") = true;
        const auto class_of = [&](const char16_t* cls) { const DefinitionId id = program.Find(cls); return world.Refer(id.package, id.object); };
        const bool anyone = happens(near_by, &pawn, true);
        put(near_by, u"ClassProximityTypes", class_of(u"Engine.Controller"));
        const bool not_wanted = happens(near_by, &pawn, true);
        put(near_by, u"ClassProximityTypes", class_of(u"Engine.Pawn"));
        const bool wanted = happens(near_by, &pawn, true);
        put(near_by, u"IgnoredClassProximityTypes", class_of(u"Engine.Pawn"));
        Expect(anyone && !not_wanted && wanted && !happens(near_by, &pawn, true) && !happens(near_by, nullptr) && refused([&] { happens(used, &pawn); }), "whom an event of touching takes");
        // Touching for real: who, and what the end does
        {
            ScriptObject &gate = make(u"Actor"), &door = step(&main, u"SeqEvent_Touch", 0, 3), &shot = make(u"Projectile"), &corpse = make(u"Pawn");
            yes(door, u"bEnabled") = true;
            ScriptObject* after[3];
            for (int32_t i = 0; i < 3; i++)
                lead(door, i, *(after[i] = &step(&main, u"SeqAct_SetInt")));
            const auto begins = [&](ScriptObject& who) { Steps::TouchBegins(machine, state, door, gate, who), tick(); };
            const auto ends = [&](ScriptObject& who) { Steps::TouchEnds(machine, state, door, gate, who), tick(); };
            const auto were = [&](int32_t a, int32_t b, int32_t c) { return fired(*after[0]) == a && fired(*after[1]) == b && fired(*after[2]) == c; };
            const auto inside = [&] { return Field<ScriptArray>(machine, door, u"TouchedList").count; };
            count(pawn, u"Health") = count(beast, u"Health") = 1;
            begins(pawn), begins(beast);
            Expect(were(2, 0, 0) && inside() == 2 && in(door, u"Originator") == &gate && in(door, u"Instigator") == &beast, "two touch it");
            const float time = size(info, u"TimeSeconds");
            size(info, u"TimeSeconds") = 100, size(door, u"ActivationTime") = 99, size(door, u"ReTriggerDelay") = 5, yes(door, u"bPlayerOnly") = true;
            ends(beast);
            Expect(were(2, 1, 0) && inside() == 1 && yes(door, u"bPlayerOnly"), "one lets go, however soon and whoever it is");
            size(info, u"TimeSeconds") = time, size(door, u"ReTriggerDelay") = 0, yes(door, u"bPlayerOnly") = false;
            ends(beast);
            Expect(were(2, 1, 0), "it can only let go once");
            ends(pawn);
            Expect(were(2, 2, 1) && inside() == 0, "after the last one a third way opens");
            in(shot, u"Instigator") = &pawn;
            begins(shot);
            const bool itself = in(door, u"Instigator") == &shot;
            ends(shot), yes(door, u"bUseInstigator") = true, begins(shot);
            Expect(itself && in(door, u"Instigator") == &pawn, "a shot stands for who fired it, if wanted");
            ends(shot);
            Expect(inside() == 0 && were(4, 4, 3), "also when it lets go");
            begins(corpse);
            const bool dead = inside() == 0;
            yes(door, u"bAllowDeadPawns") = true, begins(corpse);
            Expect(dead && inside() == 1, "the dead only count if wanted");
            yes(door, u"bEnabled") = false, ends(corpse);
            Expect(inside() == 1, "nothing happens when it is switched off");
        }

        // The same event twice before the graph runs, the second for one output only.
        yes(enter, u"bPlayerOnly") = false;
        ScriptObject& twice = step(&main, u"SeqAct_SetInt");
        lead(enter, 0, twice);
        happens(enter, &pawn), happens(enter, &beast);
        const int32_t both = Field<ScriptArray>(machine, main, u"QueuedActivations").count;
        tick();
        Expect(both == 1 && fired(twice) == 2 && in(enter, u"Instigator") == &beast, "an event that happens again waits for the first");

        // Variables.
        const auto number = [&](int32_t v) -> ScriptObject& { ScriptObject& o = make(u"SeqVar_Int"); return count(o, u"IntValue") = v, o; };
        const auto truth = [&](bool v) -> ScriptObject& { ScriptObject& o = make(u"SeqVar_Bool"); return count(o, u"bValue") = v, o; };
        const auto thing = [&](ScriptObject* v) -> ScriptObject& { ScriptObject& o = make(u"SeqVar_Object"); return in(o, u"ObjValue") = v, o; };
        ScriptObject &two = number(2), &five = number(5), &sum = number(0), &set = step(&main, u"SeqAct_SetInt");
        use(set, u"Value", u"SeqVar_Int", { &two, nullptr, &five }, u"Value"), use(set, u"Target", u"SeqVar_Int", { &sum }, u"Target");
        start(set), tick();
        Expect(count(sum, u"IntValue") == 7, "a number becomes the sum of others");
        ScriptObject &on = truth(true), &off = truth(false), &set_flag = step(&main, u"SeqAct_SetBool"), &both_flags = step(&main, u"SeqCond_CompareBool", 1, 2), &lit = truth(false);
        use(set_flag, u"Value", u"SeqVar_Bool", { &on }), use(set_flag, u"Target", u"SeqVar_Bool", { &lit });
        use(both_flags, u"Bool", u"SeqVar_Bool", { &on, &off });
        ScriptObject &when = step(&main, u"SeqAct_SetInt"), &otherwise = step(&main, u"SeqAct_SetInt");
        lead(both_flags, 0, when), lead(both_flags, 1, otherwise);
        start(set_flag), start(both_flags), tick();
        const bool not_all = fired(when) == 0 && fired(otherwise) == 1;
        count(off, u"bValue") = 1;
        start(both_flags), tick();
        Expect(count(lit, u"bValue") == 1 && not_all && fired(when) == 1, "setting and asking flags");

        ScriptObject &compare = step(&main, u"SeqCond_CompareInt", 1, 5), &compare_reals = step(&main, u"SeqCond_CompareFloat", 1, 5), &more = step(&main, u"SeqCond_Increment", 1, 5);
        std::vector<ScriptObject*> results;
        for (int32_t i = 0; i < 5; i++)
        {
            results.push_back(&step(&main, u"SeqAct_SetInt"));
            for (ScriptObject* o : { &compare, &compare_reals, &more })
                lead(*o, i, *results.back());
        }
        const auto outcome = [&](ScriptObject& o) {
            std::vector<int32_t> before;
            for (ScriptObject* r : results)
                before.push_back(fired(*r));
            start(o), tick();
            std::string s;
            for (size_t i = 0; i < 5; i++)
                s += fired(*results[i]) > before[i] ? '1' : '0';
            return s;
        };
        count(compare, u"ValueA") = 1, count(compare, u"ValueB") = 2, size(compare_reals, u"ValueA") = size(compare_reals, u"ValueB") = 3, count(more, u"ValueB") = 1, count(more, u"IncrementAmount") = 2;
        Expect(outcome(compare) == "10010" && outcome(compare_reals) == "10101" && outcome(more) == "01001" && count(more, u"ValueA") == 2, "comparing numbers: not more, more, the same, less, not less");

        ScriptObject &gate = step(&main, u"SeqAct_Gate", 4), &through = step(&main, u"SeqAct_SetInt");
        lead(gate, 0, through);
        start(gate), tick();
        const bool shut = fired(through) == 0;
        count(gate, u"AutoCloseCount") = 2;
        start(gate, 1), tick(), start(gate), tick(), start(gate), tick(), start(gate), tick();
        const bool closes_itself = fired(through) == 2 && !yes(gate, u"bOpen");
        start(gate, 3), tick(), start(gate, 3), tick(), start(gate, 1), tick(), start(gate, 2), tick();
        Expect(shut && closes_itself && !yes(gate, u"bOpen") && fired(through) == 2, "a gate");

        ScriptObject& way = step(&main, u"SeqAct_Switch", 1, 5);
        for (int32_t i = 0; i < 5; i++)
            lead(way, i, *results[size_t(i)]);
        put(way, u"Indices", int32_t(4)), count(way, u"IncrementAmount") = 1, yes(way, u"bLooping") = yes(way, u"bAutoDisableLinks") = true;
        Expect(outcome(way) == "00010" && outcome(way) == "00001" && outcome(way) == "10000" && Steps::Output(machine, way, 4).Get<bool>(u"bDisabled"), "a switch that takes one way after another, each once");

        // All kinds of values of a step's own.
        ScriptObject &values = step(&main, u"SeqAct_Values"), &half = make(u"SeqVar_Float"), &some = make(u"SeqVar_RandomFloat"), &dice = make(u"SeqVar_RandomInt"), &words = make(u"SeqVar_String"), &there = make(u"SeqVar_Vector"), &crowd = make(u"SeqVar_ObjectList"),
                     &where_box = thing(&box);
        size(half, u"FloatValue") = 0.5f, size(some, u"Min") = 1, size(some, u"Max") = 2, count(dice, u"Min") = 6, count(dice, u"Max") = 1;
        Field<std::u16string>(machine, words, u"StrValue") = u"fog", Field<Vector>(machine, there, u"VectValue") = { 1, 2, 3 }, Field<Vector>(machine, box, u"Location") = { 10, 0, 0 }, Field<Vector>(machine, pawn, u"Location") = { 0, 5, 0 };
        put(crowd, u"ObjList", &box), put(crowd, u"ObjList", static_cast<ScriptObject*>(nullptr)), put(crowd, u"ObjList", &pawn);
        use(values, u"a", u"SeqVar_Float", { &half, &some }, u"Sum"), use(values, u"b", u"SeqVar_Float", { &some, &half }, u"Reals"), use(values, u"c", u"SeqVar_String", { &words, &words }, u"Words");
        use(values, u"d", u"SeqVar_Vector", { &there, &where_box }, u"Where"), use(values, u"e", u"SeqVar_Object", { &thing(nullptr), &where_box }, u"Thing"), use(values, u"f", u"SeqVar_ObjectList", { &crowd }, u"Things");
        use(values, u"g", u"SeqVar_Bool", { &on, &off }, u"bAll"), use(values, u"h", u"SeqVar_Int", { &dice }, u"Count"), use(values, u"i", u"SeqVar_Int", { &dice }, u"NoSuchVariable");
        call_it(values, u"PublishLinkedVariableValues");
        const ScriptArray &real_list = Field<ScriptArray>(machine, values, u"Reals"), &things = Field<ScriptArray>(machine, values, u"Things");
        const Vector where = Field<Vector>(machine, values, u"Where");
        Expect(size(values, u"Sum") >= 1.5f && size(values, u"Sum") <= 2.5f && real_list.count == 2 && reinterpret_cast<float*>(real_list.data)[1] == 0.5f && Field<std::u16string>(machine, values, u"Words") == u"fogfog", "numbers and words of a step");
        Expect(count(values, u"Count") >= 1 && count(values, u"Count") <= 6 && yes(values, u"bAll") && where.x == 11 && where.y == 2, "a throw of dice, flags, and a place that is the sum of one and where an actor is");
        Expect(in(values, u"Thing") == &box && things.count == 3 && Steps::At(things, 0) == &box && !Steps::At(things, 1) && Steps::At(things, 2) == &pawn, "objects of a step");
        ScriptObject& gives = step(&main, u"SeqAct_Values");
        size(gives, u"Sum") = 9, in(gives, u"Thing") = &beast, put(gives, u"Things", &enemy), Field<Vector>(machine, gives, u"Where") = { 7, 8, 9 };
        use(gives, u"a", u"SeqVar_Float", { &half }, u"Sum"), use(gives, u"e", u"SeqVar_Object", { &where_box }, u"Thing"), use(gives, u"f", u"SeqVar_ObjectList", { &crowd }, u"Things"), use(gives, u"d", u"SeqVar_Vector", { &there }, u"Where");
        call_it(gives, u"PopulateLinkedVariableValues");
        Expect(size(half, u"FloatValue") == 9 && in(where_box, u"ObjValue") == &beast && Steps::At(Field<ScriptArray>(machine, crowd, u"ObjList"), 0) == &enemy && Field<Vector>(machine, there, u"VectValue").z == 9, "a step gives its values to variables");
        use(gives, u"g", u"SeqVar_Bool", { &on }, u"bAll");
        count(on, u"bValue") = 1, yes(gives, u"bAll") = false, call_it(gives, u"PopulateLinkedVariableValues");
        const bool cleared = count(on, u"bValue") == 0;
        yes(gives, u"bAll") = true, call_it(gives, u"PopulateLinkedVariableValues");
        Expect(cleared && count(on, u"bValue") != 0, "and its flags");

        ScriptObject &players = make(u"SeqVar_Player"), &character = make(u"SeqVar_Character"), &group = make(u"SeqVar_Group"), &asks = step(&main, u"SequenceOp");
        yes(players, u"bAllPlayers") = true, in(character, u"PawnClass") = class_of(u"Engine.Pawn");
        use(asks, u"Who", u"SeqVar_Object", { &players, &character }), use(asks, u"Flags", u"SeqVar_Bool", { &on, &truth(false) });
        const auto who = [&](const std::u16string& description) {
            const ScriptFunction* f = machine.FindFunction(asks, name(u"GetObjectVars"));
            std::vector<std::byte> block(f->type->size + 16);
            ConstructValues(*f->type, block.data());
            *reinterpret_cast<std::u16string*>(block.data() + f->parameters[1]->offset) = description;
            machine.Call(asks, *f, block.data(), nullptr);
            const ScriptArray& a = *reinterpret_cast<ScriptArray*>(block.data() + f->parameters[0]->offset);
            const std::vector<ScriptObject*> all(reinterpret_cast<ScriptObject**>(a.data), reinterpret_cast<ScriptObject**>(a.data) + a.count);
            DestroyValues(*f->type, block.data());
            return all;
        };
        Expect(who(u"who") == std::vector<ScriptObject*>{ &player, &enemy } && who(u"").size() == 2 && who(u"x").empty(), "the players, and whoever steers a character");
        yes(players, u"bAllPlayers") = false;
        in(pawn, u"DrivenVehicle") = &beast, in(beast, u"DrivenVehicle") = &pawn, in(pawn, u"Controller") = nullptr;
        Expect(who(u"Who") == std::vector<ScriptObject*>{ &player, &pawn }, "one player, and a character in a vehicle that nobody steers");
        in(pawn, u"DrivenVehicle") = in(beast, u"DrivenVehicle") = nullptr, in(pawn, u"Controller") = &player;
        use(asks, u"Group", u"SeqVar_Object", { &group });
        Expect(refused([&] { who(u"Group"); }), "a group is not passed over in silence");
        Expect(call_it(asks, u"HasLinkedOps") != 0 && call_it(step(&main, u"SequenceOp"), u"HasLinkedOps", true) == 0, "whether a step is linked to anything");
        Steps::Output(machine, asks, 0).Get<std::u16string>(u"LinkDesc") = u"Done";

        // Steps that call functions in their targets.
        ScriptObject &toggle = step(&main, u"SeqAct_Toggle", 3), &lamp = truth(true), &old_box = make(u"Actor");
        yes(toggle, u"bCallHandler") = true;
        use(toggle, u"Bool", u"SeqVar_Bool", { &lamp }), use(toggle, u"Target", u"SeqVar_ObjectList", { &crowd }, u"Targets");
        Field<ScriptArray>(machine, crowd, u"ObjList").count = 0;
        for (ScriptObject* o : { &box, &player, &old_box, static_cast<ScriptObject*>(nullptr), &engine_object })
            put(crowd, u"ObjList", o);
        yes(old_box, u"bDeleteMe") = true;
        const Members toggles = link(toggle, u"EventLinks");
        ScriptObject& copy = make(u"SequenceEvent");
        *reinterpret_cast<ScriptObject**>(inside_list(toggles, u"LinkedEvents")) = &enter;
        *reinterpret_cast<ScriptObject**>(inside_list(toggles, u"LinkedEvents")) = nullptr;
        put(enter, u"DuplicateEvts", &copy);
        start(toggle, 2), tick();
        Expect(notes.size() == 2 && notes[0].first == &box && notes[1].first == &player && notes[0].second == &toggle && !yes(enter, u"bEnabled") && !yes(copy, u"bEnabled") && count(lamp, u"bValue") == 0, "switching over: actors, events and flags");
        start(toggle, 0), tick();
        const bool switched_on = yes(enter, u"bEnabled") && yes(copy, u"bEnabled") && count(lamp, u"bValue") == 1;
        start(toggle, 1), tick();
        Expect(switched_on && !yes(enter, u"bEnabled") && count(lamp, u"bValue") == 0, "on and off");
        notes.clear();
        ScriptObject& by_other = step(&main, u"SeqAct_Values");
        yes(by_other, u"bCallHandler") = true, put(by_other, u"Targets", &beast), put(by_other, u"Targets", &box);
        start(by_other), tick();
        Expect(notes.size() == 1 && notes[0].first == &enemy, "a pawn's controller does what the pawn cannot");
        notes.clear();
        yes(box, u"bStatic") = true;
        start(toggle, 0), tick();
        const bool harmless = notes.size() == 2;
        InList(machine, toggle, u"VariableLinks", Field<ScriptArray>(machine, toggle, u"VariableLinks"), 1).Get<bool>(u"bModifiesLinkedObject") = true;
        start(toggle, 0), tick();
        Expect(harmless && notes.size() == 3, "what never moves is not changed");
        yes(box, u"bStatic") = false;

        ScriptObject &goes = step(&main, u"SeqAct_Latent", 1, 2), &arrived = step(&main, u"SeqAct_SetInt"), &gave_up = step(&main, u"SeqAct_SetInt");
        yes(goes, u"bCallHandler") = yes(goes, u"bLatentExecution") = true, put(goes, u"Targets", &box);
        lead(goes, 0, arrived), lead(goes, 1, gave_up);
        start(goes), tick(), tick();
        const bool on_its_way = yes(goes, u"bActive") && Field<ScriptArray>(machine, box, u"LatentActions").count == 1 && fired(arrived) == 0;
        Field<ScriptArray>(machine, box, u"LatentActions").count = 0;
        tick();
        Expect(on_its_way && fired(arrived) == 1 && fired(gave_up) == 0, "a step that waits for an actor");
        Field<ScriptArray>(machine, goes, u"Targets").count = 0;
        start(goes), tick();
        Expect(fired(gave_up) == 1 && !yes(goes, u"bAborted"), "and one that has nobody to wait for");

        // A graph inside, with an input and an output, and an event that another step sets off.
        ScriptObject &inner = step(&main, u"Sequence"), &begin = step(&inner, u"SeqEvent_SequenceActivated", 0), &finish = step(&inner, u"SeqAct_FinishSequence", 1, 0), &next = step(&main, u"SeqAct_SetInt"), &much_later = step(&main, u"SeqAct_SetInt");
        yes(inner, u"bEnabled") = yes(begin, u"bEnabled") = true;
        put(main, u"NestedSequences", &inner), put(main, u"NestedSequences", static_cast<ScriptObject*>(nullptr));
        Steps::Input(machine, inner, 0).Get<ScriptObject*>(u"LinkedOp") = &begin, Steps::Output(machine, inner, 0).Get<ScriptObject*>(u"LinkedOp") = &finish;
        lead(begin, 0, finish), lead(inner, 0, next), lead(inner, 0, much_later);
        Steps::Input(machine, much_later, 0).Get<float>(u"ActivateDelay") = 0.6f;
        start(inner), tick(), tick();
        const bool out_again = fired(next) == 1 && fired(much_later) == 0;
        tick(), tick(), tick();
        Expect(out_again && fired(much_later) == 1 && Field<ScriptArray>(machine, main, u"NestedSequences").count == 1, "into a graph and out of it");
        ScriptObject &calls = step(&inner, u"SeqAct_ActivateRemoteEvent"), &called = step(&main, u"SeqEvent_RemoteEvent", 0), &not_called = step(&main, u"SeqEvent_RemoteEvent", 0);
        yes(called, u"bEnabled") = yes(not_called, u"bEnabled") = true;
        Field<ScriptName>(machine, calls, u"EventName") = Field<ScriptName>(machine, called, u"EventName") = name(u"Siren");
        start(calls), tick();
        Expect(count(called, u"TriggerCount") == 1 && count(not_called, u"TriggerCount") == 0 && in(called, u"Instigator") == &info, "an event that a step sets off by its name");
        {
            auto& graphs = state.levels[0].graphs;
            const auto kept = graphs;
            graphs = { &main }, yes(called, u"bPlayerOnly") = true;
            Steps::ActivateRemoteEvents(machine, state, name(u"Nobody")), Steps::ActivateRemoteEvents(machine, state, name(u"Siren"));
            Expect(count(called, u"TriggerCount") == 2 && count(not_called, u"TriggerCount") == 0 && !in(called, u"Instigator"), "or that the game itself does, whoever it is for");
            graphs = kept, yes(called, u"bPlayerOnly") = false;
        }
        ScriptObject &all_others = step(&main, u"SeqAct_AndGate"), &film = step(&main, u"SeqAct_Interp"), &before = step(&main, u"SequenceOp");
        yes(before, u"bAutoActivateOutputLinks") = true, lead(before, 0, all_others);
        Expect(refused([&] { start(before), tick(); }) && refused([&] { start(film), tick(); }), "steps that are not written are not passed over in silence");
        Field<ScriptArray>(machine, main, u"ActiveSequenceOps").count = 0;
        put(main, u"UnregisteredEvents", &enter);
        Expect(refused([&] { tick(); }), "nor are events without what sets them off");
        Field<ScriptArray>(machine, main, u"UnregisteredEvents").count = 0;

        // The picture's fading.
        ScriptObject &fade = step(&main, u"SeqAct_CameraFade", 1, 2), &camera = make(u"Camera"), &dark = step(&main, u"SeqAct_SetInt");
        yes(fade, u"bLatentExecution") = true, lead(fade, 1, dark);
        in(player, u"PlayerCamera") = &camera, size(camera, u"FadeAmount") = 0.25f;
        count(fade, u"FadeColor") = 12, size(fade, u"FadeOpacity") = 1, size(fade, u"FadeTime") = 0.4f, count(fade, u"ObjInstanceVersion") = 1;
        start(fade), tick();
        const bool darkens = fades == std::vector<std::vector<float>>{ { 1, 12, 0.25f, 1, 0.4f } } && fired(dark) == 0 && Field<ScriptArray>(machine, fade, u"CachedPCs").count == 1;
        tick();
        Expect(darkens && fades.size() == 2 && fades[1] == std::vector<float>{ 0, 0, 0, 0, 0 } && fired(dark) == 1, "the picture darkens from how dark it is, and is freed");
        fades.clear(), version = 2, yes(fade, u"bPersistFade") = true, Field<Pair>(machine, fade, u"FadeAlpha") = { 0, 0.75f }, in(player, u"PlayerCamera") = nullptr;
        put(fade, u"Targets", &pawn), put(fade, u"Targets", &beast), put(fade, u"Targets", static_cast<ScriptObject*>(nullptr));
        start(fade), tick(), tick();
        Expect(fades == std::vector<std::vector<float>>{ { 1, 12, 0, 0.75f, 0.4f } } && fired(dark) == 2, "an old step of the kind, for one player, that lasts");

        // Sounds.
        ScriptObject &play = step(&main, u"SeqAct_PlaySound", 2, 3), &sound = make(u"SoundCue"), &mix = make(u"SoundNode"), &wave = make(u"SoundNodeWave"), &wave_2 = make(u"SoundNodeWave"), &over = step(&main, u"SeqAct_SetInt"), &halted = step(&main, u"SeqAct_SetInt");
        yes(play, u"bLatentExecution") = true, in(play, u"PlaySound") = &sound, in(sound, u"FirstNode") = &mix, size(wave, u"Duration") = 9, size(wave_2, u"Duration") = 0.25f, size(play, u"ExtraDelay") = 0.1f;
        put(mix, u"ChildNodes", &wave), put(mix, u"ChildNodes", &wave_2), put(mix, u"ChildNodes", static_cast<ScriptObject*>(nullptr));
        size(play, u"VolumeMultiplier") = 0.5f, size(play, u"PitchMultiplier") = 2, size(play, u"FadeInTime") = 3, size(play, u"FadeOutTime") = 4;
        lead(play, 1, over), lead(play, 2, halted);
        start(play), tick();
        const bool plays = sources == std::vector<ScriptObject*>{ &player } && sounds == std::vector<std::vector<float>>{ { 0.5f, 2, 3, 0, 1 } } && fired(over) == 0;
        tick();
        Expect(plays && fired(over) == 1 && fired(halted) == 0, "a sound for as long as its last recording");
        use(play, u"Target", u"SeqVar_Object", { &thing(&player), &thing(&pawn), &thing(&box), &thing(&player), &thing(nullptr) });
        sources.clear(), sounds.clear();
        start(play), tick();
        const bool from_there = sources == std::vector<ScriptObject*>{ &pawn, &pawn, &box, &pawn } && sounds.back().back() == 0;
        sources.clear(), sounds.clear();
        start(play, 1), tick();
        Expect(from_there && sources.size() == 4 && sounds.back() == std::vector<float>{ 4 } && fired(halted) == 1 && fired(over) == 1, "sounds from somewhere, and stopped");
        Expect(refused([&] { call_it(sound, u"GetCueDuration"); }), "the length of a sound that has not been measured");
        size(sound, u"Duration") = 1.5f;
        const uint64_t length = call_it(sound, u"GetCueDuration");
        float length_value;
        std::memcpy(&length_value, &length, sizeof(length_value));
        Expect(length_value == 1.5f, "the length of a sound");

        // Parts of the world.
        ScriptObject &cave = make(u"LevelStreaming"), &lake = make(u"LevelStreaming"), &cave_level = make(u"Object"), &load = step(&main, u"SeqAct_LevelStreaming", 2), &loaded = step(&main, u"SeqAct_SetInt");
        Field<ScriptName>(machine, cave, u"PackageName") = name(u"Cave"), Field<ScriptName>(machine, lake, u"PackageName") = name(u"Lake");
        put(info, u"StreamingLevels", static_cast<ScriptObject*>(nullptr)), put(info, u"StreamingLevels", &cave), put(info, u"StreamingLevels", &lake);
        yes(load, u"bLatentExecution") = yes(load, u"bMakeVisibleAfterLoad") = true, Field<ScriptName>(machine, load, u"LevelName") = name(u"Cave");
        lead(load, 0, loaded);
        start(load), tick();
        const bool asked = in(load, u"Level") == &cave && yes(cave, u"bShouldBeLoaded") && yes(cave, u"bShouldBeVisible") && !yes(cave, u"bShouldBlockOnLoad") && fired(loaded) == 0 && parts == std::vector<ScriptObject*>{ &cave };
        in(cave, u"LoadedLevel") = &cave_level, tick();
        const bool not_seen = fired(loaded) == 0;
        yes(cave, u"bIsVisible") = true, tick();
        Expect(asked && not_seen && fired(loaded) == 1, "a part of the world is loaded and seen");
        yes(engine_object, u"bUseBackgroundLevelStreaming") = true;
        start(load, 1), tick();
        const bool still_there = fired(loaded) == 1 && !yes(cave, u"bShouldBeLoaded") && !yes(cave, u"bShouldBeVisible");
        yes(cave, u"bHasUnloadRequestPending") = true, tick();
        Expect(still_there && fired(loaded) == 2, "and leaves");
        ScriptObject& many = step(&main, u"SeqAct_MultiLevelStreaming", 2);
        yes(many, u"bLatentExecution") = yes(many, u"bUnloadAllOtherLevels") = yes(many, u"bShouldBlockOnLoad") = yes(cave, u"bShouldBeLoaded") = true;
        link(many, u"Levels").Get<ScriptName>(u"LevelName") = name(u"Lake");
        start(many), tick();
        Expect(yes(lake, u"bShouldBeLoaded") && !yes(lake, u"bShouldBeVisible") && yes(lake, u"bShouldBlockOnLoad") && !yes(cave, u"bShouldBeLoaded") && yes(many, u"bActive"), "one part comes, all others go");
        in(lake, u"LoadedLevel") = &make(u"Object"), tick();
        Expect(!yes(many, u"bActive"), "a part that need not be seen");
        ScriptObject& show = step(&main, u"SeqAct_LevelVisibility", 2);
        yes(show, u"bLatentExecution") = true, Field<ScriptName>(machine, show, u"LevelName") = name(u"Lake");
        start(show), tick();
        const bool to_be_seen = yes(lake, u"bShouldBeVisible") && yes(show, u"bActive");
        yes(lake, u"bIsVisible") = true, tick();
        start(show, 1), tick();
        yes(lake, u"bIsVisible") = false, tick();
        Expect(to_be_seen && !yes(lake, u"bShouldBeVisible") && yes(lake, u"bShouldBeLoaded") && !yes(show, u"bActive"), "a part is shown and hidden");
        ScriptObject& all_there = step(&main, u"SeqAct_WaitForLevelsVisible");
        yes(all_there, u"bLatentExecution") = yes(all_there, u"bShouldBlockOnLoad") = true;
        put(all_there, u"LevelNames", ScriptName{}), put(all_there, u"LevelNames", name(u"Cave"));
        in(cave, u"LoadedLevel") = nullptr;
        start(all_there), tick();
        const bool asks_for_it = yes(all_there, u"bActive") && yes(info, u"bRequestedBlockOnAsyncLoading");
        in(cave, u"LoadedLevel") = &cave_level, tick();
        const bool not_joined = yes(all_there, u"bActive");
        Level second;
        second.object = &cave_level;
        state.levels.push_back(second);
        tick();
        Expect(asks_for_it && not_joined && !yes(all_there, u"bActive"), "waiting until a part of the world is there");
        put(all_there, u"LevelNames", name(u"Moon"));
        start(all_there), tick();
        Expect(yes(all_there, u"bActive"), "a part that this world does not have is waited for too");
        Field<ScriptArray>(machine, main, u"ActiveSequenceOps").count = 0;

        // A step that makes actors, as far as it is written
        ScriptObject& maker = step(&main, u"SeqAct_ActorFactory", 4);
        yes(maker, u"bLatentExecution") = true, count(maker, u"SpawnCount") = 1;
        start(maker, 1), tick();
        const bool made_on = yes(maker, u"bEnabled");
        start(maker, 3), tick();
        const bool made_over = yes(maker, u"bEnabled"); // twice, once more in the first tick: the original does so too
        start(maker, 1), tick(), start(maker, 2), tick();
        Expect(made_on && made_over && !yes(maker, u"bEnabled"), "a step that makes actors is switched on and off");
        start(maker, 1), tick();
        in(maker, u"Factory") = &box, count(maker, u"SpawnedCount") = 5;
        start(maker), tick();
        Expect(!yes(maker, u"bActive") && !yes(maker, u"bIsSpawning") && count(maker, u"SpawnedCount") == 0, "and is done at once without places");
        put(maker, u"SpawnPoints", &box);
        Expect(refused([&] { start(maker), tick(); }), "making one is not written, and says so");
        size(maker, u"RemainingDelay") = 0.5f, Field<ScriptArray>(machine, main, u"ActiveSequenceOps").count = 0, put(main, u"ActiveSequenceOps", &maker), tick();
        Expect(yes(maker, u"bActive") && size(maker, u"RemainingDelay") == 0.25f, "waiting for the next one");
        Field<ScriptArray>(machine, main, u"ActiveSequenceOps").count = 0;

        call_it(player, u"ClientUpdateLevelStreamingStatus", name(u"Cave"), true, false, true);
        Expect(yes(cave, u"bShouldBeLoaded") && !yes(cave, u"bShouldBeVisible") && yes(cave, u"bShouldBlockOnLoad"), "a player's machine is told of a part of the world");
        yes(engine_object, u"bShouldCommitPendingMapChange") = true;
        yes(cave, u"bShouldBeLoaded") = false, call_it(player, u"ClientUpdateLevelStreamingStatus", name(u"Cave"), true, false, true);
        ScriptArray& told_later = Field<ScriptArray>(machine, engine_object, u"PendingLevelStreamingStatusUpdates");
        const Members of_cave = InList(machine, engine_object, u"PendingLevelStreamingStatusUpdates", told_later, 0);
        Expect(!yes(cave, u"bShouldBeLoaded") && told_later.count == 1 && of_cave.Get<ScriptName>(u"PackageName") == name(u"Cave") && of_cave.Get<bool>(u"bShouldBeLoaded") && !of_cave.Get<bool>(u"bShouldBeVisible"), "but only once the next one is there, if it is on its way");
        ScriptArray& all_players = Field<ScriptArray>(machine, engine_object, u"GamePlayers");
        put(engine_object, u"GamePlayers", &local), reinterpret_cast<ScriptObject**>(all_players.data)[0] = nullptr;
        ScriptObject* local_player = nullptr;
        const uint64_t found_player = call_it(box, u"GetALocalPlayerController");
        std::memcpy(&local_player, &found_player, sizeof(local_player));
        Expect(local_player == &player, "the player of this machine");

        // Steps of the game itself, from an impulse to what comes after them
        all_players.count = 0;
        const auto own_step = [&](const char16_t* cls, int in_links, int out_links) -> ScriptObject& {
            ScriptObject& o = *world.Create(program.Find(cls), std::u16string(cls).substr(std::u16string_view(cls).find(u'.') + 1));
            for (int i = 0; i < in_links; i++)
                link(o, u"InputLinks");
            for (int i = 0; i < out_links; i++)
                link(o, u"OutputLinks");
            put(main, u"SequenceObjects", &o), in(o, u"ParentSequence") = &main;
            return o;
        };
        {
            ScriptObject &wave = own_step(u"SHGame.SeqEvent_Shockwave", 0, 1), &after_wave = step(&main, u"SeqAct_SetInt"), &here = make(u"Volume"), &elsewhere = make(u"Volume");
            yes(wave, u"bEnabled") = true, lead(wave, 0, after_wave), use(wave, u"Volume", u"SeqVar_Object", { &thing(&here) });
            const auto comes = [&](ScriptObject& where, bool test = false) { return call_it(wave, u"CheckActivate", &pawn, &where, test) != 0; };
            Expect(!comes(elsewhere) && !comes(here, true) && comes(here), "a wave that comes into one of its volumes");
            yes(wave, u"bEnabled") = false;
            Expect(!comes(here), "not if it is off");
            tick(), Expect(fired(after_wave) == 1, "and what follows from it");
        }
        ScriptObject &picture = own_step(u"OurGameFramework.SeqAct_ActivatePostProcess", 1, 2), &shown = step(&main, u"SeqAct_SetInt"), &not_shown = step(&main, u"SeqAct_SetInt");
        lead(picture, 0, shown), lead(picture, 1, not_shown);
        start(picture), tick(), tick();
        Expect(fired(picture) == 1 && fired(shown) == 0 && fired(not_shown) == 1 && Field<uint8_t>(machine, picture, u"CurrentState") == 0, "a picture that nobody sees goes on another way");
        ScriptObject &light = own_step(u"SHGame.SeqAct_ModifyDynamicLightEnvironment", 2, 1), &lit_then = step(&main, u"SeqAct_SetInt");
        lead(light, 0, lit_then);
        start(light, 1), tick(), tick();
        Expect(fired(light) == 1 && fired(lit_then) == 1, "a step without anybody goes on");
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
