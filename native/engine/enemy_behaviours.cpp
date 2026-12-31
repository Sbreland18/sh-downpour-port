// What enemies do, once their mind has chosen: they patrol, wait, follow, keep a distance, go around somebody, attack and step aside.

#include "aims.h"
#include "ai_orders.h"
#include "behaviour_parts.h"
#include "character_parts.h"
#include "command_makers.h"
#include "conditions.h"
#include "poses.h"
#include "scalar_math.h"

#include <cmath>
#include <initializer_list>
#include <optional>
#include <vector>

namespace Native::Behaviours
{
    namespace
    {
        constexpr double kOfDegrees = 0.017453292519943295;
        constexpr float kNothing = 0x1.5798eep-27f; // a squared length that is none
        enum Speed : uint8_t { kWalks, kRuns };     // m_Speed of a command to follow a path

        float Between(ScriptMachine& m, float low, float high) { return MulAdd(float(m.random.Next()) * (high - low), 0x1.0002p-15f, low); } // 82463C90
        int32_t OneOf(ScriptMachine& m, int32_t count) { return int32_t(float(m.random.Next()) * float(count) * 0x1p-15f); }                  // 82343E20
        bool Heads(ScriptMachine& m) { return WholeNumber(float(m.random.Next()) * 0x1p-14f) == 0; }

        // ---- What they know ----

        ScriptObject* EnemyOf(const Behaviour& b) { return b.m.Use(Field<ScriptObject*>(b.m, b.mind.Memory(), u"m_PriorityEnemy")); }
        ScriptObject& Me(const Behaviour& b) { return Needed(b.m, b.mind.State(), u"m_Me"); }
        Vector Now(const Behaviour& b, const char16_t* what) { return Field<Vector>(b.m, Needed(b.m, b.mind.Resources(), what), u"m_Act"); }
        Vector Here(const Behaviour& b) { return Now(b, u"m_Position"); }
        Vector Body(const Behaviour& b) { return Now(b, u"m_PosBody"); }
        ScriptObject* Known(const Behaviour& b, const char16_t* name, const char16_t* cls) { return As(b.m, KeptInMind(b.m, b.state, b.mind.Memory(), b.m.NameFrom(name)), cls); }
        void Remember(const Behaviour& b, ScriptName name, ScriptObject* what) { KeepInMind(b.m, b.state, b.mind.Memory(), name, what); }
        bool Busy(const Behaviour& b, const char16_t* place) { return IsUnderWay(LookAfter(b.m, b.Place(place))); }
        float Drawn(const Behaviour& b, const char16_t* what) { return Draw(b.m, b.Part(what)); }

        float Square(const Vector& a, const Vector& b) // in this order
        {
            const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
            return MulAdd(x, x, MulAdd(z, z, y * y));
        }
        Vector Unit(const Vector& v, float squares)
        {
            if (squares == 1.0f)
                return v;
            if (squares < kNothing)
                return {};
            const float by = float(1.0 / std::sqrt(double(squares)));
            return { v.x * by, v.y * by, v.z * by };
        }
        Vector UnitAlongGround(const Vector& v)
        {
            const Vector flat{ v.x, v.y, 0.0f };
            return Unit(flat, MulAdd(v.y, v.y, v.x * v.x));
        }

        // 82D04B10: the nearest first
        void SortByDistance(ScriptMachine& m, std::vector<ScriptObject*>& all, const Vector& from)
        {
            const auto further = [&](ScriptObject* a, ScriptObject* b) { // 82CB1FF0
                const Vector p = PlaceOf(m, The(m, a)), q = PlaceOf(m, The(m, b));
                const float px = p.x - from.x, py = p.y - from.y, pz = p.z - from.z, qx = q.x - from.x, qy = q.y - from.y, qz = q.z - from.z;
                return MulAdd(py, py, MulAdd(pz, pz, px * px)) > MulAdd(qx, qx, MulAdd(qz, qz, qy * qy));
            };
            for (size_t last = all.empty() ? 0 : all.size() - 1; last > 0;)
            {
                size_t changed = 0;
                for (size_t i = 0; i < last; i++)
                    if (further(all[i], all[i + 1]))
                        std::swap(all[i], all[i + 1]), changed = i;
                last = changed;
            }
        }

        bool HasAny(ScriptMachine& m, ScriptObject& all, ScriptObject& agent) // 82D075D0 of an SHGameAI.UtilArrayOfAgents
        {
            const ScriptArray& list = Field<ScriptArray>(m, all, u"m_Array");
            for (int32_t i = 0; i < list.count; i++)
                if (AreSame(m, agent, At(list, i)))
                    return true;
            return false;
        }

        // ---- What they can be told to do ----

        // 82CB16C0: does something as long as nobody else uses that place
        ScriptObject& WhileMine(const Behaviour& b, ScriptObject& what, ScriptObject& place, CommandStatus status = CommandStatus::New)
        {
            ScriptObject& request = New(b, u"SHGameAI.SHAIServiceRequestReserve"); // 82CB1A18
            Field<ScriptObject*>(b.m, request, u"m_DesiredResource") = &place, Field<ScriptObject*>(b.m, request, u"m_Requester") = &Me(b);
            Field<ScriptName>(b.m, request, u"m_Purpose") = {}, Field<int32_t>(b.m, request, u"m_AllowedLockNumber") = 1;
            const Several all(b, true);
            all.Must(Request(b, request, true));
            const Several inner(b, false);
            AddCommand(b.m, inner.command, what, true, status);
            all.Must(inner.Must(New(b, u"SHGameAI.SHAICommandFail")).command);
            return all.command;
        }

        // 82CB6E00: one of the weapons that somebody prefers, the more its weight the more often
        ScriptName Preferred(ScriptMachine& m, const std::vector<Members>& all, ScriptName otherwise, bool one_by_one = false)
        {
            const int32_t count = int32_t(all.size());
            const auto name = [&](int32_t i) { return all[size_t(i)].Get<ScriptName>(u"m_WeaponName"); };
            const auto weight = [&](int32_t i) { return std::fabs(all[size_t(i)].Get<float>(u"m_Weight")); };
            if (count <= 1)
                return count == 1 ? name(0) : otherwise;
            float even = 0.0f, odd = 0.0f, last = 0.0f;
            int32_t i = 0;
            for (; one_by_one && i < count; i++) // 82CD4DB8 adds them so
                even = weight(i) + even;
            for (; i < count - 1; i += 2)
                even = weight(i) + even, odd = weight(i + 1) + odd;
            if (i < count)
                last = weight(i);
            float left = Between(m, 0.0f, odd + even + last);
            for (i = 0; i < count - 1; i++)
                if (left -= weight(i); left <= 0.0f)
                    break;
            return name(i);
        }

        void Await(const Behaviour& b, const char16_t* place)
        {
            if (!Busy(b, place))
                b.Ends();
        }
        void AwaitCommand(const Behaviour& b) { Await(b, u"m_Command"); } // 82CD40E0

        // ---- They patrol, or use a place ----

        uint8_t BeginPatrol(const Behaviour& b) // 82CD0708
        {
            b.Of<ScriptObject*>(u"m_ActualPatrolPoint") = nullptr;
            return kGoesOn;
        }
        void PatrolOn(const Behaviour& b) // 82CD0720
        {
            ScriptMachine& m = b.m;
            ScriptObject* const points = b.Kept(u"m_PatrolPointsMemTag", u"SHGameAI.UtilArrayOfAgents");
            ScriptObject*& now = b.Of<ScriptObject*>(u"m_ActualPatrolPoint");
            if (Busy(b, u"m_Command") && (!points || !HasAny(m, *points, The(m, now)))) // the point that somebody is on its way to is none any more
                GiveUp(m, b.Place(u"m_Command")), now = nullptr;
            if (!points)
                return;
            ScriptArray& all = Field<ScriptArray>(m, *points, u"m_Array");
            if (all.count == 0)
                Remember(b, b.Of<ScriptName>(u"m_PatrolPointsMemTag"), nullptr);
            if (Busy(b, u"m_Command"))
                return;
            if (all.count == 0)
                throw ScriptError("the first of no patrol points"); // it reads there
            const int32_t i = OneOf(m, all.count);
            ScriptObject& next = The(m, At(all, i));
            if (!IsThere(m, next))
            {
                reinterpret_cast<ScriptObject**>(all.data)[i] = At(all, all.count - 1); // the last one takes its place, 82C4CF40
                return RemoveFromArray(ElementOf(m, *points, u"m_Array"), all, all.count - 1, 1);
            }
            Several way(b, false);
            if (As(m, &next, u"SHGameAI.AIAgentInteract"))
            {
                way.Must(Go(b, PathToAgent(b, next, b.Of<float>(u"m_StopInRadiusForInteraction")), b.Of<uint8_t>(u"m_Speed")));
                way.And(ToRemember(b, b.Of<ScriptName>(u"m_MemTagForAction"), &next));
            }
            else
            {
                const Vector size = Field<Vector>(m, b.mind.Navigation(), u"m_RealPawnExtent"), body = Body(b), there = PlaceOf(m, next);
                const float x = there.x - body.x, y = there.y - body.y;
                const bool is_near = !(std::sqrt(MulAdd(y, y, x * x)) > size.x * 0x1.4ccccp+1f), is_level = !(std::fabs(there.z - body.z) > size.z * 1.5f);
                if (!is_near || !is_level)
                    way.And(Go(b, PathTo(b, there), b.Of<uint8_t>(u"m_Speed")));
                if (!(Between(m, 0.0f, 1.0f) < b.Of<float>(u"m_ChanceToChooseMove")))
                    way.Must(Wait(b, Drawn(b, u"m_MaxIdleTime")));
            }
            if (!IsUnderWay(LookAfter(m, way.held.Place()))) // there was nothing to do
                return;
            ScriptObject& command = WhileMine(b, way.command, next, way.held.Place().status);
            now = &next;
            b.Give(command), Hold(m, b.Place(u"m_Command"), &command);
        }

        uint8_t BeginUsingPatrolPoint(const Behaviour& b) // 82CD0C60
        {
            ScriptMachine& m = b.m;
            Status(m, b.self) = kGoesOn;
            ScriptObject* const place = b.Kept(u"m_MemTagForAction", u"SHGameAI.AIAgentInteract");
            if (!place)
                return Remember(b, b.Of<ScriptName>(u"m_MemTagForAction"), nullptr), kGoesOn;
            Several all(b, false);
            all.Must(Interact(b, place));
            if (ScriptObject* const own = As(m, place, u"SHGameAI.AIAgentInteractCustomAction"))
                all.And(Wait(b, Draw(m, Inside(m, *own, u"m_MaxIdleTime")))), b.Of<ScriptObject*>(u"m_ActualAP") = own;
            b.HoldAndGive(u"m_Command", WhileMine(b, all.command, *place));
            return kGoesOn;
        }
        void UsePatrolPoint(const Behaviour& b) // 82CD0E48
        {
            ScriptMachine& m = b.m;
            if (Busy(b, u"m_Command"))
                if (ScriptObject& own = Needed(m, b.self, u"m_ActualAP"); IsThere(m, own))
                    if (ScriptObject* const points = b.Kept(u"m_PatrolPointsMemTag", u"SHGameAI.UtilArrayOfAgents"); points && HasAny(m, *points, own))
                        return;
            b.Ends();
        }

        uint8_t BeginUsing(const Behaviour& b) // 82CD19A8
        {
            ScriptMachine& m = b.m;
            Status(m, b.self) = kGoesOn;
            ScriptObject* const place = b.Kept(u"m_MemoryTag", u"SHGameAI.AIAgentInteract");
            if (!place)
                return kGoesOn;
            ScriptObject& request = PathToAgent(b, *place, 0.0f);
            Several all(b, false);
            if (b.Of<bool>(u"m_MoveThereFirstRequired"))
            {
                ScriptObject& find = New(b, u"SHGameAI.AICommandFindPath");
                Field<ScriptObject*>(m, find, u"m_PathRequest") = &request;
                all.Must(find).Must(Follow(b, WayOf(b, request), b.Of<uint8_t>(u"m_MoveSpeed")));
            }
            if (ScriptObject* const own = As(m, place, u"SHGameAI.AIAgentInteractCustomAction"))
            {
                const ScriptName entered = m.NameFrom(m.NameOf(&b.self) + u"_Entered");
                Several both(b, true);
                both.Must(Interact(b, place)).And(ToRemember(b, entered, own));
                all.And(both.command).And(Wait(b, Draw(m, Inside(m, *own, u"m_MaxIdleTime"))));
            }
            else
                all.Must(Interact(b, place));
            b.HoldAndGive(u"m_Command", WhileMine(b, all.command, *place));
            return kGoesOn;
        }
        void LeavePlace(const Behaviour& b) // 82CD0370
        {
            if (!As(b.m, Field<ScriptObject*>(b.m, b.mind.State(), u"m_ActionPoint"), u"SHGameAI.AIAgentActor"))
                return b.Ends();
            if (Busy(b, u"m_Command"))
                return;
            ScriptObject& command = New(b, u"SHGameAI.SHAICommandSpecialAnim"); // 82CB1120
            Field<ScriptName>(b.m, command, u"m_AnimID") = b.m.NameFrom(u"LeaveCurrentAP");
            b.HoldAndGive(u"m_Command", command);
        }

        // ---- They choose a place to leave through ----

        float LengthFrom(ScriptMachine& m, ScriptObject& path, const Vector& from) // 82CDFB58
        {
            const ScriptArray& points = Field<ScriptArray>(m, path, u"m_Points");
            const Vector to = Field<Vector>(m, path, u"m_Destination");
            if (points.count <= 0)
                return std::sqrt(Square(from, to));
            const auto place = [&](int32_t i) { return PlaceOf(m, The(m, At(points, i))); };
            float length = 0.0f;
            for (int32_t i = 1; i < points.count; i++)
                length = std::sqrt(Square(place(i - 1), place(i))) + length;
            return std::sqrt(Square(place(0), from)) + length + std::sqrt(Square(place(points.count - 1), to));
        }
        ScriptObject* ChooseLeavePoint(const Behaviour& b, bool strictly) // 82CD7F60
        {
            ScriptMachine& m = b.m;
            const Vector here = Here(b);
            const ScriptArray& all = b.Of<ScriptArray>(u"m_PathRequests");
            const auto limit = [&](const char16_t* name) { return b.Of<float>(name); };
            std::vector<ScriptObject*> found;
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject& request = The(m, At(all, i));
                if (Status(m, request) != kDone)
                    continue;
                if (strictly)
                {
                    const float far = LengthFrom(m, Needed(m, request, u"m_Path"), here);
                    ScriptObject* const enemy = limit(u"m_MinimalDistanceOfAPToExclude") < far && limit(u"m_MaximalDistanceOfAPToInclude") > far ? EnemyOf(b) : nullptr;
                    const float enemys = enemy ? std::sqrt(Square(here, PlaceOf(m, *enemy))) : 0.0f;
                    if (!enemy || !(limit(u"m_MinimalDistanceOfEnemyFromAPToExclude") < enemys) || !(limit(u"m_MaximalDistanceOfEnemyFromAPToInclude") > enemys))
                        continue;
                }
                if (std::find(found.begin(), found.end(), &request) == found.end())
                    found.push_back(&request);
            }
            if (found.empty())
                return nullptr;
            if (ScriptObject* const last = m.Use(b.Of<ScriptObject*>(u"m_LastAP")); found.size() > 1 && last)
                for (size_t i = 0; i < found.size(); i++)
                    if (AreSame(m, *last, Field<ScriptObject*>(m, *found[i], u"m_Target")))
                    {
                        found[i] = found.back(), found.pop_back();
                        break;
                    }
            return found[OneOf(m, int32_t(found.size()))];
        }
        void SelectLeavePoint(const Behaviour& b) // 82CD7B98
        {
            ScriptMachine& m = b.m;
            ScriptArray& asked = b.Of<ScriptArray>(u"m_PathRequests");
            ScriptObject*& last = b.Of<ScriptObject*>(u"m_LastMemoryData");
            const ScriptName chosen = m.NameFrom(u"AI_ChosenLeavePoint");
            const Vector here = Here(b);
            if (ScriptObject* const known = Known(b, u"AI_LeavePoints", u"SHGameAI.UtilArrayOfAgents"); known && known != last)
                last = known, Empty(m, b.self, u"m_PathRequests");
            if (std::sqrt(Square(b.Of<Vector>(u"m_MyLastPosition"), here)) > b.Of<float>(u"m_MinimalDistanceChangeForRecalculation"))
                Empty(m, b.self, u"m_PathRequests");
            if (asked.count == 0)
            {
                if (!last)
                    return;
                Remember(b, chosen, nullptr);
                b.Of<Vector>(u"m_MyLastPosition") = here;
                bool any = false;
                const ScriptArray& points = Field<ScriptArray>(m, *m.Use(last), u"m_Array");
                for (int32_t i = 0; i < points.count; i++)
                    if (ScriptObject* const place = As(m, At(points, i), u"SHGameAI.AIAgentInteract"))
                    {
                        ScriptObject& request = PathToAgent(b, *place, 0.0f);
                        Field<uint8_t>(m, request, u"m_PathRequestType") = 1;
                        b.Ask(request), Append(m, b.self, u"m_PathRequests", &request), any = true;
                    }
                if (!any)
                    Remember(b, m.NameFrom(u"AI_LeavePoints"), nullptr);
                return;
            }
            for (int32_t i = 0; i < asked.count; i++)
                if (Status(m, The(m, At(asked, i))) == kWaiting) // 82C758F0
                    return;
            ScriptObject* best = ChooseLeavePoint(b, true);
            if (!best)
                best = ChooseLeavePoint(b, false);
            if (best)
                b.Of<ScriptObject*>(u"m_LastAP") = Field<ScriptObject*>(m, *best, u"m_Target");
            Remember(b, chosen, best ? Field<ScriptObject*>(m, *best, u"m_Target") : nullptr);
        }

        // ---- They go somewhere ----

        uint8_t BeginGoingToPoint(const Behaviour& b) // 82CD0468
        {
            b.Of<ScriptObject*>(u"m_RequestPathFinding") = nullptr, b.Of<bool>(u"m_AlreadyExecuted") = false, b.Of<float>(u"m_RestartTime") = 0.0f;
            return kGoesOn;
        }
        void FollowFound(const Behaviour& b, const char16_t* place) // the way that a service has found
        {
            ScriptObject*& request = b.Of<ScriptObject*>(u"m_RequestPathFinding");
            if (request && Status(b.m, *b.m.Use(request)) == kDone)
                b.HoldAndGive(place, Follow(b, WayOf(b, *request), kRuns)), request = nullptr;
        }
        void GoToPoint(const Behaviour& b) // 82CD0498
        {
            ScriptMachine& m = b.m;
            const float now = Field<float>(m, b.mind.State(), u"m_Time");
            ScriptObject*& request = b.Of<ScriptObject*>(u"m_RequestPathFinding");
            const auto none = [&] { return !request || Status(m, *m.Use(request)) == kFailed; };
            if (b.Of<bool>(u"m_OnlyOneRequest") && b.Of<bool>(u"m_AlreadyExecuted") && !Busy(b, u"m_Command") && none())
                return b.Ends();
            if ((!Busy(b, u"m_Command") || (b.Of<bool>(u"m_RestartPathAfterSpecificTimeRequired") && b.Of<float>(u"m_RestartTime") < now)) && none())
            {
                ScriptObject* const pattern = m.Use(b.Of<ScriptObject*>(u"m_RequestPathFindingTemplate"));
                request = pattern ? &MakeThoughtLike(m, b.state, *pattern) : &New(b, u"SHGameAI.AIRequestPath"); // 82C79078
                b.Of<bool>(u"m_AlreadyExecuted") = true;
                b.Ask(*request);
                b.Of<float>(u"m_RestartTime") = Drawn(b, u"m_RestartPathTimer") + now;
            }
            FollowFound(b, u"m_Command");
        }

        uint8_t BeginFollowing(const Behaviour& b) // 82CD0040
        {
            b.Of<float>(u"m_RestartTime") = 0.0f;
            return kGoesOn;
        }
        ScriptObject* Followed(const Behaviour& b) // function 336
        {
            ScriptMachine& m = b.m;
            const auto just = [&](const char16_t* cls) { return IsJust(m, b.self, cls); };
            if (just(u"SHGameAI.SHAIBehaviourFollowActor")) // 82CD00A8
                return b.Kept(u"m_MemoryTag", u"SHGameAI.AIAgentActor");
            if (just(u"SHGameAI.SHAIBehaviourFollowEnemy")) // 82CEF120
                return EnemyOf(b);
            if (just(u"SHGameAI.SHAIBehaviourFollowLeader")) // 82CD0110
                return m.Use(Field<ScriptObject*>(m, b.mind.Memory(), u"m_Leader"));
            if (just(u"SHGameAI.SHAIBehaviourFollowSphereOfInfluence")) // 82CD0138
            {
                std::vector<ScriptObject*> all = SpheresIn(m, Me(b), u"m_SpheresOfInfluence", b.Of<ScriptObject*>(u"m_SphereOfInfluence"));
                if (!all.empty())
                    SortByDistance(m, all, Here(b));
                return all.empty() ? nullptr : all[0];
            }
            return nullptr;
        }
        void FollowOn(const Behaviour& b) // 82CCFCE8
        {
            ScriptMachine& m = b.m;
            ScriptObject* const whom = Followed(b);
            if (!whom)
                return b.Ends();
            const float far = b.Of<float>(u"m_RunDistance"), may_move = b.Of<float>(u"m_TargetRepositionTolerance"), now = Field<float>(m, b.mind.State(), u"m_Time");
            const Vector there = PlaceOf(m, *whom);
            Vector& last = b.Of<Vector>(u"m_LastTargetPosition");
            float& again = b.Of<float>(u"m_RestartTime");
            if (Busy(b, u"m_Command") && !(Square(last, there) > may_move * may_move) && !(b.Of<bool>(u"m_RestartPathAfterSpecificTimeRequired") && again < now))
                return;
            again = Drawn(b, u"m_RestartPathTimer") + now, last = there;
            ScriptObject& request = PathTo(b, there);
            const uint8_t speed = Square(Here(b), there) < far * far ? kWalks : kRuns;
            Several all(b, false);
            all.And(Not(b, Go(b, request, speed)));
            if (b.Of<bool>(u"m_GoDirectlyToTargetIfFailsRequired"))
            {
                ScriptObject& straight = New(b, u"SHGameAI.AIPath"); // 82D036E8
                Field<Vector>(m, straight, u"m_Destination") = there;
                all.And(Follow(b, &straight, speed));
            }
            else
                all.And(Wait(b, 1.0f));
            b.HoldAndGive(u"m_Command", all.command);
        }

        uint8_t BeginRunningPast(const Behaviour& b) // 82CD8938
        {
            b.Of<bool>(u"m_AlreadyRunning") = false;
            return kGoesOn;
        }
        void RunPast(const Behaviour& b) // 82CD8588: Napier goes somewhere, and runs unless his enemy is near
        {
            ScriptMachine& m = b.m;
            ScriptObject* const target = b.Kept(u"m_TargetMemTag", u"SHGameAI.AIAgentActor");
            if (!target)
                return b.Ends();
            const float may_move = b.Of<float>(u"m_TargetRepositionTolerance"), stop = b.Of<float>(u"m_DistanceToStopNearTarget"), avoid = b.Of<float>(u"m_DistanceToAvoidEnemy");
            const Vector there = PlaceOf(m, *target), here = Here(b);
            ScriptObject& enemy = The(m, EnemyOf(b));
            if (Square(there, here) < stop * stop)
                b.Ends();
            const bool is_near = Square(PlaceOf(m, enemy), here) < avoid * avoid;
            bool& runs = b.Of<bool>(u"m_AlreadyRunning");
            Vector& last = b.Of<Vector>(u"m_LastTargetPosition");
            if (!Busy(b, u"m_Command") || Square(last, there) > may_move * may_move || (!is_near && !runs))
            {
                last = there;
                ScriptObject& request = PathTo(b, there);
                const uint8_t speed = !runs && is_near ? kWalks : kRuns;
                if (speed == kRuns)
                    runs = true;
                Several all(b, false);
                all.And(Not(b, Go(b, request, speed))).And(Wait(b, 1.0f));
                b.HoldAndGive(u"m_Command", all.command);
            }
            if (!runs)
                b.Give(TurnAt(b, &enemy, 0.1f));
        }

        uint8_t BeginSteppingAside(const Behaviour& b) // 82CD1270
        {
            b.Of<bool>(u"m_AvoidingToTheLeft") = WholeNumber(float(b.m.random.Next()) * 0x1.9p-9f) < 50;
            return kGoesOn;
        }
        void StepAside(const Behaviour& b) // 82CD1300
        {
            ScriptMachine& m = b.m;
            const Vector here = Here(b);
            ScriptObject* const who = Known(b, u"AI_StepAsideTarget", u"SHGameAI.AIAgentPawn");
            if (!who || Busy(b, u"m_Command"))
                return;
            const Vector there = PlaceOf(m, *who);
            b.Of<float>(u"m_LastDistanceSquared") = Square(here, there);
            Vector away{ here.x - there.x, here.y - there.y, here.z - there.z };
            away.Normalize(kNothing);
            Vector side{ -away.y, away.x, 0.0f };
            side.Normalize(kNothing);
            if (b.Of<bool>(u"m_AvoidingToTheLeft"))
                side = { side.x * -1.0f, side.y * -1.0f, side.z * -1.0f };
            const float way = Between(m, 0.0f, 1.0f) > 0.5f ? -1.0f : 1.0f, least = b.Of<float>(u"m_MinDistance");
            const Vector to{ side.x * way * least * 1.5f + here.x, side.y * way * least * 1.5f + here.y, side.z * way * least * 1.5f + here.z };
            ScriptObject& request = PathTo(b, to, Between(m, 1.5f, 2.0f) * least);
            Several goes(b, false), all(b, false);
            goes.And(Not(b, Go(b, request, kWalks)));
            all.And(goes.command).And(ToRemember(b, m.NameFrom(u"AI_StepAsideTarget"), nullptr));
            b.HoldAndGive(u"m_Command", all.command);
        }

        // ---- They wait, or notice somebody ----

        void Idle(const Behaviour& b) // 82CCE490
        {
            ScriptMachine& m = b.m;
            ScriptObject& memory = b.mind.Memory();
            std::vector<ScriptObject*> all;
            for (const char16_t* list : { u"m_Enemies", u"m_Friends", u"m_Neutrals" })
                for (int32_t i = 0; i < Field<ScriptArray>(m, memory, list).count; i++)
                    all.push_back(At(Field<ScriptArray>(m, memory, list), i));
            const Vector ahead = Now(b, u"m_DirBody"), here = Here(b);
            SortByDistance(m, all, { here.x + ahead.x * 250.0f, here.y + ahead.y * 250.0f, here.z + ahead.z * 250.0f });
            if (!all.empty() && IsThere(m, The(m, all[0])))
                b.HoldAndGive(u"m_Command", LookAt(b, all[0], 0.1f));
        }
        void WaitOn(const Behaviour& b) // 82CD48B8
        {
            const bool looks = b.Of<bool>(u"m_LookRequired"), turns = b.Of<bool>(u"m_TurnRequired");
            ScriptObject* const enemy = looks || turns ? EnemyOf(b) : nullptr;
            if (enemy && looks)
                b.HoldAndGive(u"m_MainLookCommand", LookAt(b, enemy, 0.1f));
            if (enemy && turns)
                b.HoldAndGive(u"m_MainTurnCommand", TurnAt(b, enemy, 0.1f));
        }
        void WaitAndTurn(const Behaviour& b) // 82CD4A60
        {
            ScriptMachine& m = b.m;
            ScriptObject* const enemy = EnemyOf(b);
            if (!enemy)
                return;
            if (!Busy(b, u"m_CommandTurn"))
            {
                const Vector body = Body(b), there = PlaceOf(m, *enemy), way = UnitAlongGround({ there.x - body.x, there.y - body.y, 0.0f }), ahead = Now(b, u"m_DirBody");
                const float least = float(Cos(double(float(double(b.Of<float>(u"m_AngleTolerance")) * kOfDegrees))));
                if (MulAdd(way.x, ahead.x, MulAdd(ahead.z, way.z, ahead.y * way.y)) < least)
                    b.HoldAndGive(u"m_CommandTurn", TurnWithSteps(b, enemy));
            }
            if (!Busy(b, u"m_CommandLook"))
                b.HoldAndGive(u"m_CommandLook", LookAt(b, enemy, 100.0f));
        }
        uint8_t BeginMeeting(const Behaviour& b) // 82CCD560
        {
            Status(b.m, b.self) = kGoesOn;
            Several all(b, false);
            if (ScriptObject* const enemy = EnemyOf(b))
            {
                Several both(b, true);
                both.Must(Gesture(b, b.m.NameFrom(u"GenericLookAtEnemyAnimation"), enemy)).And(LookAt(b, enemy, 100.0f));
                all.And(both.command);
            }
            else
                all.And(Wait(b, Between(b.m, 0.1f, 1.5f)));
            b.HoldAndGive(u"m_Command", all.command);
            return kGoesOn;
        }
        void Meet(const Behaviour& b) // 82CCD750: afterwards the enemy is known
        {
            if (Busy(b, u"m_Command"))
                return;
            ScriptObject* const enemy = EnemyOf(b);
            if (!enemy)
                return;
            ScriptObject* known = Known(b, u"AI_KnownEnemies", u"OurGameAI.UtilArrayOfObjects");
            if (!known)
                known = &New(b, u"OurGameAI.UtilArrayOfObjects"), Remember(b, b.m.NameFrom(u"AI_KnownEnemies"), known);
            ScriptArray& all = Field<ScriptArray>(b.m, *known, u"m_Array");
            InsertInArray(ElementOf(b.m, *known, u"m_Array"), all, all.count, 1); // even if it was there
            reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = enemy;
        }
        void BeScared(const Behaviour& b) // 82CCDEB0
        {
            if (!Busy(b, u"m_Command"))
            {
                ScriptObject* const enemy = EnemyOf(b);
                Several all(b, false), both(b, true);
                both.Must(Gesture(b, b.m.NameFrom(u"GenericScaredAnimation"), enemy));
                if (enemy)
                    both.And(LookAt(b, enemy, 100.0f));
                all.Must(both.command);
                all.And(ToRemember(b, b.Of<ScriptName>(u"m_MemoryDataAfterFinish"), &New(b, u"SHGameAI.SHAITimeStamp"))); // 82D03048
                all.And(Wait(b, 0.1f));
                b.HoldAndGive(u"m_Command", all.command);
            }
            if (Busy(b, u"m_Command") && b.Of<bool>(u"m_DisabledAsAnAttacker"))
                Field<bool>(b.m, b.mind.State(), u"m_CanBeAnAttacker") = false;
        }
        void StrikeWith(const Behaviour& b, const char16_t* weapon)
        {
            if (Busy(b, u"m_Command"))
                return;
            Several all(b, false);
            if (ScriptObject* const enemy = EnemyOf(b))
                all.Must(Attack(b, enemy, b.m.NameFrom(weapon), 0));
            all.And(Wait(b, Between(b.m, 0.1f, 1.5f)));
            b.HoldAndGive(u"m_Command", all.command);
        }
        void StrikeNearEnemy(const Behaviour& b) { StrikeWith(b, u"GeneralCloseAttack"); } // 82CD4140

        // ---- Those of a group ----

        void AskFor(const Behaviour& b, ScriptObject& request) // from what all minds share
        {
            ScriptObject& news = New(b, u"SHGameAI.SHAIServiceRequestExternal"); // 82D033F0
            Field<ScriptObject*>(b.m, news, u"m_RequestToPass") = &request, Field<ScriptObject*>(b.m, news, u"m_Target") = nullptr;
            b.Ask(news);
        }
        void ApplyForGroup(const Behaviour& b) // 82CD8258
        {
            ScriptMachine& m = b.m;
            ScriptObject* const enemy = EnemyOf(b);
            ScriptObject*& request = b.Of<ScriptObject*>(u"m_Request");
            if (request && (!enemy || !AreSame(m, *enemy, Field<ScriptObject*>(m, *m.Use(request), u"m_Enemy"))))
                Status(m, *m.Use(request)) = kFailed, request = nullptr;
            if (!enemy || request)
                return;
            ScriptObject* const pattern = m.Use(b.Of<ScriptObject*>(u"m_RequestTemplate"));
            request = pattern ? &MakeThoughtLike(m, b.state, *pattern) : &New(b, u"SHGameAI.SHAIServiceRequestGroupBase"); // 82D04F50
            Field<ScriptObject*>(m, *request, u"m_Me") = &Me(b), Field<ScriptObject*>(m, *request, u"m_Enemy") = enemy;
            AskFor(b, *request);
        }
        void ApplyForPlace(const Behaviour& b) // 82CD8458
        {
            ScriptMachine& m = b.m;
            ScriptObject* const enemy = EnemyOf(b);
            ScriptObject*& last = b.Of<ScriptObject*>(u"m_LastEnemy");
            if (last ? AreSame(m, *m.Use(last), enemy) : !enemy)
                return;
            last = enemy;
            ScriptObject& request = New(b, u"SHGameAI.AIServiceRequestScriptControlSetEnemy"); // 82C076B8
            Field<ScriptObject*>(m, request, u"m_Enemy") = last, Field<ScriptObject*>(m, request, u"m_AffectedPawn") = &Me(b);
            AskFor(b, request);
        }
        uint8_t BeginChangingPlace(const Behaviour& b) // 82CCD8C8
        {
            Status(b.m, b.self) = kGoesOn;
            Hold(b.m, b.Place(u"m_Command"), nullptr);
            const float now = Field<float>(b.m, b.mind.State(), u"m_Time");
            b.Of<float>(u"m_FirstWaitEnd") = Drawn(b, u"m_WaitBeforeReposition") + now;
            return kGoesOn;
        }
        void ChangePlaceTo(const Behaviour& b, ScriptObject* enemy, const Vector& wanted)
        {
            ScriptMachine& m = b.m;
            ScriptObject& now = b.mind.State();
            const Members distance = b.Part(u"m_DistFromEnemy");
            Vector& last = b.Of<Vector>(u"m_LastTargetPosition");
            const float may_move = b.Of<float>(u"m_TargetRepositionTollerance"), far = b.Of<float>(u"m_RunDistance");
            if (Busy(b, u"m_Command") && !(Square(last, wanted) > may_move * may_move))
                return;
            last = wanted;
            Several all(b, false);
            if (const float left = b.Of<float>(u"m_FirstWaitEnd") - Field<float>(m, now, u"m_Time"); left > 0.0f)
                all.And(Wait(b, left));
            if (Square(wanted, Here(b)) > far * far)
            {
                Several first(b, false);
                ScriptObject& there = PathTo(b, wanted);
                first.Must(Request(b, there, false)).And(Follow(b, WayOf(b, there), kRuns));
                Several second(b, false);
                const Vector enemys = PlaceOf(m, *enemy);
                ScriptObject& nearer = PathTo(b, enemys, 0.0f, Draw(m, distance));
                second.Must(Request(b, nearer, false)).And(Follow(b, WayOf(b, nearer), kRuns));
                all.Must(Not(b, first.command)).And(second.command); // the other one if there is no way to the first
            }
            else
            {
                Several both(b, true);
                both.Must(Go(b, PathTo(b, wanted), kRuns)).And(TurnAt(b, enemy, 100.0f));
                all.And(both.command);
            }
            all.And(LookAt(b, enemy, 1.0f));
            b.HoldAndGive(u"m_Command", all.command);
            Remember(b, m.NameFrom(u"AI_MovingToGroupPosition"), &all.command); // 82CA19D8
        }
        void ChangePlace(const Behaviour& b) // 82CD42E8: to one around the enemy
        {
            ScriptObject* const enemy = EnemyOf(b);
            if (!enemy)
                return;
            const Members distance = b.Part(u"m_DistFromEnemy");
            ChangePlaceTo(b, enemy, PlaceInGroup(b.m, b.state, Here(b), PlaceOf(b.m, *enemy), Field<Vector>(b.m, b.mind.State(), u"m_DirectionFromEnemy"), distance.Get<float>(u"m_Value"), distance.Get<float>(u"m_PM")));
        }
        void ChangeScreamersPlace(const Behaviour& b) // 82CCD948: as far away as is drawn, whatever stands there
        {
            ScriptObject* const enemy = EnemyOf(b);
            if (!enemy)
                return;
            const Vector way = Field<Vector>(b.m, b.mind.State(), u"m_DirectionFromEnemy");
            const float away = Drawn(b, u"m_DistFromEnemy");
            const Vector there = PlaceOf(b.m, *enemy);
            ChangePlaceTo(b, enemy, { way.x * away + there.x, there.y + way.y * away, there.z + way.z * away });
        }

        // ---- They go around their enemy ----

        uint8_t BeginCircling(const Behaviour& b) // 82CD1F88
        {
            b.Of<bool>(u"m_LastMoveClockwise") = Heads(b.m);
            b.Of<float>(u"m_ChangeDirectionTime") = 0.0f, b.Of<int32_t>(u"m_NumberOfLastFailedRequests") = 0, b.Of<ScriptObject*>(u"m_ActualPath") = nullptr;
            return kGoesOn;
        }
        ScriptObject& AskForArc(const Behaviour& b, ScriptObject& enemy) // points on an arc, which the way is to lead along
        {
            ScriptMachine& m = b.m;
            const int32_t count = b.Of<int32_t>(u"m_PathGranularity");
            if (count == 0)
                throw ScriptError("an arc of no parts"); // it divides by them
            const int32_t step = (b.Of<bool>(u"m_LastMoveClockwise") ? -1 : 1) * (196605 / (count * 4));
            const Vector body = Body(b), centre = PlaceOf(m, enemy), up{ 0.0f, 0.0f, 1.0f };
            Vector way = UnitAlongGround({ body.x - centre.x, body.y - centre.y, 0.0f });
            const float wanted = Drawn(b, u"m_DesiredDistanceFromEnemy"), x = centre.x - body.x, y = centre.y - body.y;
            const float now = std::sqrt(MulAdd(y, y, x * x)), more = count > 0 ? float(double(wanted - now) / double(float(count))) : 0.0f;
            std::vector<ScriptObject*> points;
            int32_t old = 0;
            for (int32_t i = 0; i < count; i++)
            {
                ScriptArray& known = b.Of<ScriptArray>(u"m_PointsForReuse");
                ScriptObject* const path = m.Use(b.Of<ScriptObject*>(u"m_ActualPath"));
                ScriptObject* point = nullptr;
                for (; old < known.count; old++) // one that neither this way has nor the one that they go now
                {
                    ScriptObject* const one = At(known, old);
                    bool taken = std::find(points.begin(), points.end(), one) != points.end();
                    if (path)
                        for (int32_t k = 0; k < Field<ScriptArray>(m, *path, u"m_Points").count && !taken; k++)
                            taken = At(Field<ScriptArray>(m, *path, u"m_Points"), k) == one;
                    if (!taken)
                    {
                        point = one;
                        break;
                    }
                }
                way = TurnedAbout(way, step, up);
                const float far = MulAdd(float(i + 1), more, now);
                const Vector place{ centre.x + far * way.x, centre.y + way.y * far, centre.z + way.z * far };
                if (point)
                    Field<Vector>(m, *m.Use(point), u"m_PseudoPosition") = place;
                else
                {
                    point = &New(b, u"SHGameAI.AIAgentPseudoActor"); // 82D03148
                    Field<ScriptObject*>(m, *point, u"m_WrappedObject") = nullptr;
                    Field<Vector>(m, *point, u"m_PseudoPosition") = place;
                    InsertInArray(ElementOf(m, b.self, u"m_PointsForReuse"), known, known.count, 1);
                    reinterpret_cast<ScriptObject**>(known.data)[known.count - 1] = point;
                }
                points.push_back(point);
            }
            way = TurnedAbout(way, step, up);
            ScriptObject& request = PathTo(b, { way.x * wanted + centre.x, centre.y + way.y * wanted, centre.z + way.z * wanted }, 0.0f, 0.0f, u"SHGameAI.AIReqSpecificPositionLineOfSightToTarget"); // 82CB1E40
            Field<ScriptObject*>(m, request, u"m_LineOfSightTarget") = &enemy;
            ScriptObject& path = Needed(m, request, u"m_Path");
            for (ScriptObject* const point : points)
            {
                ScriptArray& all = Field<ScriptArray>(m, path, u"m_Points");
                InsertInArray(ElementOf(m, path, u"m_Points"), all, all.count, 1);
                reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = point;
            }
            Field<bool>(m, path, u"m_DynamicReductionEnabled") = false;
            return request;
        }
        void Circle(const Behaviour& b) // 82CD2010
        {
            ScriptMachine& m = b.m;
            const float now = Field<float>(m, b.mind.State(), u"m_Time");
            ScriptObject *&request = b.Of<ScriptObject*>(u"m_RequestPathFinding"), *&path = b.Of<ScriptObject*>(u"m_ActualPath");
            bool& clockwise = b.Of<bool>(u"m_LastMoveClockwise");
            int32_t& failed = b.Of<int32_t>(u"m_NumberOfLastFailedRequests");
            const auto how = [&] { return Status(m, *m.Use(request)); };
            if (request && (how() == kFailed || (how() == kDone && LengthFrom(m, Needed(m, *request, u"m_Path"), Body(b)) < b.Of<float>(u"m_MinimalPathLength"))))
            {
                clockwise = !clockwise;
                if (++failed > b.Of<int32_t>(u"m_MaximalNumberOfFailedRequest"))
                    return b.Ends();
            }
            ScriptObject* const enemy = EnemyOf(b);
            if (!enemy)
                return b.Ends();
            float& change = b.Of<float>(u"m_ChangeDirectionTime");
            if (!request || how() == kFailed)
            {
                const auto moved = [&] {
                    const float may_move = b.Of<float>(u"m_EnemyRepositionTolerance");
                    return Square(b.Of<Vector>(u"m_LastEnemyPos"), PlaceOf(m, *enemy)) > may_move * may_move;
                };
                if (change < now || !GoesOn(m, The(m, b.Place(u"m_Command").command)) || !path || moved())
                {
                    request = &AskForArc(b, *enemy);
                    b.Ask(*request);
                    b.Of<Vector>(u"m_LastEnemyPos") = PlaceOf(m, *enemy);
                }
            }
            if (!request || how() != kDone)
                return;
            failed = 0;
            if (change < now)
                clockwise = Heads(m);
            change = Drawn(b, u"m_ChangeDirectionDelay") + now;
            path = WayOf(b, *request);
            Several all(b, true);
            all.Must(Follow(b, path, kRuns)).And(LookAt(b, enemy, 10.0f)).And(TurnAt(b, enemy, 10.0f));
            request = nullptr;
            b.HoldAndGive(u"m_Command", all.command);
        }

        // ---- They attack ----

        uint8_t BeginAttacking(const Behaviour& b) // 82CD56F8
        {
            constexpr uint8_t kSpecial = 3; // m_ActionType
            Status(b.m, b.self) = kGoesOn;
            if (ScriptObject* const enemy = EnemyOf(b))
                b.HoldAndGive(u"m_Command", Attack(b, enemy, b.Of<ScriptName>(u"m_ActionIdentifier"), b.Of<uint8_t>(u"m_AttackType"),
                                                   b.Of<uint8_t>(u"m_ActionType") == kSpecial ? u"SHGameAI.SHAICommandAttackSpecial" : u"SHGameAI.SHAICommandAttack")); // 82D021F8
            return kGoesOn;
        }
        float HowStraight(ScriptMachine& m, ScriptObject& agent, const Vector& there) // 82CB22C8: 1 when it looks right at that place
        {
            const Vector from = PlaceOf(m, agent);
            Vector way{ there.x - from.x, there.y - from.y, there.z - from.z };
            way.Normalize(kNothing);
            const Vector ahead = WhereLooks(m, agent);
            return MulAdd(way.x, ahead.x, MulAdd(ahead.z, way.z, ahead.y * way.y));
        }
        std::vector<Members> Weapons(const Behaviour& b)
        {
            std::vector<Members> weapons;
            const ScriptArray& liked = b.Of<ScriptArray>(u"m_WeaponPreference");
            for (int32_t i = 0; i < liked.count; i++)
                weapons.push_back(InList(b.m, b.self, u"m_WeaponPreference", liked, i));
            return weapons;
        }
        uint8_t BeginFarAttack(const Behaviour& b) // 82CD3870
        {
            ScriptMachine& m = b.m;
            Status(m, b.self) = kGoesOn;
            ScriptObject* const enemy = EnemyOf(b);
            if (!enemy || !(Between(m, 0.0f, 1.0f) < b.Of<float>(u"m_ChanceOfFarAttack")))
                return kGoesOn;
            ScriptObject& me = Me(b);
            Several all(b, false);
            const Vector there = PlaceOf(m, *enemy);
            const float least = float(Cos(double(float(double(b.Of<float>(u"m_MinimalAngleForTurn")) * kOfDegrees))));
            if (HowStraight(m, me, there) < least)
                all.And(TurnWithSteps(b, enemy));
            all.Must(Attack(b, enemy, Preferred(m, Weapons(b), m.NameFrom(u"GeneralFarAttack")), 0));
            b.HoldAndGive(u"m_Command", all.command);
            return kGoesOn;
        }
        uint8_t BeginMediumAttack(const Behaviour& b) // 82CD3B48
        {
            ScriptMachine& m = b.m;
            Status(m, b.self) = kGoesOn;
            ScriptObject* const enemy = EnemyOf(b);
            if (!enemy || !Toss(m, b.Part(u"m_ChanceOfMediumAttack")))
                return kGoesOn;
            Several all(b, false), strikes(b, true);
            all.And(TurnAt(b, enemy, 0.0f));
            all.And(strikes.Must(Attack(b, enemy, m.NameFrom(u"GeneralMediumAttack"), 4)).command);
            all.And(Wait(b, Between(m, 0.0f, 0.5f)));
            b.Give(all.command), Hold(m, b.Place(u"m_Command"), &all.command);
            return kGoesOn;
        }

        uint8_t BeginCloseCombat(const Behaviour& b) // 82CD2A28
        {
            Status(b.m, b.self) = kGoesOn;
            b.Of<int32_t>(u"m_AttackChainIndex") = 0, b.Of<int32_t>(u"m_AttackChainSize") = DrawnNumber(b.m, b.Part(u"m_AttackChainMaximum"));
            b.Of<float>(u"m_RunningMustFinishAt") = Field<float>(b.m, b.mind.State(), u"m_Time") + 1.0f;
            return kGoesOn;
        }
        void Strike(const Behaviour& b, ScriptObject& enemy, const Vector& here, const Vector& way) // one blow of several, and what comes after the last one
        {
            ScriptMachine& m = b.m;
            const ScriptArray& sets = b.Of<ScriptArray>(u"m_WeaponSetsPreference");
            int32_t& blow = b.Of<int32_t>(u"m_AttackChainIndex");
            ScriptName weapon = m.NameFrom(u"GeneralCloseAttack");
            if (const int32_t set = blow < sets.count ? blow : sets.count - 1; set >= 0)
            {
                const Members one = InList(m, b.self, u"m_WeaponSetsPreference", sets, set);
                std::vector<Members> weapons;
                for (int32_t i = 0; i < one.Get<ScriptArray>(u"m_WeaponSet").count; i++)
                    weapons.push_back(one.InList(u"m_WeaponSet", i));
                weapon = Preferred(m, weapons, weapon);
            }
            const auto rest = [&] { GiveUp(m, b.Place(u"m_CommandSecondaryRun")), GiveUp(m, b.Place(u"m_CommandSecondaryObserve")); };
            if (++blow < b.Of<int32_t>(u"m_AttackChainSize"))
                return b.HoldAndGive(u"m_CommandAttack", Attack(b, &enemy, weapon, 0)), rest();
            Several both(b, true), all(b, false);
            all.Must(Attack(b, &enemy, weapon, 0));
            if (const ScriptName gesture = b.Of<ScriptName>(u"m_GestureAfterAttackChain"); gesture != ScriptName{})
                all.And(Gesture(b, gesture, &enemy));
            if (!b.Of<bool>(u"m_TerminationAfterAttackChainRequired"))
            {
                float seconds = 10.0f;
                if (Between(m, 0.0f, 1.0f) < b.Of<float>(u"m_RepositionAfterAttackChance"))
                {
                    Vector side{ -way.y, way.x, 0.0f };
                    side.Normalize(kNothing);
                    if (Heads(m))
                        side = { side.x * -1.0f, side.y * -1.0f, side.z * -1.0f };
                    const float far = b.Of<float>(u"m_RepositionRadius");
                    both.Must(Go(b, PathTo(b, { far * side.x + here.x, side.y * far + here.y, side.z * far + here.z }), kRuns));
                    both.And(LookAt(b, &enemy, seconds));
                }
                else
                {
                    seconds = Drawn(b, u"m_DelayAfterAttack");
                    both.Must(LookAt(b, &enemy, seconds));
                }
                both.And(TurnAt(b, &enemy, seconds));
                all.And(both.command);
            }
            b.HoldAndGive(u"m_CommandAttack", all.command), rest();
        }
        void FightClose(const Behaviour& b) // 82CD2A98
        {
            ScriptMachine& m = b.m;
            ScriptObject* const enemy = EnemyOf(b);
            if (!enemy)
                return;
            const Vector here = Here(b), there = PlaceOf(m, *enemy);
            const float now = Field<float>(m, b.mind.State(), u"m_Time");
            const Vector off{ there.x - here.x, there.y - here.y, there.z - here.z };
            const float distance = std::sqrt(MulAdd(off.x, off.x, MulAdd(off.z, off.z, off.y * off.y))), by = 1.0f / distance;
            if (Busy(b, u"m_CommandAttack"))
                return;
            if (int32_t& blow = b.Of<int32_t>(u"m_AttackChainIndex"); b.Of<int32_t>(u"m_AttackChainSize") == blow)
            {
                if (b.Of<bool>(u"m_TerminationAfterAttackChainRequired"))
                    return b.Ends();
                blow = 0, b.Of<int32_t>(u"m_AttackChainSize") = DrawnNumber(m, b.Part(u"m_AttackChainMaximum"));
            }
            if (distance < b.Of<float>(u"m_DistAttack"))
                return Strike(b, *enemy, here, { off.x * by, off.y * by, 0.0f });

            // They run after the enemy, and stop now and then
            float& finish = b.Of<float>(u"m_RunningMustFinishAt");
            const bool may_run = now < finish || double(Drawn(b, u"m_DelayAfterRunning")) < 1e-8;
            if (!Busy(b, u"m_CommandSecondaryObserve") && !may_run)
            {
                const float rests = Drawn(b, u"m_DelayAfterRunning");
                Several both(b, true);
                if (const ScriptName gesture = b.Of<ScriptName>(u"m_GestureBetweenConsecutiveRunning"); gesture != ScriptName{})
                    both.And(Gesture(b, gesture, enemy));
                else
                    both.And(LookAt(b, enemy, rests)).Must(Wait(b, rests));
                GiveUp(m, b.Place(u"m_CommandSecondaryRun"));
                b.HoldAndGive(u"m_CommandSecondaryObserve", both.command);
                finish = Drawn(b, u"m_MaximalRunningTime") + rests + now;
            }
            if (Busy(b, u"m_CommandSecondaryObserve"))
                return;
            FollowFound(b, u"m_CommandSecondaryRun");
            constexpr float kFar = 10000.0f; // a metre, squared
            float& not_before = b.Of<float>(u"m_RunningCannotBeRecalculatedUntil");
            const bool moved = Square(b.Of<Vector>(u"m_LastEnemyPos"), there) > kFar, may_change = not_before < now;
            if ((Busy(b, u"m_CommandSecondaryRun") && !moved) || !may_change)
                return;
            Vector to = there;
            const Vector speed = HowMoves(m, *enemy);
            if (double(std::sqrt(MulAdd(speed.x, speed.x, MulAdd(speed.y, speed.y, speed.z * speed.z)))) > 1e-8) // to where they will be
            {
                const Vector ahead = Unit(speed, MulAdd(speed.x, speed.x, MulAdd(speed.z, speed.z, speed.y * speed.y)));
                to = { ahead.x * 100.0f + to.x, to.y + ahead.y * 100.0f, to.z + ahead.z * 100.0f };
            }
            ScriptObject& request = PathTo(b, to);
            b.Of<ScriptObject*>(u"m_RequestPathFinding") = &request;
            b.Ask(request);
            b.Of<Vector>(u"m_LastEnemyPos") = there;
            not_before = Drawn(b, u"m_MinimalRunningTime") + now;
        }

        // ---- They defend themselves, or fight with their hands ----

        uint8_t BeginDefending(const Behaviour& b) // 82CD3D38: jumps out of the way, not towards the one who attacks
        {
            ScriptMachine& m = b.m;
            Status(m, b.self) = kGoesOn;
            ScriptObject* const ways = Known(b, u"AI_GeneralDodges", u"SHGameAI.UtilArrayOfVectors");
            ScriptObject* const attacker = Known(b, u"AI_ActualAttacker", u"SHGameAI.AIAgentAttacker");
            if (!attacker || !ways || Field<ScriptArray>(m, *ways, u"m_Array").count <= 0)
                return kGoesOn;
            const ScriptArray& all = Field<ScriptArray>(m, *ways, u"m_Array");
            const Vector body = Body(b), there = PlaceOf(m, *attacker), off{ there.x - body.x, there.y - body.y, there.z - body.z };
            const Vector way = Unit(off, MulAdd(off.x, off.x, MulAdd(off.z, off.z, off.y * off.y)));
            const Vector seen = Through(way, Matrix::FromRotationAndOrigin(ToRotator(Now(b, u"m_DirBody")), {}).Inverse(), 1, 2, 0);
            std::vector<int32_t> good;
            for (int32_t i = 0; i < all.count; i++)
                if (const Vector& one = reinterpret_cast<const Vector*>(all.data)[i]; MulAdd(one.x, seen.x, MulAdd(one.z, seen.z, one.y * seen.y)) < 0x1.99999ap-3f)
                    good.push_back(i);
            ScriptObject& command = New(b, u"SHGameAI.SHAICommandDodge"); // 82CB0B78
            Field<int32_t>(m, command, u"m_DodgeIndex") = good.empty() ? OneOf(m, all.count) : good[OneOf(m, int32_t(good.size()))];
            b.HoldAndGive(u"m_Command", command);
            return kGoesOn;
        }

        uint8_t BeginContest(const Behaviour& b) // 82CD35B8
        {
            Status(b.m, b.self) = kGoesOn;
            ScriptObject* const enemy = EnemyOf(b);
            if (!enemy)
                return kGoesOn;
            const Together both{ b };
            ScriptObject& me = Me(b);
            const auto against = [&](ScriptObject* whom) -> ScriptObject& { // 82CB0D80
                ScriptObject& command = New(b, u"SHGameAI.SHAICommandCloseCombatStart");
                Field<ScriptObject*>(b.m, command, u"m_Enemy") = whom, Field<bool>(b.m, command, u"m_Attacker") = false;
                Field<int32_t>(b.m, command, u"m_Phase") = b.Of<int32_t>(u"m_InitPhase");
                return command;
            };
            both.Add(enemy, against(&me)), both.Add(&me, against(enemy));
            both.Give(u"m_Command");
            return kGoesOn;
        }
        uint8_t BeginEndOfContest(const Behaviour& b) // 82CD36E0
        {
            Status(b.m, b.self) = kGoesOn;
            ScriptObject& now = b.mind.State();
            ScriptObject* const enemy = b.m.Use(Field<ScriptObject*>(b.m, now, u"m_CloseCombatEnemy"));
            if (!enemy)
                return kGoesOn;
            const Together both{ b };
            const auto action = [&](const char16_t* name) { // 82375448
                ScriptObject& pattern = Needed(b.m, b.self, name);
                return b.m.MakeObject(pattern.type->id, b.state.transient, {}, &pattern);
            };
            const auto add = [&](ScriptObject* who, ScriptObject* what) { // 82CB0018
                ScriptObject& command = New(b, u"SHGameAI.SHAICommandPawnAction");
                Field<ScriptObject*>(b.m, command, u"m_PawnAction") = what;
                both.Add(who, command);
            };
            ScriptObject *const mine = action(u"m_MyAction"), *const theirs = action(u"m_EnemyAction");
            add(&Me(b), mine), add(enemy, theirs);
            both.Give(u"m_Command");
            return kGoesOn;
        }

        // ---- The screamers ----

        void WaitAndLook(const Behaviour& b) // 82CCE188
        {
            if (Busy(b, u"m_Command"))
                return;
            Several all(b, false);
            if (ScriptObject* const enemy = EnemyOf(b))
            {
                Several both(b, true);
                both.Must(Gesture(b, b.m.NameFrom(u"GenericLookAtEnemyAnimation"), enemy)).And(LookAt(b, enemy, 100.0f));
                all.And(both.command);
            }
            all.And(Wait(b, Between(b.m, 1.0f, 3.0f)));
            b.HoldAndGive(u"m_Command", all.command);
        }
        uint8_t BeginClawing(const Behaviour& b) // 82CCC2C8
        {
            b.Of<int32_t>(u"m_ConsecutiveAttacksLeft") = DrawnNumber(b.m, b.Part(u"m_ConsecutiveAttackMaximum"));
            return kGoesOn;
        }
        void Claw(const Behaviour& b, ScriptObject& enemy, const Vector& here, const Vector& way)
        {
            ScriptMachine& m = b.m;
            const ScriptName claws = m.NameFrom(u"ScreamerClaws");
            if (int32_t& left = b.Of<int32_t>(u"m_ConsecutiveAttacksLeft"); --left > 0)
                b.HoldAndGive(u"m_CommandAttack", Attack(b, &enemy, claws, 0));
            else
            {
                Several both(b, true);
                float turns = 10.0f;
                if (const float chance = b.Of<float>(u"m_RepositionAfterAttackClawsChance"); Between(m, 0.0f, 1.0f) < chance) // away from the enemy, to any side
                {
                    const float far = b.Of<float>(u"m_RepositionRadius"), x = far * way.x, y = way.y * far, z = way.z * far;
                    const float along = LessMul(Between(m, 0.0f, 1.0f), 2.0f, 1.0f) * far, across = LessMul(Between(m, 0.0f, 1.0f), 2.0f, 1.0f) * far;
                    both.Must(Go(b, PathTo(b, { (across - x) + here.x, (along - y) + here.y, here.z - z }), kRuns)).And(LookAt(b, &enemy, 10.0f));
                }
                else
                    turns = Drawn(b, u"m_DelayAfterAttack"), both.Must(LookAt(b, &enemy, turns));
                both.And(TurnAt(b, &enemy, turns));
                Several all(b, false);
                all.Must(Attack(b, &enemy, claws, 0)).And(both.command);
                b.HoldAndGive(u"m_CommandAttack", all.command);
            }
            GiveUp(m, b.Place(u"m_CommandSecondaryRun")), GiveUp(m, b.Place(u"m_CommandSecondaryObserve"));
        }
        void ClawOn(const Behaviour& b) // 82CCC308
        {
            ScriptMachine& m = b.m;
            const Vector here = Here(b);
            ScriptObject& enemy = The(m, EnemyOf(b));
            const Vector there = PlaceOf(m, enemy), off{ there.x - here.x, there.y - here.y, there.z - here.z };
            const float now = Field<float>(m, b.mind.State(), u"m_Time");
            const float distance = std::sqrt(MulAdd(off.x, off.x, MulAdd(off.z, off.z, off.y * off.y))), by = 1.0f / distance;
            if (Busy(b, u"m_CommandAttack"))
                return;
            if (int32_t& left = b.Of<int32_t>(u"m_ConsecutiveAttacksLeft"); left <= 0)
                left = DrawnNumber(m, b.Part(u"m_ConsecutiveAttackMaximum"));
            if (distance < b.Of<float>(u"m_DistAttackClaw"))
                return Claw(b, enemy, here, { off.x * by, off.y * by, off.z * by });

            float& finish = b.Of<float>(u"m_RunningMustFinishAt");
            const bool may_run = now < finish;
            if (!Busy(b, u"m_CommandSecondaryObserve") && !may_run)
            {
                const float rests = Drawn(b, u"m_DelayAfterRunning");
                Several both(b, true);
                both.And(Gesture(b, m.NameFrom(u"GenericLookAtEnemyAnimation"), &enemy)).And(LookAt(b, &enemy, rests)).Must(Wait(b, rests));
                GiveUp(m, b.Place(u"m_CommandSecondaryRun"));
                b.HoldAndGive(u"m_CommandSecondaryObserve", both.command);
                finish = Drawn(b, u"m_MaximalRunningTime") + rests + now;
            }
            if (Busy(b, u"m_CommandSecondaryObserve"))
                return;
            constexpr float kFar = 10000.0f; // a metre, squared
            float& not_before = b.Of<float>(u"m_RunningCannotBeRecalculatedUntil");
            const bool moved = Square(b.Of<Vector>(u"m_LastEnemyPos"), there) > kFar, may_change = not_before < now;
            if (Busy(b, u"m_CommandSecondaryRun") && !(moved && may_change))
                return;
            Several run(b, false);
            run.And(Go(b, PathTo(b, there), kRuns));
            b.HoldAndGive(u"m_CommandSecondaryRun", run.command);
            b.Of<Vector>(u"m_LastEnemyPos") = there;
            not_before = Drawn(b, u"m_MinimalRunningTime") + now;
        }
        uint8_t BeginLeaping(const Behaviour& b) // 82CCCE68
        {
            Status(b.m, b.self) = kGoesOn;
            ScriptObject* const enemy = EnemyOf(b);
            if (!enemy || !Toss(b.m, b.Part(u"m_ChanceOfJump")))
                return kGoesOn;
            Several all(b, false);
            all.And(TurnAt(b, enemy, 0.0f));
            Several strikes(b, true);
            const float delay = Drawn(b, u"m_MediumAttackDelay");
            ScriptObject& leap = Attack(b, enemy, b.m.NameFrom(u"ScreamerMediumAttack"), 4);
            Field<float>(b.m, leap, u"m_MinimalDelayAfterAttack") = delay;
            all.And(strikes.Must(leap).command);
            all.And(Wait(b, Between(b.m, 0.0f, 0.5f)));
            b.Give(all.command), Hold(b.m, b.Place(u"m_Command"), &all.command);
            return kGoesOn;
        }
        uint8_t BeginScreaming(const Behaviour& b) // 82CCCBB8
        {
            Status(b.m, b.self) = kGoesOn;
            ScriptObject* const enemy = EnemyOf(b);
            if (!enemy || !(Between(b.m, 0.0f, 1.0f) < b.Of<float>(u"m_ChanceOfScream")))
                return kGoesOn;
            Several all(b, false), both(b, true);
            const float delay = Drawn(b, u"m_ScreamDelay");
            ScriptObject& scream = Attack(b, enemy, b.m.NameFrom(u"ScreamerScream"), 4, u"SHGameAI.SHAICommandScreamerAttackScream"); // 82CB0D00
            Field<float>(b.m, scream, u"m_MinimalDelayAfterAttack") = delay;
            all.And(both.Must(scream).And(LookAt(b, enemy, 100.0f)).command);
            b.HoldAndGive(u"m_Command", all.command);
            return kGoesOn;
        }
        void JumpOutOfTheWay(const Behaviour& b) // 82CCD130
        {
            ScriptMachine& m = b.m;
            if (Busy(b, u"m_Command"))
                return;
            ScriptObject* const ways = Known(b, u"AI_GeneralDodges", u"SHGameAI.UtilArrayOfVectors");
            ScriptObject* const attacker = Known(b, u"AI_ActualAttacker", u"SHGameAI.AIAgentAttacker");
            if (!attacker)
                return;
            Several both(b, true);
            both.Must(Wait(b, Drawn(b, u"m_DelayBeforeDodge")));
            const Members delay = b.Part(u"m_DelayBeforeDodge");
            both.And(LookAt(b, attacker, delay.Get<float>(u"m_PM") + delay.Get<float>(u"m_Value")));
            Several all(b, false);
            all.And(both.command);
            const int32_t count = Field<ScriptArray>(m, The(m, ways), u"m_Array").count, which = count > 0 ? OneOf(m, count) : 0;
            ScriptObject& jump = New(b, u"SHGameAI.SHAICommandDodge"); // 82CB0B78
            Field<int32_t>(m, jump, u"m_DodgeIndex") = which;
            b.HoldAndGive(u"m_Command", all.And(jump).command);
        }
        uint8_t BeginJumpingAt(const Behaviour& b) { return b.Of<ScriptObject*>(u"m_RequestToEnemy") = nullptr, kGoesOn; } // 82CCC0B0
        void JumpAt(const Behaviour& b)                                                                                    // 82CCC0C8: the enemy is asked first
        {
            ScriptMachine& m = b.m;
            ScriptObject*& asked = b.Of<ScriptObject*>(u"m_RequestToEnemy");
            const uint8_t answer = asked ? Status(m, *m.Use(asked)) : uint8_t(kFailed);
            if (answer == kFailed)
            {
                ScriptObject* const enemy = EnemyOf(b);
                ScriptObject& passes = New(b, u"SHGameAI.SHAIServiceRequestExternal"); // 82D033F0
                Field<ScriptObject*>(m, passes, u"m_Target") = enemy;
                ScriptObject& start = New(b, u"SHGameAI.SHAIServiceRequestCloseCombatStart");
                Field<ScriptObject*>(m, start, u"m_Enemy") = &Me(b), Field<ScriptObject*>(m, passes, u"m_RequestToPass") = &start;
                b.Ask(passes), asked = &start;
            }
            else if (answer == kDone && !Busy(b, u"m_MainCommand"))
            {
                ScriptObject& jump = Attack(b, EnemyOf(b), m.NameFrom(u"ScreamerJump"), 4);
                b.Give(jump), Hold(m, b.Place(u"m_MainCommand"), &jump);
            }
        }

        // ---- Others that levels hardly use ----

        ScriptObject& AnyPath(const Behaviour& b, const Vector& around, float least, float most, float longest) // 82CB1B88
        {
            ScriptObject& request = New(b, u"SHGameAI.AIReqRandomPosition");
            Field<float>(b.m, request, u"m_MinRadiusExclude") = least, Field<float>(b.m, request, u"m_MaxRadiusInclude") = most;
            Field<float>(b.m, request, u"m_MaxPathLength") = longest, Field<Vector>(b.m, request, u"m_Center") = around;
            return request;
        }
        void AskAnew(const Behaviour& b, const char16_t* place, ScriptObject& request) { b.Of<ScriptObject*>(place) = &request, b.Ask(request); }

        void Avoid(const Behaviour& b) // 82CCE778
        {
            ScriptMachine& m = b.m;
            const Vector here = Here(b), there = PlaceOf(m, The(m, EnemyOf(b))), off{ there.x - here.x, there.y - here.y, there.z - here.z };
            const float distance = std::sqrt(MulAdd(off.x, off.x, MulAdd(off.z, off.z, off.y * off.y))), by = 1.0f / distance;
            if (Busy(b, u"m_Command"))
                return;
            ScriptObject*& request = b.Of<ScriptObject*>(u"m_PositionRequest");
            if (request && Status(m, *m.Use(request)) != kFailed)
            {
                if (Status(m, *m.Use(request)) != kDone)
                    return;
                ScriptObject& path = Needed(m, *m.Use(request), u"m_Path");
                if (Square(Field<Vector>(m, path, u"m_Destination"), there) > distance) // the one is squared, the other is not
                    return b.HoldAndGive(u"m_Command", Follow(b, &path, kRuns)), void(request = nullptr);
            }
            constexpr float kAway = 1000.0f;
            AskAnew(b, u"m_PositionRequest", AnyPath(b, { here.x - off.x * by * kAway, here.y - off.y * by * kAway, here.z - off.z * by * kAway }, 0.0f, kAway, 0.0f));
        }
        void GoBlindly(const Behaviour& b) // 82CCE9F0
        {
            ScriptMachine& m = b.m;
            if (Busy(b, u"m_Command"))
                return;
            ScriptObject*& request = b.Of<ScriptObject*>(u"m_PosRequest");
            if (!request || Status(m, *m.Use(request)) == kFailed)
            {
                const float far = b.Of<float>(u"m_Radius");
                AskAnew(b, u"m_PosRequest", AnyPath(b, Here(b), 1.0f, far, far + 100.0f));
            }
            ScriptObject& asked = *m.Use(request);
            if (Status(m, asked) == kDone)
            {
                Several all(b, false);
                b.HoldAndGive(u"m_Command", all.Must(Follow(b, WayOf(b, asked), kWalks)).command), request = nullptr;
            }
            else if (Status(m, asked) == kFailed)
                b.HoldAndGive(u"m_Command", Wait(b, Between(m, 0.1f, 0.5f))), request = nullptr;
        }
        void FightWithWeapon(const Behaviour& b) // 82CCF4C8
        {
            ScriptMachine& m = b.m;
            const Vector here = Here(b);
            ScriptObject& enemy = The(m, EnemyOf(b));
            const Vector there = PlaceOf(m, enemy), off{ there.x - here.x, there.y - here.y, there.z - here.z };
            const float distance = std::sqrt(MulAdd(off.x, off.x, MulAdd(off.z, off.z, off.y * off.y)));
            if (Busy(b, u"m_CommandAttack"))
                return;
            if (distance < 100.0f)
            {
                Several all(b, false);
                if (!Field<bool>(m, b.mind.State(), u"m_InStrafeMode"))
                    all.Must(New(b, u"SHGameAI.SHAICommandCombatStart"));
                Several both(b, true);
                both.And(TurnAt(b, &enemy, 0.0f)).Must(Attack(b, &enemy, m.NameFrom(u"ActualWeapon"), 0));
                all.And(both.command).And(Wait(b, Between(m, 0.0f, 0.5f)));
                b.HoldAndGive(u"m_CommandAttack", all.command);
                return GiveUp(m, b.Place(u"m_CommandSecondary"));
            }
            Vector& last = b.Of<Vector>(u"m_LastEnemyPos");
            if (Busy(b, u"m_CommandSecondary") && !(Square(last, here) > 10000.0f)) // from its own place
                return;
            ScriptObject& path = New(b, u"SHGameAI.AIPath");
            Field<Vector>(m, path, u"m_Destination") = there;
            b.HoldAndGive(u"m_CommandSecondary", Follow(b, &path, kWalks)), last = there;
        }
        uint8_t BeginSearching(const Behaviour& b) { return b.Of<float>(u"m_ActualSearchRadius") = 200.0f, kGoesOn; } // 82CCF9A8
        void SearchForWeapon(const Behaviour& b)                                                                      // 82CCF9C8: wider and wider
        {
            ScriptMachine& m = b.m;
            ScriptObject& now = b.mind.State();
            if (Field<bool>(m, now, u"m_WeaponReady") || Busy(b, u"m_Command"))
                return;
            float& radius = b.Of<float>(u"m_ActualSearchRadius");
            ScriptObject*& request = b.Of<ScriptObject*>(u"m_PosRequest");
            const auto none = [&] { return !request || Status(m, *m.Use(request)) == kFailed; };
            if (radius < 20000.0f && none())
            {
                ScriptObject& weapon = New(b, u"SHGameAI.SHAIReqWeaponPosition"); // 82D03498
                Field<float>(m, weapon, u"m_MinRadiusExclude") = Field<float>(m, weapon, u"m_MaxPathLength") = 0.0f;
                Field<float>(m, weapon, u"m_MaxRadiusInclude") = radius, Field<Vector>(m, weapon, u"m_Center") = Here(b);
                radius *= 2.0f, AskAnew(b, u"m_PosRequest", weapon);
            }
            if (none())
            {
                ScriptObject& any = AnyPath(b, Here(b), 500.0f, 1500.0f, 0.0f);
                radius *= 2.0f, AskAnew(b, u"m_PosRequest", any);
            }
            ScriptObject& found = *m.Use(request);
            if (Status(m, found) != kDone)
                return;
            Several all(b, false);
            if (Is(m, found, u"SHGameAI.SHAIReqWeaponPosition"))
            {
                all.And(Follow(b, WayOf(b, found), kRuns));
                ScriptObject& weapon = AgentFor(m, b.state, Field<ScriptObject*>(m, found, u"m_ChosenTarget"), Field<uint8_t>(m, found, u"m_DesiredInteraction"), Field<ScriptObject*>(m, now, u"m_Me"));
                ScriptObject& take = New(b, u"SHGameAI.SHAICommandPickUp"); // 82CB0610
                Field<ScriptObject*>(m, take, u"m_Interaction") = &weapon;
                Field<bool>(m, take, u"m_KeepInHandRequired") = true, Field<int32_t>(m, take, u"m_AttachmentIndex") = 0;
                all.And(take);
            }
            else
                all.And(Follow(b, WayOf(b, found), kWalks));
            b.HoldAndGive(u"m_Command", all.command), request = nullptr;
        }
        uint8_t BeginFleeing(const Behaviour& b) // 82CD4DB8: attacks one of the zones to flee to
        {
            ScriptMachine& m = b.m;
            Status(m, b.self) = kGoesOn;
            ScriptObject& me = Me(b);
            std::vector<ScriptObject*> all = SpheresIn(m, me, u"m_PotencialSpheresOfInfluence", Persons::ClassObject(m, m.Program().Find(u"SHGameAI.SHAISphereOfInfluenceFleeZone"))), good;
            if (all.empty())
                return kGoesOn;
            const float nearest = b.Of<float>(u"m_MinimalDistanceOfNextZone"), furthest = b.Of<float>(u"m_MaximalDistanceOfNextZone");
            for (ScriptObject* one : all)
            {
                const Vector body = Body(b), there = PlaceOf(m, *one);
                const float x = there.x - body.x, y = there.y - body.y, z = there.z - body.z, squares = MulAdd(y, y, MulAdd(x, x, z * z));
                if (nearest * nearest < squares && furthest * furthest > squares)
                    good.push_back(one);
            }
            if (good.empty())
                good = all;
            ScriptObject& zone = *good[size_t(OneOf(m, int32_t(good.size())))];
            Several flees(b, false);
            if (double(HowStraight(m, me, PlaceOf(m, zone))) < Cos(0x1.921fb54442d18p-1))
                flees.And(TurnWithSteps(b, &zone));
            flees.Must(Attack(b, &zone, Preferred(m, Weapons(b), m.NameFrom(u"FlirtFarAttackRunAndKick"), true), 0));
            b.HoldAndGive(u"m_Command", flees.command);
            return kGoesOn;
        }
        void ChangeState(const Behaviour& b) // 82CD7200
        {
            ScriptMachine& m = b.m;
            enum : uint8_t { kStart, kAsItIs };
            const auto change = [&](const char16_t* place, const char16_t* mode, const char16_t* is, const char16_t* starts, const char16_t* stops) {
                const uint8_t to = b.Of<uint8_t>(mode);
                if (to == kAsItIs || (to == kStart && Field<bool>(m, b.mind.State(), is)) || (to == kAsItIs + 1 && !Field<bool>(m, b.mind.State(), is)))
                    return;
                HeldCommand held(m, b.Place(place).command, b.Place(place).status); // only this one gets to know how the command stands
                if (!IsUnderWay(LookAfter(m, held.Place())))
                    b.HoldAndGive(place, New(b, to == kStart ? starts : stops));
            };
            change(u"m_CommandCombat", u"m_ModeCombat", u"m_InCombat", u"SHGameAI.SHAICommandCombatStart", u"SHGameAI.SHAICommandCombatStop");
            change(u"m_CommandStrafe", u"m_ModeStrafe", u"m_InStrafeMode", u"SHGameAI.SHAICommandStrafeStart", u"SHGameAI.SHAICommandStrafeStop");
        }
        void TakeOutOfHiding(const Behaviour& b) // 82CD1798
        {
            ScriptMachine& m = b.m;
            if (Busy(b, u"m_MainCommand"))
                return;
            ScriptObject* const asked = Known(b, u"AI_MemTag_TakeHimOutOfHidespot", u"SHGameAI.SHAIGlobalRequest");
            if (!asked)
                return;
            ScriptObject& way = New(b, u"SHGameAI.SHAIReqInteraction"); // 82D03640
            ScriptObject* const whom = As(m, Field<ScriptObject*>(m, Needed(m, *asked, u"m_Requester"), u"m_WrappedObject"), u"SHGame.SHPawn");
            constexpr uint32_t kHides = 10; // of m_PawnStateData
            const ObjectVariable& data = VariableOf(m, *The(m, whom).type, u"m_PawnStateData");
            ScriptObject* const spot = As(m, reinterpret_cast<ScriptObject**>(whom->data + data.offset)[kHides], u"SHGame.EntityBase");
            Append(m, way, u"m_PotentialTargets", spot), Field<uint8_t>(m, way, u"m_DesiredInteraction") = 4;
            Several all(b, false);
            all.And(Go(b, way, kRuns));
            ScriptObject* const me = Field<ScriptObject*>(m, b.mind.State(), u"m_Me");
            ScriptObject* const agent = As(m, AgentOf(m, b.state, spot), u"SHGameAI.AIAgentActor");
            all.And(Interact(b, &AgentFor(m, b.state, As(m, Field<ScriptObject*>(m, The(m, agent), u"m_WrappedObject"), u"Engine.Actor"), 4, me)));
            b.HoldAndGive(u"m_MainCommand", all.command);
        }
        uint8_t BeginOnRoofs(const Behaviour& b) // 82CD0FE8
        {
            b.Of<ScriptObject*>(u"m_RequestPathFinding") = nullptr, b.Of<Vector>(u"m_LastEnemyPos") = Here(b);
            b.Of<float>(u"m_RestartTimeLeft") = Field<float>(b.m, b.mind.State(), u"m_Time") + b.Of<float>(u"m_RestartPathfindingDelayWhenIdling");
            return kGoesOn;
        }
        void GoOnRoofs(const Behaviour& b) // 82CD1068
        {
            ScriptMachine& m = b.m;
            const float now = Field<float>(m, b.mind.State(), u"m_Time"), delay = b.Of<float>(u"m_RestartPathfindingDelayWhenIdling");
            float& again = b.Of<float>(u"m_RestartTimeLeft");
            ScriptObject*& request = b.Of<ScriptObject*>(u"m_RequestPathFinding");
            if (ScriptObject* const enemy = EnemyOf(b))
            {
                Vector& last = b.Of<Vector>(u"m_LastEnemyPos");
                const Vector there = PlaceOf(m, *enemy);
                const float x = last.x - there.x, y = last.y - there.y, may_move = b.Of<float>(u"m_PositionTolerance");
                if (MulAdd(y, y, x * x) > may_move * may_move || (!Busy(b, u"m_Command") && again < now))
                    again = delay + now, last = there, AskAnew(b, u"m_RequestPathFinding", PathTo(b, there, 0.0f, 0.0f, u"SHGameAI.AIReqSpecificPositionAbove")); // 82CB1D70
            }
            if (request && Status(m, *m.Use(request)) == kDone)
                b.HoldAndGive(u"m_Command", Follow(b, WayOf(b, *m.Use(request)), kRuns)), request = nullptr;
            if (Busy(b, u"m_Command"))
                again = delay + now;
        }
        uint8_t BeginSpawningBats(const Behaviour& b) // 82D00660
        {
            Status(b.m, b.self) = kGoesOn;
            ScriptObject* const enemy = EnemyOf(b);
            if (!enemy)
                return kGoesOn;
            ScriptObject& bats = *b.m.MakeObject(b.m.Program().Find(u"SHGame.PawnActionSpawnBats"), b.state.transient, {}, b.m.Use(b.Of<ScriptObject*>(u"m_Settings")));
            Field<ScriptObject*>(b.m, bats, u"m_Target") = As(b.m, Field<ScriptObject*>(b.m, *enemy, u"m_WrappedObject"), u"Engine.Actor");
            b.HoldAndGive(u"m_Command", Act(b, bats));
            return kGoesOn;
        }
    }

    const KindsOfThese& Enemies()
    {
        static const KindsOfThese kAll = {
            { u"SHAIBehaviourPatrol", { BeginPatrol, PatrolOn } },
            { u"SHAIBehaviourPatrolAction", { BeginUsingPatrolPoint, UsePatrolPoint } },
            { u"SHAIBehaviourUseAP", { BeginUsing, AwaitCommand } },
            { u"SHAIBehaviourLeaveAP", { nullptr, LeavePlace } },
            { u"SHAIBehaviourSelectLeavePoint", { [](const Behaviour& b) -> uint8_t { return b.Of<ScriptObject*>(u"m_LastMemoryData") = nullptr, kGoesOn; }, SelectLeavePoint } }, // 82CD7B80
            { u"SHAIBehaviourMoveToSpecificNP", { BeginGoingToPoint, GoToPoint } },
            { u"SHAIBehaviourFollow", { BeginFollowing, FollowOn } },
            { u"SHAIBehaviourFollowActor", { BeginFollowing, FollowOn } },
            { u"SHAIBehaviourFollowEnemy", { BeginFollowing, FollowOn } },
            { u"SHAIBehaviourFollowLeader", { BeginFollowing, FollowOn } },
            { u"SHAIBehaviourFollowSphereOfInfluence", { BeginFollowing, FollowOn } },
            { u"SHAIBehaviourNapierMoveTo", { BeginRunningPast, RunPast } },
            { u"SHAIBehaviourStepAsideFriend", { BeginSteppingAside, StepAside } },
            { u"SHAIBahaviourIdle", { nullptr, Idle } },
            { u"SHAIBehaviourGeneralNonCombatWait", { nullptr, WaitOn } },
            { u"SHAIBehaviourGeneralNonCombatWaitAndTurn", { nullptr, WaitAndTurn } },
            { u"SHAIBehaviourGeneralNonCombatEnemyMet", { BeginMeeting, Meet } },
            { u"SHAIBehaviourScreamerNonCombatEnemyMet", { BeginMeeting, Meet } },
            { u"SHAIBehaviourGeneralNonCombatScared", { nullptr, BeScared } },
            { u"SHAIBehaviourScreamerNonCombatScared", { nullptr, BeScared } },
            { u"SHAIBehaviourGeneralNonCombatEnemyClose", { nullptr, StrikeNearEnemy } },
            { u"SHAIBehaviourGeneralNonCombatReposition", { BeginChangingPlace, ChangePlace } },
            { u"SHAIBehaviourApplyForGroup", { nullptr, ApplyForGroup } },
            { u"SHAIBehaviourApplyForGroupPosition", { nullptr, ApplyForPlace } },
            { u"SHAIBehaviourGeneralCircleAroundEnemy", { BeginCircling, Circle } },
            { u"SHAIBehaviourExecuteAttackCommand", { BeginAttacking, AwaitCommand } },
            { u"SHAIBehaviourGeneralCombatFar", { BeginFarAttack, AwaitCommand } }, // 82CD3A78
            { u"SHAIBehaviourFlirtCombatFar", { BeginFarAttack, AwaitCommand } },
            { u"SHAIBehaviourGeneralCombatMedium", { BeginMediumAttack, AwaitCommand } },
            { u"SHAIBehaviourGeneralCombatClose", { BeginCloseCombat, FightClose } },
            { u"SHAIBehaviourGeneralDefend", { BeginDefending, AwaitCommand } },
            { u"SHAIBehaviourGeneralCombatCloseContest", { nullptr, AwaitCommand } },
            { u"SHAIBehaviourGeneralCombatCloseContestStart", { BeginContest, nullptr } },
            { u"SHAIBehaviourGeneralCombatCloseContestStop", { BeginEndOfContest, AwaitCommand } },
            { u"SHAIBehaviourScreamer_Idle", { nullptr, nullptr } }, // 82A0BD40
            { u"SHAIBehaviourScreamerCombatClose", { BeginClawing, ClawOn } },
            { u"SHAIBehaviourScreamerCombatMedium", { BeginLeaping, AwaitCommand } }, // 82CCD060
            { u"SHAIBehaviourScreamerCombatFar", { BeginScreaming, AwaitCommand } },  // 82CCCD98
            { u"SHAIBehaviourScreamerNonCombatEnemyClose", { nullptr, [](const Behaviour& b) { StrikeWith(b, u"ScreamerClaws"); } } }, // 82CCD3B8
            { u"SHAIBehaviourScreamerNonCombatReposition", { BeginChangingPlace, ChangeScreamersPlace } },
            { u"SHAIBehaviourScreamerNonCombatWait", { nullptr, WaitAndLook } },
            { u"SHAIBehaviourScreamerDefend", { nullptr, JumpOutOfTheWay } },
            { u"SHAIBehaviourScreamerJumpAndBite", { BeginJumpingAt, JumpAt } },
            { u"SHAIBehaviourAvoidEnemy", { nullptr, Avoid } },
            { u"SHAIBehaviourBlind", { nullptr, GoBlindly } },
            { u"SHAIBehaviourFightMelee", { nullptr, FightWithWeapon } },
            { u"SHAIBehaviourFindWeapon", { BeginSearching, SearchForWeapon } },
            { u"SHAIBehaviourFlirtCombatFlee", { BeginFleeing, AwaitCommand } },
            { u"SHAIBehaviourSetState", { nullptr, ChangeState } },
            { u"SHAIBehaviourTakeOut", { nullptr, TakeOutOfHiding } },
            { u"SHAIBehaviourRoofMovement", { BeginOnRoofs, GoOnRoofs } },
            { u"SHAIBehaviourSpawnBats", { BeginSpawningBats, AwaitCommand } },
            { u"SHAIBehaviourSelectPriorityEnemy", { nullptr, nullptr } }, // 82A776D8, 82A0BD40: nothing of its own
        };
        return kAll;
    }
}
