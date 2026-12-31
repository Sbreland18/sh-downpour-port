#include "path_following.h"
#include "../core/scalar_math.h"
#include "character_parts.h"
#include "conditions.h"
#include "hand_attacks.h"
#include "mind_parts.h"
#include "minds.h"
#include "player_turn.h"
#include "walkable.h"
#include "world_checks.h"

#include <cmath>

namespace Native
{
    using namespace Steps;
    using namespace Minds;

    namespace
    {
        enum Going : uint8_t { kNew, kGoes, kArrived, kFailedToArrive }; // m_Status of a request for the body (OurGameAI.AIRequest)
        enum Pace : uint8_t { kWalk, kRun };                             // m_Speed of a request to follow a path

        Vector Between(const Vector& from, const Vector& to) { return { to.x - from.x, to.y - from.y, to.z - from.z }; }
        // The original adds up the squares in different orders, which the last digit shows.
        float SquareYZX(const Vector& v) { return MulAdd(v.x, v.x, MulAdd(v.z, v.z, v.y * v.y)); }
        float SquareZXY(const Vector& v) { return MulAdd(v.y, v.y, MulAdd(v.x, v.x, v.z * v.z)); }
        float SquareXYZ(const Vector& v) { return MulAdd(v.z, v.z, MulAdd(v.y, v.y, v.x * v.x)); }
        float SquareZYX(const Vector& v) { return MulAdd(v.x, v.x, MulAdd(v.y, v.y, v.z * v.z)); }

        // A way (SHGameAI.AIPath) with somebody on it: the points behind them, those ahead, and how far they are between the last of the first and
        // the first of the others.
        class Way
        {
        public:
            Way(ScriptMachine& machine, ScriptObject& path)
                : m(machine), m_path(path), m_ahead(Field<ScriptArray>(m, path, u"m_Points")), m_behind(Field<ScriptArray>(m, path, u"m_VisitedPoints")), m_part(Field<float>(m, path, u"m_GuideRelativePosition")) {}

            int32_t Left() const { return m_ahead.count; }
            const Vector& End() const { return Field<Vector>(m, m_path, u"m_Destination"); }
            Vector Next(int32_t i = 0) const { return PlaceOf(m, The(m, At(m_ahead, i))); }
            Vector Last() const { return PlaceOf(m, The(m, At(m_behind, m_behind.count - 1))); }
            Vector NextOrEnd() const { return Left() > 0 ? Next() : End(); }

            bool IsThere() const // 82CDFA88
            {
                for (const ScriptArray* all : { &m_ahead, &m_behind })
                    for (int32_t i = 0; i < all->count; i++)
                        if (!Native::IsThere(m, The(m, At(*all, i))))
                            return false;
                return true;
            }

            Vector Guide() const // 82CDFD60
            {
                if (m_ahead.count == 0)
                    return End();
                return m_behind.count == 0 ? Next() : Mix(Last(), Next());
            }

            void Pass() // the next point is behind now
            {
                Append(m, m_path, u"m_VisitedPoints", At(m_ahead, 0));
                RemoveFromArray(ElementOf(m, m_path, u"m_Points"), m_ahead, 0, 1);
            }

            // 82CDFE78: the point on the way moves on, or back if `distance` is less than 0
            Vector Move(float distance)
            {
                if (m_ahead.count == 0 && m_behind.count == 0)
                    return End();
                while (distance > 0)
                {
                    if (m_ahead.count == 0)
                        return Last();
                    if (m_behind.count > 0)
                    {
                        const Vector a = Last(), b = Next();
                        const float length = std::sqrt(SquareYZX(Between(b, a))), rest = (1.0f - m_part) * length;
                        if (rest > distance)
                        {
                            m_part = 1.0f - (rest - distance) / length;
                            return Mix(a, b);
                        }
                        distance -= rest;
                    }
                    Pass(), m_part = 0;
                }
                while (distance < 0)
                {
                    if (m_behind.count == 0)
                        return Next();
                    if (m_ahead.count > 0)
                    {
                        const Vector a = Last(), b = Next();
                        const float length = std::sqrt(SquareZXY(Between(b, a))), gone = m_part * length;
                        if (gone > -distance)
                        {
                            m_part = (gone + distance) / length;
                            return Mix(a, b);
                        }
                        distance = gone + distance;
                    }
                    ScriptObject* const last = At(m_behind, m_behind.count - 1);
                    InsertInArray(ElementOf(m, m_path, u"m_Points"), m_ahead, 0, 1); // 82477850
                    *reinterpret_cast<ScriptObject**>(m_ahead.data) = last;
                    RemoveFromArray(ElementOf(m, m_path, u"m_VisitedPoints"), m_behind, m_behind.count - 1, 1);
                    m_part = 1.0f;
                }
                return End(); // also if it was not to move at all
            }

        private:
            Vector Mix(const Vector& a, const Vector& b) const
            {
                const Vector way = Between(a, b);
                return { way.x * m_part + a.x, way.y * m_part + a.y, way.z * m_part + a.z };
            }

            ScriptMachine& m;
            ScriptObject& m_path;
            ScriptArray &m_ahead, &m_behind;
            float& m_part;
        };

        // Somebody who follows a path
        struct Walker
        {
            ScriptMachine& m;
            EngineState& state;
            const Mind mind;
            ScriptObject &body, &resources;
            const Vector size; // for what is in the way

            Walker(ScriptMachine& machine, EngineState& s, ScriptObject& part)
                : m(machine), state(s), mind{ m, part }, body(Needed(m, mind.Bridge(), u"m_Pawn")), resources(mind.Resources()), size(Field<Vector>(m, mind.Navigation(), u"m_ExtentForPathFinding")) {}

            const Vector& Here() const { return Field<Vector>(m, Needed(m, resources, u"m_PosBody"), u"m_Act"); }
            bool IsFree(const Vector& to) const
            {
                constexpr uint32_t kWhat = kTraceMovers | kTraceLevel | kTraceVolumes | kTraceOthers | kTraceBlocking | kTraceLevelGeometry | 0x400 | kTraceTerrain;
                static_assert(kWhat == 9438);
                return !WorldLine(m, state, &body, Field<Vector>(m, body, u"Location"), to, size, kWhat).actor;
            }
            // The point goes back by half and half until nothing is between it and the body
            Vector Shorten(Way& way, Vector point, float distance, ScriptObject& behaviour) const
            {
                while (distance > 0 && Field<bool>(m, behaviour, u"m_CollisionCheckForSmoothingRequired") && !IsFree(point))
                {
                    distance = LessMul(distance, 0.5f, distance);
                    point = way.Move(-distance);
                    if (distance < 2.0f)
                        return way.Move(-distance);
                }
                return point;
            }
        };

        ScriptObject& PathOf(ScriptMachine& m, ScriptObject& behaviour) { return Needed(m, Needed(m, behaviour, u"m_PathRequest"), u"m_Path"); }

        // The velocity as it was found, kept to a speed
        Vector AtSpeed(const Vector& way, float square, float speed)
        {
            const Vector unit = UnitVector(way, square);
            return { unit.x * speed, unit.y * speed, unit.z * speed };
        }

        // 82CFED08, 82CFF070: away from the enemies that are near, or from everybody else
        void KeepAway(const Walker& who, ScriptObject& behaviour, bool enemies)
        {
            ScriptMachine& m = who.m;
            Vector& velocity = Field<Vector>(m, behaviour, u"m_Velocity");
            if (!(double(std::sqrt(SquareZYX(velocity))) > 0.0001))
                return;
            const bool attacks = Field<bool>(m, who.mind.State(), u"m_Attacker");
            if (enemies && attacks)
                return;
            const float fastest = SpeedOf(m, who.resources), most = Field<float>(m, behaviour, u"m_MaximalDistance");
            const float strength = SpeedOf(m, who.resources) * Field<float>(m, behaviour, attacks ? u"m_AvoidingCoeficientAttacker" : u"m_AvoidingCoeficient");
            ScriptObject& memory = who.mind.Memory();
            const ScriptArray &all = Field<ScriptArray>(m, memory, u"m_AllAgents"), &foes = Field<ScriptArray>(m, memory, u"m_MyEnemies");
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject& one = The(m, At(all, i));
                bool foe = false;
                for (int32_t k = 0; k < foes.count && !foe; k++) // 82D075D0
                    foe = AreSame(m, one, At(foes, k));
                if (foe != enemies)
                    continue;
                const Vector there = PlaceOf(m, one), &here = who.Here();
                const float x = here.x - there.x, y = here.y - there.y, square = MulAdd(y, y, x * x);
                if (!(square < most * most) || !(MulAdd(velocity.z, 0.0f, MulAdd(velocity.y, y, x * velocity.x)) < 0.0f)) // far away, or it goes away already
                    continue;
                const float distance = std::sqrt(square), by = 1.0f / distance, force = (most - distance) / most * strength;
                velocity = { x * force * by + velocity.x, velocity.y + y * force * by, velocity.z + force * 0.0f * by };
            }
            if (SquareZYX(velocity) > fastest * fastest)
                velocity = AtSpeed(velocity, SquareYZX(velocity), fastest);
        }

        // Function 320, 82CFF878: a new path
        void BeginSteering(const Walker& who, ScriptObject& behaviour)
        {
            ScriptMachine& m = who.m;
            Status(m, behaviour) = 2; // it goes on
            if (!IsJust(m, behaviour, u"SHGameAI.SHAISteeringBehaviourPathFollowingPoint")) // 82A776D8
                return;
            const float distance = Field<float>(m, behaviour, u"m_MaximalPointOnPathDistance");
            Way way(m, PathOf(m, behaviour));
            who.Shorten(way, way.Move(distance), distance, behaviour);
        }

        // 82CFF3E0: towards the next point, or a little past it if that is near
        void SteerToNext(const Walker& who, ScriptObject& behaviour)
        {
            ScriptMachine& m = who.m;
            ScriptObject* const path = m.Use(Field<ScriptObject*>(m, Needed(m, behaviour, u"m_PathRequest"), u"m_Path"));
            if (!path || Field<ScriptArray>(m, *path, u"m_Points").count <= 0)
                return;
            const Way way(m, *path);
            const Vector here = who.Here();
            Vector to = Between(here, way.Next());
            const float distance = std::sqrt(MulAdd(to.y, to.y, MulAdd(to.x, to.x, to.z * to.z))), reach = Field<float>(m, behaviour, u"m_SmoothDistance");
            if (Field<bool>(m, behaviour, u"m_SmoothPathRequired") && way.Left() > 1 && distance < reach)
            {
                const Vector next = way.Next(), on = Between(next, way.Next(1));
                const float square = SquareZXY(on), length = std::sqrt(square), rest = reach - distance;
                const Vector past = AtSpeed(on, square, rest - length >= 0.0f ? length : rest);
                to = Between(here, { past.x + next.x, next.y + past.y, next.z + past.z });
                if (const Vector& at = Field<Vector>(m, who.body, u"Location"); Field<bool>(m, behaviour, u"m_CollisionCheckForSmoothingRequired") && !who.IsFree({ to.x + at.x, at.y + to.y, at.z + to.z }))
                {
                    const Vector& moves = Field<Vector>(m, who.body, u"Velocity");
                    to = std::sqrt(MulAdd(moves.z, moves.z, MulAdd(moves.x, moves.x, moves.y * moves.y))) > 0.0f ? moves : Between(here, next);
                }
            }
            if (Field<bool>(m, behaviour, u"m_ResetZAxisRequired"))
                to.z = 0;
            to.Normalize(1.0e-8f);
            const float speed = SpeedOf(m, who.resources);
            Field<Vector>(m, behaviour, u"m_Velocity") = { to.x * speed, to.y * speed, to.z * speed };
        }

        // Function 328
        void Steer(const Walker& who, ScriptObject& behaviour)
        {
            ScriptMachine& m = who.m;
            for (const bool enemies : { true, false })
                if (IsJust(m, behaviour, enemies ? u"SHGameAI.SHAISteeringBehaviourEnemyAvoidance" : u"SHGameAI.SHAISteeringBehaviourFriendAvoidance"))
                    return KeepAway(who, behaviour, enemies);
            if (IsJust(m, behaviour, u"SHGameAI.SHAISteeringBehaviourPathFollowing"))
                return SteerToNext(who, behaviour);
            if (IsJust(m, behaviour, u"SHGameAI.SHAISteeringBehaviour")) // 82A0BD40
                return;

            // SHAISteeringBehaviourPathFollowingPoint, 82CFFA18: towards the point that moves on ahead of the body
            ScriptObject& request = Needed(m, behaviour, u"m_PathRequest");
            if (!Field<ScriptObject*>(m, request, u"m_Path"))
                return;
            Way way(m, PathOf(m, behaviour));
            Vector point = way.Guide();
            const Vector here = who.Here();
            const float away = std::sqrt(SquareXYZ(Between(here, point)));
            Vector& velocity = Field<Vector>(m, behaviour, u"m_Velocity");
            if (Field<bool>(m, behaviour, u"m_CollisionCheckForSmoothingRequired") && !who.IsFree(point))
            {
                velocity = {};
                return;
            }
            float speed = SpeedOf(m, who.resources);
            if (Field<uint8_t>(m, request, u"m_Speed") == kWalk)
                speed = Field<float>(m, behaviour, u"m_WalkMaximalSpeedModifier") * speed;
            const float step = Field<float>(m, who.mind.Bridge(), u"m_DeltaTime") * Field<float>(m, behaviour, u"m_PointSpeedModifier") * speed;
            if (!(step + away >= Field<float>(m, behaviour, u"m_MaximalPointOnPathDistance")))
                point = who.Shorten(way, way.Move(step), step, behaviour);
            Vector to = Between(here, point);
            if (Field<bool>(m, behaviour, u"m_ResetZAxisRequired"))
                to.z = 0;
            to.Normalize(1.0e-8f);
            velocity = { to.x * speed, to.y * speed, to.z * speed };
        }

        bool AnyFits(const Walker& who, ScriptObject& service, ScriptObject& path) // by the rules that say when a path may become shorter
        {
            const ScriptArray& rules = Field<ScriptArray>(who.m, service, u"m_DynamicReductionRules");
            for (int32_t i = 0; i < rules.count; i++)
                if (PathFits(who.m, who.state, The(who.m, At(rules, i)), path))
                    return true;
            return rules.count <= 0;
        }
        enum Shorter : uint8_t { kNever, kAlways, kIfFree, kIfReachable }; // m_DynamicPathReduction
        bool ComesTo(const Walker& who, uint8_t how, const Vector& from, const Vector& to) // whether the body can go straight there
        {
            if (how == kIfReachable) // 825435B0: whoever the controller plays
            {
                ScriptObject* const controller = As(who.m, Field<ScriptObject*>(who.m, who.mind.Bridge(), u"m_Controller"), u"Engine.Controller");
                ScriptObject* const pawn = controller ? who.m.Use(Field<ScriptObject*>(who.m, *controller, u"Pawn")) : nullptr;
                return pawn && CanWalkTo(who.m, who.state, *pawn, to) != 0;
            }
            return how == kAlways || (how == kIfFree && !WorldLine(who.m, who.state, nullptr, from, to, who.size, 8838).actor);
        }

        // The rest of 82CFDB20 and 82CFC740: points that are as good as passed when somebody begins to follow a path
        void SkipPoints(const Walker& who, ScriptObject& service, ScriptObject& path, uint8_t how)
        {
            ScriptMachine& m = who.m;
            Way way(m, path);
            if (how == kNever)
                return;
            const Vector here = who.Here();
            const float widest = float(double(Field<float>(m, service, u"m_InitialPathReduction")) * 0.017453292519943295);
            while (way.Left() > 1)
            {
                if (!AnyFits(who, service, path) || !ComesTo(who, how, here, way.Next(1)))
                    return;
                const Vector next = Between(here, way.Next()), later = Between(here, way.Next(1));
                const Vector a = UnitVector(next, SquareZXY(next)), b = UnitVector(later, SquareZXY(later));
                if (!(MulAdd(b.y, a.y, MulAdd(b.x, a.x, b.z * a.z)) < widest)) // an angle is compared with a cosine here
                    return;
                way.Pass();
            }
        }
        float FarFromNext(const Walker& who, const Way& way) // how m_LastMinimalDistance2ToNextNP begins
        {
            const Vector left = Between(way.NextOrEnd(), who.Here());
            return (way.Left() > 0 ? SquareZXY(left) : SquareYZX(left)) + 1.0f;
        }

        // 82CFDB20, and 82CFC740 for the older service: which path it is, and whether that can be followed
        ScriptObject* TakePath(const Walker& who, ScriptObject& service, bool old)
        {
            ScriptMachine& m = who.m;
            ScriptObject* const request = As(m, Wanted(m, who.resources, u"m_Move"), u"SHGameAI.AIRequestFollowPath");
            if (!request)
                return nullptr;
            uint8_t& status = Status(m, *request);
            ScriptObject* const path = m.Use(Field<ScriptObject*>(m, *request, u"m_Path"));
            if (!path || !Way(m, *path).IsThere())
                status = kFailedToArrive;
            else if (status == kNew)
            {
                status = kGoes;
                Field<int32_t>(m, service, u"m_FailedTries") = 0;
                if (old)
                    Field<float>(m, service, u"m_LastMoveSpeed") = Field<float>(m, service, u"m_NextPathReductionTime") = 0.0f;
                SkipPoints(who, service, *path, !old ? Field<uint8_t>(m, service, u"m_DynamicPathReduction") : uint8_t(Field<bool>(m, service, u"m_DynamicPathReductionUseOnlyLineCheck") ? kIfFree : kIfReachable));
                const ScriptArray& behaviours = Field<ScriptArray>(m, service, u"m_SteeringBehaviours");
                for (int32_t i = 0; i < behaviours.count && !old; i++)
                {
                    ScriptObject& one = The(m, At(behaviours, i));
                    Field<ScriptObject*>(m, one, u"m_PathRequest") = nullptr;
                    Finish(m, who.state, one);
                    Field<ScriptObject*>(m, one, u"m_PathRequest") = request;
                    ReplaceSettings(m, one);
                    BeginSteering(who, one);
                }
                Field<float>(m, service, u"m_LastMinimalDistance2ToNextNP") = FarFromNext(who, Way(m, *path));
            }
            if (status != kGoes)
                return nullptr;
            if (ScriptObject* const moves = Wanted(m, who.resources, u"m_AnimBody"); moves && Status(m, *m.Use(moves)) == kGoes && !Field<bool>(m, *request, u"m_Suspended"))
            {
                status = kFailedToArrive; // the whole body does something else
                return nullptr;
            }
            return request;
        }

        // 82CFDA70: whether a place is so near as the body is large, or as the service says at least
        bool IsAt(const Walker& who, ScriptObject& service, const Vector& place, const Vector& here, float radius)
        {
            ScriptMachine& m = who.m;
            const float least = Field<float>(m, service, u"m_MinimalReachabilityTestRadius"), wide = radius >= least ? radius : least;
            const float low = Field<float>(m, service, u"m_MinimalReachabilityTestHeight"), tall = Field<float>(m, Needed(m, who.body, u"CylinderComponent"), u"CollisionHeight");
            const float x = place.x - here.x, y = place.y - here.y;
            return MulAdd(x, x, y * y) < wide * wide && std::fabs(place.z - here.z) < (tall < low ? low : tall);
        }

        // Whether it is there. The radius is meant to be a distance, but the original compares the square of one with it.
        bool HasArrived(const Walker& who, ScriptObject& service, ScriptObject& path)
        {
            ScriptMachine& m = who.m;
            const Way way(m, path);
            const Vector &end = way.End(), &here = who.Here();
            if (!(std::sqrt(SquareYZX(Between(end, way.Guide()))) < double(Field<float>(m, service, u"m_EndpointCollisionTolerance")) + 1.0e-8))
                return false;
            const float x = end.x - here.x, y = end.y - here.y;
            return !(MulAdd(y, y, x * x) > Field<float>(m, path, u"m_StopInRadius") + who.size.x);
        }

        // The first part of 82CFCD88: the older service lets points go that the body is at, or need not go to
        void LetPointsGo(const Walker& who, ScriptObject& service, ScriptObject& path)
        {
            ScriptMachine& m = who.m;
            Way way(m, path);
            const Vector here = who.Here();
            const auto number = [&](const char16_t* name) -> float& { return Field<float>(m, service, name); };
            for (bool gone = true; gone;)
            {
                gone = false;
                if (Field<bool>(m, service, u"m_DynamicPathReduction") && Field<bool>(m, path, u"m_DynamicReductionEnabled") && way.Left() > 1)
                    if (const float now = Field<float>(m, who.mind.State(), u"m_Time"); number(u"m_NextPathReductionTime") < now)
                    {
                        number(u"m_NextPathReductionTime") = number(u"m_DynamicPathReductionDelay") + now;
                        if (AnyFits(who, service, path) && ComesTo(who, Field<bool>(m, service, u"m_DynamicPathReductionUseOnlyLineCheck") ? kIfFree : kIfReachable, Field<Vector>(m, who.body, u"Location"), way.Next(1)))
                            way.Pass(), gone = true;
                    }
                if (way.Left() > 0)
                {
                    ScriptObject& body = Needed(m, who.body, u"CylinderComponent");
                    if (IsAt(who, service, way.Next(), here, Field<float>(m, body, u"CollisionRadius")))
                        way.Pass(), gone = true;
                }
                if (gone)
                    number(u"m_LastMinimalDistance2ToNextNP") = SquareZXY(Between(way.NextOrEnd(), who.Here())) + 1.0f;
            }
        }

        // The rest of 82CFE178: which way the body goes now
        void Go(const Walker& who, ScriptObject& service, ScriptObject& request)
        {
            ScriptMachine& m = who.m;
            const uint8_t pace = Field<uint8_t>(m, request, u"m_Speed");
            Field<bool>(m, who.body, u"bIsWalking") = pace == kWalk;
            Field<bool>(m, who.body, u"bJumpCapable") = pace == kRun;
            Field<float>(m, who.body, u"DesiredSpeed") = Field<float>(m, who.body, u"MaxDesiredSpeed");
            Vector velocity;
            const ScriptArray& behaviours = Field<ScriptArray>(m, service, u"m_SteeringBehaviours");
            for (const bool late : { false, true })
                for (int32_t i = 0; i < behaviours.count; i++)
                {
                    ScriptObject& one = The(m, At(behaviours, i));
                    Field<Vector>(m, one, u"m_Velocity") = velocity, Field<ScriptObject*>(m, one, u"m_PathRequest") = &request;
                    if (!late) // function 332 of all of them is empty, 82A0BD40
                        Steer(who, one);
                    velocity = Field<Vector>(m, one, u"m_Velocity");
                }
            ScriptObject& wanted = Needed(m, who.resources, u"m_Velocity");
            ScriptObject*& owner = Field<ScriptObject*>(m, wanted, u"m_KeyOwner");
            if (owner && owner != &service)
                return;
            owner = &service;
            if (pace == kWalk)
            {
                const float square = SquareZYX(velocity), most = SpeedOf(m, who.resources) * 0.5f;
                if (std::sqrt(square) > most)
                {
                    const Vector unit = UnitVector(velocity, square);
                    velocity = { unit.x * most, unit.y * most, unit.z * most };
                }
            }
            Field<Vector>(m, wanted, u"m_Req") = velocity;
        }
    }

    bool PathFits(ScriptMachine& m, EngineState& state, ScriptObject& rule, ScriptObject& path)
    {
        const ScriptArray& points = Field<ScriptArray>(m, path, u"m_Points");
        const auto is = [&](ScriptObject* kind, int32_t point) {
            return IsComplete(m, The(m, kind)) && IsOfKind(m, state, *kind, As(m, Field<ScriptObject*>(m, The(m, At(points, point)), u"m_WrappedObject"), u"Engine.Actor"));
        };
        bool fits = true;
        if (Is(m, rule, u"SHGameAI.SHAIPathRuleFirstNPType")) // 82CFA010
            fits = points.count > 0 && is(Field<ScriptObject*>(m, rule, u"m_NPType"), 0);
        else if (Is(m, rule, u"SHGameAI.SHAIPathRuleNPTypes")) // 82CFA0B0
        {
            const ScriptArray& kinds = Field<ScriptArray>(m, rule, u"m_NPTypes");
            fits = points.count >= kinds.count;
            for (int32_t i = 0; i < kinds.count && fits; i++)
                fits = is(At(kinds, i), i);
        }
        return fits != Field<bool>(m, rule, u"m_Negated");
    }

    void BeginToSteer(ScriptMachine& m, EngineState& state, ScriptObject& service)
    {
        Field<ScriptObject*>(m, service, u"m_ActualPathRequest") = nullptr, Status(m, service) = 2;
        Field<float>(m, service, u"m_NextPathReductionTime") = 0.0f;
        const ScriptArray& behaviours = Field<ScriptArray>(m, service, u"m_SteeringBehaviours");
        for (int32_t i = 0; i < behaviours.count; i++)
        {
            ScriptObject& one = The(m, At(behaviours, i));
            ReplaceSettings(m, one);
            BeginSteering(Walker(m, state, service), one);
        }
    }

    void FollowPath(ScriptMachine& m, EngineState& state, ScriptObject& service)
    {
        const bool old = IsJust(m, service, u"SHGameAI.SHAIServicePathFollowingSteering");
        const Walker who(m, state, service);
        ScriptObject& memory = who.mind.Memory();
        ScriptObject* const request = Field<ScriptObject*>(m, service, u"m_ActualPathRequest") = TakePath(who, service, old);
        ScriptObject* const path = request ? m.Use(Field<ScriptObject*>(m, *request, u"m_Path")) : nullptr;
        Field<Vector>(m, memory, u"m_FuturePosition") = path ? Way(m, *path).End() : who.Here();
        if (path && Field<bool>(m, who.body, u"m_DebugDrawDirs"))
            throw NotWritten("showing the way that somebody follows");
        int32_t& failures = Field<int32_t>(m, service, u"m_FailedTries");
        if (request && Status(m, *request) == kGoes && !Field<bool>(m, *request, u"m_Suspended"))
        {
            if (old)
                LetPointsGo(who, service, *path);
            if (ScriptObject* const moves = As(m, Wanted(m, who.resources, u"m_AnimBody"), u"OurGameAI.AIRequestAnim"); moves && Status(m, *moves) == kGoes)
            {
                Status(m, *request) = kFailedToArrive;
                return;
            }
            const Way way(m, *path);
            const int32_t before = way.Left();
            const auto is_there = [&] { // for the older one
                return way.Left() <= 0 || (Field<bool>(m, *path, u"m_DynamicReductionEnabled") && IsAt(who, service, way.End(), who.Here(), Field<float>(m, *path, u"m_StopInRadius") + Field<float>(m, Needed(m, who.body, u"CylinderComponent"), u"CollisionRadius")));
            };
            if (old ? is_there() : HasArrived(who, service, *path))
                Status(m, *request) = kArrived;
            else
                Go(who, service, *request);
            constexpr uint32_t kHeldUp = 30;
            const float away = SquareYZX(Between(way.NextOrEnd(), who.Here()));
            float& least = Field<float>(m, service, u"m_LastMinimalDistance2ToNextNP");
            if (away < least || HasPawnState(m, who.body, kHeldUp) || (!old && before != way.Left()))
                least = away, failures = 0;
            else
                failures++;
            if (failures > Field<int32_t>(m, service, u"m_MaxFailedMoveTries"))
                Status(m, *request) = kFailedToArrive;
        }
        else
        {
            failures = 0;
            if (!As(m, Field<ScriptObject*>(m, who.mind.Bridge(), u"m_Controller"), u"SHGame.SHPlayerController"))
                Field<Vector>(m, who.body, u"Velocity") = Field<Vector>(m, who.body, u"Acceleration") = {};
        }
        Field<Vector>(m, service, u"m_LastDirection") = Persons::Ahead(Field<Rotator>(m, who.body, u"Rotation"));
    }
}
