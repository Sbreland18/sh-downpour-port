// How a character gets a mind: from the plan of the game's editor to the parts, which learn whose they are and begin. On small packages made here
// (no game data). The comparison with the original is native/parity/script_test.cpp.

#include "ai_orders.h"
#include "conditions.h"
#include "minds.h"
#include "sequences.h"
#include "test_words.h"
#include "thinking.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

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

    using AddClass = std::function<int32_t(const char*, int32_t, const std::string&)>;
    std::vector<uint8_t> Classes(const std::function<void(Maker&, Builder&, Words&, const AddClass&)>& make)
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual(), words.structures["Vector"] = m.Import("Engine", "Vector");
        make(m, build, words, [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent ? parent : t.anything, words(members)); });
        return m.Finish();
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual(), words.Structure("QWord", "whole: A B");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags", root);
        const int32_t actor = cls("Actor", root, "Vector: Location one: CollisionComponent");
        cls("WorldInfo", actor, "real: TimeSeconds"), cls("Controller", actor, "flag: bIsPlayer one: Pawn");
        cls("Pawn", actor, "one: Controller Mesh real: GroundSpeed things: m_PathConstraints flag: bModifyReachSpecCost");
        cls("CylinderComponent", root, "real: CollisionRadius CollisionHeight");
        return m.Finish();
    }

    std::vector<uint8_t> Animations()
    {
        return Classes([](Maker&, Builder&, Words&, const AddClass& cls) { cls("CustomAnimTree", 0, ""); });
    }

    std::vector<uint8_t> Minds()
    {
        return Classes([](Maker&, Builder&, Words& words, const AddClass& cls) {
            words.Structure("PropertyOverride", "name: m_PropertyOverridename m_MyPropertyName");
            const int32_t base = cls("AIBase", 0, "whole: m_ReferencersNumber flag: m_ReferenceCountingEnabled list-PropertyOverride: m_PropertyOverride");
            const int32_t living = cls("AIBaseLivingObject", cls("AIBaseServiceOwner", base, "one: m_BrainWrapper"), "byte: m_Status");
            With(words.t.m, words.t.build, words, "AIBrainWrapper", base, "one: m_Brain m_Services m_Bridge byte: m_Status", { { "Initialize", "one: inBridge", "", true }, { "Activate", "", "", true }, { "Process", "", "", true } });
            cls("AIGameSpecificBridge", 0, "one: m_PropertyOverride");
            cls("AIBrain", living, "one: m_ServiceLayer m_StrategicLayer m_TacticalLayer m_ActionLayer");
            cls("AITacticalLayerSimple", cls("AITacticalLayer", living, ""), "one: m_MainBehaviour"), cls("AITacticalLayerOther", cls("AITacticalLayerOdd", living, ""), "");
            const int32_t services = cls("AIServiceLayer", living, "");
            cls("AIServiceLayerSimple", services, "things: m_ServiceBackup names: m_ServiceNameBackup"), cls("AIServiceLayerOther", services, "");
            const int32_t actions = cls("AIActionLayer", living, "");
            cls("AIActionLayerSimpleMapping", actions, "names: m_CommandBackUp things: m_ActionBackUp"), cls("AIActionLayerComplexMapping", actions, "names: m_CommandBackUp things: m_StateBackUp"), cls("AIActionLayerOther", actions, "");
            cls("AIAction", living, ""), cls("AICheckState", base, "one: m_MyAction m_NextCheckState things: m_MyStates");
            cls("PairNameObject", 0, "name: m_First one: m_Second"), cls("UtilArrayOfObjects", 0, "things: m_Array"), cls("AICommand", base, "name: m_CommandName"), cls("AIRequestCommand", base, "");
            const int32_t service = cls("AIService", living, "name: m_ServiceID");
            cls("AIServiceState", service, "real: m_Time m_HealthPercentage"), cls("AIServiceResources", service, "");
            const int32_t behaviour = cls("AIBehaviour", living, "");
            cls("AIBehaviourEmpty", behaviour, ""), cls("AIBehaviourBehaviourHolder", behaviour, "things: m_SubBehaviours m_SubBehavioursForTicking byte: m_Operation"), cls("AIBehaviourDesireHolder", behaviour, "things: m_SubDesires");
            const int32_t wish = cls("AIDesire", living, "real: m_BaseDesirability");
            cls("AIDesireSimple", wish, "one: m_AssociatedBehaviour"), cls("AIDesireComposite", wish, "things: m_SubDesires");
            const int32_t envelope = cls("AIDesireEnvelope", wish, "one: m_InnerDesire");
            cls("AIDesireEnvelopeIsInState", envelope, "things: m_MyStates"), cls("AIDesireEnvelopePreffereIf", envelope, "things: m_MyStates");
            cls("AIState", living, "flag: m_Negated"), cls("AISingleMonsterResource", 0, "one: m_EditorSpecificData");
            cls("Reference", 0, "one: m_ReferencedObject names: m_ConnectionSubnodeNames flag: m_AllSubnodesMatchedRequired"), cls("Place", 0, "name: m_SubnodeName flag: m_CanBeUsedMultipleTimesRequired one: m_SubnodeType");
            const int32_t box = cls("AIEditorEnvelope", 0, "one: m_StoredClass things: m_SupportedStoredClasses m_Inputs");
            for (const char* name : { "AIEditorEnvelopeBaseObjectHolder", "AIEditorEnvelopeTacticaLayer", "AIEditorEnvelopeServiceLayer", "AIEditorEnvelopeActionLayer", "AIEditorEnvelopeCommand", "AIEditorEnvelopeState", "AIEditorEnvelopeDesireComposite",
                     "AIEditorEnvelopeBehaviourDesireHolder", "AIEditorEnvelopeDesireEnvelope", "AIEditorEnvelopeDesireSimple", "AIEditorEnvelopeBehaviourBehaviourHolder", "AIEditorEnvelopeConfigReference", "AIEditorEnvelopeConfigSubnode",
                     "AIEditorEnvelopeCommandStateMapping" })
                cls(name, box, "");
            cls("AIEditorEnvelopeBrainWrapper", box, "one: m_Brain m_Services"), cls("AIEditorEnvelopeBrain", box, "one: m_StrategicLayer m_TacticalLayer m_ActionLayer");
        });
    }

    std::vector<uint8_t> Common()
    {
        return Classes([](Maker& m, Builder&, Words&, const AddClass& cls) {
            const int32_t condition = m.Import("OurGameAI", "AIState");
            cls("AIStateAnd", condition, "things: m_MyStates"), cls("AIStateIsBehaviourActive", condition, "one: m_ParentDesire");
        });
    }

    std::vector<uint8_t> Game()
    {
        return Classes([](Maker& m, Builder& build, Words& words, const AddClass& cls) {
            With(m, build, words, "SHPawn", m.Import("Engine", "Pawn"), "one: m_BrainTemplate things: m_NewActions", { { "CreateBrainWrapperNative", "", "one: ReturnValue", true } });
            With(m, build, words, "SHAIGameSpecificBridge", m.Import("OurGameAI", "AIGameSpecificBridge"), "one: m_Controller m_Input m_Pawn real: m_DeltaTime flag: m_Initialized",
                 { { "Initialize", "one: inController inInput inPawn", "", true }, { "Deinitialize", "", "", true }, { "SetDeltaTime", "real: inDeltaTime", "", true } });
            cls("SHPlayerPawn", m.Import("SHGame", "SHPawn"), ""), cls("Crosshair", 0, "name: CrossInfoName flag: bDirty"), cls("SHPlayerController", m.Import("Engine", "Controller"), "one: m_Crosshair"), cls("SHAnimSkelMeshComponent", 0, "one: Animations Owner"), cls("LocomotionStyle", 0, ""), cls("LocomotionStyleWalk", m.Import("SHGame", "LocomotionStyle"), "");
            cls("PawnActionDodge", 0, "flag: bDodgeRequest"), cls("Settings", 0, "real: m_Far whole: m_Count flag: m_Bold one: m_Thing Vector: m_Way things: m_Many names: m_Names four: m_Four");
        });
    }

    std::vector<uint8_t> GameMinds()
    {
        return Classes([](Maker& m, Builder&, Words& words, const AddClass& cls) {
            const int32_t base = m.Import("OurGameAI", "AIBase"), condition = m.Import("OurGameAI", "AIState"), service = m.Import("OurGameAI", "AIService"), behaviour = m.Import("OurGameAI", "AIBehaviour");
            cls("SHAIManager", base, "flag: m_MainAIObjectConstructor things: m_PooledObjects m_ObjectPool m_ObjectAgents"), cls("AIAgentPawn", cls("AIAgentActor", base, "one: m_WrappedObject"), "byte: m_AgentPawnType");
            cls("SHAIServiceNavigation", service, "flag: m_UseCustomPathFinding one: m_CustomAlgorithm Vector: m_RealPawnExtent m_ExtentForPathFinding real: m_ZExtentForPathFindingOverride things: m_PathConstraints");
            cls("SHAIServiceState", m.Import("OurGameAI", "AIServiceState"), "one: m_Me"), cls("SHAIServiceMemory", service, "things: m_DataStoreBackUp"), cls("SHAIHolderFloat", base, "real: m_Value");
            cls("SHAIServicePathFollowingSteering", service, "things: m_SteeringBehaviours"), cls("SHAIServicePathFollowingSteering2", service, "things: m_SteeringBehaviours one: m_ActualPathRequest");
            const int32_t resources = cls("SHAIServiceResources", m.Import("OurGameAI", "AIServiceResources"), "whole: m_LastActiveActionNumber flag: m_AcquireDodgeInformationRequired reals: m_Speeds things: m_Proxies");
            cls("SHAIServiceResourcesDoll", resources, ""), cls("SHAIServiceResourcesPlayer", resources, "one: m_AutoTargetedEntities m_AutoTargetedEntitiesFinishing m_AutoTargetedEntitiesBlock m_AutoTargetedEntitiesFireAndThrow m_AutoTargetedEntitiesBlindFireAndThrow name: m_CrosshairID");
            const int32_t request = cls("AIServiceRequest", base, "byte: m_Status name: m_ServiceID");
            cls("SHAIServiceRequestMemoryInsert", request, "name: m_IndexToInsert one: m_ObjectToInsert"), cls("SHAIServiceRequestExternal", request, "one: m_RequestToPass m_Target"), cls("AIActorTypeIndirect", base, "things: m_SubTest one: m_BrainWrapper");
            cls("SHAIUtilRequestActionProxy", base, "one: m_AIRequest m_PawnAction byte: m_ActionStatusInLastTick real: m_ExecutionTime");
            for (const char* name : { "AIServiceScriptControl", "SHAIServiceDebug", "SHAIServiceInput", "SHAIServiceCollectLocalInformation", "SHAIServiceOther" })
                cls(name, service, "");
            cls("SHAIServiceExternalCommunication", service, "things: m_NewRequests");
            cls("Walker", m.Import("OurGameAI", "AIBaseLivingObject"), "real: m_Near m_Three whole: m_Number flag: m_Brave one: m_What Vector: m_Where things: m_All names: m_Called four: m_Fours");
            cls("SHAIBehaviourFSM", behaviour, ""), cls("SHAIBehaviourPlayerWalks", behaviour, ""), cls("SHAIBehaviourDoor", behaviour, "one: m_StopPeekingState m_FastOpenState"), words.Structure("Setting", "one: m_State");
            cls("SHAIBehaviourPlayerCustomizable2", behaviour, "list-Setting: m_Setting"), cls("SHAIActionFollowPathComplex", behaviour, "list-Setting: m_SpecialActions");
            cls("SHAIBehaviourShadeClose", behaviour, "things: m_FunctionAppliedOnDistance m_FunctionAppliedOnDistanceForGameSpeed m_FunctionAppliedOnHealthPercentage m_FunctionAppliedOnDistanceForDrainingPerSecond");
            cls("SHAIBehaviourPlayerContest", behaviour, "one: m_Contest m_Animation m_Instigator things: m_OtherActors m_ContestWinningCondition m_ContestLoosingCondition m_ContestCancelCondition");
            cls("SHAIBehaviourPlayerContestPresses", behaviour, "one: m_Animation");
            const int32_t film = cls("SHAIBehaviourPlayerContestAnimate", behaviour, "one: m_Contest m_Instigator things: m_OtherActors");
            cls("SHAIBehaviourPlayerContestAnimateSpeed", film, "things: m_IntensityToProgressConversion");
            const int32_t decides = cls("SHAIBehaviourPlayerContestCondition", behaviour, "one: m_Contest m_Animation");
            cls("SHAIBehaviourPlayerContestConditionActualIntensity", decides, "things: m_IntensityConversion"), cls("SHAIBehaviourPlayerContestConditionClause", decides, "things: m_Conditions"), cls("SHAIBehaviourPlayerContestConditionAIState", decides, "one: m_State");
            const auto kind = [&](const char* name, const char* members) { cls(name, condition, members); };
            kind("SHAIStateNothing", ""), kind("SHAIStateReserveEnemy", "one: m_ParentDesire"), kind("SHAIStateAreInAssociatedSpheresOfInfluence", "one: m_MySphereOfInfluence m_EnemySphereOfInfluence"), kind("SHAIStateIsInSphereOfInfluence", "one: m_SphereOfInfluence");
            kind("SHAIStateBasedOn", "one: m_BaseType"), kind("SHAIStateEnemyState", "one: m_DesireToCheck"), kind("SHAIStateCamera", "one: m_CameraMode"), kind("SHAIStateInventory", "one: m_ItemType");
            kind("SHAIStateIsAtacking", "flag: m_Melee m_Special m_Fire m_Throw"), kind("SHAIStateHasWeapon", "flag: m_Melee m_Special m_Fire m_Throw"), kind("SHAIStateLocomotion", "one: m_LocomotionStyleType");
            kind("SHAIStateMemTypedAgentPresent", "flag: m_MeAsAgentTestRequired one: m_SupportedObject"), kind("SHAIStateMemTypedDataCompare_Float", "name: m_MemRec");
            cls("AIActorTypeDirect", base, "things: m_ActorType"), cls("AIActorTypePawn", base, "one: m_State"), cls("AIActorTypeInVolume", base, "");
        });
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameAnim", Animations() }, std::pair{ u"OurGameAI", Minds() }, std::pair{ u"OurGameAICommon", Common() }, std::pair{ u"SHGame", Game() }, std::pair{ u"SHGameAI", GameMinds() } })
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
        int made = 0;
        const auto make = [&](const std::u16string& kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto whole = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto way = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto named = [&](ScriptObject& o, const char16_t* n) -> ScriptName& { return Field<ScriptName>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto life = [&](ScriptObject& o) -> int { return Field<uint8_t>(machine, o, u"m_Status"); };
        const auto put = [&](ScriptObject& o, const char16_t* n, std::initializer_list<ScriptObject*> all) {
            ResizeArray(ElementOf(machine, o, n), list(o, n), 0);
            for (ScriptObject* one : all)
                Steps::Append(machine, o, n, one);
        };
        const auto put_name = [&](ScriptObject& o, const char16_t* n, const char16_t* what) {
            ScriptArray& all = list(o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            reinterpret_cast<ScriptName*>(all.data)[all.count - 1] = machine.NameFrom(what);
        };
        const auto names_of = [&](ScriptObject& o, const char16_t* n) {
            std::u16string all;
            for (int32_t i = 0; i < list(o, n).count; i++)
                all += world.Names().Text(reinterpret_cast<const ScriptName*>(list(o, n).data)[i].index) + u" ";
            return all;
        };
        const auto nth = [&](ScriptObject* o, const char16_t* n, int32_t i) -> ScriptObject* { return o && i < list(*o, n).count ? Steps::At(list(*o, n), i) : nullptr; };
        const auto is = [&](ScriptObject* o, const char16_t* cls) { return o && o->type->id == program.Find(cls); };
        const auto class_of = [&](const char16_t* cls) { return machine.World().Refer(program.Find(cls).package, program.Find(cls).object); };
        const auto refused = [](const auto& what) {
            try
            {
                what();
            }
            catch (const NotWritten&)
            {
                return true;
            }
            return false;
        };
        const auto wrong = [](const auto& what) {
            try
            {
                what();
            }
            catch (const ScriptError&)
            {
                return true;
            }
            return false;
        };
        RegisterMinds(machine, state);
        ScriptObject &info = make(u"Engine.WorldInfo"), &manager = make(u"SHGameAI.SHAIManager");
        state.levels.push_back({}), state.levels[0].actors.push_back(&info), state.transient = &make(u"Engine.Object"), state.thoughts = &manager;
        real(info, u"TimeSeconds") = 12.0f;

        // Boxes of a plan
        const auto pattern = [&](const char16_t* cls) -> ScriptObject& { return make(cls); };
        const auto box = [&](const char16_t* kind, ScriptObject* stored, std::initializer_list<ScriptObject*> below = {}) -> ScriptObject& {
            ScriptObject& one = make(std::u16string(u"OurGameAI.AIEditorEnvelope") + kind);
            in(one, u"m_StoredClass") = stored, put(one, u"m_SupportedStoredClasses", { nullptr, class_of(u"Engine.Object") }), put(one, u"m_Inputs", below);
            return one;
        };
        ScriptObject &person = make(u"SHGame.SHPawn"), &plan = make(u"OurGameAI.AISingleMonsterResource");
        // Something in the place of the mind: what a box makes, seen through one that holds anything
        const auto build = [&](ScriptObject& root) -> ScriptObject* {
            in(plan, u"m_EditorSpecificData") = &root, in(person, u"m_BrainTemplate") = &plan;
            return BuildMind(machine, state, person);
        };
        const auto behaviour_box = [&](const char16_t* kind = u"OurGameAI.AIBehaviourEmpty") -> ScriptObject& { return box(u"", &pattern(kind)); };
        // A whole mind around one part of it
        ScriptObject *behaviours = nullptr, *services = nullptr, *actions = nullptr;
        const auto mind_of = [&]() -> ScriptObject* {
            ScriptObject& main = box(u"Brain", &pattern(u"OurGameAI.AIBrain"));
            in(main, u"m_StrategicLayer") = &box(u"TacticaLayer", &pattern(u"OurGameAI.AITacticalLayerSimple"), { &behaviour_box() });
            in(main, u"m_TacticalLayer") = &box(u"TacticaLayer", &pattern(u"OurGameAI.AITacticalLayerSimple"), { behaviours ? behaviours : &behaviour_box() });
            ScriptObject& does = box(u"Command", &pattern(u"OurGameAI.AICommand"), { &box(u"", &pattern(u"OurGameAI.AIAction")) });
            in(main, u"m_ActionLayer") = actions ? actions : &box(u"ActionLayer", &pattern(u"OurGameAI.AIActionLayerSimpleMapping"), { &does });
            ScriptObject& whole_mind = box(u"BrainWrapper", &pattern(u"OurGameAI.AIBrainWrapper"));
            in(whole_mind, u"m_Brain") = &main;
            in(whole_mind, u"m_Services") = services ? services : &box(u"ServiceLayer", &pattern(u"OurGameAI.AIServiceLayerSimple"), { &box(u"", &pattern(u"SHGameAI.SHAIServiceDebug")) });
            return &whole_mind;
        };
        const auto fits = [&] { return build(*mind_of()) != nullptr; };
        const auto main_behaviour = [&](ScriptObject& of) -> ScriptObject* { // what becomes of a box for a behaviour
            behaviours = &of;
            ScriptObject* const mind = build(*mind_of());
            behaviours = nullptr;
            return mind ? in(*in(*in(*mind, u"m_Brain"), u"m_TacticalLayer"), u"m_MainBehaviour") : nullptr;
        };
        const auto layer = [&](ScriptObject& of) -> ScriptObject* { // and of one for the actions
            actions = &of;
            ScriptObject* const mind = build(*mind_of());
            actions = nullptr;
            return mind ? in(*in(*mind, u"m_Brain"), u"m_ActionLayer") : nullptr;
        };

        {
            in(person, u"m_BrainTemplate") = nullptr;
            Expect(!BuildMind(machine, state, person), "who has no plan has no mind");
            in(person, u"m_BrainTemplate") = &plan;
            Expect(!BuildMind(machine, state, person), "nor one with an empty plan");
            ScriptObject* const mind = build(*mind_of());
            ScriptObject* const brain = mind ? in(*mind, u"m_Brain") : nullptr;
            Expect(is(mind, u"OurGameAI.AIBrainWrapper") && in(*mind, u"Outer") == state.transient && is(brain, u"OurGameAI.AIBrain") && is(in(*mind, u"m_Services"), u"OurGameAI.AIServiceLayerSimple"), "a mind has a brain and services");
            Expect(is(in(*brain, u"m_StrategicLayer"), u"OurGameAI.AITacticalLayerSimple") && is(in(*brain, u"m_ActionLayer"), u"OurGameAI.AIActionLayerSimpleMapping") && in(*brain, u"m_StrategicLayer") != in(*brain, u"m_TacticalLayer"), "a brain has three layers");
            Expect(is(in(*in(*brain, u"m_StrategicLayer"), u"m_MainBehaviour"), u"OurGameAI.AIBehaviourEmpty"), "with a behaviour");
            ScriptObject* asked = nullptr;
            std::byte none[64] = {};
            machine.Call(person, *machine.FindFunction(person, machine.NameFrom(u"CreateBrainWrapperNative")), none, reinterpret_cast<std::byte*>(&asked));
            Expect(asked != nullptr, "scripts ask for it");
            Expect(!build(behaviour_box()), "a behaviour is no mind");
            for (const char16_t* part : { u"m_StrategicLayer", u"m_TacticalLayer", u"m_ActionLayer" })
            {
                ScriptObject& root = *mind_of();
                in(*in(root, u"m_Brain"), part) = &behaviour_box();
                Expect(!build(root), "nor is one with something else for a layer");
            }
            for (const char16_t* part : { u"m_Brain", u"m_Services" })
            {
                ScriptObject& root = *mind_of();
                in(root, part) = &behaviour_box();
                Expect(!build(root), "or for its brain or services");
                in(root, part) = nullptr;
                Expect(wrong([&] { build(root); }), "without them the plan is not whole");
            }
            Expect(is(build(box(u"BaseObjectHolder", &pattern(u"Engine.Object"), { mind_of() })), u"OurGameAI.AIBrainWrapper") && !build(box(u"BaseObjectHolder", &pattern(u"Engine.Object"))), "a box around one stands for it");
        }
        {
            ScriptObject& like = pattern(u"OurGameAI.AIBehaviourEmpty");
            ScriptObject& one = box(u"", &like);
            Expect(main_behaviour(one) && main_behaviour(one) != &like, "a box makes one like its pattern");
            put(one, u"m_SupportedStoredClasses", { class_of(u"OurGameAI.AIDesire") });
            Expect(!main_behaviour(one), "of a class that it is for");
            put(one, u"m_SupportedStoredClasses", { class_of(u"OurGameAI.AIDesire"), class_of(u"OurGameAI.AIBehaviour") });
            Expect(main_behaviour(one), "or one of several");
            in(one, u"m_StoredClass") = nullptr;
            Expect(!main_behaviour(one), "and not without one");
            services = &box(u"TacticaLayer", &pattern(u"OurGameAI.AITacticalLayerOther"), { &behaviour_box() });
            Expect(refused(fits), "another kind of layer");
            services = nullptr;
        }
        {
            ScriptObject &first = pattern(u"SHGameAI.SHAIServiceDebug"), &second = pattern(u"SHGameAI.SHAIServiceMemory");
            named(first, u"m_ServiceID") = machine.NameFrom(u"Debug"), named(second, u"m_ServiceID") = machine.NameFrom(u"Memory");
            services = &box(u"ServiceLayer", &pattern(u"OurGameAI.AIServiceLayerSimple"), { &box(u"", &first), &box(u"", &second) });
            ScriptObject* const mind = build(*mind_of());
            ScriptObject* const all = mind ? in(*mind, u"m_Services") : nullptr;
            Expect(all && names_of(*all, u"m_ServiceNameBackup") == u"Debug Memory " && is(nth(all, u"m_ServiceBackup", 1), u"SHGameAI.SHAIServiceMemory") && list(*all, u"m_ServiceBackup").count == 2, "services have names");
            services = &box(u"ServiceLayer", &pattern(u"OurGameAI.AIServiceLayerSimple"));
            Expect(!fits(), "no services are too few");
            services = &box(u"ServiceLayer", &pattern(u"OurGameAI.AIServiceLayerSimple"), { &box(u"", &first), &behaviour_box() });
            Expect(!fits(), "and one that is none is no use");
            services = &box(u"ServiceLayer", &pattern(u"OurGameAI.AIServiceLayerOther"), { &box(u"", &first) });
            Expect(refused(fits), "other layers of services");
            services = nullptr;
        }
        const auto action_box = [&]() -> ScriptObject& { return box(u"", &pattern(u"OurGameAI.AIAction")); };
        const auto command_box = [&](const char16_t* name, std::initializer_list<ScriptObject*> does) -> ScriptObject& {
            ScriptObject& command = pattern(u"OurGameAI.AICommand");
            named(command, u"m_CommandName") = machine.NameFrom(name);
            return box(u"Command", &command, does);
        };
        const char16_t *const kSimple = u"OurGameAI.AIActionLayerSimpleMapping", *const kComplex = u"OurGameAI.AIActionLayerComplexMapping";
        const auto when_box = [&](ScriptObject& what) -> ScriptObject& { return box(u"State", &pattern(u"OurGameAI.AICheckState"), { &what }); };
        {
            ScriptObject* does = layer(box(u"ActionLayer", &pattern(kSimple), { &command_box(u"Walk", { &action_box() }), &command_box(u"Run", { &action_box() }) }));
            Expect(does && names_of(*does, u"m_CommandBackUp") == u"Walk Run " && is(nth(does, u"m_ActionBackUp", 1), u"OurGameAI.AIAction") && list(*does, u"m_ActionBackUp").count == 2, "each command has its action");
            does = layer(box(u"ActionLayer", &pattern(kComplex), { &command_box(u"Walk", { &action_box() }) }));
            ScriptObject* const lone = nth(does, u"m_StateBackUp", 0);
            Expect(is(lone, u"OurGameAI.UtilArrayOfObjects") && is(nth(lone, u"m_Array", 0), u"OurGameAI.AICheckState") && is(in(*nth(lone, u"m_Array", 0), u"m_MyAction"), u"OurGameAI.AIAction"), "or a list of one that is always done");
            does = layer(box(u"ActionLayer", &pattern(kComplex), { &command_box(u"Jump", { &when_box(action_box()), &when_box(action_box()) }), &command_box(u"Sit", { &when_box(action_box()) }) }));
            Expect(does && names_of(*does, u"m_CommandBackUp") == u"Jump Sit " && list(*nth(does, u"m_StateBackUp", 0), u"m_Array").count == 2 && list(*nth(does, u"m_StateBackUp", 1), u"m_Array").count == 1, "or some that depend on conditions");
            Expect(is(in(*nth(nth(does, u"m_StateBackUp", 0), u"m_Array", 1), u"m_MyAction"), u"OurGameAI.AIAction"), "each with its action");
            Expect(!layer(box(u"ActionLayer", &pattern(kSimple), { &command_box(u"Jump", { &when_box(action_box()) }) })), "which a simple layer does not have");
            Expect(!layer(box(u"ActionLayer", &pattern(kComplex), { &command_box(u"Jump", { &when_box(action_box()), &action_box() }) })), "conditions and actions do not mix");
            Expect(!layer(box(u"ActionLayer", &pattern(kComplex), { &command_box(u"Jump", {}) })) && !layer(box(u"ActionLayer", &pattern(kComplex))), "nothing to do is no use");
            Expect(!layer(box(u"ActionLayer", &pattern(kComplex), { &behaviour_box() })) && !layer(box(u"ActionLayer", &pattern(u"OurGameAI.AIActionLayerOther"), { &command_box(u"Walk", { &action_box() }) })), "nor are other things or layers");
            for (const char16_t* kind : { kSimple, kComplex })
            {
                ScriptObject& inner = box(u"ActionLayer", &pattern(kind), { &command_box(u"Walk", { &action_box() }), &command_box(u"Run", { &action_box() }) });
                does = layer(box(u"ActionLayer", &pattern(kind), { &command_box(u"Sit", { &action_box() }), &inner }));
                Expect(does && names_of(*does, u"m_CommandBackUp") == u"Sit Walk Run " && list(*does, kind == kSimple ? u"m_ActionBackUp" : u"m_StateBackUp").count == 3, "a layer takes over what one below it can do");
                Expect(!layer(box(u"ActionLayer", &pattern(kind == kSimple ? kComplex : kSimple), { &inner })), "if it is of the same kind");
            }
            ScriptObject &pairs = pattern(u"OurGameAI.UtilArrayOfObjects"), &pair = pattern(u"OurGameAI.PairNameObject");
            named(pair, u"m_First") = machine.NameFrom(u"Fly"), in(pair, u"m_Second") = &pattern(u"OurGameAI.AIAction"), put(pairs, u"m_Array", { &pair, &pair });
            does = layer(box(u"ActionLayer", &pattern(kSimple), { &box(u"", &pairs) }));
            Expect(does && names_of(*does, u"m_CommandBackUp") == u"Fly Fly ", "several commands can come at once");
            Expect(refused([&] { layer(box(u"ActionLayer", &pattern(kSimple), { &box(u"CommandStateMapping", &pairs) })); }), "a table of them");
            ScriptObject &check = pattern(u"OurGameAI.AICheckState"), &outer = box(u"State", &pattern(u"OurGameAI.AICheckState"), { &box(u"", &check) });
            does = layer(box(u"ActionLayer", &pattern(kComplex), { &command_box(u"Jump", { &outer }) }));
            Expect(does && !in(*nth(nth(does, u"m_StateBackUp", 0), u"m_Array", 0), u"m_NextCheckState"), "one condition after another");
            put(check, u"m_MyStates", { &make(u"SHGameAI.SHAIStateBasedOn") });
            Expect(!layer(box(u"ActionLayer", &pattern(kComplex), { &command_box(u"Jump", { &outer }) })), "has to be complete");
            put(check, u"m_MyStates", { nullptr });
            Expect(!layer(box(u"ActionLayer", &pattern(kComplex), { &command_box(u"Jump", { &outer }) })) && !layer(box(u"ActionLayer", &pattern(kComplex), { &command_box(u"Jump", { &when_box(behaviour_box()) }) })) &&
                       !layer(box(u"ActionLayer", &pattern(kComplex), { &command_box(u"Jump", { &box(u"State", &pattern(u"OurGameAI.AICheckState")) }) })), "and there");
        }

        // Wishes
        const auto wish_box = [&](ScriptObject& of) -> ScriptObject& { return box(u"DesireSimple", &pattern(u"OurGameAI.AIDesireSimple"), { &of }); };
        const auto holder_box = [&](std::initializer_list<ScriptObject*> below) -> ScriptObject& { return box(u"BehaviourDesireHolder", &pattern(u"OurGameAI.AIBehaviourDesireHolder"), below); };
        const auto wish_of = [&](ScriptObject& of) { return nth(main_behaviour(holder_box({ &of })), u"m_SubDesires", 0); };
        {
            ScriptObject* what = main_behaviour(holder_box({ &wish_box(behaviour_box()), &wish_box(behaviour_box()) }));
            Expect(what && list(*what, u"m_SubDesires").count == 2 && is(in(*nth(what, u"m_SubDesires", 1), u"m_AssociatedBehaviour"), u"OurGameAI.AIBehaviourEmpty"), "a behaviour with wishes");
            Expect(!main_behaviour(holder_box({})) && !main_behaviour(holder_box({ &wish_box(behaviour_box()), &behaviour_box() })) && !wish_of(wish_box(action_box())), "which have to be wishes");
            what = wish_of(box(u"DesireComposite", &pattern(u"OurGameAI.AIDesireComposite"), { &wish_box(behaviour_box()), &wish_box(behaviour_box()) }));
            Expect(what && list(*what, u"m_SubDesires").count == 2, "wishes together");
            Expect(!wish_of(box(u"DesireComposite", &pattern(u"OurGameAI.AIDesireComposite"))) && !wish_of(box(u"DesireComposite", &pattern(u"OurGameAI.AIDesireComposite"), { &behaviour_box() })), "are some");
            const auto around = [&](ScriptObject& like, ScriptObject& inner) -> ScriptObject& { return box(u"DesireEnvelope", &like, { &inner }); };
            what = wish_of(around(pattern(u"OurGameAI.AIDesireEnvelope"), wish_box(behaviour_box())));
            Expect(what && is(in(*what, u"m_InnerDesire"), u"OurGameAI.AIDesireSimple"), "a wish in another");
            what = wish_of(around(pattern(u"OurGameAI.AIDesireEnvelope"), behaviour_box()));
            Expect(what && is(in(*what, u"m_InnerDesire"), u"OurGameAI.AIDesireSimple") && is(in(*in(*what, u"m_InnerDesire"), u"m_AssociatedBehaviour"), u"OurGameAI.AIBehaviourEmpty"), "or a behaviour, for which there is a wish then");
            Expect(!wish_of(around(pattern(u"OurGameAI.AIDesireEnvelope"), action_box())), "but nothing else");
            ScriptObject &when = pattern(u"OurGameAI.AIDesireEnvelopeIsInState"), &half = make(u"SHGameAI.SHAIStateBasedOn");
            put(when, u"m_MyStates", { &half });
            Expect(!wish_of(around(when, behaviour_box())), "conditions of a wish are complete");
            in(half, u"m_BaseType") = &half;
            Expect(wish_of(around(when, behaviour_box())), "or there is no wish");
            what = main_behaviour(box(u"BehaviourBehaviourHolder", &pattern(u"OurGameAI.AIBehaviourBehaviourHolder"), { &behaviour_box(), &behaviour_box() }));
            Expect(what && list(*what, u"m_SubBehaviours").count == 2, "behaviours together");
            Expect(main_behaviour(box(u"BehaviourBehaviourHolder", &pattern(u"OurGameAI.AIBehaviourBehaviourHolder"))) && !main_behaviour(box(u"BehaviourBehaviourHolder", &pattern(u"OurGameAI.AIBehaviourBehaviourHolder"), { &action_box() })), "may be none, but no actions");
        }

        // A plan in a plan
        {
            const auto place_box = [&](const char16_t* name, bool often, std::initializer_list<ScriptObject*> usual = {}, const char16_t* cls = u"OurGameAI.AIBehaviourEmpty") -> ScriptObject& {
                ScriptObject& place = pattern(u"OurGameAI.Place");
                named(place, u"m_SubnodeName") = machine.NameFrom(name), yes(place, u"m_CanBeUsedMultipleTimesRequired") = often, in(place, u"m_SubnodeType") = cls ? class_of(cls) : nullptr;
                return box(u"ConfigSubnode", &place, usual);
            };
            const auto other_box = [&](ScriptObject& root, std::initializer_list<const char16_t*> names, std::initializer_list<ScriptObject*> below, bool all = false) -> ScriptObject& {
                ScriptObject &other = make(u"OurGameAI.AISingleMonsterResource"), &reference = pattern(u"OurGameAI.Reference");
                in(other, u"m_EditorSpecificData") = &root, in(reference, u"m_ReferencedObject") = &other, yes(reference, u"m_AllSubnodesMatchedRequired") = all;
                for (const char16_t* name : names)
                    put_name(reference, u"m_ConnectionSubnodeNames", name);
                return box(u"ConfigReference", &reference, below);
            };
            const auto together = [&](std::initializer_list<ScriptObject*> below) -> ScriptObject& { return box(u"BehaviourBehaviourHolder", &pattern(u"OurGameAI.AIBehaviourBehaviourHolder"), below); };
            Expect(is(main_behaviour(place_box(u"Main", false)), u"OurGameAI.AIBehaviourEmpty"), "an open place gets a usual thing");
            Expect(is(main_behaviour(place_box(u"Main", false, { &holder_box({ &wish_box(behaviour_box()) }) })), u"OurGameAI.AIBehaviourDesireHolder"), "or what is below it");
            Expect(is(main_behaviour(place_box(u"Main", false, { &behaviour_box(), &behaviour_box() }, u"OurGameAI.AIBehaviourBehaviourHolder")), u"OurGameAI.AIBehaviourBehaviourHolder"), "if that is one thing");
            Expect(!main_behaviour(place_box(u"None", false)) && wrong([&] { main_behaviour(place_box(u"Main", false, {}, nullptr)); }), "it has a name and a class");
            Expect(is(main_behaviour(other_box(place_box(u"Main", false), { u"Main" }, { &together({}) })), u"OurGameAI.AIBehaviourBehaviourHolder"), "or what the plan above has for it");
            Expect(!main_behaviour(other_box(place_box(u"Main", false), {}, { &together({}) })), "which needs a name");
            Expect(is(main_behaviour(other_box(place_box(u"Main", false), { u"Main", u"More" }, { &together({}) })), u"OurGameAI.AIBehaviourBehaviourHolder"), "names may be left over");
            const auto twice = [&](bool often, bool given) { return main_behaviour(other_box(together({ &place_box(u"Main", often), &place_box(u"Main", often) }), { u"Main" }, given ? std::initializer_list<ScriptObject*>{ &behaviour_box() } : std::initializer_list<ScriptObject*>{})) != nullptr; };
            Expect(!twice(false, true) && twice(true, true) && !twice(false, false) && twice(true, false), "a place is there once, unless it may be there often");
            Expect(main_behaviour(together({ &other_box(place_box(u"Main", false), { u"Main" }, { &behaviour_box() }), &other_box(place_box(u"Main", false), { u"Main" }, { &behaviour_box() }) })), "each plan has its own places");
            Expect(!main_behaviour(other_box(other_box(place_box(u"Main", false), { u"Main" }, { &behaviour_box() }), { u"Main" }, { &behaviour_box() })), "but not the same as the one above");
            Expect(is(main_behaviour(other_box(other_box(place_box(u"Main", false), { u"Main" }, { &place_box(u"Outer", false) }), { u"Outer" }, { &together({}) })), u"OurGameAI.AIBehaviourBehaviourHolder"), "what is given can be a place, too");
            Expect(main_behaviour(other_box(place_box(u"Free", false), {}, {})) && !main_behaviour(other_box(place_box(u"Free", false), {}, {}, true)) && main_behaviour(other_box(place_box(u"Main", false), { u"Main" }, { &behaviour_box() }, true)), "a plan may ask for all places to be filled");
            Expect(main_behaviour(other_box(other_box(place_box(u"Outer", false), {}, {}, true), { u"Outer" }, { &behaviour_box() })), "also by one further above");
            ScriptObject &nothing = pattern(u"OurGameAI.Reference"), &empty = pattern(u"OurGameAI.Reference");
            in(empty, u"m_ReferencedObject") = &make(u"OurGameAI.AISingleMonsterResource");
            Expect(!main_behaviour(box(u"ConfigReference", &nothing)) && !main_behaviour(box(u"ConfigReference", &empty)), "no plan and an empty one");
        }

        // Whether conditions have what they need
        {
            const auto kind = [&](const char16_t* name) -> ScriptObject& { return make(std::u16string(u"SHGameAI.SHAIState") + name); };
            const auto complete = [&](ScriptObject& one) { return IsComplete(machine, one); };
            Expect(complete(kind(u"Nothing")), "most conditions need nothing");
            for (const auto& [name, variable] : { std::pair{ u"IsInSphereOfInfluence", u"m_SphereOfInfluence" }, std::pair{ u"BasedOn", u"m_BaseType" }, std::pair{ u"EnemyState", u"m_DesireToCheck" }, std::pair{ u"Camera", u"m_CameraMode" } })
            {
                ScriptObject& one = kind(name);
                const bool before = complete(one);
                in(one, variable) = &info;
                Expect(!before && complete(one), "some need one thing");
            }
            ScriptObject& spheres = kind(u"AreInAssociatedSpheresOfInfluence");
            in(spheres, u"m_MySphereOfInfluence") = &info;
            const bool one_of_two = complete(spheres);
            in(spheres, u"m_EnemySphereOfInfluence") = &info;
            const bool both = complete(spheres);
            in(spheres, u"m_MySphereOfInfluence") = nullptr;
            Expect(!one_of_two && both && !complete(spheres), "or two");
            for (const char16_t* flag : { u"m_Melee", u"m_Special", u"m_Fire", u"m_Throw" })
            {
                ScriptObject &attacks = kind(u"IsAtacking"), &armed = kind(u"HasWeapon");
                Expect(!complete(attacks) && !complete(armed), "or one of some flags");
                yes(attacks, flag) = yes(armed, flag) = true;
                Expect(complete(attacks) && complete(armed) == (std::u16string(flag) != u"m_Special"), "whichever it is");
            }
            ScriptObject &both_of = make(u"OurGameAICommon.AIStateAnd"), &based = kind(u"BasedOn");
            Expect(!complete(both_of), "one that joins others has some");
            put(both_of, u"m_MyStates", { &kind(u"Nothing"), &based });
            const bool half = complete(both_of);
            in(based, u"m_BaseType") = &info;
            const bool all = complete(both_of);
            put(both_of, u"m_MyStates", { &based, nullptr });
            Expect(!half && all && !complete(both_of), "that are complete");
            ScriptObject &things = kind(u"Inventory"), &type = make(u"SHGameAI.AIActorTypeDirect");
            Expect(!complete(things), "one about things");
            in(things, u"m_ItemType") = &type;
            put(type, u"m_ActorType", { class_of(u"Engine.Pawn") });
            const bool of_any = complete(things);
            put(type, u"m_ActorType", { class_of(u"Engine.Pawn"), nullptr });
            Expect(of_any && !complete(things), "needs a kind that is complete");
            ScriptObject &style = kind(u"Locomotion");
            const bool none = complete(style);
            in(style, u"m_LocomotionStyleType") = class_of(u"Engine.Pawn");
            const bool another = complete(style);
            in(style, u"m_LocomotionStyleType") = class_of(u"SHGame.LocomotionStyleWalk");
            Expect(!none && !another && complete(style), "a way to walk");
            ScriptObject& present = kind(u"MemTypedAgentPresent");
            const bool nobody = complete(present);
            yes(present, u"m_MeAsAgentTestRequired") = true;
            const bool me = complete(present);
            yes(present, u"m_MeAsAgentTestRequired") = false, in(present, u"m_SupportedObject") = &make(u"SHGameAI.AIActorTypePawn");
            Expect(!nobody && me && complete(present), "somebody that is known");
            in(*in(present, u"m_SupportedObject"), u"m_State") = &both_of;
            const bool lacks = complete(present);
            in(*in(present, u"m_SupportedObject"), u"m_State") = &based;
            Expect(!lacks && complete(present), "with a condition of their own");
            ScriptObject& number = kind(u"MemTypedDataCompare_Float");
            const bool unnamed = complete(number);
            named(number, u"m_MemRec") = machine.NameFrom(u"Main");
            Expect(!unnamed && complete(number), "something in the memory has a name");
            Expect(refused([&] { complete(make(u"SHGameAI.AIActorTypeInVolume")); }), "other kinds of persons");
        }

        // Settings that a person gives to parts of their mind
        ScriptObject &mind = make(u"OurGameAI.AIBrainWrapper"), &bridge = make(u"SHGame.SHAIGameSpecificBridge"), &given = make(u"SHGame.Settings");
        in(mind, u"m_Bridge") = &bridge;
        {
            ScriptObject& part = make(u"SHGameAI.Walker");
            in(part, u"m_BrainWrapper") = &mind;
            const auto take = [&](const char16_t* from, const char16_t* to) {
                ScriptArray& all = list(part, u"m_PropertyOverride");
                InsertInArray(ElementOf(machine, part, u"m_PropertyOverride"), all, all.count, 1);
                const Members one = InList(machine, part, u"m_PropertyOverride", all, all.count - 1);
                one.Get<ScriptName>(u"m_PropertyOverridename") = machine.NameFrom(from), one.Get<ScriptName>(u"m_MyPropertyName") = machine.NameFrom(to);
            };
            real(given, u"m_Far") = 5, whole(given, u"m_Count") = 7, yes(given, u"m_Bold") = true, in(given, u"m_Thing") = &info, way(given, u"m_Way") = { 1, 2, 3 }, put(given, u"m_Many", { &info }), put_name(given, u"m_Names", u"Main");
            for (int i = 0; i < 4; i++)
                (&real(given, u"m_Four"))[i] = float(10 + i);
            ReplaceSettings(machine, part);
            take(u"m_Far", u"m_Near");
            ReplaceSettings(machine, part);
            Expect(real(part, u"m_Near") == 0, "nobody gives settings");
            in(bridge, u"m_PropertyOverride") = &given;
            JoinMind(machine, part, &mind);
            Expect(real(part, u"m_Near") == 5, "a part gets them when it joins the mind");
            real(part, u"m_Near") = 0;
            take(u"m_Count", u"m_Number"), take(u"m_Bold", u"m_Brave"), take(u"m_Thing", u"m_What"), take(u"m_Way", u"m_Where"), take(u"m_Many", u"m_All"), take(u"m_Four", u"m_Fours");
            ReplaceSettings(machine, part);
            Expect(real(part, u"m_Near") == 5 && whole(part, u"m_Number") == 7 && yes(part, u"m_Brave") && in(part, u"m_What") == &info && way(part, u"m_Where") == Vector{ 1, 2, 3 } && nth(&part, u"m_All", 0) == &info && (&real(part, u"m_Fours"))[3] == 13, "settings of any kind");
            list(part, u"m_PropertyOverride").count = 0;
            take(u"m_Count", u"m_Three"), take(u"m_Far", u"m_Nowhere"), take(u"m_Nowhere", u"m_Three"), take(u"m_Names", u"m_All"), take(u"m_Four", u"m_Near");
            ReplaceSettings(machine, part);
            Expect(real(part, u"m_Three") == 0 && nth(&part, u"m_All", 0) == &info && real(part, u"m_Near") == 10, "only between two of the same kind that exist");
            in(part, u"m_BrainWrapper") = nullptr, real(part, u"m_Near") = 1;
            ReplaceSettings(machine, part);
            Expect(real(part, u"m_Near") == 1, "and only in a mind");
            ScriptObject& alone = make(u"OurGameAI.AICheckState");
            Steps::Append(machine, alone, u"m_MyStates", &alone);
            ScriptArray& some = list(alone, u"m_PropertyOverride");
            InsertInArray(ElementOf(machine, alone, u"m_PropertyOverride"), some, 0, 1);
            Expect(refused([&] { ReplaceSettings(machine, alone); }), "what does not know its mind");
        }

        // Joining and beginning
        ScriptObject &controller = make(u"Engine.Controller"), &body = make(u"Engine.CylinderComponent");
        in(person, u"CollisionComponent") = &body, real(body, u"CollisionRadius") = 30, real(body, u"CollisionHeight") = 80, real(person, u"GroundSpeed") = 200;
        real(bridge, u"m_DeltaTime") = 1;
        {
            const auto lasts = [&](float seconds) { return machine.Tell(bridge, u"SetDeltaTime", seconds), real(bridge, u"m_DeltaTime"); };
            Expect(lasts(0.0f) == 0.001f && lasts(0.1f) == 0.1f && lasts(3.0f) == 0.2f, "a mind's moment is neither too short nor too long");
            uint8_t& status = Field<uint8_t>(machine, mind, u"m_Status");
            int thinks = 0;
            for (const uint8_t before : { 0, 3 }) // whether it has begun is for others to ask
                try
                {
                    status = before, machine.Tell(mind, u"Process");
                }
                catch (const ScriptError&) // it has neither services nor a brain
                {
                    thinks += status == before;
                }
            Expect(thinks == 2, "a mind has its turn whenever it is told to");
            status = 0;
        }
        machine.Tell(bridge, u"Initialize", &controller, &info, &person);
        Expect(yes(bridge, u"m_Initialized") && real(bridge, u"m_DeltaTime") == 0 && in(bridge, u"m_Controller") == &controller && in(bridge, u"m_Input") == &info && in(bridge, u"m_Pawn") == &person, "the bridge knows whose mind it is");
        const auto join = [&](ScriptObject& part) -> ScriptObject& { return JoinMind(machine, part, &mind), part; };
        const auto joined = [&](ScriptObject& part) { return in(part, u"m_BrainWrapper") == &mind && life(part) == 1; };
        {
            ScriptObject &empty = make(u"OurGameAI.AIBehaviourEmpty"), &other = make(u"OurGameAI.AIBehaviourEmpty"), &holder = make(u"OurGameAI.AIBehaviourBehaviourHolder"), &wishes = make(u"OurGameAI.AIBehaviourDesireHolder"), &several = make(u"OurGameAI.AIDesireComposite"), &simple = make(u"OurGameAI.AIDesireSimple"),
                         &around = make(u"OurGameAI.AIDesireEnvelopeIsInState"), &asks = make(u"SHGameAI.SHAIStateReserveEnemy"), &both = make(u"OurGameAICommon.AIStateAnd"), &active = make(u"OurGameAICommon.AIStateIsBehaviourActive");
            put(holder, u"m_SubBehaviours", { &empty, &wishes }), put(wishes, u"m_SubDesires", { &several }), put(several, u"m_SubDesires", { &around }), in(around, u"m_InnerDesire") = &simple, in(simple, u"m_AssociatedBehaviour") = &other;
            put(around, u"m_MyStates", { &both }), put(both, u"m_MyStates", { &asks, &active });
            join(holder);
            for (ScriptObject* part : { &holder, &empty, &wishes, &several, &around, &simple, &other, &both, &asks, &active })
                Expect(joined(*part), "all parts belong to the mind and wait");
            Expect(in(asks, u"m_ParentDesire") == &around && in(active, u"m_ParentDesire") == &around, "a condition knows the wish that asks it");
            ScriptObject &plain = make(u"OurGameAI.AIDesireEnvelope"), &unasked = make(u"SHGameAI.SHAIStateReserveEnemy");
            in(plain, u"m_InnerDesire") = &simple;
            join(plain), join(unasked);
            Expect(joined(plain) && !in(unasked, u"m_ParentDesire"), "if there is one");
            ScriptObject& check = make(u"OurGameAI.AICheckState");
            Field<uint8_t>(machine, asks, u"m_Status") = 0, put(check, u"m_MyStates", { &asks }), join(check);
            Expect(joined(asks) && !in(asks, u"m_ParentDesire"), "one before an action has none");
            Expect(refused([&] { join(make(u"SHGameAI.SHAIBehaviourFSM")); }) && !BeginPart(machine, state, empty), "a behaviour of states is not written, and some begin with nothing");
            ScriptObject &old_way = make(u"SHGameAI.SHAIServicePathFollowingSteering"), &bends = make(u"SHGameAI.Walker"), &indirect = make(u"SHGameAI.AIActorTypeIndirect"), &test = make(u"SHGameAI.AIActorTypeIndirect");
            put(old_way, u"m_SteeringBehaviours", { &bends }), join(old_way), put(indirect, u"m_SubTest", { &test }), join(indirect);
            Expect(joined(old_way) && joined(bends) && in(test, u"m_BrainWrapper") == &mind, "steps of a way, and tests of tests");
        }
        {
            // Conditions that lack something are left out
            const auto whole_one = [&]() -> ScriptObject& { return make(u"SHGameAI.SHAIStateNothing"); };
            ScriptObject &door = make(u"SHGameAI.SHAIBehaviourDoor"), &good = whole_one(), &bad = make(u"OurGameAICommon.AIStateAnd");
            in(door, u"m_StopPeekingState") = &good, in(door, u"m_FastOpenState") = &bad, join(door);
            Expect(joined(door) && joined(good) && in(door, u"m_StopPeekingState") == &good && !in(door, u"m_FastOpenState"), "a door asks only conditions that are complete");
            for (const auto& [cls, settings] : { std::pair{ u"SHGameAI.SHAIBehaviourPlayerCustomizable2", u"m_Setting" }, std::pair{ u"SHGameAI.SHAIActionFollowPathComplex", u"m_SpecialActions" } })
            {
                ScriptObject &several = make(cls), &one = whole_one();
                ResizeArray(ElementOf(machine, several, settings), list(several, settings), 3);
                const auto condition = [&](int32_t i) -> ScriptObject*& { return InList(machine, several, settings, list(several, settings), i).Get<ScriptObject*>(u"m_State"); };
                condition(0) = &bad, condition(2) = &one, join(several);
                Expect(!condition(0) && !condition(1) && condition(2) == &one && joined(one), "nor do settings and jumps");
            }
            ScriptObject &shade = make(u"SHGameAI.SHAIBehaviourShadeClose"), &curve = make(u"SHGameAI.Walker");
            put(shade, u"m_FunctionAppliedOnHealthPercentage", { &curve }), join(shade);
            Expect(joined(curve), "what a shade does by distance");

            ScriptObject &duel = make(u"SHGameAI.SHAIBehaviourPlayerContest"), &presses = make(u"SHGameAI.SHAIBehaviourPlayerContestPresses"), &film = make(u"SHGameAI.SHAIBehaviourPlayerContestAnimateSpeed"), &speed = make(u"SHGameAI.Walker"),
                         &wins = make(u"SHGameAI.SHAIBehaviourPlayerContestConditionClause"), &fast = make(u"SHGameAI.SHAIBehaviourPlayerContestConditionActualIntensity"), &when = make(u"SHGameAI.SHAIBehaviourPlayerContestConditionAIState"), &rate = make(u"SHGameAI.Walker");
            Expect(wrong([&] { join(duel); }), "a contest without what it consists of");
            in(duel, u"m_Contest") = &presses, in(duel, u"m_Animation") = &film, in(duel, u"m_Instigator") = &info, put(duel, u"m_OtherActors", { &info });
            put(film, u"m_IntensityToProgressConversion", { &speed }), put(duel, u"m_ContestWinningCondition", { &wins }), put(wins, u"m_Conditions", { &fast, &when }), put(fast, u"m_IntensityConversion", { &rate }), in(when, u"m_State") = &bad;
            join(duel);
            for (ScriptObject* one : { &presses, &film, &speed, &wins, &fast, &when, &rate })
                Expect(joined(*one), "all of a contest belongs to the mind");
            Expect(in(presses, u"m_Animation") == &film && in(film, u"m_Contest") == &presses && in(film, u"m_Instigator") == &info && nth(&film, u"m_OtherActors", 0) == &info, "how it looks, and who takes part");
            Expect(in(fast, u"m_Contest") == &presses && in(when, u"m_Animation") == &film && !in(when, u"m_State"), "and what decides it");
        }
        {
            ScriptObject &ways = make(u"SHGameAI.SHAIServiceNavigation"), &finder = make(u"SHGameAI.Walker");
            in(ways, u"m_CustomAlgorithm") = &finder, real(ways, u"m_ZExtentForPathFindingOverride") = -1;
            join(ways);
            Expect(joined(ways) && !in(finder, u"m_BrainWrapper") && way(ways, u"m_RealPawnExtent") == Vector{ 30, 30, 80 } && way(ways, u"m_ExtentForPathFinding") == Vector{ 30, 30, 80 }, "how much room somebody needs");
            yes(ways, u"m_UseCustomPathFinding") = true, real(ways, u"m_ZExtentForPathFindingOverride") = 0;
            join(ways);
            Expect(joined(finder) && way(ways, u"m_RealPawnExtent").z == 80 && way(ways, u"m_ExtentForPathFinding") == Vector{ 30, 30, 0 }, "or is said to need, and a way of their own to look for paths");
            yes(person, u"bModifyReachSpecCost") = true;
            Expect(BeginPart(machine, state, ways) && life(ways) == 2 && !yes(person, u"bModifyReachSpecCost") && list(person, u"m_PathConstraints").count == 0, "without rules every path is as long as it is");
            put(ways, u"m_PathConstraints", { &info, nullptr, &finder }), BeginPart(machine, state, ways);
            Expect(yes(person, u"bModifyReachSpecCost") && list(person, u"m_PathConstraints").count == 2 && nth(&person, u"m_PathConstraints", 1) == &finder, "with rules that is for them to say");
            ScriptObject &steers = make(u"SHGameAI.SHAIServicePathFollowingSteering2"), &one = make(u"SHGameAI.Walker");
            put(steers, u"m_SteeringBehaviours", { &one }), in(steers, u"m_ActualPathRequest") = &info;
            join(steers);
            Expect(joined(steers) && joined(one) && in(steers, u"m_ActualPathRequest") == &info && BeginPart(machine, state, steers) && !in(steers, u"m_ActualPathRequest") && life(steers) == 2 && life(one) == 1, "nobody is on a path yet");
        }
        ScriptObject &services_of = make(u"OurGameAI.AIServiceLayerSimple"), &memory = make(u"SHGameAI.SHAIServiceMemory"), &knows = make(u"SHGameAI.SHAIServiceState"), &resources = make(u"SHGameAI.SHAIServiceResourcesDoll");
        in(mind, u"m_Services") = &services_of, put(services_of, u"m_ServiceBackup", { &memory }), put_name(services_of, u"m_ServiceNameBackup", u"Memory");
        ScriptObject& agent = make(u"SHGameAI.AIAgentPawn");
        in(agent, u"m_WrappedObject") = &person, put(manager, u"m_ObjectAgents", { &agent });
        {
            real(knows, u"m_Time") = real(knows, u"m_HealthPercentage") = 4;
            join(knows);
            Expect(real(knows, u"m_Time") == 0 && real(knows, u"m_HealthPercentage") == 0, "what is known of somebody");
            BeginPart(machine, state, knows);
            const auto kept = [&](int32_t i) { return nth(&memory, u"m_DataStoreBackUp", i); };
            Expect(life(knows) == 2 && in(knows, u"m_Me") == &agent && list(memory, u"m_DataStoreBackUp").count == 2 && real(*kept(1), u"m_Value") == 100 && whole(*kept(0), u"m_ReferencersNumber") == 1, "they have all of their strength");
            const auto& known = state.memories[&memory];
            Expect(known.size() == 2 && known[0].first == machine.NameFrom(u"AI_StaminaRunPercentage") && known[1].first == machine.NameFrom(u"AI_StaminaCombatPercentage") && known[1].second == kept(1), "under two names");
            ScriptObject *const first = kept(0), *const second = kept(1);
            BeginPart(machine, state, knows);
            Expect(list(memory, u"m_DataStoreBackUp").count == 2 && kept(0) != first && kept(1) != second && whole(*kept(0), u"m_ReferencersNumber") == 1 && whole(*kept(1), u"m_ReferencersNumber") == 1, "which stand for one thing each");
            Expect(state.memories[&memory].size() == 2 && whole(*first, u"m_ReferencersNumber") == 0, "and what was there before is let go");
            state.memories.clear();
            Expect(refused([&] { BeginPart(machine, state, knows); }), "a memory of which nothing is known");
            put(memory, u"m_DataStoreBackUp", {});
        }
        {
            whole(resources, u"m_LastActiveActionNumber") = 5;
            join(resources);
            const auto speeds = [&] { return std::vector<float>(reinterpret_cast<const float*>(list(resources, u"m_Speeds").data), reinterpret_cast<const float*>(list(resources, u"m_Speeds").data) + list(resources, u"m_Speeds").count); };
            Expect(whole(resources, u"m_LastActiveActionNumber") == 0 && BeginPart(machine, state, resources) && life(resources) == 2 && speeds() == std::vector{ 200.0f } && list(resources, u"m_Proxies").count == 0, "without animations somebody has one speed");
            in(person, u"Mesh") = &make(u"SHGame.SHAnimSkelMeshComponent");
            BeginPart(machine, state, resources);
            Expect(speeds() == std::vector{ 200.0f }, "nor do animations without a tree say more");
            yes(resources, u"m_AcquireDodgeInformationRequired") = true;
            BeginPart(machine, state, resources);
            ScriptObject *const both = nth(&resources, u"m_Proxies", 0), *const dodge = nth(&person, u"m_NewActions", 0);
            Expect(both && is(dodge, u"SHGame.PawnActionDodge") && yes(*dodge, u"bDodgeRequest") && in(*both, u"m_PawnAction") == dodge && is(in(*both, u"m_AIRequest"), u"OurGameAI.AIRequestCommand") && real(*both, u"m_ExecutionTime") == 12, "some ask first where they could step aside");
            in(bridge, u"m_Controller") = &make(u"SHGame.SHPlayerController");
            ScriptObject &outside = make(u"SHGameAI.SHAIServiceExternalCommunication"), &hero = make(u"SHGame.SHPlayerPawn"), &known = make(u"SHGameAI.AIAgentPawn");
            Steps::Append(machine, services_of, u"m_ServiceBackup", &outside), put_name(services_of, u"m_ServiceNameBackup", u"ExternalCommunication");
            named(*machine.DefaultObject(class_of(u"SHGameAI.SHAIServiceRequestExternal")), u"m_ServiceID") = machine.NameFrom(u"ExternalCommunication");
            in(known, u"m_WrappedObject") = &hero, put(manager, u"m_ObjectAgents", { &agent, &known }), in(bridge, u"m_Pawn") = &hero;
            BeginPart(machine, state, resources);
            ScriptObject* const news = nth(&outside, u"m_NewRequests", 0);
            ScriptObject* const remembered = news ? in(*news, u"m_RequestToPass") : nullptr;
            Expect(is(remembered, u"SHGameAI.SHAIServiceRequestMemoryInsert") && named(*remembered, u"m_IndexToInsert") == machine.NameFrom(u"AI_Player") && in(*remembered, u"m_ObjectToInsert") == &known && speeds() == std::vector{ 200.0f }, "everybody hears who is played");
            ScriptObject &own = make(u"SHGameAI.SHAIServiceResourcesPlayer"), &aims = make(u"SHGameAI.AIActorTypeIndirect"), &mark = make(u"SHGame.Crosshair");
            in(own, u"m_AutoTargetedEntitiesBlock") = &aims, named(own, u"m_CrosshairID") = machine.NameFrom(u"Rifle"), join(own);
            in(*in(bridge, u"m_Controller"), u"m_Crosshair") = &mark, join(own);
            Expect(joined(own) && named(mark, u"CrossInfoName") == machine.NameFrom(u"Rifle") && yes(mark, u"bDirty"), "a player aims with a mark of their own");
            in(bridge, u"m_Pawn") = &person;
            in(bridge, u"m_Controller") = &controller, yes(resources, u"m_AcquireDodgeInformationRequired") = false;
        }

        // From the plan to the first turn, as scripts ask for it
        {
            ScriptObject& debug = pattern(u"SHGameAI.SHAIServiceDebug");
            services = &box(u"ServiceLayer", &pattern(u"OurGameAI.AIServiceLayerSimple"), { &box(u"", &debug), &box(u"", &pattern(u"SHGameAI.SHAIServiceInput")) });
            behaviours = &box(u"BehaviourBehaviourHolder", &pattern(u"OurGameAI.AIBehaviourBehaviourHolder"), { &behaviour_box() });
            ScriptObject& when = pattern(u"OurGameAI.AICheckState");
            put(when, u"m_MyStates", { &make(u"SHGameAI.SHAIStateNothing") });
            actions = &box(u"ActionLayer", &pattern(kComplex), { &command_box(u"Walk", { &box(u"State", &when, { &action_box() }) }) });
            ScriptObject& whole_mind = *build(*mind_of());
            ScriptObject& brain = *in(whole_mind, u"m_Brain");
            machine.Tell(whole_mind, u"Initialize", &bridge);
            Expect(life(whole_mind) == 1 && in(whole_mind, u"m_Bridge") == &bridge && in(brain, u"m_ServiceLayer") == in(whole_mind, u"m_Services") && life(*in(whole_mind, u"m_Services")) == 1, "a mind learns whose it is");
            ScriptObject* const asked = nth(nth(in(brain, u"m_ActionLayer"), u"m_StateBackUp", 0), u"m_Array", 0);
            const std::vector<ScriptObject*> parts{ &brain, in(brain, u"m_StrategicLayer"), in(brain, u"m_TacticalLayer"), in(brain, u"m_ActionLayer"), in(*in(brain, u"m_TacticalLayer"), u"m_MainBehaviour"), nth(in(whole_mind, u"m_Services"), u"m_ServiceBackup", 1) };
            for (ScriptObject* part : parts)
                Expect(in(*part, u"m_BrainWrapper") == &whole_mind && life(*part) == 1, "with all of its parts");
            Expect(asked && in(*nth(asked, u"m_MyStates", 0), u"m_BrainWrapper") == &whole_mind, "and the conditions of its actions");
            machine.Tell(whole_mind, u"Activate");
            for (ScriptObject* part : parts)
                Expect(life(*part) == 2, "then all of it begins");
            Expect(life(whole_mind) == 2 && life(*in(whole_mind, u"m_Services")) == 2 && life(*in(*in(brain, u"m_StrategicLayer"), u"m_MainBehaviour")) == 2, "the mind and the behaviours, too");
            Expect(life(*nth(in(*in(brain, u"m_TacticalLayer"), u"m_MainBehaviour"), u"m_SubBehaviours", 0)) == 1, "but what a behaviour holds waits for its turn");
            machine.Tell(bridge, u"Deinitialize");
            Expect(!yes(bridge, u"m_Initialized") && !in(bridge, u"m_Controller") && !in(bridge, u"m_Input") && !in(bridge, u"m_Pawn"), "at the end the bridge knows nobody");
        }
    }
    catch (const std::exception& problem)
    {
        std::printf("FAIL: %s\n", problem.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}
