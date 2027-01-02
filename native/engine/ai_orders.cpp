#include "ai_orders.h"
#include "ai_commands.h"
#include "offers.h"
#include "minds.h"
#include "ordered_commands.h"
#include "sequences.h"
#include "thinking.h"

#include <algorithm>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum Status : uint8_t { kWaiting = 0, kDone = 1, kFailed = 2 }; // of a request

        ScriptObject* Manager(ScriptMachine& m, EngineState& state) { return As(m, state.thoughts, u"SHGameAI.SHAIManager"); }

        // 82CD9ED8: whether nobody uses it any longer
        bool IsFree(ScriptMachine& m, ScriptObject& thought)
        {
            constexpr uint8_t kGone = 4;
            if (Is(m, thought, u"OurGameAI.AIBaseLivingObject"))
                return Field<uint8_t>(m, thought, u"m_Status") == kGone;
            return Is(m, thought, u"OurGameAI.AICommand") && Field<int32_t>(m, thought, u"m_ReferencersNumber") == 0;
        }

        // 8236FC10: a used one is as if it had just been made
        void Renew(ScriptMachine& m, ScriptObject& thought, const ScriptObject* pattern)
        {
            ScriptObject* const plain = m.DefaultObject(m.World().Refer(thought.type->id.package, thought.type->id.object));
            m.MakeAgain(thought, pattern ? *pattern : *plain);
            thought.object_template = Field<ScriptObject*>(m, thought, u"ObjectArchetype") = plain; // 8236FCB0, whatever it was made after
            Field<bool>(m, thought, u"m_ReferenceCountingEnabled") = true;
        }

        ScriptObject* Controller(ScriptMachine& m, ScriptObject* target)
        {
            if (target && Is(m, *target, u"Engine.Pawn"))
                target = Field<ScriptObject*>(m, *target, u"Controller");
            return target && m.Program().Implements(m.Use(target)->type->id, m.Program().Find(u"SHGame.SHCommonAIControllerInterface")) ? target : nullptr;
        }

        ScriptObject* PersonOf(ScriptMachine& m, ScriptObject* target)
        {
            if (target && Is(m, *target, u"Engine.Controller"))
                target = Field<ScriptObject*>(m, *target, u"Pawn");
            return As(m, target, u"SHGame.SHPawn");
        }

        // From a brain to the service that the request is for. 82A75D78, 82A7AE50, 82CE0958
        void PassOn(ScriptMachine& m, ScriptObject& brain, ScriptObject& request)
        {
            const auto fails = [&] { Field<uint8_t>(m, request, u"m_Status") = kFailed; };
            ScriptObject* const layer = m.Use(Field<ScriptObject*>(m, brain, u"m_Services"));
            if (!layer)
                throw ScriptError("a brain without services");
            ScriptObject& services = *layer;
            if (!Is(m, services, u"OurGameAI.AIServiceLayerSimple"))
                throw NotWritten("other layers of services");
            const ScriptArray& names = Field<ScriptArray>(m, services, u"m_ServiceNameBackup");
            const ScriptArray& all = Field<ScriptArray>(m, services, u"m_ServiceBackup");
            const ScriptName wanted = Field<ScriptName>(m, request, u"m_ServiceID");
            for (int32_t i = 0; i < std::min(names.count, all.count); i++)
                if (reinterpret_cast<const ScriptName*>(names.data)[i] == wanted && At(all, i))
                {
                    ScriptObject& service = *At(all, i);
                    if (Is(m, service, u"SHGameAI.SHAIServiceInput")) // 82CE1D80
                        return Append(m, service, Is(m, request, u"SHGame.SHAIServiceRequestInput") ? u"m_InputRequests" : +u"m_OtherRequests", &request);
                    if (Is(m, service, u"SHGameAI.SHAIServiceMemoryBase")) // 82CF5C20
                        return Append(m, service, u"m_NewRequests", &request);
                    if (Is(m, service, u"SHGameAI.SHAIServiceState")) // 82D11258
                    {
                        if (!Is(m, request, u"SHGameAI.SHAIServiceRequestScriptedInput") && !Is(m, request, u"SHGameAI.SHAIServiceRequestScriptedInputBlend"))
                            return Append(m, service, u"m_NewRequests", &request);
                        ScriptObject*& next = Field<ScriptObject*>(m, service, u"m_ScriptedInputNew");
                        if (next)
                            Field<uint8_t>(m, *next, u"m_Status") = kFailed;
                        next = &request;
                        return;
                    }
                    struct Kind
                    {
                        const char16_t *service, *request; // null for requests of any kind
                        const char16_t* list;
                    };
                    static constexpr Kind kKinds[] = { { u"SHGameAI.AIServiceScriptControl", u"SHGameAI.AIServiceRequestScriptControl", u"m_NewRequests" },
                        { u"SHGameAI.SHAIServiceExternalCommunication", u"SHGameAI.SHAIServiceRequestExternal", u"m_NewRequests" },                // 82CE1488
                        { u"SHGameAI.SHAIServiceCollectLocalInformation", u"SHGameAI.SHAIServiceRequestInformation", u"m_Requests" },             // 82CE1240
                        { u"SHGameAI.SHAIGlobalServiceNavigation", u"SHGameAI.AIRequestPath", u"m_Requests" },                                                       // 82CF8D30
                        { u"SHGameAI.SHAIGlobalServiceSpaceDivision", nullptr, u"m_NewRequests" }, { u"SHGameAI.SHAIGlobalServiceAttackerSelection", nullptr, u"m_NewRequests" }, // 82CF9350, 82CF6490
                        { u"SHGameAI.SHAIGlobalServiceDynamicSpawning", nullptr, u"m_NewRequests" }, { u"SHGameAI.SHAIServiceNavigation", nullptr, u"m_NewRequests" } };           // 82CF7290, 82CFA770
                    for (const Kind& kind : kKinds)
                        if (Is(m, service, kind.service))
                            return kind.request && !Is(m, request, kind.request) ? fails() : Append(m, service, kind.list, &request);
                    return fails(); // 82CFECF8
                }
            fails();
        }

        void Pass(ScriptMachine& m, ScriptObject& controller, ScriptObject& request) // 82C680A0, 82BF7B38
        {
            if (ScriptObject* const brain = m.Use(Field<ScriptObject*>(m, controller, u"m_BrainWrapper")))
                return PassOn(m, *brain, request);
            if (Is(m, request, u"SHGameAI.AIServiceRequestScriptControlCommand"))
                GiveUp(m, CommandPlace(Inside(m, request, u"m_ScriptCommand")));
            Field<uint8_t>(m, request, u"m_Status") = kFailed;
        }

        // What a service is to remember of a person: something under a name, or that there is nothing. 82C1EC18
        ScriptObject& Remembered(ScriptMachine& m, EngineState& state, ScriptName name, ScriptObject* what)
        {
            ScriptObject& request = MakeThought(m, state, u"SHGameAI.SHAIServiceRequestMemoryInsert");
            Field<ScriptName>(m, request, u"m_ServiceID") = m.NameFrom(u"Memory");
            Field<ScriptName>(m, request, u"m_IndexToInsert") = name;
            Field<ScriptObject*>(m, request, u"m_ObjectToInsert") = what;
            return request;
        }

        // 82D0ABD0: the places that a step names; none if it names none
        ScriptObject* PointsOf(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject* person)
        {
            constexpr uint8_t kUsePoint = 1, kOwnAction = 21; // of SHInteractionInterface.E_InteractionID
            const ScriptArray& points = Field<ScriptArray>(m, op, u"m_Points");
            if (points.count <= 0)
                return nullptr;
            std::vector<ScriptObject*> agents;
            for (int32_t i = 0; i < points.count; i++)
            {
                ScriptObject* point = As(m, At(points, i), u"Engine.Actor");
                if (const uint8_t way = !point || !CanBeUsed(m, *point) ? 0 : MayOffer(m, *point, kOwnAction, person) ? kOwnAction : MayOffer(m, *point, kUsePoint, person) ? kUsePoint : 0) // a place where a character does something
                {
                    ScriptObject* const agent = &AgentFor(m, state, point, way, As(m, AgentOf(m, state, person), u"SHGameAI.AIAgentPawn"));
                    if (std::find(agents.begin(), agents.end(), agent) == agents.end())
                        agents.push_back(agent);
                    continue;
                }
                agents.push_back(As(m, AgentOf(m, state, point), u"SHGameAI.AIAgentActor"));
            }
            ScriptObject& list = MakeThought(m, state, u"SHGameAI.UtilArrayOfAgents");
            for (ScriptObject* agent : agents)
                Append(m, list, u"m_Array", agent);
            return &list;
        }

        ScriptObject* AgentOfPerson(ScriptMachine& m, EngineState& state, ScriptObject* person) { return As(m, AgentOf(m, state, person), u"SHGameAI.AIAgentPawn"); }

        struct Ability
        {
            const char16_t* setting; // of the step: 0 leaves the ability, 1 takes it away, 2 says nothing about it
            const char16_t* name;
        };
        constexpr Ability kHuman[] = { { u"m_FireAttacks", u"AI_FireAttacksDisabled" }, { u"m_MeleeAttacks", u"AI_MeleeAttacksDisabled" }, { u"m_ThrowAttacks", u"AI_ThrowAttacksDisabled" },
            { u"m_BarehandAttacks", u"AI_BarehandAttacksDisabled" }, { u"m_AlwaysRun", u"AI_AlwaysRunDisabled" }, { u"m_AlwaysWalk", u"AI_AlwaysWalkDisabled" },
            { u"m_StaminaUnlimited", u"AI_StaminaUnlimitedDisabled" }, { u"m_Strafe", u"AI_StrafeDisabled" }, { u"m_DrainingProhibited", u"AI_DrainingProhibited" }, { u"m_Block", u"AI_BlockDisabled" },
            { u"m_DropProhibited", u"AI_DropDisabled" }, { u"m_JournalProhibited", u"AI_JournalDisabled" }, { u"m_InventoryProhibited", u"AI_InventoryDisabled" } };
        constexpr Ability kMiner[] = { { u"m_CeilingProhibited", u"AI_CeilingProhibited" }, { u"m_FloorProhibited", u"AI_FloorProhibited" },
            { u"m_BatsSpawningProhibited", u"AI_BatsSpawningProhibited" }, { u"m_FrequentJumperProhibited", u"FrequentJumperProhibited" } };
        constexpr Ability kScreamer[] = { { u"m_ScreamingProhibited", u"AI_ScreamingProhibited" }, { u"m_GrabAndBiteProhibited", u"AI_GrabAndBiteProhibited" } };
        constexpr Ability kPrisoner[] = { { u"m_ChargeProhibited", u"ChargeProhibited" }, { u"m_KickContestProhibited", u"KickContestProhibited" },
            { u"m_EarSlapContestProhibited", u"EarSlapProhibited" }, { u"m_StrongestAttacksProhibited", u"StrongestAttacksProhibited" } };
        constexpr Ability kShadowDoll[] = { { u"m_ShadowSpawningProhibited", u"ShadowSpawningProhibited" }, { u"m_TeleportShadowWhenTeleportedProhibited", u"TeleportShadowWhenTeleportedProhibited" } };
        constexpr Ability kGeneral[] = { { u"m_TemporaryFallProhibited", u"TemporaryFallDisabled" } };

        // 82D0AB20: one command that remembers all of them at once
        template <size_t N> ScriptObject* Abilities(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject* person, const Ability (&abilities)[N])
        {
            constexpr uint8_t kEverything = 1; // it has to do all of its commands
            constexpr uint8_t kPriority = 3;
            if (!person)
                return nullptr;
            ScriptObject* agent = AgentOfPerson(m, state, person);
            ScriptObject& together = MakeThought(m, state, u"OurGameAI.AICommandParallel");
            Field<uint8_t>(m, together, u"m_ParallelType") = kEverything;
            for (const Ability& ability : abilities)
            {
                const uint8_t setting = Field<uint8_t>(m, op, ability.setting);
                if (setting == 2)
                    continue;
                ScriptObject& request = Remembered(m, state, m.NameFrom(ability.name), setting == 1 ? agent : nullptr);
                ScriptObject& command = MakeThought(m, state, u"SHGameAI.SHAICommandRequest");
                Field<ScriptObject*>(m, command, u"m_ServiceRequest") = &request;
                Field<uint8_t>(m, command, u"m_TargetType") = 0; // its own person
                AddCommand(m, together, command, false);
            }
            return &RequestFor(m, state, together, kPriority);
        }

        // 82D05878, 82D05760: the character gets a copy of what is set in the step
        ScriptObject& CopyOr(ScriptMachine& m, EngineState& state, ScriptObject* pattern, const char16_t* otherwise)
        {
            return m.Use(pattern) ? MakeThoughtLike(m, state, *pattern) : MakeThought(m, state, otherwise);
        }
        // The middle of 82CDE448 and 82CDE770
        ScriptObject* ScriptedInputFor(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject& data)
        {
            Field<ScriptObject*>(m, data, u"m_Instigator") = AgentOf(m, state, &op);
            const std::u16string others = u"Other Animation Target";
            for (ScriptObject** const value : Objects(m, state, op, &others))
            {
                ScriptObject* actor = As(m, *value, u"Engine.Actor");
                if (ScriptObject* const controller = As(m, actor, u"Engine.Controller"))
                    actor = m.Use(Field<ScriptObject*>(m, *controller, u"Pawn"));
                if (actor)
                    Append(m, data, u"m_OtherActors", As(m, AgentOf(m, state, actor), u"SHGameAI.AIAgentActor"));
            }
            return &Remembered(m, state, m.NameFrom(u"AI_ScriptedInput"), &data);
        }
        // Function 448 of a step with scripted input; nothing if what is set in it makes no sense
        ScriptObject* ScriptedInputData(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            constexpr const char16_t* kBase = u"SHGameAI.SHAIScriptedInputBaseData";
            ScriptObject* const data = m.Use(Field<ScriptObject*>(m, op, u"m_Data"));
            if (Is(m, op, u"SHGameAI.ScriptControl_ScriptedInputFinish")) // 82CDE890
                return &CopyOr(m, state, data, kBase);
            if (!data)
                throw ScriptError("a step with scripted input without what is to happen");
            if (Is(m, op, u"SHGameAI.ScriptControl_ScriptedInputForce")) // 82CDE898
                return Field<ScriptObject*>(m, *data, u"m_SequenceRule") ? &MakeThoughtLike(m, state, *data) : nullptr;
            if (Is(m, op, u"SHGameAI.ScriptControl_ScriptedInputSearchingInRadius")) // 82CDE8B8
            {
                bool right = Field<ScriptObject*>(m, *data, u"m_SequenceRule");
                const ScriptArray& shakes = Field<ScriptArray>(m, *data, u"m_ForceFeedback");
                const auto at = [&](int32_t i) { return InList(m, *data, u"m_ForceFeedback", shakes, i).Get<float>(u"m_Progress"); };
                for (int32_t i = 1; i < shakes.count; i++)
                    right = right && at(i - 1) < at(i);
                return right ? &MakeThoughtLike(m, state, *data) : nullptr;
            }
            ScriptArray& rules = Field<ScriptArray>(m, *data, u"m_SequenceRules"); // 82CDE9B8
            for (int32_t i = rules.count; i-- > 0;)
                if (!At(rules, i))
                    RemoveFromArray(ElementOf(m, *data, u"m_SequenceRules"), rules, i, 1);
            return rules.count > 0 ? &MakeThoughtLike(m, state, *data) : nullptr;
        }
        // 82CDEB80: the older kind, of keys and the animations that they bring
        ScriptObject* KeysRequest(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject& request = MakeThought(m, state, u"SHGameAI.SHAIServiceRequestScriptedInput");
            const auto add = [&](const char16_t* list) {
                ScriptArray& all = Field<ScriptArray>(m, request, list);
                InsertInArray(ElementOf(m, request, list), all, all.count, 1);
                return InList(m, request, list, all, all.count - 1);
            };
            for (const char16_t* list : { u"m_KeyAndAnimations", u"m_SequenceRules" })
            {
                const ScriptArray& from = Field<ScriptArray>(m, op, list);
                for (int32_t i = 0; i < from.count; i++)
                    CopyValue(ElementOf(m, request, list), add(list).Data(), InList(m, op, list, from, i).Data());
            }
            Field<ScriptObject*>(m, request, u"m_Activator") = &op;
            if (Field<ScriptArray>(m, request, u"m_KeyAndAnimations").count <= 0 && Field<ScriptArray>(m, request, u"m_SequenceRules").count <= 0)
                return nullptr;
            constexpr std::pair<const char16_t*, const char16_t*> kEnds[] = { { u"SequencePressedInACorrectWay", u"m_AnimationSuccess" }, { u"SequencePressedInABadWay", u"m_AnimationFail" } };
            for (const auto& [key, which] : kEnds)
            {
                const Members one = add(u"m_KeyAndAnimations"), from = Inside(m, op, which);
                one.Get<ScriptName>(u"m_Key") = m.NameFrom(key);
                for (const char16_t* name : { u"m_Animation", u"m_AnimationIdle" })
                    one.Get<ScriptName>(name) = from.Get<ScriptName>(name);
                for (const char16_t* name : { u"m_AnimationBlendTime", u"m_AnimationEndDelta", u"m_AnimationIdleBlendTime" })
                    one.Get<float>(name) = from.Get<float>(name);
            }
            return &request;
        }

        // Function 440 of a step: what it asks of a person; nothing if it cannot
        ScriptObject* Order(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject* person)
        {
            const auto is = [&](const char16_t* cls) { return Is(m, op, cls); };
            const auto make = [&](const char16_t* cls) -> ScriptObject& { return MakeThought(m, state, cls); };
            const auto about = [&](const char16_t* cls, const char16_t* who, ScriptObject* other) -> ScriptObject* {
                ScriptObject& request = make(cls);
                Field<ScriptObject*>(m, request, who) = other;
                Field<ScriptObject*>(m, request, u"m_AffectedPawn") = nullptr;
                return &request;
            };
            if (is(u"SHGameAI.ScriptControl_TurnAIOff") || is(u"SHGameAI.ScriptControl_TurnAIOn")) // 82CDE428, 82CDE438
            {
                ScriptObject& request = make(u"SHGameAI.AIServiceRequestScriptControlSetAI");
                Field<bool>(m, request, u"m_Value") = is(u"SHGameAI.ScriptControl_TurnAIOn");
                Field<ScriptObject*>(m, request, u"m_AffectedPawn") = nullptr;
                return &request;
            }
            if (is(u"SHGameAI.ScriptControl_SetEnemy")) // 82CDCDB0
            {
                ScriptObject* enemy = PersonOf(m, Field<ScriptObject*>(m, op, u"m_Enemy"));
                if (!enemy)
                    return nullptr;
                if (Field<bool>(m, op, u"m_VisibleImmediatelly"))
                    if (ScriptObject* controller = As(m, Field<ScriptObject*>(m, *m.Use(person), u"Controller"), u"OurGameAI.AIControllerBase"))
                        m.Event(*controller, u"SeePlayer", enemy); // 825B1A20
                return about(u"SHGameAI.AIServiceRequestScriptControlSetEnemy", u"m_Enemy", AgentOfPerson(m, state, enemy));
            }
            if (is(u"SHGameAI.ScriptControl_SetFriend") || is(u"SHGameAI.ScriptControl_SetLeader")) // 82CDCE48, 82CDD288
            {
                const bool leader = is(u"SHGameAI.ScriptControl_SetLeader");
                ScriptObject* other = Field<ScriptObject*>(m, op, leader ? u"m_Leader" : +u"m_Friend");
                ScriptObject* agent = PersonOf(m, other) ? AgentOfPerson(m, state, PersonOf(m, other)) : nullptr;
                if (!PersonOf(m, other))
                    return nullptr;
                return leader ? about(u"SHGameAI.AIServiceRequestScriptControlSetLeader", u"m_Leader", agent) : about(u"SHGameAI.AIServiceRequestScriptControlSetFriend", u"m_Friend", agent);
            }
            if (is(u"SHGameAI.ScriptControl_SetHearRange") || is(u"SHGameAI.ScriptControl_SetSightRange")) // 82CDCEC8, 82CDDE00
            {
                ScriptObject& request = make(is(u"SHGameAI.ScriptControl_SetHearRange") ? u"SHGameAI.AIServiceRequestScriptControlSetHearRange" : u"SHGameAI.AIServiceRequestScriptControlSetSightRange");
                Field<float>(m, request, u"m_Range") = Field<float>(m, op, u"m_Range");
                Field<ScriptObject*>(m, request, u"m_AffectedPawn") = nullptr;
                return &request;
            }
            if (is(u"SHGameAI.ScriptControl_SetMaximalSpeed")) // 82CDD400
            {
                ScriptObject& speed = make(u"SHGameAI.SHAIHolderFloat");
                Field<float>(m, speed, u"m_Value") = Field<float>(m, op, u"m_Range");
                return &Remembered(m, state, m.NameFrom(u"AI_MaximalRelativeSpeed"), &speed);
            }
            if (is(u"SHGameAI.ScriptControl_SetPatrolPoints") || is(u"SHGameAI.ScriptControl_SetLeavePoints") || is(u"SHGameAI.ScriptControl_SetPoints")) // 82CDD5F8, 82CDD388, 82CDD690
            {
                constexpr const char16_t* kUses[] = { u"PatrolPoints", u"AI_LeavePoints", u"SpawnPoints", u"HoldPoints", u"HoldPointsWatchEnemy" };
                const size_t use = is(u"SHGameAI.ScriptControl_SetPatrolPoints") ? 0 : is(u"SHGameAI.ScriptControl_SetLeavePoints") ? 1 : Field<uint8_t>(m, op, u"m_PointsFunction");
                if (use >= std::size(kUses))
                    return nullptr;
                ScriptObject* points = PointsOf(m, state, op, person);
                return &Remembered(m, state, m.NameFrom(kUses[use]), points);
            }
            if (is(u"SHGameAI.ScriptControl_SetState")) // 82CDDEB8
            {
                const ScriptName name = Field<ScriptName>(m, op, u"m_MemTag");
                if (name == ScriptName{})
                    return nullptr;
                ScriptObject* agent = Field<uint8_t>(m, op, u"m_MemOperation") == 0 ? AgentOfPerson(m, state, person) : nullptr;
                return &Remembered(m, state, name, agent);
            }
            if (is(u"SHGameAI.ScriptControl_Reset")) // 82D0AE60
            {
                if (!person || !Field<bool>(m, op, u"m_ResetKnowledgeAboutAllPawns"))
                    return nullptr;
                ScriptObject* agent = AgentOfPerson(m, state, person);
                return &Remembered(m, state, m.NameFrom(u"ResetPawnKnowledge"), agent);
            }
            if (is(u"SHGameAI.ScriptControl_SetHumanAbilities")) // 82CDCF80
                return Abilities(m, state, op, person, kHuman);
            if (is(u"SHGameAI.ScriptControl_SetMinerAbilities")) // 82CDD460
                return Abilities(m, state, op, person, kMiner);
            if (is(u"SHGameAI.ScriptControl_SetScreamerAbilities")) // 82CDDB78
                return Abilities(m, state, op, person, kScreamer);
            if (is(u"SHGameAI.ScriptControl_SetGeneralAbilities")) // 82D0AF08
                return Abilities(m, state, op, person, kGeneral);
            if (is(u"SHGameAI.ScriptControl_SetPrisonerAbilities")) // 82CDD988
                return Abilities(m, state, op, person, kPrisoner);
            if (is(u"SHGameAI.ScriptControl_SetShadowDollAbilities")) // 82CDDCA0
                return Abilities(m, state, op, person, kShadowDoll);
            if (is(u"SHGameAI.ScriptControl_SetWheelmanState")) // 82CDE050
            {
                constexpr float kStages[] = { 1, 2, 3, 4, 11, 12, 13, 14 };
                const size_t stage = Field<uint8_t>(m, op, u"m_StateType");
                if (stage == std::size(kStages))
                    return &Remembered(m, state, m.NameFrom(u"ReqAttackLightning"), AgentOf(m, state, person));
                if (stage > std::size(kStages))
                    return nullptr;
                ScriptObject& number = make(u"SHGameAI.SHAIHolderFloat");
                Field<float>(m, number, u"m_Value") = kStages[stage];
                return &Remembered(m, state, m.NameFrom(u"Stage"), &number);
            }
            if (is(u"SHGameAI.ScriptControl_ScriptedInputContest")) // 82CDE770
                return ScriptedInputFor(m, state, op, CopyOr(m, state, Field<ScriptObject*>(m, op, u"m_Contest"), u"SHGameAI.SHAIBehaviourPlayerContest"));
            if (is(u"SHGameAI.ScriptControl_ScriptedInputFinish") || is(u"SHGameAI.ScriptControl_ScriptedInputForce") || is(u"SHGameAI.ScriptControl_ScriptedInputSearchingInRadius") ||
                is(u"SHGameAI.ScriptControl_ScriptedInputSequence")) // 82CDE448
            {
                ScriptObject* const data = ScriptedInputData(m, state, op);
                return data ? ScriptedInputFor(m, state, op, *data) : nullptr;
            }
            if (is(u"SHGameAI.ScriptControl_ScriptedInput")) // 82CDEB80
                return KeysRequest(m, state, op);
            if (is(u"SHGameAI.ScriptControlCommand"))
                return OrderedCommand(m, state, op, person);
            Missing(m, op);
        }
    }

    namespace
    {
        ScriptObject& Make(ScriptMachine& m, EngineState& state, DefinitionId kind, const ScriptObject* pattern)
        {
            ScriptObject* manager = Manager(m, state);
            bool keeps = false;
            if (manager && Field<bool>(m, *manager, u"m_MainAIObjectConstructor"))
            {
                const ScriptArray& kept = Field<ScriptArray>(m, *manager, u"m_PooledObjects");
                for (int32_t i = 0; i < kept.count && !keeps; i++)
                    keeps = At(kept, i) && m.Program().IsA(kind, m.Use(At(kept, i))->stored);
            }
            if (keeps)
            {
                const ScriptArray& pool = Field<ScriptArray>(m, *manager, u"m_ObjectPool");
                for (int32_t i = 0; i < pool.count; i++)
                    if (ScriptObject* one = At(pool, i); one && m.Use(one)->type->id == kind && IsFree(m, *one))
                    {
                        Renew(m, *one, pattern);
                        return *one;
                    }
            }
            ScriptObject* made = m.MakeObject(kind, state.transient, {}, pattern);
            if (keeps)
            {
                Append(m, *manager, u"m_ObjectPool", made);
                Field<bool>(m, *made, u"m_ReferenceCountingEnabled") = true;
            }
            return *made;
        }
    }

    ScriptObject& MakeThought(ScriptMachine& m, EngineState& state, const char16_t* cls) { return Make(m, state, m.Program().Find(cls), nullptr); }
    ScriptObject& MakeThoughtLike(ScriptMachine& m, EngineState& state, ScriptObject& pattern) { return Make(m, state, m.Use(&pattern)->type->id, &pattern); }

    ScriptObject& AgentFor(ScriptMachine& m, EngineState& state, ScriptObject* what, uint8_t id, ScriptObject* user)
    {
        constexpr uint8_t kCustomAction = 21;
        const bool own = id == kCustomAction;
        ScriptObject& made = MakeThought(m, state, own ? u"SHGameAI.AIAgentInteractCustomAction" : u"SHGameAI.AIAgentInteract");
        Field<ScriptObject*>(m, made, u"m_WrappedObject") = what; // 82CBAAB8
        Field<uint8_t>(m, made, u"m_InteractionId") = id;
        if (own)
            if (Field<ScriptObject*>(m, made, u"m_User") = user; IsThere(m, made)) // 82CBACA0. The other kind has nothing to look up.
                TickAgent(m, state, made, *m.Use(state.thoughts));
        return made;
    }

    ScriptObject* AgentOf(ScriptMachine& m, EngineState& state, ScriptObject* of)
    {
        if (!of)
            return nullptr;
        ScriptObject* manager = Manager(m, state);
        if (!manager)
            throw NotWritten("an artificial intelligence without a manager");
        const ScriptArray& agents = Field<ScriptArray>(m, *manager, u"m_ObjectAgents"); // 82CDA360
        for (int32_t i = 0; i < agents.count; i++)
        {
            constexpr uint8_t kPlayer = 1;
            const auto plays = [&](ScriptObject& person) { // 8267D490
                ScriptObject* controller = Field<ScriptObject*>(m, person, u"Controller");
                return controller && Field<bool>(m, *controller, u"bIsPlayer");
            };
            ScriptObject& one = *m.Use(At(agents, i));
            const bool player = Is(m, one, u"SHGameAI.AIAgentPawn") && Field<uint8_t>(m, one, u"m_AgentPawnType") == kPlayer && Is(m, *of, u"SHGame.SHPawn"); // whoever the player is now
            if (player ? !plays(*of) : Field<ScriptObject*>(m, one, u"m_WrappedObject") != of)
                continue;
            if (i > 0) // the ones asked for most come first
                std::swap(reinterpret_cast<ScriptObject**>(agents.data)[i], reinterpret_cast<ScriptObject**>(agents.data)[i - 1]);
            return &one;
        }
        // 82B12628, 82CDA2A8: it meets it for the first time
        const ScriptArray& kinds = Field<ScriptArray>(m, *manager, u"m_AgentsForClasses");
        for (int32_t i = 0; i < kinds.count; i++)
        {
            const Members one = InList(m, *manager, u"m_AgentsForClasses", kinds, i);
            ScriptObject* const cls = m.Use(one.Get<ScriptObject*>(u"m_ObjectClass"));
            if (!cls || !m.Program().IsA(m.Use(of)->type->id, cls->stored))
                continue;
            ScriptObject* const kind = m.Use(one.Get<ScriptObject*>(u"m_AgentClass"));
            if (!kind)
                throw ScriptError("something that the artificial intelligence knows without a way to know it");
            ScriptObject& agent = Make(m, state, kind->stored, nullptr);
            Field<ScriptObject*>(m, agent, u"m_WrappedObject") = of;
            if (IsThere(m, agent))
                TickAgent(m, state, agent, *manager);
            Append(m, *manager, u"m_ObjectAgents", &agent);
            return &agent;
        }
        throw NotWritten("something that the artificial intelligence has no way to know");
    }

    ScriptObject& RequestFor(ScriptMachine& m, EngineState& state, ScriptObject& command, uint8_t priority, CommandStatus status)
    {
        ScriptObject& request = MakeThought(m, state, u"SHGameAI.AIServiceRequestScriptControlCommand");
        Hold(m, CommandPlace(Inside(m, request, u"m_ScriptCommand")), &command, status);
        Field<uint8_t>(m, request, u"m_CommandPriority") = priority;
        return request;
    }

    void PassToService(ScriptMachine& m, ScriptObject& mind, ScriptObject& request) { PassOn(m, mind, request); }
    ScriptObject& MemoryRequest(ScriptMachine& m, EngineState& state, ScriptName name, ScriptObject* what) { return Remembered(m, state, name, what); }

    ScriptObject& InputRequest(ScriptMachine& m, EngineState& state, const char16_t* what)
    {
        ScriptObject& request = MakeThought(m, state, u"SHGame.SHAIServiceRequestInput");
        Field<ScriptName>(m, request, u"m_ID") = m.NameFrom(what);
        Field<std::u16string>(m, request, u"m_Detail").clear();
        Field<ScriptObject*>(m, request, u"m_ContextDependentVariable") = nullptr;
        return request;
    }

    ScriptObject* TakesOrders(ScriptMachine& m, ScriptObject* pawn) { return Controller(m, pawn); }
    void PassOrder(ScriptMachine& m, ScriptObject& controller, ScriptObject& request) { Pass(m, controller, request); }
    void RememberForAll(ScriptMachine& m, EngineState& state, const char16_t* name, float value)
    {
        ScriptObject* const manager = Manager(m, state);
        if (!manager)
            return;
        ScriptObject& number = MakeThought(m, state, u"SHGameAI.SHAIHolderFloat");
        Field<float>(m, number, u"m_Value") = value;
        PassOn(m, *manager, Remembered(m, state, m.NameFrom(name), &number));
    }

    void GiveOrder(ScriptMachine& m, ScriptObject& pawn, ScriptObject& request)
    {
        ScriptObject* controller = Controller(m, &pawn);
        if (controller && Field<ScriptObject*>(m, *controller, u"m_BrainWrapper"))
            Pass(m, *controller, request);
        else
            Field<uint8_t>(m, request, u"m_Status") = kFailed;
    }

    void StartOrders(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        if (!HasImpulse(m, op, 0))
            return;
        for (int32_t i = 0; i < Field<ScriptArray>(m, op, u"Targets").count; i++)
        {
            ScriptObject* controller = Controller(m, At(Field<ScriptArray>(m, op, u"Targets"), i));
            ScriptObject* request = controller ? Order(m, state, op, As(m, Field<ScriptObject*>(m, *controller, u"Pawn"), u"SHGame.SHPawn")) : nullptr;
            const bool given = request;
            if (!given)
                request = &MakeThought(m, state, u"SHGameAI.AIServiceRequestScriptControlCommand");
            Append(m, op, u"m_Requests", request);
            if (given)
                Pass(m, *controller, *request);
            else
                Field<uint8_t>(m, *request, u"m_Status") = kFailed;
        }
        Field<uint8_t>(m, op, u"m_Status") = Field<ScriptArray>(m, op, u"m_Requests").count ? 1 : 2;
    }

    void StartOrderForAll(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        if (!HasImpulse(m, op, 0))
            return;
        const bool settings = Is(m, op, u"SHGameAI.ScriptControlManager_Settings");
        if (!settings && !Is(m, op, u"SHGameAI.ScriptControlManager_AllMonstersBehaviour")) // function 440
            Missing(m, op);
        ScriptObject* const manager = Manager(m, state);
        if (!manager)
            throw ScriptError("an order to all characters without what they share");
        if (settings) // 82CDF3D8: a service learns other settings from another one of its kind, which is made only for that
        {
            ScriptObject* const plan = Field<ScriptObject*>(m, op, u"m_ServiceSetting");
            ScriptObject* const like = plan ? As(m, BuildPart(m, state, *m.Use(plan)), u"OurGameAI.AIBase") : nullptr;
            ScriptObject* request = nullptr;
            if (like)
            {
                ScriptObject* const agent = AgentOf(m, state, like); // before the request
                request = &MakeThought(m, state, u"SHGameAI.SHAIServiceRequestAgentStatus");
                Field<ScriptObject*>(m, *request, u"m_Agent") = agent;
                Field<ScriptName>(m, *request, u"m_ServiceID") = Field<ScriptName>(m, op, u"m_ServiceName");
            }
            else
                request = &MakeThought(m, state, u"SHGameAI.AIServiceRequestScriptControlCommand"); // 82B12998
            Append(m, op, u"m_Requests", request);
            if (like)
                PassOn(m, *manager, *request);
            else
                Field<uint8_t>(m, *request, u"m_Status") = kFailed;
            Field<uint8_t>(m, op, u"m_Status") = 1;
            return;
        }
        ScriptObject& number = MakeThought(m, state, u"SHGameAI.SHAIHolderFloat"); // 82CDF350
        Field<float>(m, number, u"m_Value") = float(Field<uint8_t>(m, op, u"m_BehaviourType"));
        ScriptObject& request = Remembered(m, state, m.NameFrom(u"GlobalBehaviour"), &number);
        Append(m, op, u"m_Requests", &request);
        PassOn(m, *manager, request);
        Field<uint8_t>(m, op, u"m_Status") = 1;
    }

    bool FollowOrders(ScriptMachine& m, ScriptObject& op)
    {
        ScriptArray& requests = Field<ScriptArray>(m, op, u"m_Requests");
        const auto status = [&](int32_t i) -> uint8_t& {
            if (!At(requests, i))
                throw ScriptError("orders without one of its requests");
            return Field<uint8_t>(m, *m.Use(At(requests, i)), u"m_Status");
        };
        if (Links(m, op, u"InputLinks").count > 1 && HasImpulse(m, op, 1))
            for (int32_t i = 0; i < requests.count; i++)
                status(i) = kFailed;
        int32_t done = 0, failed = 0;
        for (int32_t i = 0; i < requests.count; i++)
            done += status(i) == kDone, failed += status(i) == kFailed;
        uint8_t& now = Field<uint8_t>(m, op, u"m_Status"); // 1: under way, 2: all did it, 3: some did not
        if (now == 1 && done + failed == requests.count)
        {
            now = failed > 0 ? 3 : 2;
            ResizeArray(ElementOf(m, op, u"m_Requests"), requests, 0);
        }
        return now != 1;
    }

    bool FollowInput(ScriptMachine& m, ScriptObject& op)
    {
        ScriptArray& requests = Field<ScriptArray>(m, op, u"m_Requests");
        for (int32_t i = requests.count; i-- > 0;) // 82D056B0
            if (Field<uint8_t>(m, *m.Use(At(requests, i)), u"m_Status") != kWaiting)
                RemoveFromArray(ElementOf(m, op, u"m_Requests"), requests, i, 1);
        return Field<uint8_t>(m, op, u"m_Status") != 1; // which the command that tells of it changes
    }

    void EndOrders(ScriptMachine& m, ScriptObject& op)
    {
        uint8_t& now = Field<uint8_t>(m, op, u"m_Status");
        FireNamed(m, op, Field<uint8_t>(m, op, u"m_Behaviour") != 0 || now == 2 ? u"Completed" : u"Failed");
        now = 0;
    }
}
