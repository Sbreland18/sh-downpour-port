#include "thinking.h"
#include "conditions.h"
#include "ai_commands.h"
#include "ai_orders.h"
#include "behaviour_parts.h"
#include "behaviours.h"
#include "crowds.h"
#include "level_steps.h"
#include "mind_actions.h"
#include "mind_ends.h"
#include "mind_services.h"
#include "minds.h"
#include "sequences.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <list>
#include <string>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum Life : uint8_t { kBegins = 1, kGoesOn = 2, kEnds = 3, kGone = 4 }; // m_Status of what a brain consists of
        enum Answer : uint8_t { kWaiting = 0, kDone = 1, kFailed = 2 };         // m_Status of a request
        enum Kind : uint8_t { kUnknown = 0, kPlayer = 1, kSomebody = 2 };       // m_AgentPawnType
        constexpr uint8_t kCustomAction = 21;                                   // m_InteractionId

        // An object that has to be there: the original reads on behind nothing
        ScriptObject& The(ScriptMachine& m, ScriptObject* o)
        {
            if (!o)
                throw ScriptError("something that thinking needs is not there");
            return *m.Use(o);
        }

        // Whether an object is of just this class, not of one that is made from it
        bool IsJust(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Use(&o)->type->id == m.Program().Find(cls); }

        std::string KindOf(ScriptMachine& m, ScriptObject& o)
        {
            const std::u16string name = m.Program().Name(m.Use(&o)->type->id);
            return std::string(name.begin(), name.end());
        }

        uint8_t& Status(ScriptMachine& m, ScriptObject& o) { return Field<uint8_t>(m, o, u"m_Status"); }
        ScriptObject& Needed(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return The(m, Field<ScriptObject*>(m, o, name)); }

        ScriptObject& LastOf(ScriptMachine& m, const ScriptArray& list)
        {
            if (list.count <= 0)
                throw ScriptError("the last request of a group without any");
            return The(m, At(list, list.count - 1));
        }

        // 82D056B0, 82CF5E78: requests that are answered go, and the others stay in order
        void ForgetAnswered(ScriptMachine& m, const ObjectVariable& element, ScriptArray& requests)
        {
            for (int32_t i = requests.count; i-- > 0;)
                if (Status(m, The(m, At(requests, i))) != kWaiting)
                    RemoveFromArray(element, requests, i, 1);
        }
        void ForgetAnswered(ScriptMachine& m, ScriptObject& o, const char16_t* list) { ForgetAnswered(m, ElementOf(m, o, list), Field<ScriptArray>(m, o, list)); }

        // 82D05520, 82D076E0: agents without what they stood for go
        void ForgetLost(ScriptMachine& m, ScriptObject& o, const char16_t* list)
        {
            ScriptArray& agents = Field<ScriptArray>(m, o, list);
            for (int32_t i = agents.count; i-- > 0;)
                if (!IsThere(m, The(m, At(agents, i))))
                    RemoveFromArray(ElementOf(m, o, list), agents, i, 1);
        }

        void Empty(ScriptMachine& m, ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0); }

        // What an agent stands for, as an actor. 82D04078
        ScriptObject* ActorOf(ScriptMachine& m, ScriptObject& agent) { return As(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"), u"Engine.Actor"); }
        ScriptObject* PersonOf(ScriptMachine& m, ScriptObject& agent) { return As(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"), u"SHGame.SHPawn"); }

        // 82CBA998: whether an agent is of the class of the other one, or of one made from it, and stands for the same
        bool StandsForSame(ScriptMachine& m, ScriptObject& agent, ScriptObject& other)
        {
            return m.Program().IsA(m.Use(&agent)->type->id, m.Use(&other)->type->id) && Field<ScriptObject*>(m, agent, u"m_WrappedObject") == Field<ScriptObject*>(m, other, u"m_WrappedObject");
        }

        // Function 296 of an agent
        bool IsSame(ScriptMachine& m, ScriptObject& agent, ScriptObject& other)
        {
            if (Is(m, agent, u"SHGameAI.AIAgentPawn")) // 82CBB918
            {
                if (!Is(m, other, u"SHGameAI.AIAgentPawn"))
                    return false;
                const bool players = Field<uint8_t>(m, agent, u"m_AgentPawnType") == kPlayer && Field<uint8_t>(m, other, u"m_AgentPawnType") == kPlayer;
                if (!players && !StandsForSame(m, agent, other))
                    return false;
                if (!IsJust(m, agent, u"SHGameAI.AIAgentAttacker"))
                    return true;
                if (!Is(m, other, u"SHGameAI.AIAgentAttacker")) // 82CBB340 reads on behind an agent that is no attacker
                    throw ScriptError("the attack of somebody who does not attack");
                return Field<ScriptObject*>(m, agent, u"m_AttackAction") == Field<ScriptObject*>(m, other, u"m_AttackAction");
            }
            if (!StandsForSame(m, agent, other))
                return false;
            if (Is(m, agent, u"SHGameAI.AIAgentInteract")) // 82CBB408
            {
                if (!Is(m, other, u"SHGameAI.AIAgentInteract") || Field<uint8_t>(m, agent, u"m_InteractionId") != Field<uint8_t>(m, other, u"m_InteractionId"))
                    return false;
                if (Is(m, agent, u"SHGameAI.AIAgentInteractCustomAction")) // 82CBB4E8
                {
                    if (!Is(m, other, u"SHGameAI.AIAgentInteractCustomAction"))
                        return false;
                    ScriptObject *user = Field<ScriptObject*>(m, agent, u"m_User"), *another = Field<ScriptObject*>(m, other, u"m_User");
                    return user == another || (user && AreSame(m, The(m, user), another));
                }
            }
            return true;
        }

        // 82CF8B20: the areas that have a say about somebody: for whom they are meant, where they are, and both
        void FindAreas(ScriptMachine& m, ScriptObject& memory, ScriptObject& agent)
        {
            const ScriptArray& all = Field<ScriptArray>(m, memory, u"m_InfluenceAgents");
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject& one = The(m, At(all, i));
                if (!IsThere(m, one))
                    continue;
                ScriptObject& area = The(m, As(m, Field<ScriptObject*>(m, one, u"m_WrappedObject"), u"SHGameAI.SHAISphereOfInfluence"));
                bool concerns = false, covers = false;
                if (Field<bool>(m, area, u"m_IsEnabled"))
                {
                    ScriptObject& person = Needed(m, agent, u"m_WrappedObject");
                    const ScriptArray& kinds = Field<ScriptArray>(m, area, u"m_AffectedMonsters"); // 82D00150
                    for (int32_t k = 0; k < kinds.count && !concerns; k++)
                        concerns = !At(kinds, k) || m.Program().IsA(person.type->id, m.Use(At(kinds, k))->stored);
                    ScriptObject* actor = &The(m, As(m, &person, u"Engine.Actor")); // 82D001F0
                    ScriptObject& shape = Needed(m, area, u"m_AreaCovering");
                    const Vector &there = Field<Vector>(m, *actor, u"Location"), &here = Field<Vector>(m, area, u"Location");
                    const Vector way{ here.x - there.x, here.y - there.y, here.z - there.z };
                    if (IsJust(m, shape, u"SHGameAI.SHAIAreaCoveringVolume")) // 82CB8180
                    {
                        if (ScriptObject* volume = Field<ScriptObject*>(m, shape, u"m_CoveringVolume"))
                        {
                            const ScriptArray& touching = Field<ScriptArray>(m, The(m, volume), u"Touching");
                            for (int32_t k = 0; k < touching.count; k++)
                                covers |= At(touching, k) == actor;
                        }
                    }
                    else if (IsJust(m, shape, u"SHGameAI.SHAIAreaCoveringSphere")) // 82CB7F68
                    {
                        const float radius = Field<float>(m, shape, u"m_Radius");
                        covers = MulAdd(way.y, way.y, MulAdd(way.z, way.z, way.x * way.x)) < radius * radius;
                    }
                    else if (IsJust(m, shape, u"SHGameAI.SHAIAreaCoveringCylinder")) // 82CB7D28
                    {
                        const float radius = Field<float>(m, shape, u"m_Radius");
                        covers = !(MulAdd(way.y, way.y, way.x * way.x) >= radius * radius) && std::fabs(way.z) < Field<float>(m, shape, u"m_Height");
                    }
                    else
                        throw NotWritten("another shape of an area: " + KindOf(m, shape));
                }
                if (concerns)
                    Append(m, agent, u"m_PotencialSpheresOfInfluence", &one);
                if (covers)
                    Append(m, agent, u"m_AllSpheresThatCoverMe", &one);
                if (covers && concerns)
                    Append(m, agent, u"m_SpheresOfInfluence", &one);
            }
        }
    }

    // A service by its name, if there is one. 82A7AF58
    ScriptObject* ServiceOf(ScriptMachine& m, ScriptObject& services, const char16_t* name)
    {
        const ScriptArray &names = Field<ScriptArray>(m, services, u"m_ServiceNameBackup"), &all = Field<ScriptArray>(m, services, u"m_ServiceBackup");
        const ScriptName wanted = m.NameFrom(name);
        for (int32_t i = 0; i < std::min(names.count, all.count); i++)
            if (reinterpret_cast<const ScriptName*>(names.data)[i] == wanted)
                return At(all, i);
        return nullptr;
    }

    namespace
    {
        // 82CBBBE8: who the agent stands for; which areas concern them, now and then; and where they will soon be
        void TickPerson(ScriptMachine& m, EngineState& state, ScriptObject& agent, ScriptObject& manager)
        {
            const auto played = [&](ScriptObject& person) { // 8267D490
                ScriptObject* controller = Field<ScriptObject*>(m, person, u"Controller");
                return controller && Field<bool>(m, The(m, controller), u"bIsPlayer");
            };
            ScriptObject* person = PersonOf(m, agent);
            uint8_t& kind = Field<uint8_t>(m, agent, u"m_AgentPawnType");
            if (kind == kUnknown)
            {
                if (person)
                    kind = played(*person) ? kPlayer : kSomebody;
            }
            else if (kind == kPlayer && !(person && played(*person)))
            {
                // The player is somebody else now. The original also asks to hear when that one is removed.
                ScriptObject* controller = FirstPlayer(m, state);
                if (ScriptObject* now = controller ? Field<ScriptObject*>(m, *controller, u"Pawn") : nullptr)
                {
                    Field<ScriptObject*>(m, agent, u"m_WrappedObject") = now;
                    person = As(m, now, u"SHGame.SHPawn");
                }
            }
            const float now = Now(m, state);
            if (float& next = Field<float>(m, agent, u"m_SphereOfInfluenceRecalculationTime"); !(next >= now))
            {
                next = Field<float>(m, agent, u"m_SphereOfInfluenceRecalculationDelay") + now;
                for (const char16_t* list : { u"m_SpheresOfInfluence", u"m_PotencialSpheresOfInfluence", u"m_AllSpheresThatCoverMe" })
                    Empty(m, agent, list);
                if (person)
                    if (ScriptObject* memory = As(m, ServiceOf(m, Needed(m, manager, u"m_Services"), u"Memory"), u"SHGameAI.SHAIGlobalServiceMemory"))
                        FindAreas(m, *memory, agent);
            }
            ScriptObject* controller = person ? Field<ScriptObject*>(m, *person, u"Controller") : nullptr;
            if (!controller || !m.Program().Implements(m.Use(controller)->type->id, m.Program().Find(u"SHGame.SHCommonAIControllerInterface")))
                return;
            if (ScriptObject* brain = Field<ScriptObject*>(m, *controller, u"m_BrainWrapper"))
            {
                ScriptObject* memory = As(m, ServiceOf(m, Needed(m, *brain, u"m_Services"), u"Memory"), u"SHGameAI.SHAIServiceMemory");
                Field<Vector>(m, agent, u"m_FuturePosition") = Field<Vector>(m, The(m, memory), u"m_FuturePosition");
            }
        }

    }

    void TickAgent(ScriptMachine& m, EngineState& state, ScriptObject& agent, ScriptObject& manager)
    {
        if (Is(m, agent, u"SHGameAI.AIAgentPawn"))
            TickPerson(m, state, agent, manager);
        else if (Is(m, agent, u"SHGameAI.AIAgentInterestingPoint")) // 82CBB738
        {
            ScriptObject* const point = As(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"), u"SHGame.InterestingPoint");
            Field<bool>(m, agent, u"m_ForLookAt") = point && Field<bool>(m, *point, u"m_LookAt"); // 8262AF60
            Field<bool>(m, agent, u"m_ForAimAt") = point && Field<bool>(m, *point, u"m_AimAt");   // 82B925E8
        }
        else if (Is(m, agent, u"SHGameAI.AIAgentInteractCustomAction")) // 82CBB610
        {
            ScriptObject* const point = As(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"), u"SHGame.ActionPoint2");
            const int32_t which = point ? Field<int32_t>(m, *point, u"m_ActiveCompIndex") : -1;
            ScriptObject* const part = which == -1 ? nullptr : As(m, At(Field<ScriptArray>(m, *point, u"m_CompList"), which), u"SHGame.ActionPoint2Component_CustomAction");
            if (!part)
                return;
            ScriptObject* const user = As(m, Field<ScriptObject*>(m, Needed(m, agent, u"m_User"), u"m_WrappedObject"), u"SHGame.SHPawn");
            const uint8_t who = Field<uint8_t>(m, The(m, user), u"m_PawnType");
            const ScriptArray& all = Field<ScriptArray>(m, *part, u"m_AllowedUsers"); // 82B255D8
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members one = InList(m, *part, u"m_AllowedUsers", all, i);
                if (one.Get<uint8_t>(u"m_PawnType") != who)
                    continue;
                if (one.Get<ScriptName>(u"m_AnimAction") == ScriptName{})
                    return;
                const float least = one.Get<float>(u"m_MinimalActionLength"), most = one.Get<float>(u"m_MaximalActionLength");
                const Members idle = Inside(m, agent, u"m_MaxIdleTime");
                idle.Get<float>(u"m_Value") = (most + least) * 0.5f, idle.Get<float>(u"m_PM") = (most - least) * 0.5f;
                return;
            }
        }
    }

    namespace
    {

        // Function 340 of the services that weigh requests against each other: 82CF64C0, 82CF9380. All requests of the same person
        // are together, the newest last.
        void AddToGroup(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& request, const char16_t* cls, const char16_t* groups, const char16_t* requests)
        {
            if (!Is(m, request, cls))
            {
                Status(m, request) = kFailed;
                return;
            }
            ScriptObject& who = Needed(m, request, u"m_Me");
            if (!IsThere(m, who))
                return;
            ScriptArray& all = Field<ScriptArray>(m, service, groups);
            int32_t which = 0;
            while (which < all.count && !AreSame(m, who, Field<ScriptObject*>(m, LastOf(m, InList(m, service, groups, all, which).Get<ScriptArray>(requests)), u"m_Me")))
                which++;
            const bool attack = Is(m, service, u"SHGameAI.SHAIGlobalServiceAttackerSelection");
            if (which == all.count)
            {
                InsertInArray(ElementOf(m, service, groups), all, which, 1);
                if (attack)
                    InList(m, service, groups, all, which).Get<float>(u"m_LastTimeStamp") = Now(m, state);
            }
            const Members group = InList(m, service, groups, all, which);
            ScriptArray& list = group.Get<ScriptArray>(requests);
            InsertInArray(group.ElementOf(requests), list, list.count, 1);
            reinterpret_cast<ScriptObject**>(list.data)[list.count - 1] = &request;
            (attack ? group.Get<bool>(u"m_UpdateNeeded") : Field<bool>(m, service, u"m_ForcedUpdate")) = true;
        }

        void AddNew(ScriptMachine& m, EngineState& state, ScriptObject& service, const char16_t* cls, const char16_t* groups, const char16_t* requests)
        {
            ForgetAnswered(m, service, u"m_NewRequests");
            const ScriptArray& all = Field<ScriptArray>(m, service, u"m_NewRequests");
            for (int32_t i = 0; i < all.count; i++)
                AddToGroup(m, state, service, The(m, At(all, i)), cls, groups, requests);
            Empty(m, service, u"m_NewRequests");
        }

        // How much somebody wants to attack: more with the time since they last could
        float WeightOf(ScriptMachine& m, const Members& group, float now)
        {
            ScriptObject& request = LastOf(m, group.Get<ScriptArray>(u"m_GroupAttackerRequests"));
            const float least = Field<float>(m, request, u"m_WeightBase"), most = Field<float>(m, request, u"m_WeightMax");
            const float weight = MulAdd(now - group.Get<float>(u"m_LastTimeStamp"), Field<float>(m, request, u"m_WeightIncrementPerSecond"), least);
            return std::fabs(weight < least ? least : !(weight >= most) ? weight : most);
        }

        // 82CF5FE0: who may attack now
        void SelectAttacker(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            constexpr const char16_t *kGroups = u"m_AttackerRequests", *kRequests = u"m_GroupAttackerRequests";
            AddNew(m, state, service, u"SHGameAI.SHAIServiceRequestGroupAttacker", kGroups, kRequests);
            ScriptArray& groups = Field<ScriptArray>(m, service, kGroups);
            ScriptObject*& attacker = Field<ScriptObject*>(m, service, u"m_ActiveAttacker");
            bool forced = false;
            int32_t active = -1;
            for (int32_t i = 0; i < groups.count;)
            {
                const Members group = InList(m, service, kGroups, groups, i);
                ScriptArray& requests = group.Get<ScriptArray>(kRequests); // 82CF5E78
                const ScriptObject* before = &LastOf(m, requests);
                ForgetAnswered(m, group.ElementOf(kRequests), requests);
                if (requests.count <= 0)
                {
                    RemoveFromArray(ElementOf(m, service, kGroups), groups, i, 1);
                    continue;
                }
                ScriptObject& newest = LastOf(m, requests);
                if (group.Get<bool>(u"m_UpdateNeeded") || &newest != before)
                {
                    group.Get<float>(u"m_ExclusiveTime") = Draw(m, Inside(m, newest, u"m_ExclusiveTimeWhenSelected"));
                    group.Get<float>(u"m_NormalTime") = Draw(m, Inside(m, newest, u"m_TimeAfterExclusive"));
                    group.Get<bool>(u"m_Forced") = Field<bool>(m, newest, u"m_ForcedChange");
                }
                if (AreSame(m, Needed(m, newest, u"m_Me"), attacker))
                    active = i;
                forced |= group.Get<bool>(u"m_Forced");
                i++;
            }
            const float now = Now(m, state);
            float& since = Field<float>(m, service, u"m_StartingTime");
            if (active >= 0)
            {
                const Members group = InList(m, service, kGroups, groups, active);
                const float normal = group.Get<float>(u"m_NormalTime");
                if (since + normal < now || (forced && group.Get<float>(u"m_ExclusiveTime") + since + normal < now))
                    group.Get<float>(u"m_LastTimeStamp") = now, active = -1;
            }
            if (active < 0)
            {
                attacker = nullptr;
                if (groups.count > 0)
                {
                    float sum = 0.0f;
                    for (int32_t i = 0; i < groups.count; i++)
                        sum = WeightOf(m, InList(m, service, kGroups, groups, i), now) + sum;
                    float left = float(m.random.Next()) * sum * 0x1.0002p-15f;
                    int32_t next = 0;
                    for (; next < groups.count - 1; next++)
                        if (!((left -= WeightOf(m, InList(m, service, kGroups, groups, next), now)) > 0.0f))
                            break;
                    since = now;
                    attacker = Field<ScriptObject*>(m, LastOf(m, InList(m, service, kGroups, groups, next).Get<ScriptArray>(kRequests)), u"m_Me");
                }
            }
            ScriptObject* player = FirstPlayer(m, state);
            if (ScriptObject* cheats = player ? As(m, Field<ScriptObject*>(m, *player, u"CheatManager"), u"SHGame.SHCheatManager") : nullptr; cheats && Field<bool>(m, *cheats, u"m_AIDebugGroup") && attacker)
                throw NotWritten("a mark above who may attack");
        }

        // 82CF9908: those around an enemy move apart on a circle, all but the leader, whom the others make room for
        void Spread(ScriptMachine& m, EngineState& state, ScriptObject& way, ScriptObject& service, ScriptObject& enemy, ScriptObject& leader)
        {
            constexpr const char16_t *kGroups = u"m_PositionRequests", *kRequests = u"m_GroupPositionRequests";
            constexpr float kCircle = 0x1.921fb6p+2f;
            constexpr double kWholeCircle = double(kCircle);
            struct One
            {
                float angle, next;
                bool gives_way;
                std::vector<ScriptObject*> requests;
            };
            Field<float>(m, way, u"m_NextRecalculationTime") = Draw(m, Inside(m, way, u"m_DistributionRecalculation")) + Now(m, state);
            const Vector middle = PlaceOf(m, enemy);
            ScriptArray& groups = Field<ScriptArray>(m, service, kGroups);
            std::vector<One> all;
            for (int32_t i = 0; i < groups.count; i++)
            {
                const ScriptArray& requests = InList(m, service, kGroups, groups, i).Get<ScriptArray>(kRequests);
                ScriptObject& me = Needed(m, LastOf(m, requests), u"m_Me");
                const float angle = TurnToAgent(m, middle, { 1.0f, 0.0f, 0.0f }, me);
                One one{ angle, angle, !AreSame(m, me, &leader), {} };
                for (int32_t k = 0; k < requests.count; k++)
                    one.requests.push_back(At(requests, k));
                all.insert(std::ranges::find_if(all, [&](const One& o) { return o.angle >= angle; }), std::move(one)); // 82CF95B0
            }

            // 82CF96A0: each goes towards the middle between its neighbours
            const size_t count = all.size();
            const float speed = Field<float>(m, way, u"m_SpeedOfConvergence");
            for (int32_t round = Field<int32_t>(m, way, u"m_MaximalNumberOfIterations"); round > 0; round--)
            {
                const auto on_circle = [&](float angle) { return float(std::fmod(double(angle), kWholeCircle)); };
                for (size_t i = 0; i < count; i++)
                    if (One& one = all[i]; one.gives_way)
                    {
                        const float before = all[(i + count - 1) % count].angle, after = all[(i + 1) % count].angle;
                        const float back = on_circle(one.angle - before + kCircle), ahead = on_circle(after - one.angle + kCircle);
                        one.next = on_circle(before + MulAdd(on_circle((ahead + back) * 0.5f), speed, (1.0f - speed) * back));
                    }
                for (One& one : all)
                    one.angle = one.next;
                if (count <= 1)
                    continue;
                if (all[0].angle > all[1].angle)
                    std::ranges::rotate(all, all.begin() + 1);
                if (all[count - 1].angle > all[count - 2].angle) // so in the original, though that is the right order: who is next to whom stays the same
                    std::ranges::rotate(all, all.end() - 1);
            }

            const ObjectVariable& element = ElementOf(m, service, kGroups);
            ResizeArray(element, groups, 0), ResizeArray(element, groups, int32_t(count));
            for (size_t i = 0; i < count; i++)
            {
                const One& one = all[i];
                const Members group = InList(m, service, kGroups, groups, int32_t(i));
                ScriptArray& requests = group.Get<ScriptArray>(kRequests);
                ResizeArray(group.ElementOf(kRequests), requests, int32_t(one.requests.size()));
                std::ranges::copy(one.requests, reinterpret_cast<ScriptObject**>(requests.data));
                ScriptObject& request = The(m, one.requests.back());
                const auto row = Matrix::FromRotationAndOrigin({ 0, WholeNumber(one.angle * 0x1.45f1cp+13f), 0 }, {}).m[0];
                const float far = Field<float>(m, request, u"m_MaximalDistance");
                const Vector end{ row[0] * far + middle.x, row[1] * far + middle.y, row[2] * far + middle.z };
                ScriptObject* const body = As(m, Field<ScriptObject*>(m, Needed(m, request, u"m_Me"), u"m_WrappedObject"), u"Engine.Actor");
                const float free = WorldLine(m, state, body, middle, end, Field<Vector>(m, way, u"m_CollisionExtent"), 9438).time;
                group.Get<Vector>(u"m_DesiredDirection") = { row[0] * free * far, row[1] * free * far, row[2] * free * far };
            }
        }

        // 82CF8E58: how those around somebody share the room
        void ShareRoom(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& services)
        {
            constexpr const char16_t *kGroups = u"m_PositionRequests", *kRequests = u"m_GroupPositionRequests";
            AddNew(m, state, service, u"SHGameAI.SHAIServiceRequestGroupPosition", kGroups, kRequests);
            ScriptArray& groups = Field<ScriptArray>(m, service, kGroups);
            for (int32_t i = 0; i < groups.count; i++) // the one after a group that goes has to wait for the next time
            {
                const Members group = InList(m, service, kGroups, groups, i);
                ForgetAnswered(m, group.ElementOf(kRequests), group.Get<ScriptArray>(kRequests));
                if (group.Get<ScriptArray>(kRequests).count <= 0)
                    RemoveFromArray(ElementOf(m, service, kGroups), groups, i, 1);
            }
            if (groups.count > 0)
            {
                ScriptObject& first = LastOf(m, InList(m, service, kGroups, groups, 0).Get<ScriptArray>(kRequests));
                ScriptObject* leader = Field<ScriptObject*>(m, first, u"m_Me");
                if (ScriptObject* attackers = As(m, ServiceOf(m, services, u"AttackerSelection"), u"SHGameAI.SHAIGlobalServiceAttackerSelection"))
                    if (ScriptObject* attacker = Field<ScriptObject*>(m, *attackers, u"m_ActiveAttacker"))
                        leader = attacker;
                const ScriptArray& ways = Field<ScriptArray>(m, service, u"m_Divisions");
                for (int32_t i = 0; i < ways.count; i++) // function 296
                {
                    ScriptObject& way = The(m, At(ways, i));
                    if (Is(m, way, u"SHGameAI.SHAIGroupSpaceDivisionGeneral"))
                        break;
                    if (!Is(m, way, u"SHGameAI.SHAIGroupSpaceDivisionNonmovables"))
                        throw NotWritten("how to share the room as " + KindOf(m, way));
                    ScriptObject* enemy = Field<ScriptObject*>(m, first, u"m_Enemy"); // 82CF9908
                    if (!enemy || !IsThere(m, The(m, enemy)) || !leader || !IsThere(m, The(m, leader)))
                        continue;
                    if (Field<float>(m, way, u"m_NextRecalculationTime") < Now(m, state) || Field<bool>(m, service, u"m_ForcedUpdate"))
                        Spread(m, state, way, service, *enemy, *leader);
                    break;
                }
                ScriptObject* player = FirstPlayer(m, state);
                if (ScriptObject* cheats = player ? As(m, Field<ScriptObject*>(m, *player, u"CheatManager"), u"SHGame.SHCheatManager") : nullptr; cheats && Field<bool>(m, *cheats, u"m_AIDebugGroup"))
                    throw NotWritten("lines that show how the room is shared");
            }
            Field<bool>(m, service, u"m_ForcedUpdate") = false;
        }

        // 82CF8C38: which searches for a way may go on now
        void AllowSearches(ScriptMachine& m, ScriptObject& service)
        {
            ForgetAnswered(m, service, u"m_Requests");
            const ScriptArray& all = Field<ScriptArray>(m, service, u"m_Requests");
            const int32_t most = Field<int32_t>(m, service, u"m_MaxPathFinds");
            for (int32_t i = 0; i < most && i != all.count; i++)
                Field<bool>(m, The(m, At(all, i)), u"m_Suspended") = false;
        }

        // Somebody becomes another's enemy, or no longer is one. AI_PlayerEnemies holds the agents that are after the player.
        void ChangeEnemy(ScriptMachine& m, EngineState& state, ScriptObject& memory, ScriptObject& request)
        {
            const ScriptName key = m.NameFrom(u"AI_PlayerEnemies");
            ScriptObject* enemies = KeptInMind(m, state, memory, key); // 82C03610
            enemies = enemies ? As(m, enemies, u"OurGameAI.UtilArrayOfObjects") : nullptr;
            if (!enemies)
                KeepInMind(m, state, memory, key, enemies = &MakeThought(m, state, u"OurGameAI.UtilArrayOfObjects"));
            ScriptObject* player = KeptInMind(m, state, memory, m.NameFrom(u"AI_Player")); // 82D04E18
            player = player ? As(m, player, u"SHGameAI.AIAgentPawn") : nullptr;
            ScriptObject* const whose = Field<ScriptObject*>(m, request, u"m_AffectedPawn");
            ScriptArray& all = Field<ScriptArray>(m, *enemies, u"m_Array");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const agent = As(m, At(all, i), u"SHGameAI.AIAgent"); agent && (AreSame(m, *agent, whose) || !IsThere(m, *agent)))
                    RemoveFromArray(ElementOf(m, *enemies, u"m_Array"), all, i--, 1);
            if (player && AreSame(m, *player, Field<ScriptObject*>(m, request, u"m_Enemy")))
                Append(m, *enemies, u"m_Array", whose);
        }

        // Something is wanted by one alone, or by a few at most. False if too many have it.
        bool Reserve(ScriptMachine& m, ScriptObject& memory, ScriptObject& request)
        {
            const auto of = [&](ScriptObject& o, const char16_t* name) { return Field<ScriptObject*>(m, o, name); };
            int32_t most = Field<int32_t>(m, request, u"m_AllowedLockNumber");
            std::vector<ScriptObject*> others;
            const ScriptArray& all = Field<ScriptArray>(m, memory, u"m_Reservation");
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject& one = The(m, At(all, i));
                if (AreSame(m, Needed(m, one, u"m_Requester"), of(request, u"m_Requester")) || !AreSame(m, Needed(m, one, u"m_DesiredResource"), of(request, u"m_DesiredResource")) ||
                    Field<ScriptName>(m, one, u"m_Purpose") != Field<ScriptName>(m, request, u"m_Purpose"))
                    continue;
                if (std::ranges::find(others, of(one, u"m_Requester")) == others.end()) // 82581108
                    others.push_back(of(one, u"m_Requester"));
                // mullw. r10,r11,r30: the smaller of the two numbers, but 0 is none
                const int32_t its = Field<int32_t>(m, one, u"m_AllowedLockNumber");
                most = int32_t(uint32_t(its) * uint32_t(most)) != 0 ? std::min(most, its) : std::max(most, its);
            }
            if (most != 0 && int32_t(others.size()) >= most)
                return false;
            Append(m, memory, u"m_Reservation", &request);
            return true;
        }

        // Function 344 of what remembers, 82CF8688: whether it knows what to do with a request
        bool Answered(ScriptMachine& m, EngineState& state, ScriptObject& memory, ScriptObject& request)
        {
            if (!Is(m, memory, u"SHGameAI.SHAIGlobalServiceMemory"))
                throw NotWritten("what only " + KindOf(m, memory) + " is to remember");
            uint8_t& status = Status(m, request);
            if (Is(m, request, u"SHGameAI.SHAIServiceRequestMemoryInsert"))
            {
                const ScriptName name = Field<ScriptName>(m, request, u"m_IndexToInsert");
                if (name == ScriptName{})
                    return status = kFailed, true;
                KeepInMind(m, state, memory, name, Field<ScriptObject*>(m, request, u"m_ObjectToInsert")); // 82CA1AD8
                return status = kDone, true;
            }
            if (Is(m, request, u"SHGameAI.AIServiceRequestScriptControlSetEnemy"))
                return ChangeEnemy(m, state, memory, request), status = kDone, true;
            if (Is(m, request, u"SHGameAI.SHAIServiceRequestReserve"))
                return status = Reserve(m, memory, request) ? kWaiting : kFailed, true; // it lasts until whoever asked ends it
            if (Is(m, request, u"SHGameAI.SHAIServiceRequestAgentStatus"))
            {
                ScriptObject* const agent = Field<ScriptObject*>(m, request, u"m_Agent");
                if (!As(m, Field<ScriptObject*>(m, The(m, agent), u"m_WrappedObject"), u"SHGameAI.SHAISphereOfInfluence")) // 82D03B48
                    return false;
                Append(m, memory, u"m_InfluenceAgents", agent);
                return status = kDone, true;
            }
            if (Is(m, request, u"SHGameAI.SHAIServiceRequestSynchronizedCommands"))
            {
                constexpr uint8_t kBeforeOthers = 3; // m_CommandPriority
                const Members all = Inside(m, request, u"m_Commands");
                for (int32_t i = 0; i < all.Get<ScriptArray>(u"m_Commands").count; i++)
                {
                    const Members one = all.InList(u"m_Commands", i);
                    ScriptObject* const person = As(m, Field<ScriptObject*>(m, The(m, one.Get<ScriptObject*>(u"m_Target")), u"m_WrappedObject"), u"SHGame.SHPawn");
                    if (!person)
                    {
                        m.Warn("a command for somebody who is gone"); // the original reads through a null pointer here
                        continue;
                    }
                    const CommandPlace command(one.Inside(u"m_Command"));
                    if (ScriptObject* controller = TakesOrders(m, person))
                        PassOrder(m, *controller, RequestFor(m, state, The(m, command.command), kBeforeOthers, command.status));
                }
                Append(m, memory, u"m_SynchroRequest", &request);
                return true;
            }
            return false;
        }

        // 82CF83E8: what all characters remember together
        void TidyMemory(ScriptMachine& m, EngineState& state, ScriptObject& memory)
        {
            for (ScriptArray& asked = Field<ScriptArray>(m, memory, u"m_NewRequests"); asked.count > 0;) // 82CF5BA8
            {
                ScriptObject& request = The(m, At(asked, 0));
                if (!Answered(m, state, memory, request))
                    Status(m, request) = kFailed;
                RemoveFromArray(ElementOf(m, memory, u"m_NewRequests"), asked, 0, 1);
            }
            ForgetAnswered(m, memory, u"m_Reservation");
            const ScriptArray& together = Field<ScriptArray>(m, memory, u"m_SynchroRequest");
            for (int32_t i = 0; i < together.count; i++)
            {
                // Commands of several characters at once: the request lasts as long as one of them does
                const Members all = Inside(m, The(m, At(together, i)), u"m_Commands");
                bool busy = false;
                for (int32_t k = 0; k < all.Get<ScriptArray>(u"m_Commands").count && !busy; k++)
                {
                    busy = IsUnderWay(LookAfter(m, CommandPlace(all.InList(u"m_Commands", k).Inside(u"m_Command"))));
                }
                if (!busy)
                    Status(m, *At(together, i)) = kDone;
            }
            ForgetAnswered(m, memory, u"m_SynchroRequest");
            ForgetLost(m, memory, u"m_InfluenceAgents");
        }

        // Functions 328 and 332 of a service: before and after the brain
        void TickService(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& services, bool late)
        {
            if (Is(m, service, u"SHGameAI.SHAIGlobalServiceDynamicSpawning"))
                return late ? BringCrowd(m, state, service) : TidyCrowd(m, state, service);
            const auto is = [&](const char16_t* cls) { return Is(m, service, cls); };
            if (is(u"SHGameAI.SHAIGlobalServiceMemory"))
                return late ? void() : TidyMemory(m, state, service);
            if (is(u"SHGameAI.SHAIGlobalServiceAttackerSelection"))
                return late ? void() : SelectAttacker(m, state, service);
            if (is(u"SHGameAI.SHAIGlobalServiceSpaceDivision"))
                return late ? void() : ShareRoom(m, state, service, services);
            if (is(u"SHGameAI.SHAIGlobalServiceNavigation"))
                return late ? void() : AllowSearches(m, service);
            if (!TickServiceOfMind(m, state, service, late))
                throw NotWritten("the turn of the service " + KindOf(m, service));
        }

        // 82A7B150, 82A7B1A8
        void TickServices(ScriptMachine& m, EngineState& state, ScriptObject& services, bool late)
        {
            if (!Is(m, services, u"OurGameAI.AIServiceLayerSimple"))
                throw NotWritten("other layers of services");
            const ScriptArray& all = Field<ScriptArray>(m, services, u"m_ServiceBackup");
            for (int32_t i = 0; i < all.count; i++)
                TickService(m, state, The(m, At(all, i)), services, late);
        }
    }

    static bool SameKind(ScriptMachine& m, const ObjectVariable& a, const ObjectVariable& b) // whether both would be declared alike in C++
    {
        const auto cls = [&](const ObjectVariable& v) {
            const auto* d = std::get_if<VariableDefinition>(&m.Program().Get(v.id).what);
            return d ? m.Program().Resolve(v.id.package, d->detail) : DefinitionId{};
        };
        const bool of_class = a.type == VariableType::Object || a.type == VariableType::Component || a.type == VariableType::Interface;
        return a.type == b.type && a.structure == b.structure && !a.element == !b.element && (!a.element || SameKind(m, *a.element, *b.element)) && (!of_class || cls(a) == cls(b));
    }

    // 82A759E8: settings of the brain's owner that replace some of a thing's own
    void ReplaceSettings(ScriptMachine& m, ScriptObject& thought)
    {
        const ScriptArray& all = Field<ScriptArray>(m, thought, u"m_PropertyOverride");
        if (all.count <= 0)
            return;
        if (!Is(m, thought, u"OurGameAI.AIBaseServiceOwner"))
            throw NotWritten("settings that a character gives to " + KindOf(m, thought));
        ScriptObject* const mind = m.Use(Field<ScriptObject*>(m, thought, u"m_BrainWrapper")); // 82A758A8
        ScriptObject* const bridge = mind ? As(m, Field<ScriptObject*>(m, *mind, u"m_Bridge"), u"OurGameAI.AIGameSpecificBridge") : nullptr;
        ScriptObject* const given = bridge ? m.Use(Field<ScriptObject*>(m, *bridge, u"m_PropertyOverride")) : nullptr;
        for (int32_t i = 0; given && i < all.count; i++) // 82A758B8
        {
            const Members one = InList(m, thought, u"m_PropertyOverride", all, i);
            const auto from = given->type->by_name.find(one.Get<ScriptName>(u"m_PropertyOverridename")), to = thought.type->by_name.find(one.Get<ScriptName>(u"m_MyPropertyName"));
            if (from == given->type->by_name.end() || to == thought.type->by_name.end() || !SameKind(m, *from->second, *to->second))
                continue;
            for (uint32_t k = 0; k < to->second->count; k++) // the original also reads past what is given if there is less of it
                if (k < from->second->count)
                    CopyValue(*to->second, thought.data + to->second->offset + size_t(k) * to->second->element_size, given->data + from->second->offset + size_t(k) * from->second->element_size);
        }
    }

    namespace
    {
        // What m_Operation makes of the behaviours in a holder
        enum Operation : uint8_t { kAll, kAllLeaving, kAllStaying, kWithFirst, kWithFirstLeaving, kInTurn, kFirstEnds };

        bool ChoosesWishes(ScriptMachine& m, ScriptObject& o) { return Is(m, o, u"OurGameAI.AIBehaviourDesireHolder"); }
        bool ChangesMemory(ScriptMachine& m, ScriptObject& o) { return IsJust(m, o, u"SHGameAI.SHAIBehaviourTimeStamp") || IsJust(m, o, u"SHGameAI.SHAIBehaviourSetMemoryFloatData") || IsJust(m, o, u"SHGameAI.SHAIBehaviourSetMemoryData"); }

        ScriptObject* GameOf(ScriptMachine& m, EngineState& state)
        {
            ScriptObject* info = WorldInfo(state);
            return info ? As(m, Field<ScriptObject*>(m, *info, u"Game"), u"SHGame.SHGameInfo") : nullptr;
        }
        bool HasOwnKeys(ScriptMachine& m, ScriptObject& holder) { return IsJust(m, holder, u"SHGameAI.SHAIBehaviourHolderCustomInputMapping"); }
    }

    // Function 320
    void BeginThought(ScriptMachine& m, EngineState& state, ScriptObject& thought)
    {
        if (BeginPart(m, state, thought) || BeginJudging(m, state, thought) || BeginAction(m, state, thought))
            return;
        uint8_t& life = Status(m, thought);
        if (const std::optional<uint8_t> now = BeginBehaving(m, state, thought))
        {
            life = *now;
            return;
        }
        const auto settings = [&](std::initializer_list<const char16_t*> names) { // each for three difficulties; it tries again until there is a game
            ScriptObject* game = GameOf(m, state);
            for (const char16_t* name : names)
                if (game)
                    std::copy_n(&Field<float>(m, thought, name), 3, &Field<float>(m, *game, name));
            life = game ? kEnds : kBegins;
        };
        if (IsJust(m, thought, u"OurGameAI.AIBehaviourEmpty")) // 82A776D8
            life = kGoesOn;
        else if (IsJust(m, thought, u"SHGameAI.SHAIGlobalServiceDynamicSpawning")) // 82CF6710
        {
            life = kGoesOn;
            Field<float>(m, thought, u"m_RespawnPossibleSince") = Field<float>(m, The(m, WorldInfo(state)), u"TimeSeconds");
            const int32_t weather = WeatherInMind(m, state, thought);
            Field<int32_t>(m, thought, u"m_LastWeatherLevel") = weather;
            const ScriptArray& all = Field<ScriptArray>(m, thought, u"m_WeatherLevelSetting");
            if (all.count > 0)
                Field<float>(m, thought, u"m_NextRespawnDelay") = Draw(m, InList(m, thought, u"m_WeatherLevelSetting", all, std::min(weather, all.count - 1)).Inside(u"m_PotentialRespawnTime"));
        }
        else if (ChoosesWishes(m, thought)) // 82A7BD58
        {
            life = kGoesOn;
            const ScriptArray& all = Field<ScriptArray>(m, thought, u"m_SubDesires");
            for (int32_t i = 0; i < all.count; i++)
                ReplaceSettings(m, The(m, At(all, i))), BeginThought(m, state, *At(all, i));
        }
        else if (ChangesMemory(m, thought)) // 82CD78D8, 82CD6308
        {
            enum Whose : uint8_t { kOwn = 0, kOfAll = 1 };
            life = kGoesOn;
            ScriptObject*& memory = Field<ScriptObject*>(m, thought, u"m_Memory"); // 82CD6068
            memory = nullptr;
            const uint8_t whose = Field<uint8_t>(m, thought, u"m_MemoryType");
            const auto of = [&](ScriptObject& mind, const char16_t* cls) { return As(m, ServiceOf(m, Needed(m, mind, u"m_Services"), u"Memory"), cls); };
            if (whose == kOwn)
                memory = of(Needed(m, thought, u"m_BrainWrapper"), u"SHGameAI.SHAIServiceMemory");
            else if (ScriptObject* const manager = As(m, state.thoughts, u"SHGameAI.SHAIManager"); whose == kOfAll && manager)
                memory = of(*manager, u"SHGameAI.SHAIServiceMemoryBase");
            ChangeMemory(m, state, thought, u"m_OperationActivate");
        }
        else if (const bool with_keys = HasOwnKeys(m, thought); with_keys || IsJust(m, thought, u"OurGameAI.AIBehaviourBehaviourHolder")) // 82A7B8B8
        {
            life = kGoesOn;
            const ScriptArray& all = Field<ScriptArray>(m, thought, u"m_SubBehaviours");
            CopyValue(*thought.type->by_name.at({ m.World().Names().Index(u"m_SubBehavioursForTicking"), 0 }), reinterpret_cast<std::byte*>(&Field<ScriptArray>(m, thought, u"m_SubBehavioursForTicking")),
                      reinterpret_cast<const std::byte*>(&all));
            if (const uint8_t how = Field<uint8_t>(m, thought, u"m_Operation"); (how == kWithFirst || how == kWithFirstLeaving) && all.count == 0)
                life = kEnds;
            if (with_keys)
                Behaviours::BeginHolderWithKeys({ m, state, thought });
        }
        else if (IsJust(m, thought, u"SHGameAI.SHAIBehaviourGlobalSetDamageMultipliers")) // 82CD9018
            settings({ u"m_ReceivedDamageMultiplierPlayer", u"m_ReceivedDamageMultiplierAIMelee", u"m_ReceivedDamageMultiplierAIThrown", u"m_ReceivedDamageMultiplierAIGunshot" });
        else if (IsJust(m, thought, u"SHGameAI.SHAIBehaviourGlobalWeaponDurabilityMultipliers")) // 82CD90F0
            settings({ u"m_WeaponDurabilityMultiplier" });
        else if (IsJust(m, thought, u"SHGameAI.SHAIBehaviourExecuteCommand")) // 82CD59A0
        {
            life = kGoesOn;
            ScriptObject* const pattern = m.Use(Field<ScriptObject*>(m, thought, u"m_Template"));
            if (!pattern)
                return;
            const CommandPlace command(Inside(m, thought, u"m_Command"));
            Hold(m, command, &MakeThoughtLike(m, state, *pattern));
            LookAfter(m, command);
            const ScriptName whose = Field<ScriptName>(m, thought, u"m_MemoryTag");
            if (whose == ScriptName{})
                return GiveCommand(m, thought, command.command, command.status);
            // Somebody else is to do it
            ScriptObject& mind = Needed(m, thought, u"m_BrainWrapper");
            ScriptObject& memory = The(m, As(m, ServiceOf(m, Needed(m, mind, u"m_Services"), u"Memory"), u"SHGameAI.SHAIServiceMemory"));
            ScriptObject* const agent = As(m, KeptInMind(m, state, memory, whose), u"SHGameAI.AIAgentPawn");
            if (!agent || !IsThere(m, *agent))
                return EndCommand(m, The(m, command.command), false);
            ScriptObject& tell = MakeThought(m, state, u"SHGameAI.SHAIServiceRequestExternal");
            Field<ScriptObject*>(m, tell, u"m_Target") = agent;
            Field<ScriptObject*>(m, tell, u"m_RequestToPass") = &RequestFor(m, state, The(m, command.command), Field<uint8_t>(m, thought, u"m_CommandPriority"), command.status);
            PassToService(m, mind, tell);
        }
        else
            throw NotWritten("how " + KindOf(m, thought) + " begins");
    }

    namespace
    {
        // 82A7B9B8: a holder of behaviours, which have their turn at the same time or one after the other
        void TickHolder(ScriptMachine& m, EngineState& state, ScriptObject& holder)
        {
            const uint8_t how = Field<uint8_t>(m, holder, u"m_Operation");
            const ScriptArray& all = Field<ScriptArray>(m, holder, u"m_SubBehaviours");
            ScriptArray& on = Field<ScriptArray>(m, holder, u"m_SubBehavioursForTicking");
            const auto gone = [&](const ScriptArray& list, int32_t i) {
                if (i >= list.count)
                    throw ScriptError("the first behaviour of a holder without any");
                return Status(m, The(m, At(list, i))) == kGone;
            };
            if (how > kFirstEnds)
                return;
            if (how == kInTurn || how == kFirstEnds)
            {
                for (bool next = true; next;)
                {
                    if (on.count <= 0)
                        throw ScriptError("the first behaviour of a holder without any");
                    TakeTurn(m, state, The(m, At(on, 0)));
                    next = gone(on, 0);
                    if (next)
                        RemoveFromArray(ElementOf(m, holder, u"m_SubBehavioursForTicking"), on, 0, 1), next = on.count > 0;
                }
                if (on.count <= 0)
                    Status(m, holder) = kEnds;
                return;
            }
            for (int32_t i = 0; i < on.count; i++) // 82A82EC0
                TakeTurn(m, state, The(m, At(on, i)));
            if (how == kAllLeaving || how == kWithFirstLeaving) // 82A82F18
                for (int32_t i = on.count; i-- > 0;)
                    if (gone(on, i))
                        RemoveFromArray(ElementOf(m, holder, u"m_SubBehavioursForTicking"), on, i, 1);
            bool ends = false;
            if (how == kAllLeaving)
                ends = on.count == 0;
            else if (how == kAllStaying)
            {
                int32_t count = 0;
                for (int32_t i = 0; i < on.count; i++)
                    count += gone(on, i);
                ends = all.count == count;
            }
            else if (how != kAll)
                ends = gone(all, 0);
            if (ends)
                Status(m, holder) = kEnds;
        }
    }

    namespace
    {
        // 82A7BD70: it does what one of its wishes asks for. Stronger ones are more likely; it stays with one as long as that lasts.
        void ChooseWish(ScriptMachine& m, EngineState& state, ScriptObject& holder)
        {
            const ScriptArray& all = Field<ScriptArray>(m, holder, u"m_SubDesires");
            ScriptObject*& chosen = Field<ScriptObject*>(m, holder, u"m_Desire");
            std::vector<float> sums;
            float sum = 0.0f;
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject& wish = The(m, At(all, i));
                ReplaceSettings(m, wish), GoOnThinking(m, state, wish);
                sums.push_back(sum += Field<float>(m, wish, u"m_ActualDesirability"));
            }
            const bool goes_on = chosen && IsDone(m, The(m, chosen));
            if (!goes_on || !IsWanted(m, *chosen))
            {
                if (goes_on)
                    GiveUpWish(m, state, *chosen);
                chosen = nullptr;
                const float at = float(m.random.Next()) * sum * 0x1.0002p-15f;
                const auto found = std::find_if(sums.begin(), sums.end(), [&](float up_to) { return at < up_to; });
                if (found != sums.end())
                    chosen = At(all, int32_t(found - sums.begin()));
            }
            const bool chose = chosen != nullptr;
            if (chose)
            {
                DoWanted(m, state, The(m, chosen));
                if (IsDone(m, *chosen))
                    return;
                chosen = nullptr;
            }
            if (Field<bool>(m, holder, chose ? u"m_TerminateWhenBehaviourIsTerminatedRequired" : +u"m_TerminateWhenNoDesireCanBeSelectedRequired"))
                Status(m, holder) = kEnds;
        }
    }

    // Function 328
    void GoOnThinking(ScriptMachine& m, EngineState& state, ScriptObject& thought)
    {
        if (GoOnJudging(m, state, thought) || GoOnActing(m, state, thought) || GoOnBehaving(m, state, thought))
            return;
        if (ChoosesWishes(m, thought))
            return ChooseWish(m, state, thought);
        if (ChangesMemory(m, thought)) // 82CD7910, 82CD6340
        {
            ChangeMemory(m, state, thought, u"m_OperationProcess");
            if (Field<bool>(m, thought, u"m_RunOnlyOnceRequired"))
                Status(m, thought) = kEnds;
            return;
        }
        if (IsJust(m, thought, u"OurGameAI.AIBehaviourBehaviourHolder") || HasOwnKeys(m, thought))
            TickHolder(m, state, thought);
        else if (IsJust(m, thought, u"SHGameAI.SHAIBehaviourExecuteCommand")) // 82CD5AE0
        {
            if (!GoesOn(m, The(m, CommandPlace(Inside(m, thought, u"m_Command")).command)))
                Status(m, thought) = kEnds;
        }
        else if (!IsJust(m, thought, u"OurGameAI.AIBehaviourEmpty") && !IsJust(m, thought, u"SHGameAI.SHAIBehaviourGlobalSetDamageMultipliers") &&
                 !IsJust(m, thought, u"SHGameAI.SHAIBehaviourGlobalWeaponDurabilityMultipliers"))
            throw NotWritten("how " + KindOf(m, thought) + " goes on");
    }

    float Draw(ScriptMachine& m, const Members& chance)
    {
        float& drawn = chance.Get<float>(u"m_TossedValue");
        if (!chance.Get<bool>(u"m_TossOnce") || !chance.Get<bool>(u"m_Tossed"))
        {
            const float most = chance.Get<float>(u"m_PM"), least = -most;
            drawn = MulAdd(float(m.random.Next()) * (most - least), 0x1.0002p-15f, least) + chance.Get<float>(u"m_Value"); // 82463C90
            chance.Get<bool>(u"m_Tossed") = true;
        }
        return drawn;
    }

    void EndTogether(ScriptMachine& m, EngineState& state, ScriptObject& holder)
    {
        const uint8_t how = Field<uint8_t>(m, holder, u"m_Operation");
        const ScriptArray& on = Field<ScriptArray>(m, holder, u"m_SubBehavioursForTicking");
        for (int32_t i = 0; i < on.count && how <= kFirstEnds; i++)
        {
            ScriptObject& one = The(m, At(on, i));
            if (how == kFirstEnds)
            {
                if (i > 0) // the others get one more turn
                    TakeTurn(m, state, one);
                Finish(m, state, one);
            }
            else if (Status(m, one) == kEnds || Status(m, one) == kGoesOn)
                Finish(m, state, one);
        }
        if (how <= kFirstEnds)
            Empty(m, holder, u"m_SubBehavioursForTicking");
    }

    // Function 324
    void EndThought(ScriptMachine& m, EngineState& state, ScriptObject& thought)
    {
        if (IsJust(m, thought, u"OurGameAI.AIBehaviourBehaviourHolder"))
            EndTogether(m, state, thought);
        else
            EndPart(m, state, thought);
        Status(m, thought) = kGone;
    }

    namespace
    {
        // 82A79FE0: the main behaviour of a layer; the commands that it gives are for the layer below
        void TickLayer(ScriptMachine& m, EngineState& state, ScriptObject& layer)
        {
            if (!IsJust(m, layer, u"OurGameAI.AITacticalLayerSimple"))
                throw NotWritten("the turn of the layer " + KindOf(m, layer));
            ReplaceSettings(m, layer);
            ScriptObject& behaviour = Needed(m, layer, u"m_MainBehaviour");
            ReplaceSettings(m, behaviour);
            GoOnThinking(m, state, behaviour);
        }
    }

    bool IsThere(ScriptMachine& m, ScriptObject& agent)
    {
        const auto exists = [&] { // 82CBAEA0
            return Field<ScriptObject*>(m, agent, u"m_WrappedObject") && !Field<bool>(m, The(m, ActorOf(m, agent)), u"bPendingDelete");
        };
        if (IsJust(m, agent, u"SHGameAI.AIAgentPseudoActor"))
            return true;
        if (const bool attacks = IsJust(m, agent, u"SHGameAI.AIAgentAttacker"); attacks || IsJust(m, agent, u"SHGameAI.AIAgentPawn")) // 82CBB8B0
        {
            const bool lives = Field<uint8_t>(m, agent, u"m_AgentPawnType") == kPlayer || (exists() && Field<int32_t>(m, The(m, PersonOf(m, agent)), u"Health") > 0);
            if (attacks && lives && Field<ScriptObject*>(m, agent, u"m_AttackAction")) // 82CBB2C0
            {
                ScriptObject* const attack = Steps::As(m, Field<ScriptObject*>(m, agent, u"m_AttackAction"), u"SHGame.PawnActionAttackStandard");
                return attack && Field<int32_t>(m, *attack, u"m_Status") == 2 && Field<bool>(m, *attack, u"m_IsBeingProcessed");
            }
            return lives && !attacks;
        }
        if (IsJust(m, agent, u"SHGameAI.AIAgentInteractCustomAction")) // 82CBB598
        {
            ScriptObject* user = Field<ScriptObject*>(m, agent, u"m_User");
            return exists() && Field<uint8_t>(m, agent, u"m_InteractionId") == kCustomAction && user && IsThere(m, The(m, user));
        }
        if (IsJust(m, agent, u"SHGameAI.AIAgentInterestingPoint")) // 82CBB6D8
            return exists() && Field<bool>(m, *ActorOf(m, agent), u"m_IsEnabled");
        for (const char16_t* cls : { u"SHGameAI.AIAgentActor", u"SHGameAI.AIAgentDoor", u"SHGameAI.AIAgentInteract", u"SHGameAI.AIAgentZone", u"SHGameAI.AIAgentSpawningZone" })
            if (IsJust(m, agent, cls))
                return exists();
        if (IsJust(m, agent, u"SHGameAI.AIAgentInventory")) // 82CBB7E8. It asks for a bag, not for a thing in it, so what somebody holds is never there.
        {
            ScriptObject* const bag = As(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"), u"SHGame.SHInventoryManager");
            ScriptObject* const hands = bag ? Field<ScriptObject*>(m, *bag, u"m_Controller") : nullptr;
            ScriptObject* const person = hands ? Field<ScriptObject*>(m, *hands, u"m_Pawn") : nullptr;
            return person && !person->pending_kill && !Field<bool>(m, *person, u"bDeleteMe"); // 823A6148
        }
        if (IsJust(m, agent, u"SHGameAI.AIAgent")) // 82CBAA28
            return Field<ScriptObject*>(m, agent, u"m_WrappedObject") != nullptr;
        throw NotWritten("whether there still is what an agent stands for: " + KindOf(m, agent));
    }

    bool AreSame(ScriptMachine& m, ScriptObject& a, ScriptObject* b) { return b && IsSame(m, a, The(m, b)) && IsSame(m, *b, a); }

    namespace
    {
        bool Remembers(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& other, const char16_t* list)
        {
            ScriptObject* const mind = TakesOrders(m, &person);
            ScriptObject* const brain = mind ? m.Use(Field<ScriptObject*>(m, *mind, u"m_BrainWrapper")) : nullptr;
            if (!brain)
                return false;
            ScriptObject& memory = The(m, As(m, ServiceOf(m, Needed(m, *brain, u"m_Services"), u"Memory"), u"SHGameAI.SHAIServiceMemory"));
            ScriptObject& agent = The(m, As(m, AgentOf(m, state, &other), u"SHGameAI.AIAgentPawn"));
            const ScriptArray& all = Field<ScriptArray>(m, memory, list);
            for (int32_t i = 0; i < all.count; i++)
                if (AreSame(m, agent, At(all, i)))
                    return true;
            return false;
        }
    }

    bool IsEnemyOf(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& other) { return Remembers(m, state, person, other, u"m_MyEnemies"); }
    bool MayBecomeEnemyOf(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& other)
    {
        ScriptObject* const mind = TakesOrders(m, &person);
        return mind && m.Use(Field<ScriptObject*>(m, *mind, u"m_BrainWrapper")) && !IsFriendOf(m, state, person, other) && !IsEnemyOf(m, state, person, other);
    }
    bool IsFriendOf(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& other) { return Remembers(m, state, person, other, u"m_MyFriends"); }

    void Finish(ScriptMachine& m, EngineState& state, ScriptObject& thought)
    {
        uint8_t& life = Status(m, thought);
        if (life != kEnds && life != kGoesOn)
        {
            life = kGone;
            return;
        }
        ReplaceSettings(m, thought);
        EndThought(m, state, thought);
    }

    void TakeTurn(ScriptMachine& m, EngineState& state, ScriptObject& thought)
    {
        if (Is(m, thought, u"OurGameAI.AIAction"))
            return TakeActionTurn(m, state, thought);
        uint8_t& life = Status(m, thought);
        if (life == kGone)
            life = kBegins;
        if (life == kBegins)
            ReplaceSettings(m, thought), BeginThought(m, state, thought);
        if (life == kGoesOn)
            ReplaceSettings(m, thought), GoOnThinking(m, state, thought);
        if (life == kEnds)
            Finish(m, state, thought);
    }

    void TickBrain(ScriptMachine& m, EngineState& state, ScriptObject& brain)
    {
        TickLayer(m, state, Needed(m, brain, u"m_StrategicLayer")); // its commands go nowhere
        ScriptObject &tactics = Needed(m, brain, u"m_TacticalLayer"), &actions = Needed(m, brain, u"m_ActionLayer");
        TickLayer(m, state, tactics);
        std::list<HeldCommand> given; // 82A79EF8
        const ScriptArray& all = Field<ScriptArray>(m, tactics, u"m_TAICommandContainer");
        for (int32_t i = 0; i < all.count; i++)
        {
            const CommandPlace one(InList(m, tactics, u"m_TAICommandContainer", all, i));
            given.emplace_back(m, one.command, one.status);
        }
        EmptyPlaces(m, tactics, u"m_TAICommandContainer");
        if (!Is(m, actions, u"OurGameAI.AIActionLayerSimple"))
            throw NotWritten("the turn of the layer " + KindOf(m, actions));
        for (HeldCommand& each : given)
        {
            HeldCommand one(m, each.Place().command, each.Place().status);
            TakeCommand(m, actions, one.Place());
        }
        ReplaceSettings(m, actions);
        TickActions(m, state, actions);
    }

    void TickMind(ScriptMachine& m, EngineState& state, ScriptObject& mind)
    {
        ScriptObject &services = Needed(m, mind, u"m_Services"), &brain = Needed(m, mind, u"m_Brain");
        TickServices(m, state, services, false);
        ReplaceSettings(m, brain);
        if (!IsJust(m, brain, u"OurGameAI.AIBrain"))
            throw NotWritten("the turn of the brain " + KindOf(m, brain));
        TickBrain(m, state, brain);
        TickServices(m, state, services, true);
    }

    void Think(ScriptMachine& m, EngineState& state, ScriptObject& manager)
    {
        TickMind(m, state, manager);
        TickAgents(m, state, manager);
    }

    void TickAgents(ScriptMachine& m, EngineState& state, ScriptObject& manager)
    {
        ForgetLost(m, manager, u"m_ObjectAgents");
        const ScriptArray& agents = Field<ScriptArray>(m, manager, u"m_ObjectAgents");
        for (int32_t i = 0; i < agents.count; i++)
            if (ScriptObject& agent = The(m, At(agents, i)); IsThere(m, agent))
                TickAgent(m, state, agent, manager);
    }

    void MeetEnemies(ScriptMachine& m, EngineState& state, ScriptObject& controller)
    {
        ScriptObject* const manager = As(m, state.thoughts, u"SHGameAI.SHAIManager");
        if (!manager)
            return;
        TickAgents(m, state, *manager);
        ScriptObject* const mind = m.Use(Field<ScriptObject*>(m, controller, u"m_BrainWrapper"));
        ScriptObject* const shared = mind ? As(m, ServiceOf(m, Needed(m, *manager, u"m_Services"), u"Memory"), u"SHGameAI.SHAIServiceMemoryBase") : nullptr; // 82C03578
        ScriptObject* const enemies = shared ? As(m, KeptInMind(m, state, *shared, m.NameFrom(u"AI_PlayerEnemies")), u"OurGameAI.UtilArrayOfObjects") : nullptr;
        ScriptObject* const own = enemies ? As(m, ServiceOf(m, Needed(m, *mind, u"m_Services"), u"Memory"), u"SHGameAI.SHAIServiceMemory") : nullptr; // 82C03C70
        if (!own)
            return;
        const ScriptArray& all = Field<ScriptArray>(m, *enemies, u"m_Array");
        for (int32_t i = 0; i < all.count; i++)
            if (ScriptObject* const one = As(m, At(all, i), u"SHGameAI.AIAgentPawn"))
                Append(m, *own, u"m_MyEnemies", one);
    }
}
