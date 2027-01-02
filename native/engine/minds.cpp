#include "minds.h"
#include "ai_commands.h"

#include "ai_orders.h"
#include "animation_turns.h"
#include "crosshair.h"
#include "path_following.h"
#include "sequences.h"
#include "thinking.h"
#include "world_checks.h"

#include <algorithm>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum Life : uint8_t { kBegins = 1, kGoesOn = 2 }; // of a mind and its parts: OurGameAI.AIBaseLivingObject.m_Status

        ScriptObject& The(ScriptMachine& m, ScriptObject* o) { return o ? *m.Use(o) : throw ScriptError("a mind without one of its parts"); }
        ScriptObject& Needed(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return The(m, Field<ScriptObject*>(m, o, name)); }
        bool IsJust(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Use(&o)->type->id == m.Program().Find(cls); }
        bool IsJustAny(ScriptMachine& m, ScriptObject& o, std::initializer_list<const char16_t*> classes)
        {
            for (const char16_t* cls : classes)
                if (IsJust(m, o, cls))
                    return true;
            return false;
        }
        std::string KindOf(ScriptMachine& m, ScriptObject& o)
        {
            const std::u16string name = m.Program().Name(m.Use(&o)->type->id);
            return std::string(name.begin(), name.end());
        }
        template <typename Use> void Each(ScriptMachine& m, ScriptObject& o, const char16_t* list, const Use& use)
        {
            for (int32_t i = 0; i < Field<ScriptArray>(m, o, list).count; i++)
                use(The(m, At(Field<ScriptArray>(m, o, list), i)));
        }
        void Append(ScriptMachine& m, ScriptObject& o, const char16_t* list, ScriptObject* what)
        {
            ScriptArray& all = Field<ScriptArray>(m, o, list);
            InsertInArray(ElementOf(m, o, list), all, all.count, 1);
            reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = what;
        }
        void Append(ScriptMachine& m, ScriptObject& o, const char16_t* list, ScriptName name)
        {
            ScriptArray& all = Field<ScriptArray>(m, o, list);
            InsertInArray(ElementOf(m, o, list), all, all.count, 1);
            reinterpret_cast<ScriptName*>(all.data)[all.count - 1] = name;
        }

        // ---- From the plan to the mind ----
        // Functions 284 of the boxes. What does not fit makes the box, and so what it is for, come to nothing; the editor shows which one it was.
        class Builder
        {
        public:
            using Places = std::map<ScriptName, ScriptObject*>; // what a plan that uses another one puts in its open places
            Builder(ScriptMachine& m, EngineState& state) : m(m), m_state(state) {}

            ScriptObject* Build(ScriptObject* box, const Places& places) // 82A83158
            {
                if (!box)
                    throw ScriptError("a plan without one of its boxes");
                ScriptObject* const pattern = m.Use(Field<ScriptObject*>(m, *m.Use(box), u"m_StoredClass"));
                return pattern && Holds(*box, *pattern) ? BuildAs(*box, *pattern, places) : nullptr;
            }

        private:
            bool Holds(ScriptObject& box, ScriptObject& pattern) // function 288, 82A805B0
            {
                const ScriptArray& classes = Field<ScriptArray>(m, box, u"m_SupportedStoredClasses");
                for (int32_t i = 0; i < classes.count; i++)
                    if (ScriptObject* const cls = m.Use(At(classes, i)); cls && m.Program().IsA(pattern.type->id, cls->stored))
                        return true;
                return false;
            }
            ScriptObject& New(const char16_t* cls) { return The(m, m.MakeObject(m.Program().Find(cls), m_state.transient, {}, nullptr)); }
            ScriptObject* Copy(ScriptObject& pattern) { return m.MakeObject(pattern.type->id, m_state.transient, {}, &pattern); } // 82A7D740
            const ScriptArray& Boxes(ScriptObject& box) { return Field<ScriptArray>(m, box, u"m_Inputs"); }
            ScriptObject* BuildAs(ScriptObject* box, const Places& places, const char16_t* cls) { return As(m, Build(box, places), cls); }

            // All boxes below one, each of a class; false if one of them is not
            bool BuildAll(ScriptObject& box, const Places& places, const char16_t* cls, std::vector<ScriptObject*>& made)
            {
                const int32_t count = Boxes(box).count;
                for (int32_t i = 0; i < count; i++)
                    if (ScriptObject* const one = BuildAs(At(Boxes(box), i), places, cls))
                        made.push_back(one);
                return made.size() == size_t(count);
            }

            ScriptObject* BuildAs(ScriptObject& box, ScriptObject& pattern, const Places& places)
            {
                const auto is = [&](const char16_t* cls) { return IsJust(m, box, cls); };
                const int32_t count = Boxes(box).count;
                const auto only = [&](const char16_t* cls) { return count == 1 ? BuildAs(At(Boxes(box), 0), places, cls) : nullptr; };
                const auto with = [&](const char16_t* variable, ScriptObject* what) -> ScriptObject* {
                    ScriptObject* const made = what ? Copy(pattern) : nullptr;
                    if (made)
                        Field<ScriptObject*>(m, *made, variable) = what;
                    return made;
                };
                const auto with_all = [&](const char16_t* list, const std::vector<ScriptObject*>& all) {
                    ScriptObject& made = The(m, Copy(pattern));
                    for (ScriptObject* one : all)
                        Append(m, made, list, one);
                    return &made;
                };
                std::vector<ScriptObject*> below;
                if (is(u"OurGameAI.AIEditorEnvelopeBaseObjectHolder")) // 82A7F298
                    return count == 1 ? Build(At(Boxes(box), 0), places) : nullptr;
                if (is(u"OurGameAI.AIEditorEnvelopeBrainWrapper")) // 82A7E590
                {
                    ScriptObject* const brain = BuildAs(Field<ScriptObject*>(m, box, u"m_Brain"), places, u"OurGameAI.AIBrain");
                    ScriptObject* const services = BuildAs(Field<ScriptObject*>(m, box, u"m_Services"), places, u"OurGameAI.AIServiceLayer");
                    ScriptObject* const made = services ? with(u"m_Brain", brain) : nullptr;
                    if (made)
                        Field<ScriptObject*>(m, *made, u"m_Services") = services;
                    return made;
                }
                if (is(u"OurGameAI.AIEditorEnvelopeBrain")) // 82A7E450
                {
                    ScriptObject* const strategy = BuildAs(Field<ScriptObject*>(m, box, u"m_StrategicLayer"), places, u"OurGameAI.AITacticalLayer");
                    ScriptObject* const tactics = BuildAs(Field<ScriptObject*>(m, box, u"m_TacticalLayer"), places, u"OurGameAI.AITacticalLayer");
                    ScriptObject* const actions = BuildAs(Field<ScriptObject*>(m, box, u"m_ActionLayer"), places, u"OurGameAI.AIActionLayer");
                    ScriptObject* const made = tactics && actions ? with(u"m_StrategicLayer", strategy) : nullptr;
                    if (made)
                        Field<ScriptObject*>(m, *made, u"m_TacticalLayer") = tactics, Field<ScriptObject*>(m, *made, u"m_ActionLayer") = actions;
                    return made;
                }
                if (is(u"OurGameAI.AIEditorEnvelopeTacticaLayer")) // 82A7D7C0, function 336: 82A79F38
                {
                    if (!Is(m, pattern, u"OurGameAI.AITacticalLayerSimple"))
                        throw NotWritten("a layer of behaviours of another kind");
                    return with(u"m_MainBehaviour", only(u"OurGameAI.AIBehaviour"));
                }
                if (is(u"OurGameAI.AIEditorEnvelopeServiceLayer")) // 82A7D850, function 340: 82A7AED0
                {
                    if (count == 0 || !BuildAll(box, places, u"OurGameAI.AIService", below))
                        return nullptr;
                    if (!Is(m, pattern, u"OurGameAI.AIServiceLayerSimple"))
                        throw NotWritten("other layers of services");
                    ScriptObject& made = *with_all(u"m_ServiceBackup", below);
                    for (ScriptObject* one : below)
                        Append(m, made, u"m_ServiceNameBackup", Field<ScriptName>(m, *one, u"m_ServiceID"));
                    return &made;
                }
                if (is(u"OurGameAI.AIEditorEnvelopeActionLayer"))
                    return BuildActions(box, pattern, places);
                if (is(u"OurGameAI.AIEditorEnvelopeCommand"))
                    return BuildCommand(box, pattern, places);
                if (is(u"OurGameAI.AIEditorEnvelopeState")) // 82A7DCA0
                {
                    ScriptObject* const what = only(u"OurGameAI.AIBase");
                    if (!what)
                        return nullptr;
                    if (Is(m, *what, u"OurGameAI.AIAction"))
                        return with(u"m_MyAction", what);
                    ScriptObject* const made = Copy(pattern);
                    if (!Is(m, *what, u"OurGameAI.AICheckState") || !AreComplete(*what))
                        return nullptr;
                    Field<ScriptObject*>(m, *what, u"m_NextCheckState") = what; // its own next one, and the made one knows nothing of it
                    return made;
                }
                if (is(u"OurGameAI.AIEditorEnvelopeDesireComposite")) // 82A7E758
                    return count > 0 && BuildAll(box, places, u"OurGameAI.AIDesire", below) ? with_all(u"m_SubDesires", below) : nullptr;
                if (is(u"OurGameAI.AIEditorEnvelopeBehaviourDesireHolder")) // 82A7E930
                {
                    if (count == 0)
                        return nullptr;
                    ScriptObject& made = The(m, Copy(pattern)); // before what it holds
                    const bool all = BuildAll(box, places, u"OurGameAI.AIDesire", below);
                    for (ScriptObject* one : below)
                        Append(m, made, u"m_SubDesires", one);
                    return all ? &made : nullptr;
                }
                if (is(u"OurGameAI.AIEditorEnvelopeDesireEnvelope")) // 82A7E9E0
                {
                    ScriptObject* inner = only(u"OurGameAI.AIBase");
                    if (inner && Is(m, *inner, u"OurGameAI.AIBehaviour"))
                    {
                        ScriptObject& wish = New(u"OurGameAI.AIDesireSimple");
                        Field<ScriptObject*>(m, wish, u"m_AssociatedBehaviour") = inner;
                        inner = &wish;
                    }
                    inner = As(m, inner, u"OurGameAI.AIDesire");
                    return inner && (!Is(m, pattern, u"OurGameAI.AIDesireEnvelopeIsInState") || AreComplete(pattern)) ? with(u"m_InnerDesire", inner) : nullptr;
                }
                if (is(u"OurGameAI.AIEditorEnvelopeDesireSimple")) // 82A7EB58
                    return with(u"m_AssociatedBehaviour", only(u"OurGameAI.AIBehaviour"));
                if (is(u"OurGameAI.AIEditorEnvelopeBehaviourBehaviourHolder")) // 82A7F2B8
                    return BuildAll(box, places, u"OurGameAI.AIBehaviour", below) ? with_all(u"m_SubBehaviours", below) : nullptr;
                if (is(u"OurGameAI.AIEditorEnvelopeConfigReference"))
                    return BuildOther(box, pattern, places);
                if (is(u"OurGameAI.AIEditorEnvelopeConfigSubnode"))
                    return BuildPlace(box, pattern, places);
                if (is(u"OurGameAI.AIEditorEnvelopeCommandStateMapping")) // 82A7E2A0
                    throw NotWritten("a table of commands in a plan");
                return Copy(pattern);
            }

            bool AreComplete(ScriptObject& of)
            {
                const ScriptArray& all = Field<ScriptArray>(m, of, u"m_MyStates");
                for (int32_t i = 0; i < all.count; i++)
                    if (!At(all, i) || !IsComplete(m, *At(all, i)))
                        return false;
                return true;
            }

            // What a command does: one action, or some that depend on conditions. 82A7DA28
            ScriptObject* BuildCommand(ScriptObject& box, ScriptObject& command, const Places& places)
            {
                const int32_t count = Boxes(box).count;
                if (count == 0)
                    return nullptr;
                ScriptObject* const first = Build(At(Boxes(box), 0), places);
                const auto pair = [&](ScriptObject* what) {
                    ScriptObject& made = New(u"OurGameAI.PairNameObject");
                    Field<ScriptName>(m, made, u"m_First") = Field<ScriptName>(m, command, u"m_CommandName");
                    Field<ScriptObject*>(m, made, u"m_Second") = what;
                    return &made;
                };
                if (count == 1 && As(m, first, u"OurGameAI.AIAction"))
                    return pair(first);
                ScriptObject& list = New(u"OurGameAI.UtilArrayOfObjects");
                ScriptObject* const made = pair(&list);
                bool fits = true;
                for (int32_t i = 0; i < count; i++)
                    if (ScriptObject* const one = As(m, i == 0 ? first : Build(At(Boxes(box), i), places), u"OurGameAI.AICheckState"))
                        Append(m, list, u"m_Array", one);
                    else
                        fits = false;
                return fits ? made : nullptr;
            }

            // The layer that knows what each command does. 82A7DDF8
            ScriptObject* BuildActions(ScriptObject& box, ScriptObject& pattern, const Places& places)
            {
                constexpr const char16_t *kSimple = u"OurGameAI.AIActionLayerSimpleMapping", *kComplex = u"OurGameAI.AIActionLayerComplexMapping";
                const int32_t count = Boxes(box).count;
                if (count == 0)
                    return nullptr;
                std::vector<ScriptObject*> pairs;
                bool fits = true;
                for (int32_t i = 0; i < count; i++)
                {
                    ScriptObject* const one = Build(At(Boxes(box), i), places);
                    if (As(m, one, u"OurGameAI.PairNameObject"))
                        pairs.push_back(one);
                    else if (As(m, one, u"OurGameAI.UtilArrayOfObjects"))
                        Each(m, *one, u"m_Array", [&](ScriptObject& pair) { pairs.push_back(&pair); });
                    else if (As(m, one, u"OurGameAI.AIActionLayer"))
                    {
                        ScriptObject& pair = New(u"OurGameAI.PairNameObject");
                        Field<ScriptName>(m, pair, u"m_First") = m.NameFrom(u"ActionSublayer");
                        Field<ScriptObject*>(m, pair, u"m_Second") = one;
                        pairs.push_back(&pair);
                    }
                    else
                        fits = false;
                }
                if (!fits)
                    return nullptr;
                ScriptObject& layer = The(m, Copy(pattern));
                const bool simple = Is(m, layer, kSimple);
                if (!simple && !Is(m, layer, kComplex))
                    return nullptr;
                const char16_t* const values = simple ? u"m_ActionBackUp" : u"m_StateBackUp";
                const auto add = [&](ScriptName name, ScriptObject* what) { Append(m, layer, u"m_CommandBackUp", name), Append(m, layer, values, what); }; // 82A7A228
                for (ScriptObject* pair : pairs)
                {
                    const ScriptName name = Field<ScriptName>(m, *pair, u"m_First");
                    ScriptObject* const what = Field<ScriptObject*>(m, *pair, u"m_Second");
                    if (ScriptObject* const action = As(m, what, u"OurGameAI.AIAction"); action && simple)
                        add(name, action);
                    else if (action)
                    {
                        ScriptObject& always = New(u"OurGameAI.AICheckState");
                        Field<ScriptObject*>(m, always, u"m_MyAction") = action;
                        ScriptObject& list = New(u"OurGameAI.UtilArrayOfObjects");
                        Append(m, list, u"m_Array", &always);
                        add(name, &list);
                    }
                    else if (!simple && As(m, what, u"OurGameAI.UtilArrayOfObjects"))
                        add(name, what);
                    else if (ScriptObject* const other = As(m, what, simple ? kSimple : kComplex)) // 82A7AA00
                    {
                        const ScriptArray &names = Field<ScriptArray>(m, *other, u"m_CommandBackUp"), &all = Field<ScriptArray>(m, *other, values);
                        for (int32_t i = 0; i < names.count; i++)
                            Append(m, layer, u"m_CommandBackUp", reinterpret_cast<const ScriptName*>(names.data)[i]);
                        for (int32_t i = 0; i < all.count; i++)
                            Append(m, layer, values, At(all, i));
                    }
                    else
                        fits = false;
                }
                return fits ? &layer : nullptr;
            }

            // Another plan, whose open places get what is below this box. 82A7EBD0
            ScriptObject* BuildOther(ScriptObject& box, ScriptObject& reference, const Places& places)
            {
                ScriptObject* const other = As(m, Field<ScriptObject*>(m, reference, u"m_ReferencedObject"), u"OurGameAI.AISingleMonsterResource");
                ScriptObject* const root = other ? Field<ScriptObject*>(m, *other, u"m_EditorSpecificData") : nullptr;
                if (!root)
                    return nullptr;
                const ScriptArray& names = Field<ScriptArray>(m, reference, u"m_ConnectionSubnodeNames");
                const auto name = [&](int32_t i) { return reinterpret_cast<const ScriptName*>(names.data)[i]; };
                bool fits = names.count >= Boxes(box).count;
                const int32_t count = std::min(names.count, Boxes(box).count);
                Places inner = places;
                for (int32_t i = 0; i < count; i++)
                    fits &= !places.contains(name(i)), inner[name(i)] = At(Boxes(box), i);
                ScriptObject* const made = Build(root, inner);
                for (int32_t i = 0; i < count; i++)
                    m_used.erase(name(i));
                if (Field<bool>(m, reference, u"m_AllSubnodesMatchedRequired"))
                    for (const ScriptName used : m_used)
                        fits &= places.contains(used);
                return fits ? made : nullptr;
            }

            // An open place: what the plan above has for it, or else what it has itself, or else a usual thing of its class. 82A7F100
            ScriptObject* BuildPlace(ScriptObject& box, ScriptObject& place, const Places& places)
            {
                const ScriptName name = Field<ScriptName>(m, place, u"m_SubnodeName");
                if (name == ScriptName{} || (!Field<bool>(m, place, u"m_CanBeUsedMultipleTimesRequired") && m_used.contains(name)))
                    return nullptr;
                if (const auto given = places.find(name); given != places.end())
                {
                    m_used.insert(name);
                    return Build(given->second, places);
                }
                if (Boxes(box).count == 1)
                    return Build(At(Boxes(box), 0), places);
                m_used.insert(name);
                ScriptObject* const cls = m.Use(Field<ScriptObject*>(m, place, u"m_SubnodeType"));
                if (!cls)
                    throw ScriptError("an open place of a plan without a class");
                return m.MakeObject(cls->stored, m_state.transient, {}, nullptr);
            }

            ScriptMachine& m;
            EngineState& m_state;
            std::set<ScriptName> m_used; // the open places that got something
        };

        // ---- What services do when they begin ----

        ScriptObject& MindOf(ScriptMachine& m, ScriptObject& part) { return Needed(m, part, u"m_BrainWrapper"); }
        ScriptObject& BridgeOf(ScriptMachine& m, ScriptObject& part) { return The(m, As(m, Field<ScriptObject*>(m, MindOf(m, part), u"m_Bridge"), u"SHGame.SHAIGameSpecificBridge")); } // 82D060D8

        // 82CE6440: something that a person is to do, and the request that is over when it is done
        void Undertake(ScriptMachine& m, EngineState& state, ScriptObject& resources, ScriptObject& person, ScriptObject& request, ScriptObject& action)
        {
            ScriptObject& both = MakeThought(m, state, u"SHGameAI.SHAIUtilRequestActionProxy");
            Field<ScriptObject*>(m, both, u"m_AIRequest") = &request, Field<ScriptObject*>(m, both, u"m_PawnAction") = &action;
            Field<uint8_t>(m, both, u"m_ActionStatusInLastTick") = 0;
            Field<float>(m, both, u"m_ExecutionTime") = Field<float>(m, The(m, WorldInfo(state)), u"TimeSeconds"); // function 364, 82CE6540
            Append(m, resources, u"m_Proxies", &both);
            Append(m, person, u"m_NewActions", &action); // function 1228, 82C1EA70
        }

        void BeginResources(ScriptMachine& m, EngineState& state, ScriptObject& service) // 82CE6AC8
        {
            ScriptObject& bridge = BridgeOf(m, service);
            if (As(m, Field<ScriptObject*>(m, bridge, u"m_Controller"), u"SHGame.SHPlayerController")) // everybody is to know who is played now
            {
                ScriptObject* const known = As(m, AgentOf(m, state, As(m, Field<ScriptObject*>(m, bridge, u"m_Pawn"), u"SHGame.SHPlayerPawn")), u"SHGameAI.AIAgentPawn"); // 82B12628, 82B1F580
                ScriptObject& remembered = MemoryRequest(m, state, m.NameFrom(u"AI_Player"), known);
                ScriptObject& news = MakeThought(m, state, u"SHGameAI.SHAIServiceRequestExternal"); // 82D033F0
                Field<ScriptObject*>(m, news, u"m_RequestToPass") = &remembered, Field<ScriptObject*>(m, news, u"m_Target") = nullptr;
                PassToService(m, MindOf(m, service), news); // function 304, 82A75840
            }
            ScriptObject& person = The(m, As(m, Field<ScriptObject*>(m, bridge, u"m_Pawn"), u"SHGame.SHPawn"));
            if (Field<bool>(m, service, u"m_AcquireDodgeInformationRequired")) // where they could step aside
            {
                ScriptObject& dodge = The(m, m.MakeObject(m.Program().Find(u"SHGame.PawnActionDodge"), state.transient, {}, nullptr));
                ScriptObject& request = MakeThought(m, state, u"OurGameAI.AIRequestCommand");
                Field<bool>(m, dodge, u"bDodgeRequest") = true;
                Undertake(m, state, service, person, request, dodge);
            }
            ScriptArray& speeds = Field<ScriptArray>(m, service, u"m_Speeds");
            const auto put = [&](std::vector<float> all) {
                ResizeArray(ElementOf(m, service, u"m_Speeds"), speeds, 0), ResizeArray(ElementOf(m, service, u"m_Speeds"), speeds, int32_t(all.size()));
                std::copy(all.begin(), all.end(), reinterpret_cast<float*>(speeds.data));
            };
            if (ScriptObject* const mesh = As(m, Field<ScriptObject*>(m, person, u"Mesh"), u"SHGame.SHAnimSkelMeshComponent"))
                put(SpeedsOfGaits(m, state, *mesh));
            if (speeds.count == 0 || double(reinterpret_cast<const float*>(speeds.data)[speeds.count - 1]) < 0.0001)
                put({ Field<float>(m, person, u"GroundSpeed") });
        }

        void BeginNavigation(ScriptMachine& m, ScriptObject& service) // 82CFA260
        {
            ScriptObject& person = Needed(m, BridgeOf(m, service), u"m_Pawn");
            const ScriptArray& rules = Field<ScriptArray>(m, service, u"m_PathConstraints");
            for (int32_t i = 0; i < rules.count; i++)
                if (At(rules, i))
                    Append(m, person, u"m_PathConstraints", At(rules, i));
            Field<bool>(m, person, u"bModifyReachSpecCost") = rules.count > 0;
        }

        void BeginStateService(ScriptMachine& m, EngineState& state, ScriptObject& service) // 82D10088
        {
            Field<ScriptObject*>(m, service, u"m_Me") = As(m, AgentOf(m, state, Field<ScriptObject*>(m, BridgeOf(m, service), u"m_Pawn")), u"SHGameAI.AIAgentPawn");
            ScriptObject& memory = The(m, As(m, ServiceOf(m, Needed(m, MindOf(m, service), u"m_Services"), u"Memory"), u"SHGameAI.SHAIServiceMemory")); // 82C03C70
            for (const char16_t* name : { u"AI_StaminaRunPercentage", u"AI_StaminaCombatPercentage" })
            {
                ScriptObject& number = MakeThought(m, state, u"SHGameAI.SHAIHolderFloat"); // 82C1EB70
                Field<float>(m, number, u"m_Value") = 100.0f;
                KeepInMind(m, state, memory, m.NameFrom(name), &number);
            }
        }
    }

    ScriptObject* BuildMind(ScriptMachine& m, EngineState& state, ScriptObject& person)
    {
        ScriptObject* const plan = m.Use(Field<ScriptObject*>(m, person, u"m_BrainTemplate"));
        return plan ? BuildPlan(m, state, *plan) : nullptr;
    }

    ScriptObject* BuildPlan(ScriptMachine& m, EngineState& state, ScriptObject& plan)
    {
        return As(m, BuildPart(m, state, plan), u"OurGameAI.AIBrainWrapper");
    }
    ScriptObject* BuildPart(ScriptMachine& m, EngineState& state, ScriptObject& resource)
    {
        ScriptObject* const root = Field<ScriptObject*>(m, resource, u"m_EditorSpecificData");
        return root ? Builder(m, state).Build(root, {}) : nullptr;
    }

    void InitMind(ScriptMachine& m, ScriptObject& mind, ScriptObject* bridge)
    {
        Field<ScriptObject*>(m, mind, u"m_Bridge") = bridge;
        ScriptObject &brain = Needed(m, mind, u"m_Brain"), &services = Needed(m, mind, u"m_Services");
        Field<ScriptObject*>(m, brain, u"m_ServiceLayer") = &services;
        JoinMind(m, services, &mind);
        JoinMind(m, brain, &mind);
        Field<uint8_t>(m, mind, u"m_Status") = kBegins;
    }

    void StartMind(ScriptMachine& m, EngineState& state, ScriptObject& mind)
    {
        Field<uint8_t>(m, mind, u"m_Status") = kGoesOn;
        for (const char16_t* part : { u"m_Services", u"m_Brain" })
            ReplaceSettings(m, Needed(m, mind, part)), BeginThought(m, state, Needed(m, mind, part));
    }

    bool IsComplete(ScriptMachine& m, ScriptObject& part)
    {
        const auto has = [&](const char16_t* variable) { return Field<ScriptObject*>(m, part, variable) != nullptr; };
        const auto any = [&](std::initializer_list<const char16_t*> flags) {
            for (const char16_t* flag : flags)
                if (Field<bool>(m, part, flag))
                    return true;
            return false;
        };
        const auto complete = [&](const char16_t* variable) { return has(variable) && IsComplete(m, Needed(m, part, variable)); };
        const auto just = [&](std::initializer_list<const char16_t*> classes) { return IsJustAny(m, part, classes); };
        if (just({ u"OurGameAICommon.AIStateAnd", u"OurGameAICommon.AIStateOr", u"OurGameAICommon.AIStateIsInStateForTimePeriod", u"OurGameAICommon.AIStateLimitedValidity",
                u"OurGameAICommon.AIStateLimitedValidityInTime", u"SHGameAI.SHAIStateClause" })) // 82AB5DB8
        {
            const ScriptArray& parts = Field<ScriptArray>(m, part, u"m_MyStates");
            for (int32_t i = 0; i < parts.count; i++)
                if (!At(parts, i) || !IsComplete(m, *At(parts, i)))
                    return false;
            return parts.count > 0;
        }
        if (just({ u"SHGameAI.SHAIStateAreInAssociatedSpheresOfInfluence" })) // 82CEE310
            return has(u"m_MySphereOfInfluence") && has(u"m_EnemySphereOfInfluence");
        if (just({ u"SHGameAI.SHAIStateAreInTheSameSphereOfInfluence", u"SHGameAI.SHAIStateEnemyIsInMySphereOfInfluence", u"SHGameAI.SHAIStateEnemyIsInSphereOfInfluence",
                u"SHGameAI.SHAIStateIsInSphereOfInfluence" })) // 82CF1970
            return has(u"m_SphereOfInfluence");
        if (just({ u"SHGameAI.SHAIStateBasedOn" }))
            return has(u"m_BaseType");
        if (just({ u"SHGameAI.SHAIStateEnemyState" }))
            return has(u"m_DesireToCheck");
        if (just({ u"SHGameAI.SHAIStateCamera" })) // 82CEE750
            return has(u"m_CameraMode");
        if (just({ u"SHGameAI.SHAIStateInventory" })) // 82CF12B8
            return complete(u"m_ItemType");
        if (just({ u"SHGameAI.SHAIStateIsAtacking" })) // 82CF16A0
            return any({ u"m_Melee", u"m_Special", u"m_Fire", u"m_Throw" });
        if (just({ u"SHGameAI.SHAIStateHasWeapon" })) // 82CF4A38
            return any({ u"m_Melee", u"m_Fire", u"m_Throw" });
        if (just({ u"SHGameAI.SHAIStateLocomotion" })) // 82CF1F58
        {
            ScriptObject* const style = m.Use(Field<ScriptObject*>(m, part, u"m_LocomotionStyleType"));
            return style && m.Program().IsA(style->stored, m.Program().Find(u"SHGame.LocomotionStyle"));
        }
        if (just({ u"SHGameAI.SHAIStateMemTypedAgentPresent" })) // 82CF2670
            return any({ u"m_MeAsAgentTestRequired" }) || complete(u"m_SupportedObject");
        if (just({ u"SHGameAI.SHAIStateMemTypedDataCompare_Float" })) // 82CF2808
            return !(Field<ScriptName>(m, part, u"m_MemRec") == ScriptName{});
        if (just({ u"SHGameAI.AIActorTypeDirect", u"SHGameAI.AIActorTypeDirectObject" })) // 82CB8608
        {
            const ScriptArray& classes = Field<ScriptArray>(m, part, Is(m, part, u"SHGameAI.AIActorTypeDirect") ? u"m_ActorType" : u"m_ObjectType");
            for (int32_t i = 0; i < classes.count; i++)
                if (!At(classes, i))
                    return false;
            return true;
        }
        if (just({ u"SHGameAI.AIActorTypePawn" })) // 82CB9178
            return !has(u"m_State") || complete(u"m_State");
        if (just({ u"SHGameAI.AIActorTypeInMySphere" })) // 82CB8C78
            return has(u"m_SphereOfInfluence");
        if (just({ u"SHGameAI.AIActorTypeInVolume" })) // 82CB8DE0
            return complete(u"m_SupportedVolumes");
        if (just({ u"SHGameAI.AIActorTypeIndirect" })) // 82CB88A0
        {
            const ScriptArray& tests = Field<ScriptArray>(m, part, u"m_SubTest");
            for (int32_t i = 0; i < tests.count; i++)
                if (ScriptObject* const test = m.Use(At(tests, i)); !test || !IsComplete(m, *test))
                    return false;
            return true;
        }
        return true; // 82A84CA8
    }

    namespace
    {
        // A condition that lacks something is left out, and then there is none
        void JoinIfComplete(ScriptMachine& m, ScriptObject*& condition, ScriptObject* mind)
        {
            if (condition && IsComplete(m, *m.Use(condition)))
                JoinMind(m, *condition, mind, nullptr);
            else
                condition = nullptr;
        }

        // Function 340 of what decides a contest: 82C94178, 82CC5FF8, 82CC62E8, 82CC60F0
        void JoinDecision(ScriptMachine& m, ScriptObject& decision, ScriptObject& mind, ScriptObject& contest, ScriptObject& film)
        {
            Field<ScriptObject*>(m, decision, u"m_Contest") = &contest, Field<ScriptObject*>(m, decision, u"m_Animation") = &film;
            if (Is(m, decision, u"SHGameAI.SHAIBehaviourPlayerContestConditionActualIntensity"))
                Each(m, decision, u"m_IntensityConversion", [&](ScriptObject& one) { JoinMind(m, one, &mind); });
            else if (Is(m, decision, u"SHGameAI.SHAIBehaviourPlayerContestConditionClause"))
                Each(m, decision, u"m_Conditions", [&](ScriptObject& one) { JoinMind(m, one, &mind), JoinDecision(m, one, mind, contest, film); });
            else if (Is(m, decision, u"SHGameAI.SHAIBehaviourPlayerContestConditionAIState"))
                JoinIfComplete(m, Field<ScriptObject*>(m, decision, u"m_State"), &mind);
        }

        // 82CC4EC8: who presses fastest, how it looks, and what decides it
        void JoinContest(ScriptMachine& m, ScriptObject& part, ScriptObject& mind)
        {
            ScriptObject& contest = Needed(m, part, u"m_Contest");
            JoinMind(m, contest, &mind);
            ScriptObject& film = Needed(m, part, u"m_Animation");
            Field<ScriptObject*>(m, contest, u"m_Animation") = &film;
            JoinMind(m, film, &mind); // its function 336, 82C93298
            Field<ScriptObject*>(m, film, u"m_Contest") = &contest;
            const ScriptArray& others = Field<ScriptArray>(m, part, u"m_OtherActors");
            for (int32_t i = 0; i < others.count; i++)
                Append(m, film, u"m_OtherActors", At(others, i));
            for (const char16_t* kind : { u"Blend2NonLooped", u"Blend2Looped", u"Speed", u"SpeedLooped", u"VirtualProgress" }) // 82CC53B0, 82CC5178, 82CC5868, 82CC5C50
                if (IsJustAny(m, film, { (std::u16string(u"SHGameAI.SHAIBehaviourPlayerContestAnimate") + kind).c_str() }))
                    Each(m, film, u"m_IntensityToProgressConversion", [&](ScriptObject& one) { JoinMind(m, one, &mind); });
            Field<ScriptObject*>(m, film, u"m_Instigator") = Field<ScriptObject*>(m, part, u"m_Instigator");
            for (const char16_t* list : { u"m_ContestWinningCondition", u"m_ContestLoosingCondition", u"m_ContestCancelCondition" })
                Each(m, part, list, [&](ScriptObject& one) { JoinMind(m, one, &mind), JoinDecision(m, one, mind, contest, film); });
        }
    }

    void JoinMind(ScriptMachine& m, ScriptObject& part, ScriptObject* mind, ScriptObject* holder)
    {
        const auto join = [&](ScriptObject& below) { JoinMind(m, below, mind); };
        const auto ask = [&](ScriptObject& condition) { JoinMind(m, condition, mind, holder); };
        const auto is = [&](const char16_t* cls) { return Is(m, part, cls); };
        const auto just = [&](std::initializer_list<const char16_t*> classes) { return IsJustAny(m, part, classes); };
        ReplaceSettings(m, part);
        if (is(u"OurGameAI.AICheckState")) // 82A7ADE8
            return Each(m, part, u"m_MyStates", ask);
        if (is(u"OurGameAI.AIServiceLayerSimple")) // 82A7AFA0
        {
            Each(m, part, u"m_ServiceBackup", join);
            Field<uint8_t>(m, part, u"m_Status") = kBegins;
            return;
        }
        if (just({ u"SHGameAI.SHAIBehaviourFSM", u"SHGameAI.SHAIBehaviourFSMTest" })) // 82CD0240
            throw NotWritten("how a mind gets " + KindOf(m, part));
        Field<ScriptObject*>(m, part, u"m_BrainWrapper") = mind; // 82C94168
        if (just({ u"SHGameAI.AIActorTypeIndirect" })) // 82CB8AB8
            return Each(m, part, u"m_SubTest", join);
        if (!is(u"OurGameAI.AIBaseLivingObject")) // 82A75890
            return;
        Field<uint8_t>(m, part, u"m_Status") = kBegins;
        if (is(u"OurGameAI.AIBrain")) // 82A78F40
            for (const char16_t* layer : { u"m_ActionLayer", u"m_TacticalLayer", u"m_StrategicLayer" })
                join(Needed(m, part, layer));
        else if (is(u"OurGameAI.AITacticalLayerSimple")) // 82A79F40
            join(Needed(m, part, u"m_MainBehaviour"));
        else if (is(u"OurGameAI.AIActionLayerComplexMapping")) // 82A7A2A0
            Each(m, part, u"m_StateBackUp", [&](ScriptObject& list) { Each(m, list, u"m_Array", join); });
        else if (is(u"SHGameAI.SHAIServiceNavigation")) // 82CFA180
        {
            if (ScriptObject* const way = Field<bool>(m, part, u"m_UseCustomPathFinding") ? Field<ScriptObject*>(m, part, u"m_CustomAlgorithm") : nullptr)
                join(The(m, way));
            const Vector size = ActorExtent(m, Needed(m, BridgeOf(m, part), u"m_Pawn"));
            Field<Vector>(m, part, u"m_RealPawnExtent") = Field<Vector>(m, part, u"m_ExtentForPathFinding") = size;
            if (const float height = Field<float>(m, part, u"m_ZExtentForPathFindingOverride"); !(height < 0.0f))
                Field<Vector>(m, part, u"m_ExtentForPathFinding").z = height;
        }
        else if (is(u"OurGameAI.AIServiceState")) // 82A7B658
            Field<float>(m, part, u"m_Time") = Field<float>(m, part, u"m_HealthPercentage") = 0.0f;
        else if (is(u"SHGameAI.SHAIServicePathFollowingSteering2")) // 82CFECC0
            Each(m, part, u"m_SteeringBehaviours", join);
        else if (is(u"SHGameAI.SHAIServicePathFollowingSteering")) // 82CFDAE8
            Each(m, part, u"m_SteeringBehaviours", join);
        else if (is(u"SHGameAI.SHAIServiceResources")) // 82CE21C8
        {
            Field<int32_t>(m, part, u"m_LastActiveActionNumber") = 0;
            if (is(u"SHGameAI.SHAIServiceResourcesPlayer")) // 82CECE70. The original also puts some of its variables in a table under their names.
            {
                for (const char16_t* name : { u"m_AutoTargetedEntities", u"m_AutoTargetedEntitiesFinishing", u"m_AutoTargetedEntitiesBlock", u"m_AutoTargetedEntitiesFireAndThrow", u"m_AutoTargetedEntitiesBlindFireAndThrow" })
                    if (ScriptObject* const kind = m.Use(Field<ScriptObject*>(m, part, name)))
                        join(*kind);
                ScriptObject* const controller = As(m, Field<ScriptObject*>(m, BridgeOf(m, part), u"m_Controller"), u"SHGame.SHPlayerController");
                if (ScriptObject* const mark = controller ? m.Use(Field<ScriptObject*>(m, *controller, u"m_Crosshair")) : nullptr)
                    ChooseCrosshair(m, *mark, Field<ScriptName>(m, part, u"m_CrosshairID"));
            }
        }
        else if (is(u"SHGameAI.SHAIBehaviourPlayerContest")) // 82CC4EC8
            JoinContest(m, part, *mind);
        else if (is(u"SHGameAI.SHAIBehaviourDoor")) // 82CBC9F0
            for (const char16_t* name : { u"m_StopPeekingState", u"m_FastOpenState" })
                JoinIfComplete(m, Field<ScriptObject*>(m, part, name), mind);
        else if (is(u"SHGameAI.SHAIBehaviourPlayerCustomizable2") || is(u"SHGameAI.SHAIActionFollowPathComplex")) // 82CC7680, 82CB9D00
        {
            const char16_t* const list = is(u"SHGameAI.SHAIActionFollowPathComplex") ? u"m_SpecialActions" : u"m_Setting";
            for (int32_t i = 0; i < Field<ScriptArray>(m, part, list).count; i++)
                JoinIfComplete(m, InList(m, part, list, Field<ScriptArray>(m, part, list), i).Get<ScriptObject*>(u"m_State"), mind);
        }
        else if (is(u"SHGameAI.SHAIBehaviourShadeClose")) // 82CD8950
            for (const char16_t* list : { u"m_FunctionAppliedOnDistance", u"m_FunctionAppliedOnDistanceForGameSpeed", u"m_FunctionAppliedOnHealthPercentage", u"m_FunctionAppliedOnDistanceForDrainingPerSecond" })
                Each(m, part, list, join);
        else if (is(u"OurGameAI.AIBehaviourBehaviourHolder")) // 82A7B840
            Each(m, part, u"m_SubBehaviours", join);
        else if (is(u"OurGameAI.AIBehaviourDesireHolder") || is(u"OurGameAI.AIDesireComposite")) // 82A7BD20, 82A792F0
            Each(m, part, u"m_SubDesires", join);
        else if (is(u"OurGameAI.AIDesireSimple")) // 82A79578
            join(Needed(m, part, u"m_AssociatedBehaviour"));
        else if (is(u"OurGameAI.AIDesireEnvelope")) // 82A79730, 82A79BB0
        {
            join(Needed(m, part, u"m_InnerDesire"));
            if (just({ u"OurGameAI.AIDesireEnvelopeIsInState", u"OurGameAICommon.AIDesireEnvelopePreffereIf" }))
                Each(m, part, u"m_MyStates", [&](ScriptObject& condition) { JoinMind(m, condition, mind, &part); });
        }
        else if (just({ u"OurGameAICommon.AIStateIsBehaviourActive", u"SHGameAI.SHAIStateReserveEnemy" })) // 82CF40B8
            Field<ScriptObject*>(m, part, u"m_ParentDesire") = holder;
        else if (is(u"SHGameAI.SHAIStateNoCollisionTowardEnemy")) // 82CF2F98, 82CF2DE8: what its lists of flags come to
        {
            ReplaceSettings(m, part);
            const auto flags = [&](const char16_t* list) {
                constexpr uint32_t kSeveral[]{ 8347, 8339, 8326, 8351, 8383, 8415 };
                const ScriptArray& all = Field<ScriptArray>(m, part, list);
                uint32_t both = 0;
                for (int32_t i = 0; i < all.count; i++)
                    if (const uint8_t one = reinterpret_cast<const uint8_t*>(all.data)[i]; one < 22)
                        both |= 1u << one;
                    else if (one < 22 + std::size(kSeveral))
                        both |= kSeveral[one - 22];
                return both;
            };
            Field<int32_t>(m, part, u"m_PreprocessedFlags") = int32_t(((flags(u"m_1AddTraceFlags") & ~flags(u"m_2RemoveTraceFlags")) | flags(u"m_3AddTraceFlags")) & ~flags(u"m_4RemoveTraceFlags"));
        }
        else if (just({ u"OurGameAICommon.AIStateAnd", u"OurGameAICommon.AIStateOr", u"OurGameAICommon.AIStateIsInStateForTimePeriod", u"OurGameAICommon.AIStateLimitedValidity",
                     u"OurGameAICommon.AIStateLimitedValidityInTime", u"SHGameAI.SHAIStateClause" })) // 82CEECB0
            Each(m, part, u"m_MyStates", ask);
    }

    bool BeginPart(ScriptMachine& m, EngineState& state, ScriptObject& part)
    {
        const auto begin = [&](ScriptObject& below) { ReplaceSettings(m, below), BeginThought(m, state, below); };
        const auto just = [&](std::initializer_list<const char16_t*> classes) { return IsJustAny(m, part, classes); };
        const auto goes_on = [&] { Field<uint8_t>(m, part, u"m_Status") = kGoesOn; };
        if (just({ u"OurGameAI.AIServiceLayerSimple" })) // 82A7B088
            goes_on(), Each(m, part, u"m_ServiceBackup", begin);
        else if (just({ u"OurGameAI.AIBrain" })) // 82A78FD0
        {
            goes_on();
            for (const char16_t* layer : { u"m_ActionLayer", u"m_TacticalLayer", u"m_StrategicLayer" })
                begin(Needed(m, part, layer));
        }
        else if (just({ u"OurGameAI.AITacticalLayerSimple" })) // 82A79F90
            goes_on(), begin(Needed(m, part, u"m_MainBehaviour"));
        else if (just({ u"OurGameAI.AIActionLayerComplexMapping", u"OurGameAI.AIActionLayerSimpleMapping", u"SHGameAI.AIServiceScriptControl", u"SHGameAI.SHAIGlobalServiceMemory", u"SHGameAI.SHAIGlobalServiceAttackerSelection",
                     u"SHGameAI.SHAIGlobalServiceNavigation", u"SHGameAI.SHAIGlobalServiceSpaceDivision", u"SHGameAI.SHAIServiceDebug", u"SHGameAI.SHAIServiceMemory",
                     u"SHGameAI.SHAIServiceInput", u"SHGameAI.SHAIServiceCollectLocalInformation", u"SHGameAI.SHAIServiceExternalCommunication" })) // 82A776D8
            goes_on();
        else if (just({ u"SHGameAI.SHAIServiceNavigation" }))
            goes_on(), BeginNavigation(m, part);
        else if (just({ u"SHGameAI.SHAIServiceState" }))
            goes_on(), BeginStateService(m, state, part);
        else if (just({ u"SHGameAI.SHAIServicePathFollowingSteering2" })) // 82CFE160
            goes_on(), Field<ScriptObject*>(m, part, u"m_ActualPathRequest") = nullptr;
        else if (just({ u"SHGameAI.SHAIServicePathFollowingSteering" }))
            BeginToSteer(m, state, part);
        else if (Is(m, part, u"SHGameAI.SHAIServiceResources")) // 82CE7CB0
            goes_on(), BeginResources(m, state, part);
        else
            return false;
        return true;
    }

    namespace
    {
        std::vector<std::pair<ScriptName, ScriptObject*>>& KnownTo(ScriptMachine& m, EngineState& state, ScriptObject& memory)
        {
            auto& known = state.memories[&memory];
            if (std::count_if(known.begin(), known.end(), [](const auto& one) { return one.second != nullptr; }) != Field<ScriptArray>(m, memory, u"m_DataStoreBackUp").count)
                throw NotWritten("a memory that began before");
            return known;
        }
        void CountUse(ScriptMachine& m, ScriptObject* one, int32_t by) // 82A82898
        {
            if (one && Is(m, *one, u"OurGameAI.AIBase"))
                Field<int32_t>(m, *one, u"m_ReferencersNumber") += by;
        }
    }

    ScriptObject* KeptInMind(ScriptMachine& m, EngineState& state, ScriptObject& memory, ScriptName name)
    {
        for (const auto& [known, what] : KnownTo(m, state, memory))
            if (known == name)
                return what;
        return nullptr;
    }

    void KeepInMind(ScriptMachine& m, EngineState& state, ScriptObject& memory, ScriptName name, ScriptObject* what)
    {
        auto& known = KnownTo(m, state, memory);
        auto one = std::find_if(known.begin(), known.end(), [&](const auto& k) { return k.first == name; });
        if (one != known.end() && one->second)
        {
            const ScriptArray& all = Field<ScriptArray>(m, memory, u"m_DataStoreBackUp");
            int32_t i = 0;
            while (i < all.count && At(all, i) != one->second)
                i++;
            if (i == all.count)
                throw ScriptError("something in a memory that is not there");
            reinterpret_cast<ScriptObject**>(all.data)[i] = At(all, all.count - 1);
            RemoveFromArray(ElementOf(m, memory, u"m_DataStoreBackUp"), Field<ScriptArray>(m, memory, u"m_DataStoreBackUp"), all.count - 1, 1);
            CountUse(m, one->second, -1);
        }
        CountUse(m, what, 1);
        if (what)
            Native::Steps::Append(m, memory, u"m_DataStoreBackUp", what);
        if (one != known.end())
            one->second = what; // the name stays, even for nothing
        else
            known.emplace_back(name, what);
    }

    void ForgetAll(ScriptMachine& m, EngineState& state, ScriptObject& memory)
    {
        KnownTo(m, state, memory).clear();
        ScriptArray& all = Field<ScriptArray>(m, memory, u"m_DataStoreBackUp");
        for (int32_t i = 0; i < all.count; i++)
            CountUse(m, At(all, i), -1);
        ResizeArray(ElementOf(m, memory, u"m_DataStoreBackUp"), all, 0);
    }

    void RegisterMinds(ScriptMachine& machine, EngineState& state)
    {
        // Such as 82A6C4C0, 82A6FCA8 and 82A707B8: a new thought holds no command, whatever its pattern holds.
        // 82696C40: whatever listens to keys has states from the start.
        machine.construct = [&m = machine, listens = machine.Program().Find(u"Engine.Interaction"), thought = machine.Program().Find(u"OurGameAI.AIBase"), place = machine.Program().Find(u"OurGameAI.AIUtilities.TAICommand")](ScriptObject& made) {
            if (listens && m.Program().IsA(made.type->id, listens))
                m.StartStates(made);
            if (!place || !thought || !m.Program().IsA(made.type->id, thought))
                return;
            for (const ObjectType* type = made.type; type; type = type->parent)
                for (const ObjectVariable& v : type->variables)
                    if (v.type == VariableType::Structure && v.structure->id == place)
                    {
                        const CommandPlace held(Members(m, *v.structure, made.data + v.offset));
                        held.command = nullptr, held.status = CommandStatus::New, held.counts = false;
                    }
        };
        machine.Register(u"SHGame.SHAIGameSpecificBridge.Initialize", [](NativeCall& call) { // 82C682A8; it also listens for the end of a level and of the game
            ScriptMachine& m = call.machine;
            Field<bool>(m, *call.self, u"m_Initialized") = true;
            Field<ScriptObject*>(m, *call.self, u"m_Controller") = call.Get<ScriptObject*>(0);
            Field<ScriptObject*>(m, *call.self, u"m_Input") = call.Get<ScriptObject*>(1);
            Field<ScriptObject*>(m, *call.self, u"m_Pawn") = call.Get<ScriptObject*>(2);
            Field<float>(m, *call.self, u"m_DeltaTime") = 0.0f;
        });
        machine.Register(u"SHGame.SHAIGameSpecificBridge.SetDeltaTime", [](NativeCall& call) { // 82C68370
            const float seconds = call.Get<float>(0);
            Field<float>(call.machine, *call.self, u"m_DeltaTime") = seconds < 0.001f ? 0.001f : seconds < 0.2f ? seconds : 0.2f;
        });
        machine.Register(u"SHGame.SHAIGameSpecificBridge.Deinitialize", [](NativeCall& call) { // 82C68350
            ScriptMachine& m = call.machine;
            Field<bool>(m, *call.self, u"m_Initialized") = false;
            for (const char16_t* name : { u"m_Controller", u"m_Input", u"m_Pawn" })
                Field<ScriptObject*>(m, *call.self, name) = nullptr;
        });
        machine.Register(u"SHGame.SHPawn.CreateBrainWrapperNative", [&state](NativeCall& call) { call.Return(BuildMind(call.machine, state, *call.self)); });
        machine.Register(u"OurGameAI.AIBrainWrapper.Initialize", [](NativeCall& call) { InitMind(call.machine, *call.self, call.Get<ScriptObject*>(0)); });
        machine.Register(u"OurGameAI.AIBrainWrapper.Process", [&state](NativeCall& call) { // 824594F8, function 328
            if (Is(call.machine, *call.self, u"SHGameAI.SHAIManager"))
                Think(call.machine, state, *call.self);
            else
                TickMind(call.machine, state, *call.self);
        });
        machine.Register(u"OurGameAI.AIBrainWrapper.Activate", [&state](NativeCall& call) { StartMind(call.machine, state, *call.self); });
    }
}
