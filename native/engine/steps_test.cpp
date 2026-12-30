// More kinds of steps in event graphs: those that work with a graph's values, and those that change something in the game. On small
// packages made here (no game data). The comparison with the original is native/parity/script_test.cpp.

#include "level_steps.h"
#include "sequences.h"
#include "test_types.h"

#include <cstdio>
#include <functional>
#include <map>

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
    Member Of(const char* name, int32_t kind) { return { name, "StructProperty", 0, kind }; }
    Member Text(const char* name) { return { name, "StrProperty" }; }

    // An event of the scripts that passes all its parameters on to a function of the engine, so that the test sees them
    void AddTold(Builder& build, int32_t owner, std::vector<std::pair<const char*, int32_t>>& all, const char* name, const char* told, std::vector<Member> parameters)
    {
        for (Member& v : parameters)
            v.flags |= kParameter;
        const int32_t native = build.Add(owner, told, 0, kDefined | kNative, parameters, nullptr).object;
        all.push_back({ told, native });
        all.push_back({ name, build.Add(owner, name, 0, kDefined, parameters, [&](Code& c, const std::vector<Member>& v) {
                           c.Variable(Op::FinalFunction, native);
                           for (const Member& p : v)
                               c.Variable(Op::LocalVariable, p.object);
                           c.Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing);
                       }).object });
    }

    // Only the variables that the steps here look at
    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), turns = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") });
        const int32_t colour = t.Structure("LinearColor", { Real("R"), Real("G"), Real("B"), Real("A") });
        t.Class("Object", 0, { One("Outer", root), Named("Name"), One("ObjectArchetype", root), Of("ObjectFlags", t.Structure("QWord", { Whole("A"), Whole("B") })) }, root);
        const int32_t component = t.Class("ActorComponent", root, { One("Owner", root) });
        const int32_t bounds = t.Structure("BoxSphereBounds", { Of("Origin", place), Of("BoxExtent", place), Real("SphereRadius") });
        t.Class("PrimitiveComponent", component, { Flag("CollideActors"), Of("Bounds", bounds) });
        t.Class("MeshComponent", component, {});

        const int32_t actor = m.Add("Class", "Actor", 0);
        std::vector<Member> of_actor{ Of("Location", place), Of("Rotation", turns), Of("Velocity", place), Flag("bDeleteMe"), Flag("bStatic"), Flag("bMovable"), Flag("bTickIsDisabled"), Flag("bCollideActors"), t.Things("Components"), t.Things("Touching") };
        std::vector<std::pair<const char*, int32_t>> events;
        AddTold(build, actor, events, "TakeDamage", "Hurt", { Whole("Amount"), One("By", root), Of("At", place), Of("Push", place), One("Kind", root) });
        AddTold(build, actor, events, "HealDamage", "Healed", { Whole("Amount"), One("By", root), One("Kind", root) });
        m.PutName(m.Data(build.AddClass("Actor", root, of_actor, events, 0, "None", actor).defaults), "None");
        t.Class("WorldInfo", actor, { Flag("bBegunPlay"), Real("TimeSeconds"), Real("DeltaSeconds"), One("Game", root), One("ControllerList", root) });
        t.Class("Volume", actor, {});
        t.Class("Pawn", actor, { One("Controller", root), Whole("Health") });
        const int32_t controller = t.Class("Controller", actor, { One("Pawn", root), One("NextController", root) });
        const int32_t player = m.Add("Class", "PlayerController", 0);
        std::vector<std::pair<const char*, int32_t>> remarks;
        AddTold(build, player, remarks, "ClientMessage", "Read", { Text("What") });
        std::vector<Member> of_player{ One("Player", root) };
        m.PutName(m.Data(build.AddClass("PlayerController", controller, of_player, remarks, 0, "None", player).defaults), "None");
        t.Class("Engine", root, { t.Things("GamePlayers"), Flag("bOnScreenKismetWarnings") }), t.Class("LocalPlayer", root, { One("Actor", root), Whole("ControllerId") });
        const int32_t material = t.Class("MaterialInstance", root, {});
        t.Class("MaterialInstanceConstant", material, { t.List("ScalarParameterValues", "StructProperty", t.Structure("ScalarParameterValue", { Named("ParameterName"), Real("ParameterValue") })),
            t.List("VectorParameterValues", "StructProperty", t.Structure("VectorParameterValue", { Named("ParameterName"), Of("ParameterValue", colour) })),
            t.List("TextureParameterValues", "StructProperty", t.Structure("TextureParameterValue", { Named("ParameterName"), One("ParameterValue", root) })) });

        const int32_t variable = t.Class("SequenceVariable", root, {});
        t.Class("SeqVar_Bool", variable, { Whole("bValue") }), t.Class("SeqVar_Int", variable, { Whole("IntValue") }), t.Class("SeqVar_Float", variable, { Real("FloatValue") });
        t.Class("SeqVar_String", variable, { Text("StrValue") }), t.Class("SeqVar_Vector", variable, { Of("VectValue", place) });
        t.Class("SeqVar_ObjectList", t.Class("SeqVar_Object", variable, { One("ObjValue", root) }), { t.Things("ObjList") });

        const int32_t input = t.Structure("SeqOpInputLink", { Flag("bHasImpulse") }), output = t.Structure("SeqOpOutputLink", { Text("LinkDesc"), Flag("bHasImpulse"), Flag("bDisabled") });
        const int32_t link = t.Structure("SeqVarLink", { One("ExpectedType", root), t.Things("LinkedVariables"), Text("LinkDesc"), Named("PropertyName"), Flag("bAllowAnyType"), Flag("bModifiesLinkedObject") });
        const int32_t step = t.Class("SequenceOp", root, { t.List("InputLinks", "StructProperty", input), t.List("OutputLinks", "StructProperty", output), t.List("VariableLinks", "StructProperty", link), t.Things("Targets"), Flag("bCallHandler"), Named("HandlerName"), Whole("PlayerIndex") });
        const auto whole = [&](const char* name) { return t.List(name, "IntProperty"); };
        t.Class("Reals", step, { t.List("Value", "FloatProperty"), Real("Target"), Real("ValueA"), Real("ValueB"), Real("IncrementAmount"), Real("FloatResult"), Whole("IntResult") });
        t.Class("Wholes", step, { Whole("Value"), Whole("ValueA"), Whole("ValueB"), Real("FloatResult"), Whole("IntResult") });
        t.Class("Cast", step, { Real("Value"), Flag("bTruncate"), Whole("IntResult") });
        t.Class("Words", step, { Text("Value"), Text("Target") });
        t.Class("SetObject", step, { One("Value", root), One("DefaultValue", root), Flag("bLit"), t.Things("Wanted"), One("Near", actor), t.List("Around", "ObjectProperty", actor) });
        t.Class("Vectors", step, { Of("ValueA", place), Of("ValueB", place), Of("VectorResult", place), Of("InVector", place), Of("OutVector", place), Real("X"), Real("Y"), Real("Z") });
        t.Class("CompareBools", step, { Of("m_Settings", t.Structure("BoolSettings", { Byte("m_Condition") })) });
        t.Class("RandomSwitch", step, { whole("AutoDisabledIndices"), whole("Indices"), Flag("bAutoDisableLinks"), Flag("bLooping") });
        t.Class("OurSwitch", step, { Whole("Min"), Whole("Max"), t.List("Ranges", "StructProperty", t.Structure("SwitchRange", { Whole("Min"), Whole("Max") })) });
        t.Class("DelaySwitch", step, { Whole("CurrentIdx"), Real("SwitchDelay"), Real("NextLinkTime") });
        t.Class("Interpolate", step, { Real("TimeInterval"), Real("Timer"), Flag("Active"), Of("VectorStart", place), Of("VectorData", place), Of("VectorValue", place), Whole("IntStart"), Whole("IntData"), Whole("IntValue"), Real("FloatStart"), Real("FloatData"), Real("FloatValue") });
        t.Class("ObjectLists", step, { Whole("ListEntriesCount"), One("OutputObject", root), Whole("ObjectIndex"), Flag("bCheckForAllObjects"), Flag("bObjectFound") });
        t.Class("SetLocation", step, { One("Target", root), Of("LocationValue", place), Of("RotationValue", turns), Flag("bSetLocation"), Flag("bSetRotation") });
        t.Class("GetVelocity", step, { Real("VelocityMag"), Of("VelocityVect", place), Of("Velocity", place), Flag("bGetDeltaVelocity"), Real("Distance") });
        t.Class("Timer", step, { Real("Time"), Real("ActivationTime") });
        t.Class("ModifyHealth", step, { Flag("bRadial"), Flag("bHeal"), Flag("bFalloff"), One("Instigator", root), Real("Radius"), Real("Momentum"), Real("Amount"), One("DamageType", root) });
        t.Class("SetParam", step, { One("MatInst", root), Named("ParamName"), Real("ScalarValue"), Of("VectorValue", colour), One("NewTexture", root) });
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor"), step = m.Import("Engine", "SequenceOp"), component = m.Import("Engine", "MeshComponent");
        Types t{ m, build, anything };
        t.Class("SHPlayerController", m.Import("Engine", "PlayerController"), { t.List("ScareImpulses", "StructProperty", t.Structure("ScareImpulse", { Real("Value"), Real("DecayTime"), Real("Time2Go") })), Real("TargetScareMaxLevel"), Real("TargetScareMinLevel"),
            Real("ScareMaxLevelTime2Go"), Real("ScareMinLevelTime2Go") });
        t.Class("SHPawn", m.Import("Engine", "Pawn"), { One("m_InventoryController", anything), One("m_InventoryManager", anything), Of("m_PawnState", t.Structure("StateBits", { Whole("A"), Whole("B") })) });
        t.Class("SHInventoryController", anything, { One("m_InvManager", anything) });
        t.Class("SHInventoryManager", anything, { t.List("m_Slots", "StructProperty", t.Structure("SHInventorySlot", { One("m_Item", anything) })) });
        const int32_t thing = t.Class("SHInventory", anything, { Whole("m_AttachPointIndex"), Flag("m_InHolster"), One("m_Mesh", anything), One("m_Definition", anything) });
        t.Class("SHInventory_GadgetFlashUV", thing, {});
        t.Class("SHInventoryDef", anything, { Of("m_Data", t.Structure("Item_Data", { Text("m_ID") })) });
        t.Class("Mesh", component, { Flag("HiddenGame"), Flag("bAttached"), Flag("bNeedsReattach"), Flag("bNeedsUpdateTransform") });

        const int32_t entity = t.Class("EntityBase", actor, { Flag("m_IsEnabled") });
        t.Class("SHMapEntity", entity, {}), t.Class("SmashableActor", entity, {}), t.Class("Plain", entity, {}), t.Class("Radio", entity, {}), t.Class("WalkieTalkieTarget", entity, {});
        t.Class("ActionPoint2", entity, { Flag("m_Valid"), Flag("m_Reg4Effects"), t.Things("m_Act4Effects"), Whole("m_ActiveCompIndex") });
        t.Class("EdgeActor_Fall", entity, { t.Things("m_Volumes") }), t.Class("PushableObject", entity, { t.Things("m_EntryPoints"), Flag("m_WasDisabled") });
        t.Class("HiddenSoundObject", entity, { Flag("m_Valid") }), t.Class("ObjectCaster", entity, { Flag("m_Valid"), Real("m_TimeToCast") });
        t.Class("ActorLists", anything, { t.Things("m_Interactions"), t.Things("m_HiddenSounds"), t.Things("m_WTTargets"), Real("m_TimeToUpdate") });
        t.Class("SHGameSaveMgr", anything, { Flag("LoadInProgress") });

        const int32_t sound = t.Structure("AmbientSoundSaveData", { Byte("PlaySoundType"), Text("TheSoundCue"), Text("TheActor"), Real("VolumeMultiplier") });
        const int32_t game = m.Add("Class", "SHGameInfo", 0);
        std::vector<std::pair<const char*, int32_t>> functions;
        for (const char* name : { "RegisterAmbientSound", "UnregisterAmbientSound" })
        {
            Member given = Of("Sound", sound);
            given.flags |= kParameter;
            functions.push_back({ name, build.Add(game, name, 0, kDefined | kNative, { given }, nullptr).object });
        }
        std::vector<Member> of_game{ Byte("SHAdventureDifficulty"), Byte("SHGameDifficulty"), t.List("AmbientSoundInfo", "StructProperty", sound) };
        m.PutName(m.Data(build.AddClass("SHGameInfo", actor, of_game, functions, 0, "None", game).defaults), "None");
        const int32_t presence = m.Add("Class", "RichPresenceManager", 0);
        std::vector<std::pair<const char*, int32_t>> events;
        AddTold(build, presence, events, "UpdateRichPresence", "Shown", { Whole("Player") });
        std::vector<Member> of_presence{ Whole("m_LocationVal"), Whole("m_ActivityVal"), Whole("m_ActivityPrevVal"), Real("m_ActivityTime"), Flag("m_InCombat") };
        m.PutName(m.Data(build.AddClass("RichPresenceManager", anything, of_presence, events, 0, "None", presence).defaults), "None");

        t.Class("Scare", step, { Real("Value"), Real("SustainTime"), Real("DecayTime"), Real("Time"), Flag("bSetMaxLevel") });
        t.Class("ToggleWeapon", step, { Flag("m_AllAttached") });
        t.Class("HasInventory", step, { One("m_Pawn", anything), t.List("m_ItemIDs", "StrProperty"), Flag("m_AsCurrent"), Flag("m_AllItems") });
        t.Class("InVolume", step, { One("m_Volume", anything), t.Things("m_Actors"), Flag("m_AllInside"), Flag("m_ExcludePlayer"), Flag("m_CheckOnlyAlive"),
            t.List("m_PawnStateQueries", "StructProperty", t.Structure("PawnStateQuery", { Byte("m_State"), Flag("m_Set") })) });
        t.Class("IsGameLoading", step, { Flag("IsFinished"), Flag("TriggerImmediately") });
        t.Class("Blend", step, { Byte("CurrentState"), t.Things("MaterialInstances"), Named("BlendParamName"), Real("BlendInTime"), Real("BlendOutTime"), Flag("OverrideInitialBlendValue"), Real("BlendOverrideValue"), Real("CurrentValue"), Real("BlendMinValue"), Real("BlendMaxValue") });
        const int32_t groups = t.Class("SHSequenceAction", step, { Flag("Obsolete"), t.List("Groups", "StructProperty", t.Structure("LinkGroup", { Whole("m_ILinkFirst"), Whole("m_ILinksNum"), Whole("m_OLinkFirst"), Whole("m_OLinksNum") })) });
        t.Class("SeqAct_RichPresence_Location", groups, { Byte("m_Location") }), t.Class("SeqAct_RichPresence_Activity", groups, { Byte("m_Activity"), Real("m_Duration") });
        t.Class("GetDifficulty", step, { Whole("AdventureDifficulty"), Whole("GameDifficulty") }), t.Class("ActiveComponent", step, { Whole("m_CompIndex") });
        return m.Finish();
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"SHGame", Game() } })
    {
        auto package = Package::Parse(bytes, error);
        if (!package || !program.Add(name, std::move(*package), error))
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
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto whole = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto vector = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto text = [&](ScriptObject& o, const char16_t* n) -> std::u16string& { return Field<std::u16string>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        int made = 0;
        const auto make = [&](const std::u16string& kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto one_more = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& a = list(o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            return InList(machine, o, n, a, a.count - 1);
        };
        const auto put = [&]<typename T>(ScriptObject& o, const char16_t* n, std::initializer_list<T> values) {
            ScriptArray& a = list(o, n);
            for (const T& value : values)
            {
                InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
                reinterpret_cast<T*>(a.data)[a.count - 1] = value;
            }
        };
        const auto has = [&](ScriptObject& o, const char16_t* n, std::initializer_list<ScriptObject*> wanted) {
            const ScriptArray& a = list(o, n);
            return a.count == int32_t(wanted.size()) && std::equal(wanted.begin(), wanted.end(), reinterpret_cast<ScriptObject**>(a.data));
        };
        enum class Refusal { None, NotWritten, Script };
        const auto refused = [](const auto& what) {
            try
            {
                what();
            }
            catch (const NotWritten&)
            {
                return Refusal::NotWritten;
            }
            catch (const ScriptError&)
            {
                return Refusal::Script;
            }
            return Refusal::None;
        };
        const auto step = [&](const std::u16string& kind, int32_t inputs, int32_t outputs) -> ScriptObject& {
            ScriptObject& op = make(kind);
            for (int32_t i = 0; i < inputs; i++)
                one_more(op, u"InputLinks").Get<bool>(u"bHasImpulse") = i == 0;
            for (int32_t i = 0; i < outputs; i++)
                one_more(op, u"OutputLinks");
            return op;
        };
        const auto arrive = [&](ScriptObject& op, int32_t at) { // an impulse at this input only
            for (int32_t i = 0; i < list(op, u"InputLinks").count; i++)
                Steps::Input(machine, op, i).Get<bool>(u"bHasImpulse") = i == at;
        };
        const auto fired = [&](ScriptObject& op) {
            std::string outputs;
            for (int32_t i = 0; i < Steps::Outputs(machine, op); i++)
                outputs += std::exchange(Steps::Output(machine, op, i).Get<bool>(u"bHasImpulse"), false) ? '1' : '0';
            return outputs;
        };
        const auto link = [&](ScriptObject& op, const char16_t* title, const char16_t* kind, const char16_t* property = nullptr) -> ScriptObject& {
            const std::u16string cls = std::u16string(u"Engine.SeqVar_") + kind;
            ScriptObject& variable = make(cls);
            Members l = one_more(op, u"VariableLinks");
            const DefinitionId id = program.Find(cls);
            l.Get<ScriptObject*>(u"ExpectedType") = world.Refer(id.package, id.object), l.Get<std::u16string>(u"LinkDesc") = title;
            if (property)
                l.Get<ScriptName>(u"PropertyName") = machine.NameFrom(property);
            ScriptArray& all = l.Get<ScriptArray>(u"LinkedVariables");
            InsertInArray(*l.Type().by_name.at({ world.Names().Index(u"LinkedVariables"), 0 })->element, all, 0, 1);
            reinterpret_cast<ScriptObject**>(all.data)[0] = &variable;
            return variable;
        };
        const auto object_link = [&](ScriptObject& op, const char16_t* title, ScriptObject* value) -> ScriptObject& {
            ScriptObject& v = link(op, title, u"Object");
            in(v, u"ObjValue") = value;
            return v;
        };
        const auto value = [&](ScriptObject& op, uint32_t function) { return ActivateValueStep(machine, state, op, function); };
        const auto level = [&](ScriptObject& op, uint32_t function) { return ActivateLevelStep(machine, state, op, function); };

        ScriptObject &info = make(u"Engine.WorldInfo"), &engine = make(u"Engine.Engine"), &local = make(u"Engine.LocalPlayer");
        state.levels.push_back({}), state.levels[0].actors.push_back(&info), state.engine = &engine, state.scene = 5;
        ScriptObject &player = make(u"SHGame.SHPlayerController"), &hero = make(u"SHGame.SHPawn"), &other = make(u"SHGame.SHPawn"), &chair = make(u"Engine.Actor"), &table = make(u"Engine.Actor");
        in(player, u"Pawn") = &hero, in(hero, u"Controller") = &player;
        in(local, u"Actor") = &player, whole(local, u"ControllerId") = 3, in(player, u"Player") = &local;

        // Numbers
        {
            ScriptObject& op = step(u"Engine.Reals", 1, 5);
            put(op, u"Value", { 1.5f, 2.0f, 4.0f });
            Expect(value(op, 0x826CCAF8) && real(op, u"Target") == 7.5f, "a number is set to the sum of a list");
            const auto results = [&](uint32_t function, float a, float b) {
                real(op, u"ValueA") = a, real(op, u"ValueB") = b;
                value(op, function);
                return std::tuple(real(op, u"FloatResult"), whole(op, u"IntResult"), fired(op));
            };
            Expect(results(0x826CBF98, 1.25f, 2.25f) == std::tuple(3.5f, 4, "10000"), "a sum, and the nearest whole number to it");
            Expect(results(0x826CCFC8, 1.0f, 3.75f) == std::tuple(-2.75f, -3, "10000"), "a difference below 0");
            Expect(results(0x826CC760, 1.5f, 3.0f) == std::tuple(4.5f, 5, "10000") && results(0x826CC418, 9.0f, 2.0f) == std::tuple(4.5f, 5, "10000"), "a product and a quotient");
            Expect(results(0x826CC418, 9.0f, 0.0f) == std::tuple(9.0f, 9, "10000") && real(op, u"ValueB") == 1.0f, "dividing by 0 divides by 1, and leaves it there");
            real(op, u"IncrementAmount") = 1.0f;
            const auto compared = [&](float a, float b) { return real(op, u"ValueA") = a, real(op, u"ValueB") = b, value(op, 0x826CE108), fired(op); };
            Expect(compared(1, 3) == "10010" && compared(2, 3) == "10101" && compared(3, 3) == "01001" && real(op, u"ValueA") == 4.0f, "a number grows and is compared: at most, more, the same, less, at least");
            Steps::Output(machine, op, 0).Get<bool>(u"bDisabled") = true;
            Expect(std::get<2>(results(0x826CBF98, 1, 1)) == "10000", "these steps do not look whether an output is closed");
        }
        {
            ScriptObject& op = step(u"Engine.Wholes", 1, 1);
            const auto results = [&](uint32_t function, int32_t a, int32_t b) {
                whole(op, u"ValueA") = a, whole(op, u"ValueB") = b;
                value(op, function);
                return std::tuple(real(op, u"FloatResult"), whole(op, u"IntResult"), fired(op));
            };
            Expect(results(0x826CC0B8, 5, 7) == std::tuple(12.0f, 12, "1") && results(0x826CD0E8, 5, 7) == std::tuple(-2.0f, -2, "1"), "whole numbers: sum and difference");
            Expect(results(0x826CC0B8, 0x7FFFFFFF, 1) == std::tuple(-2147483648.0f, INT32_MIN, "1"), "a sum that is too large starts again from below");
            Expect(results(0x826CC880, 5, 7) == std::tuple(35.0f, 35, "1") && results(0x826CC550, 7, 2) == std::tuple(3.5f, 4, "1") && results(0x826CC550, 7, 0) == std::tuple(7.0f, 7, "1"), "whole numbers: product and quotient");
            whole(op, u"Value") = 6;
            Expect(value(op, 0x826CC1F0) && real(op, u"FloatResult") == 6.0f && fired(op) == "1", "a whole number as a number");
            ScriptObject& cast = step(u"Engine.Cast", 1, 1);
            real(cast, u"Value") = 2.75f;
            value(cast, 0x826CC2D0);
            const int32_t nearest = whole(cast, u"IntResult");
            yes(cast, u"bTruncate") = true, value(cast, 0x826CC2D0);
            Expect(nearest == 3 && whole(cast, u"IntResult") == 2 && fired(cast) == "1", "a number as the nearest whole one, or without its fraction");
            ScriptObject& words = step(u"Engine.Words", 1, 1);
            text(words, u"Value") = u"dark";
            Expect(value(words, 0x826CCF28) && text(words, u"Target") == u"dark" && fired(words) == "0" && !value(words, 1), "a text; and a function that is no step's");
        }
        // Vectors
        {
            ScriptObject& op = step(u"Engine.Vectors", 1, 4);
            const auto compared = [&](Vector a, Vector b) { return vector(op, u"ValueA") = a, vector(op, u"ValueB") = b, value(op, 0x82C22A78), fired(op); };
            Expect(compared({ 1, 2, 3 }, { 1, 2, 3.00001f }) == "1000" && compared({ 1, 2, 3 }, { 1, 2, 5 }) == "0110" && compared({ 1, 0, 0 }, { 0, 2, 0 }) == "0110" && compared({ 0, 0, 3 }, { 0, 2, 0 }) == "0101" && compared({ 2, 0, 0 }, { 0, 2, 0 }) == "0100", "vectors: the same, other, shorter, longer");
            vector(op, u"ValueA") = { 1, 2, 3 }, vector(op, u"ValueB") = { 10, 20, 30 }, value(op, 0x82C22140);
            Expect(vector(op, u"VectorResult") == Vector{ 11, 22, 33 } && fired(op) == "1000", "a sum of vectors");
            vector(op, u"InVector") = { 4, 5, 6 }, value(op, 0x826CA180);
            Expect(real(op, u"X") == 4 && real(op, u"Y") == 5 && real(op, u"Z") == 6 && fired(op) == "1000", "a vector's parts");
            real(op, u"Y") = 7, value(op, 0x826CD220);
            Expect(vector(op, u"OutVector") == Vector{ 4, 7, 6 } && fired(op) == "1000", "a vector from its parts");
        }
        // Flags and objects
        {
            ScriptObject& op = step(u"Engine.CompareBools", 1, 2);
            uint8_t& how = Inside(machine, op, u"m_Settings").Get<uint8_t>(u"m_Condition");
            const auto asked = [&](uint8_t which) { return how = which, value(op, 0x82C0B260), fired(op); };
            Expect(asked(0) == "00", "no flags, no answer");
            ScriptObject &a = link(op, u"A", u"Bool"), &b = link(op, u"B", u"Bool");
            link(op, u"C", u"Int");
            Expect(asked(0) == "01" && asked(1) == "10" && asked(2) == "01" && asked(3) == "10" && asked(4) == "10", "no flag is set");
            whole(a, u"bValue") = 0x400;
            Expect(asked(0) == "01" && asked(1) == "01" && asked(2) == "10" && asked(3) == "10", "one is");
            whole(b, u"bValue") = 1;
            Expect(asked(0) == "10" && asked(1) == "01" && asked(2) == "10" && asked(3) == "01", "all are");

            ScriptObject& objects = step(u"Engine.SetObject", 1, 2);
            put(objects, u"Targets", { &chair, static_cast<ScriptObject*>(nullptr) });
            in(objects, u"DefaultValue") = &table, value(objects, 0x826E1E78);
            Expect(has(objects, u"Targets", { &table, &table }) && in(objects, u"Value") == &table, "objects are set, to the usual one if there is no other");
            in(objects, u"Value") = &hero, value(objects, 0x826E1E78);
            Expect(has(objects, u"Targets", { &hero, &hero }), "or to that one");

            const auto same = [&](std::initializer_list<ScriptObject*> first, std::initializer_list<ScriptObject*> second) {
                ScriptObject& compare = step(u"Engine.SetObject", 1, 2);
                for (ScriptObject* o : first)
                    object_link(compare, u"a", o);
                for (ScriptObject* o : second)
                    object_link(compare, u"B", o);
                value(compare, 0x826DFBA8);
                return fired(compare);
            };
            Expect(same({ &chair }, { &chair }) == "10" && same({ &chair }, { &table }) == "01" && same({ &chair, &table }, { &chair }) == "01", "objects are the same or not");
            Expect(same({ &player }, { &hero }) == "10" && same({ &hero }, { &player }) == "10" && same({ &player }, { &chair }) == "01" && same({ &chair }, { &player }) == "01", "a controller stands for its pawn");
            Expect(same({}, { &chair }) == "10", "nothing is the same as anything");
        }
        // Flags and objects between a step and its graph
        {
            ScriptObject& op = step(u"Engine.SetObject", 1, 1);
            ScriptObject &flag = link(op, u"Lit", u"Bool", u"bLit"), &wanted = object_link(op, u"One", &chair), &others = object_link(op, u"All", &table);
            const auto names = [&](int32_t i, const char16_t* property) { InList(machine, op, u"VariableLinks", list(op, u"VariableLinks"), i).Get<ScriptName>(u"PropertyName") = machine.NameFrom(property); };
            names(1, u"Value"), names(2, u"Wanted");
            whole(flag, u"bValue") = 0x80, Steps::ExchangeAll(machine, state, op, false);
            Expect(yes(op, u"bLit") && in(op, u"Value") == &chair && has(op, u"Wanted", { &table }), "a step takes a flag, an object and a list from its graph");
            yes(op, u"bLit") = false, in(op, u"Value") = &hero, reinterpret_cast<ScriptObject**>(list(op, u"Wanted").data)[0] = &other;
            Steps::ExchangeAll(machine, state, op, true);
            const bool off = whole(flag, u"bValue") == 0;
            yes(op, u"bLit") = true, Steps::ExchangeAll(machine, state, op, true);
            Expect(off && whole(flag, u"bValue") != 0 && in(wanted, u"ObjValue") == &hero && in(others, u"ObjValue") == &other, "and gives them back");

            ScriptObject &picky = step(u"Engine.SetObject", 1, 1), &no_actor = object_link(picky, u"Close", &engine), &close = make(u"Engine.SeqVar_Object");
            Members one = InList(machine, picky, u"VariableLinks", list(picky, u"VariableLinks"), 0);
            ScriptArray& together = one.Get<ScriptArray>(u"LinkedVariables");
            InsertInArray(*one.Type().by_name.at({ world.Names().Index(u"LinkedVariables"), 0 })->element, together, 1, 1);
            reinterpret_cast<ScriptObject**>(together.data)[1] = &close, in(close, u"ObjValue") = &chair;
            Field<ScriptName>(machine, no_actor, u"Name") = machine.NameFrom(u"First"), Field<ScriptName>(machine, picky, u"Name") = machine.NameFrom(u"Picky");
            std::vector<std::u16string> read;
            machine.Register(u"Engine.PlayerController.Read", [&](NativeCall& call) { read.push_back(call.Get<std::u16string>(0)); });
            in(info, u"ControllerList") = &player;
            one.Get<ScriptName>(u"PropertyName") = machine.NameFrom(u"Near"), Steps::ExchangeAll(machine, state, picky, false);
            const bool quiet = read.empty() && in(picky, u"Near") == &chair;
            yes(engine, u"bOnScreenKismetWarnings") = true, Steps::ExchangeAll(machine, state, picky, false);
            Expect(quiet && read == std::vector<std::u16string>{ u"Picky: Invalid value First linked to VariableLink 'Close (0)'.  Value is 'Engine thing1', required type is 'Engine.Actor'" }, "an object of the wrong kind is passed over, with a remark if those are shown");
            one.Get<ScriptName>(u"PropertyName") = machine.NameFrom(u"Around"), Steps::ExchangeAll(machine, state, picky, false);
            Expect(has(picky, u"Around", { nullptr, &chair }) && read.size() == 2 && read[1] == u"First: Invalid value linked to VariableLink 'Close (0)'.  Value is 'Engine thing1', required type is 'Engine.Actor'", "and leaves a gap in a list");
            yes(engine, u"bOnScreenKismetWarnings") = false, in(info, u"ControllerList") = nullptr;
        }
        // Switches
        {
            ScriptObject& op = step(u"Engine.RandomSwitch", 2, 3);
            put(op, u"Indices", { 0 }), yes(op, u"bAutoDisableLinks") = true;
            const auto closed = [&](int32_t i) -> bool& { return Steps::Output(machine, op, i).Get<bool>(u"bDisabled"); };
            closed(1) = true;
            std::string all;
            value(op, 0x826E7650), all += fired(op);
            const int32_t first = *reinterpret_cast<int32_t*>(list(op, u"Indices").data);
            value(op, 0x826E7650), all += fired(op);
            Expect((all == "100001" || all == "001100") && first == (all == "100001" ? 1 : 3) && closed(0) && closed(1) && closed(2) && list(op, u"AutoDisabledIndices").count == 2, "each output that is open is taken once");
            value(op, 0x826E7650);
            Expect(fired(op) == "000", "then none is left");
            yes(op, u"bLooping") = true, value(op, 0x826E7650), all = fired(op);
            Expect((all == "100" || all == "001") && closed(1) && list(op, u"AutoDisabledIndices").count == 1, "unless it starts again, with those that it closed itself");
            arrive(op, 1), value(op, 0x826E7650);
            Expect(fired(op) == "000" && !closed(0) && closed(1) && !closed(2) && list(op, u"AutoDisabledIndices").count == 0, "the second input opens them");

            ScriptObject& number = step(u"Engine.OurSwitch", 1, 5);
            whole(number, u"Min") = 10, whole(number, u"Max") = 12;
            ScriptObject &v = link(number, u"Value", u"Int"), &i = link(number, u"Index", u"Int");
            const auto at = [&](int32_t n) { return whole(v, u"IntValue") = whole(i, u"IntValue") = n, value(number, 0x82A58B98), fired(number); };
            Expect(at(9) == "10000" && at(10) == "01000" && at(12) == "00010" && at(13) == "00001", "an output for each number, and for those below and above");
            for (const auto& [from, to] : { std::pair{ 1, 5 }, std::pair{ 5, 9 }, std::pair{ 20, 30 } })
            {
                Members range = one_more(number, u"Ranges");
                range.Get<int32_t>(u"Min") = from, range.Get<int32_t>(u"Max") = to;
            }
            const auto ranged = [&](int32_t n) { return whole(i, u"IntValue") = n, value(number, 0x826CBC10), fired(number); };
            Expect(ranged(1) == "10000" && ranged(5) == "11000" && ranged(9) == "01000" && ranged(10) == "00000" && ranged(30) == "00100", "all ranges that a number is in");
        }
        // Over time
        {
            ScriptObject& op = step(u"Engine.DelaySwitch", 1, 3);
            real(link(op, u"Delay", u"Float"), u"FloatValue") = 0.5f, real(link(op, u"Delay", u"Float"), u"FloatValue") = 0.25f;
            ScriptObject& active = link(op, u"Active Link", u"Int");
            Steps::Output(machine, op, 1).Get<bool>(u"bDisabled") = true;
            value(op, 0x826CA928);
            const auto on = [&](float seconds) { return UpdateValueStep(machine, state, op, 0x826CA9F8, seconds).value(); };
            Expect(real(op, u"NextLinkTime") == 0.75f && !on(0.5f) && !on(0.5f) && fired(op) == "000", "one output after the other: first it waits");
            Expect(!on(0.5f) && fired(op) == "100" && whole(active, u"IntValue") == 1 && real(op, u"NextLinkTime") == 0.75f, "then the first");
            real(op, u"NextLinkTime") = 0;
            Expect(!on(1) && fired(op) == "000" && whole(op, u"CurrentIdx") == 1, "a closed one holds it up");
            Steps::Output(machine, op, 1).Get<bool>(u"bDisabled") = false, real(op, u"NextLinkTime") = 0;
            const bool second = !on(1);
            real(op, u"NextLinkTime") = 0;
            Expect(second && on(1) && fired(op) == "011" && whole(active, u"IntValue") == 3, "and it ends with the last");

            ScriptObject& change = step(u"Engine.Interpolate", 2, 3);
            ScriptObject& seen = link(change, u"Float Data", u"Float", u"FloatData");
            real(change, u"TimeInterval") = 2, real(change, u"FloatData") = 10, real(change, u"FloatValue") = 20, whole(change, u"IntData") = 1, whole(change, u"IntValue") = 5, real(change, u"Timer") = 9, vector(change, u"VectorData") = { 0, 8, 4 }, vector(change, u"VectorValue") = { 4, 0, 4 };
            value(change, 0x82A65570);
            const auto changes = [&](float seconds) { return UpdateValueStep(machine, state, change, 0x82A65668, seconds).value(); };
            Expect(fired(change) == "100" && !changes(1) && real(change, u"FloatData") == 15 && whole(change, u"IntData") == 3 && vector(change, u"VectorData") == Vector{ 2, 4, 4 } && real(seen, u"FloatValue") == 15, "values change, and the graph sees it");
            Expect(!changes(1) && changes(1) && real(change, u"FloatData") == 20 && whole(change, u"IntData") == 5 && fired(change) == "001" && !yes(change, u"Active") && changes(1) && fired(change) == "000", "until they are there");
            real(change, u"TimeInterval") = 0, arrive(change, 0), value(change, 0x82A65570), fired(change);
            const bool at_once = real(change, u"TimeInterval") > 0 && real(change, u"TimeInterval") < 0.001f;
            arrive(change, 1);
            Expect(at_once && changes(1) && fired(change) == "010", "no time is a very short time; the second input ends it");
            yes(change, u"Active") = true, value(change, 0x82A65570);
            Expect(fired(change) == "010" && !yes(change, u"Active"), "also before it goes on");
            yes(change, u"Active") = true;
            Expect(DeactivateValueStep(machine, change, 0x82A65658) && !yes(change, u"Active") && !DeactivateValueStep(machine, change, 1) && !UpdateValueStep(machine, state, change, 1, 1), "its end; and functions that are no step's");

            ScriptObject& timer = step(u"Engine.Timer", 2, 1);
            real(link(timer, u"Time", u"Float", u"Time"), u"FloatValue") = 7;
            real(info, u"TimeSeconds") = 100, real(timer, u"Time") = 3, value(timer, 0x826CD778);
            const bool goes_on = !*UpdateValueStep(machine, state, timer, 0x826CD7B0, 0.5f) && real(timer, u"Time") == 0.5f;
            real(info, u"TimeSeconds") = 104, arrive(timer, 1);
            Expect(goes_on && *UpdateValueStep(machine, state, timer, 0x826CD7B0, 0.5f) && real(timer, u"Time") == 4, "how long it took from one input to the other");
        }
        // Lists
        {
            ScriptObject &op = step(u"Engine.ObjectLists", 4, 2), &things = link(op, u"ObjectListVar", u"ObjectList");
            object_link(op, u"ObjectRef", &chair), object_link(op, u"ObjectRef", &table);
            put(things, u"ObjList", { &table, &hero, &table });
            const auto change = [&](int32_t input) { arrive(op, input), value(op, 0x826DCB98); };
            change(0);
            Expect(has(things, u"ObjList", { &table, &hero, &table, &chair }) && whole(op, u"ListEntriesCount") == 4, "what is new comes into a list");
            change(1);
            Expect(has(things, u"ObjList", { &hero }) && whole(op, u"ListEntriesCount") == 1, "all of its kind go out");
            change(3);
            Expect(has(things, u"ObjList", { &hero }), "the fourth input does nothing");
            change(2);
            Expect(has(things, u"ObjList", {}) && whole(op, u"ListEntriesCount") == 0 && DeactivateValueStep(machine, op, 0x826DCE38) && fired(op) == "11", "or it is emptied; its end is at all outputs");

            const auto read = [&](int32_t input) { return arrive(op, input), in(op, u"OutputObject") = &other, value(op, 0x826DCE88), in(op, u"OutputObject"); };
            Expect(!read(1), "nothing from an empty list");
            put(things, u"ObjList", { &chair, &hero, &table });
            whole(op, u"ObjectIndex") = 1;
            ScriptObject* any = read(0);
            Expect((any == &chair || any == &hero || any == &table) && read(1) == &chair && read(2) == &table && read(3) == &hero, "any, the first, the last, or one by its number");
            whole(op, u"ObjectIndex") = 3;
            Expect(!read(3) && refused([&] { value(step(u"Engine.ObjectLists", 1, 1), 0x826DCE88); }) == Refusal::Script, "a number beyond the list; a step without a list");

            ScriptObject &test = step(u"Engine.ObjectLists", 1, 2), &searched = link(test, u"ObjectListVar", u"ObjectList");
            put(searched, u"ObjList", { &chair, &hero });
            ScriptObject &a = object_link(test, u"Object(s)ToTest", &hero), &b = object_link(test, u"Object(s)ToTest", &table);
            const auto found = [&](ScriptObject* first, ScriptObject* second, bool all) { return in(a, u"ObjValue") = first, in(b, u"ObjValue") = second, yes(test, u"bCheckForAllObjects") = all, value(test, 0x826DCFC8), DeactivateValueStep(machine, test, 0x826DD2B8), fired(test); };
            Expect(found(&table, &chair, false) == "10" && found(&hero, &table, false) == "01", "the last object counts");
        }
        // Where things are and how fast
        {
            vector(hero, u"Velocity") = { 3, 4, 0 }, vector(chair, u"Velocity") = { 0, 0, 2 }, vector(hero, u"Location") = { 10, 0, 0 }, vector(chair, u"Location") = { 20, 0, 0 }, vector(table, u"Location") = { 15, 3, 4 };
            ScriptObject& op = step(u"Engine.GetVelocity", 1, 2);
            object_link(op, u"Target", &player), object_link(op, u"Target", &chair), object_link(op, u"Target", nullptr);
            value(op, 0x826E2A08);
            Expect(real(op, u"VelocityMag") == 7 && vector(op, u"VelocityVect") == Vector{ 3, 4, 2 }, "all speeds together, a player's from the pawn");
            Expect(refused([&] { value(op, 0x82C21F98); }) == Refusal::Script, "the velocity of nothing");
            put(op, u"Targets", { &player });
            real(info, u"DeltaSeconds") = 0.5f, value(op, 0x82C21F98);
            const bool plain = vector(op, u"Velocity") == Vector{ 3, 4, 0 } && fired(op) == "10";
            yes(op, u"bGetDeltaVelocity") = true, value(op, 0x82C21F98);
            const bool part = vector(op, u"Velocity") == Vector{ 1.5f, 2, 0 };
            fired(op), *reinterpret_cast<ScriptObject**>(list(op, u"Targets").data) = &engine, value(op, 0x82C21F98);
            Expect(plain && part && fired(op) == "01", "a velocity, or the way in this frame; or none");
            real(op, u"Distance") = -1, object_link(op, u"A", &player), object_link(op, u"A", &chair), value(op, 0x826E2760);
            const bool nothing = real(op, u"Distance") == -1;
            object_link(op, u"B", &table), value(op, 0x826E2760);
            Expect(nothing && real(op, u"Distance") == 5, "from the middle of some to another");

            ScriptObject& set = step(u"Engine.SetLocation", 1, 1);
            vector(set, u"LocationValue") = { 1, 1, 1 }, vector(link(set, u"Location", u"Vector"), u"VectValue") = { 7, 8, 9 }, vector(link(set, u"Rotation", u"Vector"), u"VectValue") = { 0, 1, 0 };
            value(set, 0x826E1EC8);
            const bool untouched = vector(set, u"LocationValue") == Vector{ 1, 1, 1 };
            in(set, u"Target") = &other, yes(info, u"bBegunPlay") = true, value(set, 0x826E1EC8);
            Expect(untouched && vector(set, u"LocationValue") == Vector{ 7, 8, 9 } && Field<Rotator>(machine, set, u"RotationValue") == Rotator{ 0, 16384, 0 }, "a place and a direction from the graph");
        }

        // Health
        {
            struct Hit
            {
                ScriptObject* who;
                int32_t amount;
                ScriptObject* by;
                Vector push;
            };
            std::vector<Hit> hits, healed;
            machine.Register(u"Engine.Actor.Hurt", [&](NativeCall& call) { hits.push_back({ call.self, call.Get<int32_t>(0), call.Get<ScriptObject*>(1), call.Get<Vector>(3) }); });
            machine.Register(u"Engine.Actor.Healed", [&](NativeCall& call) { healed.push_back({ call.self, call.Get<int32_t>(0), call.Get<ScriptObject*>(1), {} }); });
            const auto solid = [&](Vector at, Vector size) -> ScriptObject& {
                ScriptObject &owner = make(u"Engine.Actor"), &part = make(u"Engine.PrimitiveComponent");
                in(part, u"Owner") = &owner, vector(owner, u"Location") = at, yes(owner, u"bCollideActors") = yes(part, u"CollideActors") = true;
                const Members bounds = Inside(machine, part, u"Bounds");
                bounds.Get<Vector>(u"Origin") = at, bounds.Get<Vector>(u"BoxExtent") = size;
                state.tree.Add(part, { at, size }, false);
                return owner;
            };
            ScriptObject &near = solid({ 1025, 0, 0 }, { 10, 10, 10 }), &corner = solid({ 1105, 105, 0 }, { 10, 10, 10 }), &edge = solid({ 1108, 0, 0 }, { 10, 10, 10 }), &ghost = solid({ 1000, 20, 0 }, { 5, 5, 5 }), &bomb = solid({ 1000, 0, 0 }, { 5, 5, 5 });
            yes(ghost, u"bCollideActors") = false, vector(corner, u"Location") = { 1050, 50, 0 };
            ScriptObject& op = step(u"Engine.ModifyHealth", 1, 1);
            object_link(op, u"Target", &bomb), in(op, u"Instigator") = &hero, real(op, u"Radius") = 100, real(op, u"Momentum") = 8, real(op, u"Amount") = 50;
            level(op, 0x826E6F20);
            Expect(hits.empty(), "only the targets are hurt if it is no explosion");
            yes(op, u"bRadial") = true, level(op, 0x826E6F20);
            Expect(hits.size() == 1 && hits[0].who == &near && hits[0].amount == 50 && hits[0].by == &player && hits[0].push == Vector{ 8, 0, 0 }, "an explosion hurts what is near, by the pawn's controller");
            (void)edge;
            yes(op, u"bFalloff") = true, level(op, 0x826E6F20);
            Expect(hits.size() == 2 && hits[1].amount == 37, "less the further away");
            yes(op, u"bHeal") = true, level(op, 0x826E6F20);
            Expect(hits.size() == 2 && healed.size() == 1 && healed[0].who == &near && healed[0].amount == 37 && healed[0].by == &player, "or heals");
            yes(bomb, u"bDeleteMe") = true, level(op, 0x826E6F20);
            Expect(healed.size() == 1, "nothing happens around what is gone");
        }
        // Frights
        {
            ScriptObject& op = step(u"SHGame.Scare", 1, 1);
            real(op, u"Value") = 2, real(op, u"SustainTime") = 3, real(op, u"DecayTime") = 4, real(op, u"Time") = 5;
            level(op, 0x82C01F18);
            Expect(list(player, u"ScareImpulses").count == 0 && fired(op) == "1", "no player, no fright");
            in(info, u"ControllerList") = &player;
            level(op, 0x82C01F18);
            const Members fright = InList(machine, player, u"ScareImpulses", list(player, u"ScareImpulses"), 0);
            Expect(list(player, u"ScareImpulses").count == 1 && fright.Get<float>(u"Value") == 2 && fright.Get<float>(u"DecayTime") == 4 && fright.Get<float>(u"Time2Go") == 7 && fired(op) == "1", "a fright lasts and then goes");
            real(op, u"DecayTime") = -1, level(op, 0x82C01F18), real(op, u"DecayTime") = 0, real(op, u"SustainTime") = -1, level(op, 0x82C01F18), real(op, u"SustainTime") = 0, real(op, u"Value") = 0, level(op, 0x82C01F18);
            const bool none = list(player, u"ScareImpulses").count == 1;
            real(op, u"Value") = 1;
            for (int i = 0; i < 12; i++)
                level(op, 0x82C01F18);
            Expect(none && list(player, u"ScareImpulses").count == 10, "none without strength or with a time below 0, and ten at most");
            level(op, 0x82C01FC0);
            const bool least = real(player, u"TargetScareMinLevel") == 1 && real(player, u"ScareMinLevelTime2Go") == 5 && real(player, u"ScareMaxLevelTime2Go") == 0;
            yes(op, u"bSetMaxLevel") = true, real(op, u"Value") = 6, level(op, 0x82C01FC0);
            Expect(least && real(player, u"TargetScareMaxLevel") == 6 && real(player, u"ScareMaxLevelTime2Go") == 5 && real(player, u"TargetScareMinLevel") == 1, "how frightened at least and at most");
        }
        // What people carry
        {
            ScriptObject &hands = make(u"SHGame.SHInventoryController"), &bag = make(u"SHGame.SHInventoryManager");
            in(hero, u"m_InventoryController") = &hands, in(hero, u"m_InventoryManager") = &bag;
            const auto thing = [&](const char16_t* id, int32_t hand, bool holster) -> ScriptObject& {
                ScriptObject &item = make(u"SHGame.SHInventory"), &what = make(u"SHGame.SHInventoryDef");
                Inside(machine, what, u"m_Data").Get<std::u16string>(u"m_ID") = id;
                whole(item, u"m_AttachPointIndex") = hand, yes(item, u"m_InHolster") = holster, in(item, u"m_Definition") = &what, in(item, u"m_Mesh") = &make(u"SHGame.Mesh"), in(*in(item, u"m_Mesh"), u"Owner") = &hero;
                one_more(bag, u"m_Slots").Get<ScriptObject*>(u"m_Item") = &item;
                return *in(item, u"m_Mesh");
            };
            ScriptObject& show = step(u"SHGame.ToggleWeapon", 2, 1);
            put(show, u"Targets", { &chair, &other, &player });
            arrive(show, 1);
            Expect(refused([&] { level(show, 0x82BFD7F8); }) == Refusal::Script, "hands without a bag");
            in(hands, u"m_InvManager") = &bag;
            ScriptObject &axe = thing(u"Axe", 0, false), &gun = thing(u"Gun", -1, true), &key = thing(u"Key", -1, false);
            level(show, 0x82BFD7F8);
            Expect(yes(axe, u"HiddenGame") && !yes(gun, u"HiddenGame") && !yes(key, u"HiddenGame") && fired(show) == "1", "what is in the hands is hidden");
            yes(show, u"m_AllAttached") = true, level(show, 0x82BFD7F8);
            Expect(yes(axe, u"HiddenGame") && yes(gun, u"HiddenGame") && !yes(key, u"HiddenGame"), "and what is in a holster");
            arrive(show, 0), level(show, 0x82BFD7F8);
            Expect(!yes(axe, u"HiddenGame") && !yes(gun, u"HiddenGame"), "and shown again");

            ScriptObject& ask = step(u"SHGame.HasInventory", 1, 2);
            const auto wanted = [&](std::initializer_list<const char16_t*> ids, bool all, bool in_hands) {
                ResizeArray(ElementOf(machine, ask, u"m_ItemIDs"), list(ask, u"m_ItemIDs"), 0);
                for (const char16_t* id : ids)
                    put(ask, u"m_ItemIDs", { std::u16string(id) });
                yes(ask, u"m_AllItems") = all, yes(ask, u"m_AsCurrent") = in_hands;
                level(ask, 0x82BFCC88);
                return fired(ask);
            };
            Expect(wanted({ u"Axe" }, false, false) == "00", "nobody to ask");
            in(ask, u"m_Pawn") = &player;
            Expect(wanted({ u"axe" }, false, false) == "10" && wanted({ u"Saw" }, false, false) == "01" && wanted({ u"Saw", u"Key" }, false, false) == "10" && wanted({ u"Saw", u"Key" }, true, false) == "01" && wanted({ u"Axe", u"Key" }, true, false) == "10", "one of the things, or all");
            Expect(wanted({ u"Key" }, false, true) == "01" && wanted({ u"Axe" }, false, true) == "10", "or in the hands");
            in(ask, u"m_Pawn") = &other;
            Expect(refused([&] { wanted({ u"Axe" }, false, false); }) == Refusal::Script, "a person without a bag");
            ScriptObject& lamp = make(u"SHGame.SHInventory_GadgetFlashUV");
            one_more(bag, u"m_Slots").Get<ScriptObject*>(u"m_Item") = &lamp;
            Expect(refused([&] { level(show, 0x82BFD7F8); }) == Refusal::Script, "a lamp needs its parts");
        }
        // Rooms
        {
            ScriptObject &room = make(u"Engine.Volume"), &op = step(u"SHGame.InVolume", 1, 2);
            const auto asked = [&](uint32_t function) { return level(op, function), fired(op); };
            Expect(asked(0x82C0B5F0) == "01" && asked(0x82C02088) == "01", "no room, nobody there");
            in(op, u"m_Volume") = &room, put(op, u"m_Actors", { &player, &chair });
            Expect(asked(0x82C0B5F0) == "01" && asked(0x82C02088) == "01", "an empty room");
            put(room, u"Touching", { &table, &hero });
            const bool one = asked(0x82C0B5F0) == "10";
            yes(op, u"m_AllInside") = true;
            const bool not_all = asked(0x82C0B5F0) == "01";
            put(room, u"Touching", { &chair });
            Expect(one && not_all && asked(0x82C0B5F0) == "10", "one or all, a player's pawn counts");
            Expect(asked(0x82C02088) == "10", "somebody is there");
            yes(op, u"m_ExcludePlayer") = true;
            Expect(asked(0x82C02088) == "01", "besides the player");
            put(room, u"Touching", { &other }), yes(op, u"m_CheckOnlyAlive") = true, whole(other, u"Health") = 0;
            const bool dead = asked(0x82C02088) == "01";
            whole(other, u"Health") = 1;
            Expect(dead && asked(0x82C02088) == "10", "who is alive");
            const Members state_bits = Inside(machine, other, u"m_PawnState");
            state_bits.Get<uint32_t>(u"A") = 1u << 3, state_bits.Get<uint32_t>(u"B") = 1u << 5; // 35 and 5
            const auto query = [&](std::initializer_list<std::pair<int, bool>> states) {
                ResizeArray(ElementOf(machine, op, u"m_PawnStateQueries"), list(op, u"m_PawnStateQueries"), 0);
                for (const auto& [which, set] : states)
                {
                    Members q = one_more(op, u"m_PawnStateQueries");
                    q.Get<uint8_t>(u"m_State") = uint8_t(which), q.Get<bool>(u"m_Set") = set;
                }
                return asked(0x82C02088);
            };
            Expect(query({ { 5, true }, { 35, true }, { 3, false }, { 64, false }, { 133, true } }) == "10" && query({ { 5, true }, { 35, false } }) == "01" && query({ { 3, true } }) == "01" && query({ { 69, true } }) == "01", "in certain states");
        }
        // Saved games
        {
            ScriptObject &op = step(u"SHGame.IsGameLoading", 1, 2), &saves = make(u"SHGame.SHGameSaveMgr");
            const auto on = [&] { return UpdateLevelStep(machine, state, op, 0x82C0D008, 0.1f).value(); };
            level(op, 0x82C0CF40);
            Expect(fired(op) == "10" && yes(op, u"IsFinished") && on(), "without saved games none is being loaded");
            state.subsystems.push_back(&saves), yes(saves, u"LoadInProgress") = true, level(op, 0x82C0CF40);
            const bool waits = fired(op) == "00" && !on() && fired(op) == "00";
            yes(saves, u"LoadInProgress") = false;
            Expect(waits && on() && fired(op) == "10" && yes(op, u"IsFinished"), "it waits until one is loaded");
            yes(saves, u"LoadInProgress") = yes(op, u"TriggerImmediately") = true, level(op, 0x82C0CF40);
            Expect(fired(op) == "01" && on(), "or says at once that one is");
            Expect(!UpdateLevelStep(machine, state, op, 1, 0.1f) && !DeactivateLevelStep(machine, op, 1) && !level(op, 1), "functions that are no step's");
        }
        // Materials
        {
            ScriptObject &op = step(u"Engine.SetParam", 1, 1), &material = make(u"Engine.MaterialInstanceConstant");
            Field<ScriptName>(machine, op, u"ParamName") = machine.NameFrom(u"Wet"), real(op, u"ScalarValue") = 0.5f;
            Field<std::array<float, 4>>(machine, op, u"VectorValue") = { 1, 2, 3, 4 }, in(op, u"NewTexture") = &table;
            for (const uint32_t function : { 0x826E66E8u, 0x82A0EAC0u, 0x82A0EAF0u })
                Expect(level(op, function), "no material, nothing to do");
            in(op, u"MatInst") = &material;
            level(op, 0x826E66E8), level(op, 0x82A0EAC0), level(op, 0x82A0EAF0);
            real(op, u"ScalarValue") = 0.75f, level(op, 0x826E66E8);
            Field<ScriptName>(machine, op, u"ParamName") = machine.NameFrom(u"Dirty"), level(op, 0x826E66E8);
            const auto entry = [&](const char16_t* which, int32_t i) { return InList(machine, material, which, list(material, which), i); };
            Expect(list(material, u"ScalarParameterValues").count == 2 && entry(u"ScalarParameterValues", 0).Get<float>(u"ParameterValue") == 0.75f && entry(u"ScalarParameterValues", 1).Get<ScriptName>(u"ParameterName") == machine.NameFrom(u"Dirty"), "a number of a material, once for each name");
            Expect(entry(u"VectorParameterValues", 0).Get<std::array<float, 4>>(u"ParameterValue") == std::array<float, 4>{ 1, 2, 3, 4 } && entry(u"TextureParameterValues", 0).Get<ScriptObject*>(u"ParameterValue") == &table, "a colour and a picture");
            in(op, u"MatInst") = &make(u"Engine.MaterialInstance");
            Expect(refused([&] { level(op, 0x826E66E8); }) == Refusal::NotWritten, "another kind of material is not written");

            ScriptObject& blend = step(u"SHGame.Blend", 3, 3);
            uint8_t& now = byte(blend, u"CurrentState");
            float& at = real(blend, u"CurrentValue");
            level(blend, 0x82C0CAB8);
            Expect(fired(blend) == "001" && now == 3, "nothing to change");
            put(blend, u"MaterialInstances", { &material, static_cast<ScriptObject*>(nullptr) }), Field<ScriptName>(machine, blend, u"BlendParamName") = machine.NameFrom(u"Wet");
            real(blend, u"BlendInTime") = 1, real(blend, u"BlendMinValue") = 1, real(blend, u"BlendMaxValue") = 3, at = 0;
            const auto on = [&](float seconds) { return UpdateLevelStep(machine, state, blend, 0x82C0CC78, seconds).value(); };
            level(blend, 0x82C0CAB8);
            Expect(fired(blend) == "100" && real(blend, u"BlendOutTime") > 0 && real(blend, u"BlendOutTime") < 0.001f && at == 0, "a time of 0 is a very short time");
            real(blend, u"BlendOutTime") = 2;
            Expect(!on(1) && at == 1.5f && entry(u"ScalarParameterValues", 0).Get<float>(u"ParameterValue") == 1.5f && now == 0, "it rises, from the least on");
            arrive(blend, -1);
            Expect(!on(1) && at == 2 && !on(4) && at == 3 && now == 3 && fired(blend) == "010" && on(1), "up to the most");
            arrive(blend, 2);
            Expect(!on(1) && now == 1 && at == 2.75f && !on(0.125f) && now == 0 && at == 2.8125f, "the third input turns it round");
            arrive(blend, 1), at = 9;
            Expect(!on(1) && now == 1 && at == 2.75f && !on(9) && at == 1 && fired(blend) == "010" && now == 3, "it falls, from the most on, to the least");
            arrive(blend, 2);
            Expect(!on(1) && now == 0 && at == 1.5f, "and from there it rises again");
            yes(blend, u"OverrideInitialBlendValue") = true, real(blend, u"BlendOverrideValue") = 2.5f, level(blend, 0x82C0CAB8);
            const bool set = at == 2.5f;
            now = 0;
            Expect(set && DeactivateLevelStep(machine, blend, 0x82C0CB88) && now == 3, "it can start elsewhere; its end");
        }
        // What the player's friends see
        {
            ScriptObject &told = make(u"SHGame.RichPresenceManager"), &where = step(u"SHGame.SeqAct_RichPresence_Location", 3, 2), &what = step(u"SHGame.SeqAct_RichPresence_Activity", 1, 1);
            std::vector<int32_t> shown;
            machine.Register(u"SHGame.RichPresenceManager.Shown", [&](NativeCall& call) { shown.push_back(call.Get<int32_t>(0)); });
            const auto group = [&](ScriptObject& op, int32_t first, int32_t inputs, int32_t output, int32_t outputs) {
                Members g = one_more(op, u"Groups");
                g.Get<int32_t>(u"m_ILinkFirst") = first, g.Get<int32_t>(u"m_ILinksNum") = inputs, g.Get<int32_t>(u"m_OLinkFirst") = output, g.Get<int32_t>(u"m_OLinksNum") = outputs;
            };
            group(where, 1, 2, 1, 1), group(what, 0, 1, 0, 0);
            byte(where, u"m_Location") = 4, whole(told, u"m_ActivityVal") = 2, state.presence = &told;
            level(where, 0x82BFA390);
            Expect(shown.empty() && fired(where) == "00", "an input of no group");
            arrive(where, 2), level(where, 0x82BFA390);
            Expect(whole(told, u"m_LocationVal") == 4 && whole(told, u"m_ActivityVal") == 2 && shown == std::vector<int32_t>{ 3 } && fired(where) == "01", "where the player is");
            byte(where, u"m_Location") = 0, level(where, 0x82BFA390);
            Expect(whole(told, u"m_ActivityVal") == 0 && shown.size() == 2, "nowhere, and then doing nothing");
            yes(where, u"Obsolete") = true, level(where, 0x82BFA390);
            Expect(shown.size() == 2, "a step that is not used any more");
            byte(what, u"m_Activity") = 5, real(what, u"m_Duration") = 10, level(what, 0x82BFA390);
            Expect(whole(told, u"m_ActivityVal") == 6 && real(told, u"m_ActivityTime") == 30 && shown.size() == 3 && fired(what) == "0", "what the player does, for half a minute at least");
            whole(told, u"m_ActivityVal") = 11, real(what, u"m_Duration") = 40, level(what, 0x82BFA390);
            Expect(whole(told, u"m_ActivityVal") == 11 && whole(told, u"m_ActivityPrevVal") == 6 && real(told, u"m_ActivityTime") == 40 && shown.size() == 3, "after a fight");
            whole(told, u"m_ActivityVal") = 1, yes(told, u"m_InCombat") = true, byte(what, u"m_Activity") = 10, level(what, 0x82BFA390);
            Expect(whole(told, u"m_ActivityVal") == 0 && shown.size() == 3, "an unknown one, told later");
            ScriptObject& neither = step(u"SHGame.SHSequenceAction", 1, 1);
            group(neither, 0, 1, 0, 1);
            Expect(refused([&] { level(neither, 0x82BFA390); }) == Refusal::NotWritten, "other steps with groups are not written");
        }
        // How hard the game is, and places for actions
        ScriptObject& game = make(u"SHGame.SHGameInfo");
        {
            ScriptObject& op = step(u"SHGame.GetDifficulty", 1, 1);
            whole(op, u"GameDifficulty") = 9, level(op, 0x82C0CE90);
            const bool none = whole(op, u"GameDifficulty") == 0;
            in(info, u"Game") = &game, byte(game, u"SHAdventureDifficulty") = 1, byte(game, u"SHGameDifficulty") = 2, level(op, 0x82C0CE90);
            Expect(none && whole(op, u"AdventureDifficulty") == 1 && whole(op, u"GameDifficulty") == 2, "how hard the game is");
            byte(game, u"SHGameDifficulty") = 3;
            level(op, 0x82C0CE90);
            Expect(whole(op, u"GameDifficulty") == 1, "without settings it is as usual");
            ScriptObject &part = step(u"SHGame.ActiveComponent", 1, 2), &spot = make(u"SHGame.ActionPoint2");
            whole(spot, u"m_ActiveCompIndex") = 2, put(part, u"Targets", { &spot }), level(part, 0x82C12F38);
            const bool one = whole(part, u"m_CompIndex") == 2 && fired(part) == "10";
            put(part, u"Targets", { &spot }), level(part, 0x82C12F38);
            Expect(one && fired(part) == "01", "which part of a place is at work, if it is one place");
        }
        // Things in the level that are on or off
        {
            ScriptObject &lists = make(u"SHGame.ActorLists"), &op = step(u"SHGame.ToggleWeapon", 2, 1);
            std::map<std::u16string, ScriptObject*> e;
            for (const char16_t* kind : { u"SHMapEntity", u"SmashableActor", u"Plain", u"Radio", u"WalkieTalkieTarget", u"ActionPoint2", u"EdgeActor_Fall", u"PushableObject", u"HiddenSoundObject", u"ObjectCaster" })
            {
                e[kind] = &make(std::u16string(u"SHGame.") + kind);
                if (e[kind] != e[u"Radio"])
                    put(op, u"Targets", { e[kind] });
            }
            put(op, u"Targets", { &chair });
            const auto turn = [&](bool on) { arrive(op, on ? 0 : 1), level(op, 0x82BFE330); };
            const auto on = [&] { std::u16string all; for (const auto& [kind, o] : e) if (yes(*o, u"m_IsEnabled")) all += kind.substr(0, 2); return all; };
            real(lists, u"m_TimeToUpdate") = 9;
            turn(true);
            Expect(on() == u"PlSHSmWa" && fired(op) == "1", "things are switched on, if they are ready");
            turn(false), state.entities = &lists, turn(true);
            Expect(has(lists, u"m_Interactions", { e[u"SmashableActor"], e[u"SHMapEntity"] }) && has(lists, u"m_WTTargets", { e[u"WalkieTalkieTarget"] }) && real(lists, u"m_TimeToUpdate") == 0, "and are in the lists of what can be used");
            for (const char16_t* kind : { u"ActionPoint2", u"HiddenSoundObject", u"ObjectCaster" })
                yes(*e[kind], u"m_Valid") = true;
            put(*e[u"EdgeActor_Fall"], u"m_Volumes", { &chair }), put(*e[u"PushableObject"], u"m_EntryPoints", { &chair });
            yes(*e[u"WalkieTalkieTarget"], u"m_IsEnabled") = false; // it is in its list already
            turn(true);
            Expect(has(lists, u"m_WTTargets", { e[u"WalkieTalkieTarget"] }) && on() == u"AcEdHiObPlPuSHSmWa" && list(lists, u"m_Interactions").count == 5 && has(lists, u"m_HiddenSounds", { e[u"HiddenSoundObject"] }), "those that are ready now too, and no one twice");
            real(lists, u"m_TimeToUpdate") = 9, DisableEntity(machine, state, *e[u"SmashableActor"]);
            Expect(list(lists, u"m_Interactions").count == 4 && Steps::At(list(lists, u"m_Interactions"), 0) == e[u"ActionPoint2"] && real(lists, u"m_TimeToUpdate") == 0, "the last in a list takes the place of what goes");
            turn(false);
            Expect(on().empty() && has(lists, u"m_Interactions", { e[u"PushableObject"] }) && yes(*e[u"PushableObject"], u"m_WasDisabled") && real(*e[u"ObjectCaster"], u"m_TimeToCast") == -1 && !list(lists, u"m_HiddenSounds").count && !list(lists, u"m_WTTargets").count, "all are switched off; what can be pushed leaves its list later");
            Expect(refused([&] { EnableEntity(machine, state, *e[u"Radio"]); }) == Refusal::NotWritten, "a radio is not written");
            yes(*e[u"Radio"], u"m_IsEnabled") = true;
            Expect(refused([&] { DisableEntity(machine, state, *e[u"Radio"]); }) == Refusal::NotWritten, "nor is its end");
            ScriptObject &spot = *e[u"ActionPoint2"], &shown = make(u"Engine.Actor");
            put(spot, u"m_Act4Effects", { static_cast<ScriptObject*>(nullptr), &shown }), put(shown, u"Components", { &make(u"Engine.PrimitiveComponent") });
            EnableEntity(machine, state, spot);
            const bool enabled = yes(spot, u"m_IsEnabled");
            yes(spot, u"m_Reg4Effects") = true;
            const Refusal ends = refused([&] { DisableEntity(machine, state, spot); }); // nobody keeps what glows
            yes(spot, u"m_IsEnabled") = false, put(shown, u"Components", { &make(u"Engine.MeshComponent") });
            Expect(enabled && ends == Refusal::Script && refused([&] { EnableEntity(machine, state, spot); }) == Refusal::Script, "a place that glows needs somebody who makes it glow");
        }
        // Sounds that a saved game starts again
        {
            const auto note = [&](const char16_t* function, uint8_t kind, const char16_t* cue, const char16_t* who, float volume) {
                const ScriptFunction* f = machine.FindFunction(game, machine.NameFrom(function));
                alignas(16) std::byte block[128]{};
                ConstructValues(*f->type, block);
                const Members sound(machine, *f->parameters.at(0)->structure, block + f->parameters[0]->offset);
                sound.Get<uint8_t>(u"PlaySoundType") = kind, sound.Get<std::u16string>(u"TheSoundCue") = cue, sound.Get<std::u16string>(u"TheActor") = who, sound.Get<float>(u"VolumeMultiplier") = volume;
                machine.Call(game, *f, block, nullptr);
                DestroyValues(*f->type, block);
            };
            const auto noted = [&](int32_t i) { return InList(machine, game, u"AmbientSoundInfo", list(game, u"AmbientSoundInfo"), i); };
            note(u"RegisterAmbientSound", 1, u"Rain", u"Roof", 0.5f), note(u"RegisterAmbientSound", 1, u"RAIN", u"roof", 0.7f), note(u"RegisterAmbientSound", 2, u"Rain", u"Roof", 0.8f), note(u"RegisterAmbientSound", 1, u"Rain", u"Wall", 0.9f), note(u"RegisterAmbientSound", 1, u"Wind", u"Wall", 0.9f);
            Expect(list(game, u"AmbientSoundInfo").count == 4 && noted(0).Get<std::u16string>(u"TheSoundCue") == u"Rain" && noted(0).Get<float>(u"VolumeMultiplier") == 0.5f, "a sound is noted once");
            note(u"UnregisterAmbientSound", 3, u"Rain", u"Roof", 0), note(u"UnregisterAmbientSound", 1, u"rain", u"Roof", 0);
            Expect(list(game, u"AmbientSoundInfo").count == 3 && noted(0).Get<uint8_t>(u"PlaySoundType") == 2, "until it ends");
        }
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}
