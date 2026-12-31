#include "walkable.h"
#include "../core/scalar_math.h"
#include "world_checks.h"

#include <cmath>

namespace Native
{
    namespace
    {
        enum Physics : uint8_t { kNone, kWalking, kFalling, kSwimming, kFlying, kRotating, kProjectile, kInterpolating, kSpider, kLadder, kRigidBody };
        enum Went : uint8_t { kBlocked, kFurther, kOverAnEdge }; // how a step ended

        constexpr uint32_t kForGround = kTraceTerrain | kTraceLevelGeometry | kTraceLevel | kTraceMovers, kForSight = kForGround | kTraceStopAtAnyHit;
        constexpr uint32_t kForSteps = kForGround | kTraceVolumes | kTraceOthers | kTraceBlocking, kForJumps = kForSteps | kTracePawns;
        constexpr float kLeastJump = 0.25f; // of somebody's strongest

        // A direction with the length one, as the original writes it out everywhere
        Vector Direction(const Vector& v, float square)
        {
            if (square == 1.0f)
                return v;
            if (square < 1e-8f)
                return {};
            const float by = float(1.0 / std::sqrt(double(square)));
            return { by * v.x, by * v.y, by * v.z };
        }

        class Walk
        {
        public:
            Walk(ScriptMachine& machine, EngineState& engine, ScriptObject& pawn) : m(machine), m_state(engine), m_pawn(pawn)
            {
                ScriptObject* const world = engine.levels.empty() || engine.levels[0].actors.empty() ? nullptr : m.Use(engine.levels[0].actors[0]);
                if (!world || !Field<bool>(m, *world, u"bBegunPlay"))
                    throw NotWritten("walking somewhere in a level that has not begun");
                m_plain = m.Use(m.DefaultObject(Field<ScriptObject*>(m, pawn, u"Class")));
                m_body = m.Use(Field<ScriptObject*>(m, pawn, u"CylinderComponent"));
                if (!m_plain || !m_body)
                    throw ScriptError("somebody without a body");
                // 82682D40
                if (ScriptObject* const cylinder = m.Use(Field<ScriptObject*>(m, *m_plain, u"CylinderComponent")))
                {
                    const float radius = Field<float>(m, *cylinder, u"CollisionRadius");
                    m_size = { radius, radius, Field<float>(m, *cylinder, u"CollisionHeight") };
                }
                m_step = Number(u"MaxStepHeight"), m_steepest = Number(u"WalkableFloorZ");
                m_hit.time = 1.0f;
            }

            uint32_t GoTo(const Vector& place) // function 1076, 82681038
            {
                ScriptObject* const volume = m.Use(Field<ScriptObject*>(m, m_pawn, u"PhysicsVolume"));
                if (!volume)
                    return 0;
                const Vector here = Field<Vector>(m, m_pawn, u"Location");
                const uint8_t physics = Field<uint8_t>(m, m_pawn, u"Physics");
                Vector to = place;
                if (physics == kSpider && m.Program().IsA(m_pawn.type->id, m.Program().Find(u"SHGame.SHPawnMinerBase"))) // 82C26A58
                    to.z = place.z - Field<float>(m, *m_body, u"CollisionHeight");
                if (Field<bool>(m, *volume, u"bWaterVolume"))
                    throw NotWritten("whether somebody in water can go straight to a place");                    // 82682230
                if (m.Program().IsA(volume->type->id, m.Program().Find(u"Engine.LadderVolume"))) // 82681E98
                    return OnFoot(here, to);
                switch (physics)
                {
                case kWalking: case kFalling: case kSwimming: case kLadder: return OnFoot(here, to);
                case kFlying: throw NotWritten("whether somebody who flies can go straight to a place"); // 82681F98
                case kSpider: return OnCeilings(here, to);
                }
                // Neither way: nothing in between, and a floor at the end
                const Vector back{ here.x - to.x, here.y - to.y, here.z - to.z };
                const Vector away = Direction(back, MulAdd(back.x, back.x, MulAdd(back.z, back.z, back.y * back.y)));
                const Vector end{ away.x * m_size.x + to.x, away.y * m_size.x + to.y, away.z * m_size.x + to.z };
                const Vector plate{ m_size.x, m_size.y, 1.0f };
                if (Line(here, end, plate, kForSight))
                    return 0;
                if (Is(u"bCanFly"))
                    return 1;
                return Line(end, { end.x, end.y, end.z - Field<float>(m, *m_body, u"CollisionHeight") }, plate, kForSight) && !(m_hit.normal.z < m_steepest) ? 1 : 0;
            }

        private:
            float Number(const char16_t* name) const { return Field<float>(m, m_pawn, name); }
            bool Is(const char16_t* name) const { return Field<bool>(m, m_pawn, name); }

            bool Line(const Vector& from, const Vector& to, const Vector& size, uint32_t flags) // what is hit stands in m_hit; without a hit its place and slope stay
            {
                const LineHit hit = WorldLine(m, m_state, &m_pawn, from, to, size, flags);
                if (hit.actor)
                    m_hit = hit;
                else
                    m_hit.actor = nullptr, m_hit.time = 1.0f;
                return hit.actor;
            }

            void Go(Vector& at, const Vector& by, const Vector& size) // 82684D00
            {
                const Vector to{ by.x + at.x, by.y + at.y, by.z + at.z };
                at = Line(at, to, size, kForSteps) ? m_hit.location : to;
            }

            bool TooSteep(float down) const { return (down < 0.0f && m_hit.normal.z < m_steepest) || (down > 0.0f && m_hit.normal.z > -m_steepest); }

            Went Step(Vector& at, Vector by, const Vector& size, float least) // 82684DF0
            {
                const Vector start = at;
                Vector down{ 0.0f, 0.0f, -1.0f };
                if (Field<uint8_t>(m, m_pawn, u"Physics") == kSpider)
                {
                    const Vector& floor = Field<Vector>(m, m_pawn, u"Floor");
                    down = { -floor.x, -floor.y, -floor.z };
                }
                by.z = 0.0f;
                const Vector drop{ down.x * m_step, down.y * m_step, m_step * down.z };
                Go(at, by, size);
                const Vector reached = m_hit.location;
                if (m_hit.time < 1.0f) // over it, as over a step
                {
                    const float rest = 1.0f - m_hit.time;
                    by = { by.x * rest, by.y * rest, rest * 0.0f };
                    Go(at, { drop.x * -1.0f, drop.y * -1.0f, drop.z * -1.0f }, size);
                    Go(at, by, size);
                    Go(at, drop, size);
                    if (m_hit.time < 1.0f && TooSteep(down.z))
                    {
                        at = reached;
                        return kBlocked;
                    }
                }
                const Vector before = at;
                const float deep = m_step + 2.0f;
                Go(at, { deep * down.x, down.y * deep, deep * down.z }, size);
                if (m_hit.time == 1.0f || TooSteep(down.z))
                {
                    at = before;
                    return kOverAnEdge;
                }
                const float x = at.x - start.x, y = at.y - start.y, z = at.z - start.z;
                return MulAdd(x, x, MulAdd(z, z, y * y)) < least * least ? kBlocked : kFurther;
            }

            bool IsAt(const Vector& at, const Vector& place) // function 952 for a place, 82681A68
            {
                const float height = Field<float>(m, *m_body, u"CollisionHeight"), radius = Field<float>(m, *m_body, u"CollisionRadius");
                ScriptObject* const plain = m.Use(Field<ScriptObject*>(m, *m_plain, u"CylinderComponent"));
                if (!plain)
                    throw ScriptError("somebody whose kind has no body");
                const float usual = Field<float>(m, *plain, u"CollisionHeight"), tall = height - usual >= 0.0f ? height : usual;
                const Vector left{ place.x - at.x, place.y - at.y, place.z - at.z };
                float wide = radius + Number(u"DestinationOffset") + 0.0f, below = height + 0.0f, above = MulAdd(tall, 2.0f, 0.0f) - height;
                const uint8_t physics = Field<uint8_t>(m, m_pawn, u"Physics");
                const Vector& velocity = Field<Vector>(m, m_pawn, u"Velocity");
                if (!Is(u"bCanStrafe") && (physics == kFlying || physics == kSwimming) && MulAdd(left.x, velocity.x, MulAdd(velocity.y, left.y, velocity.z * left.z)) < 0.0f)
                    above *= 2.0f, below *= 2.0f, wide *= 2.0f;
                else if (physics == kRigidBody)
                {
                    const float most = height * 3.0f;
                    above = above - height >= 0.0f ? above : height;
                    below = most - below >= 0.0f ? most : below;
                }
                if (MulAdd(left.y, left.y, left.x * left.x) > wide * wide)
                    return false;
                const float far = std::fabs(left.z), most = left.z > 0.0f ? above : below;
                if (far <= most)
                    return true;
                if (far > most * 2.0f)
                    return false;
                // On a slope the middle of a body is higher above the ground
                float rise = left.z, slope;
                if (left.z < 0.0f && radius > height)
                {
                    const bool ground = Line(at, { at.x, at.y, at.z - height }, { height, height, height }, kForGround);
                    rise = place.z - m_hit.location.z;
                    if (!ground || !(m_hit.time < 1.0f))
                        return false;
                    slope = m_hit.normal.z;
                }
                else
                {
                    Line(at, { at.x, at.y, at.z - (Number(u"LedgeCheckThreshold") + 2.0f) }, { radius, radius, height }, kForGround);
                    slope = m_hit.normal.z;
                    if (slope >= 0.95f || slope < m_steepest)
                        return false;
                }
                const float flat = 1.0f / (slope * slope);
                if (rise < 0.0f && rise * -1.0f < MulAdd(std::sqrt(flat - 1.0f), radius, tall))
                    return true;
                ScriptObject* const point = m.World().Refer(m.Program().Find(u"Engine.NavigationPoint").package, m.Program().Find(u"Engine.NavigationPoint").object);
                ScriptObject* const cylinder = m.Use(Field<ScriptObject*>(m, *m.DefaultObject(point), u"CylinderComponent"));
                const float usual_width = Field<float>(m, cylinder ? *cylinder : throw ScriptError("points of paths without a size"), u"CollisionRadius");
                return radius < usual_width && rise < MulAdd(std::sqrt(flat - 1.0f), usual_width + 15.0f - radius, tall);
            }

            bool FallTo(const Vector& place, Vector& at) // function 1092, 82684558: off an edge, and whether they come down on something
            {
                Vector speed;
                SuggestJump(m, m_state, m_pawn, place, at, false, speed);
                const Vector start = at;
                Vector now = at;
                const Vector left{ at.x - place.x, at.y - place.y, at.z - place.z };
                const float distance = std::sqrt(MulAdd(left.z, left.z, MulAdd(left.y, left.y, left.x * left.x)));
                if (distance < m_size.x)
                {
                    at = place;
                    return true;
                }
                const float whole = distance / Number(u"GroundSpeed"), least = Field<float>(m, *m_body, u"CollisionRadius") / distance, tick = 0.03f - least >= 0.0f ? 0.03f : least;
                float gone = 0.0f; // parts of the whole time
                for (uint32_t steps = 0;; steps++)
                {
                    if (steps > 50000)
                        throw ScriptError("a fall that takes too long to be followed");
                    const float gravity = Gravity(m, m_state, VolumeAt(m, m_state, now)), time = (gone + tick) * whole, fallen = gravity * time * time;
                    Vector next{ speed.x * time + at.x, speed.y * time + at.y, speed.z * time + at.z + fallen };
                    if (fallen < Number(u"MaxFallSpeed") * Number(u"AIMaxFallSpeedFactor") * -1.0f)
                        break;
                    if (Field<bool>(m, VolumeAt(m, m_state, now), u"bWaterVolume"))
                    {
                        at = next;
                        return true;
                    }
                    if (Line(now, next, m_size, kForJumps))
                    {
                        if (!(m_hit.normal.z < m_steepest))
                        {
                            at = m_hit.location;
                            return true;
                        }
                        float later = time;
                        bool falls = !(next.z > now.z);
                        if (!falls) // up along a wall
                        {
                            const float rise = gravity * time + speed.z;
                            later = -(speed.z / gravity) - time;
                            const Vector wall = m_hit.location;
                            next = { wall.x, wall.y, wall.z + MulAdd(rise, later, gravity * later * later * 0.5f) };
                            if (Line(wall, next, m_size, kForJumps))
                                next = m_hit.location;
                            now = next;
                            next = { speed.x * tick + next.x, next.y + speed.y * tick, tick * 0.0f + next.z };
                            falls = Line(now, next, m_size, kForJumps);
                            at = { at.x - speed.x * later, at.y - speed.y * later, at.z - later * 0.0f };
                            gone = later / whole + gone;
                        }
                        if (falls) // down along it
                        {
                            const float most = Number(u"AIMaxFallSpeedFactor"), rest = std::sqrt(std::fabs(most / gravity * Number(u"MaxFallSpeed"))) - later;
                            const Vector wall = m_hit.location;
                            Line(wall, { wall.x, wall.y, wall.z + gravity * rest * rest }, m_size, kForJumps);
                            const bool ground = m_hit.time != 1.0f && !(m_hit.normal.z < m_steepest);
                            if (!ground && !Field<bool>(m, VolumeAt(m, m_state, m_hit.location), u"bWaterVolume"))
                                break;
                            at = m_hit.location;
                            return true;
                        }
                    }
                    now = next, gone += tick;
                }
                at = start;
                return false;
            }

            Went JumpUp(const Vector& by, Vector& at) // function 1096, 826834B8: onto something that is too high for a step
            {
                const Vector start = at;
                Go(at, { 0.0f, 0.0f, Number(u"MaxJumpHeight") - m_step }, m_size);
                const Went went = Step(at, by, m_size, 4.1f);
                if (went == kBlocked)
                {
                    at.x = start.x, at.y = start.y;
                    return went;
                }
                Go(at, { -0.0f, -0.0f, Number(u"MaxJumpHeight") * -1.0f }, m_size);
                const float x = start.x - at.x, y = start.y - at.y;
                return MulAdd(x, x, MulAdd(0.0f, 0.0f, y * y)) < 16.81f ? kBlocked : went;
            }

            uint32_t OnFoot(const Vector& from, const Vector& place) // 82682E18
            {
                Vector size = m_size;
                if (Is(u"bCanCrouch"))
                    size = { Number(u"CrouchRadius"), Number(u"CrouchRadius"), Number(u"CrouchHeight") };
                float stride = Is(u"bJumpCapable") && 128.0f - size.x >= 0.0f ? 128.0f : size.x, least = stride * stride;
                Vector at = from;
                ScriptObject* before = &VolumeOfActor(m, m_state, m_pawn, at);
                Go(at, { 0.0f, 0.0f, (MulAdd(size.z, 0.5f, m_step) + 4.0f) * -1.0f }, size);
                uint32_t how = kOnFoot;
                for (int32_t tries = 100; !IsAt(at, place); tries--)
                {
                    const Vector start = at, left{ place.x - at.x, place.y - at.y, 0.0f };
                    if (Goes(at, place, left, MulAdd(left.x, left.x, left.y * left.y), least, stride, size, how) == kBlocked)
                    {
                        if (!(stride > m_step) || m_last != kOverAnEdge || Is(u"bCanFly") || Is(u"bJumpCapable"))
                            return 0;
                        at = start, stride = m_step, least = m_step * m_step;
                    }
                    if (!Changed(before, at) || tries < 0)
                        return 0;
                }
                return how;
            }

            uint32_t OnCeilings(const Vector& from, const Vector& place) // 82682690
            {
                float stride = Is(u"bJumpCapable") && 128.0f - m_size.x >= 0.0f ? 128.0f : m_size.x;
                const float least = stride * stride;
                Vector at = from;
                ScriptObject* before = &VolumeOfActor(m, m_state, m_pawn, at);
                uint32_t how = kOnFoot;
                for (int32_t tries = 100; !IsAt(at, place); tries--)
                {
                    const Vector left{ place.x - at.x, place.y - at.y, 0.0f };
                    if (Goes(at, place, left, MulAdd(left.y, left.y, left.x * left.x), least, stride, m_size, how) == kBlocked)
                    {
                        if (!(stride > m_step) || m_last != kOverAnEdge || Is(u"bCanFly") || Is(u"bJumpCapable"))
                            return 0;
                        stride = m_step;
                    }
                    if (!Changed(before, at) || tries < 0)
                        return 0;
                }
                return how;
            }

            // One stride, and a jump if need be
            Went Goes(Vector& at, const Vector& place, const Vector& left, float square, float least, float stride, const Vector& size, uint32_t& how)
            {
                Vector by = left;
                float shortest = 8.2f;
                if (!(square < least))
                {
                    const Vector ahead = Direction(left, square);
                    by = { ahead.x * stride, ahead.y * stride, ahead.z * stride }, shortest = 4.1f;
                }
                m_last = Step(at, by, size, shortest);
                if (m_last == kFurther)
                    return kFurther;
                if (Is(u"bCanFly"))
                    throw NotWritten("whether somebody who flies can go straight to a place"); // 82681F98
                if (!Is(u"bJumpCapable"))
                    return kBlocked;
                how |= kByJumping;
                return m_last == kOverAnEdge ? FallTo(place, at) ? kFurther : kBlocked : JumpUp(by, at) == kFurther ? kFurther : kBlocked;
            }

            bool Changed(ScriptObject*& before, const Vector& at) // false if they would not go on where they are now
            {
                ScriptObject* const now = &VolumeOfActor(m, m_state, m_pawn, at);
                if (now == before)
                    return true;
                before = now;
                if (Field<bool>(m, *now, u"bPainCausing") && Field<float>(m, *now, u"DamagePerSec") > 0.0f && !Field<bool>(m, *now, u"bAIShouldIgnorePain")) // function 912, 8267FEF0
                    return false;
                if (!Field<bool>(m, *now, u"bWaterVolume"))
                    return true;
                if (Is(u"bCanSwim"))
                    throw NotWritten("whether somebody who swims can go straight to a place"); // 82682230
                return false;
            }

            ScriptMachine& m;
            EngineState& m_state;
            ScriptObject& m_pawn;
            ScriptObject *m_plain = nullptr, *m_body = nullptr;
            Vector m_size;
            float m_step = 0.0f, m_steepest = 0.0f;
            LineHit m_hit;
            Went m_last = kFurther;
        };
    }

    uint32_t CanWalkTo(ScriptMachine& m, EngineState& state, ScriptObject& pawn, Vector place) // 82680958
    {
        const Vector here = Field<Vector>(m, pawn, u"Location");
        Walk walk(m, state, pawn);
        const float x = place.x - here.x, y = place.y - here.y;
        if (MulAdd(y, y, x * x) > 1440000.0f)
            return 0;
        if (WorldLine(m, state, &pawn, { here.x, here.y, Field<float>(m, pawn, u"BaseEyeHeight") + here.z }, place, {}, kForSight).actor)
            return 0;
        if (TryPlace(m, state, pawn, place, false)) // there is room for them: from there back again
        {
            place = Field<Vector>(m, pawn, u"Location");
            Vector back = here;
            TryPlace(m, state, pawn, back, true);
        }
        return walk.GoTo(place);
    }

    bool SuggestJump(ScriptMachine& m, EngineState& state, ScriptObject& pawn, const Vector& place, const Vector& from, bool falling, Vector& velocity)
    {
        const float x = place.x - from.x, y = place.y - from.y, distance = std::sqrt(MulAdd(y, y, x * x)), rise = place.z - from.z, strength = Field<float>(m, pawn, u"JumpZ");
        if (distance == 0.0f || !(strength > 0.0f))
        {
            velocity = { 0.0f, 0.0f, strength };
            return false;
        }
        const float gravity = Gravity(m, state, pawn), fast = Field<float>(m, pawn, u"GroundSpeed"), part = 1.0f / distance, enough = strength * kLeastJump;
        const auto off = [&](float speed, float up) { velocity = { x * speed * part, y * speed * part, speed * 0.0f * part + up }; };
        float time = distance / fast;
        const float down = time * gravity, first = rise / time - down;
        if (!(first >= enough) && !(rise >= 0.0f)) // down there: a small hop is enough
        {
            const float root = std::sqrt(MulAdd(enough, enough, gravity * rise * 4.0f)), falls = MulAdd(enough, -1.0f, -root) / (gravity * 2.0f);
            off(distance / falls, enough);
            return true;
        }
        float up = first;
        if (first > strength || (falling && MulAdd(down, 2.0f, first) > 0.0f))
        {
            float last = first, by, then;
            do
            {
                if (time + 0.1f == time) // a number this large stays as it is
                    throw ScriptError("a jump so far that the sum of its time never ends");
                time += 0.1f;
                by = 1.0f / time, then = time * gravity, up = MulAdd(by, rise, -then);
                if (falling ? (!(up > last) && up < 0.0f) || !(up <= first) : up > last)
                {
                    off(fast, strength);
                    return false;
                }
                last = up;
            } while (up > strength || (falling && MulAdd(then, 2.0f, first) > 0.0f));
            off(by * distance, up);
            return true;
        }
        off(fast, up);
        return true;
    }

    void RegisterWalking(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.Controller.PointReachable", [&state](NativeCall& call) { // 8259B828
            ScriptObject* const pawn = call.machine.Use(Field<ScriptObject*>(call.machine, *call.self, u"Pawn"));
            call.Return(pawn && CanWalkTo(call.machine, state, *pawn, call.Get<Vector>(0)) != 0);
        });
        machine.Register(u"Engine.Pawn.SuggestJumpVelocity", [&state](NativeCall& call) { // 82597770
            call.Return(SuggestJump(call.machine, state, *call.self, call.Get<Vector>(1), call.Get<Vector>(2), call.Get<bool>(3, false), call.Get<Vector>(0)));
        });
    }
}
