#include "minds.h"

#include "ai_orders.h"
#include "animation_turns.h"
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

        // 82CA1AD8: a memory keeps something under a name, instead of what was there
        void Keep(ScriptMachine& m, EngineState& state, ScriptObject& memory, ScriptName name, ScriptObject* what)
        {
            auto& known = state.memories[&memory];
            const ScriptArray& all = Field<ScriptArray>(m, memory, u"m_DataStoreBackUp");
            if (size_t(all.count) != known.size())
                throw NotWritten("a memory that began before");
            const auto count = [&](ScriptObject* one, int32_t by) {
                if (one && Is(m, *one, u"OurGameAI.AIBase"))
                    Field<int32_t>(m, *one, u"m_ReferencersNumber") += by;
            };
            const auto old = std::find_if(known.begin(), known.end(), [&](const auto& one) { return one.first == name; });
            if (old != known.end())
            {
                int32_t i = 0;
                while (i < all.count && At(all, i) != old->second)
                    i++;
                if (i == all.count)
                    throw ScriptError("something in a memory that is not there");
                reinterpret_cast<ScriptObject**>(all.data)[i] = At(all, all.count - 1);
                RemoveFromArray(ElementOf(m, memory, u"m_DataStoreBackUp"), Field<ScriptArray>(m, memory, u"m_DataStoreBackUp"), all.count - 1, 1);
                count(old->second, -1);
                known.erase(old);
            }
            if (!what)
                throw NotWritten("something that is forgotten");
            count(what, 1);
            Append(m, memory, u"m_DataStoreBackUp", what);
            known.emplace_back(name, what);
        }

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
            if (As(m, Field<ScriptObject*>(m, bridge, u"m_Controller"), u"SHGame.SHPlayerController"))
                throw NotWritten("the mind of a new player");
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
                Keep(m, state, memory, m.NameFrom(name), &number);
            }
        }
    }

    ScriptObject* BuildMind(ScriptMachine& m, EngineState& state, ScriptObject& person)
    {
        ScriptObject* const plan = m.Use(Field<ScriptObject*>(m, person, u"m_BrainTemplate"));
        ScriptObject* const root = plan ? Field<ScriptObject*>(m, *plan, u"m_EditorSpecificData") : nullptr;
        return root ? As(m, Builder(m, state).Build(root, {}), u"OurGameAI.AIBrainWrapper") : nullptr;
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
            const ScriptArray& classes = Field<ScriptArray>(m, part, u"m_ActorType");
            for (int32_t i = 0; i < classes.count; i++)
                if (!At(classes, i))
                    return false;
            return true;
        }
        if (just({ u"SHGameAI.AIActorTypePawn" })) // 82CB9178
            return !has(u"m_State") || complete(u"m_State");
        if (just({ u"SHGameAI.AIActorTypeInMySphere", u"SHGameAI.AIActorTypeInVolume", u"SHGameAI.AIActorTypeIndirect" })) // 82CB8C78, 82CB8DE0, 82CB88A0
            throw NotWritten("whether " + KindOf(m, part) + " is complete");
        return true; // 82A84CA8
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
        if (just({ u"SHGameAI.SHAIBehaviourDoor", u"SHGameAI.SHAIBehaviourFSM", u"SHGameAI.SHAIBehaviourFSMTest", u"SHGameAI.SHAIBehaviourShadeClose", u"SHGameAI.SHAIStateNoCollisionTowardEnemy",
                u"SHGameAI.SHAIServicePathFollowingSteering", u"SHGameAI.SHAIServiceResourcesPlayer", u"SHGameAI.SHAIActionFollowPathComplex", u"OurGameAI.AIActionLayerSimpleMapping" }) ||
            KindOf(m, part).find("SHAIBehaviourPlayer") != std::string::npos)
            throw NotWritten("how a mind gets " + KindOf(m, part));
        Field<ScriptObject*>(m, part, u"m_BrainWrapper") = mind; // 82C94168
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
        else if (is(u"SHGameAI.SHAIServiceResources")) // 82CE21C8
            Field<int32_t>(m, part, u"m_LastActiveActionNumber") = 0;
        else if (is(u"OurGameAI.AIBehaviourBehaviourHolder")) // 82A7B840
            Each(m, part, u"m_SubBehaviours", join);
        else if (is(u"OurGameAI.AIBehaviourDesireHolder") || is(u"OurGameAI.AIDesireComposite")) // 82A7BD20, 82A792F0
            Each(m, part, u"m_SubDesires", join);
        else if (is(u"OurGameAI.AIDesireSimple")) // 82A79578
            join(Needed(m, part, u"m_AssociatedBehaviour"));
        else if (is(u"OurGameAI.AIDesireEnvelope")) // 82A79730, 82A79BB0
        {
            join(Needed(m, part, u"m_InnerDesire"));
            if (just({ u"OurGameAI.AIDesireEnvelopeIsInState", u"OurGameAI.AIDesireEnvelopePreffereIf" }))
                Each(m, part, u"m_MyStates", [&](ScriptObject& condition) { JoinMind(m, condition, mind, &part); });
        }
        else if (just({ u"OurGameAICommon.AIStateIsBehaviourActive", u"SHGameAI.SHAIStateReserveEnemy" })) // 82CF40B8
            Field<ScriptObject*>(m, part, u"m_ParentDesire") = holder;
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
        else if (just({ u"OurGameAI.AIActionLayerComplexMapping", u"OurGameAI.AIActionLayerSimpleMapping", u"SHGameAI.AIServiceScriptControl", u"SHGameAI.SHAIServiceDebug", u"SHGameAI.SHAIServiceMemory",
                     u"SHGameAI.SHAIServiceInput", u"SHGameAI.SHAIServiceCollectLocalInformation", u"SHGameAI.SHAIServiceExternalCommunication" })) // 82A776D8
            goes_on();
        else if (just({ u"SHGameAI.SHAIServiceNavigation" }))
            goes_on(), BeginNavigation(m, part);
        else if (just({ u"SHGameAI.SHAIServiceState" }))
            goes_on(), BeginStateService(m, state, part);
        else if (just({ u"SHGameAI.SHAIServicePathFollowingSteering2" })) // 82CFE160
            goes_on(), Field<ScriptObject*>(m, part, u"m_ActualPathRequest") = nullptr;
        else if (Is(m, part, u"SHGameAI.SHAIServiceResources") && !Is(m, part, u"SHGameAI.SHAIServiceResourcesPlayer")) // 82CE7CB0
            goes_on(), BeginResources(m, state, part);
        else
            return false;
        return true;
    }

    void RegisterMinds(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHAIGameSpecificBridge.Initialize", [](NativeCall& call) { // 82C682A8; it also listens for the end of a level and of the game
            ScriptMachine& m = call.machine;
            Field<bool>(m, *call.self, u"m_Initialized") = true;
            Field<ScriptObject*>(m, *call.self, u"m_Controller") = call.Get<ScriptObject*>(0);
            Field<ScriptObject*>(m, *call.self, u"m_Input") = call.Get<ScriptObject*>(1);
            Field<ScriptObject*>(m, *call.self, u"m_Pawn") = call.Get<ScriptObject*>(2);
            Field<float>(m, *call.self, u"m_DeltaTime") = 0.0f;
        });
        machine.Register(u"SHGame.SHAIGameSpecificBridge.Deinitialize", [](NativeCall& call) { // 82C68350
            ScriptMachine& m = call.machine;
            Field<bool>(m, *call.self, u"m_Initialized") = false;
            for (const char16_t* name : { u"m_Controller", u"m_Input", u"m_Pawn" })
                Field<ScriptObject*>(m, *call.self, name) = nullptr;
        });
        machine.Register(u"SHGame.SHPawn.CreateBrainWrapperNative", [&state](NativeCall& call) { call.Return(BuildMind(call.machine, state, *call.self)); });
        machine.Register(u"OurGameAI.AIBrainWrapper.Initialize", [](NativeCall& call) { // 82A75B48
            ScriptMachine& m = call.machine;
            ScriptObject& mind = *call.self;
            Field<ScriptObject*>(m, mind, u"m_Bridge") = call.Get<ScriptObject*>(0);
            ScriptObject &brain = Needed(m, mind, u"m_Brain"), &services = Needed(m, mind, u"m_Services");
            Field<ScriptObject*>(m, brain, u"m_ServiceLayer") = &services;
            JoinMind(m, services, &mind);
            JoinMind(m, brain, &mind);
            Field<uint8_t>(m, mind, u"m_Status") = kBegins;
        });
        machine.Register(u"OurGameAI.AIBrainWrapper.Activate", [&state](NativeCall& call) { // 82A75C48
            ScriptMachine& m = call.machine;
            Field<uint8_t>(m, *call.self, u"m_Status") = kGoesOn;
            for (const char16_t* part : { u"m_Services", u"m_Brain" })
                ReplaceSettings(m, Needed(m, *call.self, part)), BeginThought(m, state, Needed(m, *call.self, part));
        });
    }
}
