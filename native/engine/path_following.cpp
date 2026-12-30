#include "path_following.h"
#include "../core/scalar_math.h"
#include "character_parts.h"
#include "conditions.h"
#include "hand_attacks.h"
#include "mind_parts.h"
#include "player_turn.h"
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
        void MustPoint(ScriptMachine& m, ScriptObject& behaviour)
        {
            if (!IsJust(m, behaviour, u"SHGameAI.SHAISteeringBehaviourPathFollowingPoint"))
                throw NotWritten("another way to steer a character");
        }

        // Function 320, 82CFF878: a new path
        void BeginSteering(const Walker& who, ScriptObject& behaviour)
        {
            ScriptMachine& m = who.m;
            MustPoint(m, behaviour);
            Status(m, behaviour) = 2; // it goes on
            const float distance = Field<float>(m, behaviour, u"m_MaximalPointOnPathDistance");
            Way way(m, PathOf(m, behaviour));
            who.Shorten(way, way.Move(distance), distance, behaviour);
        }

        // Function 328, 82CFFA18: towards the point that moves on ahead of the body
        void Steer(const Walker& who, ScriptObject& behaviour)
        {
            ScriptMachine& m = who.m;
            MustPoint(m, behaviour);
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

        // The rest of 82CFDB20: points that are as good as passed when somebody begins to follow a path
        void SkipPoints(const Walker& who, ScriptObject& service, Way& way)
        {
            enum : uint8_t { kNever, kAlways, kIfFree, kIfReachable };
            ScriptMachine& m = who.m;
            const uint8_t how = Field<uint8_t>(m, service, u"m_DynamicPathReduction");
            if (how == kNever || way.Left() <= 1)
                return;
            if (Field<ScriptArray>(m, service, u"m_DynamicReductionRules").count > 0 || how == kIfReachable) // 82C9E4D0, 825435B0
                throw NotWritten("whether a character can walk straight to a later point of a path");
            const Vector here = who.Here();
            const float widest = float(double(Field<float>(m, service, u"m_InitialPathReduction")) * 0.017453292519943295);
            while (way.Left() > 1)
            {
                if (how == kIfFree && WorldLine(m, who.state, nullptr, here, way.Next(1), who.size, 8838).actor)
                    return;
                const Vector next = Between(here, way.Next()), later = Between(here, way.Next(1));
                const Vector a = UnitVector(next, SquareZXY(next)), b = UnitVector(later, SquareZXY(later));
                if (how > kIfReachable || !(MulAdd(b.y, a.y, MulAdd(b.x, a.x, b.z * a.z)) < widest)) // an angle is compared with a cosine here
                    return;
                way.Pass();
            }
        }

        // 82CFDB20: which path it is, and whether that can be followed
        ScriptObject* TakePath(const Walker& who, ScriptObject& service)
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
                Way way(m, *path);
                SkipPoints(who, service, way);
                const ScriptArray& behaviours = Field<ScriptArray>(m, service, u"m_SteeringBehaviours");
                for (int32_t i = 0; i < behaviours.count; i++)
                {
                    ScriptObject& one = The(m, At(behaviours, i));
                    Field<ScriptObject*>(m, one, u"m_PathRequest") = nullptr;
                    Finish(m, who.state, one);
                    Field<ScriptObject*>(m, one, u"m_PathRequest") = request;
                    ReplaceSettings(m, one);
                    BeginSteering(who, one);
                }
                const Vector left = Between(way.NextOrEnd(), who.Here());
                Field<float>(m, service, u"m_LastMinimalDistance2ToNextNP") = (way.Left() > 0 ? SquareZXY(left) : SquareYZX(left)) + 1.0f;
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
                    late ? MustPoint(m, one) : Steer(who, one); // function 332 of that one is empty, 82A0BD40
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

    void FollowPath(ScriptMachine& m, EngineState& state, ScriptObject& service)
    {
        const Walker who(m, state, service);
        ScriptObject& memory = who.mind.Memory();
        ScriptObject* const request = Field<ScriptObject*>(m, service, u"m_ActualPathRequest") = TakePath(who, service);
        ScriptObject* const path = request ? m.Use(Field<ScriptObject*>(m, *request, u"m_Path")) : nullptr;
        Field<Vector>(m, memory, u"m_FuturePosition") = path ? Way(m, *path).End() : who.Here();
        if (path && Field<bool>(m, who.body, u"m_DebugDrawDirs"))
            throw NotWritten("showing the way that somebody follows");
        int32_t& failures = Field<int32_t>(m, service, u"m_FailedTries");
        if (request && Status(m, *request) == kGoes && !Field<bool>(m, *request, u"m_Suspended"))
        {
            if (ScriptObject* const moves = As(m, Wanted(m, who.resources, u"m_AnimBody"), u"OurGameAI.AIRequestAnim"); moves && Status(m, *moves) == kGoes)
            {
                Status(m, *request) = kFailedToArrive;
                return;
            }
            const Way way(m, *path);
            const int32_t before = way.Left();
            if (HasArrived(who, service, *path))
                Status(m, *request) = kArrived;
            else
                Go(who, service, *request);
            constexpr uint32_t kHeldUp = 30;
            const float away = SquareYZX(Between(way.NextOrEnd(), who.Here()));
            float& least = Field<float>(m, service, u"m_LastMinimalDistance2ToNextNP");
            if (away < least || HasPawnState(m, who.body, kHeldUp) || before != way.Left())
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
