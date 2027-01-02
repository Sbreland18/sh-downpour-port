// Actors that are made, put somewhere else, turn, or go.

#include "begin_play.h"
#include "components.h"
#include "game_begins.h"
#include "graded_sounds.h"
#include "level_steps.h"
#include "map_marks.h"
#include "marks.h"
#include "menu_water.h"
#include "newcomers.h"
#include "pawn_moves.h"
#include "pickups.h"
#include "scalar_math.h"
#include "solid_bodies.h"
#include "volumes.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>

namespace Native
{
    namespace
    {
        bool Is(ScriptMachine& m, ScriptObject& o, const KnownWord& cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }

        ScriptObject* World(EngineState& state) { return state.levels.empty() || state.levels[0].actors.empty() ? nullptr : state.levels[0].actors[0]; }

        bool Fixed(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            ScriptObject* world = World(state);
            return (Field<bool>(m, actor, u"bStatic") || !Field<bool>(m, actor, u"bMovable")) && world && Field<bool>(m, *world, u"bBegunPlay");
        }

        // 825FDF98: the volume whose gravity and fluid count for an actor. `touching`: only those that it is known to touch
        ScriptObject* VolumeOf(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& at, bool touching)
        {
            ScriptObject* world = World(state);
            ScriptObject* everywhere = &Everywhere(m, state, world ? *world : throw NotWritten("an actor without a world"));
            ScriptObject* base = Field<ScriptObject*>(m, actor, u"Base");
            const bool collides = Field<bool>(m, actor, u"bCollideActors");
            if (base && (Field<ScriptObject*>(m, actor, u"BaseSkelComponent") || (!collides && !Field<bool>(m, actor, u"bCollideWorld") && state.playing)))
            {
                ScriptObject* of_base = Field<ScriptObject*>(m, *base, u"PhysicsVolume");
                return of_base ? of_base : everywhere;
            }
            if (!collides && !Field<bool>(m, actor, u"bCollideWorld") && state.playing)
                return everywhere;
            ScriptObject* found = everywhere;
            const auto matters_more = [&](ScriptObject& volume) { return Field<int32_t>(m, volume, u"Priority") > Field<int32_t>(m, *found, u"Priority"); };
            if (touching)
            {
                const ScriptArray& all = Field<ScriptArray>(m, actor, u"Touching");
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* const o = m.Use(reinterpret_cast<ScriptObject**>(all.data)[i]); o && Is(m, *o, u"Engine.PhysicsVolume") && matters_more(*o))
                        if (Field<bool>(m, *o, u"bPhysicsOnContact") || IsInVolume(m, state, *o, at))
                            found = o;
                return found;
            }
            return &VolumeAt(m, state, at);
        }
    }

    ScriptObject& VolumeAt(ScriptMachine& m, EngineState& state, const Vector& at) // 825FDEC8 and what follows it everywhere
    {
        ScriptObject* const world = World(state);
        ScriptObject* found = &Everywhere(m, state, world ? *world : throw NotWritten("a place without a world"));
        for (const LineHit& hit : WorldPlaces(m, state, at, {}, kTracePhysicsVolumes))
            if (hit.actor && Field<int32_t>(m, *hit.actor, u"Priority") > Field<int32_t>(m, *found, u"Priority"))
                found = hit.actor;
        return *found;
    }
    ScriptObject& VolumeOfActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& at) { return *VolumeOf(m, state, actor, at, false); }

    bool TryPlace(ScriptMachine& m, EngineState& state, ScriptObject& actor, Vector to, bool anywhere)
    {
        if (Fixed(m, state, actor))
            return false;
        if (Field<Vector>(m, actor, u"Location") == to)
            return true;
        ScriptObject* const world = World(state);
        const auto is = [&](const char16_t* flag) { return Field<bool>(m, actor, flag); };
        if (!anywhere && (is(u"bCollideWorld") || (is(u"bCollideWhenPlacing") && !(world && Field<uint8_t>(m, *world, u"NetMode") == 3))) && !FindSpot(m, state, ActorExtent(m, actor), to, is(u"bCollideComplex")))
            return false;
        Field<Vector>(m, actor, u"Location") = to;
        AfterMove(m, state, actor, true);
        return true;
    }

    ScriptObject& Everywhere(ScriptMachine& m, EngineState& state, ScriptObject& world)
    {
        ScriptObject*& volume = Field<ScriptObject*>(m, world, u"PhysicsVolume");
        if (!volume)
        {
            const DefinitionId cls = m.Program().Find(u"Engine.DefaultPhysicsVolume");
            volume = MakeActor(m, state, m.World().Refer(cls.package, cls.object), nullptr, {}, {}, {}, nullptr, false, nullptr);
            if (!volume)
                throw ScriptError("a world without its volume");
            Field<int32_t>(m, *volume, u"Priority") = -1000000;
            Field<bool>(m, *volume, u"bNoDelete") = true;
        }
        return *m.Use(volume);
    }

    void FollowActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, bool later)
    {
        MarkActor(m, state, actor, Change::Place);
        if (later && Is(m, actor, u"Engine.SkeletalMeshActor")) // 8271BB58: with solid bodies all of it waits
            if (ScriptObject* const mesh = Field<ScriptObject*>(m, actor, u"SkeletalMeshComponent"); mesh && Field<bool>(m, *mesh, u"bHasPhysicsAssetInstance") && !Field<bool>(m, *mesh, u"bEnableClothSimulation"))
                return;
        if (!Field<bool>(m, actor, u"bDeleteMe") && !actor.pending_kill && !actor.is_template)
            UpdateActorComponents(m, state, actor, later);
    }

    // Function 472: 825FBDB0, 825FBEC0
    void AfterMove(ScriptMachine& m, EngineState& state, ScriptObject& actor, bool quiet, bool everywhere)
    {
        if (Is(m, actor, u"Engine.WorldInfo") || Is(m, actor, u"Engine.ProcBuilding"))
            return;
        if (Field<bool>(m, actor, u"bDeleteMe"))
            return;
        const Vector at = Field<Vector>(m, actor, u"Location");
        ScriptObject*& current = Field<ScriptObject*>(m, actor, u"PhysicsVolume");
        if (Is(m, actor, u"Engine.PhysicsVolume"))
        {
            current = &actor;
            return;
        }
        const bool touching = Field<bool>(m, actor, u"bCollideActors") && !quiet && !everywhere;
        ScriptObject* now = VolumeOf(m, state, actor, at, touching);
        if (Is(m, actor, u"Engine.Pawn")) // 825FBED8: where its feet are and where its head is
        {
            ScriptObject* head = VolumeOf(m, state, actor, { at.x, at.y, at.z + Field<float>(m, actor, u"BaseEyeHeight") }, touching);
            if (quiet)
            {
                current = now, Field<ScriptObject*>(m, actor, u"HeadVolume") = head;
                return;
            }
            ScriptObject*& controller = Field<ScriptObject*>(m, actor, u"Controller");
            if (ScriptObject* before = current; now != before)
            {
                if (before)
                {
                    m.Event(*before, u"PawnLeavingVolume", &actor);
                    m.Event(actor, u"PhysicsVolumeChange", now);
                }
                if (controller)
                    m.Event(*controller, u"NotifyPhysicsVolumeChange", now);
                current = now;
                m.Event(*now, u"PawnEnteredVolume", &actor);
            }
            ScriptObject*& of_head = Field<ScriptObject*>(m, actor, u"HeadVolume");
            if (head != of_head)
            {
                if (!controller || !m.Ask(*controller, u"NotifyHeadVolumeChange", head))
                    m.Event(actor, u"HeadVolumeChange", head);
                of_head = head;
            }
            return;
        }
        if (now == current)
            return;
        if (quiet)
        {
            current = now;
            return;
        }
        if (current)
        {
            m.Event(*current, u"ActorLeavingVolume", &actor);
            m.Event(actor, u"PhysicsVolumeChange", now);
        }
        current = now;
        m.Event(*now, u"ActorEnteredVolume", &actor);
    }

    bool PutActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& wanted, bool anywhere, bool carried)
    {
        if (Fixed(m, state, actor))
            return false;
        const Vector from = Field<Vector>(m, actor, u"Location");
        Vector to = wanted;
        ScriptObject* world = World(state);
        const auto is = [&](const char16_t* flag) { return Field<bool>(m, actor, flag); };
        bool fits = anywhere || !(is(u"bCollideWorld") || (is(u"bCollideWhenPlacing") && !(world && Field<uint8_t>(m, *world, u"NetMode") == 3))) ||
                    FindSpot(m, state, ActorExtent(m, actor), to, is(u"bCollideComplex"));
        if (fits && !anywhere && !is(u"bNoEncroachCheck"))
            fits = !Encroaches(m, state, actor, to, Field<Rotator>(m, actor, u"Rotation"), false);
        // It may be there already because it pushed others away. If a script moved it somewhere else meanwhile, that counts.
        if (!(Field<Vector>(m, actor, u"Location") == from) && !Pushes(m, actor))
            return fits;
        if (fits)
        {
            Field<bool>(m, actor, u"bJustTeleported") = true;
            if (!carried)
                SetBase(m, state, actor, nullptr, { 0.0f, 0.0f, 1.0f }, nullptr, {}, true);
            for (int32_t i = 0; i < Field<ScriptArray>(m, actor, u"Attached").count; i++)
                if (ScriptObject* o = reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, actor, u"Attached").data)[i])
                {
                    const Vector at = Field<Vector>(m, *o, u"Location");
                    PutActor(m, state, *o, { at.x + to.x - from.x, at.y + to.y - from.y, at.z + to.z - from.z }, anywhere, true);
                }
            Field<Vector>(m, actor, u"Location") = to;
        }
        FollowActor(m, state, actor, state.ticking);
        if (is(u"bCollideActors"))
            FindTouching(m, state, actor);
        if (fits)
            AfterMove(m, state, actor);
        return fits;
    }

    namespace
    {
        bool IsZero(const Vector& v) { return v.x == 0.0f && v.y == 0.0f && v.z == 0.0f; }

        // Something that was moved along, and where it was before
        struct Carried
        {
            ScriptObject* actor;
            Vector at;
            Rotator turned;
        };

        // Function 576, 82687100: the one who controls a pawn turns with it.
        void TurnPawn(ScriptMachine& m, ScriptObject& pawn, Rotator& to, const Rotator& by)
        {
            float roll = 0.0f;
            ScriptObject* controller = Field<ScriptObject*>(m, pawn, u"Controller");
            if (controller && !Field<bool>(m, pawn, u"bIgnoreBaseRotation"))
            {
                Rotator& now = Field<Rotator>(m, *controller, u"Rotation");
                Field<Rotator>(m, *controller, u"OldBasedRotation") = now;
                roll = float(now.roll);
                const auto add = [](int32_t& a, int32_t b) { a = int32_t(uint32_t(a) + uint32_t(b)); };
                add(now.pitch, by.pitch), add(now.yaw, by.yaw), add(now.roll, by.roll);
            }
            if (Field<bool>(m, pawn, u"bCrawler"))
                return;
            to.roll = Field<Rotator>(m, pawn, u"Rotation").roll;
            if (controller)
                Field<Rotator>(m, *controller, u"Rotation").roll = WholeNumber(roll);
        }

        // The part of 825F8CD8 for what stands on an actor or is fixed to it. False if something of it is in the way.
        bool MoveAttached(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& way, const Rotator& before, bool regardless, bool trial, std::vector<Carried>& carried)
        {
            const uint32_t kFlags = kMoveWithoutBase | kMoveCarried | (trial ? kMoveTrial : 0u);
            for (int32_t i = 0; i < Field<ScriptArray>(m, actor, u"Attached").count; i++)
            {
                ScriptObject* o = reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, actor, u"Attached").data)[i];
                if (!o || Field<ScriptObject*>(m, *o, u"BaseSkelComponent"))
                    continue;
                carried.push_back({ o, Field<Vector>(m, *o, u"Location"), Field<Rotator>(m, *o, u"Rotation") });
                const bool keeps_turn = Field<bool>(m, *o, u"bIgnoreBaseRotation");
                Rotator to = Field<Rotator>(m, *o, u"Rotation");
                bool blocked = false;
                LineHit hit;
                if (Field<uint8_t>(m, *o, u"Physics") == 7 || (Field<bool>(m, *o, u"bHardAttach") && !Field<bool>(m, *o, u"bBlockActors")))
                {
                    const Matrix now = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *o, u"RelativeRotation"), Field<Vector>(m, *o, u"RelativeLocation")) *
                                       Matrix::FromRotationAndOrigin(Field<Rotator>(m, actor, u"Rotation"), Field<Vector>(m, actor, u"Location"));
                    if (!keeps_turn)
                        to = now.ToRotator();
                    const Vector at = Field<Vector>(m, *o, u"Location");
                    MoveActor(m, state, *o, { now.m[3][0] - at.x, now.m[3][1] - at.y, now.m[3][2] - at.z }, to, kFlags, hit);
                    blocked = hit.time < 1.0f || !(Field<Rotator>(m, *o, u"Rotation") == to);
                }
                else
                {
                    Vector further = way;
                    if (!keeps_turn)
                    {
                        // It goes round with the actor, except for the smallest parts of a turn.
                        const Rotator now = Field<Rotator>(m, actor, u"Rotation");
                        const auto part = [](int32_t to, int32_t from) { return int32_t((uint32_t(to) & 0xFFFC) - (uint32_t(from) & 0xFFFC)); };
                        const bool turns = !(before == now);
                        Rotator by = turns ? Rotator{ part(now.pitch, before.pitch), part(now.yaw, before.yaw), part(now.roll, before.roll) } : Rotator{};
                        const auto add = [](int32_t& a, int32_t b) { a = int32_t(uint32_t(a) + uint32_t(b)); };
                        add(to.pitch, by.pitch), add(to.yaw, by.yaw), add(to.roll, by.roll);
                        const bool pawn = Is(m, *o, u"Engine.Pawn");
                        if (pawn) // 82605A50: it may only lean so far
                        {
                            m.Tell(*o, u"UpdatePawnRotation", to);
                            to = Field<Rotator>(m, *o, u"Rotation");
                            const Rotator own = carried.back().turned;
                            by = { part(to.pitch, own.pitch), part(to.yaw, own.yaw), part(to.roll, own.roll) };
                        }
                        if (turns)
                        {
                            if (pawn)
                                TurnPawn(m, *o, to, by);
                            const auto a = Matrix::FromRotationAndOrigin(before, {}).m, b = Matrix::FromRotationAndOrigin(now, {}).m;
                            const Vector r = Field<Vector>(m, *o, u"RelativeLocation");
                            const float x = MulAdd(r.y, a[0][1], MulAdd(a[0][0], r.x, r.z * a[0][2])) + a[0][3];
                            const float y = MulAdd(a[1][0], r.x, MulAdd(r.z, a[1][2], r.y * a[1][1])) + a[1][3];
                            const float z = MulAdd(a[2][0], r.x, MulAdd(r.z, a[2][2], r.y * a[2][1])) + a[2][3];
                            const auto along = [&](size_t i) { return MulAdd(x, b[0][i], MulAdd(y, b[1][i], z * b[2][i])) + b[3][i]; };
                            further = { (along(0) - r.x) + way.x, (along(1) - r.y) + way.y, (along(2) - r.z) + way.z };
                        }
                    }
                    MoveActor(m, state, *o, further, to, kFlags, hit);
                }
                if (blocked)
                    return false;
                if (regardless || (Field<bool>(m, actor, u"bNoEncroachCheck") && Field<bool>(m, *o, u"bNoEncroachCheck")) ||
                    !Stops(m, state, *o, actor, Field<ScriptObject*>(m, actor, u"CollisionComponent")))
                    continue;
                // Is it in the actor now?
                ScriptObject*& base = Field<ScriptObject*>(m, *o, u"Base");
                const bool stands = base == &actor;
                if (stands)
                    base = nullptr;
                LineHit in;
                const bool meets = ActorsOverlap(m, state, *o, actor, in, nullptr, nullptr, {});
                if (stands)
                    base = &actor;
                if (meets && m.Ask(actor, u"EncroachingOn", o))
                    return false;
            }
            return true;
        }

        // Functions 436 and 440: something ran into something
        void Bumps(ScriptMachine& m, ScriptObject& actor, ScriptObject* other, ScriptObject* component, const Vector& normal, bool world)
        {
            const DefinitionId solid = m.Program().Find(u"Engine.KActorFromStatic"), person = m.Program().Find(u"SHGame.SHPawn");
            if (person && m.Program().IsA(m.Use(&actor)->type->id, person)) // 82C1B3B0, 82C1B3D0
                Field<Vector>(m, actor, u"BumpNormal") = normal;
            if (world)
                return;
            if (solid && m.Program().IsA(m.Use(&actor)->type->id, solid))
                throw NotWritten("something that becomes a solid body when it is hit"); // 825FA2D0
            if (Is(m, actor, u"Engine.Pawn")) // 825FA200
                if (ScriptObject* controller = Field<ScriptObject*>(m, actor, u"Controller"); controller && m.AskWith(*controller, u"NotifyBump", other, normal))
                    return;
            m.Tell(actor, u"Bump", other, component, normal); // 825FA1F0
        }

        // Touches what a part of an actor met on its way.
        void TouchMet(ScriptMachine& m, EngineState& state, ScriptObject& actor, const LineHit& hit, ScriptObject* own, bool without_base)
        {
            if ((without_base && StandsOn(m, &actor, hit.actor)) || Stops(m, state, actor, *hit.actor, hit.component) || hit.actor == &actor)
                return;
            if (BeginTouch(m, state, actor, *hit.actor, hit.component, hit.location, hit.normal))
                BeginTouch(m, state, *hit.actor, actor, own ? own : Field<ScriptObject*>(m, actor, u"CollisionComponent"), hit.location, hit.normal);
        }

        Vector Unit(const Vector& v)
        {
            const float squared = MulAdd(v.y, v.y, v.z * v.z) + v.x * v.x;
            if (squared == 1.0f)
                return v;
            if (squared < 0x1.5798eep-27f)
                return {};
            const float scale = float(1.0 / std::sqrt(double(squared)));
            return { v.x * scale, v.y * scale, v.z * scale };
        }

        // 826722B0: along a second wall, or along the edge between the two if they make a corner. `way`: what was to be the way
        void BetweenWalls(const Vector& direction, Vector& way, const Vector& normal, const Vector& first, float time)
        {
            const float left = 1.0f - time;
            if (MulAdd(first.x, normal.x, MulAdd(normal.y, first.y, first.z * normal.z)) > 0.0f)
            {
                const float into = MulAdd(way.x, normal.x, MulAdd(normal.y, way.y, normal.z * way.z));
                way = { left * (way.x - normal.x * into), left * (way.y - normal.y * into), left * (way.z - normal.z * into) };
                if (!(MulAdd(direction.x, way.x, MulAdd(direction.z, way.z, direction.y * way.y)) > 0.0f))
                    way = {};
                return;
            }
            Vector edge{ MulSub(normal.y, first.z, normal.z * first.y), MulSub(normal.z, first.x, normal.x * first.z), MulSub(normal.x, first.y, normal.y * first.x) };
            const float squared = MulAdd(edge.x, edge.x, MulAdd(edge.z, edge.z, edge.y * edge.y));
            if (squared != 1.0f)
            {
                const float scale = squared < 0x1.5798eep-27f ? 0.0f : float(1.0 / std::sqrt(double(squared)));
                edge = { scale * edge.x, edge.y * scale, edge.z * scale };
            }
            const float along = MulAdd(way.x, edge.x, MulAdd(way.y, edge.y, way.z * edge.z)) * left;
            way = { edge.x * along, edge.y * along, edge.z * along };
            if (MulAdd(direction.x, way.x, MulAdd(direction.y, way.y, direction.z * way.z)) < 0.0f)
                way = { way.x * -1.0f, way.y * -1.0f, way.z * -1.0f };
        }

        // Function 544: 8268A088, 8268A0A0
        void HitWall(ScriptMachine& m, ScriptObject& actor, Vector normal, ScriptObject* wall)
        {
            if (ScriptObject* controller = Is(m, actor, u"Engine.Pawn") ? Field<ScriptObject*>(m, actor, u"Controller") : nullptr)
            {
                constexpr uint8_t kWalking = 1;
                if (Field<uint8_t>(m, actor, u"Physics") == kWalking)
                    normal.z = 0.0f;
                if (m.AskWith(*controller, u"NotifyHitWall", normal, wall))
                    return;
            }
            m.Tell(actor, u"HitWall", normal, wall, static_cast<ScriptObject*>(nullptr));
        }

        // Classes whose own functions for this moment do more than an actor's.
        void Refuse(ScriptMachine& m, ScriptObject& actor, std::initializer_list<const char16_t*> special, const char* what)
        {
            for (const char16_t* cls : special)
                if (const DefinitionId id = m.Program().Find(cls); id && m.Program().IsA(actor.type->id, id))
                    throw NotWritten(std::string(what) + ": " + std::string(cls, cls + std::char_traits<char16_t>::length(cls)));
        }

        // 8251CDE0: a new camera leaves the picture's settings to others
        void SetUpCamera(ScriptMachine& m, ScriptObject& camera)
        {
            if (Field<ScriptObject*>(m, camera, u"MeshComp") || Field<ScriptObject*>(m, camera, u"DrawFrustum"))
                throw NotWritten("what an editor shows of a camera");
            const Members picture = Inside(m, camera, u"CamOverridePostProcess");
            for (const ObjectVariable& v : picture.Type().variables)
                if (v.type == VariableType::Bool && m.World().Names().Text(v.name).starts_with(u"bOverride_"))
                    *reinterpret_cast<bool*>(picture.Data() + v.offset) = false;
        }

        void ForList(ScriptMachine& m, ScriptObject& actor, const char16_t* list, const std::function<void(ScriptObject&)>& act)
        {
            for (int32_t i = 0; i < Field<ScriptArray>(m, actor, list).count; i++)
                if (ScriptObject* o = reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, actor, list).data)[i])
                    act(*o);
        }

        // 82761F68, while the world's actors play: its places stay, empty
        void RemoveFromLevel(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            for (Level& level : state.levels)
            {
                bool here = false;
                for (size_t i = level.first_dynamic; i < level.actors.size(); i++)
                    if (level.actors[i] == &actor)
                    {
                        level.actors[i] = nullptr;
                        here = true;
                    }
                if (!here)
                    continue;
                if ((Field<bool>(m, actor, u"bStatic") || Field<bool>(m, actor, u"bTickIsDisabled")) && std::erase(level.without_tick, &actor) > 0)
                    return;
                std::replace(level.with_tick.begin(), level.with_tick.end(), &actor, static_cast<ScriptObject*>(nullptr));
                return;
            }
            throw NotWritten("removing an actor that is in no level");
        }
    }

    void AlongTwoWalls(const Vector& direction, Vector& way, const Vector& normal, const Vector& first, float time) { BetweenWalls(direction, way, normal, first, time); }

    bool MoveActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& wanted, const Rotator& turned, uint32_t flags, LineHit& hit)
    {
        if (Field<bool>(m, actor, u"bDeleteMe") || Fixed(m, state, actor))
            return false;
        hit.actor = nullptr;
        hit.time = 1.0f;
        const Rotator to = turned; // it may be the actor's own
        Vector way = wanted;
        Rotator& rotation = Field<Rotator>(m, actor, u"Rotation");
        Vector& location = Field<Vector>(m, actor, u"Location");
        const Rotator before = rotation;
        if (IsZero(way) && to == before && !Field<bool>(m, actor, u"bAlwaysEncroachCheck"))
            return true;
        const auto is = [&](const char16_t* flag) { return Field<bool>(m, actor, flag); };
        const auto go = [&] {
            location = { way.x + location.x, way.y + location.y, way.z + location.z }; // even for no way: -0 becomes 0
            rotation = to;
            FollowActor(m, state, actor, state.ticking && !state.ticked_late);
        };
        const bool without_base = (flags & kMoveWithoutBase) != 0;
        const uint32_t complex = is(u"bCollideComplex") ? uint32_t(kTraceComplex) : 0;
        ScriptObject* main = Field<ScriptObject*>(m, actor, u"CollisionComponent");
        std::vector<LineHit> hits;
        bool met = false; // something that could stop it
        if (Pushes(m, actor))
        {
            if (is(u"bNoEncroachCheck") || (flags & kMoveRegardless) != 0)
                go();
            else if (Encroaches(m, state, actor, { way.x + location.x, way.y + location.y, way.z + location.z }, to, true))
                return false;
        }
        else
        {
            if ((is(u"bCollideActors") || is(u"bCollideWorld")) && main && MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y)) != 0.0f)
            {
                const uint32_t kinds = ((flags & kMoveForMaterial) != 0 ? uint32_t(kTraceMaterial) : 0) | (is(u"bCollideActors") ? kTracePawns | kTraceVolumes | kTraceOthers : 0) |
                                       (is(u"bCollideWorld") ? kTraceMovers | kTraceLevel | kTraceLevelGeometry | kTraceTerrain : 0) | complex | (is(u"bMoveIgnoresDestruction") ? uint32_t(kTraceIgnoreDestruction) : 0);
                const bool can_enter = CanEnter(m, state, *main);
                if (can_enter && !Field<bool>(m, *main, u"bAttached")) // the original also says so in its log
                    m.Warn("a component that is not in the world moves");
                const Vector at = can_enter ? Inside(m, *main, u"Bounds").Get<Vector>(u"Origin") : location;
                Vector size = ActorExtent(m, actor);
                size = { size.x * 0x1.00418ap+0f, size.y * 0x1.00418ap+0f, size.z };
                hits = WorldHits(m, state, &actor, at, { way.x + at.x, way.y + at.y, way.z + at.z }, size, kinds);
                if (is(u"bCollideWorld") || is(u"bBlockActors"))
                {
                    hit = {};
                    for (const LineHit& one : hits)
                    {
                        if ((without_base && StandsOn(m, &actor, one.actor)) || StandsOn(m, one.actor, &actor))
                            continue;
                        const auto base = [&](ScriptObject& o) { return Field<ScriptObject*>(m, o, u"Base"); };
                        if ((flags & kMoveCarried) != 0 && base(*one.actor) && StandsOn(m, &actor, base(*one.actor)) && StandsOn(m, one.actor, base(actor)) && base(actor))
                            continue;
                        met = true;
                        if (Stops(m, state, actor, *one.actor, one.component))
                        {
                            hit = one;
                            break;
                        }
                    }
                }
                way = { way.x * hit.time, way.y * hit.time, way.z * hit.time };
            }
            go();
        }

        std::vector<Carried> carried;
        if (!MoveAttached(m, state, actor, way, before, (flags & kMoveRegardless) != 0, (flags & kMoveTrial) != 0, carried))
        {
            location = { location.x - way.x, location.y - way.y, location.z - way.z };
            rotation = before;
            FollowActor(m, state, actor, state.ticking);
            const bool turns = !(before == to);
            for (auto one = carried.rbegin(); one != carried.rend(); ++one)
            {
                ScriptObject& o = *one->actor;
                if (Field<bool>(m, o, u"bDeleteMe"))
                    continue;
                const Vector now = Field<Vector>(m, o, u"Location");
                LineHit back;
                MoveActor(m, state, o, { one->at.x - now.x, one->at.y - now.y, one->at.z - now.z }, one->turned, kMoveWithoutBase | kMoveCarried | (flags & kMoveTrial), back);
                if (ScriptObject* controller = turns && Is(m, o, u"Engine.Pawn") ? Field<ScriptObject*>(m, o, u"Controller") : nullptr; controller && !Field<bool>(m, o, u"bIgnoreBaseRotation")) // 826871C8
                    Field<Rotator>(m, *controller, u"Rotation") = Field<Rotator>(m, *controller, u"OldBasedRotation");
            }
            return false;
        }
        if (ScriptObject* base = Field<ScriptObject*>(m, actor, u"Base"); base && !is(u"bHardAttach") && Field<uint8_t>(m, actor, u"Physics") != 7 && !Field<ScriptObject*>(m, actor, u"BaseSkelComponent"))
        {
            const Vector from = Field<Vector>(m, *base, u"Location");
            Field<Vector>(m, actor, u"RelativeLocation") = { location.x - from.x, location.y - from.y, location.z - from.z };
            if (!Field<bool>(m, *base, u"bWorldGeometry") && !(before == rotation))
                TurnRelative(m, actor, *base);
        }
        if ((flags & kMoveTrial) != 0)
        {
            AfterMove(m, state, actor);
            if (Is(m, actor, u"Engine.Pawn"))
                LeadPushBody(m, state, actor);
            return hit.time > 0.0f;
        }
        if (hit.actor)
        {
            if (Field<bool>(m, *hit.actor, u"bWorldGeometry"))
                Bumps(m, actor, nullptr, nullptr, hit.normal, true);
            else if (!StandsOn(m, &actor, hit.actor))
            {
                Bumps(m, *hit.actor, &actor, Field<ScriptObject*>(m, actor, u"CollisionComponent"), hit.normal, false);
                Bumps(m, actor, hit.actor, hit.component, hit.normal, false);
            }
        }
        if (is(u"bCollideActors")) // other parts that can touch
            ForList(m, actor, u"Components", [&](ScriptObject& c) {
                if (&c == Field<ScriptObject*>(m, actor, u"CollisionComponent") || !Is(m, c, u"Engine.PrimitiveComponent") || !Field<bool>(m, c, u"bAttached") || !Field<bool>(m, c, u"CollideActors") ||
                    !Field<bool>(m, c, u"AlwaysCheckCollision"))
                    return;
                const Members bounds = Inside(m, c, u"Bounds");
                const Vector at = bounds.Get<Vector>(u"Origin");
                for (const LineHit& one : WorldHits(m, state, &actor, { at.x - way.x, at.y - way.y, at.z - way.z }, at, bounds.Get<Vector>(u"BoxExtent"), kTracePawns | kTraceVolumes | kTraceOthers | complex))
                    TouchMet(m, state, actor, one, &c, without_base);
            });
        if (met || (is(u"bCollideActors") && !is(u"bBlockActors") && !is(u"bCollideWorld")))
            for (const LineHit& one : hits)
            {
                if (!(one.time < hit.time))
                    break;
                TouchMet(m, state, actor, one, one.own, without_base);
            }
        EndTouches(m, state, actor);
        AfterMove(m, state, actor);
        if (Is(m, actor, u"Engine.Pawn")) // function 612
            LeadPushBody(m, state, actor);
        return hit.time > 0.0f;
    }

    bool MoveActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& way, const Rotator& to, uint32_t flags)
    {
        LineHit hit;
        return MoveActor(m, state, actor, way, to, flags, hit);
    }

    bool SlideActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& way)
    {
        const Rotator turned = Field<Rotator>(m, actor, u"Rotation");
        LineHit hit;
        const bool moved = MoveActor(m, state, actor, way, turned, 0, hit);
        if (!(hit.time < 1.0f))
            return moved;
        const Vector direction = Unit(way);
        const float down = MulSub(direction.x + direction.y, 0.0f, direction.z), left = 1.0f - hit.time;
        if (std::fabs(hit.normal.z) < 0x1.99999ap-3f && down < 0.5f && down > -0x1.99999ap-3f)
        {
            StepOver(m, state, actor, { 0.0f, 0.0f, -1.0f }, direction, { way.x * left, way.y * left, way.z * left }, hit);
            return moved;
        }
        const Vector wall = hit.normal;
        const float into = MulAdd(way.z, wall.z, MulAdd(way.y, wall.y, way.x * wall.x));
        Vector aside{ (way.x - into * wall.x) * left, (way.y - into * wall.y) * left, (way.z - into * wall.z) * left };
        if (MulAdd(way.x, aside.x, MulAdd(way.z, aside.z, way.y * aside.y)) < 0.0f)
            return moved;
        MoveActor(m, state, actor, aside, turned, 0, hit);
        if (hit.time < 1.0f)
        {
            HitWall(m, actor, hit.normal, hit.actor);
            AlongTwoWalls(direction, aside, hit.normal, wall, hit.time);
            MoveActor(m, state, actor, aside, turned, 0, hit);
        }
        return moved;
    }

    // 825F78F0, while the world's actors play
    bool RemoveActor(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        ScriptObject* world = World(state);
        if (!world || !Field<bool>(m, *world, u"bBegunPlay"))
            throw NotWritten("removing an actor before the world plays");
        if (Field<bool>(m, actor, u"bStatic") || Field<bool>(m, actor, u"bNoDelete"))
            return false;
        const auto gone = [&] { return Field<bool>(m, actor, u"bDeleteMe"); };
        if (gone())
            return true;
        constexpr uint8_t kAuthority = 3;
        if (Field<uint8_t>(m, actor, u"Role") != kAuthority && !Field<bool>(m, actor, u"bNetTemporary"))
            return false;
        Refuse(m, actor, { u"Engine.NavigationPoint", u"SHGame.SHPickupFactory", u"IpDrv.WebConnection", u"IpDrv.WebServer",
                           u"IpDrv.TcpLink", u"Engine.SplineActor", u"GameFramework.GameCrowdAgent", u"SHGame.SHPickupStack", u"Engine.ProcBuilding", u"SHGame.SHTrigger", u"SHGame.SHTriggerVolume",
                           u"Engine.RB_ConstraintActor", u"Engine.NxForceField", u"Engine.NxGenericForceFieldBrush", u"Engine.PhysXDestructiblePart", u"Engine.RB_ForceFieldExcludeVolume", u"Engine.Terrain", u"Engine.ReverbVolume", u"Engine.PortalVolume",
                           u"Engine.PostProcessVolume", u"Engine.EnvironmentVolume" },
               "removing a special actor"); // functions 416, 600, 732, 780, 800
        const bool somebody = Is(m, actor, u"Engine.Pawn") || Is(m, actor, u"Engine.Controller");
        if (somebody && !MayAppear(m, actor) && !Is(m, actor, u"SHGame.SHPlayerController"))
            throw NotWritten("somebody who goes");
        Field<bool>(m, actor, u"bPendingDelete") = true;
        ForList(m, actor, u"GeneratedEvents", [&](ScriptObject& e) {
            if (Is(m, e, u"Engine.SeqEvent_Destroyed"))
                throw NotWritten("a level script that starts when an actor goes");
        });
        ForList(m, actor, u"Components", [&](ScriptObject& c) {
            if ((Is(m, c, u"Engine.RB_Handle") && Field<ScriptObject*>(m, c, u"GrabbedComponent")) || Is(m, c, u"Engine.RB_Spring") || Is(m, c, u"Engine.ApexStaticDestructibleComponent"))
                throw NotWritten("what holds the solid body of a component");
        });
        EndBodies(m, state, actor);
        if (actor.state && actor.state->state)
        {
            m.Event(actor, u"EndState", ScriptName{}); // 823444E8
            if (gone())
                return true;
        }
        m.Event(actor, u"Destroyed");
        if (Is(m, actor, u"SHGame.SHPickup")) // function 416
            ForgetPickup(m, state, actor);
        if (Is(m, actor, u"SHGame.EntityBase")) // 82B2C260
            LeaveEntity(m, state, actor);
        if (Is(m, actor, u"Engine.PlayerController")) // 82547788
            for (const char16_t* const own : { u"PlayerInput", u"CheatManager", u"NavigationHandle" })
                Field<ScriptObject*>(m, actor, own) = nullptr;
        if (somebody)
            LeaveWorld(m, state, actor);

        const Vector up{ 0.0f, 0.0f, 1.0f };
        if (Field<ScriptObject*>(m, actor, u"Base"))
        {
            SetBase(m, state, actor, nullptr, up, nullptr, {}, true);
            if (gone())
                return true;
        }
        std::vector<ScriptObject*> attached;
        ForList(m, actor, u"Attached", [&](ScriptObject& o) { attached.push_back(&o); });
        for (ScriptObject* o : attached)
            if (Field<ScriptObject*>(m, *o, u"Base") == &actor && !Field<bool>(m, *o, u"bDeleteMe"))
                SetBase(m, state, *o, nullptr, up, nullptr, {}, true);
        ResizeArray(ElementOf(m, actor, u"Attached"), Field<ScriptArray>(m, actor, u"Attached"), 0);
        if (gone())
            return true;

        for (int32_t i = 0; i < Field<ScriptArray>(m, actor, u"Touching").count; i++)
            if (ScriptObject* o = reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, actor, u"Touching").data)[i])
            {
                bool mutual = false;
                ForList(m, *o, u"Touching", [&](ScriptObject& t) { mutual = mutual || &t == &actor; });
                if (!mutual)
                    continue;
                EndTouch(m, state, actor, *o);
                i--;
                if (gone())
                    return true;
            }
        if (Field<ScriptObject*>(m, actor, u"Owner"))
        {
            SetOwner(m, state, actor, nullptr);
            if (gone())
                return true;
        }
        RemoveFromLevel(m, state, actor);
        Field<bool>(m, actor, u"bDeleteMe") = true;
        for (const char16_t* list : { u"Components", u"AllComponents" }) // 824AB0B8
            ForList(m, actor, list, [&](ScriptObject& c) {
                if (Is(m, c, u"Engine.AudioComponent") && Field<ScriptObject*>(m, c, u"Owner") && !Field<bool>(m, c, u"bStopWhenOwnerDestroyed")) // function 336, 8250BB60
                    return; // it is heard to its end
                MarkGone(m, c);
            });
        RemoveComponents(m, state, actor);
        return true;
    }

    void RemoveComponents(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        ForList(m, actor, u"Components", [&](ScriptObject& c) { DetachComponent(m, state, c); }); // 824AB030
        if (Is(m, actor, u"Engine.PortalVolume") || Is(m, actor, u"Engine.EnvironmentVolume")) // 82447D60, 82632FE8
            throw NotWritten("a special area that leaves the world");
        if (Is(m, actor, u"Engine.ReverbVolume")) // 82468C60
            LeaveQueue(m, state, actor, u"HighestPriorityReverbVolume");
        else if (Is(m, actor, u"Engine.PostProcessVolume")) // 826A0420
            LeaveQueue(m, state, actor, u"HighestPriorityPostProcessVolume");
        else if (Is(m, actor, u"Engine.Terrain")) // 8290E308
        {
            RefuseThingsOnGround(m, actor);
            ForList(m, actor, u"TerrainComponents", [&](ScriptObject& c) { DetachComponent(m, state, c); });
        }
    }

    void BeginComponent(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        if (Is(m, c, u"Engine.DynamicLightEnvironmentComponent")) // 823E2B88
        {
            if (Field<bool>(m, c, u"bRequiresNonLatentUpdates"))
                Field<uint8_t>(m, c, u"TickGroup") = 3;
        }
        else if (Is(m, c, u"Engine.SkeletalMeshComponent")) // 827074A0
        {
            BeginBoneMesh(m, state, c);
            const ScriptArray& parts = Field<ScriptArray>(m, c, u"Attachments");
            for (int32_t i = 0; i < parts.count; i++)
                if (ScriptObject* const one = m.Use(InList(m, c, u"Attachments", parts, i).Get<ScriptObject*>(u"Component")); one && Field<bool>(m, *one, u"bAttached"))
                    BeginComponent(m, state, *one);
            BeginStages(m, state, c);
        }
        else if (Is(m, c, u"SHGame.SHMapComponent")) // 82ACDB08
            EnterMap(m, state, c);
        else if (Is(m, c, u"Engine.DecalComponent"))
            BeginMark(m, state, c);
    }

    // 825F7170. `anywhere`: even where others are in the way.
    ScriptObject* MakeActor(ScriptMachine& m, EngineState& state, ScriptObject* cls, ScriptObject* owner, ScriptName tag, const Vector& wanted, const Rotator& turned, ScriptObject* like, bool anywhere, ScriptObject* instigator, const std::u16string& name)
    {
        constexpr uint32_t kAbstract = 0x1, kDeprecated = 0x2000000;
        if (!cls)
            return nullptr; // 825F71E0
        ScriptObject* world = World(state);
        const bool begun = world && Field<bool>(m, *world, u"bBegunPlay");
        const auto* definition = cls->stored ? std::get_if<ClassDefinition>(&m.Program().Get(cls->stored).what) : nullptr;
        if (!definition)
            throw NotWritten("an actor of a class without scripts");
        if ((definition->flags & (kAbstract | kDeprecated)) || !m.Program().IsA(cls->stored, m.Program().Find(u"Engine.Actor")))
            return nullptr;
        ScriptObject& plain = *m.DefaultObject(cls);
        if (begun && (Field<bool>(m, plain, u"bStatic") || Field<bool>(m, plain, u"bNoDelete")))
            return nullptr;
        if (like && Field<ScriptObject*>(m, *like, u"Class") != cls)
            return nullptr;
        ScriptObject& first = like ? *like : plain;
        Refuse(m, first, { u"Engine.AmbientSound", u"Engine.DirectionalLight", u"Engine.Emitter", u"Engine.InteractiveFoliageActor", u"Engine.Landscape",
                           u"Engine.LevelStreamingVolume", u"Engine.NavigationPoint", u"Engine.NxForceField", u"Engine.NxGenericForceFieldBrush", u"Engine.PhysXDestructiblePart", u"Engine.PointLight",
                           u"Engine.Pylon", u"Engine.RB_ConstraintActor", u"Engine.RB_ForceFieldExcludeVolume", u"Engine.SceneCaptureCubeMapActor", u"Engine.SceneCaptureReflectActor", u"Engine.SpotLight",
                           u"Engine.StaticMeshActorBase", u"Engine.Terrain", u"GameFramework.GameCrowdAgent", u"SHGame.ActionPoint2", u"SHGame.EntityBase", u"SHGame.HiddenSoundObject",
                           u"SHGame.ObjectCaster", u"SHGame.PlaneVolumeFogActor", u"SHGame.PlayerSkeletalMeshActor", u"SHGame.SHCameraActor", u"SHGame.SHDamageVolume",
                           u"SHGame.SHMaterialModifyingVolume", u"SHGame.SHPickupFactory", u"SHGame.SHPickupStack",
                           u"SHGame.SHSceneCapture2DActor", u"SHGame.SHSkeletalMeshActor", u"SHGame.SHSunActor", u"SHGame.SHTrigger",
                           u"SHGame.SHTriggerVolume", u"SHGame.SHUVLightActor", u"SHGame.SHVolumetricActor" },
               "making a special actor"); // functions 388, 484, 488, 592
        const bool newcomer = Is(m, first, u"Engine.Controller") || Is(m, first, u"Engine.Pawn");
        if (newcomer && !MayAppear(m, first))
            throw NotWritten("somebody who appears");
        Vector at = wanted;
        if (!anywhere && (Field<bool>(m, first, u"bCollideWorld") || (Field<bool>(m, first, u"bCollideWhenPlacing") && !(world && Field<uint8_t>(m, *world, u"NetMode") == 3))) &&
            !FindSpot(m, state, ActorExtent(m, first), at, Field<bool>(m, first, u"bCollideComplex")))
            return nullptr;

        ScriptObject* place = owner ? Field<ScriptObject*>(m, *owner, u"Outer") : state.current;
        const auto level = std::find_if(state.levels.begin(), state.levels.end(), [&](const Level& l) { return l.object == place; });
        if (level == state.levels.end())
            throw NotWritten("a new actor outside of the levels");
        constexpr uint64_t kTransactional = uint64_t(1) << 32;
        ScriptObject* made = m.MakeObject(cls->stored, place, name, &first, kTransactional, nullptr, true);
        if (!made)
            return nullptr;
        ScriptObject& actor = *made;
        const auto gone = [&] { return Field<bool>(m, actor, u"bDeleteMe"); };
        level->actors.push_back(&actor);
        if (!Field<bool>(m, actor, u"bStatic") && !Field<bool>(m, actor, u"bTickIsDisabled"))
            level->with_tick.push_back(&actor);
        if (ScriptObject* main = Field<ScriptObject*>(m, actor, u"CollisionComponent"); main && begun)
        {
            bool known = false;
            ForList(m, actor, u"Components", [&](ScriptObject& c) { known = known || &c == main; });
            if (!known)
                throw ScriptError("an actor that collides with something it does not have"); // the original stops here
        }
        ScriptName& own_tag = Field<ScriptName>(m, actor, u"Tag");
        if (own_tag == ScriptName{} && !name.empty()) // 825F75A8: the class's name
        {
            const std::u16string path = m.Program().Path(cls->stored);
            own_tag = m.NameFrom(path.substr(path.rfind(u'.') + 1));
        }
        else if (own_tag == ScriptName{})
            own_tag = Field<ScriptName>(m, *made, u"Name").number == 0 ? Field<ScriptName>(m, *made, u"Name") : ScriptName{ Field<ScriptName>(m, *made, u"Name").index, 0 };
        Field<bool>(m, actor, u"bTicked") = !state.ticked;
        Field<float>(m, actor, u"CreationTime") = world ? Field<float>(m, *world, u"TimeSeconds") : 0.0f;
        Field<ScriptObject*>(m, actor, u"WorldInfo") = world;
        Field<Vector>(m, actor, u"Location") = at;
        Field<Rotator>(m, actor, u"Rotation") = turned;
        if (!gone() && !actor.pending_kill && !actor.is_template) // 824AB5E0
            UpdateActorComponents(m, state, actor);
        Field<ScriptObject*>(m, actor, u"PhysicsVolume") = world ? Field<ScriptObject*>(m, *world, u"PhysicsVolume") : nullptr;
        SetOwner(m, state, actor, owner);
        Field<ScriptObject*>(m, actor, u"Instigator") = instigator;
        if (begun)
            MakeBodies(m, state, actor);
        m.StartStates(actor); // 8236C428, which also notes in the object's flags that there is a state
        Inside(m, actor, u"ObjectFlags").Get<uint32_t>(u"A") |= 1u << 25;
        NameCollisionType(m, actor);
        if (Is(m, actor, u"SHGame.SHVolumetricActor")) // function 388, 82C50998
            PaintShaft(m, state, actor);
        if (Is(m, actor, u"Engine.CameraActor")) // function 388, 8251CDE0
            SetUpCamera(m, actor);
        if (newcomer)
            CountNewcomer(m, state, actor);
        if (begun) // 825FC958
        {
            if (Is(m, actor, u"SHGame.SHDecalManager"))
                PrepareMarks(m, actor);
            else
                BeforeAnyPlay(m, state, actor);
            if (Is(m, actor, u"SHGame.SHPostAsyncTicker"))
                BeginMeetings(m, state);
            if (newcomer)
                PrepareNewcomer(m, state, actor);
            if (gone())
                return nullptr;
            ForList(m, actor, u"Components", [&](ScriptObject& c) {
                if (Field<bool>(m, c, u"bAttached"))
                    BeginComponent(m, state, c);
            });
        }
        if (Field<bool>(m, actor, u"bCollideActors"))
        {
            if (anywhere)
            {
                FindTouching(m, state, actor); // 824A6390
                if (gone())
                    return nullptr;
            }
            else if (const Vector here = Field<Vector>(m, actor, u"Location"); Encroaches(m, state, actor, here, Field<Rotator>(m, actor, u"Rotation"), true))
            {
                RemoveActor(m, state, actor);
                return nullptr;
            }
        }
        if (begun) // 825FC840
        {
            BeginAnyPlay(m, state, actor);
            if (!gone() && Is(m, actor, u"SHGame.SHVolumetricActor")) // function 488, 82C509D0
                PaintShaft(m, state, actor);
            if (Is(m, actor, u"SHGame.SHDynamicSoundBase")) // function 488, 82C69580
                BeginDynamicSound(m, state, actor);
            if (newcomer)
                WelcomeNewcomer(m, state, actor);
            if (gone())
                return nullptr;
        }
        if (tag != ScriptName{}) // 826C0B20
            Field<ScriptName>(m, actor, u"Tag") = tag;
        if (state.ticking) // 825F783C
            state.made_meanwhile.push_back(&actor);
        return &actor;
    }

    bool PlaceActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& to) { return PutActor(m, state, actor, to, false, false); }

    void TakeTime(ScriptMachine& m, EngineState& state, ScriptObject& actor, bool to)
    {
        if (bool& now = Field<bool>(m, actor, u"bTickIsDisabled"); now != to && !Field<bool>(m, actor, u"bDeleteMe") && !Field<bool>(m, actor, u"bStatic"))
        {
            const auto level = std::find_if(state.levels.begin(), state.levels.end(), [&](const Level& l) { return l.object == Field<ScriptObject*>(m, actor, u"Outer"); });
            if (level == state.levels.end())
                throw NotWritten("the time of an actor that is in no level");
            // One without time stays in the list of the others until the next tick finds it there.
            if (to)
                level->without_tick.push_back(&actor);
            else if (std::erase(level->without_tick, &actor) == 0)
            {
                level->with_tick.push_back(&actor);
                Field<bool>(m, actor, u"bTicked") = !state.ticked;
            }
            now = to;
        }
    }

    void RegisterMoves(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.Actor.SetLocation", [&state](NativeCall& call) { call.Return(PutActor(call.machine, state, *call.self, call.Get<Vector>(0), false, false)); }); // 825AB798
        machine.Register(u"Engine.Actor.SetRotation", [&state](NativeCall& call) { call.Return(MoveActor(call.machine, state, *call.self, {}, call.Get<Rotator>(0))); }); // 825AB830
        machine.Register(u"Engine.Actor.Move", [&state](NativeCall& call) { // 825AB720
            call.Return(MoveActor(call.machine, state, *call.self, call.Get<Vector>(0), Field<Rotator>(call.machine, *call.self, u"Rotation")));
        });
        machine.Register(u"Engine.Actor.MoveSmooth", [&state](NativeCall& call) { // 82689C88
            Field<bool>(call.machine, *call.self, u"bJustTeleported") = false;
            call.Return(SlideActor(call.machine, state, *call.self, call.Get<Vector>(0)));
        });
        machine.Register(u"Engine.Actor.Spawn", [&state](NativeCall& call) { // 826C0898
            ScriptMachine& m = call.machine;
            ScriptObject& self = *call.self;
            ScriptObject* cls = call.Get<ScriptObject*>(0);
            const Vector at = call.Get(3, Field<Vector>(m, self, u"Location"));
            const Rotator turned = call.Get(4, Field<Rotator>(m, self, u"Rotation"));
            call.Return(cls ? MakeActor(m, state, cls, call.Get<ScriptObject*>(1), call.Get<ScriptName>(2), at, turned, call.Get<ScriptObject*>(5), call.Get<bool>(6), Field<ScriptObject*>(m, self, u"Instigator"))
                            : static_cast<ScriptObject*>(nullptr));
        });
        machine.Register(u"Engine.Actor.SetTickIsDisabled", [&state](NativeCall& call) { TakeTime(call.machine, state, *call.self, call.Get<bool>(0)); }); // 825AD790
        machine.Register(u"Engine.Actor.Destroy", [&state](NativeCall& call) { call.Return(RemoveActor(call.machine, state, *call.self)); });                                        // 826C0B40
    }
}
