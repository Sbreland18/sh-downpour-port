// Actors that are made, put somewhere else, turn, or go.

#include "components.h"
#include "world_checks.h"

#include <algorithm>
#include <functional>
#include <initializer_list>

namespace Native
{
    namespace
    {
        bool Is(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }

        ScriptObject* World(EngineState& state) { return state.levels.empty() || state.levels[0].actors.empty() ? nullptr : state.levels[0].actors[0]; }

        // Physics 7 and 10: a script or the solid bodies say where the actor is; it pushes others away.
        bool Pushes(ScriptMachine& m, ScriptObject& actor)
        {
            const uint8_t physics = Field<uint8_t>(m, actor, u"Physics");
            return Field<bool>(m, actor, u"bCollideActors") && (physics == 7 || physics == 10 || Field<bool>(m, actor, u"bCollideAsEncroacher"));
        }

        bool Fixed(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            ScriptObject* world = World(state);
            return (Field<bool>(m, actor, u"bStatic") || !Field<bool>(m, actor, u"bMovable")) && world && Field<bool>(m, *world, u"bBegunPlay");
        }

        // Function 284: 824AB558. 8271BB58 does the same unless components are renewed later, which nothing here does.
        void FollowActor(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            MarkActor(m, state, actor, Change::Place);
            if (!Field<bool>(m, actor, u"bDeleteMe") && !actor.pending_kill && !actor.is_template)
                UpdateActorComponents(m, state, actor);
        }

        // Anything that others can run into in a box, but the actor itself
        bool SomethingNear(ScriptMachine& m, EngineState& state, const ScriptObject* actor, const Vector& at, const Vector& extent)
        {
            bool found = false;
            state.tree.Within({ at.x - extent.x, at.y - extent.y, at.z - extent.z }, { at.x + extent.x, at.y + extent.y, at.z + extent.z },
                              [&](ScriptObject& c) { return found = found || Field<ScriptObject*>(m, c, u"Owner") != actor; });
            return found;
        }

        // 825FDF98: the volume whose gravity and fluid count for an actor
        ScriptObject* VolumeOf(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& at)
        {
            ScriptObject* world = World(state);
            ScriptObject* everywhere = world ? Field<ScriptObject*>(m, *world, u"PhysicsVolume") : nullptr;
            if (!everywhere)
                throw NotWritten("a world without its volume");
            ScriptObject* base = Field<ScriptObject*>(m, actor, u"Base");
            const bool collides = Field<bool>(m, actor, u"bCollideActors");
            if (base && (Field<ScriptObject*>(m, actor, u"BaseSkelComponent") || (!collides && !Field<bool>(m, actor, u"bCollideWorld") && state.playing)))
            {
                ScriptObject* of_base = Field<ScriptObject*>(m, *base, u"PhysicsVolume");
                return of_base ? of_base : everywhere;
            }
            if (!collides && !Field<bool>(m, actor, u"bCollideWorld") && state.playing)
                return everywhere;
            if (collides)
            {
                const ScriptArray& touching = Field<ScriptArray>(m, actor, u"Touching");
                for (int32_t i = 0; i < touching.count; i++)
                    if (ScriptObject* o = reinterpret_cast<ScriptObject**>(touching.data)[i]; o && Is(m, *o, u"Engine.PhysicsVolume"))
                        throw NotWritten("an actor in a volume");
                return everywhere;
            }
            state.tree.Within(at, at, [&](ScriptObject& c) -> bool {
                if (ScriptObject* o = Field<ScriptObject*>(m, c, u"Owner"); o && Is(m, *o, u"Engine.PhysicsVolume"))
                    throw NotWritten("an actor in a volume");
                return false;
            });
            return everywhere;
        }
    }

    // Function 472: 825FBDB0, 825FBEC0
    void AfterMove(ScriptMachine& m, EngineState& state, ScriptObject& actor)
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
        ScriptObject* now = VolumeOf(m, state, actor, at);
        if (Is(m, actor, u"Engine.Pawn")) // 825FBED8: where its feet are and where its head is
        {
            ScriptObject* head = VolumeOf(m, state, actor, { at.x, at.y, at.z + Field<float>(m, actor, u"BaseEyeHeight") });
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
        if (current)
        {
            m.Event(*current, u"ActorLeavingVolume", &actor);
            m.Event(actor, u"PhysicsVolumeChange", now);
        }
        current = now;
        m.Event(*now, u"ActorEnteredVolume", &actor);
    }

    namespace
    {
        // 825F88E8. `carried`: along with the actor that it stands on.
        bool PutActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector to, bool carried)
        {
            if (Fixed(m, state, actor))
                return false;
            const Vector from = Field<Vector>(m, actor, u"Location");
            ScriptObject* world = World(state);
            if (Field<bool>(m, actor, u"bCollideWorld") || (Field<bool>(m, actor, u"bCollideWhenPlacing") && !(world && Field<uint8_t>(m, *world, u"NetMode") == 3)))
            {
                Vector size = ActorExtent(m, actor);
                size = { size.x + 2.0f, size.y + 2.0f, size.z + 2.0f };
                for (const Level& level : state.levels)
                    if (level.has_walls)
                        throw NotWritten("looking for a place in a level with walls");
                if (SomethingNear(m, state, &actor, to, size)) // 825F8528
                    throw NotWritten("looking for a place near others");
            }
            const bool collides = Field<bool>(m, actor, u"bCollideActors");
            if (collides && !Field<bool>(m, actor, u"bNoEncroachCheck")) // 825FA338
            {
                if (Pushes(m, actor))
                    throw NotWritten("an actor that pushes others away");
                Vector size = ActorExtent(m, actor);
                size = { size.x + 2.0f, size.y + 2.0f, size.z + 2.0f };
                if (SomethingNear(m, state, &actor, to, size))
                    throw NotWritten("putting an actor near others");
            }

            Field<bool>(m, actor, u"bJustTeleported") = true;
            if (!carried)
                SetBase(m, actor, nullptr, { 0.0f, 0.0f, 1.0f }, nullptr, {}, true);
            for (int32_t i = 0; i < Field<ScriptArray>(m, actor, u"Attached").count; i++)
                if (ScriptObject* o = reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, actor, u"Attached").data)[i])
                {
                    const Vector at = Field<Vector>(m, *o, u"Location");
                    PutActor(m, state, *o, { at.x + to.x - from.x, at.y + to.y - from.y, at.z + to.z - from.z }, true);
                }
            Field<Vector>(m, actor, u"Location") = to;
            FollowActor(m, state, actor);
            if (Field<bool>(m, actor, u"bCollideActors"))
                FindTouching(m, state, actor);
            AfterMove(m, state, actor);
            return true;
        }

        // Whether something that could be in the way of an actor is in a box. The actor and what it carries are not, nor what
        // carries it if `carried`.
        bool SomethingInTheWay(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& low, const Vector& high, bool carried)
        {
            const auto on = [&](ScriptObject* o, const ScriptObject& base) {
                while (o && o != &base)
                    o = Field<ScriptObject*>(m, *o, u"Base");
                return o != nullptr;
            };
            bool found = false;
            state.tree.Within(low, high, [&](ScriptObject& c) {
                ScriptObject* o = Field<ScriptObject*>(m, c, u"Owner");
                return found = found || !(o && (on(o, actor) || (carried && on(&actor, *o))));
            });
            return found;
        }

        bool IsZero(const Vector& v) { return v.x == 0.0f && v.y == 0.0f && v.z == 0.0f; }

        // Whether an actor could stop what it carries (824A88A8, but for its rare exceptions).
        bool Stops(ScriptMachine& m, ScriptObject& actor, ScriptObject& other)
        {
            if (Field<bool>(m, actor, u"bNoEncroachCheck") && Field<bool>(m, other, u"bNoEncroachCheck"))
                return false;
            if (ScriptObject* c = Field<ScriptObject*>(m, actor, u"CollisionComponent"); c && !Field<bool>(m, *c, u"BlockActors"))
                return false;
            const bool blocks = Field<bool>(m, actor, u"bBlockActors"), other_blocks = Field<bool>(m, other, u"bBlockActors");
            return (blocks && (other_blocks || Field<bool>(m, other, u"bCollideWorld"))) || (other_blocks && Field<bool>(m, actor, u"bCollideWorld"));
        }

        // The part of 825F8CD8 for what stands on an actor or is fixed to it
        void MoveAttached(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& way, const Rotator& before)
        {
            for (int32_t i = 0, count = Field<ScriptArray>(m, actor, u"Attached").count; i < count; i++)
            {
                const ScriptArray& attached = Field<ScriptArray>(m, actor, u"Attached");
                if (i >= attached.count)
                    throw ScriptError("an actor that others leave while it moves"); // the original reads past the end
                ScriptObject* o = reinterpret_cast<ScriptObject**>(attached.data)[i];
                if (!o || Field<ScriptObject*>(m, *o, u"BaseSkelComponent"))
                    continue;
                const bool keeps_turn = Field<bool>(m, *o, u"bIgnoreBaseRotation");
                Rotator to = Field<Rotator>(m, *o, u"Rotation");
                if (Field<uint8_t>(m, *o, u"Physics") == 7 || (Field<bool>(m, *o, u"bHardAttach") && !Field<bool>(m, *o, u"bBlockActors")))
                {
                    const Matrix now = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *o, u"RelativeRotation"), Field<Vector>(m, *o, u"RelativeLocation")) *
                                       Matrix::FromRotationAndOrigin(Field<Rotator>(m, actor, u"Rotation"), Field<Vector>(m, actor, u"Location"));
                    if (!keeps_turn)
                        to = now.ToRotator();
                    const Vector at = Field<Vector>(m, *o, u"Location");
                    MoveActor(m, state, *o, { now.m[3][0] - at.x, now.m[3][1] - at.y, now.m[3][2] - at.z }, to, true);
                }
                else
                {
                    Vector further = way;
                    if (!keeps_turn)
                    {
                        for (const char16_t* cls : { u"Engine.Pawn", u"Engine.Controller" }) // function 576
                            if (Is(m, *o, cls))
                                throw NotWritten("turning a pawn on an actor");
                        // It goes round with the actor, except for the smallest parts of a turn.
                        const Rotator& now = Field<Rotator>(m, actor, u"Rotation");
                        const auto turn = [](int32_t& angle, int32_t from, int32_t by) { angle = int32_t(uint32_t(angle) + (uint32_t(by) & 0xFFFC) - (uint32_t(from) & 0xFFFC)); };
                        turn(to.pitch, before.pitch, now.pitch);
                        turn(to.yaw, before.yaw, now.yaw);
                        turn(to.roll, before.roll, now.roll);
                        if (!(before == now))
                        {
                            const auto a = Matrix::FromRotationAndOrigin(before, {}).m, b = Matrix::FromRotationAndOrigin(now, {}).m;
                            const Vector r = Field<Vector>(m, *o, u"RelativeLocation");
                            const float x = MulAdd(r.y, a[0][1], MulAdd(a[0][0], r.x, r.z * a[0][2])) + a[0][3];
                            const float y = MulAdd(a[1][0], r.x, MulAdd(r.z, a[1][2], r.y * a[1][1])) + a[1][3];
                            const float z = MulAdd(a[2][0], r.x, MulAdd(r.z, a[2][2], r.y * a[2][1])) + a[2][3];
                            const auto along = [&](size_t i) { return MulAdd(x, b[0][i], MulAdd(y, b[1][i], z * b[2][i])) + b[3][i]; };
                            further = { (along(0) - r.x) + way.x, (along(1) - r.y) + way.y, (along(2) - r.z) + way.z };
                        }
                    }
                    MoveActor(m, state, *o, further, to, true);
                }
                if (!(Field<Rotator>(m, *o, u"Rotation") == to))
                    throw NotWritten("an actor that cannot take along what it carries");
                if (Stops(m, actor, *o))
                    throw NotWritten("an actor that may run into what it carries");
            }
        }

        // Classes whose own functions for this moment do more than an actor's.
        void Refuse(ScriptMachine& m, ScriptObject& actor, std::initializer_list<const char16_t*> special, const char* what)
        {
            for (const char16_t* cls : special)
                if (const DefinitionId id = m.Program().Find(cls); id && m.Program().IsA(actor.type->id, id))
                    throw NotWritten(what);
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

    // 825F8CD8, where nothing is in the way
    bool MoveActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& way, const Rotator& to, bool carried)
    {
        if (Field<bool>(m, actor, u"bDeleteMe") || Fixed(m, state, actor))
            return false;
        Rotator& rotation = Field<Rotator>(m, actor, u"Rotation");
        Vector& location = Field<Vector>(m, actor, u"Location");
        const Rotator before = rotation;
        if (IsZero(way) && to == before && !Field<bool>(m, actor, u"bWorldGeometry"))
            return true;
        ScriptObject* main = Field<ScriptObject*>(m, actor, u"CollisionComponent");
        const bool pushes = Pushes(m, actor);
        if (!pushes && main && !IsZero(way) && (Field<bool>(m, actor, u"bCollideActors") || Field<bool>(m, actor, u"bCollideWorld")))
        {
            if (Field<bool>(m, actor, u"bCollideWorld"))
                for (const Level& level : state.levels)
                    if (level.has_walls)
                        throw NotWritten("moving in a level with walls");
            const Vector size = ActorExtent(m, actor), at = Field<bool>(m, *main, u"bAttached") ? Inside(m, *main, u"Bounds").Get<Vector>(u"Origin") : location;
            const auto low = [](float a, float by, float extent) { return std::min(a, a + by) - extent * 1.01f - 2.0f; };
            const auto high = [](float a, float by, float extent) { return std::max(a, a + by) + extent * 1.01f + 2.0f; };
            if (SomethingInTheWay(m, state, actor, { low(at.x, way.x, size.x), low(at.y, way.y, size.y), low(at.z, way.z, size.z) },
                                  { high(at.x, way.x, size.x), high(at.y, way.y, size.y), high(at.z, way.z, size.z) }, carried))
                throw NotWritten("moving an actor near others");
        }
        location = { way.x + location.x, way.y + location.y, way.z + location.z }; // even for no way: -0 becomes 0
        rotation = to;
        FollowActor(m, state, actor);
        if (pushes && !Field<bool>(m, actor, u"bNoEncroachCheck")) // 825FA338
            ForList(m, actor, u"Components", [&](ScriptObject& c) {
                if (!Is(m, c, u"Engine.PrimitiveComponent") || !Field<bool>(m, c, u"bAttached") || !Field<bool>(m, c, u"CollideActors"))
                    return;
                const Members bounds = Inside(m, c, u"Bounds");
                const Vector at = bounds.Get<Vector>(u"Origin"), size = bounds.Get<Vector>(u"BoxExtent");
                if (SomethingInTheWay(m, state, actor, { at.x - size.x, at.y - size.y, at.z - size.z }, { at.x + size.x, at.y + size.y, at.z + size.z }, false))
                    throw NotWritten("an actor that pushes others away");
            });
        MoveAttached(m, state, actor, way, before);
        if (ScriptObject* base = Field<ScriptObject*>(m, actor, u"Base"); base && !Field<bool>(m, actor, u"bHardAttach") && Field<uint8_t>(m, actor, u"Physics") != 7 && !Field<ScriptObject*>(m, actor, u"BaseSkelComponent"))
        {
            const Vector at = Field<Vector>(m, actor, u"Location"), from = Field<Vector>(m, *base, u"Location");
            Field<Vector>(m, actor, u"RelativeLocation") = { at.x - from.x, at.y - from.y, at.z - from.z };
            if (!Field<bool>(m, *base, u"bWorldGeometry") && !(before == rotation))
                TurnRelative(m, actor, *base);
        }
        if (Field<bool>(m, actor, u"bCollideActors"))
            ForList(m, actor, u"Components", [&](ScriptObject& c) {
                if (&c != main && Is(m, c, u"Engine.PrimitiveComponent") && Field<bool>(m, c, u"bAttached") && Field<bool>(m, c, u"CollideActors") && Field<bool>(m, c, u"AlwaysCheckCollision"))
                    throw NotWritten("a second component that others can touch");
            });
        ForList(m, actor, u"Touching", [](ScriptObject&) { throw NotWritten("whether two actors still touch"); }); // 824A62F8
        AfterMove(m, state, actor);
        if (Is(m, actor, u"Engine.Pawn")) // function 612: 827737E8, 82C16DF8
            if (ScriptObject* push = main && Field<bool>(m, *main, u"bAttached") ? Field<ScriptObject*>(m, actor, u"PhysicsPushBody") : nullptr; push && Inside(m, *push, u"BodyData").Get<int32_t>(u"Dummy"))
                throw NotWritten("moving the solid body with which a pawn pushes others");
        return true;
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
        Refuse(m, actor, { u"Engine.PlayerController", u"SHGame.EntityBase", u"Engine.Pawn", u"Engine.NavigationPoint", u"Engine.Controller", u"SHGame.SHPickupFactory", u"IpDrv.WebConnection", u"IpDrv.WebServer",
                           u"IpDrv.TcpLink", u"Engine.SplineActor", u"GameFramework.GameCrowdAgent", u"SHGame.SHPickupStack", u"Engine.ProcBuilding", u"SHGame.SHPickup", u"SHGame.SHTrigger", u"SHGame.SHTriggerVolume",
                           u"Engine.RB_ConstraintActor", u"Engine.NxForceField", u"Engine.NxGenericForceFieldBrush", u"Engine.PhysXDestructiblePart", u"Engine.RB_ForceFieldExcludeVolume", u"Engine.Terrain", u"Engine.ReverbVolume", u"Engine.PortalVolume",
                           u"Engine.PostProcessVolume", u"Engine.EnvironmentVolume" },
               "removing a special actor"); // functions 416, 600, 732, 780, 800
        Field<bool>(m, actor, u"bPendingDelete") = true;
        ForList(m, actor, u"GeneratedEvents", [&](ScriptObject& e) {
            if (Is(m, e, u"Engine.SeqEvent_Destroyed"))
                throw NotWritten("a level script that starts when an actor goes");
        });
        ForList(m, actor, u"Components", [&](ScriptObject& c) { // 82771D78
            if (Is(m, c, u"Engine.RB_Handle") || Is(m, c, u"Engine.RB_Spring") || Is(m, c, u"Engine.SkeletalMeshComponent") || Is(m, c, u"Engine.ApexStaticDestructibleComponent") ||
                (Is(m, c, u"Engine.PrimitiveComponent") && Field<ScriptObject*>(m, c, u"BodyInstance")))
                throw NotWritten("the solid body of a component");
        });
        if (actor.state && actor.state->state)
        {
            m.Event(actor, u"EndState", ScriptName{}); // 823444E8
            if (gone())
                return true;
        }
        m.Event(actor, u"Destroyed");

        const Vector up{ 0.0f, 0.0f, 1.0f };
        if (Field<ScriptObject*>(m, actor, u"Base"))
        {
            SetBase(m, actor, nullptr, up, nullptr, {}, true);
            if (gone())
                return true;
        }
        std::vector<ScriptObject*> attached;
        ForList(m, actor, u"Attached", [&](ScriptObject& o) { attached.push_back(&o); });
        for (ScriptObject* o : attached)
            if (Field<ScriptObject*>(m, *o, u"Base") == &actor && !Field<bool>(m, *o, u"bDeleteMe"))
                SetBase(m, *o, nullptr, up, nullptr, {}, true);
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
                if (Is(m, c, u"Engine.AudioComponent")) // function 336
                    throw NotWritten("a sound whose actor goes");
                MarkGone(m, c);
            });
        ForList(m, actor, u"Components", [&](ScriptObject& c) { DetachComponent(m, state, c); }); // 824AB030
        return true;
    }

    namespace
    {
        // Function 592 (82771CB8): the solid bodies of a new actor's components
        void MakeBodies(ScriptMachine& m, const EngineState& state, ScriptObject& actor)
        {
            if (!state.bodies || Field<bool>(m, actor, u"bDeleteMe"))
                return;
            const bool only_main = Field<uint8_t>(m, actor, u"Physics") == 10;
            ForList(m, actor, u"Components", [&](ScriptObject& c) {
                if (!Field<bool>(m, c, u"bAttached") || (only_main && &c != Field<ScriptObject*>(m, actor, u"CollisionComponent")) || !Is(m, c, u"Engine.PrimitiveComponent"))
                    return;
                throw NotWritten("the solid body of a component");
            });
        }
    }

    // 825F7170. `anywhere`: even where others are in the way.
    ScriptObject* MakeActor(ScriptMachine& m, EngineState& state, ScriptObject* cls, ScriptObject* owner, ScriptName tag, const Vector& at, const Rotator& turned, ScriptObject* like, bool anywhere, ScriptObject* instigator)
    {
        constexpr uint32_t kAbstract = 0x1, kDeprecated = 0x2000000;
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
        Refuse(m, first, { u"Engine.AmbientSound", u"Engine.CameraActor", u"Engine.Controller", u"Engine.DirectionalLight", u"Engine.Emitter", u"Engine.InteractiveFoliageActor", u"Engine.Landscape",
                           u"Engine.LevelStreamingVolume", u"Engine.NavigationPoint", u"Engine.NxForceField", u"Engine.NxGenericForceFieldBrush", u"Engine.Pawn", u"Engine.PhysXDestructiblePart", u"Engine.PointLight",
                           u"Engine.Pylon", u"Engine.RB_ConstraintActor", u"Engine.RB_ForceFieldExcludeVolume", u"Engine.SceneCaptureCubeMapActor", u"Engine.SceneCaptureReflectActor", u"Engine.SpotLight",
                           u"Engine.StaticMeshActorBase", u"Engine.Terrain", u"GameFramework.GameCrowdAgent", u"OurEngine.OurEngineGameInfo", u"SHGame.ActionPoint2", u"SHGame.EntityBase", u"SHGame.HiddenSoundObject",
                           u"SHGame.ObjectCaster", u"SHGame.PlaneVolumeFogActor", u"SHGame.PlayerSkeletalMeshActor", u"SHGame.SHCameraActor", u"SHGame.SHDamageVolume", u"SHGame.SHDecalManager",
                           u"SHGame.SHDynamicSoundBase", u"SHGame.SHGameInfo", u"SHGame.SHMaterialModifyingVolume", u"SHGame.SHPickupFactory", u"SHGame.SHPickupStack", u"SHGame.SHPoliceCarBase",
                           u"SHGame.SHPostAsyncTicker", u"SHGame.SHPostUpdateTicker", u"SHGame.SHSceneCapture2DActor", u"SHGame.SHSkeletalMeshActor", u"SHGame.SHSunActor", u"SHGame.SHTrigger",
                           u"SHGame.SHTriggerVolume", u"SHGame.SHUVLightActor", u"SHGame.SHVolumetricActor" },
               "making a special actor"); // functions 388, 484, 488, 592
        if (!anywhere && (Field<bool>(m, first, u"bCollideWorld") || Field<bool>(m, first, u"bCollideWhenPlacing")))
            throw NotWritten("looking for a place for a new actor");

        ScriptObject* place = owner ? Field<ScriptObject*>(m, *owner, u"Outer") : state.current;
        const auto level = std::find_if(state.levels.begin(), state.levels.end(), [&](const Level& l) { return l.object == place; });
        if (level == state.levels.end())
            throw NotWritten("a new actor outside of the levels");
        constexpr uint64_t kTransactional = uint64_t(1) << 32;
        ScriptObject* made = m.MakeObject(cls->stored, place, {}, &first, kTransactional, nullptr, true);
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
        if (own_tag == ScriptName{})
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
        if (begun) // 825FC958
        {
            m.Event(actor, u"PreBeginPlay");
            if (!gone())
            {
                AfterMove(m, state, actor);
                if (uint8_t& mode = Field<uint8_t>(m, actor, u"RemoteRole"); Field<uint8_t>(m, actor, u"Physics") == 10 && mode != 2)
                    throw NotWritten("a new actor that the solid bodies move");
            }
            if (gone())
                return nullptr;
            ForList(m, actor, u"Components", [&](ScriptObject& c) { // function 304
                if (Field<bool>(m, c, u"bAttached") && (Is(m, c, u"Engine.DecalComponent") || Is(m, c, u"Engine.DynamicLightEnvironmentComponent") || Is(m, c, u"Engine.SkeletalMeshComponent") || Is(m, c, u"SHGame.SHMapComponent")))
                    throw NotWritten("a component that begins to play");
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
            else if (Pushes(m, actor) || SomethingNear(m, state, &actor, at, ActorExtent(m, actor)))
                throw NotWritten("a new actor near others");
        }
        if (begun) // 825FC840
        {
            m.Event(actor, u"PostBeginPlay");
            if (!gone())
            {
                m.Event(actor, u"SetInitialState");
                const uint8_t physics = Field<uint8_t>(m, actor, u"Physics");
                if (!Field<ScriptObject*>(m, actor, u"Base") && Field<bool>(m, actor, u"bCollideWorld") && Field<bool>(m, actor, u"bShouldBaseAtStartup") && (physics == 0 || physics == 5))
                    FindBase(m, state, actor);
            }
            if (gone())
                return nullptr;
        }
        if (tag != ScriptName{}) // 826C0B20
            Field<ScriptName>(m, actor, u"Tag") = tag;
        return &actor;
    }

    bool PlaceActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& to) { return PutActor(m, state, actor, to, false); }

    void RegisterMoves(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.Actor.SetLocation", [&state](NativeCall& call) { call.Return(PutActor(call.machine, state, *call.self, call.Get<Vector>(0), false)); }); // 825AB798
        machine.Register(u"Engine.Actor.SetRotation", [&state](NativeCall& call) { call.Return(MoveActor(call.machine, state, *call.self, {}, call.Get<Rotator>(0), false)); }); // 825AB830
        machine.Register(u"Engine.Actor.Spawn", [&state](NativeCall& call) { // 826C0898
            ScriptMachine& m = call.machine;
            ScriptObject& self = *call.self;
            ScriptObject* cls = call.Get<ScriptObject*>(0);
            const Vector at = call.Get(3, Field<Vector>(m, self, u"Location"));
            const Rotator turned = call.Get(4, Field<Rotator>(m, self, u"Rotation"));
            call.Return(cls ? MakeActor(m, state, cls, call.Get<ScriptObject*>(1), call.Get<ScriptName>(2), at, turned, call.Get<ScriptObject*>(5), call.Get<bool>(6), Field<ScriptObject*>(m, self, u"Instigator"))
                            : static_cast<ScriptObject*>(nullptr));
        });
        machine.Register(u"Engine.Actor.SetTickIsDisabled", [&state](NativeCall& call) { // 825AD790, 824A7A98
            ScriptMachine& m = call.machine;
            ScriptObject& actor = *call.self;
            const bool to = call.Get<bool>(0);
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
        });
        machine.Register(u"Engine.Actor.Destroy", [&state](NativeCall& call) { call.Return(RemoveActor(call.machine, state, *call.self)); });                                        // 826C0B40
    }
}
