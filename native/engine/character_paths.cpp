// SHGame.AnimStateTrajectory: a person who goes along a path of points in the level, such as a beam or a ledge, forwards and backwards only.
// On some parts of it they have to keep their balance, or they fall.
#include "character_parts.h"

#include "aims.h"
#include "animation_nodes.h"
#include "animation_poses.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "animations.h"
#include "character_states.h"
#include "components.h"
#include "player_camera.h"
#include "scalar_math.h"
#include "sequences.h"
#include "teleport.h"
#include "weapon_animations.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>

namespace Native::Persons
{
    using namespace Steps;
    namespace
    {
        enum Phase : uint8_t // InternalState
        {
            kOver,
            kComes,  // to where the path begins
            kThere,
            kLeaves,
            kGoes,
            kWaits,
            kFalls,
            kDies,
        };
        constexpr double kTiny = 0x1.5798ee2308c3ap-27;
        constexpr float kFades = 0.3f;

        uint8_t& PhaseOf(ScriptMachine& m, ScriptObject& state) { return Field<uint8_t>(m, state, u"InternalState"); }
        float& Real(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Field<float>(m, o, name); }
        bool& Flag(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Field<bool>(m, o, name); }
        Vector& PointOf(ScriptMachine& m, ScriptObject& state) { return Field<Vector>(m, state, u"PointOnTrajectory"); }
        ScriptObject& StageOf(ScriptMachine& m, ScriptObject& state)
        {
            ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
            if (!stage)
                throw ScriptError("somebody follows a path without a stage for it");
            return *stage;
        }
        ScriptObject* Following(ScriptMachine& m, ScriptObject& state) { return As(m, ActionOf(m, StageOf(m, state)), u"SHGame.PawnActionTrajectoryEnter"); }
        ScriptObject* TreeOf(ScriptMachine& m, ScriptObject& state) { return Field<ScriptObject*>(m, state, u"TrajectoryTreeNode"); }
        Rotator Near(const Rotator& r) // 823438B8: each angle within half a turn of 0
        {
            const auto one = [](int32_t a) { return int32_t(int16_t(uint16_t(uint32_t(a)))); };
            return { one(r.pitch), one(r.yaw), one(r.roll) };
        }

        // ---- The path ----

        // The points of an action, which are actors in the level, and what lies between them.
        struct Path
        {
            Path(ScriptMachine& machine, ScriptObject& action) : m(machine), points(Field<ScriptArray>(machine, action, u"m_Path")) {}
            int32_t Parts() const { return points.count - 1; }
            ScriptObject& Point(int32_t i) const
            {
                ScriptObject* const one = i >= 0 && i < points.count ? At(points, i) : nullptr;
                if (!one)
                    throw ScriptError("a path without one of its points");
                return *one;
            }
            const Vector& Place(int32_t i) const { return Field<Vector>(m, Point(i), u"Location"); }
            const Rotator& Turn(int32_t i) const { return Field<Rotator>(m, Point(i), u"Rotation"); }

            Vector Closest(const Vector& at, int32_t part) const // 82BEDC38: the closest place on a part of it
            {
                if (part < 0 || part >= Parts())
                    return at;
                const Vector &a = Place(part), &b = Place(part + 1), way{ b.x - a.x, b.y - a.y, b.z - a.z };
                const float length = float(std::sqrt(double(MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)))));
                if (double(length) < kTiny)
                    return a;
                const float one = 1.0f / length;
                float to = MulAdd(at.x - a.x, way.x * one, MulAdd(at.z - a.z, way.z * one, (at.y - a.y) * (way.y * one))) * one;
                to = to < 0.0f ? 0.0f : to < 1.0f ? to : 1.0f;
                return { way.x * to + a.x, way.y * to + a.y, way.z * to + a.z };
            }
            int32_t Nearest(const Vector& at) const // 82BEDD90: the part that is closest to a place, or -1
            {
                float least = 3.4e38f;
                int32_t found = -1;
                for (int32_t i = 0; i < Parts(); i++)
                {
                    const Vector on = Closest(at, i);
                    const float x = on.x - at.x, y = on.y - at.y, z = on.z - at.z, squared = MulAdd(y, y, MulAdd(x, x, z * z));
                    if (squared < least)
                        least = squared, found = i;
                }
                return found;
            }
            Vector Along(int32_t part) const // which way a part goes, 1 long
            {
                if (part == -1)
                    return {};
                const Vector &a = Place(part), &b = Place(part + 1), way{ b.x - a.x, b.y - a.y, b.z - a.z };
                const float squared = MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y));
                if (squared == 1.0f)
                    return way;
                if (squared < 0x1.5798eep-27f)
                    return {};
                const float one = float(1.0 / std::sqrt(double(squared)));
                return { one * way.x, way.y * one, way.z * one };
            }
            // 82BEDE48: `step` further along it, or back if that is negative, but not beyond its ends
            Vector Advance(const Vector& from, float step) const
            {
                Vector at = from;
                if (Parts() < 1)
                    return at;
                int32_t part = Nearest(at);
                if (part == -1)
                    return at;
                while (double(step) > kTiny || double(step) < -1e-8)
                {
                    const bool ahead = step > 0.0f;
                    const Vector &a = Place(ahead ? part : part + 1), &b = Place(ahead ? part + 1 : part), way{ b.x - a.x, b.y - a.y, b.z - a.z };
                    const float length = float(std::sqrt(double(MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)))));
                    if (double(length) < kLittle)
                        break;
                    const float one = 1.0f / length, x = one * way.x, y = way.y * one, z = way.z * one;
                    const float before = MulAdd(at.x - a.x, x, MulAdd(at.z - a.z, z, (at.y - a.y) * y)), now = ahead ? before + step : before - step;
                    if (!(now > length))
                    {
                        at = { a.x + x * now, a.y + y * now, a.z + z * now };
                        break;
                    }
                    at = b;
                    if (part == (ahead ? Parts() - 1 : 0))
                        break;
                    step = ahead ? now - length : length - now;
                    part += ahead ? 1 : -1;
                }
                return at;
            }
            // 82BEE318: how a person is turned at a place there: between what its two points say, slowly at both ends
            Rotator TurnAt(ScriptObject& person, int32_t part, const Vector& at) const
            {
                if (part >= Parts())
                    return Field<Rotator>(m, person, u"Rotation");
                const Vector &a = Place(part), &b = Place(part + 1);
                const auto flat = [](float x, float y) { return float(std::sqrt(double(MulAdd(y, y, x * x)))); };
                const float length = flat(b.x - a.x, b.y - a.y);
                float to = flat(at.x - a.x, at.y - a.y) / (length - 0.0001f >= 0.0f ? length : 0.0001f);
                to = to < 0.0f ? 0.0f : to < 1.0f ? to : 1.0f;
                const float wave = float(Sin(double(float(double(to) * 0x1.921fb54442d18p+1 - 0x1.921fb54442d18p+0))));
                return BetweenTurns(Turn(part), Turn(part + 1), (wave + 1.0f) * 0.5f);
            }
            bool NeedsBalance(int32_t part) const
            {
                const auto needs = [&](int32_t i) { return Flag(m, Point(i), u"bBalancingSegmentPart"); };
                return part != -1 && needs(part) && needs(part + 1);
            }

            ScriptMachine& m;
            const ScriptArray& points;
        };

        // 82BEE140: where somebody is who stands on the path there: on the ground, if the level stops them.
        Vector StandAt(ScriptMachine& m, EngineState& engine, ScriptObject& person, const Vector& at)
        {
            ScriptObject* const shape = Field<ScriptObject*>(m, person, u"CylinderComponent");
            if (!shape)
                return at;
            const float height = Real(m, *shape, u"CollisionHeight");
            if (!Flag(m, person, u"bCollideWorld"))
                return { at.x, at.y, at.z + height };
            const Vector start{ at.x, at.y, at.z + 100.0f }, end{ at.x, at.y, at.z - 100.0f };
            const std::vector<LineHit> hits = WorldHits(m, engine, &person, start, end, { 5.0f, 5.0f, 0.0f }, 8351);
            const auto hit = std::ranges::find_if(hits, [&](const LineHit& one) { return !one.actor || Stops(m, person, *one.actor, one.component); }); // 82C217D0
            if (hit == hits.end())
                return { at.x, at.y, Field<Vector>(m, person, u"Location").z };
            return { (end.x - start.x) * hit->time + start.x, (end.y - start.y) * hit->time + start.y, (end.z - start.z) * hit->time + start.z + height };
        }

        void PutOn(ScriptMachine& m, EngineState& engine, const Path& path, ScriptObject& person, const Vector& point, int32_t part) // on the path, and turned as it says
        {
            const Vector place = StandAt(m, engine, person, point);
            PutAt(m, engine, person, place);
            TurnAtOnce(m, engine, person, part >= 0 ? path.TurnAt(person, part, place) : Field<Rotator>(m, person, u"Rotation"));
        }

        // The path may be on something that moves.
        void RememberPoint(ScriptMachine& m, ScriptObject& state) // 82BEC8A8: where the point is as the base sees it
        {
            ScriptObject* const mesh = Field<ScriptObject*>(m, StageOf(m, state), u"SkelComponent");
            ScriptObject* const owner = mesh ? Field<ScriptObject*>(m, *mesh, u"Owner") : nullptr;
            if (!owner)
                return;
            ScriptObject* const base = Field<ScriptObject*>(m, state, u"Base") = Field<ScriptObject*>(m, *owner, u"Base");
            if (!base)
                return;
            const Matrix to = ActorToWorld(m, *base).Inverse();
            const auto& a = to.m;
            const Vector p = PointOf(m, state);
            Field<Vector>(m, state, u"BasePointOnTrajectory") = { MulAdd(a[0][0], p.x, MulAdd(a[2][0], p.z, a[1][0] * p.y)) + a[3][0], MulAdd(a[1][1], p.y, MulAdd(a[0][1], p.x, a[2][1] * p.z)) + a[3][1],
                                                                  MulAdd(a[1][2], p.y, MulAdd(a[0][2], p.x, a[2][2] * p.z)) + a[3][2] };
        }
        void FollowBase(ScriptMachine& m, ScriptObject& state) // 82BEC7D0
        {
            ScriptObject* const base = Field<ScriptObject*>(m, state, u"Base");
            if (!base)
                return;
            const Matrix from = ActorToWorld(m, *base);
            const auto& a = from.m;
            const Vector p = Field<Vector>(m, state, u"BasePointOnTrajectory");
            const auto other = [&](int i) { return MulAdd(a[2][i], p.z, MulAdd(a[0][i], p.x, a[1][i] * p.y)) + a[3][i]; };
            PointOf(m, state) = { MulAdd(a[0][0], p.x, MulAdd(a[1][0], p.y, a[2][0] * p.z)) + a[3][0], other(1), other(2) };
        }

        // ---- What it changes of the person ----

        float SwapHeight(ScriptMachine& m, EngineState& engine, ScriptObject& person, float height) // 82BEA1D0: how high they were before
        {
            ScriptObject* const body = Field<ScriptObject*>(m, person, u"CylinderComponent");
            if (!body)
                return 0.0f;
            float& now = Real(m, *body, u"CollisionHeight");
            const float before = now;
            now = height;
            MarkComponent(m, engine, *body, Change::Everything);
            MeasureComponent(m, engine, *body);
            const float more = height - before;
            if (ScriptObject* mesh = Field<ScriptObject*>(m, person, u"Mesh"))
            {
                Field<Vector>(m, *mesh, u"Translation").z -= more;
                MarkComponent(m, engine, *mesh, Change::Place);
            }
            const Vector at = Field<Vector>(m, person, u"Location");
            PutActor(m, engine, person, { at.x, at.y, at.z + more }, false, false);
            return before;
        }
        void Collide(ScriptMachine& m, ScriptObject& person, ScriptObject& action)
        {
            Flag(m, person, u"bBlockActors") = Flag(m, action, u"m_CollideWithActors");
            Flag(m, person, u"bCollideWorld") = Flag(m, action, u"m_CollideWithWorld");
        }

        ScriptObject* FollowingMode(ScriptMachine& m, ScriptObject& person) // the camera's, if it is one for paths
        {
            ScriptObject* const camera = CameraOf(m, person);
            return camera ? As(m, ActiveMode(m, *camera), u"SHGame.CameraModeTrajectory") : nullptr;
        }
        void LookAsUsual(ScriptMachine& m, EngineState& engine, ScriptObject& mesh, float seconds, bool frozen) // 82BEF698
        {
            ScriptObject* const person = As(m, Field<ScriptObject*>(m, mesh, u"Owner"), u"SHGame.SHPawn");
            if (ScriptObject* camera = person ? CameraOf(m, *person) : nullptr)
            {
                SetMode(m, engine, *camera, ClassObject(m, m.Program().Find(u"SHGame.CameraModeOrbit")), seconds);
                Freeze(m, *camera, frozen);
            }
        }
        void ShowBalance(ScriptMachine& m, ScriptObject& person, float much) // 82C318C8, in the player's view
        {
            if (!Is(m, person, u"SHGame.SHPlayerPawn"))
                return;
            ScriptObject* const pictures = Field<ScriptObject*>(m, person, u"PostProcesses");
            if (!pictures)
                return;
            constexpr int32_t kBalance = 5;
            const ScriptArray& all = Field<ScriptArray>(m, *pictures, u"PlayerPostProcesses");
            if (all.count <= kBalance)
                throw ScriptError("a body without all its pictures");
            InList(m, *pictures, u"PlayerPostProcesses", all, kBalance).Get<float>(u"Value") = much;
        }
        void HearBalance(ScriptMachine& m, ScriptObject& person, float much) // 82C24700: how fast the heart beats, or as usual if negative
        {
            if (!Is(m, person, u"SHGame.SHPawnCharlesBase"))
                return;
            ScriptObject* const heart = Field<ScriptObject*>(m, person, u"HeartBeatEffect");
            if (!heart)
                throw ScriptError("a player without a heart");
            if (Flag(m, *heart, u"bDisabled"))
                return;
            const auto real = [&](const char16_t* name) -> float& { return Real(m, *heart, name); };
            if (much < 0.0f)
            {
                Flag(m, *heart, u"bFadeOut") = true;
                real(u"FadeOutTime") = real(u"ShockFadeOutTime");
                return;
            }
            Flag(m, *heart, u"bForceHeartBeat") = Flag(m, *heart, u"bPlaySound") = true, Flag(m, *heart, u"bFadeOut") = false;
            real(u"CurrentInterval") = real(u"FadeOutTime") = 0.0f;
            const float slow = real(u"MaxBalanceInterval"), quiet = real(u"MinBalanceVolume");
            real(u"BeatInterval") = LessMul(slow - real(u"MinBalanceInterval"), much, slow);
            real(u"CurrentVolume") = MulAdd(real(u"MaxBalanceVolume") - quiet, much, quiet);
        }

        // ---- The animations ----

        int32_t Find(ScriptMachine& m, ScriptObject& tree, const char16_t* name) { return ChildNamed(m, tree, Named(m, name), false); }
        ScriptObject* SequenceOf(ScriptMachine& m, ScriptObject& tree, const char16_t* child) { return FirstSequence(m, tree, Find(m, tree, child)); }
        bool HasAnimation(ScriptMachine& m, const EngineState& state, ScriptObject& node) // it looks for it now, if it did not have it before
        {
            if (!Field<ScriptObject*>(m, node, u"AnimSeq"))
                SetSequence(m, state, node, Field<ScriptName>(m, node, u"AnimSeqName")); // function 320
            return Field<ScriptObject*>(m, node, u"AnimSeq") != nullptr;
        }

        // Three animations next to each other: leaning to the left, upright, and leaning to the right. How fast the one in the middle goes on, if it says so.
        void SetThree(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& tree, ScriptObject& action, const char16_t* child, const char16_t* left, const char16_t* middle, const char16_t* right, const char16_t* speed)
        {
            ScriptObject* const blend = FirstBelow(m, tree, Find(m, tree, child), u"Engine.AnimNodeBlendBase");
            if (!blend || Children(m, *blend).Count() != 3)
                return;
            const bool leans = Flag(m, action, u"m_ShouldBalance");
            const auto set = [&](int32_t which, const char16_t* name) {
                ScriptObject* const node = As(m, Children(m, *blend).Node(which), u"Engine.AnimNodeSequence");
                if (node)
                    SetSequenceFrom(m, engine, *node, Field<ScriptName>(m, action, name), &Field<ScriptArray>(m, state, u"AnimSets"));
                return node;
            };
            set(0, leans ? left : middle);
            if (ScriptObject* node = set(1, middle); node && speed && Is(m, *node, u"OurGameAnim.AnimNodeCustomSequence") && Field<ScriptObject*>(m, *node, u"AnimSeq"))
                Real(m, state, speed) = Real(m, *node, u"Speed");
            set(2, leans ? right : middle);
        }

        // Function 532, 82A9F480: like FirstBelow, but only where the pose comes from.
        ScriptObject* ShownSequence(ScriptMachine& m, ScriptObject& tree, int32_t child)
        {
            const Children all(m, tree);
            ScriptObject* node = child >= 0 && child < all.Count() ? all.Node(child) : nullptr;
            while (node && !Is(m, *node, u"Engine.AnimNodeSequence"))
            {
                if (!Is(m, *node, u"Engine.AnimNodeBlendBase"))
                    return nullptr;
                const Children below(m, *node);
                int32_t next = -1;
                if (Is(m, *node, u"Engine.AnimNodeAdditiveBlending"))
                    next = 0;
                else if (Is(m, *node, u"Engine.AnimNodeBlendList"))
                    next = Field<int32_t>(m, *node, u"ActiveChildIndex");
                else if (Is(m, *node, u"OurGameAnim.AnimNodeBlendBy"))
                    throw NotWritten("which way a pose comes from that depends on the person");
                else
                    for (int32_t i = 0; i < below.Count(); i++)
                        if (next == -1 || below.Weight(next) < below.Weight(i))
                            next = i;
                node = next == -1 ? nullptr : below.Node(next);
            }
            return node;
        }

        // ---- The parts of it ----

        void SetCamera(ScriptMachine& m, EngineState& engine, ScriptObject& mesh, ScriptObject* owner, float seconds)
        {
            ScriptObject* const person = As(m, Field<ScriptObject*>(m, mesh, u"Owner"), u"SHGame.SHPawn");
            ScriptObject* const camera = person ? CameraOf(m, *person) : nullptr;
            if (!camera)
                return;
            ScriptObject* const mode = SetMode(m, engine, *camera, ClassObject(m, m.Program().Find(u"SHGame.CameraModeTrajectory")), seconds);
            Freeze(m, *camera, true);
            if (!mode || !Is(m, *mode, u"SHGame.CameraModeTrajectory"))
                return;
            // Where it is and looks while they are upright, and leaning to either side. The original's action has the address of these.
            const char16_t* const name = owner && Is(m, *owner, u"SHGame.ActionPoint2_Trajectory") ? u"m_CamSettings" : u"CamSettings";
            const auto variable = [&](ScriptObject& o, const char16_t* called) -> const ObjectVariable& {
                const auto it = o.type->by_name.find({ m.World().Names().Index(called), 0 });
                if (it == o.type->by_name.end() || it->second->count != 3)
                    throw ScriptError("a path without its cameras");
                return *it->second;
            };
            if (!owner)
                throw ScriptError("a path that belongs to nothing");
            const ObjectVariable& from = variable(*owner, name);
            constexpr uint32_t kPlaces[] = { 2, 0, 1 };
            for (uint32_t i = 0; i < 3; i++)
            {
                const Members one(m, *from.structure, owner->data + from.offset + size_t(i) * from.element_size);
                const auto to = [&]<class T>(const char16_t* called, const T& value) {
                    const ObjectVariable& v = variable(*mode, called);
                    *reinterpret_cast<T*>(mode->data + v.offset + size_t(kPlaces[i]) * v.element_size) = value;
                };
                to(u"CameraTranslation", one.Get<Vector>(u"m_Translation")), to(u"CameraTargetLocation", one.Get<Vector>(u"m_Target"));
                to(u"CameraFOV", one.Get<float>(u"m_FOV")), to(u"CameraRoll", one.Get<float>(u"m_Roll"));
            }
            Flag(m, *mode, u"bFixRotation") = false;
            Real(m, *mode, u"Balance") = 0.0f;
        }

        void GetOn(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& mesh, ScriptObject& person, ScriptObject& action) // 82BEC9A8
        {
            ScriptObject& tree = *TreeOf(m, state);
            const int32_t child = Find(m, tree, u"Enter");
            ScriptObject* const shape = Field<ScriptObject*>(m, person, u"CylinderComponent");
            if (!shape)
                throw ScriptError("somebody without a shape follows a path");
            const Vector start = Field<Vector>(m, action, u"m_StartPos");
            Vector place{ start.x, start.y, start.z + Real(m, *shape, u"CollisionHeight") };
            if (Flag(m, action, u"m_SnapToTerrain"))
            {
                const Vector ground = OnGround(m, engine, person, start, 50.0f);
                place = { ground.x, ground.y, ground.z + (Real(m, *shape, u"CollisionHeight") + 0x1.133334p+1f) };
            }
            const Rotator turned{ 0, ToRotator(Field<Vector>(m, action, u"m_StartDir")).yaw, 0 };
            if (Flag(m, action, u"m_TeleportOnEntryPosition"))
            {
                PutAt(m, engine, person, place);
                TurnAtOnce(m, engine, person, turned);
            }
            PhaseOf(m, state) = kThere;
            float seconds = 0.0f;
            if (ScriptObject* node = FirstSequence(m, tree, child); node && HasAnimation(m, engine, *node))
            {
                Flag(m, person, u"bBlockActors") = Flag(m, person, u"bCollideWorld") = false;
                const Vector& at = Field<Vector>(m, person, u"Location");
                Real(m, state, u"EnterPointTime2Go") = kFades;
                Field<Vector>(m, state, u"EnterPointLocationDelta") = { place.x - at.x, place.y - at.y, place.z - at.z };
                Field<Rotator>(m, state, u"EnterPointRotationDelta") = Near({ 0, turned.yaw - Field<Rotator>(m, person, u"Rotation").yaw, 0 });
                PlayOnBranch(m, engine, tree, child, kPlainStep, true, false, false);
                PhaseOf(m, state) = kComes;
                seconds = 1.5f;
            }
            ScriptObject* const what = Field<ScriptObject*>(m, action, u"m_Desc");
            if (!what)
                throw ScriptError("a path that nobody offered");
            ScriptObject* const owner = Field<ScriptObject*>(m, *what, u"m_Target");
            if (owner && Is(m, *owner, u"SHGame.ActionPoint2_Trajectory") && !Flag(m, *owner, u"m_XCamUse"))
                return;
            SetCamera(m, engine, mesh, owner, seconds);
        }

        void ComeCloser(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, float seconds) // 82BECE00
        {
            float& time = Real(m, state, u"EnterPointTime2Go");
            if (!(time > 0.0f))
                return;
            const float part = seconds < time ? seconds / time : 1.0f;
            Vector& rest = Field<Vector>(m, state, u"EnterPointLocationDelta");
            const Vector by{ rest.x * time, rest.y * time, rest.z * time }; // of the way it is this and not `part`, so that a bit of it is always left
            rest = { rest.x - by.x, rest.y - by.y, rest.z - by.z };
            Rotator& left = Field<Rotator>(m, state, u"EnterPointRotationDelta");
            const int32_t turn = WholeNumber(float(left.yaw) * part);
            left = Near({ left.pitch, left.yaw - turn, left.roll });
            const Vector at = Field<Vector>(m, person, u"Location");
            PutAt(m, engine, person, { at.x + by.x, at.y + by.y, at.z + by.z });
            const Rotator now = Field<Rotator>(m, person, u"Rotation");
            TurnAtOnce(m, engine, person, { now.pitch, now.yaw + turn, now.roll });
            time -= seconds;
        }

        void StandOnPath(ScriptMachine& m, EngineState& engine, ScriptObject& state, const Whose& who, ScriptObject& action) // 82BECFB0
        {
            Finish(m, &action);
            const Path path(m, action);
            const Matrix& world = Field<Matrix>(m, *who.mesh, u"LocalToWorld");
            const Vector at{ world.m[3][0], world.m[3][1], world.m[3][2] };
            const int32_t part = path.Nearest(at);
            const Vector point = PointOf(m, state) = path.Closest(at, part);
            PutOn(m, engine, path, *who.person, point, part);
            Collide(m, *who.person, action);
            PhaseOf(m, state) = kWaits;
        }

        // How far they lean, from -1 to 1. True if they fall. `way`: where the player goes, `along` the path that much.
        bool Balance(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, ScriptObject& action, const Vector& line, const Vector& way, float along, float seconds)
        {
            float &leans = Real(m, state, u"Balance"), &speed = Real(m, state, u"BalanceDeltaSpeed"), &left = Real(m, state, u"FallDownTimer");
            leans = MulAdd(seconds, speed, leans);
            const float much = Real(m, action, u"m_BalanceChangeSpeed"), shortest = Real(m, action, u"m_BalanceChangeMinTime"), longest = Real(m, action, u"m_BalanceChangeMaxTime"), most = Real(m, action, u"m_FallTimeout");
            if (leans < 0.75f && leans > -0.75f) // now and then it goes the other way, but not when they are about to fall
            {
                float& timer = Real(m, state, u"BalanceChangeTimer");
                timer -= seconds;
                if (timer < 0.0f)
                {
                    const auto random = [&] { return float(m.random.Next()) * 0x1.0002p-15f; };
                    speed = MulSub(random(), 2.0f, 1.0f) * much;
                    timer = MulAdd(random(), longest - shortest, shortest);
                }
            }
            // What the player does across the path holds against it; more than usual if it is against how they lean anyway.
            const float x = way.x - line.x * along, y = way.y - line.y * along, z = way.z - line.z * along;
            const float across = MulAdd(y, line.x - line.z * 0.0f, MulAdd(x, line.z * 0.0f - line.y, z * MulSub(line.y, 0.0f, line.x * 0.0f)));
            const float least = Real(m, state, u"BalanceDeltaSpeedMinScale");
            const float more = std::signbit(across) == std::signbit(speed) ? 0.0f : std::fabs(leans) * (Real(m, state, u"BalanceDeltaSpeedMaxScale") - least);
            leans = MulAdd(std::fabs(speed) * (least + more) * across, seconds, leans);
            if (leans > -1.0f && leans < 1.0f)
            {
                const float now = left + seconds;
                left = most - now >= 0.0f ? now : most;
                return false;
            }
            left -= seconds;
            if (!(left < 0.0f))
            {
                const float up = 1.0f - leans >= 0.0f ? leans : 1.0f;
                leans = -1.0f - up >= 0.0f ? -1.0f : up;
                return false;
            }
            PlayOnBranch(m, engine, *TreeOf(m, state), Find(m, *TreeOf(m, state), leans > 0.0f ? u"FallRight" : u"FallLeft"), kPlainStep, true, false, false);
            if (ScriptObject* mode = FollowingMode(m, person))
                Flag(m, *mode, u"bOnDeath") = true, Real(m, *mode, u"TraceTime") = 2.0f;
            PhaseOf(m, state) = kFalls;
            return true;
        }

        void Go(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, ScriptObject& action, float seconds) // 82BED130
        {
            const Vector before = Field<Vector>(m, person, u"Location");
            ScriptObject* const camera = CameraOf(m, person);
            const Rotator looks{ 0, camera ? Inside(m, *camera, u"CameraCache").Inside(u"POV").Get<Rotator>(u"Rotation").yaw : Field<Rotator>(m, person, u"ViewRotation").yaw, 0 }; // function 972
            const Matrix view = Matrix::FromRotationAndOrigin(looks, {});
            const auto& a = view.m;
            const Vector wish = Field<Vector>(m, person, u"InputMove");
            const auto other = [&](int i) { return MulAdd(a[1][i], wish.y, MulAdd(a[0][i], wish.x, a[2][i] * wish.z)) + 0.0f; };
            const Vector way{ MulAdd(a[0][0], wish.x, MulAdd(a[2][0], wish.z, a[1][0] * wish.y)) + 0.0f, other(1), other(2) };

            const Path path(m, action);
            const int32_t part = path.Nearest(PointOf(m, state));
            const Vector line = path.Along(part);
            const float along = MulAdd(line.x, way.x, MulAdd(line.z, way.z, line.y * way.y));

            float& leans = Real(m, state, u"Balance");
            if (!Flag(m, action, u"m_ShouldBalance"))
                leans = 0.0f;
            else if (path.NeedsBalance(part))
            {
                if (Balance(m, engine, state, person, action, line, way, along, seconds))
                    return;
            }
            else if (double(std::fabs(leans)) > kTiny) // upright again
                leans = MulAdd(-leans, seconds < kFades ? seconds * 0x1.aaaaaap+1f : 1.0f, leans);

            ScriptObject& tree = *TreeOf(m, state);
            uint8_t& phase = PhaseOf(m, state);
            const float ahead = Real(m, state, u"ForwardSpeed"), back = Real(m, state, u"BackwardSpeed");
            phase = std::fabs(along) > Real(m, state, u"InputMoveThreshold") && double(std::fabs(leans)) < 0x1.ffffffaa19c47p-1 ? kGoes : kWaits;
            if (phase == kGoes && ((double(ahead) < kTiny && along > 0.0f) || (double(back) < kTiny && along < 0.0f)))
                phase = kWaits;
            const int32_t shown = ShownChild(m, tree);
            if (phase == kGoes)
            {
                const Children all(m, tree);
                float weight = shown >= 0 && shown < all.Count() ? all.Weight(shown) : 0.0f; // it only goes as fast as it is to be seen
                const char16_t* const name = along > 0.0f ? u"MoveForward" : u"MoveBackward";
                if (!IsCalled(m, tree, shown, name))
                    if (const int32_t child = Find(m, tree, name); child != -1)
                    {
                        weight = all.Weight(child);
                        const bool anew = weight < 1e-5f;
                        PlayOnBranch(m, engine, tree, child, kFades, anew, anew, false);
                    }
                const float step = along > 0.0f ? ahead * seconds : -(back * seconds);
                const Vector point = PointOf(m, state) = path.Advance(PointOf(m, state), step * weight);
                PutOn(m, engine, path, person, point, path.Nearest(point));
            }
            else if (!IsCalled(m, tree, shown, u"Idle"))
                PlayOnBranch(m, engine, tree, Find(m, tree, u"Idle"), kFades, false, false, false);

            const float strength = Real(m, state, u"ExpCoef");
            const auto bent = [&](float value) { return float(Exp(double(float(Log(double(value)))) * double(strength))); };
            const float bend = leans > 0.0f ? bent(leans) : -bent(-leans);
            for (const char16_t* name : { u"MoveForward", u"MoveBackward", u"Idle" }) // 82BEDB98
                if (ScriptObject* blend = FirstBelow(m, tree, Find(m, tree, name), u"OurGameAnim.AnimNodeBlendByBalance"))
                {
                    const float up = 1.0f - bend >= 0.0f ? bend : 1.0f;
                    Real(m, *blend, u"Balance") = -1.0f - up >= 0.0f ? -1.0f : up;
                }
            RememberPoint(m, state);
            if (ScriptObject* mode = FollowingMode(m, person))
                Real(m, *mode, u"Balance") = leans;
            ShowBalance(m, person, std::fabs(leans));
            HearBalance(m, person, std::fabs(leans));

            const float one = double(seconds) > kTiny ? 1.0f / seconds : 0.0f;
            const Vector& now = Field<Vector>(m, person, u"Location");
            Field<Vector>(m, person, u"Velocity") = { (now.x - before.x) * one, (now.y - before.y) * one, (now.z - before.z) * one };
        }

        void RightHandDoes(ScriptMachine& m, EngineState& engine, ScriptObject& stage, bool holds) // the right hand has its own animation in a stage above
        {
            ScriptObject* branch = nullptr;
            for (ScriptObject* next = StageBelow(m, stage); next && !branch; next = StageBelow(m, *next))
                branch = BranchNamed(m, *next, Named(m, u"ActionPoint"));
            if (!branch)
                return;
            if (holds)
                PlayOnBranch(m, engine, *branch, Find(m, *branch, u"RightHand"), kPlainStep, true, true, false);
            else if (ScriptObject* above = StageOn(m, *branch))
                FadeStage(m, *above, kPlainStep);
        }
    }

    // ---- The state ----

    void EnterTrajectory(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BEB6C0
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject* const mesh = who ? TitleMesh(m, who.mesh) : nullptr;
        if (!mesh)
            return;
        ScriptObject &stage = *who.stage, &person = *who.person;
        PhaseOf(m, state) = kOver;
        Real(m, state, u"Balance") = Real(m, state, u"BalanceDeltaSpeed") = 0.0f;
        const float shortest = Real(m, state, u"BalanceChangeMinTime");
        Real(m, state, u"BalanceChangeTimer") = MulAdd(float(m.random.Next()) * 0x1.0002p-15f, Real(m, state, u"BalanceChangeMaxTime") - shortest, shortest);
        Real(m, state, u"FallDownTimer") = Real(m, state, u"FallTimeout");
        ScriptArray& sets = Field<ScriptArray>(m, state, u"AnimSets");
        const auto& set_element = ElementOf(m, state, u"AnimSets");
        ResizeArray(set_element, sets, 0);
        Real(m, state, u"EnterPointTime2Go") = 0.0f;
        Field<ScriptObject*>(m, state, u"Base") = nullptr;
        ScriptObject* const tree = Field<ScriptObject*>(m, state, u"TrajectoryTreeNode") = BranchNamed(m, stage, Named(m, u"Trajectory"));
        ScriptObject* const found = tree ? Following(m, state) : nullptr;
        if (!found || !Field<ScriptArray>(m, *found, u"m_Path").count)
            return;
        ScriptObject& action = *found;
        const Path path(m, action);
        const ScriptArray& brought = Field<ScriptArray>(m, action, u"m_AnimSets");
        for (int32_t i = 0; i < brought.count; i++)
            Append(m, state, u"AnimSets", At(brought, i));
        if (sets.count > 0)
            for (int32_t i = 0; i < Field<ScriptArray>(m, *tree, u"SubTreeInfos").count; i++)
                InList(m, *tree, u"SubTreeInfos", Field<ScriptArray>(m, *tree, u"SubTreeInfos"), i).Get<bool>(u"bClearSeqWhenNotUsed") = false;
        PointOf(m, state) = path.Place(0);
        Real(m, state, u"ForwardSpeed") = Real(m, state, u"BackwardSpeed") = 0.0f;

        const auto set = [&](const char16_t* child, const char16_t* name) {
            if (ScriptObject* node = SequenceOf(m, *tree, child))
                SetSequenceFrom(m, engine, *node, Field<ScriptName>(m, action, name), &sets);
        };
        set(u"Enter", u"m_Enter"), set(u"FallLeft", u"m_FallLeft"), set(u"FallRight", u"m_FallRight");
        SetThree(m, engine, state, *tree, action, u"MoveForward", u"m_ForwardLeft", u"m_Forward", u"m_ForwardRight", u"ForwardSpeed");
        SetThree(m, engine, state, *tree, action, u"MoveBackward", u"m_BackwardLeft", u"m_Backward", u"m_BackwardRight", u"BackwardSpeed");
        SetThree(m, engine, state, *tree, action, u"Idle", u"m_IdleLeft", u"m_Idle", u"m_IdleRight", nullptr);
        set(u"Death", u"m_Death");

        Flag(m, person, u"bCollideActors") = true;
        Collide(m, person, action);
        const auto least = [&](const char16_t* name) { return Real(m, action, name) - 1.0f >= 0.0f ? Real(m, action, name) : 1.0f; };
        Real(m, state, u"PreviousCylinderHeight") = SwapHeight(m, engine, person, least(u"m_NewPawnCylinderHeight"));
        Real(m, state, u"PreviousCylinderRadius") = SwapRadius(m, engine, person, least(u"m_NewPawnCylinderRadius"));
        Field<uint8_t>(m, *mesh, u"RootMotionMode") = 0, Field<uint8_t>(m, *mesh, u"RootMotionRotationMode") = 1, Field<uint8_t>(m, *mesh, u"PreviousRMM") = 0;
        Field<ScriptObject*>(m, state, u"Base") = Field<ScriptObject*>(m, path.Point(0), u"Base");
        SetPhysics(m, engine, person, 0);
        GetOn(m, engine, state, *mesh, person, action);
        PlaceMesh(m, engine, *mesh);
        StopLooking(m, *mesh);
        if (Flag(m, action, u"m_FixRightHand"))
            RightHandDoes(m, engine, stage, true);
        bool &one_hand = Flag(m, state, u"bDisableLeftHandIK"), &empty = Flag(m, state, u"bDisableItemAdditiveAnim");
        one_hand = false;
        SetLeftHand(m, *mesh, false, false);
        one_hand = true, empty = false;
        constexpr uint32_t kItems = 1024;
        if (!IsForbidden(m, *mesh, kItems))
            if (ScriptObject* branch = AnyBranchNamed(m, *mesh, Named(m, u"Items_ADD")))
                if (ScriptObject* above = StageOn(m, *branch))
                    FadeStage(m, *above, 0.0f);
        empty = true;
        RememberPoint(m, state);
    }

    void TickTrajectory(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BEB228
    {
        const Whose who = WhoseIs(m, state);
        if (!who || !TreeOf(m, state))
            return;
        ScriptObject* const action = Following(m, state);
        if (!action)
            return;
        FollowBase(m, state);
        const uint8_t& phase = PhaseOf(m, state);
        if (phase == kComes)
            return ComeCloser(m, engine, state, *who.person, seconds);
        if (phase == kThere)
            StandOnPath(m, engine, state, who, *action);
        if (phase != kLeaves && phase != kFalls)
            Go(m, engine, state, *who.person, *action, seconds);
    }

    // While the animation of getting on ends, its own movement gives way to the path.
    void PoseOfTrajectory(ScriptMachine& m, EngineState& engine, ScriptObject& state, Pose& pose) // 82BEB320
    {
        if (!pose.moves_root || PhaseOf(m, state) != kComes)
            return;
        ScriptObject *const action = Following(m, state), *const last = action ? LastBranch(m, StageOf(m, state)) : nullptr;
        ScriptObject* const node = last ? ShownSequence(m, *last, ShownChild(m, *last)) : nullptr;
        ScriptObject* const sequence = node ? Field<ScriptObject*>(m, *node, u"AnimSeq") : nullptr;
        if (!sequence)
            return;
        const float length = Real(m, *sequence, u"SequenceLength");
        float rest = (length - Real(m, *node, u"CurrentTime")) / (length * 0.5f);
        rest = rest < 0.0f ? 0.0f : rest < 1.0f ? rest : 1.0f;
        const float much = 1.0f - rest;
        if (!(much > 0.0f))
            return;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            throw ScriptError("nobody follows a path");
        ScriptObject& person = *who.person;
        const auto& a = Field<Matrix>(m, *who.mesh, u"LocalToWorld").m;
        const Vector by = pose.root.place;
        const auto to = [&](int i) { return MulAdd(a[0][i], by.x, MulAdd(a[2][i], by.z, a[1][i] * by.y)) + a[3][i]; };
        const Vector at{ to(0), to(1), to(2) };
        const Path path(m, *action);
        const int32_t part = path.Nearest(at);
        const Vector point = PointOf(m, state) = path.Closest(at, part), place = StandAt(m, engine, person, point);
        const Rotator before = Field<Rotator>(m, person, u"Rotation");
        const int32_t yaw = part >= 0 ? path.TurnAt(person, part, point).yaw : before.yaw;
        const Vector from = Field<Vector>(m, person, u"Location");
        PutAt(m, engine, person, { from.x + (place.x - from.x) * much, from.y + (place.y - from.y) * much, from.z + (place.z - from.z) * much });
        TurnAtOnce(m, engine, person, BetweenTurns(Field<Rotator>(m, person, u"Rotation"), { 0, yaw, 0 }, much));
        RememberPoint(m, state);
        pose.root.place = {};
    }

    void LeaveTrajectory(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BEBF50
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject* const mesh = who ? TitleMesh(m, who.mesh) : nullptr;
        if (!mesh)
            return;
        ScriptObject &stage = *who.stage, &person = *who.person;
        Finish(m, ActionOf(m, stage));
        Field<uint8_t>(m, *mesh, u"RootMotionMode") = 2, Field<uint8_t>(m, *mesh, u"RootMotionRotationMode") = 0;
        for (const char16_t* flag : { u"bCollideActors", u"bBlockActors", u"bCollideWorld" })
            Flag(m, person, flag) = true;
        SetPhysics(m, engine, person, 1);
        SwapHeight(m, engine, person, Real(m, state, u"PreviousCylinderHeight"));
        SwapRadius(m, engine, person, Real(m, state, u"PreviousCylinderRadius"));
        LookAsUsual(m, engine, *mesh, kPlainStep, false);
        ShowBalance(m, person, 0.0f);
        HearBalance(m, person, -1.0f);
        if (ScriptArray& sets = Field<ScriptArray>(m, state, u"AnimSets"); sets.count > 0)
        {
            if (ScriptObject* tree = BranchNamed(m, stage, Named(m, u"Trajectory")))
                for (int32_t i = 0; i < Children(m, *tree).Count(); i++)
                    TakeSequences(m, engine, *tree, i);
            ResizeArray(ElementOf(m, state, u"AnimSets"), sets, 0);
        }
        RightHandDoes(m, engine, stage, false);
        Flag(m, state, u"bDisableLeftHandIK") = false;
        SetLeftHand(m, *mesh, true, false);
        Flag(m, state, u"bDisableItemAdditiveAnim") = false;
        constexpr uint32_t kItems = 1024;
        if (!IsForbidden(m, *mesh, kItems))
            if (ScriptObject* branch = AnyBranchNamed(m, *mesh, Named(m, u"Items_ADD")))
                PlayOnBranch(m, engine, *branch, 0, 0.0f, true, true, false);
    }

    void TrajectoryHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BEC208
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who || &stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode") || !(Field<ScriptName>(m, branch, u"NodeName") == Named(m, u"Trajectory")))
            return;
        const ScriptName which = LinkTo(m, branch, node);
        uint8_t& phase = PhaseOf(m, state);
        if (phase == kComes && which == Named(m, u"Enter"))
            phase = kThere;
        else if (phase == kLeaves && which == Named(m, u"Leave"))
            phase = kOver;
        else if (phase == kFalls && (which == Named(m, u"FallLeft") || which == Named(m, u"FallRight")))
        {
            if (Is(m, *who.person, u"SHGame.SHPawn"))
                HurtPerson(m, engine, *who.person, [&](const Members& harm) {
                    harm.Get<ScriptObject*>(u"m_Instigator") = who.person, harm.Get<int32_t>(u"m_Damage") = 1'000'000, harm.Get<Vector>(u"m_Location") = Field<Vector>(m, *who.person, u"Location");
                    for (const char16_t* without : { u"m_WithoutInjurySound", u"m_WithoutImpactSound", u"m_WithoutParticleEffect" })
                        harm.Get<bool>(without) = true;
                });
        }
    }

    bool TrajectoryTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action) // 82BEC430
    {
        if (!action)
            throw ScriptError("somebody on a path is asked to do nothing");
        if (Is(m, *action, u"SHGame.PawnActionActionPointUse"))
        {
            PhaseOf(m, state) = kOver;
            return false;
        }
        if (!Is(m, *action, u"SHGame.PawnActionTrajectoryLeave"))
        {
            if (!Is(m, *action, u"SHGame.PawnActionDamage"))
                return false;
            Finish(m, action);
            return true;
        }
        ScriptObject* const tree = TreeOf(m, state);
        if (!tree)
            throw ScriptError("somebody leaves a path without animations for it");
        if (ScriptObject* node = SequenceOf(m, *tree, u"Leave"))
        {
            SetSequenceFrom(m, engine, *node, Field<ScriptName>(m, *action, u"m_AnimLeave"), &Field<ScriptArray>(m, state, u"AnimSets"));
            if (const Whose who = WhoseIs(m, state))
                if (ScriptObject* mode = FollowingMode(m, *who.person))
                    Flag(m, *mode, u"bFixRotation") = true;
            ScriptObject *const sequence = Field<ScriptObject*>(m, *node, u"AnimSeq"), *const mesh = Field<ScriptObject*>(m, StageOf(m, state), u"SkelComponent");
            if (mesh)
                LookAsUsual(m, engine, *mesh, sequence ? Real(m, *sequence, u"SequenceLength") : kFades, true);
        }
        PlayOnBranch(m, engine, *tree, Find(m, *tree, u"Leave"), kPlainStep, true, false, false);
        Finish(m, ActionOf(m, StageOf(m, state)));
        Begin(m, StageOf(m, state), *action);
        PhaseOf(m, state) = kLeaves;
        return true;
    }

    void DieOnPath(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BEC6A8
    {
        uint8_t& phase = PhaseOf(m, state);
        if (phase == kFalls)
            return;
        ScriptObject* const tree = TreeOf(m, state);
        if (!tree)
            throw ScriptError("somebody dies on a path without animations for it");
        const int32_t death = Find(m, *tree, u"Death");
        ScriptObject* const node = FirstSequence(m, *tree, death);
        if (!node || !HasAnimation(m, engine, *node))
            return;
        PlayOnBranch(m, engine, *tree, death, kPlainStep, true, true, false);
        phase = kDies;
    }

    uint32_t TrajectoryForbids(ScriptMachine& m, ScriptObject& state) // 82BEC780
    {
        const uint8_t phase = PhaseOf(m, state);
        return 4160 | (phase == kDies ? 400 : phase == kFalls ? 272 : 0) | (Flag(m, state, u"bDisableLeftHandIK") ? 512 : 0) | (Flag(m, state, u"bDisableItemAdditiveAnim") ? 1024 : 0);
    }
}
