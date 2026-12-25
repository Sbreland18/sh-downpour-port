// Whether actors block and touch others: the switches, their named kinds, and the end of touching.

#include "fields.h"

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

        // 824ABCD0
        void Detach(ScriptMachine& m, ScriptObject& component)
        {
            if (Field<bool>(m, component, u"bAttached"))
                throw NotWritten("taking a component out of the world");
            Field<uint32_t>(m, component, u"Scene") = 0;
            Field<ScriptObject*>(m, component, u"Owner") = nullptr;
        }

        // 824AB420, for components that have nothing to renew
        void UpdateComponents(ScriptMachine& m, ScriptObject& actor)
        {
            const DefinitionId update = actor.type->id;
            for (const char16_t* own : { u"Engine.NavigationPoint", u"Engine.ReverbVolume", u"Engine.PortalVolume", u"Engine.PostProcessVolume", u"Engine.StaticMeshCollectionActor", u"Engine.StaticLightCollectionActor",
                                         u"Engine.EnvironmentVolume", u"Engine.AmbientSound", u"Engine.Landscape", u"Engine.Terrain", u"Engine.SplineLoftActor", u"Engine.CameraActor" })
                if (m.Program().IsA(update, m.Program().Find(own))) // their function 792 does more
                    throw NotWritten("renewing the components of a special actor");
            ForComponents(m, actor, [&](ScriptObject& c) {
                if (!Field<bool>(m, c, u"bAttached") || Field<bool>(m, c, u"bNeedsReattach") || Field<bool>(m, c, u"bNeedsUpdateTransform"))
                    throw NotWritten("putting a component into the world");
                if (m.Program().IsA(c.type->id, m.Program().Find(u"Engine.SkeletalMeshComponent"))) // function 312, 82708038
                    throw NotWritten("renewing a mesh with bones");
            });
        }

        // The steps of level scripts that start by touching: 824A7B58, 824A7CF0
        void RefuseTouchSteps(ScriptMachine& m, const EngineState& state, ScriptObject& actor)
        {
            const ScriptArray events = Field<ScriptArray>(m, actor, u"GeneratedEvents");
            for (int32_t i = 0; state.playing && i < events.count; i++)
                if (ScriptObject* e = reinterpret_cast<ScriptObject**>(events.data)[i]; e && m.Program().IsA(m.Use(e)->type->id, m.Program().Find(u"Engine.SeqEvent_Touch")))
                    throw NotWritten("a level script that starts by touching");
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

        // 824A7CF0
        void EndTouch(ScriptMachine& m, const EngineState& state, ScriptObject& actor, ScriptObject& other)
        {
            if (ListHas(Field<ScriptArray>(m, actor, u"Touching"), &other))
                m.Event(actor, u"UnTouch", &other);
            RemoveTouching(m, actor, &other);
            RefuseTouchSteps(m, state, actor);
            RefuseTouchSteps(m, state, other);
            if (ListHas(Field<ScriptArray>(m, other, u"Touching"), &actor))
            {
                m.Event(other, u"UnTouch", &actor);
                RemoveTouching(m, other, &actor);
            }
        }

        // The others are told first when the actor itself stops to collide, and the actor when it has moved away.
        void EndAllTouches(ScriptMachine& m, const EngineState& state, ScriptObject& actor, bool others_first)
        {
            for (int32_t i = 0; i < Field<ScriptArray>(m, actor, u"Touching").count;)
            {
                ScriptObject* other = reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, actor, u"Touching").data)[i];
                if (!other)
                {
                    i++;
                    continue;
                }
                others_first ? EndTouch(m, state, *other, actor) : EndTouch(m, state, actor, *other);
                if (ListHas(Field<ScriptArray>(m, actor, u"Touching"), other))
                    throw ScriptError("actors that touch each other without an end"); // the original never comes back
            }
        }

        // 824A6390, for actors with nothing in the world that others could touch
        void FindTouching(ScriptMachine& m, const EngineState& state, ScriptObject& actor)
        {
            const ScriptObject* main = Field<ScriptObject*>(m, actor, u"CollisionComponent");
            ForComponents(m, actor, [&](ScriptObject& c) { // 8267AD68
                if (IsPrimitive(m, c) && Field<bool>(m, c, u"bAttached") && (&c == main || Field<bool>(m, c, u"AlwaysCheckCollision")) && Field<bool>(m, c, u"CollideActors"))
                    throw NotWritten("a search for touching actors");
            });
            EndAllTouches(m, state, actor, false);
        }

        // 824A5FE8
        void SetCollision(ScriptMachine& m, const EngineState& state, ScriptObject& actor, bool collide, bool block, bool ignore)
        {
            const bool before = Field<bool>(m, actor, u"bCollideActors");
            if (before == collide && Field<bool>(m, actor, u"bBlockActors") == block && Field<bool>(m, actor, u"bIgnoreEncroachers") == ignore)
                return;
            if (before && !collide)
                EndAllTouches(m, state, actor, true);
            const bool changes = Field<bool>(m, actor, u"bCollideActors") != collide;
            if (changes)
                ForComponents(m, actor, [&](ScriptObject& c) {
                    if (IsPrimitive(m, c) && Field<bool>(m, c, u"CollideActors"))
                        Detach(m, c);
                });
            Field<bool>(m, actor, u"bCollideActors") = collide;
            Field<bool>(m, actor, u"bBlockActors") = block;
            Field<bool>(m, actor, u"bIgnoreEncroachers") = ignore;
            if (changes && !Field<bool>(m, actor, u"bDeleteMe") && !actor.pending_kill && !actor.is_template)
                UpdateComponents(m, actor);
            if (collide && !before)
                FindTouching(m, state, actor);
            m.Event(actor, u"CollisionChanged");
            Field<bool>(m, actor, u"bNetDirty") = true;
        }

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

        // 824A5A18: the flags of a kind. Components in the world would have to leave it and come back.
        void ApplyCollisionType(ScriptMachine& m, ScriptObject& actor)
        {
            using enum CollisionType;
            ScriptObject* c = Field<ScriptObject*>(m, actor, u"CollisionComponent");
            if (!c)
                return;
            ForComponents(m, actor, [&](ScriptObject& one) {
                if (Field<bool>(m, one, u"bAttached"))
                    Detach(m, one);
            });
            if (Field<bool>(m, *c, u"bAttached"))
                throw NotWritten("the solid body of a component");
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
                break;
            }
            case None:
                collide = false;
                flag(u"CollideActors") = false;
                flag(u"BlockRigidBody") = false;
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
                flag(u"BlockActors") = flag(u"BlockRigidBody") = false;
                flag(u"BlockNonZeroExtent") = type != TouchWeapons;
                flag(u"BlockZeroExtent") = type != TouchAllButWeapons;
                break;
            default:
                collide = false;
            }
            Field<bool>(m, actor, u"BlockRigidBody") = flag(u"BlockRigidBody");
        }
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
            ScriptMachine& m = call.machine;
            ScriptObject& actor = *call.self;
            Field<uint8_t>(m, actor, u"CollisionType") = Field<uint8_t>(m, actor, u"ReplicatedCollisionType") = call.Get<uint8_t>(0);
            Field<bool>(m, actor, u"bNetDirty") = true;
            const bool before = Field<bool>(m, actor, u"bCollideActors");
            ApplyCollisionType(m, actor);
            const bool now = Field<bool>(m, actor, u"bCollideActors");
            if (now == before || !state.playing)
                return;
            if (now)
                FindTouching(m, state, actor);
            else
                EndAllTouches(m, state, actor, true);
        });
    }
}
