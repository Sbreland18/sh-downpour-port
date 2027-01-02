// The engine's script functions on a small package made here (no game data): actors with timers and owners, and a loop that
// changes what it goes through. The comparison with the original is NativeScriptTest.

#include "engine.h"
#include "test_types.h"
#include "frame.h"
#include "vector_math.h"
#include "components.h"
#include "world_checks.h"

#include <cstdio>
#include <cstring>
#include <functional>
#include <utility>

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
    constexpr uint64_t kOut = 0x100, kOptional = 0x10;
    Maker m;
    Builder build{ m };
    const int32_t cls = m.Add("Class", "Actor", 0);
    const int32_t defaults = m.Add("Object", "Default__Actor", 0, 0x200);

    const int32_t data = m.Add("ScriptStruct", "TimerData", cls);
    std::vector<Member> timer{ { "bLoop", "BoolProperty" }, { "bPaused", "BoolProperty" }, { "FuncName", "NameProperty" }, { "Rate", "FloatProperty" }, { "Count", "FloatProperty" },
        { "TimerTimeDilation", "FloatProperty" }, { "TimerObj", "ObjectProperty", 0, cls } };
    const int32_t first = build.Variables(data, timer, 0);
    build.Begin(data, false, first, nullptr);
    m.Data(data).U32(0), m.PutName(m.Data(data), "None");

    std::vector<Member> xyz{ { "X", "FloatProperty" }, { "Y", "FloatProperty" }, { "Z", "FloatProperty" } }, turns{ { "Pitch", "IntProperty" }, { "Yaw", "IntProperty" }, { "Roll", "IntProperty" } };
    const auto structure = [&](const char* name, std::vector<Member>& members) {
        const int32_t object = m.Add("ScriptStruct", name, cls);
        build.Begin(object, false, build.Variables(object, members, 0), nullptr);
        m.Data(object).U32(0), m.PutName(m.Data(object), "None");
        return object;
    };
    std::vector<Member> halves{ { "A", "IntProperty" }, { "B", "IntProperty" } };
    const int32_t vector = structure("Vector", xyz), rotator = structure("Rotator", turns), qword = structure("QWord", halves);

    const auto element = [&](const char* kind, const char* name, int32_t detail) {
        std::vector<Member> one{ { name, kind, 0, detail } };
        return build.Variables(cls, one, 0);
    };
    const int32_t of_timers = element("StructProperty", "Timers_Element", data), of_actors = element("ObjectProperty", "Actors_Element", cls);
    std::vector<Member> own{ { "Owner", "ObjectProperty", 0, cls }, { "Timers", "ArrayProperty", 0, of_timers }, { "Children", "ArrayProperty", 0, of_actors }, { "Touching", "ArrayProperty", 0, of_actors },
        { "AllComponents", "ArrayProperty", 0, of_actors }, { "DrawScale", "FloatProperty" }, { "Gained", "IntProperty" }, { "Lost", "IntProperty" }, { "LatentSeqNode", "ObjectProperty", 0, cls }, { "Pawn", "ObjectProperty", 0, cls }, { "bPlaying", "BoolProperty" }, { "bRelevant", "BoolProperty" } };
    // What an actor stands on, and what it touches.
    for (const Member& v : { Member{ "Base", "ObjectProperty", 0, cls }, { "PhysicsVolume", "ObjectProperty", 0, cls }, { "BaseSkelComponent", "ObjectProperty", 0, cls }, { "CollisionComponent", "ObjectProperty", 0, cls },
             { "BaseBoneName", "NameProperty" }, { "Attached", "ArrayProperty", 0, of_actors }, { "Components", "ArrayProperty", 0, of_actors }, { "GeneratedEvents", "ArrayProperty", 0, of_actors },
             { "Location", "StructProperty", 0, vector }, { "RelativeLocation", "StructProperty", 0, vector }, { "Velocity", "StructProperty", 0, vector }, { "Acceleration", "StructProperty", 0, vector },
             { "DrawScale3D", "StructProperty", 0, vector }, { "PrePivot", "StructProperty", 0, vector }, { "Rotation", "StructProperty", 0, rotator }, { "RelativeRotation", "StructProperty", 0, rotator }, { "RotationRate", "StructProperty", 0, rotator }, { "AngularVelocity", "StructProperty", 0, vector }, { "Physics", "ByteProperty", 0 } })
        own.push_back(v);
    // What only matters when one is made, moved or removed.
    for (const Member& v : { Member{ "Outer", "ObjectProperty", 0, cls }, { "Class", "ObjectProperty", 0, cls }, { "Name", "NameProperty" }, { "ObjectFlags", "StructProperty", 0, qword }, { "Tag", "NameProperty" },
             { "WorldInfo", "ObjectProperty", 0, cls }, { "Instigator", "ObjectProperty", 0, cls }, { "CreationTime", "FloatProperty" }, { "TimeSeconds", "FloatProperty" }, { "NetMode", "ByteProperty" },
             { "Role", "ByteProperty" }, { "RemoteRole", "ByteProperty" }, { "CollisionType", "ByteProperty" },
             { "LifeSpan", "FloatProperty" }, { "CustomTimeDilation", "FloatProperty" }, { "TickGroup", "ByteProperty" }, { "bPlayersOnly", "BoolProperty" }, { "LatentFloat", "FloatProperty" }, { "Ticks", "FloatProperty" }, { "LatentActions", "ArrayProperty", 0, of_actors }, { "PendingTouch", "ObjectProperty", 0, cls } })
        own.push_back(v);
    for (const char* flag : { "bBegunPlay", "bJustTeleported", "bCollideWhenPlacing", "bNoEncroachCheck", "bNetTemporary", "bNoDelete", "bPendingDelete", "bTicked", "bShouldBaseAtStartup", "bComponentOutsideWorld", "bCallRigidBodyWakeEvents", "bIsMoving" })
        own.push_back({ flag, "BoolProperty" });
    for (const char* flag : { "bStatic", "bHidden", "bDeleteMe", "bNetDirty", "bOnlyOwnerSee", "bTickIsDisabled", "bMovable", "bCollideComplex", "bWorldGeometry", "bHardAttach", "bCollideActors", "bBlockActors", "bIgnoreEncroachers", "bCollideWorld", "bCollideAsEncroacher", "bProjTarget", "bShadowParented", "bForceOctreeSNFilter", "bComponentOutsideWorld" })
        own.push_back({ flag, "BoolProperty" });
    build.Variables(cls, own, 0);
    int32_t ticks = 0;
    for (const Member& v : own)
        if (v.name == std::string("Ticks"))
            ticks = v.object;
    const int32_t gained = own[6].object, lost = own[7].object;

    std::vector<Builder::Function> functions;
    std::vector<const char*> names;
    const auto add = [&](const char* name, uint32_t flags, std::vector<Member> list, const std::function<void(Code&, const std::vector<Member>&)>& write = nullptr) {
        functions.push_back(build.Add(cls, name, 0, flags, std::move(list), write));
        names.push_back(name);
        return functions.back().object;
    };
    const auto object = [&](const char* name, uint64_t flags) { return Member{ name, "ObjectProperty", kParameter | flags, cls }; };
    const auto parameter = [](const char* name, const char* kind, uint64_t flags = 0) { return Member{ name, kind, kParameter | flags }; };
    const int32_t set_timer = add("SetTimer", kNative | kDefined, { parameter("Rate", "FloatProperty"), parameter("bLoop", "BoolProperty", kOptional), parameter("Function", "NameProperty", kOptional), object("Object", kOptional) });
    const int32_t clear_timer = add("ClearTimer", kNative | kDefined, { parameter("Function", "NameProperty", kOptional), object("Object", kOptional) });
    const int32_t active = add("IsTimerActive", kNative | kDefined, { parameter("Function", "NameProperty", kOptional), object("Object", kOptional), parameter("ReturnValue", "BoolProperty", kResult) });
    const int32_t set_owner = add("SetOwner", kNative | kDefined, { object("NewOwner", 0) });
    const int32_t dynamic = add("DynamicActors", kNative | kDefined, { object("BaseClass", 0), object("Actor", kOut), object("Interface", kOptional) });
    const int32_t touching = add("TouchingActors", kNative | kDefined, { object("BaseClass", 0), object("Actor", kOut) });
    const auto set = [](Code& c, int32_t variable) { c.Do(Op::Let).Variable(Op::InstanceVariable, variable).Int(1).Do(Op::Return).Do(Op::Nothing); };
    add("GainedChild", kDefined, { object("Other", 0) }, [&](Code& c, const auto&) { set(c, gained); });
    add("LostChild", kDefined, { object("Other", 0) }, [&](Code& c, const auto&) { set(c, lost); });

    // foreach LIST(class'Actor', a) { a.SetTimer(2.0, true, 'Go'); a.SetOwner(self); }
    const auto loop = [&](int32_t list) {
        return [&, list](Code& c, const std::vector<Member>& v) {
            const int32_t a = v[0].object;
            const auto on_a = [&](int32_t f, const std::function<void()>& arguments) {
                c.Do(Op::Context).Variable(Op::LocalVariable, a);
                const size_t skip = c.bytes.data.size();
                c.bytes.U16(0), c.bytes.U32(0), c.objects++, c.bytes.U8(0);
                const uint32_t from = c.At();
                c.Variable(Op::FinalFunction, f);
                arguments();
                c.Do(Op::EndOfParameters);
                c.bytes.data[skip] = uint8_t((c.At() - from) >> 8), c.bytes.data[skip + 1] = uint8_t(c.At() - from);
            };
            c.Do(Op::Iterator).Variable(Op::FinalFunction, list).Variable(Op::ObjectConstant, cls).Variable(Op::LocalVariable, a).Do(Op::EndOfParameters);
            c.bytes.U16(0);
            const size_t end = c.bytes.data.size() - 2;
            on_a(set_timer, [&] { c.Do(Op::FloatConstant).bytes.U32(0x40000000), c.Do(Op::True).Name("Go"); });
            on_a(set_owner, [&] { c.Do(Op::Self); });
            c.Do(Op::IteratorNext);
            c.Land(end);
            c.Do(Op::IteratorPop).Do(Op::Return).Do(Op::Nothing);
        };
    };
    add("Everyone", kDefined, { { "a", "ObjectProperty", 0, cls } }, loop(dynamic));
    add("Near", kDefined, { { "a", "ObjectProperty", 0, cls } }, loop(touching));
    add("Stop", kDefined, {}, [&](Code& c, const auto&) { c.Variable(Op::FinalFunction, clear_timer).Name("Go").Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); });
    add("Leave", kDefined, {}, [&](Code& c, const auto&) { c.Variable(Op::FinalFunction, set_owner).Do(Op::NoObject).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); });
    add("Runs", kDefined, { parameter("ReturnValue", "BoolProperty", kResult) }, [&](Code& c, const auto&) { c.Do(Op::Return).Variable(Op::FinalFunction, active).Name("Go").Do(Op::EndOfParameters); });

    const int32_t set_base = add("SetBase", kNative | kDefined, { object("NewBase", 0), { "NewFloor", "StructProperty", kParameter | kOptional, vector }, object("SkelComp", kOptional), parameter("AttachName", "NameProperty", kOptional) });
    const int32_t set_physics = add("SetPhysics", kNative | kDefined, { parameter("newPhysics", "ByteProperty") });
    const int32_t set_collision = add("SetCollision", kNative | kDefined, { parameter("bNewColActors", "BoolProperty", kOptional), parameter("bNewBlockActors", "BoolProperty", kOptional), parameter("bNewIgnoreEncroachers", "BoolProperty", kOptional) });
    for (const char* event : { "UnTouch", "Attach", "Detach", "PhysicsChangedFor", "ActorEnteredVolume", "ActorLeavingVolume", "PhysicsVolumeChange" })
        add(event, kDefined, { object("Other", 0) }, [](Code& c, const auto&) { c.Do(Op::Return).Do(Op::Nothing); });
    for (const char* event : { "BaseChange", "CollisionChanged", "PreBeginPlay", "PostBeginPlay", "SetInitialState", "Destroyed" })
        add(event, kDefined, {}, [](Code& c, const auto&) { c.Do(Op::Return).Do(Op::Nothing); });
    add("BeginState", kDefined, { parameter("PreviousStateName", "NameProperty") }, [](Code& c, const auto&) { c.Do(Op::Return).Do(Op::Nothing); });
    add("EndState", kDefined, { parameter("NextStateName", "NameProperty") }, [](Code& c, const auto&) { c.Do(Op::Return).Do(Op::Nothing); });
    add("Ride", kDefined, { object("On", 0) }, [&](Code& c, const std::vector<Member>& v) { c.Variable(Op::FinalFunction, set_base).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); });
    add("Fall", kDefined, {}, [&](Code& c, const auto&) {
        c.Variable(Op::FinalFunction, set_physics).Do(Op::ByteConstant).bytes.U8(2);
        c.Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing);
    });
    add("Fade", kDefined, {}, [&](Code& c, const auto&) { c.Variable(Op::FinalFunction, set_collision).Do(Op::False).Do(Op::False).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); });

    const int32_t set_location = add("SetLocation", kNative | kDefined, { { "NewLocation", "StructProperty", kParameter, vector }, parameter("ReturnValue", "BoolProperty", kResult) });
    const int32_t set_rotation = add("SetRotation", kNative | kDefined, { { "NewRotation", "StructProperty", kParameter, rotator }, parameter("ReturnValue", "BoolProperty", kResult) });
    const int32_t stop_time = add("SetTickIsDisabled", kNative | kDefined, { parameter("bInDisabled", "BoolProperty") });
    add("Freeze", kDefined, { parameter("bOn", "BoolProperty") }, [&](Code& c, const std::vector<Member>& v) {
        c.Variable(Op::FinalFunction, stop_time).Do(Op::BoolVariable).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing);
    });
    const int32_t destroy = add("Destroy", kNative | kDefined, { parameter("ReturnValue", "BoolProperty", kResult) });
    const int32_t spawn = add("Spawn", kNative | kDefined, { object("SpawnClass", 0), object("SpawnOwner", kOptional), parameter("SpawnTag", "NameProperty", kOptional), { "SpawnLocation", "StructProperty", kParameter | kOptional, vector },
                                                              { "SpawnRotation", "StructProperty", kParameter | kOptional, rotator }, object("ActorTemplate", kOptional), parameter("bNoCollisionFail", "BoolProperty", kOptional), object("ReturnValue", kResult) });
    add("PutAt", kDefined, { { "At", "StructProperty", kParameter, vector }, parameter("ReturnValue", "BoolProperty", kResult) },
        [&](Code& c, const std::vector<Member>& v) { c.Do(Op::Return).Variable(Op::FinalFunction, set_location).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters); });
    add("TurnTo", kDefined, { { "To", "StructProperty", kParameter, rotator }, parameter("ReturnValue", "BoolProperty", kResult) },
        [&](Code& c, const std::vector<Member>& v) { c.Do(Op::Return).Variable(Op::FinalFunction, set_rotation).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters); });
    add("Go", kDefined, { parameter("ReturnValue", "BoolProperty", kResult) }, [&](Code& c, const auto&) { c.Do(Op::Return).Variable(Op::FinalFunction, destroy).Do(Op::EndOfParameters); });
    add("Make", kDefined, { object("What", 0), object("ReturnValue", kResult) },
        [&](Code& c, const std::vector<Member>& v) { c.Do(Op::Return).Variable(Op::FinalFunction, spawn).Variable(Op::LocalVariable, v[0].object).Do(Op::Self).Do(Op::EndOfParameters); });

    add("Breed", kDefined, {}, [&](Code& c, const auto&) { c.Variable(Op::FinalFunction, spawn).Variable(Op::ObjectConstant, cls).Do(Op::Self).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); });

    // Tick(DeltaTime) { Ticks = DeltaTime; }  Alarm() { Lost = 1; }  state Waiting { Begin: Sleep(0.5); Gained = 5; }
    const int32_t sleep = add("Sleep", kNative | kDefined, { parameter("Seconds", "FloatProperty") });
    add("Tick", kDefined, { parameter("DeltaTime", "FloatProperty") },
        [&](Code& code, const std::vector<Member>& v) { code.Do(Op::Let).Variable(Op::InstanceVariable, ticks).Variable(Op::LocalVariable, v[0].object).Do(Op::Return).Do(Op::Nothing); });
    add("Alarm", kDefined, {}, [&](Code& code, const auto&) { set(code, lost); });
    for (const char* event : { "OutsideWorldBounds", "LongFall" })
        add(event, kDefined, {}, [&](Code& code, const auto&) { set(code, lost); });
    const int32_t waiting = m.Add("State", "Waiting", cls);
    Code body{ m, {} };
    body.Variable(Op::FinalFunction, sleep).Do(Op::FloatConstant).bytes.U32(0x3F000000);
    body.Do(Op::EndOfParameters).Do(Op::Let).Variable(Op::InstanceVariable, gained).Int(5).Do(Op::Stop);
    const uint32_t labels = body.At();
    body.Do(Op::LabelTable), m.PutName(body.bytes, "Begin"), body.bytes.U32(0), m.PutName(body.bytes, "None"), body.bytes.U32(~0u);
    body.Do(Op::EndOfScript);
    build.Begin(waiting, false, 0, &body);
    m.Data(waiting).U32(~0u), m.Data(waiting).U16(labels + 1), m.Data(waiting).U32(0), m.Data(waiting).U32(0);

    build.Begin(cls, true, data, nullptr);
    Bytes& c = m.Data(cls);
    c.U32(0), c.U16(0xFFFF), c.U32(0), c.U32(uint32_t(functions.size()));
    for (size_t i = 0; i < functions.size(); i++)
        m.PutName(c, names[i]), c.U32(uint32_t(functions[i].object));
    c.U32(0), c.U32(0), m.PutName(c, "None"), c.U32(0), c.U32(0), m.PutName(c, "None"), c.U32(uint32_t(defaults));
    m.Data(data).Set32(12, uint32_t(waiting)), m.Data(waiting).Set32(12, uint32_t(functions[0].object));
    for (size_t i = 0; i < functions.size(); i++)
        m.Data(functions[i].object).Set32(12, uint32_t(i + 1 < functions.size() ? functions[i + 1].object : own[0].object));
    m.Data(defaults).U32(0), m.PutName(m.Data(defaults), "None");

    // Components: a cylinder, which is a thing with a place.
    std::vector<Member> four{ { "X", "FloatProperty" }, { "Y", "FloatProperty" }, { "Z", "FloatProperty" }, { "W", "FloatProperty" } };
    const int32_t plane = structure("Plane", four);
    std::vector<Member> rows{ { "XPlane", "StructProperty", 0, plane }, { "YPlane", "StructProperty", 0, plane }, { "ZPlane", "StructProperty", 0, plane }, { "WPlane", "StructProperty", 0, plane } };
    const int32_t matrix = structure("Matrix", rows);
    std::vector<Member> ball{ { "Origin", "StructProperty", 0, vector }, { "BoxExtent", "StructProperty", 0, vector }, { "SphereRadius", "FloatProperty" } };
    const int32_t bounds = structure("BoxSphereBounds", ball);
    const auto simple_class = [&](const char* class_name, int32_t parent, std::vector<Member> variables) {
        const int32_t object_of = m.Add("Class", class_name, 0), its_defaults = m.Add("Object", (std::string("Default__") + class_name).c_str(), 0, 0x200);
        build.Begin(object_of, true, build.Variables(object_of, variables, 0), nullptr);
        Bytes& b = m.Data(object_of);
        b.Set32(8, uint32_t(parent));
        b.U32(0), b.U16(0xFFFF), b.U32(0), b.U32(0);
        b.U32(0), b.U32(0), m.PutName(b, "None"), b.U32(0), b.U32(0), m.PutName(b, "None"), b.U32(uint32_t(its_defaults));
        m.Data(its_defaults).U32(0), m.PutName(m.Data(its_defaults), "None");
        return object_of;
    };
    std::vector<Member> lights{ { "bInitialized", "BoolProperty" }, { "Static", "BoolProperty" }, { "Dynamic", "BoolProperty" }, { "CompositeDynamic", "BoolProperty" } };
    const int32_t channels = structure("LightingChannelContainer", lights);
    std::vector<Member> of_primitives{ { "Owner", "ObjectProperty", 0, cls }, { "PhysMaterialOverride", "ObjectProperty", 0, cls }, { "LocalToWorld", "StructProperty", 0, matrix }, { "Bounds", "StructProperty", 0, bounds },
        { "CachedParentToWorld", "StructProperty", 0, matrix }, { "Translation", "StructProperty", 0, vector }, { "Scale3D", "StructProperty", 0, vector }, { "Rotation", "StructProperty", 0, rotator },
        { "LightingChannels", "StructProperty", 0, channels } };
    for (const char* flag : { "bAttached", "CollideActors", "BlockActors", "BlockZeroExtent", "BlockNonZeroExtent", "AlwaysCheckCollision", "bNeedsReattach", "bNeedsUpdateTransform", "AbsoluteTranslation", "AbsoluteRotation", "AbsoluteScale",
                              "bAcceptsLights", "bUsePrecomputedShadows", "bDontForceEnableDynamicChannel", "bHasExplicitShadowParent", "CastShadow", "bCastDynamicShadow", "bWasSNFiltered" })
        of_primitives.push_back({ flag, "BoolProperty" });
    for (const char* number : { "LocalToWorldDeterminant", "CachedMaxDrawDistance", "MaxDrawDistance", "Scale", "Scene" })
        of_primitives.push_back({ number, "FloatProperty" });
    for (const char* object_name : { "FogVolumeComponent", "LightEnvironment", "PreviousLightEnvironment", "ShadowParent", "BodyInstance" })
        of_primitives.push_back({ object_name, "ObjectProperty", 0, cls });
    for (const char* list_name : { "DecalList", "DecalsToReattach" })
        of_primitives.push_back({ list_name, "ArrayProperty", 0, of_actors });
    const int32_t primitive = simple_class("PrimitiveComponent", 0, of_primitives);
    simple_class("CylinderComponent", primitive, { { "CollisionRadius", "FloatProperty" }, { "CollisionHeight", "FloatProperty" } });

    std::vector<Member> parts_of_time{ { "A", "IntProperty" }, { "B", "IntProperty" } };
    std::vector<Member> of_sounds{ { "Owner", "ObjectProperty", 0, cls }, { "Scene", "FloatProperty" }, { "LastUpdateTime", "StructProperty", 0, structure("Double", parts_of_time) }, { "ComponentLocation", "StructProperty", 0, vector } };
    for (const char* flag : { "bAttached", "bNeedsReattach", "bNeedsUpdateTransform", "bAutoPlay", "bWasPlaying", "bStopWhenOwnerDestroyed" })
        of_sounds.push_back({ flag, "BoolProperty" });
    for (const char* number : { "PlaybackTime", "LastOcclusionCheckTime", "OcclusionCheckInterval", "FadeInStartTime", "FadeInStopTime", "FadeInTargetVolume", "FadeOutStartTime", "FadeOutStopTime", "FadeOutTargetVolume", "AdjustVolumeStartTime",
                                "AdjustVolumeStopTime", "AdjustVolumeTargetVolume", "CurrAdjustVolumeTargetVolume", "SourceInteriorVolume", "SourceInteriorLPF", "CurrentInteriorVolume", "CurrentInteriorLPF" })
        of_sounds.push_back({ number, "FloatProperty" });
    simple_class("AudioComponent", 0, of_sounds);

    std::string error;
    auto package = Package::Parse(m.Finish(), error);
    ScriptProgram program;
    if (!package || !program.Add(u"Engine", std::move(*package), error))
    {
        std::printf("FAIL: %s\n", error.c_str());
        return 1;
    }
    { // Sounds that slide, which are the simplest components with something to do in each frame
        Maker game;
        Builder makes{ game };
        const int32_t thing = game.Add("Class", "Thing", 0);
        Types t{ game, makes, thing };
        t.Class("Thing", 0, { One("Sound", thing), Real("VolumeMultiplier") }, thing);
        std::vector<Member> slides{ One("Owner", thing), Byte("TickGroup"), Flag("bAttached"), Flag("bNeedsReattach"), Flag("bNeedsUpdateTransform") }, blends = slides;
        for (const char* number : { "PlaybackTime", "PitchMultiplier", "m_SrcPitchValue", "m_SrcPitchTime", "m_DstPitchValue", "m_DstPitchTime" })
            slides.push_back(Real(number));
        t.Class("SHAudioComponent", 0, slides);
        const int32_t grade = t.Structure("SoundGradeInstance", { Whole("GradeIndex"), One("Sound", thing), Real("FinalBlendVolume"), Real("RemainingBlendTime"), Flag("bFadeOutAnhdStop") });
        for (const char* name : { "ActualGrade", "LastGrade" })
            blends.push_back({ name, "StructProperty", 0, grade });
        t.Class("SHGradedAudioComponent", 0, blends);
        auto second = Package::Parse(game.Finish(), error);
        if (!second || !program.Add(u"SHGame", std::move(*second), error))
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
        const auto value = [&]<typename T>(ScriptObject& o, const char16_t* n, T*) -> T& { return *reinterpret_cast<T*>(o.data + o.type->by_name.at(name(n))->offset); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return value(o, n, static_cast<ScriptArray*>(nullptr)); };
        const auto owner = [&](ScriptObject& o) { return value(o, u"Owner", static_cast<ScriptObject**>(nullptr)); };
        const auto whole = [&](ScriptObject& o, const char16_t* n) { return value(o, n, static_cast<int32_t*>(nullptr)); };
        const auto flag = [&](ScriptObject& o, const char16_t* n) -> bool& { return value(o, n, static_cast<bool*>(nullptr)); };
        const auto call = [&](ScriptObject& o, const char16_t* n, ScriptObject* argument = nullptr) {
            alignas(16) std::byte block[256]{};
            std::memcpy(block, &argument, sizeof(argument));
            const ScriptFunction* f = machine.FindFunction(o, name(n));
            if (!f)
                throw ScriptError("the test's function is not there");
            bool result = false;
            machine.Call(o, *f, block, f->result ? reinterpret_cast<std::byte*>(&result) : nullptr);
            return result;
        };
        std::vector<ScriptObject*> actors;
        for (const char16_t* n : { u"World", u"One", u"Two", u"Still", u"Gone" })
            actors.push_back(world.Create(program.Find(u"Engine.Actor"), n));
        ScriptObject &one = *actors[1], &two = *actors[2], &still = *actors[3], &gone = *actors[4];
        flag(still, u"bStatic") = true;
        flag(gone, u"bDeleteMe") = true;
        state.levels.push_back({ .actors = { actors[0], &one, nullptr, &still, &gone }, .first_dynamic = 1 });
        state.levels.push_back({ .actors = { &two } });

        call(*actors[0], u"Everyone");
        Expect(list(one, u"Timers").count == 1 && list(two, u"Timers").count == 1 && list(still, u"Timers").count == 0 && list(gone, u"Timers").count == 0, "a loop over the actors that may move, in all levels");
        Expect(call(one, u"Runs") && !call(still, u"Runs"), "timers run");
        Expect(owner(one) == actors[0] && owner(two) == actors[0] && list(*actors[0], u"Children").count == 2 && whole(*actors[0], u"Gained") == 1 && flag(one, u"bNetDirty"), "an owner knows its actors");
        call(*actors[0], u"Everyone");
        Expect(list(one, u"Timers").count == 1 && list(*actors[0], u"Children").count == 2, "a second time changes nothing");
        call(one, u"Stop");
        Expect(!call(one, u"Runs") && call(two, u"Runs"), "a timer stops");
        call(one, u"Leave");
        Expect(!owner(one) && list(*actors[0], u"Children").count == 1 && whole(*actors[0], u"Lost") == 1, "an actor leaves its owner");

        // Two owns One, so Two cannot belong to One.
        const auto touch = [&](ScriptObject& o, std::vector<ScriptObject*> others) {
            ScriptArray& a = list(o, u"Touching");
            const ObjectVariable& variable = *o.type->by_name.at(name(u"Touching"));
            InsertInArray(*variable.element, a, a.count, int32_t(others.size()));
            for (size_t i = 0; i < others.size(); i++)
                reinterpret_cast<ScriptObject**>(a.data)[i] = others[i];
        };
        touch(two, { &gone, nullptr, &one });
        touch(one, { &two });
        call(two, u"Near");
        call(one, u"Near");
        Expect(owner(one) == &two && owner(two) == actors[0] && !owner(gone), "touching actors; no two own each other");

        ScriptObject &wagon = *world.Create(program.Find(u"Engine.Actor"), u"Wagon"), &rider = *world.Create(program.Find(u"Engine.Actor"), u"Rider");
        flag(wagon, u"bMovable") = flag(rider, u"bMovable") = true;
        const auto place = [&](ScriptObject& o, const char16_t* n) -> Vector& { return value(o, n, static_cast<Vector*>(nullptr)); };
        const auto turn = [&](ScriptObject& o, const char16_t* n) -> Rotator& { return value(o, n, static_cast<Rotator*>(nullptr)); };
        place(wagon, u"Location") = { 10.0f, 20.0f, 30.0f };
        place(rider, u"Location") = { 11.0f, 22.0f, 33.0f };
        turn(wagon, u"Rotation") = { 0, 16384, 0 };
        turn(rider, u"Rotation") = { 0, 24576, 0 };
        call(rider, u"Ride", &wagon);
        Expect(list(wagon, u"Attached").count == 1 && place(rider, u"RelativeLocation") == Vector{ 1.0f, 2.0f, 3.0f } && turn(rider, u"RelativeRotation") == Rotator{ 0, 8192, 0 }, "an actor on another, and its place there");
        call(wagon, u"Ride", &rider);
        Expect(list(rider, u"Attached").count == 0, "two do not stand on each other");
        call(rider, u"Fall");
        Expect(list(wagon, u"Attached").count == 0 && value(rider, u"Physics", static_cast<uint8_t*>(nullptr)) == 2, "one that falls leaves what it stood on");
        flag(wagon, u"bCollideActors") = true;
        touch(wagon, { &rider, &one });
        touch(rider, { &wagon });
        call(wagon, u"Fade");
        Expect(!flag(wagon, u"bCollideActors") && list(wagon, u"Touching").count == 0 && list(rider, u"Touching").count == 0, "an actor without collision touches nothing");

        // A pillar of radius 50 and half height 100 at (1000, 0, 0), and lines past it.
        ScriptObject &pillar = *world.Create(program.Find(u"Engine.Actor"), u"Pillar"), &round = *world.Create(program.Find(u"Engine.CylinderComponent"), u"Round");
        for (const char16_t* n : { u"bCollideActors", u"bBlockActors" })
            flag(pillar, n) = true;
        for (const char16_t* n : { u"bAttached", u"CollideActors", u"BlockActors", u"BlockZeroExtent", u"BlockNonZeroExtent" })
            flag(round, n) = true;
        value(round, u"Owner", static_cast<ScriptObject**>(nullptr)) = &pillar;
        value(round, u"CollisionRadius", static_cast<float*>(nullptr)) = 50.0f;
        value(round, u"CollisionHeight", static_cast<float*>(nullptr)) = 100.0f;
        reinterpret_cast<float*>(&value(round, u"LocalToWorld", static_cast<Matrix*>(nullptr)))[12] = 1000.0f;
        const Box pillar_box{ { 1000.0f, 0.0f, 0.0f }, { 50.0f, 50.0f, 100.0f } };
        std::memcpy(&value(round, u"Bounds", static_cast<std::array<float, 7>*>(nullptr)), &pillar_box, sizeof(pillar_box));
        InsertInArray(*pillar.type->by_name.at(name(u"Components"))->element, list(pillar, u"Components"), 0, 1);
        reinterpret_cast<ScriptObject**>(list(pillar, u"Components").data)[0] = &round;
        value(pillar, u"CollisionComponent", static_cast<ScriptObject**>(nullptr)) = &round;
        Expect(state.tree.Add(round, pillar_box, true), "a component in the world");

        const uint32_t others = kTraceOthers;
        LineHit hit = WorldLine(machine, state, &one, {}, { 2000.0f, 0.0f, 0.0f }, {}, others);
        Expect(hit.actor == &pillar && hit.component == &round && hit.time > 0.473f && hit.time < 0.475f && hit.normal == Vector{ -1.0f, 0.0f, 0.0f }, "a line stops at a pillar");
        hit = WorldLine(machine, state, &one, { 1000.0f, 0.0f, 500.0f }, { 1000.0f, 0.0f, 0.0f }, {}, others);
        Expect(hit.actor == &pillar && hit.time > 0.798f && hit.time < 0.8f && hit.normal == Vector{ 0.0f, 0.0f, 1.0f }, "a line from above stops on top");
        Expect(!WorldLine(machine, state, &one, { 0.0f, 60.0f, 0.0f }, { 2000.0f, 60.0f, 0.0f }, {}, others).actor, "a line beside it goes on");
        hit = WorldLine(machine, state, &one, { 0.0f, 60.0f, 0.0f }, { 2000.0f, 60.0f, 0.0f }, { 20.0f, 20.0f, 20.0f }, others);
        Expect(hit.actor == &pillar && hit.normal.y > 0.8f, "a box beside it does not");
        Expect(!WorldLine(machine, state, &pillar, {}, { 2000.0f, 0.0f, 0.0f }, {}, others).actor, "nothing is in its own way");
        Expect(!WorldLine(machine, state, &one, {}, { 2000.0f, 0.0f, 0.0f }, {}, kTracePawns | kTraceMovers).actor, "a line that looks for other things");
        Expect(!WorldLine(machine, state, &one, {}, { 2000.0f, 0.0f, 0.0f }, {}, others | kTraceBlocking).actor, "a source that nothing stops");
        flag(one, u"bBlockActors") = true;
        Expect(WorldLine(machine, state, &one, {}, { 2000.0f, 0.0f, 0.0f }, {}, others | kTraceBlocking).actor == &pillar, "a source that it stops");
        Expect(ComponentOverlaps(machine, state, round, { 1060.0f, 0.0f, 90.0f }, { 20.0f, 20.0f, 20.0f }, 0) && !ComponentOverlaps(machine, state, round, { 1060.0f, 60.0f, 90.0f }, { 20.0f, 20.0f, 20.0f }, 0),
               "a box at the side, and one past the round corner");
        const Vector size = ActorExtent(machine, pillar);
        float radius = 0, height = 0;
        BoundingCylinder(machine, pillar, radius, height);
        Expect(size == Vector{ 50.0f, 50.0f, 100.0f } && height == 100.0f && radius > 70.7f && radius < 70.8f, "how large it is");
        flag(pillar, u"bCollideActors") = false;
        Expect(!WorldLine(machine, state, &one, {}, { 2000.0f, 0.0f, 0.0f }, {}, others).actor, "an actor without collision");

        // The same cylinder on a cart that turns: into the world, along with it, and out.
        ScriptObject& cart = *world.Create(program.Find(u"Engine.Actor"), u"Cart");
        const auto number = [&](ScriptObject& o, const char16_t* n) -> float& { return value(o, n, static_cast<float*>(nullptr)); };
        DetachComponent(machine, state, round);
        Expect(!state.tree.Has(round) && !flag(round, u"bAttached") && !owner(round), "a component out of the world");
        flag(cart, u"bCollideActors") = true;
        number(cart, u"DrawScale") = number(round, u"Scale") = 1.0f;
        place(cart, u"DrawScale3D") = place(round, u"Scale3D") = { 1.0f, 1.0f, 1.0f };
        place(cart, u"Location") = { 100.0f, 200.0f, 300.0f };
        turn(cart, u"Rotation") = { 0, 16384, 0 };
        place(round, u"Translation") = { 10.0f, 0.0f, 0.0f };
        state.playing = true;
        AttachComponent(machine, state, round, &cart, ActorToWorld(machine, cart));
        const auto centre = [&] { return value(round, u"Bounds", static_cast<MeshBounds*>(nullptr)).box.centre; };
        const auto near = [](const Vector& a, const Vector& b) { return std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.z - b.z) < 0.01f; };
        Expect(state.tree.Has(round) && owner(round) == &cart && list(cart, u"AllComponents").count == 1 && flag(round, u"bWasSNFiltered") && near(centre(), { 100.0f, 210.0f, 300.0f }) &&
                   std::abs(number(round, u"LocalToWorldDeterminant") - 1.0f) < 0.001f,
               "a component in the world, where its actor is");
        InsertInArray(*cart.type->by_name.at(name(u"Components"))->element, list(cart, u"Components"), 0, 1);
        reinterpret_cast<ScriptObject**>(list(cart, u"Components").data)[0] = &round;
        place(cart, u"Location").x = 500.0f;
        MarkActor(machine, state, cart, Change::Place);
        Expect(flag(round, u"bNeedsUpdateTransform") && near(centre(), { 100.0f, 210.0f, 300.0f }), "it follows with the next tick");
        UpdateActorComponents(machine, state, cart);
        Expect(!flag(round, u"bNeedsUpdateTransform") && near(centre(), { 500.0f, 210.0f, 300.0f }), "and has followed");
        flag(cart, u"bTickIsDisabled") = true;
        place(cart, u"Location").x = 600.0f;
        MarkActor(machine, state, cart, Change::Everything);
        Expect(!flag(round, u"bNeedsReattach") && near(centre(), { 600.0f, 210.0f, 300.0f }), "without ticks it follows at once");
        place(cart, u"Location").x = 1.0e6f;
        MarkActor(machine, state, cart, Change::Place);
        Expect(!state.tree.Has(round) && flag(cart, u"bComponentOutsideWorld") && flag(round, u"bAttached"), "past the end of the world nobody runs into it");
        round.pending_kill = true;
        AttachComponent(machine, state, round, &cart, ActorToWorld(machine, cart));
        Expect(!flag(round, u"bAttached") && list(cart, u"AllComponents").count == 0, "one that is about to go does not enter");

        // A sound at an actor: when it leaves for good, it is as if it had never been played.
        ScriptObject &speaker = *world.Create(program.Find(u"Engine.Actor"), u"Speaker"), &sound = *world.Create(program.Find(u"Engine.AudioComponent"), u"Sound");
        place(speaker, u"DrawScale3D") = { 1.0f, 1.0f, 1.0f }, number(speaker, u"DrawScale") = 1.0f;
        place(speaker, u"Location") = { 7.0f, 8.0f, 9.0f };
        const auto enters = [&] { AttachComponent(machine, state, sound, &speaker, ActorToWorld(machine, speaker)), number(sound, u"PlaybackTime") = 5.0f; };
        flag(sound, u"bStopWhenOwnerDestroyed") = true;
        enters();
        Expect(flag(sound, u"bAttached") && place(sound, u"ComponentLocation") == Vector{ 7.0f, 8.0f, 9.0f }, "a sound where its actor is");
        DetachComponent(machine, state, sound, true);
        Expect(!flag(sound, u"bAttached") && number(sound, u"PlaybackTime") == 5.0f, "one that comes back at once goes on");
        enters(), DetachComponent(machine, state, sound);
        Expect(number(sound, u"PlaybackTime") == 0.0f && number(sound, u"FadeOutStopTime") == -1.0f && number(sound, u"CurrentInteriorLPF") == 1.0f, "one that leaves starts again");
        flag(sound, u"bStopWhenOwnerDestroyed") = false;
        enters(), DetachComponent(machine, state, sound);
        Expect(number(sound, u"PlaybackTime") == 5.0f, "one that may outlast its actor does not");
        const auto unwritten = [](const std::function<void()>& f) {
            try
            {
                f();
            }
            catch (const NotWritten&)
            {
                return true;
            }
            return false;
        };
        flag(sound, u"bWasPlaying") = flag(sound, u"bStopWhenOwnerDestroyed") = true;
        enters();
        Expect(unwritten([&] { DetachComponent(machine, state, sound); }), "halting one that plays is not written, and says so");
        flag(sound, u"bAutoPlay") = true, flag(sound, u"bAttached") = false;
        Expect(unwritten(enters), "nor one that plays when it enters");

        // An actor that is made, put somewhere, turned and removed.
        const auto act = [&]<typename A, typename R>(ScriptObject& o, const char16_t* n, const A& argument, R result) {
            alignas(16) std::byte block[256]{};
            std::memcpy(block, &argument, sizeof(argument));
            const ScriptFunction* f = machine.FindFunction(o, name(n));
            if (!f)
                throw ScriptError("the test's function is not there");
            machine.Call(o, *f, block, reinterpret_cast<std::byte*>(&result));
            return result;
        };
        ScriptObject& info = *actors[0];
        ScriptObject* const none = nullptr;
        state.levels[0].object = state.current = world.Create(program.Find(u"Engine.Actor"), u"Level");
        flag(info, u"bBegunPlay") = true;
        number(info, u"TimeSeconds") = 12.5f;
        value(info, u"PhysicsVolume", static_cast<ScriptObject**>(nullptr)) = &info;
        value(info, u"Outer", static_cast<ScriptObject**>(nullptr)) = state.current;
        place(info, u"Location") = { 1.0f, 2.0f, 3.0f };
        const DefinitionId actor_class = program.Find(u"Engine.Actor");
        ScriptObject* what = world.Refer(actor_class.package, actor_class.object);
        const size_t before = state.levels[0].actors.size();
        const int32_t had = list(info, u"Children").count;
        ScriptObject* made = act(info, u"Make", what, none);
        Expect(made && made->type->id == actor_class && state.levels[0].actors.size() == before + 1 && state.levels[0].actors.back() == made && state.levels[0].with_tick.back() == made, "a new actor is in its owner's level");
        if (!made)
            throw ScriptError("no actor was made");
        Expect(owner(*made) == &info && list(info, u"Children").count == had + 1 && place(*made, u"Location") == Vector{ 1.0f, 2.0f, 3.0f } && number(*made, u"CreationTime") == 12.5f &&
                   value(*made, u"PhysicsVolume", static_cast<ScriptObject**>(nullptr)) == &info && value(*made, u"WorldInfo", static_cast<ScriptObject**>(nullptr)) == &info && made->state,
               "it knows its world, its owner and when it was made");
        Expect(!act(info, u"Make", none, none), "nothing is made of no class");
        flag(*machine.DefaultObject(what), u"bNoDelete") = true;
        Expect(!act(info, u"Make", what, none) && state.levels[0].actors.size() == before + 1, "what is there from the start cannot be made later");
        flag(*machine.DefaultObject(what), u"bNoDelete") = false;

        Expect(!act(*made, u"PutAt", Vector{ 5.0f, 6.0f, 7.0f }, false) && place(*made, u"Location").x == 1.0f, "one that never moves stays");
        flag(*made, u"bMovable") = flag(rider, u"bMovable") = true;
        call(rider, u"Ride", made);
        const Vector rode = place(rider, u"Location");
        Expect(act(*made, u"PutAt", Vector{ 11.0f, 2.0f, 3.0f }, false) && place(*made, u"Location").x == 11.0f && near(place(rider, u"Location"), { rode.x + 10.0f, rode.y, rode.z }) && flag(*made, u"bJustTeleported"),
               "an actor is put somewhere, and what stands on it comes along");
        const auto refused = [&](const std::function<void()>& f) {
            try
            {
                f();
            }
            catch (const NotWritten&)
            {
                return true;
            }
            return false;
        };
        Expect(refused([&] { act(*made, u"TurnTo", Rotator{ 0, 100, 0 }, false); }), "turning one that carries others is not written, and says so");
        call(rider, u"Ride", nullptr);
        Expect(act(*made, u"TurnTo", Rotator{ 0, 200, 0 }, false) && turn(*made, u"Rotation") == Rotator{ 0, 200, 0 }, "an actor turns");

        value(*made, u"Outer", static_cast<ScriptObject**>(nullptr)) = state.current;
        flag(*made, u"bTickIsDisabled") = false;
        const size_t moving = state.levels[0].with_tick.size();
        act(*made, u"Freeze", true, none);
        Expect(flag(*made, u"bTickIsDisabled") && state.levels[0].without_tick.size() == 1 && state.levels[0].with_tick.size() == moving, "time stops for an actor");
        act(*made, u"Freeze", false, none);
        Expect(!flag(*made, u"bTickIsDisabled") && state.levels[0].without_tick.empty() && state.levels[0].with_tick.size() == moving, "and goes on");
        flag(*made, u"bTickIsDisabled") = true;
        std::erase(state.levels[0].with_tick, made);
        act(*made, u"Freeze", false, none);
        Expect(state.levels[0].with_tick.size() == moving && state.levels[0].with_tick.back() == made && flag(*made, u"bTicked"), "also for one that the next tick had already left out");
        value(*made, u"Outer", static_cast<ScriptObject**>(nullptr)) = &info;
        Expect(refused([&] { act(*made, u"Freeze", true, none); }), "but not without a level");
        value(*made, u"Outer", static_cast<ScriptObject**>(nullptr)) = state.current;

        Expect(world.Find(u"WAGON") == &wagon && world.Find(u"engine.default__actor") == machine.DefaultObject(what) && !world.Find(u"Engine.Nothing") && !program.IsShared(u"Engine.Actor"), "objects are found by their paths, in any letters");
        world.is_there = [&](const ScriptObject& o) { return &o != &wagon; };
        Expect(!world.Find(u"Wagon"), "but only those in memory");
        world.is_there = nullptr;

        call(rider, u"Ride", made);
        value(*made, u"Role", static_cast<uint8_t*>(nullptr)) = 1;
        Expect(!act(*made, u"Go", none, false) && !flag(*made, u"bDeleteMe"), "only who has the say removes an actor");
        value(*made, u"Role", static_cast<uint8_t*>(nullptr)) = 3;
        Expect(act(*made, u"Go", none, false) && flag(*made, u"bDeleteMe") && !state.levels[0].actors.back() && !state.levels[0].with_tick.back() && list(info, u"Children").count == had &&
                   list(*made, u"Attached").count == 0 && !value(rider, u"Base", static_cast<ScriptObject**>(nullptr)),
               "an actor goes, and leaves its owner, its level and what stood on it");
        Expect(act(*made, u"Go", none, false), "a second time changes nothing");

        // Time passes for an actor.
        ScriptObject& clock = *act(info, u"Make", what, none);
        const auto passes = [&](float seconds) { return TickActor(machine, state, clock, seconds); };
        state.ticked = !flag(clock, u"bTicked");
        value(clock, u"Role", static_cast<uint8_t*>(nullptr)) = 3;
        machine.GotoState(clock, name(u"Waiting"), false, false);
        machine.GotoLabel(clock, name(u"Begin"));
        value(clock, u"Gained", static_cast<int32_t*>(nullptr)) = value(clock, u"Lost", static_cast<int32_t*>(nullptr)) = 0;
        Expect(passes(0.25f) && flag(clock, u"bTicked") == state.ticked && number(clock, u"Ticks") == 0.25f && clock.state->latent_action != 0 && whole(clock, u"Gained") == 0, "an actor's tick, and its code falls asleep");
        passes(0.25f);
        Expect(clock.state->latent_action != 0 && whole(clock, u"Gained") == 0, "it sleeps on");
        passes(0.25f);
        Expect(clock.state->latent_action == 0 && clock.state->next == StateFrame::kNoCode && whole(clock, u"Gained") == 5, "it wakes up, and its code ends");

        // Other things its code can wait for
        const auto waits_for = [&](uint16_t what) { machine.GotoLabel(clock, name(u"Begin")), clock.state->latent_action = what, clock.state->continued = false; };
        const auto goes_on = [&] { return passes(0.25f), clock.state->latent_action != 0; };
        {
            constexpr uint16_t kAnimation = 385, kLanding = 528;
            ScriptObject& other = *act(info, u"Make", what, none);
            ScriptObject*& animation = value(clock, u"LatentSeqNode", static_cast<ScriptObject**>(nullptr)) = &other;
            flag(other, u"bPlaying") = flag(other, u"bRelevant") = true, waits_for(kAnimation);
            const bool plays = goes_on() && animation == &other;
            flag(other, u"bPlaying") = false;
            passes(0.25f);
            Expect(plays && !animation && clock.state->latent_action != kAnimation, "code waits for an animation to end");
            value(clock, u"Pawn", static_cast<ScriptObject**>(nullptr)) = &other, value(other, u"Physics", static_cast<uint8_t*>(nullptr)) = 2;
            waits_for(kLanding), value(clock, u"LatentFloat", static_cast<float*>(nullptr)) = 0.4f, value(clock, u"Lost", static_cast<int32_t*>(nullptr)) = 0;
            const bool falls = goes_on() && whole(clock, u"Lost") == 0, fell_long = goes_on() && whole(clock, u"Lost") == 1;
            value(other, u"Physics", static_cast<uint8_t*>(nullptr)) = 1;
            passes(0.25f);
            Expect(falls && fell_long && clock.state->latent_action != kLanding, "or for somebody to land, and hears if that takes long");
            waits_for(999);
            Expect(refused([&] { passes(0.25f); }), "but not for what is not written");
            clock.state->latent_action = 0, clock.state->next = StateFrame::kNoCode, value(clock, u"Pawn", static_cast<ScriptObject**>(nullptr)) = nullptr, value(clock, u"Lost", static_cast<int32_t*>(nullptr)) = 0;
            act(other, u"Go", none, false);
        }

        const auto set_alarm = [&](float rate, bool again, ScriptObject* whose = nullptr, const char16_t* what_then = u"Alarm") {
            ScriptObject& of = whose ? *whose : clock;
            struct
            {
                float rate;
                bool again;
            } given{ rate, again };
            const ScriptFunction* f = machine.FindFunction(of, name(u"SetTimer"));
            alignas(16) std::byte block[256]{};
            *reinterpret_cast<float*>(block + f->parameters[0]->offset) = given.rate;
            *reinterpret_cast<bool*>(block + f->parameters[1]->offset) = given.again;
            *reinterpret_cast<ScriptName*>(block + f->parameters[2]->offset) = name(what_then);
            machine.Call(of, *f, block, nullptr, 8);
        };
        const auto rang = [&] { return std::exchange(value(clock, u"Lost", static_cast<int32_t*>(nullptr)), 0) == 1; };
        set_alarm(0.5f, false);
        passes(0.25f);
        const bool early = rang();
        passes(0.5f);
        Expect(!early && rang() && list(clock, u"Timers").count == 0, "a timer runs once");
        set_alarm(0.5f, true);
        passes(1.25f);
        const bool first_time = rang();
        passes(0.375f);
        Expect(first_time && rang() && list(clock, u"Timers").count == 1, "or again and again, and keeps what is left over");

        flag(clock, u"bComponentOutsideWorld") = flag(clock, u"bCollideActors") = true;
        call(clock, u"Stop");
        passes(0.125f);
        Expect(rang() && !flag(clock, u"bComponentOutsideWorld") && !flag(clock, u"bCollideActors"), "one outside of the world is told, and stops there");
        value(clock, u"Physics", static_cast<uint8_t*>(nullptr)) = 7;
        place(clock, u"Velocity") = { 1.0f, 2.0f, 3.0f };
        flag(clock, u"bIsMoving") = true;
        passes(0.125f);
        Expect(place(clock, u"Velocity") == Vector{} && !flag(clock, u"bIsMoving"), "one that a film moves stands still without the film");
        value(clock, u"Physics", static_cast<uint8_t*>(nullptr)) = 2;
        Expect(refused([&] { passes(0.125f); }), "falling is not written, and says so");
        value(clock, u"Physics", static_cast<uint8_t*>(nullptr)) = 0;
        value(clock, u"LifeSpan", static_cast<float*>(nullptr)) = 0.25f;
        passes(0.125f);
        const bool lives = !flag(clock, u"bDeleteMe");
        passes(0.125f);
        Expect(lives && flag(clock, u"bDeleteMe"), "an actor's time is up");

        // A frame: who has a turn, when, and how long it is.
        int sounds = 0;
        const auto slider = [&](ScriptObject& of, uint8_t group) -> ScriptObject& {
            ScriptObject& s = *world.Create(program.Find(u"SHGame.SHAudioComponent"), u"Sound" + std::u16string(1, char16_t(u'A' + sounds++)));
            Field<uint8_t>(machine, s, u"TickGroup") = group, Field<bool>(machine, s, u"bAttached") = true;
            Field<float>(machine, s, u"m_SrcPitchValue") = 1.0f, Field<float>(machine, s, u"m_DstPitchValue") = 3.0f, Field<float>(machine, s, u"m_SrcPitchTime") = 1.0f, Field<float>(machine, s, u"m_DstPitchTime") = 2.0f;
            ScriptArray& all = list(of, u"AllComponents");
            const int32_t count = all.count;
            ResizeArray(*of.type->by_name.at(name(u"AllComponents"))->element, all, count + 1);
            reinterpret_cast<ScriptObject**>(all.data)[count] = &s;
            return s;
        };
        const auto pitch = [&](ScriptObject& s) { return std::exchange(Field<float>(machine, s, u"PitchMultiplier"), 0.0f); };
        const auto fresh = [&](uint8_t group, float own) -> ScriptObject& {
            ScriptObject& a = *act(info, u"Make", what, none);
            value(a, u"Role", static_cast<uint8_t*>(nullptr)) = 3, value(a, u"TickGroup", static_cast<uint8_t*>(nullptr)) = group, value(a, u"CustomTimeDilation", static_cast<float*>(nullptr)) = own;
            value(a, u"Ticks", static_cast<float*>(nullptr)) = 0.0f, flag(a, u"bTicked") = !state.ticked;
            machine.GotoState(a, name(u"Waiting"), false, false); // only an actor in a state hears of the time
            return a;
        };
        const auto took = [&](ScriptObject& a) { return std::exchange(value(a, u"Ticks", static_cast<float*>(nullptr)), 0.0f); };
        const auto group_turn = [&](TickTurn which) { TickGroup(machine, state, which, 0.5f); };
        ScriptObject &soon = fresh(0, 2.0f), &late = fresh(2, 1.0f), &removed = fresh(0, 1.0f);
        ScriptObject &here = slider(soon, 0), &after = slider(soon, 3), &out = slider(soon, 0), &with_late = slider(late, 1), &with_gone = slider(removed, 0);
        Field<bool>(machine, out, u"bAttached") = false, flag(removed, u"bDeleteMe") = true;
        state.levels[0].with_tick = { &soon, nullptr, &late, &removed };
        state.later[1].actors = { &removed }, state.later[2].components = { &out };
        BeginFrame(state);
        Expect(state.ticking && state.later[1].actors.empty() && state.later[2].components.empty(), "a frame begins, and nobody waits");
        group_turn(TickTurn::Before);
        Expect(took(soon) == 1.0f && flag(soon, u"bTicked") == state.ticked && pitch(here) == 1.0f && pitch(out) == 0.0f, "an actor in its own time, and its components that are in the world");
        Expect(took(late) == 0.0f && state.later[1].actors == std::vector{ &late } && state.later[2].components == std::vector{ &after } && pitch(after) == 0.0f, "others wait for their group");
        Expect(took(removed) == 0.0f && pitch(with_gone) == 0.0f, "one that is gone has no turn");
        group_turn(TickTurn::During);
        Expect(took(late) == 0.0f && pitch(with_late) == 0.0f, "not yet");
        group_turn(TickTurn::AfterBodies);
        Expect(took(late) == 0.5f && pitch(with_late) == 1.0f && pitch(after) == 0.0f, "a component whose group is over has its turn with its actor");
        group_turn(TickTurn::AfterUpdate);
        Expect(pitch(after) == 1.0f && took(soon) == 0.0f, "and one of a later group in that group, without its actor");
        flag(soon, u"bTickIsDisabled") = true;
        state.levels[0].without_tick = { &late };
        EndFrame(state);
        Expect(!state.ticking && flag(soon, u"bTicked") != state.ticked && state.levels[0].without_tick.empty() && state.levels[0].with_tick == std::vector<ScriptObject*>{ &soon, nullptr, &removed }, "it ends, and those without time leave");
        flag(soon, u"bTickIsDisabled") = false;

        // Those that are made meanwhile
        BeginFrame(state);
        state.made_meanwhile.clear(), state.tick_group = 0;
        ScriptObject& born = fresh(0, 2.0f);
        Expect(state.made_meanwhile == std::vector{ &born }, "who is made during a frame is noted down");
        ScriptObject& of_born = slider(born, 3);
        TickNewActors(machine, state, 0.5f);
        Expect(took(born) == 1.0f && pitch(of_born) == 1.0f && state.made_meanwhile.empty() && state.later[2].components.empty(), "and has its first turn after the others, with all its components");
        state.tick_group = 1;
        ScriptObject &waits = fresh(0, 1.0f), &twice = fresh(3, 1.0f), &had_it = fresh(0, 1.0f);
        flag(had_it, u"bTicked") = state.ticked;
        TickNewActors(machine, state, 0.5f);
        Expect(took(waits) == 0.0f && state.later[1].actors == std::vector{ &waits, &twice } && state.later[2].actors == std::vector{ &twice }, "while the bodies move it waits until they are done");
        EndFrame(state);
        ScriptObject& between = fresh(0, 1.0f);
        Expect(state.made_meanwhile.empty() && took(between) == 0.0f, "between frames nobody is noted down");
        ScriptObject& mother = fresh(0, 1.0f);
        set_alarm(0.25f, false, &mother, u"Breed");
        state.levels[0].with_tick = { &mother };
        BeginFrame(state);
        const size_t there = state.levels[0].actors.size();
        group_turn(TickTurn::Before);
        ScriptObject* const child = state.levels[0].actors.back();
        Expect(state.levels[0].actors.size() == there + 1 && child && flag(*child, u"bTicked") == state.ticked && state.made_meanwhile.empty(), "an actor that another makes in its turn has one in the same group");
        EndFrame(state);
        flag(info, u"bPlayersOnly") = true;
        Expect(refused([&] { group_turn(TickTurn::Before); }), "a world in which only the players move is not written, and says so");
        flag(info, u"bPlayersOnly") = false;

        // What the sounds do
        const auto slides = [&](float now, float until) {
            Field<float>(machine, here, u"PlaybackTime") = now, Field<float>(machine, here, u"m_DstPitchTime") = until;
            TickComponent(machine, state, here, 0.5f);
            return pitch(here);
        };
        Expect(slides(1.25f, 2.0f) == 1.5f && slides(0.5f, 2.0f) == 1.0f && slides(5.0f, 2.0f) == 3.0f && slides(1.5f, -1.0f) == 0.0f, "a pitch slides, between its two ends, or not at all");
        ScriptObject &graded = *world.Create(program.Find(u"SHGame.SHGradedAudioComponent"), u"Graded"), &heard = *world.Create(program.Find(u"SHGame.Thing"), u"Heard");
        const Members grade = Inside(machine, graded, u"ActualGrade");
        grade.Get<ScriptObject*>(u"Sound") = &heard, grade.Get<float>(u"FinalBlendVolume") = 1.0f, grade.Get<float>(u"RemainingBlendTime") = 1.0f;
        TickComponent(machine, state, graded, 0.25f);
        const float quiet = Field<float>(machine, heard, u"VolumeMultiplier");
        Expect(quiet == 0.25f && grade.Get<float>(u"RemainingBlendTime") == 0.75f, "a loudness on its way");
        TickComponent(machine, state, graded, 2.0f);
        Expect(Field<float>(machine, heard, u"VolumeMultiplier") == 1.0f && grade.Get<float>(u"RemainingBlendTime") == 0.0f, "and there");
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
