#pragma once
// For tests without game data: classes shaped like those that the C++ code of minds works with (mind_world.inl), and a made-up person with a mind.
// Nothing in here has a value of the game's; each test sets what it needs.

#include "components.h"
#include "engine.h"
#include "fields.h"
#include "sequences.h"
#include "test_words.h"
#include "thinking.h"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <initializer_list>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace MindTest
{
    using namespace Native;

    // Functions of scripts that the C++ code asks. Tests say what they answer (ScriptMachine::Register).
    struct ScriptTask
    {
        const char *of, *name, *gives;
        bool answers = true; // or they change what the caller gave
        bool native = true;  // or they are scripts that do nothing
    };
    inline std::vector<ScriptTask> more_tasks; // of one test, which gives them before it makes its world
    inline std::vector<const char*> more_structures; // the same for structures of Engine that only its tasks need: "struct Name | real: X"
    // Each one makes the script `EachName`, which calls Object.Seen with what it finds in `foreach Name(...)`, and `FirstName`, which leaves the loop after one.
    // The first parameter is a class, the second gets what is found.
    inline std::vector<ScriptTask> loops;
    inline constexpr ScriptTask kTasks[] = {
        { "Controller", "IsLookInputIgnored", "flag: Result" },
        { "Controller", "IsMoveInputIgnored", "flag: Result" },
        { "Controller", "GetPlayerViewPoint", "Vector!: Place Rotator!: Turn", false },
        { "RichPresenceManager", "UpdateRichPresence", "whole: Number", false },
        { "SHMenuFluidSurfaceActor", "Init", "", false },
        { "SHMenuFluidSurfaceActor", "SetRaindropDelay", "real: Delay", false },
        { "SHMenuFluidSurfaceActor", "ActivateWaveSimulation", "", false },
        { "SequenceOp", "Activated", "", false, false },
        { "SequenceOp", "Deactivated", "", false, false },
        { "SHPoliceCarBase", "AttachSocketDataInstances", "", false },
        { "SHPoliceCarBase", "InternalInterpolationStarted", "one: Film Group", false },
        { "SHPoliceCarBase", "InternalInterpolationFinished", "one: Film", false },
        { "PhysicsVolume", "ActorEnteredVolume", "one: Who", false, false },
        { "PhysicsVolume", "ActorLeavingVolume", "one: Who", false, false },
        { "Actor", "PhysicsVolumeChange", "one: New", false, false },
        { "PhysicsVolume", "PawnEnteredVolume", "one: Who", false, false },
        { "PhysicsVolume", "PawnLeavingVolume", "one: Who", false, false },
        { "Controller", "NotifyPhysicsVolumeChange", "one: New", false, false },
        { "Pawn", "HeadVolumeChange", "one: New", false, false },
        { "PhysicsVolume", "PhysicsChangedFor", "one: Who", false, false },
        { "OnlineSubsystem", "PostInit", "flag: Result" },
        { "OnlineSubsystem", "SetPlayerInterface", "one: Part flag: Result" },
        { "OnlineSubsystem", "SetPlayerInterfaceEx", "one: Part flag: Result" },
        { "OnlineSubsystem", "SetSystemInterface", "one: Part flag: Result" },
        { "OnlineSubsystem", "SetGameInterface", "one: Part flag: Result" },
        { "OnlineSubsystem", "SetContentInterface", "one: Part flag: Result" },
        { "OnlineSubsystem", "SetStatsInterface", "one: Part flag: Result" },
        { "OnlineSubsystem", "SetVoiceInterface", "one: Part flag: Result" },
        { "OnlineSubsystem", "SetTitleFileInterface", "one: Part flag: Result" },
        { "OnlineSubsystem", "SetPartyChatInterface", "one: Part flag: Result" },
        { "GameViewportClient", "Init", "text: Wrong flag: Result" },
        { "GameViewportClient", "GetNumCustomInteractions", "whole: Result" },
        { "GameViewportClient", "GetCustomInteractionClass", "one: Result" },
        { "GameViewportClient", "SetCustomInteractionObject", "one: Layer" },
        { "OurGFxGameViewportClient", "CreateGuiManager", "one: Player" },
        { "OurGameViewportClient", "CreatePostProcessManager", "one: Player" },
        { "GameViewportClient", "HearsKey", "whole: Pad name: Key byte: Event real: Amount flag: IsGamepad flag: Result" },
        { "GameViewportClient", "HearsStick", "whole: Pad name: Key real: Amount real: Seconds flag: IsGamepad flag: Result" },
        { "OurInputGFxInteraction", "AssignControllerToPlayer", "one: Player whole: Pad", false, false },
        { "Interaction", "Init", "" },
        { "GFxInteraction", "NotifyPlayerAdded", "" },
        { "DataStoreClient", "CreateDataStore", "one: Kind one: Result" },
        { "UIDataStore", "Registered", "one: Player", false, false },
        { "Actor", "GetActorFaceFXAsset", "one: Result", true, false },
        { "Actor", "PlayActorFaceFXAnim", "one: Set text: Group Line one: Cue flag: Result", true, false },
        { "Actor", "StopActorFaceFXAnim", "", false, false },
        { "Actor", "SetMorphWeight", "name: Which real: Weight", false, false },
        { "Actor", "SetSkelControlScale", "name: Which real: Weight", false, false },
        { "Actor", "ForceNetRelevant", "", false, false },
        { "Actor", "PostInitAnimTree", "one: Mesh", false, false },
        { "Actor", "AnimTreeUpdated", "one: Mesh", false, false },
        { "Controller", "SeePlayer", "one: Seen", false, false },
        { "Controller", "SeeMonster", "one: Seen", false, false },
        { "Controller", "EnemyNotVisible", "", false, false },
        { "PlayerSkeletalMeshActor", "InternalInterpolationStarted", "one: Action Group", false },
        { "PlayerSkeletalMeshActor", "InternalInterpolationFinished", "one: Action", false },
        { "PlayerSkeletalMeshActor", "InternalGetActorFaceFXAsset", "one: Result" },
        { "PlayerSkeletalMeshActor", "InternalSetAnimPosition", "one: Now Before real: Time", false },
        { "SHDecalManager", "SpawnManagedDecal", "DecalDesc!: Desc", false },
        { "Controller", "HearNoise", "real: Loudness one: Maker name: Kind", false, false },
        { "PlayerController", "ClientPlayForceFeedbackWaveform", "one: How By", false, false },
        { "PlayerController", "ClientStopForceFeedbackWaveform", "one: How", false, false },
        { "PlayerController", "ClientHearSound", "one: Cue Source Vector!: Place flag: Stops Muffled", false, false },
        { "SHPawn", "CallDied", "one: By Type Vector!: Place", false, false },
        { "SHPawn", "PreDoAction", "one: Action", false },
        { "SHPawn", "DoAction", "one: Action", false },
        { "SHPawn", "ActionHasEnded", "one: Action", false },
        { "SHPawn", "OnUIClosed", "one: What", false },
        { "SHPlayerPawn", "HandlePostProcessActions", "one: Action", false },
        { "SHPlayerPawn", "HandleMaterialRelatedActions", "one: Action", false },
        { "SHPawn", "PawnStateSet", "byte: Which one: What", false },
        { "SHPawn", "PawnStateClear", "byte: Which", false },
        { "SHPawn", "PlaySpeech", "text: Line flag: OfGroup one: Action", false },
        { "SHPawn", "PlaySpecificSpeech", "text: Line", false },
        { "SHPawn", "PlayGenericSpeech", "text: Line", false },
        { "SHPawn", "OnAudioFinished", "one: Sound", false },
        { "SHPawnScreamerBase", "ScreamEnd", "", false, false },
        { "SHPawnScreamerBase", "ScreamEmitterEnd", "", false, false },
        { "ActorAction", "IsDone", "flag: Result" },
        { "ActorAction", "IsNotDone", "flag: Result" },
        { "ActorAction", "IsInactive", "flag: Result" },
        { "ActorAction", "IsWaiting", "flag: Result" },
        { "ActorAction", "IsActive", "flag: Result" },
        { "ActorAction", "IsSuccess", "flag: Result" },
        { "ActorAction", "IsFailed", "flag: Result" },
        { "ActorAction", "Waiting", "", false },
        { "ActorAction", "Activate", "", false },
        { "ActorAction", "Success", "", false },
        { "ActorAction", "Fail", "", false },
    };

    // One package of mind_world.inl after the other
    class Shapes
    {
    public:
        static void AddTo(ScriptProgram& program)
        {
            static constexpr const char* kLines[] = {
#include "mind_world.inl"
            };
            for (size_t i = 0; i < std::size(kLines);)
            {
                const std::string name = std::string(kLines[i++]).substr(8);
                Shapes shapes(name);
                for (; i < std::size(kLines) && std::string_view(kLines[i]).substr(0, 8) != "package "; i++)
                {
                    shapes.Add(kLines[i]);
                    if (name == "Engine" && std::string_view(kLines[i]).starts_with("struct Box |"))
                        for (const char* const line : more_structures)
                            shapes.Add(line);
                }
                std::string error;
                auto package = Package::Parse(shapes.m_maker.Finish(), error);
                if (!package || !program.Add(std::u16string(name.begin(), name.end()), std::move(*package), error))
                    throw std::runtime_error(name + ": " + error);
            }
        }

    private:
        explicit Shapes(std::string name) : m_name(std::move(name))
        {
            m_types.anything = m_name == "Engine" ? (m_classes["Object"] = m_maker.Add("Class", "Object", 0)) : m_maker.Import("Engine", "Object");
        }
        int32_t Find(const std::string& path)
        {
            const size_t dot = path.find('.');
            const std::string package = path.substr(0, dot), name = path.substr(dot + 1);
            if (package == m_name)
                return m_classes.at(name);
            const auto [at, is_new] = m_others.try_emplace(path, 0);
            if (is_new)
                at->second = m_maker.Import(package, name);
            return at->second;
        }
        static const char* Kept(const std::string& s)
        {
            static std::deque<std::string> kept;
            return kept.emplace_back(s).c_str();
        }
        std::vector<TestPackage::Member> Members(std::istream& in)
        {
            static const std::map<std::string, const char*> kKinds{ { "real", "FloatProperty" }, { "whole", "IntProperty" }, { "flag", "BoolProperty" }, { "byte", "ByteProperty" }, { "name", "NameProperty" }, { "text", "StrProperty" }, { "one", "ObjectProperty" }, { "delegate", "DelegateProperty" } };
            std::vector<TestPackage::Member> all;
            std::string kind, word;
            while (in >> word)
            {
                if (word.back() == ':')
                {
                    kind = word.substr(0, word.size() - 1);
                    continue;
                }
                int32_t count = 1;
                if (const size_t at = word.find('['); at != std::string::npos)
                    count = std::stoi(word.substr(at + 1)), word.resize(at);
                std::string what = kind;
                const bool list = what.back() == '*';
                if (list)
                    what.pop_back();
                const char *const name = Kept(word), *type = "StructProperty";
                int32_t detail = 0;
                if (what.back() == '!')
                    what.pop_back(), detail = m_structures.at(what);
                else
                    type = kKinds.at(what), detail = what == "one" ? m_types.anything : 0;
                TestPackage::Member one = list ? m_types.List(name, type, detail) : TestPackage::Member{ name, type, 0, detail };
                one.count = count;
                all.push_back(one);
            }
            return all;
        }
        void Add(const char* line)
        {
            std::istringstream in(line);
            std::string what, name, parent, word;
            in >> what >> name;
            if (what == "struct")
            {
                in >> word;
                m_structures[name] = m_types.Structure(Kept(name), Members(in));
                return;
            }
            std::vector<int32_t> interfaces;
            while (in >> word && word != "|")
                word[0] == '+' ? interfaces.push_back(Find(word.substr(1))) : void(parent = word);
            std::vector<TestPackage::Member> members = Members(in);
            const int32_t object = m_name == "Engine" && name == "Object" ? m_types.anything : m_maker.Add("Class", name, 0);
            std::vector<std::pair<const char*, int32_t>> functions;
            const auto nothing = [](TestPackage::Code& c, const std::vector<TestPackage::Member>&) { c.Do(Op::Return).Do(Op::Nothing); };
            std::vector<ScriptTask> tasks(std::begin(kTasks), std::end(kTasks));
            tasks.insert(tasks.end(), more_tasks.begin(), more_tasks.end());
            for (const ScriptTask& loop : loops)
                tasks.push_back({ loop.of, loop.name, loop.gives, false });
            for (const ScriptTask& task : tasks)
                if (name == task.of)
                {
                    std::istringstream given(task.gives);
                    std::vector<TestPackage::Member> values = Members(given);
                    for (TestPackage::Member& v : values)
                        v.flags = TestPackage::kParameter | (std::string_view(v.name) == "Result" ? TestPackage::kResult : (task.native && !task.answers) || std::string_view(v.name) == "Wrong" ? TestPackage::kChanged : 0);
                    functions.push_back({ task.name, m_build.Add(object, task.name, 0, task.native ? TestPackage::kDefined | TestPackage::kNative : TestPackage::kDefined, values, task.native ? nullptr : +nothing).object });
                }
            for (const ScriptTask& loop : loops)
                for (const bool first : { false, true })
                    if (name == loop.of)
                    {
                        std::istringstream given(loop.gives);
                        std::vector<TestPackage::Member> values = Members(given);
                        for (TestPackage::Member& v : values)
                            v.flags = TestPackage::kParameter;
                        const auto write = [&](TestPackage::Code& c, const std::vector<TestPackage::Member>& v) {
                            c.Do(Op::Iterator).Do(Op::VirtualFunction), c.maker.PutName(c.bytes, loop.name);
                            for (const TestPackage::Member& one : v)
                                c.Variable(Op::LocalVariable, one.object);
                            c.Do(Op::EndOfParameters).bytes.U16(0);
                            const size_t end = c.bytes.data.size() - 2;
                            c.Do(Op::VirtualFunction), c.maker.PutName(c.bytes, "Seen"), c.Variable(Op::LocalVariable, v[1].object).Do(Op::EndOfParameters);
                            if (first)
                                c.Do(Op::IteratorPop).Do(Op::Return).Do(Op::Nothing);
                            c.Do(Op::IteratorNext), c.Land(end), c.Do(Op::IteratorPop).Do(Op::Return).Do(Op::Nothing);
                        };
                        const char* const called = Kept((first ? "First" : "Each") + std::string(loop.name));
                        functions.push_back({ called, m_build.Add(object, called, 0, TestPackage::kDefined, values, write).object });
                    }
            const auto made = m_build.AddClass(Kept(name), parent.empty() ? 0 : Find(parent), members, functions, 0, "None", object, interfaces);
            m_maker.PutName(m_maker.Data(made.defaults), "None");
            m_classes[name] = made.object;
        }

        std::string m_name;
        TestPackage::Maker m_maker;
        TestPackage::Builder m_build{ m_maker };
        TestPackage::Types m_types{ m_maker, m_build, 0 };
        std::map<std::string, int32_t> m_classes, m_others, m_structures;
    };

    inline ScriptProgram Program()
    {
        ScriptProgram program;
        Shapes::AddTo(program);
        return program;
    }

    // A level with a player who has a mind of ten services and a brain, all empty
    struct MindWorld
    {
        ScriptProgram program = Program();
        ObjectWorld world{ program };
        ScriptMachine machine{ program, world };
        EngineState state;
        int failures = 0, made = 0;

        void Expect(bool ok, const char* what)
        {
            std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
            failures += !ok;
        }
        template <typename T> bool Refused(const T& what, const char* why = "") // the C++ code says that something is not written, or not as it has to be
        {
            try
            {
                what();
            }
            catch (const std::exception& e)
            {
                if (std::string(e.what()).find(why) != std::string::npos)
                    return true;
                std::printf("      it says: %s\n", e.what());
            }
            return false;
        }

        ScriptObject& Make(const std::u16string& kind, const std::u16string& name = {})
        {
            const DefinitionId cls = program.Find(kind);
            if (!cls)
                throw std::runtime_error("no class " + std::string(kind.begin(), kind.end()));
            const std::string number = std::to_string(made++);
            ScriptObject& o = *world.Create(cls, name.empty() ? u"thing" + std::u16string(number.begin(), number.end()) : name);
            if (program.IsA(cls, program.Find(u"Engine.Actor")))
                state.levels.at(0).actors.push_back(&o);
            return o;
        }
        template <typename T> T& Of(ScriptObject& o, const char16_t* name) { return Field<T>(machine, o, name); }
        ScriptObject*& In(ScriptObject& o, const char16_t* name) { return Of<ScriptObject*>(o, name); }
        float& Real(ScriptObject& o, const char16_t* name) { return Of<float>(o, name); }
        int32_t& Whole(ScriptObject& o, const char16_t* name) { return Of<int32_t>(o, name); }
        uint8_t& Byte(ScriptObject& o, const char16_t* name) { return Of<uint8_t>(o, name); }
        bool& Yes(ScriptObject& o, const char16_t* name) { return Of<bool>(o, name); }
        Vector& Way(ScriptObject& o, const char16_t* name) { return Of<Vector>(o, name); }
        ScriptArray& List(ScriptObject& o, const char16_t* name) { return Of<ScriptArray>(o, name); }
        int32_t Count(ScriptObject& o, const char16_t* name) { return List(o, name).count; }
        ScriptObject* At(ScriptObject& o, const char16_t* name, int32_t i = 0) { return i < Count(o, name) ? Steps::At(List(o, name), i) : nullptr; }
        void Put(ScriptObject& o, const char16_t* name, std::initializer_list<ScriptObject*> all) { Put(o, name, std::vector<ScriptObject*>(all)); }
        void Put(ScriptObject& o, const char16_t* name, const std::vector<ScriptObject*>& all)
        {
            ResizeArray(ElementOf(machine, o, name), List(o, name), 0), ResizeArray(ElementOf(machine, o, name), List(o, name), int32_t(all.size()));
            std::copy(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(List(o, name).data));
        }
        Members More(ScriptObject& o, const char16_t* name) // one more structure in a list
        {
            ScriptArray& all = List(o, name);
            InsertInArray(ElementOf(machine, o, name), all, all.count, 1);
            return InList(machine, o, name, all, all.count - 1);
        }
        ScriptName Name(const char16_t* text) { return machine.NameFrom(text); }
        ScriptObject* Class(const char16_t* kind)
        {
            const DefinitionId cls = program.Find(kind);
            return world.Refer(cls.package, cls.object);
        }
        ScriptObject& Default(const char16_t* kind) { return *machine.Use(machine.DefaultObject(Class(kind))); }
        bool IsA(ScriptObject* o, const char16_t* kind) { return o && machine.Use(o)->type->id == program.Find(kind); }

        // Somebody or something as minds see it
        ScriptObject& Agent(ScriptObject* what, const char16_t* kind = u"SHGameAI.AIAgentPawn")
        {
            ScriptObject& agent = Make(kind);
            In(agent, u"m_WrappedObject") = what;
            Put(*manager, u"m_ObjectAgents", [&] {
                std::vector<ScriptObject*> all{ &agent };
                for (int32_t i = 0; i < Count(*manager, u"m_ObjectAgents"); i++)
                    all.push_back(At(*manager, u"m_ObjectAgents", i));
                return all;
            }());
            return agent;
        }
        ScriptObject& Person(const char16_t* kind, const Vector& at = {})
        {
            ScriptObject& person = Make(kind);
            Way(person, u"Location") = at, Whole(person, u"Health") = 100;
            return person;
        }
        ScriptObject& Part(const char16_t* kind) // of the mind
        {
            ScriptObject& part = Make(kind);
            In(part, u"m_BrainWrapper") = mind;
            return part;
        }

        bool ignores_looking = false, ignores_moving = false; // the player
        Vector seen_from{};
        Rotator seen_along{};
        ScriptObject *info = nullptr, *engine = nullptr, *manager = nullptr, *for_all = nullptr, *player = nullptr, *murphy = nullptr, *me = nullptr, *bridge = nullptr, *mind = nullptr;
        ScriptObject *game = nullptr, *bag = nullptr, *hands = nullptr, *mesh = nullptr, *keys = nullptr;
        ScriptObject *brain = nullptr, *strategy = nullptr, *tactics = nullptr, *actions = nullptr, *layer = nullptr;
        ScriptObject *orders = nullptr, *memory = nullptr, *ways = nullptr, *now = nullptr, *input = nullptr, *around = nullptr, *others = nullptr, *steps = nullptr, *body = nullptr;

        ScriptObject& Service(const char16_t* name, const char16_t* kind) { return AddTo(*layer, name, Part(kind)); }
        ScriptObject& AddTo(ScriptObject& services, const char16_t* name, ScriptObject& service) // a layer of services
        {
            const int32_t before = Count(services, u"m_ServiceNameBackup");
            InsertInArray(ElementOf(machine, services, u"m_ServiceNameBackup"), List(services, u"m_ServiceNameBackup"), before, 1);
            reinterpret_cast<ScriptName*>(List(services, u"m_ServiceNameBackup").data)[before] = Name(name);
            Steps::Append(machine, services, u"m_ServiceBackup", &service);
            return service;
        }

        MindWorld()
        {
            std::setvbuf(stdout, nullptr, _IONBF, 0); // if something crashes, one sees how far it came
            state.levels.emplace_back();
            state.transient = &Make(u"Engine.Object", u"Transient");
            machine.Register(u"Engine.Controller.IsLookInputIgnored", [this](NativeCall& call) { call.Return(ignores_looking); });
            machine.Register(u"Engine.Controller.IsMoveInputIgnored", [this](NativeCall& call) { call.Return(ignores_moving); });
            machine.Register(u"Engine.Controller.GetPlayerViewPoint", [this](NativeCall& call) { call.Get<Vector>(0) = seen_from, call.Get<Rotator>(1) = seen_along; });
            info = &Make(u"Engine.WorldInfo"), engine = &Make(u"Engine.GameEngine"), state.engine = engine, state.levels[0].actors = { info };
            Real(*info, u"TimeSeconds") = 10.0f, Real(*info, u"DeltaSeconds") = 0.1f;
            manager = state.thoughts = &Make(u"SHGameAI.SHAIManager"), for_all = &Make(u"OurGameAI.AIServiceLayerSimple"), In(*manager, u"m_Services") = for_all;
            mind = &Make(u"OurGameAI.AIBrainWrapper"), layer = &Make(u"OurGameAI.AIServiceLayerSimple"), brain = &Part(u"OurGameAI.AIBrain"), bridge = &Make(u"SHGame.SHAIGameSpecificBridge");
            strategy = &Part(u"OurGameAI.AITacticalLayerSimple"), tactics = &Part(u"OurGameAI.AITacticalLayerSimple"), actions = &Part(u"OurGameAI.AIActionLayerComplexMapping");
            In(*mind, u"m_Services") = layer, In(*mind, u"m_Brain") = brain, In(*mind, u"m_Bridge") = bridge;
            In(*brain, u"m_StrategicLayer") = strategy, In(*brain, u"m_TacticalLayer") = tactics, In(*brain, u"m_ActionLayer") = actions;
            for (ScriptObject* one : { strategy, tactics })
                In(*one, u"m_MainBehaviour") = &Part(u"OurGameAI.AIBehaviourEmpty");
            orders = &Service(u"ScriptControl", u"SHGameAI.AIServiceScriptControl"), memory = &Service(u"Memory", u"SHGameAI.SHAIServiceMemory"), ways = &Service(u"Navigation", u"SHGameAI.SHAIServiceNavigation");
            now = &Service(u"State", u"SHGameAI.SHAIServiceState"), input = &Service(u"Input", u"SHGameAI.SHAIServiceInput"), around = &Service(u"CollectInfo", u"SHGameAI.SHAIServiceCollectLocalInformation");
            others = &Service(u"ExternalCommunication", u"SHGameAI.SHAIServiceExternalCommunication"), steps = &Service(u"PathFollowing", u"SHGameAI.SHAIServicePathFollowingSteering2");
            body = &Service(u"Resources", u"SHGameAI.SHAIServiceResourcesPlayer");

            player = &Make(u"SHGame.SHPlayerController"), murphy = &Person(u"SHGame.SHPlayerPawn");
            In(*player, u"Pawn") = murphy, In(*murphy, u"Controller") = player, Yes(*player, u"bIsPlayer") = true, In(*player, u"m_BrainWrapper") = mind;
            In(*info, u"ControllerList") = player, In(*info, u"PawnList") = murphy;
            ScriptObject& local = Make(u"Engine.LocalPlayer");
            In(local, u"Actor") = player, Put(*engine, u"GamePlayers", { &local });
            In(*bridge, u"m_Controller") = player, In(*bridge, u"m_Pawn") = murphy;
            me = &Agent(murphy), Byte(*me, u"m_AgentPawnType") = 1, In(*now, u"m_Me") = me;
            game = &Make(u"SHGame.SHGameInfo"), bag = &Make(u"SHGame.SHInventoryManager"), hands = &Make(u"SHGame.SHInventoryController"), mesh = &Make(u"SHGame.SHAnimSkelMeshComponent"), keys = &Make(u"OurGameInput.OurPlayerInput");
            In(*info, u"Game") = game, In(*murphy, u"WorldInfo") = info, In(*murphy, u"Mesh") = mesh, In(*mesh, u"Owner") = murphy, In(*player, u"PlayerInput") = keys, In(*keys, u"Outer") = player, In(*keys, u"Layers") = &Make(u"OurGameInput.InputLayers"), In(*In(*keys, u"Layers"), u"Outer") = keys, In(*player, u"WorldInfo") = info;
            In(*murphy, u"m_InventoryManager") = bag, In(*murphy, u"m_InventoryController") = hands, In(*bag, u"m_Controller") = hands, In(*hands, u"m_Pawn") = murphy;
            Whole(*murphy, u"HealthMax") = 200, Real(*murphy, u"m_MaximalStamina") = 4, Real(*murphy, u"m_MaximalCombatStamina") = 8;
            // What the body can be asked for
            for (const char16_t* name : { u"m_DirHands", u"m_DirHead", u"m_DirBody", u"m_Position", u"m_PosHead", u"m_PosHands", u"m_PosBody", u"m_Velocity" })
                In(*body, name) = &Make(u"OurGameAI.AIResourceVector");
            for (const char16_t* name : { u"m_Strafing", u"m_Running", u"m_InCombat", u"m_Blocking", u"m_CameraZooming", u"m_CameraReverting", u"m_Aiming" })
                In(*body, name) = &Make(u"OurGameAI.AIResourceBool");
            for (const char16_t* name : { u"m_AnimHands", u"m_AnimHead", u"m_AnimBody", u"m_Speech", u"m_AnimInjury", u"m_Move" })
                In(*body, name) = &Make(u"OurGameAI.AIResourceRequestHolder");
            In(*body, u"m_ActionSuccess") = &Make(u"SHGame.PawnActionTurn"), In(*body, u"m_ActionFail") = &Make(u"SHGame.PawnActionTurn");
        }

        // Something of this size that is in the way
        void Stand(ScriptObject& o, const Vector& at, float radius, float height)
        {
            ScriptObject& c = Make(u"Engine.CylinderComponent");
            Yes(o, u"bMovable") = Yes(o, u"bCollideActors") = Yes(o, u"bBlockActors") = true, Real(o, u"DrawScale") = 1, Way(o, u"DrawScale3D") = { 1, 1, 1 };
            Way(c, u"Scale3D") = { 1, 1, 1 }, Real(c, u"Scale") = Real(c, u"BoundsScale") = 1, Put(o, u"Components", { &c }), In(o, u"CollisionComponent") = &c;
            for (const char16_t* flag : { u"CollideActors", u"BlockActors", u"BlockZeroExtent", u"BlockNonZeroExtent" })
                Yes(c, flag) = true;
            Way(o, u"Location") = at, Real(c, u"CollisionRadius") = radius, Real(c, u"CollisionHeight") = height, AttachComponent(machine, state, c, &o, ActorToWorld(machine, o));
        }
        ScriptObject& Wall(const Vector& at)
        {
            ScriptObject& wall = Make(u"Engine.Actor");
            Stand(wall, at, 10, 200), Yes(wall, u"bWorldGeometry") = true, Byte(wall, u"CollisionType") = 3, Agent(&wall, u"SHGameAI.AIAgentActor");
            return wall;
        }
    };

    // One whose behaviours are looked at: which commands they give, and what they ask services for
    struct BehavingWorld : MindWorld
    {
        enum Life : uint8_t { kNew = 0, kBegins = 1, kGoesOn = 2, kEnds = 3, kGone = 4 }; // m_Status of a thought

        BehavingWorld()
        {
            constexpr const char16_t* kCommands[] = { u"PlayerMove", u"LookAt", u"AimAt", u"TurnAt", u"Fail", u"PickUp", u"Interact", u"Equip", u"Attack", u"PeekDoor", u"SpecialAnim", u"BodyAnim", u"HandAnim", u"Vibrate", u"ScriptedInput",
                                                      u"BlendStart", u"Damage", u"ShaderValue", u"PawnAction", u"InformAboutActionStatus", u"Progress", u"Wait", u"Request", u"Speech" };
            for (const char16_t* one : kCommands)
                Byte(Default((u"SHGameAI.SHAICommand" + std::u16string(one)).c_str()), u"m_Status") = std::u16string(one) == u"Fail" ? 4 : 1; // new ones can be done
            for (const char16_t* one : { u"OurGameAI.AICommandParallel", u"OurGameAI.AICommandSerial" })
                Byte(Default(one), u"m_Status") = 1;
            for (const char16_t* one : { u"SHGameAI.SHAIServiceRequestSetInputRules", u"SHGameAI.SHAIServiceRequestAllowedInteractions" })
                Of<ScriptName>(Default(one), u"m_ServiceID") = Name(u"Input");
            Real(*now, u"m_Time") = 10, Real(*now, u"m_DeltaTime") = 0.1f, Real(*now, u"m_HealthMax") = 100, Real(*now, u"m_HealthPercentage") = 100;
            Way(*In(*body, u"m_DirBody"), u"m_Act") = { 1, 0, 0 };
            Numbers(*body, u"m_Speeds", { 3, 5 });
        }
        void Numbers(ScriptObject& o, const char16_t* list, std::initializer_list<float> all)
        {
            ResizeArray(ElementOf(machine, o, list), List(o, list), int32_t(all.size()));
            std::copy(all.begin(), all.end(), reinterpret_cast<float*>(List(o, list).data));
        }
        void Bytes(ScriptObject& o, const char16_t* list, std::initializer_list<uint8_t> all)
        {
            ResizeArray(ElementOf(machine, o, list), List(o, list), int32_t(all.size()));
            std::copy(all.begin(), all.end(), reinterpret_cast<uint8_t*>(List(o, list).data));
        }
        ScriptObject& Behaviour(const char16_t* name) { return Part((u"SHGameAI.SHAIBehaviour" + std::u16string(name)).c_str()); }
        uint8_t Begin(ScriptObject& behaviour)
        {
            BeginThought(machine, state, behaviour);
            return Byte(behaviour, u"m_Status");
        }
        uint8_t GoOn(ScriptObject& behaviour)
        {
            GoOnThinking(machine, state, behaviour);
            return Byte(behaviour, u"m_Status");
        }
        void Time(float t) { Real(*now, u"m_Time") = t; }
        std::vector<ScriptObject*> Given() // the commands since the last time
        {
            std::vector<ScriptObject*> all;
            for (int32_t i = 0; i < Count(*tactics, u"m_TAICommandContainer"); i++)
                all.push_back(InList(machine, *tactics, u"m_TAICommandContainer", List(*tactics, u"m_TAICommandContainer"), i).Get<ScriptObject*>(u"m_AICommand"));
            ResizeArray(ElementOf(machine, *tactics, u"m_TAICommandContainer"), List(*tactics, u"m_TAICommandContainer"), 0);
            return all;
        }
        ScriptObject* OneGiven() // the only one; none if there are none or several
        {
            const std::vector<ScriptObject*> all = Given();
            return all.size() == 1 ? all[0] : nullptr;
        }
        std::vector<ScriptObject*> PartsOf(ScriptObject& several) // of a command with several
        {
            std::vector<ScriptObject*> all;
            for (int32_t i = 0; i < Count(several, u"m_InputCommands"); i++)
                all.push_back(InList(machine, several, u"m_InputCommands", List(several, u"m_InputCommands"), i).Inside(u"m_Command").Get<ScriptObject*>(u"m_AICommand"));
            return all;
        }
        std::vector<ScriptObject*> Asked() // what the service for the player's input was asked since the last time
        {
            std::vector<ScriptObject*> all;
            for (int32_t i = 0; i < Count(*input, u"m_OtherRequests"); i++)
                all.push_back(At(*input, u"m_OtherRequests", i));
            Put(*input, u"m_OtherRequests", {});
            return all;
        }
        ScriptObject& Curve(std::initializer_list<std::pair<float, float>> points) // a function
        {
            ScriptObject& f = Part(u"SHGameAI.AIUtilFunctionCurve");
            Points(Inside(machine, f, u"m_Curve"), points);
            return f;
        }
        void Points(const Members& curve, std::initializer_list<std::pair<float, float>> points)
        {
            ResizeArray(curve.ElementOf(u"m_Points"), curve.Get<ScriptArray>(u"m_Points"), int32_t(points.size()));
            int32_t i = 0;
            for (const auto& [x, y] : points)
            {
                const Members one = curve.InList(u"m_Points", i++);
                one.Get<float>(u"X") = x, one.Get<float>(u"Y") = y, one.Get<bool>(u"XIncluded") = true;
            }
        }
    };
}
