// Whether actors block and touch others: the switches, their named kinds, and the end of touching.

#include "components.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "world_checks.h"

#include <algorithm>

namespace Native
{
    namespace
    {
        template <typename Do> void ForComponents(ScriptMachine& m, ScriptObject& actor, Do&& act)
        {
            for (int32_t i = 0; i < Field<ScriptArray>(m, actor, u"Components").count; i++)
                if (ScriptObject* c = reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, actor, u"Components").data)[i])
                    act(*c);
        }

        bool IsPrimitive(ScriptMachine& m, ScriptObject& component) { return m.Program().IsA(m.Use(&component)->type->id, m.Program().Find(u"Engine.PrimitiveComponent")); }

        // The events of level scripts that wait for something to touch an actor
        void TellEvents(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& other, bool begins)
        {
            for (int32_t i = 0; state.playing && i < Field<ScriptArray>(m, actor, u"GeneratedEvents").count; i++)
                if (ScriptObject* e = Steps::As(m, Steps::At(Field<ScriptArray>(m, actor, u"GeneratedEvents"), i), u"Engine.SeqEvent_Touch"))
                    begins ? void(Steps::TouchBegins(m, state, *e, actor, other)) : Steps::TouchEnds(m, state, *e, actor, other);
        }

        bool ListHas(const ScriptArray& list, const ScriptObject* o)
        {
            for (int32_t i = 0; i < list.count; i++)
                if (reinterpret_cast<ScriptObject**>(list.data)[i] == o)
                    return true;
            return false;
        }

        void RemoveTouching(ScriptMachine& m, ScriptObject& actor, const ScriptObject* other)
        {
            ScriptArray& list = Field<ScriptArray>(m, actor, u"Touching");
            for (int32_t i = list.count; i-- > 0;)
                if (reinterpret_cast<ScriptObject**>(list.data)[i] == other)
                    RemoveFromArray(ElementOf(m, actor, u"Touching"), list, i, 1);
        }
    }

    // The original also asks whether the levels of a player's actors are to be seen. What is in the world always is.
    bool BeginTouch(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& other, ScriptObject* component, const Vector& at, const Vector& normal)
    {
        if (ListHas(Field<ScriptArray>(m, actor, u"Touching"), &other))
            return true;
        TellEvents(m, state, actor, other, true);
        Steps::Append(m, actor, u"Touching", &other);
        m.Tell(actor, u"Touch", &other, component, at, normal);
        return ListHas(Field<ScriptArray>(m, actor, u"Touching"), &other);
    }

    void EndTouches(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        for (int32_t i = 0; i < Field<ScriptArray>(m, actor, u"Touching").count;)
        {
            ScriptObject* other = Steps::At(Field<ScriptArray>(m, actor, u"Touching"), i);
            if (LineHit hit; other && !ActorsOverlap(m, state, actor, *other, hit, nullptr, nullptr, {}))
                EndTouch(m, state, actor, *other);
            else
                i++;
        }
    }

    // 824A7CF0
    void EndTouch(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& other)
    {
        if (ListHas(Field<ScriptArray>(m, actor, u"Touching"), &other))
            m.Event(actor, u"UnTouch", &other);
        RemoveTouching(m, actor, &other);
        TellEvents(m, state, actor, other, false);
        TellEvents(m, state, other, actor, false);
        if (ListHas(Field<ScriptArray>(m, other, u"Touching"), &actor))
        {
            m.Event(other, u"UnTouch", &actor);
            RemoveTouching(m, other, &actor);
        }
    }

    namespace
    {
        // When the actor itself stops to collide
        void EndAllTouches(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            for (int32_t i = 0; i < Field<ScriptArray>(m, actor, u"Touching").count;)
            {
                ScriptObject* other = reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, actor, u"Touching").data)[i];
                if (!other)
                {
                    i++;
                    continue;
                }
                EndTouch(m, state, *other, actor);
                if (ListHas(Field<ScriptArray>(m, actor, u"Touching"), other))
                    throw ScriptError("actors that touch each other without an end"); // the original never comes back
            }
        }
    }

    // 824A5FE8
    void SetCollision(ScriptMachine& m, EngineState& state, ScriptObject& actor, bool collide, bool block, bool ignore)
    {
        const bool before = Field<bool>(m, actor, u"bCollideActors");
        if (before == collide && Field<bool>(m, actor, u"bBlockActors") == block && Field<bool>(m, actor, u"bIgnoreEncroachers") == ignore)
            return;
        if (before && !collide)
            EndAllTouches(m, state, actor);
        const bool changes = Field<bool>(m, actor, u"bCollideActors") != collide;
        if (changes)
            ForComponents(m, actor, [&](ScriptObject& c) {
                if (IsPrimitive(m, c) && Field<bool>(m, c, u"CollideActors"))
                    DetachComponent(m, state, c, true);
            });
        Field<bool>(m, actor, u"bCollideActors") = collide;
        Field<bool>(m, actor, u"bBlockActors") = block;
        Field<bool>(m, actor, u"bIgnoreEncroachers") = ignore;
        if (changes && !Field<bool>(m, actor, u"bDeleteMe") && !actor.pending_kill && !actor.is_template)
            UpdateActorComponents(m, state, actor);
        if (collide && !before)
            FindTouching(m, state, actor);
        m.Event(actor, u"CollisionChanged");
        Field<bool>(m, actor, u"bNetDirty") = true;
    }

    namespace
    {
        enum class CollisionType : uint8_t
        {
            CustomDefault, // as the class has it
            None,
            BlockAll,
            BlockWeapons,
            TouchAll,
            TouchWeapons,
            BlockAllButWeapons,
            TouchAllButWeapons,
            BlockWeaponsKickable,
        };
        constexpr uint8_t kKickable = 6; // among the kinds of solid bodies
    }

    // 824A57A0: the kind that fits the flags, also for what the actor was copied from.
    void NameCollisionType(ScriptMachine& m, ScriptObject& first)
    {
        using enum CollisionType;
        for (ScriptObject* a = &first; a && m.Program().IsA(m.Use(a)->type->id, m.Program().Find(u"Engine.Actor")); a = const_cast<ScriptObject*>(a->object_template))
        {
            ScriptObject* c = Field<ScriptObject*>(m, *a, u"CollisionComponent");
            const auto has = [&](const char16_t* flag) { return Field<bool>(m, *c, flag); };
            CollisionType type = CustomDefault;
            if (!Field<bool>(m, *a, u"bCollideActors"))
                type = c && has(u"BlockRigidBody") ? CustomDefault : None;
            else if (const bool block = Field<bool>(m, *a, u"bBlockActors"); c && has(u"CollideActors") && (!block || has(u"BlockActors")))
            {
                if (has(u"BlockZeroExtent") && has(u"BlockNonZeroExtent"))
                    type = block ? BlockAll : TouchAll;
                else if (has(u"BlockZeroExtent"))
                    type = !block ? TouchWeapons : has(u"BlockRigidBody") && Field<uint8_t>(m, *c, u"RBChannel") == kKickable ? BlockWeaponsKickable : BlockWeapons;
                else if (has(u"BlockNonZeroExtent"))
                    type = block ? BlockAllButWeapons : TouchAllButWeapons;
            }
            Field<uint8_t>(m, *a, u"CollisionType") = uint8_t(type);
            if (c)
                Field<bool>(m, *a, u"BlockRigidBody") = has(u"BlockRigidBody");
        }
    }

    namespace
    {
        // 824A5A18: the flags of a kind. Components in the world leave it and come back.
        void ApplyCollisionType(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            using enum CollisionType;
            ScriptObject* c = Field<ScriptObject*>(m, actor, u"CollisionComponent");
            if (!c)
                return;
            std::vector<ScriptObject*> detached;
            ForComponents(m, actor, [&](ScriptObject& one) {
                if (!Field<bool>(m, one, u"bAttached"))
                    return;
                detached.push_back(&one);
                DetachComponent(m, state, one, true);
            });
            bool& collide = Field<bool>(m, actor, u"bCollideActors");
            bool& block = Field<bool>(m, actor, u"bBlockActors");
            const auto flag = [&](const char16_t* name) -> bool& { return Field<bool>(m, *c, name); };
            const auto type = CollisionType(Field<uint8_t>(m, actor, u"CollisionType"));
            switch (type)
            {
            case CustomDefault:
            {
                ScriptObject& base = *m.DefaultObject(Field<ScriptObject*>(m, actor, u"Class"));
                collide = Field<bool>(m, base, u"bCollideActors");
                block = Field<bool>(m, base, u"bBlockActors");
                if (ScriptObject* from = Field<ScriptObject*>(m, base, u"CollisionComponent"))
                    for (const char16_t* name : { u"CollideActors", u"BlockActors", u"BlockNonZeroExtent", u"BlockZeroExtent", u"BlockRigidBody" })
                        flag(name) = Field<bool>(m, *from, name);
                SetBlockBodies(m, state, *c, flag(u"BlockRigidBody"));
                break;
            }
            case None:
                collide = false;
                flag(u"CollideActors") = false;
                SetBlockBodies(m, state, *c, false);
                break;
            case BlockAll:
            case BlockWeapons:
            case BlockAllButWeapons:
            case BlockWeaponsKickable:
                collide = block = true;
                flag(u"CollideActors") = flag(u"BlockActors") = true;
                flag(u"BlockNonZeroExtent") = type == BlockAll || type == BlockAllButWeapons;
                flag(u"BlockZeroExtent") = type != BlockAllButWeapons;
                if (type == BlockWeaponsKickable)
                    Field<uint8_t>(m, *c, u"RBChannel") = kKickable;
                break;
            case TouchAll:
            case TouchWeapons:
            case TouchAllButWeapons:
                if (Field<bool>(m, actor, u"bWorldGeometry")) // the original also shows a message, the first time
                {
                    NameCollisionType(m, actor);
                    break;
                }
                collide = true;
                block = false;
                flag(u"CollideActors") = true;
                flag(u"BlockActors") = false;
                SetBlockBodies(m, state, *c, false);
                flag(u"BlockNonZeroExtent") = type != TouchWeapons;
                flag(u"BlockZeroExtent") = type != TouchAllButWeapons;
                break;
            default:
                collide = false;
            }
            Field<bool>(m, actor, u"BlockRigidBody") = flag(u"BlockRigidBody");
            for (ScriptObject* one : detached)
                if (!Field<bool>(m, *one, u"bAttached"))
                    AttachComponent(m, state, *one, &actor, ActorToWorld(m, actor));
        }
    }

    void FindTouching(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        constexpr uint32_t kFlags = 0x209F;
        float radius = 0, height = 0;
        BoundingCylinder(m, actor, radius, height);
        const char16_t* blocks = radius == 0.0f && height == 0.0f ? u"BlockZeroExtent" : u"BlockNonZeroExtent";
        const auto zero = [](const Vector& v) { return v.x == 0.0f && v.y == 0.0f && v.z == 0.0f; };
        ScriptObject* world = Steps::WorldInfo(state);
        std::vector<ScriptObject*> here;
        for (const LineHit& hit : WorldOverlaps(m, state, actor, Field<Vector>(m, actor, u"Location"), kFlags))
        {
            if (StandsOn(m, hit.actor, &actor) || hit.actor == world || Stops(m, state, actor, *hit.actor, hit.component) || (hit.component && !Field<bool>(m, *hit.component, blocks)))
                continue;
            const Vector own = Field<Vector>(m, actor, u"Location"), at = zero(hit.location) ? own : hit.location;
            Vector normal = zero(hit.normal) ? Vector{ own.x - at.x, own.y - at.y, own.z - at.z } : hit.normal;
            if (zero(normal))
                normal = { 0.0f, 0.0f, 1.0f };
            else
                normal.Normalize(0x1.5798eep-27f);
            here.push_back(hit.actor);
            if (BeginTouch(m, state, actor, *hit.actor, hit.component, at, normal))
                BeginTouch(m, state, *hit.actor, actor, hit.own ? hit.own : Field<ScriptObject*>(m, actor, u"CollisionComponent"), at, normal);
        }
        for (int32_t i = 0; i < Field<ScriptArray>(m, actor, u"Touching").count;)
        {
            ScriptObject* other = Steps::At(Field<ScriptArray>(m, actor, u"Touching"), i);
            if (other && std::find(here.begin(), here.end(), other) == here.end())
                EndTouch(m, state, actor, *other);
            else
                i++;
        }
    }

    void SetCollisionType(ScriptMachine& m, EngineState& state, ScriptObject& actor, uint8_t type)
    {
        Field<uint8_t>(m, actor, u"CollisionType") = Field<uint8_t>(m, actor, u"ReplicatedCollisionType") = type;
        Field<bool>(m, actor, u"bNetDirty") = true;
        const bool before = Field<bool>(m, actor, u"bCollideActors");
        ApplyCollisionType(m, state, actor);
        const bool now = Field<bool>(m, actor, u"bCollideActors");
        if (now == before || !state.playing)
            return;
        if (now)
            FindTouching(m, state, actor);
        else
            EndAllTouches(m, state, actor);
    }

    void RegisterCollision(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.Actor.SetCollision", [&state](NativeCall& call) { // 826BE978
            ScriptMachine& m = call.machine;
            const bool collide = call.Get(0, Field<bool>(m, *call.self, u"bCollideActors"));
            const bool block = call.Get(1, Field<bool>(m, *call.self, u"bBlockActors"));
            SetCollision(m, state, *call.self, collide, block, call.Get(2, Field<bool>(m, *call.self, u"bIgnoreEncroachers")));
        });
        machine.Register(u"Engine.Actor.SetCollisionType", [&state](NativeCall& call) { // 825AB560, 824A5958
            SetCollisionType(call.machine, state, *call.self, call.Get<uint8_t>(0));
        });
    }
}
