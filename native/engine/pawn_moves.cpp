#include "pawn_moves.h"
#include "teleport.h"
#include "scalar_math.h"

#include <cmath>

namespace Native
{
    namespace
    {
        enum Physics : uint8_t
        {
            kNone = 0,
            kWalking = 1,
            kFalling = 2,
            kSwimming = 3,
            kInterpolating = 7,
            kRigidBody = 10,
        };
        // How a mesh gives the movement of its animations to its actor
        enum RootMotion : uint8_t
        {
            kAccelerates = 1,
            kIgnored = 2,
            kSetsVelocity = 3,
        };
        constexpr float kTiny = 0x1.5798eep-27f;    // 1e-8
        constexpr int32_t kMostParts = 8;           // of one frame
        constexpr float kFloorGap = 0x1.133334p+1f; // 2.15: how far above the ground it stays
        constexpr float kFloorReach = 0x1.333334p+1f; // 2.4: what is looked for further down than a step
        constexpr uint32_t kFloorKinds = kTracePawns | kTraceMovers | kTraceLevel | kTraceVolumes | kTraceOthers | kTraceLevelGeometry | kTraceTerrain;

        bool Is(ScriptMachine& m, ScriptObject& o, const char16_t* cls)
        {
            const DefinitionId id = m.Program().Find(cls);
            return id && m.Program().IsA(m.Use(&o)->type->id, id);
        }
        bool& Flag(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Field<bool>(m, o, name); }
        ScriptObject* ControllerOf(ScriptMachine& m, ScriptObject& pawn) { return m.Use(Field<ScriptObject*>(m, pawn, u"Controller")); }
        bool IsPlayer(ScriptMachine& m, ScriptObject& controller) { return Is(m, controller, u"Engine.PlayerController"); }

        Vector operator-(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        Vector operator*(const Vector& a, float by) { return { a.x * by, a.y * by, a.z * by }; }

        // A direction of length 1; `squared` is the square of its length, whose last digit depends on the order of the sum.
        Vector Unit(const Vector& v, float squared)
        {
            if (squared == 1.0f)
                return v;
            if (squared < kTiny)
                return {};
            return v * float(1.0 / std::sqrt(double(squared)));
        }
        // The same along the ground
        Vector UnitFlat(const Vector& v)
        {
            const float squared = MulAdd(v.x, v.x, v.y * v.y);
            if (squared == 1.0f && v.z == 0.0f)
                return v;
            const Vector flat = squared == 1.0f ? v : Unit({ v.x, v.y, 0.0f }, squared);
            return { flat.x, flat.y, 0.0f };
        }
        float SquareZXY(const Vector& v) { return MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y)); }
        float SquareYXZ(const Vector& v) { return MulAdd(v.y, v.y, MulAdd(v.x, v.x, v.z * v.z)); }

        // What the original turns into a solid body of its own when a pawn walks into it: 827451B8
        void RefuseLoose(ScriptMachine& m, const EngineState& state, const LineHit& hit)
        {
            if (!Flag(m, *hit.actor, u"bWorldGeometry") || !hit.component || !Is(m, *hit.component, u"Engine.StaticMeshComponent"))
                return;
            ScriptObject& c = *hit.component;
            const auto mesh = state.meshes.find(Field<ScriptObject*>(m, c, u"StaticMesh"));
            if (mesh != state.meshes.end() && mesh->second.can_come_loose && !Flag(m, c, u"bNeverBecomeDynamic") && Flag(m, c, u"BlockRigidBody") && !Flag(m, c, u"bDisableAllRigidBody"))
                throw NotWritten("a part of the level that comes loose when a pawn touches it");
        }

        // 82C1C330: a solid body, or one whose bones are; nobody stands on it.
        bool IsLoose(ScriptMachine& m, ScriptObject* actor)
        {
            if (!actor)
                return false;
            if (Field<uint8_t>(m, *actor, u"Physics") == kRigidBody)
                return true;
            ScriptObject* mesh = Is(m, *actor, u"Engine.Pawn") ? Field<ScriptObject*>(m, *actor, u"Mesh") : Is(m, *actor, u"Engine.SkeletalMeshActor") ? Field<ScriptObject*>(m, *actor, u"SkeletalMeshComponent") : nullptr;
            return mesh && Field<ScriptObject*>(m, *mesh, u"PhysicsAssetInstance") && Field<float>(m, *mesh, u"PhysicsWeight") > 0x1.4f8b58p-17f;
        }

        // 82C217D0: the ground below. False if there is none.
        bool FindFloor(ScriptMachine& m, EngineState& state, ScriptObject& pawn, float reach, LineHit& floor)
        {
            const Vector at = Field<Vector>(m, pawn, u"Location");
            floor = {};
            for (const LineHit& one : WorldHits(m, state, &pawn, at, { at.x, at.y, at.z - reach }, ActorExtent(m, pawn), kFloorKinds))
                if (!one.actor || Stops(m, pawn, *one.actor, one.component))
                {
                    floor = one;
                    return true;
                }
            return false;
        }

        // 82C1C3E8
        void Move(ScriptMachine& m, EngineState& state, ScriptObject& pawn, const Vector& way, LineHit& hit, bool trial = false)
        {
            const Rotator turned = Field<Rotator>(m, pawn, u"Rotation");
            MoveActor(m, state, pawn, way, turned, trial ? kMoveTrial : 0u, hit);
        }

        void StandOn(ScriptMachine& m, const EngineState& state, ScriptObject& pawn, const LineHit& floor)
        {
            Field<Vector>(m, pawn, u"Floor") = floor.normal;
            if (floor.actor != Field<ScriptObject*>(m, pawn, u"Base") && !IsLoose(m, floor.actor))
                SetBase(m, state, pawn, floor.actor, floor.normal, nullptr, {}, true);
        }

        // Without the part that leads into a wall
        void TakeAway(Vector& left, const Vector& normal, float into) { left = { left.x - normal.x * into, left.y - normal.y * into, left.z - normal.z * into }; }

        // 82C1DDA8: goes the way of the velocity, up and down steps and along walls. False if there is no ground any more; `seconds` are then left.
        // `trial`: only to see how far it comes; nobody hears of it, and it still stands on what it stood on.
        bool WalkAlong(ScriptMachine& m, EngineState& state, ScriptObject& pawn, float& seconds, bool trial = false)
        {
            constexpr float kLongest = 20.0f, kLeast = 0x1.a36e2ep-14f; // 0.0001
            const float reach = Field<float>(m, pawn, u"MaxStepHeight") + kFloorReach, walkable = Field<float>(m, pawn, u"WalkableFloorZ");
            Vector left = Field<Vector>(m, pawn, u"Velocity") * seconds;
            LineHit hit, floor;
            for (int32_t part = 0; part < kMostParts; part++)
            {
                if (std::fabs(left.x) < kLeast && std::fabs(left.y) < kLeast && std::fabs(left.z) < kLeast)
                    break;
                if (!(double(seconds) > 0.0001))
                    break;
                const auto go = [&] { // at most 20 units at a time; returns which part of what is left
                    const float length = std::sqrt(MulAdd(left.y, left.y, MulAdd(left.z, left.z, left.x * left.x)));
                    const float by = length > kLongest ? kLongest / length : 1.0f;
                    Move(m, state, pawn, left * by, hit, trial);
                    return by;
                };
                const auto went = [&](float by) {
                    const float done = hit.time * by;
                    seconds = LessMul(done, seconds, seconds);
                    left = left - left * done;
                };
                went(go());
                bool found = false;
                if (hit.time < 1.0f && !IsLoose(m, hit.actor))
                {
                    if (!trial && hit.actor && hit.actor != Field<ScriptObject*>(m, pawn, u"Base"))
                        RefuseLoose(m, state, hit);
                    const Vector n = hit.normal;
                    if (!(n.z < walkable) && !(MulAdd(n.z, 0.0f, MulAdd(n.x, left.x, n.y * left.y)) > 0.0f)) // up a slope
                    {
                        const Vector c{ MulSub(n.y, left.z, n.z * left.y), MulSub(n.z, left.x, n.x * left.z), MulSub(n.x, left.y, n.y * left.x) };
                        const Vector along{ MulSub(c.y, n.z, c.z * n.y), MulSub(c.z, n.x, c.x * n.z), MulSub(n.y, c.x, c.y * n.x) };
                        const float length = std::sqrt(MulAdd(left.y, left.y, MulAdd(left.z, left.z, left.x * left.x)));
                        left = Unit(along, MulAdd(along.y, along.y, MulAdd(along.x, along.x, along.z * along.z))) * length;
                    }
                    else
                    {
                        if (std::fabs(left.z) > 0.0f)
                        {
                            const float length = std::sqrt(MulAdd(left.z, left.z, left.y * left.y) + left.x * left.x), squared = left.y * left.y + left.x * left.x;
                            left = (squared == 1.0f ? Vector{ left.x, left.y, 0.0f } : Unit({ left.x, left.y, 0.0f }, squared)) * length;
                        }
                        const bool step = (hit.actor && Flag(m, *hit.actor, u"bCanStepUpOn")) ||
                                          (hit.actor && Is(m, *hit.actor, u"Engine.StaticMeshCollectionActor") && hit.component && Flag(m, *hit.component, u"CanStepUpOn"));
                        if (step)
                        {
                            const Vector before = Field<Vector>(m, pawn, u"Location"), wall = UnitFlat(n);
                            Move(m, state, pawn, { 0.0f, 0.0f, Field<float>(m, pawn, u"MaxStepHeight") }, hit, trial);
                            const float by = go();
                            found = FindFloor(m, state, pawn, reach, floor) && !(floor.normal.z < walkable) && !IsLoose(m, floor.actor);
                            if (found)
                            {
                                went(by);
                                if (hit.time < 1.0f)
                                    TakeAway(left, hit.normal, MulAdd(hit.normal.y, left.y, MulAdd(hit.normal.x, left.x, left.z * hit.normal.z)));
                            }
                            else
                            {
                                PutActor(m, state, pawn, before, true, true);
                                TakeAway(left, wall, MulAdd(wall.x, left.x, MulAdd(wall.z, left.z, wall.y * left.y)));
                            }
                        }
                        else
                        {
                            if (!trial)
                            {
                                PawnHitWall(m, state, pawn, hit);
                                if (Field<uint8_t>(m, pawn, u"Physics") == kFalling)
                                    return false;
                            }
                            hit.normal = UnitFlat(hit.normal);
                            TakeAway(left, hit.normal, MulAdd(hit.normal.x, left.x, MulAdd(hit.normal.z, left.z, hit.normal.y * left.y)));
                        }
                    }
                }
                if (!found && !FindFloor(m, state, pawn, reach, floor))
                    return false;
                float down = floor.time * reach;
                if (!(floor.normal.z < walkable) && !IsLoose(m, floor.actor))
                    down -= kFloorGap;
                else if (MulAdd(floor.normal.x, left.x, MulAdd(floor.normal.z, left.z, floor.normal.y * left.y)) < 0.0f) // too steep: like a wall
                {
                    floor.normal = UnitFlat(floor.normal);
                    TakeAway(left, floor.normal, MulAdd(floor.normal.x, left.x, MulAdd(floor.normal.z, left.z, floor.normal.y * left.y)));
                }
                if (!trial)
                    StandOn(m, state, pawn, floor);
                Move(m, state, pawn, { 0.0f, 0.0f, -down }, floor, trial);
            }
            return true;
        }

        // Function 520: 82C1D8B8. The animations say how far.
        void Walk(ScriptMachine& m, EngineState& state, ScriptObject& pawn, float seconds, int32_t turn)
        {
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, pawn, u"Mesh"));
            if (!mesh)
                throw ScriptError("a pawn without a mesh walks");
            BoneAtom& delta = Field<BoneAtom>(m, *mesh, u"RootMotionDelta");
            const Vector way = Field<uint8_t>(m, *mesh, u"RootMotionMode") == kSetsVelocity ? delta.place : Vector{};
            delta.place = {};

            const Vector start = Field<Vector>(m, pawn, u"Location");
            Vector &velocity = Field<Vector>(m, pawn, u"Velocity"), &acceleration = Field<Vector>(m, pawn, u"Acceleration");
            const bool moves = double(seconds) > 1e-8;
            if (moves)
            {
                const float per = 1.0f / seconds;
                const Vector before = velocity;
                velocity = { way.x * per, way.y * per, 0.0f };
                acceleration = (velocity - before) * per;
            }
            else
                velocity = acceleration = {};

            constexpr float kLeast = 0x1.a36e2ep-14f;
            float left = seconds;
            bool stands = true;
            if (!(std::fabs(velocity.x) < kLeast && std::fabs(velocity.y) < kLeast && std::fabs(velocity.z) < kLeast))
                stands = WalkAlong(m, state, pawn, left);
            else
            {
                const float reach = Field<float>(m, pawn, u"MaxStepHeight") + kFloorReach;
                LineHit floor;
                stands = FindFloor(m, state, pawn, reach, floor);
                if (stands)
                {
                    float down = floor.time * reach;
                    stands = !(floor.normal.z < Field<float>(m, pawn, u"WalkableFloorZ"));
                    if (stands)
                        down -= kFloorGap;
                    StandOn(m, state, pawn, floor);
                    Move(m, state, pawn, { 0.0f, 0.0f, -down }, floor);
                }
            }
            if (!stands)
            {
                velocity.z = 0.0f;
                SetPhysics(m, state, pawn, kFalling);
                m.Event(pawn, u"Falling");
                StartPawnPhysics(m, state, pawn, left, turn + 1);
                return;
            }
            velocity = moves ? (Field<Vector>(m, pawn, u"Location") - start) * (1.0f / seconds) : Vector{};
            velocity.z = 0.0f;
        }

        // 8268F070: whether there would be room for the pawn if it crouched. Then it wants to.
        bool CouldCrouch(ScriptMachine& m, EngineState& state, ScriptObject& pawn, const Vector& from, const Vector& to, ScriptObject* wall)
        {
            if (!Flag(m, pawn, u"bCanCrouch"))
                return false;
            const float height = Field<float>(m, pawn, u"CrouchHeight"), radius = Field<float>(m, pawn, u"CrouchRadius");
            const float lower = height - Field<float>(m, *m.Use(Field<ScriptObject*>(m, pawn, u"CylinderComponent")), u"CollisionHeight");
            const uint32_t kinds = wall && !Flag(m, *wall, u"bWorldGeometry") ? kFloorKinds | 0x40 : kFloorKinds & ~uint32_t(kTracePawns | kTraceVolumes | kTraceOthers);
            const Vector a{ from.x, from.y, from.z + lower }, b{ to.x, to.y, to.z + lower };
            if (WorldLine(m, state, &pawn, a, b, {}, kinds | kTraceStopAtAnyHit).actor || WorldLine(m, state, &pawn, a, b, { radius, radius, height }, kinds).time != 1.0f)
                return false;
            Flag(m, pawn, u"bWantsToCrouch") = Flag(m, pawn, u"bTryToUncrouch") = true;
            Field<float>(m, pawn, u"UncrouchTime") = 0.5f;
            return true;
        }

        // 8249D560: a place that moves with an actor
        Vector PlaceOf(ScriptMachine& m, const Members& place)
        {
            ScriptObject* const base = m.Use(place.Get<ScriptObject*>(u"Base"));
            const Vector p = place.Get<Vector>(u"Position");
            if (!base)
                return p;
            const Vector at = Field<Vector>(m, *base, u"Location");
            const Rotator turned = Field<Rotator>(m, *base, u"Rotation");
            Vector &known = place.Get<Vector>(u"CachedBaseLocation"), &result = place.Get<Vector>(u"CachedTransPosition");
            Rotator& known_turn = place.Get<Rotator>(u"CachedBaseRotation");
            if (known.x == at.x && known.y == at.y && known.z == at.z && known_turn == turned)
                return result;
            known = at, known_turn = turned;
            const Matrix t = Matrix::FromRotationAndOrigin(turned, {});
            result = { at.x + (MulAdd(t.m[0][0], p.x, MulAdd(t.m[2][0], p.z, t.m[1][0] * p.y)) + t.m[3][0]), at.y + (MulAdd(t.m[1][1], p.y, MulAdd(t.m[0][1], p.x, t.m[2][1] * p.z)) + t.m[3][1]),
                       at.z + (MulAdd(t.m[1][2], p.y, MulAdd(t.m[0][2], p.x, t.m[2][2] * p.z)) + t.m[3][2]) };
            return result;
        }

        // 82690860: what gravity and the pawn itself make of its speed
        Vector FallVelocity(ScriptMachine& m, ScriptObject& pawn, const Vector& velocity, const Vector& acceleration, float seconds)
        {
            ScriptObject* const volume = m.Use(Field<ScriptObject*>(m, pawn, u"PhysicsVolume")); // function 540, 82693110
            if (!volume)
                throw ScriptError("a pawn that falls outside of all volumes");
            if (Flag(m, *volume, u"bWaterVolume"))
                throw NotWritten("falling into water");
            return { velocity.x * 1.0f + acceleration.x * 1.0f * seconds, velocity.y * 1.0f + acceleration.y * 1.0f * seconds, velocity.z * 1.0f + acceleration.z * 1.0f * seconds };
        }

        // 826922E8: along what it hit, but not up it faster than it would have risen
        Vector SlideWay(const Vector& way, const LineHit& hit)
        {
            const float left = 1.0f - hit.time;
            const Vector& n = hit.normal;
            const float into = MulAdd(n.z, way.z, MulAdd(n.x, way.x, n.y * way.y));
            Vector aside{ (way.x - n.x * into) * left, (way.y - n.y * into) * left, (way.z - n.z * into) * left };
            if (aside.z > 0.0f)
                if (const float most = way.z * left; aside.z - most >= 0.0f)
                    aside.z = most;
            return aside;
        }

        // 82690950 up to its loop: what the pawn's own movement does in the air. Returns the greatest speed along the ground, 0 if it does not matter.
        float SteerInAir(ScriptMachine& m, EngineState& state, ScriptObject& pawn, float seconds)
        {
            Vector& acceleration = Field<Vector>(m, pawn, u"Acceleration");
            const Vector velocity = Field<Vector>(m, pawn, u"Velocity");
            const float rate = Field<float>(m, pawn, u"AccelRate");
            float control = Field<float>(m, pawn, u"AirControl");
            constexpr float kSome = 0x1.99999ap-5f; // 0.05
            if (control > kSome)
            {
                const Vector direction = Unit(acceleration, SquareZXY(acceleration));
                const float by = rate * control;
                const Vector way{ (velocity.x + direction.x * by) * seconds, (velocity.y + direction.y * by) * seconds, 0.0f };
                if (way.x != 0.0f || way.y != 0.0f)
                {
                    Vector at = Field<Vector>(m, pawn, u"Location");
                    if (ScriptObject* c = Field<ScriptObject*>(m, pawn, u"CollisionComponent"))
                        at = at + Field<Vector>(m, *c, u"Translation");
                    ScriptObject& cylinder = *m.Use(Field<ScriptObject*>(m, pawn, u"CylinderComponent"));
                    const float radius = Field<float>(m, cylinder, u"CollisionRadius");
                    if (WorldLine(m, state, &pawn, at, { at.x + way.x, at.y + way.y, at.z }, { radius, radius, Field<float>(m, cylinder, u"CollisionHeight") }, 8838).actor)
                        control = 0.0f;
                }
            }
            float most = 0.0f;
            if (Flag(m, pawn, u"bLimitFallAccel"))
            {
                float limit = rate * control;
                const float speed = std::sqrt(MulAdd(velocity.x, velocity.x, velocity.y * velocity.y));
                if (speed < 10.0f && control > 0.0f)
                    limit = (10.0f - speed) / seconds + limit;
                else if (!(speed < Field<float>(m, pawn, u"GroundSpeed")))
                {
                    if (control > kSome)
                        most = speed;
                    else
                        limit = 1.0f;
                }
                if (const float squared = SquareZXY(acceleration); squared > limit * limit)
                    acceleration = Unit(acceleration, squared) * limit;
            }
            return most;
        }

        // 82690950 from its start to 82690B80: the animations may say how fast it falls. True if they do.
        bool FallByAnimation(ScriptMachine& m, ScriptObject& pawn, float seconds)
        {
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, pawn, u"Mesh"));
            if (!mesh || Field<uint8_t>(m, *mesh, u"PreviousRMM") == kIgnored || Flag(m, pawn, u"bForceRegularVelocity"))
                return false;
            const uint8_t mode = Field<uint8_t>(m, *mesh, u"RootMotionMode");
            if (mode != kAccelerates && mode != kSetsVelocity)
                return false;
            Vector &velocity = Field<Vector>(m, pawn, u"Velocity"), &forced = Field<Vector>(m, pawn, u"RMVelocity");
            if (Flag(m, pawn, u"bForceRMVelocity"))
            {
                velocity = forced;
                return true;
            }
            BoneAtom& delta = Field<BoneAtom>(m, *mesh, u"RootMotionDelta");
            if (mode == kSetsVelocity)
            {
                const float per = 1.0f / seconds;
                velocity = forced = { delta.place.x * per, delta.place.y * per, velocity.z };
                Field<Vector>(m, pawn, u"Acceleration") = {};
            }
            delta.place = {};
            return true;
        }

        // Function 516: 82690950. The functions 1024, 1028, 1032 and 1044 of the controllers do nothing.
        void Fall(ScriptMachine& m, EngineState& state, ScriptObject& pawn, float seconds, int32_t turn)
        {
            constexpr float kLongest = 0x1.99999ap-5f; // 0.05 seconds
            const bool animated = FallByAnimation(m, pawn, seconds);
            Vector &velocity = Field<Vector>(m, pawn, u"Velocity"), &acceleration = Field<Vector>(m, pawn, u"Acceleration"), &location = Field<Vector>(m, pawn, u"Location");
            const uint8_t& physics = Field<uint8_t>(m, pawn, u"Physics");
            bool &gone = Flag(m, pawn, u"bDeleteMe"), &teleported = Flag(m, pawn, u"bJustTeleported");
            const Vector wanted = acceleration;
            acceleration.z = 0.0f;
            const float most = animated ? 0.0f : SteerInAir(m, state, pawn, seconds);
            const float walkable = Field<float>(m, pawn, u"WalkableFloorZ");

            float left = seconds;
            while (left > 0.0f && turn < kMostParts)
            {
                turn++;
                float step = left;
                if (left > kLongest)
                    step = kLongest - left * 0.5f >= 0.0f ? left * 0.5f : kLongest;
                left -= step;
                teleported = false;
                const Vector start = location;
                Vector before = velocity;
                const float before_z = before.z; // the original keeps the old one of these when it hits something
                velocity = FallVelocity(m, pawn, before, { acceleration.x, acceleration.y, acceleration.z + Gravity(m, state, pawn) }, step);
                if (ScriptObject* controller = ControllerOf(m, pawn); controller && Flag(m, *controller, u"bNotifyApex") && !(velocity.z > 0.0f))
                {
                    teleported = true;
                    Flag(m, *controller, u"bNotifyApex") = false;
                    m.Event(*controller, u"NotifyJumpApex");
                }
                if (most != 0.0f)
                    if (const float squared = MulAdd(velocity.x, velocity.x, velocity.y * velocity.y); squared > most * most)
                    {
                        const Vector direction = Unit({ velocity.x, velocity.y, 0.0f }, squared);
                        velocity = { direction.x * most, direction.y * most, velocity.z };
                    }
                const Vector stream = Field<Vector>(m, *m.Use(Field<ScriptObject*>(m, pawn, u"PhysicsVolume")), u"ZoneVelocity"); // function 908
                const Vector way = (stream + velocity) * step;
                LineHit hit;
                const auto move = [&](const Vector& by, uint32_t flags) {
                    const Rotator turned = Field<Rotator>(m, pawn, u"Rotation");
                    MoveActor(m, state, pawn, by, turned, flags, hit);
                };
                const auto speed = [&](float time) { return (location - start) * (1.0f / time); };
                move(way, kMoveForMaterial);
                if (gone)
                    return;
                if (physics == kSwimming) // 82692378
                    throw NotWritten("falling into water");
                if (hit.time < 1.0f)
                {
                    if (hit.actor && Is(m, *hit.actor, u"Engine.Pawn") && way.z > 0.0f && hit.time == 0.0f && hit.normal.z == 1.0f)
                        m.Event(pawn, u"StuckOnPawn", hit.actor);
                    if (!(hit.normal.z < walkable))
                    {
                        if (!teleported && hit.time > 0x1.99999ap-4f && hit.time * step > 0x1.89374cp-9f)
                            velocity = speed(hit.time * step);
                        PawnLands(m, state, pawn, hit.normal, hit.actor, MulAdd(1.0f - hit.time, step, left), turn);
                        return;
                    }
                    PawnHitWall(m, state, pawn, hit);
                    if (gone || physics != kFalling)
                        return;
                    Vector aside = SlideWay(way, hit);
                    const Vector first = hit.normal;
                    if (!(MulAdd(aside.x, way.x, MulAdd(aside.z, way.z, aside.y * way.y)) < 0.0f))
                    {
                        move(aside, 0);
                        if (hit.time < 1.0f)
                        {
                            if (!(hit.normal.z < walkable))
                                return PawnLands(m, state, pawn, hit.normal, hit.actor, 0.0f, turn);
                            PawnHitWall(m, state, pawn, hit);
                            if (gone || physics != kFalling)
                                return;
                            AlongTwoWalls(Unit(way, SquareYXZ(way)), aside, hit.normal, first, hit.time);
                            const bool ditch = first.z > 0.0f && hit.normal.z > 0.0f && aside.z == 0.0f && MulAdd(first.x, hit.normal.x, MulAdd(first.z, hit.normal.z, hit.normal.y * first.y)) < 0.0f;
                            move(aside, 0);
                            if (ditch || !(hit.normal.z < walkable))
                                return PawnLands(m, state, pawn, hit.normal, hit.actor, 0.0f, turn);
                        }
                    }
                    before = speed(step), before.z = before_z;
                }
                if (animated || teleported || physics == kNone)
                    continue;
                velocity = speed(step);
                if (velocity.z < before.z || !(before.z < 0.0f))
                    velocity = velocity * 2.0f - before;
                const float limit = Field<float>(m, *m.Use(Field<ScriptObject*>(m, pawn, u"PhysicsVolume")), u"TerminalVelocity"); // function 296, 82689AF8
                if (MulAdd(velocity.x, velocity.x, MulAdd(velocity.y, velocity.y, velocity.z * velocity.z)) > limit * limit)
                    velocity = Unit(velocity, SquareZXY(velocity)) * limit;
            }
            acceleration = wanted;
        }

        // 824A6C70: what falls below the level or leaves the world
        void CheckInWorld(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            ScriptObject& info = LevelInfo(m, state);
            float lowest = Field<float>(m, info, u"KillZ");
            if (Flag(m, info, u"bSoftKillZ") && Field<uint8_t>(m, actor, u"Physics") == kFalling)
                lowest -= Field<float>(m, info, u"SoftKill");
            if (Field<Vector>(m, actor, u"Location").z < lowest)
                return m.Tell(actor, u"FellOutOfWorld", Field<ScriptObject*>(m, info, u"KillZDamageType"));
            ScriptObject* const c = m.Use(Field<ScriptObject*>(m, actor, u"CollisionComponent"));
            if (!c || !Flag(m, *c, u"bAttached"))
                return;
            constexpr float kEnd = 262144.0f;
            const Members bounds = Inside(m, *c, u"Bounds");
            const Vector at = bounds.Get<Vector>(u"Origin"), size = bounds.Get<Vector>(u"BoxExtent"), low = at - size, high = at + size;
            if (!(low.x < -kEnd || low.y < -kEnd || low.z < -kEnd || high.x > kEnd || high.y > kEnd || high.z > kEnd))
                return;
            m.Event(actor, u"OutsideWorldBounds");
            SetCollision(m, state, actor, false, false, Flag(m, actor, u"bIgnoreEncroachers"));
            SetPhysics(m, state, actor, kNone);
        }
    }

    void StartPawnPhysics(ScriptMachine& m, EngineState& state, ScriptObject& pawn, float seconds, int32_t turn)
    {
        if (seconds < 0x1.3a92a4p-12f || turn >= kMostParts) // 0.0003
            return;
        switch (Field<uint8_t>(m, pawn, u"Physics"))
        {
        case kNone: return;
        case kWalking: return Walk(m, state, pawn, seconds, turn);
        case kFalling: return Fall(m, state, pawn, seconds, turn);
        case kInterpolating: return Interpolate(m, state, pawn, seconds);
        case 5: case 6: case 13: return SetPhysics(m, state, pawn, kNone);
        default: throw NotWritten("a pawn that swims, flies, climbs or is a solid body");
        }
    }

    bool HasGround(ScriptMachine& m, EngineState& state, ScriptObject& pawn, float reach)
    {
        LineHit floor;
        return FindFloor(m, state, pawn, reach, floor);
    }

    void TryWalking(ScriptMachine& m, EngineState& state, ScriptObject& pawn, float seconds)
    {
        Vector& wish = Field<Vector>(m, pawn, u"MoveVelocity");
        const float squared = MulAdd(wish.y, wish.y, wish.x * wish.x);
        if (!(double(squared) > 0.0001))
            return;
        const Vector before = Field<Vector>(m, pawn, u"Location"), velocity = Field<Vector>(m, pawn, u"Velocity");
        const float speed = std::sqrt(squared), inverse = 1.0f / speed;
        float way = speed * seconds;
        if (Field<bool>(m, pawn, u"bNormalizedMoveVelocity"))
            way *= 200.0f;
        way = way - 5.0f >= 0.0f ? way : 5.0f;
        Field<Vector>(m, pawn, u"Velocity") = { inverse * way * wish.x, wish.y * inverse * way, 0.0f };
        float left = 1.0f;
        const bool stands = WalkAlong(m, state, pawn, left, true);
        const Vector moved = Field<Vector>(m, pawn, u"Location") - before;
        PutAt(m, state, pawn, before);
        Field<Vector>(m, pawn, u"Velocity") = velocity;
        if (!stands)
            return;
        const float x = moved.x * moved.x, y = moved.y * moved.y;
        if (std::sqrt(MulAdd(moved.z, moved.z, y) + x) / way < 0.25f)
        {
            wish = {};
            return;
        }
        const float along = std::sqrt(y + x);
        if (double(along) > 0.0001)
            wish = { 1.0f / along * moved.x * speed, 1.0f / along * moved.y * speed, 0.0f };
    }

    void PerformPawnPhysics(ScriptMachine& m, EngineState& state, ScriptObject& pawn, float seconds)
    {
        const uint8_t& physics = Field<uint8_t>(m, pawn, u"Physics");
        CheckInWorld(m, state, pawn);
        if (Flag(m, pawn, u"bDeleteMe"))
            return;
        if (!Field<ScriptObject*>(m, pawn, u"PhysicsVolume"))
            AfterMove(m, state, pawn);
        if (Flag(m, pawn, u"bIsCrouched") || (physics == kWalking && Flag(m, pawn, u"bWantsToCrouch") && Flag(m, pawn, u"bCanCrouch"))) // functions 1172 and 1176
            throw NotWritten("a pawn that crouches");
        StartPawnPhysics(m, state, pawn, seconds, 0);
        Flag(m, pawn, u"bSimulateGravity") = physics == kWalking || physics == kFalling;
        ScriptObject* const controller = ControllerOf(m, pawn);
        if (controller)
            Field<float>(m, *controller, u"MoveTimer") -= seconds;
        float& average = Field<float>(m, pawn, u"AvgPhysicsTime");
        average = MulAdd(seconds, 0x1.99999ap-3f, average * 0x1.99999ap-1f);
        TellOfTouch(m, pawn);
    }

    void PawnHitWall(ScriptMachine& m, EngineState& state, ScriptObject& pawn, const LineHit& hit)
    {
        ScriptObject* const wall = m.Use(hit.actor);
        if (!wall)
            return;
        RefuseLoose(m, state, hit);
        if (Is(m, *wall, u"Engine.PortalTeleporter")) // 826B7DE0
            throw NotWritten("walking through a portal");
        const uint8_t& physics = Field<uint8_t>(m, pawn, u"Physics");
        ScriptObject* controller = ControllerOf(m, pawn);
        if (Is(m, *wall, u"Engine.Pawn")) // only what drives something else can do more here
            return;
        Vector normal = hit.normal;
        // True if the controller changed the velocity.
        const auto tell_falling = [&](ScriptObject& to) {
            const Vector before = Field<Vector>(m, pawn, u"Velocity");
            m.Tell(to, u"NotifyFallingHitWall", normal, wall);
            const Vector now = Field<Vector>(m, pawn, u"Velocity");
            if (before.x != now.x || before.y != now.y || before.z != now.z)
                Flag(m, pawn, u"bJustTeleported") = true;
        };
        if (!Flag(m, pawn, u"bDirectHitWall") && controller)
        {
            Vector way = Field<Vector>(m, pawn, u"Velocity");
            if (Field<ScriptObject*>(m, *controller, u"Pawn") && Is(m, *controller, u"Engine.AIController")) // function 1016: 82547D28, 82547D48
                way = PlaceOf(m, Inside(m, *controller, u"DestinationPosition")) - Field<Vector>(m, *m.Use(Field<ScriptObject*>(m, *controller, u"Pawn")), u"Location");
            Vector direction = Unit(way, SquareYXZ(way));
            if (physics == kWalking)
                normal = UnitFlat({ normal.x, normal.y, 0.0f }), direction = UnitFlat({ direction.x, direction.y, 0.0f });
            if (Field<float>(m, *controller, u"MinHitWall") < MulAdd(normal.y, direction.y, MulAdd(normal.x, direction.x, direction.z * normal.z)))
            {
                if (Flag(m, *controller, u"bNotifyFallingHitWall") && physics == kFalling)
                    tell_falling(*controller);
                return;
            }
            if (m.AskWith(*controller, u"NotifyHitWall", normal, wall))
                return;
            controller = ControllerOf(m, pawn);
            if (physics == kFalling)
            {
                if (controller && Flag(m, *controller, u"bNotifyFallingHitWall"))
                    tell_falling(*controller);
            }
            else
            {
                if (physics == kWalking && (!controller || !IsPlayer(m, *controller)) && Flag(m, pawn, u"bCanCrouch") && !Flag(m, pawn, u"bIsCrouched")) // function 732
                {
                    const float radius = Field<float>(m, *m.Use(Field<ScriptObject*>(m, pawn, u"CylinderComponent")), u"CollisionRadius");
                    const auto fits = [&] {
                        const Vector at = Field<Vector>(m, pawn, u"Location");
                        return CouldCrouch(m, state, pawn, at, direction * radius + at, wall);
                    };
                    if (fits())
                        return;
                    LineHit below;
                    Move(m, state, pawn, { 0.0f, 0.0f, Field<float>(m, pawn, u"MaxStepHeight") * -1.0f }, below);
                    if (fits())
                        return;
                }
                controller = ControllerOf(m, pawn);
                if (controller && !IsPlayer(m, *controller) && Flag(m, *wall, u"bWorldGeometry")) // function 956: 82547640
                    throw NotWritten("a character that walks into a wall");
            }
        }
        m.Tell(pawn, u"HitWall", normal, wall, hit.component);
    }

    void PawnLands(ScriptMachine& m, EngineState& state, ScriptObject& pawn, const Vector& where, ScriptObject* floor, float seconds, int32_t turn)
    {
        const Vector normal = where;
        const auto random = [&] { return float(m.random.Next()) * 0x1.0002p-15f; };
        Vector& velocity = Field<Vector>(m, pawn, u"Velocity");
        int32_t& failed = Field<int32_t>(m, pawn, u"FailedLandingCount");
        const Vector at = Field<Vector>(m, pawn, u"Location");
        Vector from = at;
        if (ScriptObject* c = Field<ScriptObject*>(m, pawn, u"CollisionComponent"))
            from = from + Field<Vector>(m, *c, u"Translation");
        const float height = Field<float>(m, *m.Use(Field<ScriptObject*>(m, pawn, u"CylinderComponent")), u"CollisionHeight");
        const float down = MulAdd(height, 0x1.99999ap-3f, Field<float>(m, pawn, u"LedgeCheckThreshold") * 2.0f);
        if (WorldLine(m, state, &pawn, from, { from.x, from.y, from.z - down }, ActorExtent(m, pawn) * 0x1.ccccccp-1f, 8927).time == 1.0f)
        {
            // Nothing holds it: only its edge met something. It is put where there is room, with a push.
            Vector place = at;
            if (FindSpot(m, state, ActorExtent(m, pawn) * 0x1.19999ap+0f, place, Flag(m, pawn, u"bCollideComplex")) && (place.x != at.x || place.y != at.y || place.z != at.z))
            {
                PutActor(m, state, pawn, place, false, false);
                const float ground = Field<float>(m, pawn, u"GroundSpeed");
                velocity.x = MulAdd((random() - 0.5f) * ground, 0x1.99999ap-3f, velocity.x);
                velocity.y = MulAdd((random() - 0.5f) * ground, 0x1.99999ap-3f, velocity.y);
                failed++;
                if (failed > 300)
                    throw NotWritten("a pawn that dies because it cannot land");
                if (failed >= 150 && failed % 50 == 0)
                    velocity.z = Field<float>(m, pawn, u"JumpZ") - 1.0f >= 0.0f ? Field<float>(m, pawn, u"JumpZ") : 1.0f;
                return;
            }
        }
        failed = 0;
        Field<Vector>(m, pawn, u"Floor") = normal;
        if (ScriptObject* controller = ControllerOf(m, pawn); !controller || !m.AskWith(*controller, u"NotifyLanded", normal, floor))
            m.Tell(pawn, u"Landed", normal, floor);
        const uint8_t& physics = Field<uint8_t>(m, pawn, u"Physics");
        if (physics == kFalling) // function 1168, 826907F8
            SetPhysics(m, state, pawn, Field<int32_t>(m, pawn, u"Health") > 0 ? Field<uint8_t>(m, pawn, u"WalkingPhysics") : uint8_t(kNone), floor, normal);
        if (physics == kWalking)
        {
            Vector& acceleration = Field<Vector>(m, pawn, u"Acceleration");
            acceleration = Unit(acceleration, SquareZXY(acceleration));
        }
        StartPawnPhysics(m, state, pawn, seconds, turn);
        if (ScriptObject* controller = ControllerOf(m, pawn); controller && Flag(m, *controller, u"bNotifyPostLanded"))
            m.Event(*controller, u"NotifyPostLanded");
    }
}
