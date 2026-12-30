#include "mind_services.h"
#include "ai_commands.h"
#include "ai_orders.h"
#include "animation_stages.h"
#include "character_parts.h"
#include "../core/scalar_math.h"
#include "conditions.h"
#include "input_sets.h"
#include "level_steps.h"
#include "mind_parts.h"
#include "minds.h"
#include "mind_body.h"
#include "path_following.h"
#include "player_commands.h"
#include "player_keys.h"
#include "player_turn.h"
#include "reach.h"
#include "sequences.h"
#include "thinking.h"
#include "world_checks.h"

#include <algorithm>
#include <iterator>
#include <utility>
#include <vector>

namespace Native
{
    using namespace Steps;
    using namespace Minds;

    namespace
    {
        // Requests that are answered go, and the others stay in order. 82D05FD8, and the second halves of 82CE1158 and 82CFA380
        void ForgetAnswered(ScriptMachine& m, ScriptObject& service, const char16_t* list)
        {
            ScriptArray& requests = Field<ScriptArray>(m, service, list);
            for (int32_t i = requests.count; i-- > 0;)
                if (Status(m, The(m, At(requests, i))) != kWaiting)
                    RemoveFromArray(ElementOf(m, service, list), requests, i, 1);
        }

        // ---- Commands from the scripts of a level (OurGameAI.AIServiceScriptControl) ----

        struct Orders
        {
            const char16_t *list, *name; // what waits to be carried out, and how the memory calls what became of it
        };
        // By the priority of a request (OurGameAI.AIServiceRequestScriptControlCommand.m_CommandPriority)
        constexpr Orders kOrders[] = { { u"m_AICommandsForExecution", u"AI_ScriptControlCommand" },
                                       { u"m_ForcedAICommandsForExecution", u"AI_ForcedScriptControlCommand" },
                                       { u"m_SynchronizationAICommandsForExecution", u"AI_SynchronizedControlCommand" },
                                       { u"m_ParallelAICommandsForExecution", u"AI_ParallelControlCommand" } };

        // 82CE09D8: what waits becomes one command, which the mind finds in its memory
        void PutTogether(ScriptMachine& m, EngineState& state, ScriptObject& service, const Orders& orders)
        {
            const ScriptArray& all = Field<ScriptArray>(m, service, orders.list);
            if (all.count <= 0)
                return;
            ScriptObject& several = MakeThought(m, state, u"OurGameAI.AICommandParallel");
            Field<uint8_t>(m, several, u"m_ParallelType") = 1;
            for (int32_t i = 0; i < all.count; i++)
            {
                const CommandPlace one(InList(m, service, orders.list, all, i));
                AddCommand(m, several, The(m, one.command), false, one.status);
            }
            EmptyPlaces(m, service, orders.list);
            KeepInMind(m, state, Mind{ m, service }.Memory(), m.NameFrom(orders.name), &several);
        }

        // 82CE0530
        void TakeOrders(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            const ScriptArray& fresh = Field<ScriptArray>(m, service, u"m_NewRequests");
            for (int32_t i = 0; i < fresh.count; i++)
            {
                ScriptObject& request = The(m, At(fresh, i));
                if (!Is(m, request, u"SHGameAI.AIServiceRequestScriptControlCommand")) // 82CE0490
                {
                    if (Status(m, request) != kDone)
                        Status(m, request) = kFailed;
                    continue;
                }
                const CommandPlace command(Inside(m, request, u"m_ScriptCommand"));
                if (const uint8_t priority = Field<uint8_t>(m, request, u"m_CommandPriority"); priority < std::size(kOrders)) // 82A81EB0
                {
                    const char16_t* const list = kOrders[priority].list;
                    ScriptArray& all = Field<ScriptArray>(m, service, list);
                    InsertInArray(ElementOf(m, service, list), all, all.count, 1);
                    Hold(m, CommandPlace(InList(m, service, list, all, all.count - 1)), command.command, command.status);
                }
                Append(m, service, u"m_LongTimeRequests", &request);
            }
            Empty(m, service, u"m_NewRequests");
            for (const Orders& orders : kOrders)
                PutTogether(m, state, service, orders);
        }

        // 82CE0630: how far a request has come
        void FollowOrder(ScriptMachine& m, ScriptObject* o)
        {
            ScriptObject* const request = As(m, o, u"SHGameAI.AIServiceRequestScriptControlCommand");
            if (!request)
                return;
            const CommandPlace command(Inside(m, *request, u"m_ScriptCommand"));
            uint8_t& answer = Status(m, *request);
            if (answer == kFailed)
                GiveUp(m, command);
            else if (answer == kDone)
            {
                if (command.command) // 82A6A3A0
                    EndCommand(m, The(m, command.command), true), LetGo(m, command), command.status = CommandStatus::Done;
            }
            else if (const CommandStatus how = LookAfter(m, command); how == CommandStatus::Failed || how == CommandStatus::New)
                answer = kFailed;
            else if (LookAfter(m, command) == CommandStatus::Done)
                answer = kDone;
        }

        // 82CE06F0: whatever of the commands has not begun or ended by now is given up
        void DropOrders(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            const ScriptArray& all = Field<ScriptArray>(m, service, u"m_LongTimeRequests");
            for (int32_t i = 0; i < all.count; i++)
                FollowOrder(m, At(all, i));
            ForgetAnswered(m, service, u"m_NewRequests"); // not those above, which stay for good
            ScriptObject& memory = Mind{ m, service }.Memory();
            for (const Orders& orders : kOrders)
            {
                const ScriptName name = m.NameFrom(orders.name);
                HeldCommand held(m, As(m, KeptInMind(m, state, memory, name), u"OurGameAI.AICommand"));
                if (&orders != kOrders)
                    LookAfter(m, held.Place());
                if (held.Place().command)
                    GiveUp(m, held.Place()), KeepInMind(m, state, memory, name, nullptr);
            }
        }

        // What belongs to a state that a person is in. The states that a mind looks at:
        enum PersonState : uint32_t { kStrafes, kFights, kBlocks, kCloseCombat, kPushes, kArmed, kScripted, kStunned, kPeeks, kAtPoint = 10, kLies, kMayAttack = 13, kInteracts, kHoldsItem = 17, kHoldsGadget };
        ScriptObject* ThingOf(ScriptMachine& m, ScriptObject& body, PersonState which, const char16_t* cls)
        {
            const ObjectVariable& data = VariableOf(m, *body.type, u"m_PawnStateData");
            return As(m, reinterpret_cast<ScriptObject**>(body.data + data.offset)[which], cls);
        }

        // ---- What is around (SHGameAI.SHAIServiceCollectLocalInformation) ----

        // Functions 344 and 348 of an agent, 82CBB180 and 82CBB220: whether somebody may look at it, or aim at it
        bool Interests(ScriptMachine& m, ScriptObject& agent, bool to_aim_at)
        {
            ScriptObject* const what = m.Use(Field<ScriptObject*>(m, agent, u"m_WrappedObject"));
            if (!what || !m.Program().Implements(what->type->id, m.Program().Find(u"SHGame.InterestingPointInterface")))
                return !to_aim_at;
            if (Is(m, *what, u"SHGame.InterestingPoint")) // 8262AF60, 82B925E8
                return Field<bool>(m, *what, to_aim_at ? u"m_AimAt" : u"m_LookAt");
            if (to_aim_at)
                return false; // 82882AD0
            if (Is(m, *what, u"SHGame.SHPickup")) // 82C33CC0
            {
                ScriptObject* const item = m.Use(Field<ScriptObject*>(m, *what, u"m_Item"));
                return !item || Is(m, *item, u"SHGame.SHInventory_Puzzle");
            }
            constexpr uint8_t kThere = 2;
            if (Is(m, *what, u"SHGame.SHPickupFactory_Puzzle")) // 82C50128
                return Field<uint8_t>(m, *what, u"m_State") == kThere;
            throw NotWritten("whether something else is interesting");
        }

        // Two agents by how far they are from a place. 82CB1FF0
        bool IsFarther(ScriptMachine& m, const Vector& from, ScriptObject& one, ScriptObject& than)
        {
            const Vector p = PlaceOf(m, one), q = PlaceOf(m, than), a = { p.x - from.x, p.y - from.y, p.z - from.z }, b = { q.x - from.x, q.y - from.y, q.z - from.z };
            return MulAdd(a.y, a.y, MulAdd(a.z, a.z, a.x * a.x)) > MulAdd(b.x, b.x, MulAdd(b.z, b.z, b.y * b.y));
        }

        // 82D04B10: the nearest first
        void SortByDistance(ScriptMachine& m, const ScriptArray& agents, const Vector& from)
        {
            ScriptObject** const all = reinterpret_cast<ScriptObject**>(agents.data);
            for (int32_t last = agents.count - 1; last > 0;)
            {
                int32_t swapped = 0;
                for (int32_t i = 0; i < last; i++)
                    if (IsFarther(m, from, The(m, all[i]), The(m, all[i + 1])))
                        std::swap(all[i], all[i + 1]), swapped = i;
                last = swapped;
            }
        }

        // 82CE0C00: things of a kind that are near a place, or who uses the hiding place where the player is
        void LookAround(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& request)
        {
            const Mind mind{ m, service };
            const float now = Field<float>(m, mind.State(), u"m_Time");
            float& next = Field<float>(m, request, u"m_NextUpdateTime");
            const bool entities = Is(m, request, u"SHGameAI.SHAIServiceRequestInformationEntities"), hidden = Is(m, request, u"SHGameAI.SHAIServiceRequestInformationHiddenEnemy");
            if (next > now && (entities || hidden))
                return;
            const ScriptName name = Field<ScriptName>(m, request, u"m_MemoryStoreID");
            const auto over = [&] {
                if (Field<bool>(m, request, u"m_Persistent"))
                    next = Field<float>(m, request, u"m_UpdateTimeDelta") + now;
                else
                    Status(m, request) = kDone;
            };
            if (hidden)
            {
                ScriptObject* const info = WorldInfo(state);
                ScriptObject* const game = info ? As(m, Field<ScriptObject*>(m, *info, u"Game"), u"SHGame.SHGameInfo") : nullptr;
                ScriptObject& all = The(m, game ? As(m, Field<ScriptObject*>(m, *game, u"m_AIManager"), u"SHGameAI.SHAIManager") : nullptr);
                ScriptObject* const shared = As(m, ServiceOf(m, Needed(m, all, u"m_Services"), u"Memory"), u"SHGameAI.SHAIGlobalServiceMemory");
                if (!shared)
                    return;
                ScriptObject* person = As(m, KeptInMind(m, state, *shared, m.NameFrom(u"AI_PlayerIsUsingThisAP")), u"SHGame.SHPawn");
                if (person && !ThingOf(m, *person, kAtPoint, u"SHGame.Hidespot"))
                    person = nullptr;
                KeepInMind(m, state, mind.Memory(), name, person ? As(m, AgentOf(m, state, person), u"SHGameAI.AIAgentPawn") : nullptr);
                over();
            }
            if (!entities)
            {
                Status(m, request) = kFailed; // also the one above
                return;
            }
            ScriptObject& memory = mind.Memory();
            ScriptObject* found = As(m, KeptInMind(m, state, memory, name), u"SHGameAI.UtilArrayOfAgents");
            if (found)
                Empty(m, *found, u"m_Array");
            else
                found = &MakeThought(m, state, u"SHGameAI.UtilArrayOfAgents");
            const Vector eyes = Field<Vector>(m, Needed(m, mind.Resources(), u"m_PosHead"), u"m_Act");
            ScriptObject* const body = Field<ScriptObject*>(m, mind.Bridge(), u"m_Pawn");
            for (ScriptObject* const o : ActorsAround(m, state, Field<Vector>(m, request, u"m_Position"), Field<float>(m, request, u"m_Radius")))
            {
                if (o == body || !IsOfKind(m, state, Needed(m, request, u"m_SupportedObject"), o)) // 82CE0378
                    continue;
                ScriptObject& agent = The(m, As(m, AgentOf(m, state, o), u"SHGameAI.AIAgentActor"));
                if (!Interests(m, agent, false) && !Interests(m, agent, true))
                    continue;
                if (Field<bool>(m, request, u"m_LineCheckTestRequired") && WorldLine(m, state, body, eyes, Field<Vector>(m, *o, u"Location"), {}, 0x2086).actor)
                    continue;
                Append(m, *found, u"m_Array", &agent);
            }
            SortByDistance(m, Field<ScriptArray>(m, *found, u"m_Array"), eyes);
            KeepInMind(m, state, memory, name, found);
            over();
        }

        // 82CE1158
        void LookAround(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            const ScriptArray& all = Field<ScriptArray>(m, service, u"m_Requests");
            for (int32_t i = 0; i < all.count; i++)
                LookAround(m, state, service, The(m, At(all, i)));
            ForgetAnswered(m, service, u"m_Requests");
        }

        // ---- What a mind remembers of others (SHGameAI.SHAIServiceMemory) ----

        void Now(ScriptMachine& m, EngineState& state, ScriptObject& agent, const char16_t* when) // 82CBBA20, 82CBB9B8
        {
            Field<float>(m, agent, when) = Field<float>(m, The(m, WorldInfo(state)), u"TimeSeconds");
            Field<Vector>(m, agent, u"m_LastKnownPosition") = PlaceOf(m, agent);
        }

        ScriptObject* FindSame(ScriptMachine& m, ScriptObject& service, const char16_t* list, ScriptObject& agent) // 82D07548
        {
            const ScriptArray& all = Field<ScriptArray>(m, service, list);
            for (int32_t i = 0; i < all.count; i++)
                if (AreSame(m, agent, At(all, i)))
                    return At(all, i);
            return nullptr;
        }

        // 82CF56B8, 82CF57B0: somebody is seen, or only heard
        void Notice(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& agent, bool seen)
        {
            ScriptObject* const known = FindSame(m, service, u"m_AllAgents", agent);
            ScriptObject& one = known ? *m.Use(known) : agent;
            if (seen)
                Now(m, state, one, u"m_LastSeen");
            Now(m, state, one, u"m_LastHeard");
            if (known)
                return;
            Append(m, service, u"m_AllAgents", &agent);
            const bool with = !FindSame(m, service, u"m_MyEnemies", agent) && (FindSame(m, service, u"m_MyFriends", agent) || AreSame(m, agent, Field<ScriptObject*>(m, service, u"m_Leader")));
            const bool against = !with && FindSame(m, service, u"m_MyEnemies", agent);
            Append(m, service, against ? u"m_Enemies" : with ? u"m_Friends" : u"m_Neutrals", &agent);
        }

        // Function 344, 82CF4DC0: who is a friend from now on, or an enemy. They learn it as well. False if it is a request of another kind
        bool Remember(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& request)
        {
            const bool leads = Is(m, request, u"SHGameAI.AIServiceRequestScriptControlSetLeader"), against = Is(m, request, u"SHGameAI.AIServiceRequestScriptControlSetEnemy");
            if (!leads && !against && !Is(m, request, u"SHGameAI.AIServiceRequestScriptControlSetFriend"))
            {
                if (!Is(m, request, u"SHGameAI.SHAIServiceRequestMemoryInsert")) // 82CF5B10
                    return false;
                const ScriptName name = Field<ScriptName>(m, request, u"m_IndexToInsert");
                if (name != ScriptName{})
                    KeepInMind(m, state, service, name, Field<ScriptObject*>(m, request, u"m_ObjectToInsert"));
                Status(m, request) = name != ScriptName{} ? kDone : kFailed;
                return true;
            }
            ScriptObject& agent = Needed(m, request, leads ? u"m_Leader" : against ? u"m_Enemy" : u"m_Friend");
            int32_t known = 0;
            const auto forget = [&](const char16_t* list) { // 82D074B8
                const ScriptArray& all = Field<ScriptArray>(m, service, list);
                for (int32_t i = 0; i < all.count;)
                    if (AreSame(m, agent, At(all, i)))
                        RemoveFromArray(ElementOf(m, service, list), Field<ScriptArray>(m, service, list), i, 1), known++;
                    else
                        i++;
            };
            for (const char16_t* list : { u"m_Enemies", u"m_Friends", u"m_Neutrals" })
                forget(list);
            const bool is_here = known > 0;
            for (const char16_t* list : { u"m_AllAgents", u"m_MyFriends", u"m_MyEnemies" })
                forget(list);
            Append(m, service, against ? u"m_MyEnemies" : u"m_MyFriends", &agent);
            if (is_here)
                Append(m, service, against ? u"m_Enemies" : u"m_Friends", &agent);
            if (leads)
                Field<ScriptObject*>(m, service, u"m_Leader") = &agent;
            ScriptObject* const person = As(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"), u"SHGame.SHPawn");
            ScriptObject* const me = person ? m.Use(Field<ScriptObject*>(m, Mind{ m, service }.Bridge(), u"m_Pawn")) : nullptr;
            if (me)
            {
                const auto agent_of = [&](ScriptObject& o) { return As(m, AgentOf(m, state, &o), u"SHGameAI.AIAgentPawn"); };
                const auto tell = [&](const char16_t* cls, const char16_t* name, ScriptObject* affected) -> ScriptObject& { // 82BF7160, 82C076B8
                    ScriptObject& news = MakeThought(m, state, cls);
                    Field<ScriptObject*>(m, news, name) = agent_of(*me), Field<ScriptObject*>(m, news, u"m_AffectedPawn") = affected;
                    return news;
                };
                if (!against && !IsFriendOf(m, state, *person, *me))
                    GiveOrder(m, *person, tell(u"SHGameAI.AIServiceRequestScriptControlSetFriend", u"m_Friend", nullptr));
                if (against && !IsEnemyOf(m, state, *person, *me))
                    GiveOrder(m, *person, tell(u"SHGameAI.AIServiceRequestScriptControlSetEnemy", u"m_Enemy", nullptr));
                if (ScriptObject* const manager = against ? As(m, state.thoughts, u"SHGameAI.SHAIManager") : nullptr)
                    PassToService(m, *manager, tell(u"SHGameAI.AIServiceRequestScriptControlSetEnemy", u"m_Enemy", agent_of(*person)));
            }
            Status(m, request) = kDone;
            return true;
        }

        // 82CF5288
        void RememberOthers(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            const Mind mind{ m, service };
            const ScriptArray& fresh = Field<ScriptArray>(m, service, u"m_NewRequests");
            while (fresh.count > 0) // 82CF5BA8
            {
                ScriptObject& request = The(m, At(fresh, 0));
                if (!Remember(m, state, service, request))
                    Status(m, request) = kFailed;
                RemoveFromArray(ElementOf(m, service, u"m_NewRequests"), Field<ScriptArray>(m, service, u"m_NewRequests"), 0, 1);
            }
            ScriptObject* const controller = As(m, Field<ScriptObject*>(m, mind.Bridge(), u"m_Controller"), u"Engine.Controller");
            if (!controller || !m.Program().Implements(controller->type->id, m.Program().Find(u"SHGame.SHCommonAIControllerInterface")))
                throw ScriptError("a mind whose controller hears nothing");
            const ScriptArray& events = Field<ScriptArray>(m, *controller, u"m_IncomingEvents"); // 82BF7C98, 82C6D958
            for (int32_t i = 0; i < events.count; i++)
            {
                ScriptObject& event = The(m, At(events, i));
                ScriptObject* const who = As(m, Field<ScriptObject*>(m, event, u"m_EventMaker"), u"SHGame.SHPawn"); // 82CF4CE8
                if (!who)
                    continue;
                if (ScriptObject* const by = m.Use(Field<ScriptObject*>(m, *who, u"Controller")); by && !Is(m, *by, u"Engine.PlayerController") && !Is(m, *by, u"SHGame.SHAIController"))
                    continue;
                const bool seen = Is(m, event, u"OurGameAI.AIEventSeeActor");
                if (seen || Is(m, event, u"OurGameAI.AIEventSound"))
                    Notice(m, state, service, The(m, As(m, AgentOf(m, state, who), u"SHGameAI.AIAgentPawn")), seen);
            }
            if (const ScriptName name = m.NameFrom(u"ResetPawnKnowledge"); KeptInMind(m, state, service, name))
            {
                for (const char16_t* list : { u"m_Enemies", u"m_Friends", u"m_AllAgents" })
                    Empty(m, service, list);
                KeepInMind(m, state, service, name, nullptr);
            }
            for (const char16_t* list : { u"m_AllAgents", u"m_Friends", u"m_Enemies", u"m_Neutrals", u"m_MyFriends", u"m_MyEnemies" }) // 82D076E0: who is gone
                for (int32_t i = Field<ScriptArray>(m, service, list).count; i-- > 0;)
                    if (!IsThere(m, The(m, At(Field<ScriptArray>(m, service, list), i))))
                        RemoveFromArray(ElementOf(m, service, list), Field<ScriptArray>(m, service, list), i, 1);
            const Vector here = Field<Vector>(m, Needed(m, mind.Resources(), u"m_Position"), u"m_Act");
            for (const char16_t* list : { u"m_Friends", u"m_Enemies", u"m_Neutrals" })
                SortByDistance(m, Field<ScriptArray>(m, service, list), here);
            ScriptObject *&leader = Field<ScriptObject*>(m, service, u"m_Leader"), *&nearest = Field<ScriptObject*>(m, service, u"m_PriorityEnemy");
            if (leader && !IsThere(m, *m.Use(leader)))
                leader = nullptr;
            const ScriptArray& enemies = Field<ScriptArray>(m, service, u"m_Enemies");
            if (enemies.count <= 0)
                nearest = nullptr;
            else if (!AreSame(m, The(m, At(enemies, 0)), nearest))
                nearest = At(enemies, 0);
            ScriptObject* const manager = As(m, state.thoughts, u"SHGameAI.SHAIManager");
            if (ScriptObject* const shared = manager ? As(m, ServiceOf(m, Needed(m, *manager, u"m_Services"), u"Memory"), u"SHGameAI.SHAIGlobalServiceMemory") : nullptr)
                KeepInMind(m, state, service, m.NameFrom(u"AI_MemTag_TakeHimOutOfHidespot"), As(m, KeptInMind(m, state, *shared, m.NameFrom(u"AI_MemTag_TakeMeOutOfHidespot")), u"SHGameAI.SHAIGlobalRequest"));
        }

        // What nobody has done by now is not going to be done. 82D055E0 with 82C758D8
        void Refuse(ScriptMachine& m, ScriptObject& service, const char16_t* list)
        {
            const ScriptArray& all = Field<ScriptArray>(m, service, list);
            for (int32_t i = 0; i < all.count; i++)
                if (uint8_t& answer = Status(m, The(m, At(all, i))); answer != kDone)
                    answer = kFailed;
            Empty(m, service, list);
        }

        // ---- How the body is (SHGameAI.SHAIServiceState) ----

        // 82D112D8
        void ChangeBody(ScriptMachine& m, ScriptObject& service, ScriptObject& body, ScriptObject& request)
        {
            if (Is(m, request, u"SHGameAI.AIServiceRequestScriptControlSetAI"))
            {
                const bool scripted = !Field<bool>(m, request, u"m_Value");
                SetPawnState(m, body, kScripted, scripted, nullptr);
                Field<bool>(m, service, u"m_ScriptDriven") = scripted;
            }
            else if (Is(m, request, u"SHGameAI.AIServiceRequestScriptControlSetSightRange"))
                Field<float>(m, body, u"SightRadius") = Field<float>(m, request, u"m_Range");
            else if (Is(m, request, u"SHGameAI.AIServiceRequestScriptControlSetHearRange"))
                Field<float>(m, body, u"HearingThreshold") = Field<float>(m, request, u"m_Range");
            else if (Is(m, request, u"SHGameAI.SHAIServiceRequestAllowedInteractions"))
            {
                ScriptObject* const reach = Field<ScriptObject*>(m, body, u"m_InteractionManager");
                if (!reach)
                    return;
                for (const auto& [to, from] : { std::pair{ u"m_Allowed", u"m_AllowedInteractions" }, std::pair{ u"m_AllowedForced", u"m_AllowedForcedInteractions" } }) // 82355A28
                {
                    const ObjectVariable& list = VariableOf(m, *m.Use(reach)->type, to);
                    CopyValue(list, reach->data + list.offset, request.data + VariableOf(m, *request.type, from).offset);
                }
            }
            else if (!Is(m, request, u"SHGameAI.SHAIServiceRequestCloseCombatStart") && !Is(m, request, u"SHGameAI.SHAIServiceRequestCloseCombatStop"))
                return;
            Status(m, request) = kDone;
        }

        void ChangeBody(ScriptMachine& m, ScriptObject& service, ScriptObject& body)
        {
            const ScriptArray& all = Field<ScriptArray>(m, service, u"m_NewRequests");
            for (int32_t i = 0; i < all.count; i++)
                ChangeBody(m, service, body, The(m, At(all, i)));
            Refuse(m, service, u"m_NewRequests");
        }

        // How much of its strength is left, for conditions that ask the memory for it
        void RememberPart(ScriptMachine& m, EngineState& state, ScriptObject& memory, ScriptObject& body, const char16_t* name, const char16_t* now, const char16_t* most)
        {
            if (ScriptObject* const holder = As(m, KeptInMind(m, state, memory, m.NameFrom(name)), u"SHGameAI.SHAIHolderFloat"))
                Field<float>(m, *holder, u"m_Value") = Field<float>(m, body, now) * 100.0f / Field<float>(m, body, most);
        }

        struct Slot
        {
            ScriptObject* item;
            int32_t amount;
        };
        std::vector<Slot> SlotsOf(ScriptMachine& m, ScriptObject& body)
        {
            ScriptObject& bag = Needed(m, body, u"m_InventoryManager");
            const ScriptArray& slots = Field<ScriptArray>(m, bag, u"m_Slots");
            std::vector<Slot> all;
            for (int32_t i = 0; i < slots.count; i++)
            {
                const Members slot = InList(m, bag, u"m_Slots", slots, i);
                all.push_back({ slot.Get<ScriptObject*>(u"m_Item"), slot.Get<int32_t>(u"m_Amount") });
            }
            return all;
        }

        // What it has in the hands, and in the bag
        void LookAtThings(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& memory, ScriptObject& body)
        {
            const auto yes = [&](const char16_t* name) -> bool& { return Field<bool>(m, service, name); };
            const std::vector<Slot> slots = SlotsOf(m, body);
            ScriptObject* const item = ThingOf(m, body, kHoldsItem, u"SHGame.SHInventory");
            ScriptObject* const agent = item ? AgentOf(m, state, item) : nullptr;
            Field<ScriptObject*>(m, service, u"m_CurrentItem") = agent;
            KeepInMind(m, state, memory, m.NameFrom(u"AI_ItemCurrent"), agent);
            bool drop = false;
            if (item && !HasPawnState(m, body, kHoldsGadget))
            {
                const auto place = [&](ScriptObject& of) { return Inside(m, Needed(m, of, u"m_Definition"), u"m_Data").Get<ScriptName>(u"m_LinkSocket"); };
                drop = place(*item) == ScriptName{};
                for (const Slot& slot : slots) // or something else is at the same place
                    if (ScriptObject* const other = drop ? nullptr : As(m, slot.item, u"SHGame.SHInventory"); other && other != item)
                        drop = place(*other) == place(*item);
            }
            yes(u"m_DropOfCurrentItemRequired") = drop;

            const auto spec = [&](ScriptObject& weapon) -> ScriptObject& { return Needed(m, weapon, u"m_WeaponSpec"); };
            const auto allows = [&](ScriptObject& weapon, const char16_t* way) {
                return Inside(m, The(m, Inside(m, spec(weapon), u"m_10Basic").Get<ScriptObject*>(u"m_Definition")), way).Get<bool>(u"m_Allowed");
            };
            ScriptObject* const weapon = ThingOf(m, body, kArmed, u"SHGame.SHInventory_Weapon");
            yes(u"m_WeaponReady") = weapon != nullptr;
            yes(u"m_InteractWeapon") = !weapon || Inside(m, spec(*weapon), u"m_20Animation").Get<uint8_t>(u"m_XOperability") == 0;
            yes(u"m_FireWeaponReady") = weapon && allows(*weapon, u"m_XFire");
            yes(u"m_ThrowWeaponReady") = weapon && allows(*weapon, u"m_XThrow");
            Field<int32_t>(m, service, u"m_FireWeaponAmmoActual") = weapon ? Field<int32_t>(m, *weapon, u"m_Ammo") : 0;

            bool strikes = false, shoots = false, gadget = false;
            for (const Slot& slot : slots)
            {
                ScriptObject* const one = As(m, slot.item, u"SHGame.SHInventory_Weapon");
                if (!one)
                {
                    gadget |= As(m, slot.item, u"SHGame.SHInventory_Gadget") != nullptr;
                    continue;
                }
                strikes |= allows(*one, u"m_XMelee");
                if (!allows(*one, u"m_XFire"))
                    continue;
                int32_t loads = 0;
                if (Field<int32_t>(m, *one, u"m_Ammo") <= 0)
                    for (const Slot& other : slots)
                        if (ScriptObject* const ammo = As(m, other.item, u"SHGame.SHInventory_Ammo"))
                            if (Field<uint8_t>(m, Needed(m, *ammo, u"m_AmmoDef"), u"m_GunType") == Inside(m, spec(*one), u"m_30Fire").Get<uint8_t>(u"m_GunType"))
                                loads += other.amount;
                shoots |= Field<int32_t>(m, *one, u"m_Ammo") > 0 || loads > 0;
            }
            for (const auto& [name, has] : { std::pair{ u"DefaultMeleeWeaponIdentifier", strikes }, std::pair{ u"DefaultFireWeaponIdentifier", shoots }, std::pair{ u"DefaultGadgetIdentifier", gadget } })
                KeepInMind(m, state, memory, m.NameFrom(name), has ? &service : nullptr); // only whether there is something counts
        }

        // Whether it may attack now, as far as the manager is concerned, and from where the manager wants it to come
        void AskManager(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            bool& attacks = Field<bool>(m, service, u"m_Attacker");
            Vector& way = Field<Vector>(m, service, u"m_DirectionFromEnemy");
            attacks = false, way = {};
            ScriptObject* const manager = As(m, state.thoughts, u"SHGameAI.SHAIManager");
            if (!manager)
                return;
            ScriptObject& services = Needed(m, *manager, u"m_Services");
            ScriptObject* const me = Field<ScriptObject*>(m, service, u"m_Me");
            if (ScriptObject* const chooses = As(m, ServiceOf(m, services, u"AttackerSelection"), u"SHGameAI.SHAIGlobalServiceAttackerSelection"))
            {
                ScriptObject* const now = Field<ScriptObject*>(m, *chooses, u"m_ActiveAttacker");
                const bool here = me && IsThere(m, *m.Use(me));
                attacks = here ? AreSame(m, *me, now) : !now || !IsThere(m, *m.Use(now));
            }
            if (ScriptObject* const divides = As(m, ServiceOf(m, services, u"SpaceDivision"), u"SHGameAI.SHAIGlobalServiceSpaceDivision"))
            {
                const ScriptArray& all = Field<ScriptArray>(m, *divides, u"m_PositionRequests");
                for (int32_t i = 0; i < all.count; i++)
                {
                    const Members one = InList(m, *divides, u"m_PositionRequests", all, i);
                    const ScriptArray& requests = one.Get<ScriptArray>(u"m_GroupPositionRequests");
                    if (requests.count <= 0)
                        throw ScriptError("a place in a group that nobody asked for");
                    if (AreSame(m, Needed(m, The(m, At(requests, requests.count - 1)), u"m_Me"), me))
                    {
                        way = one.Get<Vector>(u"m_DesiredDirection");
                        break;
                    }
                }
            }
        }

        // 82D101A0
        void LookAtBody(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            const Mind mind{ m, service };
            ScriptObject &bridge = mind.Bridge(), &memory = mind.Memory(), &body = Needed(m, bridge, u"m_Pawn");
            const auto yes = [&](const char16_t* name) -> bool& { return Field<bool>(m, service, name); };
            const auto one = [&](const char16_t* name) -> ScriptObject*& { return Field<ScriptObject*>(m, service, name); };
            const auto agent = [&](ScriptObject* of, const char16_t* cls) { return of ? As(m, AgentOf(m, state, of), cls) : nullptr; };
            Field<float>(m, service, u"m_Time") = Field<float>(m, The(m, WorldInfo(state)), u"TimeSeconds");
            const float most = float(Field<int32_t>(m, body, u"HealthMax"));
            Field<float>(m, service, u"m_HealthPercentage") = float(Field<int32_t>(m, body, u"Health")) * 100.0f / most;
            Field<float>(m, service, u"m_HealthMax") = most;
            RememberPart(m, state, memory, body, u"AI_StaminaRunPercentage", u"m_Stamina", u"m_MaximalStamina");
            RememberPart(m, state, memory, body, u"AI_StaminaCombatPercentage", u"m_CombatStamina", u"m_MaximalCombatStamina");
            yes(u"m_CanBeAnAttacker") = true;
            Field<float>(m, service, u"m_DeltaTime") = Field<float>(m, bridge, u"m_DeltaTime");
            LookAtThings(m, state, service, memory, body);

            const auto is = [&](PersonState which) { return HasPawnState(m, body, which); };
            yes(u"m_InStrafeMode") = is(kStrafes), yes(u"m_InCombat") = is(kFights), yes(u"m_Blocking") = is(kBlocks), yes(u"m_Interacting") = is(kInteracts);
            ScriptObject*& enemy = one(u"m_CloseCombatEnemy");
            if (!is(kCloseCombat))
                enemy = nullptr;
            else if (ScriptObject* const other = ThingOf(m, body, kCloseCombat, u"SHGame.SHPawn"); !enemy || As(m, Field<ScriptObject*>(m, *m.Use(enemy), u"m_WrappedObject"), u"SHGame.SHPawn") != other)
                enemy = agent(other, u"SHGameAI.AIAgentPawn");
            yes(u"m_ScriptDriven") = is(kScripted), yes(u"m_Stunned") = is(kStunned), yes(u"m_KnockedDown") = is(kLies);
            one(u"m_DoorPeeked") = is(kPeeks) ? agent(ThingOf(m, body, kPeeks, u"SHGame.Door"), u"SHGameAI.AIAgentDoor") : nullptr;
            yes(u"m_CanJump") = Field<bool>(m, body, u"bJumpCapable");
            ScriptObject* const base = Field<ScriptObject*>(m, body, u"Base");
            if (ScriptObject*& on = one(u"m_BasedOn"); !base)
                on = nullptr;
            else if (!on || As(m, Field<ScriptObject*>(m, *m.Use(on), u"m_WrappedObject"), u"Engine.Actor") != base)
                on = agent(base, u"SHGameAI.AIAgentActor");

            ScriptObject* const player = As(m, Field<ScriptObject*>(m, bridge, u"m_Controller"), u"SHGame.SHPlayerController");
            constexpr uint8_t kFilm = 5, kMiddle = 1;
            yes(u"m_PlayerDriven") = player != nullptr, yes(u"m_CinematicMode") = player && FilmMode(m, *player) == kFilm;
            ScriptObject* const game = As(m, Field<ScriptObject*>(m, Needed(m, body, u"WorldInfo"), u"Game"), u"SHGame.SHGameInfo");
            Field<uint8_t>(m, service, u"m_GameDifficulty") = game ? GameDifficulty(m, state, *game) : kMiddle;
            Field<uint8_t>(m, service, u"m_AdventureDifficulty") = game ? AdventureDifficulty(m, state, *game) : kMiddle;
            yes(u"m_GameReady") = game && Field<bool>(m, *game, u"bGameIsReadyToGo");
            one(u"m_ActionPoint") = is(kAtPoint) ? agent(ThingOf(m, body, kAtPoint, u"SHGame.EntityBase"), u"SHGameAI.AIAgentActor") : nullptr;
            one(u"m_PushedObject") = is(kPushes) ? agent(ThingOf(m, body, kPushes, u"SHGame.EntityBase"), u"SHGameAI.AIAgentActor") : nullptr;

            constexpr uint32_t kChangeStyle = 8;
            ScriptObject& mesh = Needed(m, body, u"Mesh");
            one(u"m_LocomotionStyle") = Field<ScriptObject*>(m, mesh, u"LocomotionStyle");
            yes(u"m_LocomotionStyleFrozen") = IsForbidden(m, mesh, kChangeStyle);
            yes(u"m_LookAtEnabled") = Field<bool>(m, mesh, u"bIsLooking");

            // Films in which the player presses keys. The original also puts their keys together here, but does nothing with them.
            ScriptObject *&now = one(u"m_ScriptedInput"), *&next = one(u"m_ScriptedInputNew");
            const auto answer = [&](ScriptObject* request) -> uint8_t& { return Status(m, *m.Use(request)); };
            if (!player)
            {
                if (next)
                    answer(next) = kFailed;
                if (now)
                    answer(now) = kWaiting;
                now = next = nullptr;
            }
            else if (next && answer(next) == kWaiting)
            {
                if (now && answer(now) == kWaiting)
                    answer(now) = kFailed;
                now = std::exchange(next, nullptr);
            }
            if (now && answer(now) != kWaiting)
                now = nullptr;

            AskManager(m, state, service);
            ChangeBody(m, service, body);
        }

        // 82D110D8
        void MoveBody(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            ScriptObject &bridge = Mind{ m, service }.Bridge(), &body = Needed(m, bridge, u"m_Pawn");
            Field<bool>(m, body, u"bJumpCapable") = Field<bool>(m, service, u"m_CanJump");
            SetPawnState(m, body, kMayAttack, Field<bool>(m, service, u"m_CanBeAnAttacker"), nullptr);
            if (ScriptObject*& film = Field<ScriptObject*>(m, service, u"m_ScriptedInput"); film && Status(m, *m.Use(film)) != kWaiting)
            {
                if (ScriptObject* const player = As(m, Field<ScriptObject*>(m, bridge, u"m_Controller"), u"SHGame.SHPlayerController"))
                    SwitchCommandSet(m, state, *player, m.NameFrom(u"Game"), m.NameFrom(u"ScriptedBehaviour"), false, false);
                film = nullptr;
            }
            ChangeBody(m, service, body);
        }

        // ---- What the player presses, and where the camera looks (SHGameAI.SHAIServiceInput) ----

        // 82CE1638
        void LookAtInput(ScriptMachine& m, ScriptObject& service)
        {
            ScriptObject &bridge = Mind{ m, service }.Bridge();
            if (ScriptObject* const player = As(m, Field<ScriptObject*>(m, bridge, u"m_Controller"), u"SHGame.SHPlayerController"))
            {
                ScriptObject &body = Needed(m, bridge, u"m_Pawn"), &input = Needed(m, *player, u"PlayerInput");
                const auto vector = [&](const char16_t* name) -> Vector& { return Field<Vector>(m, service, name); };
                const Vector move = vector(u"m_InputMoveLocal") = Field<Vector>(m, body, u"InputMove");
                const float up = Field<float>(m, input, u"aLookUp"), side = Field<float>(m, input, u"aTurn");
                vector(u"m_InputRotationLocal") = Persons::Ahead(Rotator{ WholeNumber(up), WholeNumber(side), 0 });
                for (const auto& [to, from] : { std::pair{ u"m_CameraZoomingDesired", u"PressedZoom" }, std::pair{ u"m_CameraRevertingDesired", u"PressedCameraRevert" }, std::pair{ u"m_StrafingDesired", u"PressedStrafe" },
                         std::pair{ u"m_RunningDesired", u"PressedRun" }, std::pair{ u"m_BlockingDesired", u"PressedBlock" } })
                    Field<bool>(m, service, to) = Field<bool>(m, *player, from);
                vector(u"m_CameraInputVector") = { up, side, 0 };

                const Rotator view = Field<Rotator>(m, body, u"ViewRotation");
                const auto axes = Matrix::FromRotationAndOrigin(view, {}).m;
                vector(u"m_InputRotation") = Persons::Ahead(view);
                ScriptObject* const camera = As(m, Field<ScriptObject*>(m, *player, u"PlayerCamera"), u"SHGame.SHPlayerCamera");
                ScriptObject*& mode = Field<ScriptObject*>(m, service, u"m_CameraMode");
                bool &fixed = Field<bool>(m, service, u"m_CameraStatic"), &frozen = Field<bool>(m, service, u"m_CameraFrozen");
                Vector &way = vector(u"m_InputMoveGlobal"), &eyes = vector(u"m_CameraPosition");
                float& angle = Field<float>(m, service, u"m_CameraFOV");
                if (camera)
                {
                    const Members seen = Inside(m, *camera, u"CameraCache").Inside(u"POV");
                    vector(u"m_CameraRotation") = Persons::Ahead(seen.Get<Rotator>(u"Rotation"));
                    frozen = Field<bool>(m, *camera, u"bCameraStateFrozen");
                    ScriptObject* const looks = Field<ScriptObject*>(m, *camera, u"ActiveCameraMode");
                    mode = looks ? m.World().Refer(looks->type->id.package, looks->type->id.object) : nullptr;
                    const ScriptArray& others = Field<ScriptArray>(m, *camera, u"CameraActors");
                    fixed = (others.count > 0 && InList(m, *camera, u"CameraActors", others, others.count - 1).Get<ScriptObject*>(u"CameraActor")) || Field<ScriptArray>(m, *camera, u"CameraPaths").count > 0;
                    const auto along = [&](int i) { return MulAdd(axes[1][i], move.y, MulAdd(axes[0][i], move.x, axes[2][i] * move.z)); };
                    way = { along(0), along(1), along(2) };
                    eyes = seen.Get<Vector>(u"Location"), angle = seen.Get<float>(u"FOV");
                }
                else
                {
                    mode = nullptr, fixed = frozen = false;
                    way = { MulAdd(axes[1][0], move.y, MulAdd(axes[0][0], move.x, axes[2][0] * move.z)), MulAdd(axes[0][1], move.x, MulAdd(axes[2][1], move.z, axes[1][1] * move.y)),
                        MulAdd(axes[0][2], move.x, MulAdd(axes[2][2], move.z, axes[1][2] * move.y)) };
                    const Vector at = Field<Vector>(m, body, u"Location"); // which the original adds although it is in the eyes' place already
                    eyes = at + EyesOf(m, body), angle = 90.0f;
                }
            }

            const char16_t *const commands = u"m_ActualPlayerCommands", *const waiting = u"m_InputRequestsBuffered";
            ScriptArray& all = Field<ScriptArray>(m, service, commands);
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members one = InList(m, service, commands, all, i);
                const CommandPlace what(one.Inside(u"m_Command"));
                if (IsUnderWay(LookAfter(m, what)))
                    continue;
                const ScriptArray& list = Field<ScriptArray>(m, service, waiting);
                for (int32_t k = 0; k < list.count; k++)
                    if (At(list, k) == one.Get<ScriptObject*>(u"m_Input"))
                    {
                        ClearUpBehind(m, service, k, one.Get<uint8_t>(u"m_OperationAfterFinish"), one.Get<uint8_t>(u"m_SolveRule") == 0);
                        break;
                    }
                LetGo(m, what);
                RemoveFromArray(ElementOf(m, service, commands), all, i--, 1);
            }
            const ScriptArray& more = Field<ScriptArray>(m, service, u"m_InputRequests");
            for (int32_t i = 0; i < more.count; i++)
                Append(m, service, waiting, At(more, i));
        }

        // 82CE1DF0: other keys for a while, as a step of the level wants them
        void ChangeKeys(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& request)
        {
            enum : uint8_t { kOff, kOn, kUsual, kAgain };
            if (!Is(m, request, u"SHGameAI.SHAIServiceRequestSetInputRules"))
                return;
            ScriptObject* const player = As(m, Field<ScriptObject*>(m, Mind{ m, service }.Bridge(), u"m_Controller"), u"SHGame.SHPlayerController");
            ScriptObject* const input = player ? As(m, Field<ScriptObject*>(m, *player, u"PlayerInput"), u"OurGameInput.OurPlayerInput") : nullptr;
            ScriptObject* const layer = input ? As(m, LayerOfInput(m, input, m.NameFrom(u"Rules")), u"OurGameInput.InputLayer_Rules") : nullptr;
            if (!layer)
                return;
            const ScriptName name = m.NameFrom(u"CommandSetForScriptedKismetInput");
            const uint8_t how = Field<uint8_t>(m, request, u"m_Operation");
            if (how == kOff)
            {
                LetGoOfKeys(m, state, *input);
                RemoveCommandSet(m, *layer, name);
                SwitchLayer(m, *layer, false, nullptr);
                const ObjectVariable& to = VariableOf(m, *input->type, u"KeyAliasesToReactivate");
                CopyValue(to, input->data + to.offset, reinterpret_cast<const std::byte*>(&Field<ScriptArray>(m, service, u"m_AliasesToReactivate")));
            }
            else if (how == kUsual)
                RemoveCommandSet(m, *layer, name), RemoveRules(m, *layer), SwitchLayer(m, *layer, true, nullptr);
            else if (how == kOn)
            {
                LetGoOfKeys(m, state, *input);
                RemoveCommandSet(m, *layer, name);
                if (const ScriptArray& keys = Field<ScriptArray>(m, request, u"m_CustomBinding"); keys.count > 0)
                {
                    AddCommandSet(m, *layer, name, true, [&](const Members& set) {
                        set.Get<ScriptName>(u"Base") = m.NameFrom(u"Default"), set.Get<ScriptName>(u"InputAliases") = m.NameFrom(u"Rules");
                        CopyValue(VariableOf(m, set.Type(), u"Bindings"), reinterpret_cast<std::byte*>(&set.Get<ScriptArray>(u"Bindings")), reinterpret_cast<const std::byte*>(&keys));
                    });
                    constexpr std::byte kAxis{ 4 };
                    ScriptArray& events = Field<ScriptArray>(m, *layer, u"AcceptableEvents"); // 82A426E0
                    if (std::find(events.data, events.data + events.count, kAxis) == events.data + events.count)
                    {
                        InsertInArray(ElementOf(m, *layer, u"AcceptableEvents"), events, events.count, 1);
                        events.data[events.count - 1] = kAxis;
                    }
                }
                RemoveRules(m, *layer);
                SwitchLayer(m, *layer, true, nullptr);
                const ScriptArray& rules = Field<ScriptArray>(m, request, u"m_Rules"); // function 372, 82A47A68
                for (int32_t i = 0; i < rules.count; i++)
                    AddRule(m, *layer, The(m, At(rules, i)));
            }
            else if (how == kAgain)
                RestartRules(m, *layer);
            // VERIFIED_NOOP: then it says whether the controller's tilting counts (functions 1116, 1120 and 1128), which only another console has: here they end in 82A0BD40, which is empty
        }

        // 82CE1C50
        void AnswerInput(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            Empty(m, service, u"m_InputRequests");
            if (Field<ScriptArray>(m, service, u"m_ActualPlayerCommands").count == 0)
                Refuse(m, service, u"m_InputRequestsBuffered");
            const ScriptArray& others = Field<ScriptArray>(m, service, u"m_OtherRequests");
            for (int32_t i = 0; i < others.count; i++)
                ChangeKeys(m, state, service, The(m, At(others, i)));
            Refuse(m, service, u"m_OtherRequests");
            Field<Vector>(m, service, u"m_LastMoveGlobal") = Field<Vector>(m, service, u"m_InputMoveGlobal");
        }

        // ---- Requests for other minds (SHGameAI.SHAIServiceExternalCommunication), 82CE1408 ----

        void TellOthers(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            const ScriptArray& all = Field<ScriptArray>(m, service, u"m_NewRequests");
            for (int32_t i = 0; i < all.count; i++) // 82CE1328
            {
                ScriptObject& request = The(m, At(all, i));
                ScriptObject* const passed = Field<ScriptObject*>(m, request, u"m_RequestToPass");
                Status(m, request) = kDone;
                if (ScriptObject* const target = Field<ScriptObject*>(m, request, u"m_Target"))
                {
                    if (ScriptObject* const person = As(m, Field<ScriptObject*>(m, The(m, target), u"m_WrappedObject"), u"SHGame.SHPawn"))
                        PassOrder(m, The(m, TakesOrders(m, person)), The(m, passed));
                    else
                        Status(m, request) = kFailed;
                }
                else if (state.thoughts)
                    PassToService(m, The(m, state.thoughts), The(m, passed));
                else
                    Status(m, request) = kFailed;
            }
            Empty(m, service, u"m_NewRequests");
        }

        // ---- Ways (SHGameAI.SHAIServiceNavigation) ----

        // 82CFA7A0
        void FindWay(ScriptMachine& m, ScriptObject& request)
        {
            if (!Is(m, request, u"SHGameAI.AIRequestPath"))
                Status(m, request) = kFailed;
            else if (!Field<bool>(m, request, u"m_Suspended"))
                throw NotWritten("a character looks for a way");
        }

        // 82CFA380
        void FindWays(ScriptMachine& m, ScriptObject& service)
        {
            const ScriptArray& all = Field<ScriptArray>(m, service, u"m_Requests");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject& request = The(m, At(all, i)); Status(m, request) == kWaiting)
                    FindWay(m, request);
            ForgetAnswered(m, service, u"m_Requests");
        }

        // 82CFA560: new requests wait until the manager lets them search. Of those of the usual kind only the newest counts.
        void TakeWays(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            const ScriptArray& fresh = Field<ScriptArray>(m, service, u"m_NewRequests");
            if (fresh.count > 0)
            {
                ScriptObject* const manager = As(m, state.thoughts, u"SHGameAI.SHAIManager");
                ScriptObject* const shared = manager ? As(m, ServiceOf(m, Needed(m, *manager, u"m_Services"), u"Navigation"), u"SHGameAI.SHAIGlobalServiceNavigation") : nullptr;
                for (int32_t i = 0; i < fresh.count; i++)
                {
                    ScriptObject& request = The(m, At(fresh, i));
                    const bool searches = Is(m, request, u"SHGameAI.AIRequestPath");
                    if (shared && searches) // 82CF8D30
                        Append(m, *shared, u"m_Requests", &request);
                    else if (shared)
                        Status(m, request) = kFailed;
                    else if (searches)
                        Field<bool>(m, request, u"m_Suspended") = false;
                }
                for (int32_t i = 0; i < fresh.count; i++)
                    Append(m, service, u"m_Requests", At(fresh, i));
                Empty(m, service, u"m_NewRequests");
            }
            constexpr uint8_t kUsual = 0;
            bool any = false;
            const ScriptArray& all = Field<ScriptArray>(m, service, u"m_Requests");
            for (int32_t i = all.count; i-- > 0;)
                if (ScriptObject* const way = As(m, At(all, i), u"SHGameAI.AIRequestPath"); way && Field<uint8_t>(m, *way, u"m_PathRequestType") == kUsual)
                    if (std::exchange(any, true))
                        Status(m, *way) = kFailed;
        }
    }

    void ClearUpBehind(ScriptMachine& m, ScriptObject& service, int32_t at, uint8_t how, bool with_it)
    {
        enum : uint8_t { kOnlyIt, kThoseBefore, kAllOthers };
        const char16_t* const name = u"m_InputRequestsBuffered";
        const ObjectVariable& element = ElementOf(m, service, name);
        ScriptArray& list = Field<ScriptArray>(m, service, name);
        if (how == kOnlyIt && with_it)
            RemoveFromArray(element, list, at, 1);
        else if (how == kThoseBefore)
            RemoveFromArray(element, list, 0, at + with_it);
        else if (how == kAllOthers)
        {
            ScriptObject* const it = At(list, at);
            ResizeArray(element, list, with_it ? 0 : 1);
            if (!with_it)
                *reinterpret_cast<ScriptObject**>(list.data) = it;
        }
    }

    bool IsInteresting(ScriptMachine& m, ScriptObject& agent, bool to_aim_at) { return Interests(m, agent, to_aim_at); }

    bool TickServiceOfMind(ScriptMachine& m, EngineState& state, ScriptObject& service, bool late)
    {
        const auto is = [&](const char16_t* cls) { return IsJust(m, service, cls); };
        if (is(u"SHGameAI.SHAIServiceDebug"))
            return true; // 82882AD0
        if (is(u"SHGameAI.AIServiceScriptControl"))
            return late ? DropOrders(m, state, service) : TakeOrders(m, state, service), true;
        if (is(u"SHGameAI.SHAIServiceCollectLocalInformation"))
            return late ? void() : LookAround(m, state, service), true;
        if (is(u"SHGameAI.SHAIServiceExternalCommunication"))
            return late ? TellOthers(m, state, service) : void(), true;
        if (is(u"SHGameAI.SHAIServiceNavigation"))
            return late ? TakeWays(m, state, service) : FindWays(m, service), true;
        if (is(u"SHGameAI.SHAIServiceState"))
            return late ? MoveBody(m, state, service) : LookAtBody(m, state, service), true;
        if (is(u"SHGameAI.SHAIServiceInput"))
            return late ? AnswerInput(m, state, service) : LookAtInput(m, service), true;
        if (is(u"SHGameAI.SHAIServiceResourcesPlayer"))
            return TickResources(m, state, service, late), true;
        if (is(u"SHGameAI.SHAIServicePathFollowingSteering2"))
            return late ? FollowPath(m, state, service) : void(), true;
        if (is(u"SHGameAI.SHAIServiceMemory"))
            return late ? void() : RememberOthers(m, state, service), true;
        return false;
    }
}
