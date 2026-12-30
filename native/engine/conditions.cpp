#include "conditions.h"
#include "mind_ends.h"

#include "ai_orders.h"
#include "gadgets.h"
#include "hands.h"
#include "minds.h"
#include "pickup_places.h"
#include "sequences.h"
#include "thinking.h"
#include "volumes.h"
#include "world_checks.h"
#include "../core/scalar_math.h"

#include <array>
#include <cmath>
#include <iterator>
#include <ranges>
#include <string>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr uint8_t kBegins = 1, kGoesOn = 2; // m_Status of what a brain consists of
        constexpr uint8_t kAwake = 2;               // m_Status of a mind

        ScriptObject& The(ScriptMachine& m, ScriptObject* o)
        {
            if (!o)
                throw ScriptError("something that a condition needs is not there");
            return *m.Use(o);
        }
        ScriptObject& Needed(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return The(m, Field<ScriptObject*>(m, o, name)); }
        bool IsJust(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Use(&o)->type->id == m.Program().Find(cls); }
        bool IsOf(ScriptMachine& m, ScriptObject& o, ScriptObject* cls) { return !cls || m.Program().IsA(m.Use(&o)->type->id, m.Use(cls)->stored); } // of any class, if there is none

        // The services that a condition asks. 82D03908, 82C03C70, 82D03878, 82D037E8, 82D046E0
        struct Services
        {
            ScriptMachine& m;
            ScriptObject& condition;

            ScriptObject* Find(const char16_t* name, const char16_t* cls) const
            {
                return As(m, ServiceOf(m, Needed(m, Needed(m, condition, u"m_BrainWrapper"), u"m_Services"), name), cls);
            }
            ScriptObject& State() const { return The(m, Find(u"State", u"SHGameAI.SHAIServiceState")); }
            ScriptObject& Memory() const { return The(m, Find(u"Memory", u"SHGameAI.SHAIServiceMemory")); }
            ScriptObject& Resources() const { return The(m, Find(u"Resources", u"SHGameAI.SHAIServiceResources")); }
            ScriptObject* Input() const { return Find(u"Input", u"SHGameAI.SHAIServiceInput"); }
            ScriptObject* PlayerResources() const { return Find(u"Resources", u"SHGameAI.SHAIServiceResourcesPlayer"); }
        };

        ScriptObject* PersonOf(ScriptMachine& m, ScriptObject& agent) { return As(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"), u"SHGame.SHPawn"); }

        // 82D03BC0
        bool Compares(float a, uint8_t how, float b)
        {
            enum How : uint8_t { kLess, kNotMore, kSame, kNotLess, kMore };
            return how == kLess ? a < b : how == kNotMore ? a <= b : how == kSame ? a == b : how == kNotLess ? a >= b : how == kMore && a > b;
        }

        // 82CB9320
        bool IsWeaponOfKind(ScriptMachine& m, ScriptObject& kind, ScriptObject& weapon)
        {
            enum Way : uint8_t { kStrikes, kIsThrown, kShoots };
            enum Loaded : uint8_t { kWhatever, kHasSome, kHasMore };
            const uint8_t way = Field<uint8_t>(m, kind, u"m_WeaponType"), loaded = Field<uint8_t>(m, kind, u"m_FireAmmo");
            if (way > kShoots)
                return false;
            ScriptObject& spec = Needed(m, weapon, u"m_WeaponSpec");
            constexpr const char16_t* kWays[] = { u"m_XMelee", u"m_XThrow", u"m_XFire" };
            if (!Inside(m, The(m, Inside(m, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition")), kWays[way]).Get<bool>(u"m_Allowed"))
                return false;
            if (way != kShoots || loaded == kWhatever)
                return true;
            if (loaded == kHasSome)
                return Field<int32_t>(m, weapon, u"m_Ammo") > 0;
            ScriptObject* const person = loaded == kHasMore ? As(m, Field<ScriptObject*>(m, weapon, u"m_Owner"), u"SHGame.SHPawn") : nullptr;
            ScriptObject* const bag = person ? m.Use(Field<ScriptObject*>(m, *person, u"m_InventoryManager")) : nullptr;
            int32_t many = 0;
            if (bag)
                for (const ScriptArray& slots = Field<ScriptArray>(m, *bag, u"m_Slots"); const int32_t i : std::views::iota(0, slots.count))
                {
                    const Members slot = InList(m, *bag, u"m_Slots", slots, i);
                    if (ScriptObject* const ammo = As(m, slot.Get<ScriptObject*>(u"m_Item"), u"SHGame.SHInventory_Ammo"))
                        if (Field<uint8_t>(m, Needed(m, *ammo, u"m_AmmoDef"), u"m_GunType") == Inside(m, spec, u"m_30Fire").Get<uint8_t>(u"m_GunType"))
                            many += slot.Get<int32_t>(u"m_Amount");
                }
            return many > 0;
        }

        // Function 308 of what a sphere of influence covers
        bool Covers(ScriptMachine& m, EngineState& state, ScriptObject& area, const Vector& middle, const Vector& place)
        {
            const float x = middle.x - place.x, y = middle.y - place.y, z = middle.z - place.z;
            if (Is(m, area, u"SHGameAI.SHAIAreaCoveringVolume")) // 82CB82F8
            {
                ScriptObject* const volume = Field<ScriptObject*>(m, area, u"m_CoveringVolume");
                return volume && IsInVolume(m, state, *m.Use(volume), place);
            }
            if (Is(m, area, u"SHGameAI.SHAIAreaCoveringCylinder")) // 82CB7D88
            {
                const float radius = Field<float>(m, area, u"m_Radius");
                return MulAdd(y, y, x * x) < radius * radius && std::fabs(z) < Field<float>(m, area, u"m_Height");
            }
            if (Is(m, area, u"SHGameAI.SHAIAreaCoveringSphere")) // 82CB7FB8
            {
                const float radius = Field<float>(m, area, u"m_Radius");
                return MulAdd(y, y, MulAdd(x, x, z * z)) < radius * radius;
            }
            return false; // 82882AD0
        }

        // 82CBBEB0, 82D002A0: whether a place is in one of the spheres of influence, of a kind, that somebody may be in
        bool IsInSphereOf(ScriptMachine& m, EngineState& state, ScriptObject& agent, ScriptObject* cls, const Vector& place)
        {
            const ScriptArray& all = Field<ScriptArray>(m, agent, u"m_PotencialSpheresOfInfluence");
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject& one = The(m, At(all, i));
                if (!IsThere(m, one))
                    continue;
                ScriptObject& what = Needed(m, one, u"m_WrappedObject");
                if (!IsOf(m, what, cls) || !Is(m, what, u"SHGameAI.SHAISphereOfInfluence") || !Field<bool>(m, what, u"m_IsEnabled"))
                    continue;
                if (Covers(m, state, Needed(m, what, u"m_AreaCovering"), Field<Vector>(m, what, u"Location"), place))
                    return true;
            }
            return false;
        }
    }

    bool IsOfKind(ScriptMachine& m, EngineState& state, ScriptObject& kind, ScriptObject* who)
    {
        const auto just = [&](const char16_t* cls) { return IsJust(m, kind, cls); };
        const auto enough = [&](int32_t fits, int32_t all) {
            enum How : uint8_t { kAll, kAny };
            const uint8_t how = Field<uint8_t>(m, kind, u"m_Operation");
            return how == kAny ? fits > 0 : how == kAll && fits == all;
        };
        bool is = false;
        if (const bool any = just(u"SHGameAI.AIActorTypeDirectObject"); any || just(u"SHGameAI.AIActorTypeDirect")) // 82CB8568
        {
            const ScriptArray& classes = Field<ScriptArray>(m, kind, any ? u"m_ObjectType" : u"m_ActorType");
            int32_t fits = 0;
            for (int32_t i = 0; who && i < classes.count; i++) // 82D03AE0
                fits += IsOf(m, *who, At(classes, i));
            is = who && enough(fits, classes.count);
        }
        else if (just(u"SHGameAI.AIActorTypeIndirect")) // 82CB87D8
        {
            const ScriptArray& parts = Field<ScriptArray>(m, kind, u"m_SubTest");
            int32_t fits = 0;
            for (int32_t i = 0; i < parts.count; i++)
                fits += IsOfKind(m, state, The(m, At(parts, i)), who);
            is = enough(fits, parts.count);
        }
        else if (just(u"SHGameAI.AIActorTypeWhatever")) // 82A84CA8
            is = true;
        else if (just(u"SHGameAI.AIActorTypeNone")) // 82CAF6A8
            is = !who;
        else if (just(u"SHGameAI.AIActorTypeSmashableActor")) // 82CB91F0
        {
            ScriptObject* const thing = As(m, who, u"SHGame.SmashableActor");
            is = thing && Field<uint8_t>(m, *thing, u"State") == Field<uint8_t>(m, kind, u"m_SmashableState");
        }
        else if (just(u"SHGameAI.AIActorTypeWeapon")) // 82CB9320
        {
            if (ScriptObject* const weapon = As(m, who, u"SHGame.SHInventory_Weapon"))
                is = IsWeaponOfKind(m, kind, *weapon);
        }
        else if (just(u"SHGameAI.AIActorTypeItemID")) // 82CB8F18
        {
            if (ScriptObject* const item = As(m, who, u"SHGame.SHInventory"))
                is = CompareText(Inside(m, Needed(m, *item, u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID"), Field<std::u16string>(m, kind, u"m_ItemID")) == 0;
        }
        else if (just(u"SHGameAI.AIActorTypeInVolume")) // 82CB8D40
        {
            if (ScriptObject* const actor = As(m, who, u"Engine.Actor"))
            {
                const ScriptArray& touches = Field<ScriptArray>(m, *actor, u"Touching");
                for (int32_t i = 0; i < touches.count && !is; i++)
                    is = IsOfKind(m, state, Needed(m, kind, u"m_SupportedVolumes"), At(touches, i));
            }
        }
        else if (just(u"SHGameAI.AIActorTypeInMySphere")) // 82CB8BA0
        {
            if (ScriptObject* const actor = As(m, who, u"Engine.Actor"))
                is = IsInSphereOf(m, state, Needed(m, Services{ m, kind }.State(), u"m_Me"), Field<ScriptObject*>(m, kind, u"m_SphereOfInfluence"), Field<Vector>(m, *actor, u"Location"));
        }
        else if (just(u"SHGameAI.AIActorTypeZAngleTo")) // 82CB95F0
        {
            if (ScriptObject* const actor = As(m, who, u"Engine.Actor"))
            {
                const Vector from = PlaceOf(m, Needed(m, Services{ m, kind }.State(), u"m_Me")), to = Field<Vector>(m, *actor, u"Location");
                const float x = to.x - from.x, y = to.y - from.y, z = to.z - from.z, square = MulAdd(x, x, MulAdd(z, z, y * y));
                float up = square == 1.0f ? z : square < 1.0e-8f ? 0.0f : float(1.0 / std::sqrt(double(square))) * z;
                up = up < -1.0f ? -1.0f : up < 1.0f ? up : 1.0f;
                is = Compares(float(double(float(Asin(up))) * 57.29577951308232), Field<uint8_t>(m, kind, u"m_Operation"), Field<float>(m, kind, u"m_DesiredAngle"));
            }
        }
        else if (IsJust(m, kind, u"SHGameAI.AIActorTypePawn")) // 82CB9070: what that person's own mind says
        {
            ScriptObject* const person = As(m, who, u"SHGame.SHPawn");
            if (ScriptObject* const orders = person ? TakesOrders(m, person) : nullptr)
            {
                ScriptObject& condition = Needed(m, kind, u"m_State");
                JoinMind(m, condition, Field<ScriptObject*>(m, *orders, u"m_BrainWrapper"));
                ReplaceSettings(m, condition), BeginThought(m, state, condition);
                ReplaceSettings(m, condition), GoOnThinking(m, state, condition);
                is = HoldsAsWanted(m, state, condition);
                Finish(m, state, condition);
                LeavePart(m, condition);
            }
        }
        else
            throw NotWritten("whether somebody is of another kind");
        return is != Field<bool>(m, kind, u"m_Negated");
    }

    Vector PlaceOf(ScriptMachine& m, ScriptObject& agent)
    {
        if (Is(m, agent, u"SHGameAI.AIAgentInventory"))
            throw NotWritten("where an agent of another kind is");
        if (Is(m, agent, u"SHGameAI.AIAgentPseudoActor")) // 82CBC518
            return Field<Vector>(m, agent, u"m_PseudoPosition");
        ScriptObject* const actor = As(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"), u"Engine.Actor"); // 82CBAEF8, 82CBBA88
        Vector at = actor ? Field<Vector>(m, *actor, u"Location") : Vector{};
        if (Is(m, agent, u"SHGameAI.AIAgentInteract")) // 82CBB4A0
            at.z += 40.0f;
        return at;
    }

    std::vector<ScriptObject*> ThingsHeld(ScriptMachine& m, EngineState& state, ScriptObject& agent, uint8_t where, ScriptObject* kind)
    {
        enum Where : uint8_t { kFirstPoint, kInHolster, kHidden, kAnywhere };
        ScriptObject *const person = PersonOf(m, agent), *const bag = person ? m.Use(Field<ScriptObject*>(m, *person, u"m_InventoryManager")) : nullptr;
        std::vector<ScriptObject*> all;
        if (!bag || where > kAnywhere)
            return all;
        for (int32_t i = Field<ScriptArray>(m, *bag, u"m_Slots").count; i-- > 0;)
        {
            ScriptObject* const thing = m.Use(InList(m, *bag, u"m_Slots", Field<ScriptArray>(m, *bag, u"m_Slots"), i).Get<ScriptObject*>(u"m_Item"));
            if ((where == kFirstPoint && Field<int32_t>(m, The(m, thing), u"m_AttachPointIndex") != 0) || (where == kInHolster && !Field<bool>(m, The(m, thing), u"m_InHolster")) ||
                (where == kHidden && thing != Field<ScriptObject*>(m, *bag, u"m_Hidden")))
                continue;
            if (!kind || IsOfKind(m, state, The(m, kind), thing))
                all.push_back(thing);
        }
        return all;
    }

    int32_t InputMeant(ScriptMachine& m, EngineState& state, ScriptObject& id, const ScriptArray& inputs, ScriptObject& part)
    {
        const auto just = [&](const char16_t* cls) { return IsJust(m, id, cls); };
        const auto named = [&](ScriptObject& input, const char16_t* name) { return Field<ScriptName>(m, input, u"m_ID") == Field<ScriptName>(m, id, name); };
        const auto last = [&](const auto& fits) {
            for (int32_t i = inputs.count; i-- > 0;)
                if (ScriptObject& input = The(m, At(inputs, i)); fits(input))
                    return i;
            return -1;
        };
        // The place that an input is about
        const auto place = [&](ScriptObject& input) -> ScriptObject* {
            return Is(m, input, u"SHGame.SHAIServiceRequestInputInteract") && named(input, u"m_InputID") ? As(m, Field<ScriptObject*>(m, input, u"m_InteractionAgent"), u"SHGameAI.AIAgentInteract") : nullptr;
        };
        if (just(u"SHGameAI.SHAIPlayerInputID")) // 82CCA858
            return last([&](ScriptObject& input) { return named(input, u"m_InputID"); });
        if (just(u"SHGameAI.SHAIPlayerInputIDAttackReleased")) // 82CCA900: the first one, unless the attack still waits before it
        {
            bool attacked = false;
            for (int32_t i = 0; i < inputs.count; i++)
            {
                ScriptObject& input = The(m, At(inputs, i));
                if (named(input, u"m_AttackID"))
                    attacked = true;
                else if (named(input, u"m_InputID"))
                    return attacked ? -1 : i;
            }
            return -1;
        }
        if (just(u"SHGameAI.SHAIPlayerInputEquip")) // 82CCA6F0
            return last([&](ScriptObject& input) {
                ScriptObject* const thing = named(input, u"m_InputID") ? Field<ScriptObject*>(m, input, u"m_ContextDependentVariable") : nullptr;
                return thing && IsOfKind(m, state, Needed(m, id, u"m_ItemType"), thing);
            });
        if (just(u"SHGameAI.SHAIPlayerInputInteraction") || just(u"SHGameAI.SHAIPlayerInputInteractionAnyBut")) // 82CCAA38, 82CB71D8; 82CCAC40
        {
            const ScriptArray& ways = Field<ScriptArray>(m, id, u"m_InteractionIds");
            const bool others = just(u"SHGameAI.SHAIPlayerInputInteractionAnyBut") || Field<bool>(m, id, u"m_InteractionsExcludeRequired");
            return last([&](ScriptObject& input) {
                ScriptObject* const there = place(input);
                const auto* const first = reinterpret_cast<const uint8_t*>(ways.data);
                return there && (std::find(first, first + ways.count, Field<uint8_t>(m, *there, u"m_InteractionId")) != first + ways.count) != others;
            });
        }
        if (just(u"SHGameAI.SHAIPlayerInputInteractionPickUp")) // 82CCAEE8
        {
            constexpr uint8_t kPicksUp = 7; // m_InteractionId
            ScriptObject& kind = Needed(m, id, u"m_ItemTypeCheck");
            if (!IsComplete(m, kind))
                return -1;
            return last([&](ScriptObject& input) {
                ScriptObject* const there = place(input);
                if (!there || Field<uint8_t>(m, *there, u"m_InteractionId") != kPicksUp)
                    return false;
                ScriptObject* const thing = ThingToPickUp(m, state, The(m, As(m, Field<ScriptObject*>(m, *there, u"m_WrappedObject"), u"Engine.Actor")));
                if (!IsOfKind(m, state, kind, thing))
                    return false;
                if (!Field<bool>(m, id, u"m_ItemIDInInventoryCheckRequired"))
                    return true;
                ScriptObject& same = Needed(m, id, u"m_IDChecker");
                Field<std::u16string>(m, same, u"m_ItemID") = Inside(m, Needed(m, The(m, thing), u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID");
                return !ThingsHeld(m, state, Needed(m, Services{ m, part }.State(), u"m_Me"), 3, &same).empty(); // 82CBC128
            });
        }
        throw NotWritten("another kind of the player's inputs");
    }

    namespace
    {
        // 82CEF590, 82CEF4B0
        bool IsEnemyClose(ScriptMachine& m, EngineState& state, ScriptObject& condition, const Services& ask)
        {
            ScriptObject& resources = ask.Resources();
            ScriptObject& memory = ask.Memory();
            const Vector here = Field<Vector>(m, Needed(m, resources, u"m_Position"), u"m_Act");
            const auto close = [&](ScriptObject* enemy) {
                if (!enemy || !IsThere(m, The(m, enemy)))
                    return false;
                const Vector there = PlaceOf(m, *enemy);
                const float x = here.x - there.x, y = here.y - there.y, z = here.z - there.z, most = Field<float>(m, condition, u"m_Distance");
                if (!(MulAdd(x, x, MulAdd(z, z, y * y)) < most * most))
                    return false;
                ScriptObject* const kind = Field<ScriptObject*>(m, condition, u"m_EnemyType");
                return !kind || IsOfKind(m, state, The(m, kind), PersonOf(m, *enemy));
            };
            if (!Field<bool>(m, condition, u"m_UnknownEnemyCheckRequired"))
                return close(Field<ScriptObject*>(m, memory, u"m_PriorityEnemy"));
            const ScriptArray& all = Field<ScriptArray>(m, memory, u"m_MyEnemies");
            for (int32_t i = 0; i < all.count; i++)
                if (close(At(all, i)))
                    return true;
            return false;
        }

        // 82CBC020: whether a person is in one of their states
        bool IsInState(ScriptMachine& m, ScriptObject* agent, uint8_t which)
        {
            ScriptObject* const person = agent ? PersonOf(m, The(m, agent)) : nullptr;
            if (!person || which >= 64)
                return false;
            const auto words = Field<std::array<uint32_t, 2>>(m, *person, u"m_PawnState"); // 82C1A710
            return (uint64_t(words[0]) << 32 | words[1]) >> which & 1;
        }

        // 82CF4748
        bool HasWeapon(ScriptMachine& m, ScriptObject& condition, ScriptObject& now)
        {
            const auto wants = [&](const char16_t* what) { return Field<bool>(m, condition, what); };
            const auto has = [&](const char16_t* what) { return Field<bool>(m, now, what); };
            if ((has(u"m_ThrowWeaponReady") && wants(u"m_Throw")) || (has(u"m_WeaponReady") && wants(u"m_Melee")))
                return true;
            return has(u"m_FireWeaponReady") && wants(u"m_Fire") && (!wants(u"m_FireAmmoLoaded") || Field<int32_t>(m, now, u"m_FireWeaponAmmoActual") > 0) &&
                   (!wants(u"m_FireAmmoAvailable") || Field<int32_t>(m, now, u"m_FireWeaponAmmoAvailable") > 0);
        }

        // 82CEE0F8, 82CF0B80
        bool ComparesTo(ScriptMachine& m, ScriptObject& condition, uint8_t now)
        {
            enum How : uint8_t { kLess = 0, kSame = 2, kMore = 4 };
            const uint8_t how = Field<uint8_t>(m, condition, u"m_DifficultyCompare"), wanted = Field<uint8_t>(m, condition, u"m_Difficulty");
            return (how == kSame && now == wanted) || (how == kLess && now < wanted) || (how == kMore && now > wanted);
        }

        // 82CF38C8: whether the player moves a stick further than that
        bool HasInput(ScriptMachine& m, ScriptObject& condition, ScriptObject* input)
        {
            if (!input)
                return false;
            constexpr const char16_t* kWays[] = { u"m_InputMoveGlobal", u"m_CameraRotation", u"m_CameraInputVector" };
            const uint8_t which = Field<uint8_t>(m, condition, u"m_Direction");
            const Vector way = which < std::size(kWays) ? Field<Vector>(m, *input, kWays[which]) : Vector{};
            const float least = Field<float>(m, condition, u"m_DeadZone");
            return MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y)) > least * least;
        }

        // 82CF3A70, 82CF3AE8: what is asked for, or else what goes on
        bool IsPlaying(ScriptMachine& m, ScriptObject& resources, const char16_t* which)
        {
            ScriptObject& holder = Needed(m, resources, which);
            ScriptObject* const action = Field<ScriptObject*>(m, holder, Field<ScriptObject*>(m, holder, u"m_KeyOwner") ? u"m_Req" : u"m_Act");
            return action && Field<uint8_t>(m, The(m, action), u"m_Status") == kBegins;
        }

        // 82CF3B60: whether an attack may still become a fight at close quarters
        bool MayBecomeClose(ScriptMachine& m, ScriptObject& resources)
        {
            constexpr uint8_t kGrabs = 1; // m_AttackType
            ScriptObject* const agent = Field<ScriptObject*>(m, resources, u"m_AttackInProgress");
            ScriptObject* const attack = agent ? As(m, Field<ScriptObject*>(m, The(m, agent), u"m_WrappedObject"), u"SHGame.ScreamerActionAttack") : nullptr;
            return attack && Field<uint8_t>(m, *attack, u"m_AttackType") == kGrabs && Field<bool>(m, *attack, u"m_CloseCombatInitPhasePossible");
        }

        // ---- What the mind keeps ----

        // 82CF2358: that of the mind, or the one that all minds share
        void FindMemory(ScriptMachine& m, EngineState& state, ScriptObject& condition)
        {
            enum Whose : uint8_t { kOwn, kShared };
            const uint8_t whose = Field<uint8_t>(m, condition, u"m_MemoryType");
            ScriptObject*& memory = Field<ScriptObject*>(m, condition, u"m_Memory");
            memory = nullptr;
            if (whose == kOwn)
                memory = Services{ m, condition }.Find(u"Memory", u"SHGameAI.SHAIServiceMemory");
            else if (ScriptObject* const manager = whose == kShared ? As(m, state.thoughts, u"SHGameAI.SHAIManager") : nullptr)
                memory = As(m, ServiceOf(m, Needed(m, *manager, u"m_Services"), u"Memory"), u"SHGameAI.SHAIServiceMemoryBase"); // 82C03578
        }
        ScriptObject* Kept(ScriptMachine& m, EngineState& state, ScriptObject& condition, const char16_t* name, const char16_t* cls = nullptr) // 82D01BA8, 82D01B58
        {
            ScriptObject* const memory = m.Use(Field<ScriptObject*>(m, condition, u"m_Memory"));
            ScriptObject* const kept = memory ? m.Use(KeptInMind(m, state, *memory, Field<ScriptName>(m, condition, name))) : nullptr;
            return cls ? As(m, kept, cls) : kept;
        }
        float KeptNumber(ScriptMachine& m, EngineState& state, ScriptObject& condition)
        {
            ScriptObject* const number = Kept(m, state, condition, u"m_MemRec", u"SHGameAI.SHAIHolderFloat");
            return number ? Field<float>(m, *number, u"m_Value") : 0.0f;
        }
        bool IsAsNumber(ScriptMachine& m, EngineState& state, ScriptObject& condition) // 82CF2758: the number, or how much it has changed
        {
            if (Field<ScriptName>(m, condition, u"m_MemRec") == ScriptName{} || !Field<ScriptObject*>(m, condition, u"m_Memory"))
                return false;
            const float now = KeptNumber(m, state, condition), wanted = Field<float>(m, condition, u"m_CmpVal");
            const uint8_t how = Field<uint8_t>(m, condition, u"m_CmpOp");
            if (Field<bool>(m, condition, u"m_DirectCompare"))
                return Compares(now, how, wanted);
            float& last = Field<float>(m, condition, u"m_LastValue");
            const float change = now - last;
            last = now;
            return Compares(change, how, wanted);
        }
        bool IsExpired(ScriptMachine& m, EngineState& state, ScriptObject& condition) // 82CF4410, 82CF5C78
        {
            ScriptObject* const until = Kept(m, state, condition, u"m_TimeStampName", u"SHGameAI.SHAIHolderFloat");
            return !until || !(Field<float>(m, The(m, WorldInfo(state)), u"TimeSeconds") < Field<float>(m, *until, u"m_Value"));
        }

        // ---- What the player does ----

        // 82CF06C8: whether an enemy is near, was drawn not long ago, and is in the middle of the picture with nothing before them
        bool SeesEnemy(ScriptMachine& m, EngineState& state, ScriptObject& condition, const Services& ask)
        {
            ScriptObject &body = ask.Resources(), &memory = ask.Memory(), &now = ask.State(), &input = The(m, ask.Input());
            const Vector here = Field<Vector>(m, Needed(m, body, u"m_Position"), u"m_Act"), eye = Field<Vector>(m, input, u"m_CameraPosition"), ahead = Field<Vector>(m, input, u"m_CameraRotation");
            const float middle = float(Cos(double(float(double(Field<float>(m, input, u"m_CameraFOV")) * 0x1.1df46a2529d39p-6)))); // it is in degrees
            const ScriptArray& all = Field<ScriptArray>(m, memory, u"m_MyEnemies");
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject* const enemy = m.Use(At(all, i));
                if (!enemy)
                    continue;
                const Vector there = PlaceOf(m, *enemy);
                const float most = Field<float>(m, condition, u"m_Distance"), x = here.x - there.x, y = here.y - there.y, z = here.z - there.z;
                if (!(MulAdd(x, x, MulAdd(z, z, y * y)) < most * most))
                    continue;
                ScriptObject* const actor = As(m, Field<ScriptObject*>(m, *enemy, u"m_WrappedObject"), u"Engine.Actor"); // function 340, 82CBB138
                if (!((actor ? Field<float>(m, *actor, u"LastRenderTime") : 0.0f) - Field<float>(m, now, u"m_Time") < 1.0f))
                    continue;
                if (ScriptObject* const kind = Field<ScriptObject*>(m, condition, u"m_EnemyType"); kind && !IsOfKind(m, state, The(m, kind), PersonOf(m, *enemy)))
                    continue;
                if (Field<uint8_t>(m, condition, u"m_VisibilityType") == 0)
                    return true;
                Vector way{ there.x - eye.x, there.y - eye.y, there.z - eye.z };
                if (const float square = MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)); square != 1.0f)
                {
                    if (square < 0x1.5798eep-27f)
                        way = {};
                    else
                    {
                        const float by = float(1.0 / std::sqrt(double(square)));
                        way = { by * way.x, way.y * by, way.z * by };
                    }
                }
                if (!(MulAdd(way.x, ahead.x, MulAdd(ahead.z, way.z, ahead.y * way.y)) > middle))
                    continue;
                constexpr uint32_t kWhat = kTraceMovers | kTraceLevel | kTraceVolumes | kTraceOthers | kTraceBlocking | kTraceLevelGeometry | 0x400 | kTraceTerrain;
                static_assert(kWhat == 9438);
                ScriptObject* const me = As(m, Field<ScriptObject*>(m, Needed(m, now, u"m_Me"), u"m_WrappedObject"), u"Engine.Actor");
                ScriptObject* const hit = WorldLine(m, state, me, eye, PlaceOf(m, *enemy), { 1.0f, 1.0f, 1.0f }, kWhat).actor;
                if (!hit || hit == actor)
                    return true;
            }
            return false;
        }

        // 82CEE620, 82B4A180: whether the camera does that, or something that stands for it
        bool HasCamera(ScriptMachine& m, ScriptObject& condition, ScriptObject* input)
        {
            if (!input)
                return false;
            ScriptObject &now = The(m, Field<ScriptObject*>(m, *input, u"m_CameraMode")), *const wanted = Field<ScriptObject*>(m, condition, u"m_CameraMode");
            if (!wanted)
                return false;
            if (wanted == &now)
                return true;
            ScriptObject& mode = The(m, m.DefaultObject(&now));
            for (const char16_t* other : { u"ZoomedMode", u"NormalMode", u"OtherWorldMode", u"NormalWorldMode" })
                if (Field<ScriptObject*>(m, mode, other) == wanted)
                    return true;
            return false;
        }

        // 82CF1308
        bool Attacks(ScriptMachine& m, ScriptObject& condition, ScriptObject& resources)
        {
            enum Type : uint8_t { kShoots, kStrikes, kThrows };
            ScriptObject* const agent = m.Use(Field<ScriptObject*>(m, resources, u"m_AttackInProgress"));
            ScriptObject* const action = agent ? m.Use(Field<ScriptObject*>(m, *agent, u"m_WrappedObject")) : nullptr;
            const auto wants = [&](const char16_t* what) { return Field<bool>(m, condition, what); };
            if (action && Is(m, *action, u"SHGame.PawnActionAttackStandard"))
            {
                const uint8_t type = Field<uint8_t>(m, *action, u"m_Type");
                if ((type == kShoots && wants(u"m_Fire")) || (type == kThrows && wants(u"m_Throw")))
                    return true;
                if (type == kStrikes && wants(u"m_Melee"))
                    return !(Field<float>(m, *action, u"m_PowerAttackCharge") < Field<float>(m, condition, u"m_PowerChargeValue")) == wants(u"m_PowerChargeGreaterThenOrEqual");
            }
            return action && Is(m, *action, u"SHGame.PawnActionAttackSpecial") && wants(u"m_Special");
        }

        // 82CEEF30: whether something wants to hurt the person now
        bool IsHurt(ScriptMachine& m, ScriptObject& condition, ScriptObject& input)
        {
            const ScriptArray& all = Field<ScriptArray>(m, input, u"m_OtherRequests");
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject* const request = As(m, At(all, i), u"SHGameAI.SHAIServiceRequestDamage");
                if (!request)
                    continue;
                bool fits = true;
                if (Field<bool>(m, condition, u"m_CheckDamageTypeRequired"))
                {
                    ScriptObject *const cls = m.Use(Inside(m, Needed(m, *request, u"m_DamageInfo"), u"m_PawnDamageInfo").Get<ScriptObject*>(u"m_DamageType")), *const wanted = m.Use(Field<ScriptObject*>(m, condition, u"m_DamageType"));
                    fits = cls && wanted && m.Program().IsA(cls->stored, wanted->stored);
                }
                if (fits && Field<bool>(m, condition, u"m_CheckAttackTypeRequired"))
                    fits = Inside(m, Needed(m, *request, u"m_DamageInfo"), u"m_PawnDamageInfo").Get<uint8_t>(u"m_OriginalAttackType") == Field<uint8_t>(m, condition, u"m_AttackType");
                if (fits)
                    return true;
            }
            return false;
        }

        // ---- What somebody has ----

        // Conditions that are one yes or no of what the service about a character's state knows
        struct Flag
        {
            const char16_t* cls;
            const char16_t* name;
        };
        constexpr Flag kFlags[] = {
            { u"SHGameAI.SHAIStateCinematicMode", u"m_CinematicMode" },              // 82CEE960
            { u"SHGameAI.SHAIStateGameReady", u"m_GameReady" },                      // 82CF0C20
            { u"SHGameAI.SHAIStateHasWeaponFire", u"m_FireWeaponReady" },            // 82CF0DB8
            { u"SHGameAI.SHAIStateIAmAttacker", u"m_Attacker" },                     // 82CF0EF0
            { u"SHGameAI.SHAIStateIsBlocking", u"m_Blocking" },                      // 82CF4A70
            { u"SHGameAI.SHAIStateIsInCombat", u"m_InCombat" },                      // 82CF4AA0
            { u"SHGameAI.SHAIStateIsInStrafeMode", u"m_InStrafeMode" },              // 82CF4B48
            { u"SHGameAI.SHAIStateIsInteracting", u"m_Interacting" },                // 82CF4B78
            { u"SHGameAI.SHAIStateIsKnockedDown", u"m_KnockedDown" },                // 82CF4BA8
            { u"SHGameAI.SHAIStateIsLookAtEnabled", u"m_LookAtEnabled" },            // 82CF1B10
            { u"SHGameAI.SHAIStateIsStunned", u"m_Stunned" },                        // 82CF4C88
            { u"SHGameAI.SHAIStateLocomotionFrozen", u"m_LocomotionStyleFrozen" },   // 82CF1FB8
            { u"SHGameAI.SHAIStatePlayer", u"m_PlayerDriven" },                      // 82CF35B8
            { u"SHGameAI.SHAIStateScriptDriven", u"m_ScriptDriven" },                // 82CF4CB8
        };

        // What the player asks for, or what is done of it
        struct Request
        {
            const char16_t* cls;
            const char16_t* asked;
            const char16_t* done;
        };
        constexpr Request kRequests[] = {
            { u"SHGameAI.SHAIStateBlocking", u"m_BlockingDesired", u"m_Blocking" },                  // 82CEE5A0
            { u"SHGameAI.SHAIStateCameraReverted", u"m_CameraRevertingDesired", u"m_CameraReverting" }, // 82CEE7A8
            { u"SHGameAI.SHAIStateCameraZoomed", u"m_CameraZoomingDesired", u"m_CameraZooming" },    // 82CEE8E0
            { u"SHGameAI.SHAIStateRunning", u"m_RunningDesired", u"m_Running" },                     // 82CF4108
            { u"SHGameAI.SHAIStateStrafing", u"m_StrafingDesired", u"m_Strafing" },                  // 82CF42F0
        };

        enum class Kind { kNone, kAll, kAny, kClause, kLasting, kDamage, kFlag, kRequest, kSimple };
        struct Entry
        {
            Kind kind = Kind::kNone;
            const Flag* flag = nullptr;
            const Request* request = nullptr;
            bool (*holds)(ScriptMachine&, EngineState&, ScriptObject&, const Services&) = nullptr;

            bool IsMany() const { return kind == Kind::kAll || kind == Kind::kAny || kind == Kind::kClause || kind == Kind::kLasting; }
        };
        struct Simple
        {
            const char16_t* cls;
            bool (*holds)(ScriptMachine&, EngineState&, ScriptObject&, const Services&);
        };
        const Simple kSimple[] = {
            { u"OurGameAI.AIStateAlwaysIn", [](ScriptMachine&, EngineState&, ScriptObject&, const Services&) { return true; } }, // 82A84CA8
            { u"OurGameAICommon.AIStateIsBehaviourActive", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services&) { return IsDone(m, Needed(m, condition, u"m_ParentDesire")); } }, // 82AB5360
            { u"SHGameAI.SHAIStateStunImunity", [](ScriptMachine& m, EngineState& state, ScriptObject&, const Services& ask) { // 82CF4370
                 ScriptObject* const spared = As(m, KeptInMind(m, state, ask.Memory(), m.NameFrom(u"AI_StunImunity")), u"SHGameAI.SHAIMemStunImunityInfo");
                 return spared && Field<float>(m, ask.State(), u"m_Time") < Field<float>(m, *spared, u"m_EndImunity");
             } },
            { u"SHGameAI.SHAIStateMemDataPresent", [](ScriptMachine& m, EngineState& state, ScriptObject& condition, const Services&) { return Kept(m, state, condition, u"m_MemoryTag") != nullptr; } }, // 82CF1FE8
            { u"SHGameAI.SHAIStateMemTypedDataPresent", [](ScriptMachine& m, EngineState& state, ScriptObject& condition, const Services&) { // 82CF29F0
                 ScriptObject* const kept = Kept(m, state, condition, u"m_MemoryTag");
                 return kept && IsOf(m, *kept, Field<ScriptObject*>(m, condition, u"m_DataType"));
             } },
            { u"SHGameAI.SHAIStateMemTypedDataCompare_Float", [](ScriptMachine& m, EngineState& state, ScriptObject& condition, const Services&) { return IsAsNumber(m, state, condition); } },
            { u"SHGameAI.SHAIStateTimeStampExpired", [](ScriptMachine& m, EngineState& state, ScriptObject& condition, const Services&) { return IsExpired(m, state, condition); } },
            { u"SHGameAI.SHAIStateEnemyVisibleByPlayer", SeesEnemy },
            { u"SHGameAI.SHAIStateCamera", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { return HasCamera(m, condition, ask.Input()); } },
            { u"SHGameAI.SHAIStateIsAtacking", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { return Attacks(m, condition, ask.Resources()); } },
            { u"SHGameAI.SHAIStateDamageRequest", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { return IsHurt(m, condition, The(m, ask.Input())); } },
            { u"SHGameAI.SHAIStateInventory", [](ScriptMachine& m, EngineState& state, ScriptObject& condition, const Services& ask) { // 82CF1168
                 ScriptObject* const me = m.Use(Field<ScriptObject*>(m, ask.State(), u"m_Me"));
                 return me && !ThingsHeld(m, state, *me, Field<uint8_t>(m, condition, u"m_ItemPlacement"), Field<ScriptObject*>(m, condition, u"m_ItemType")).empty(); // 82CBC128
             } },
            { u"SHGameAI.SHAIStateInputRequest", [](ScriptMachine& m, EngineState& state, ScriptObject& condition, const Services& ask) { // 82CF1068
                 ScriptObject* const id = m.Use(Field<ScriptObject*>(m, condition, u"m_InputID"));
                 return id && InputMeant(m, state, *id, Field<ScriptArray>(m, The(m, ask.Input()), u"m_InputRequestsBuffered"), ask.condition) != -1;
             } },
            { u"SHGameAI.SHAIStatePlayerCommandInProgress", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { // 82CF3608
                 ScriptObject& input = The(m, ask.Input());
                 const ScriptArray& all = Field<ScriptArray>(m, input, u"m_ActualPlayerCommands");
                 if (!Field<bool>(m, condition, u"m_SemanticTagCheckRequired"))
                     return all.count != 0;
                 for (int32_t i = 0; i < all.count; i++)
                     if (InList(m, input, u"m_ActualPlayerCommands", all, i).Get<ScriptName>(u"m_SemanticTag") == Field<ScriptName>(m, condition, u"m_SemanticTag"))
                         return true;
                 return false;
             } },
            { u"SHGameAI.SHAIStateIsInSphereOfInfluence", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { // 82CF1890, 82CBBB38
                 ScriptObject& me = Needed(m, ask.State(), u"m_Me");
                 const ScriptArray& all = Field<ScriptArray>(m, me, u"m_SpheresOfInfluence");
                 for (int32_t i = 0; i < all.count; i++)
                     if (ScriptObject& sphere = The(m, At(all, i)); IsThere(m, sphere) && IsOf(m, Needed(m, sphere, u"m_WrappedObject"), Field<ScriptObject*>(m, condition, u"m_SphereOfInfluence")))
                         return true;
                 return false;
             } },
            { u"SHGameAI.SHAIStateIsOnActionPoint", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { // 82CF1C80
                 ScriptObject* const point = m.Use(Field<ScriptObject*>(m, ask.State(), u"m_ActionPoint"));
                 if (!point || !IsThere(m, *point))
                     return false;
                 ScriptObject* const cls = Field<ScriptObject*>(m, condition, u"m_Entity");
                 return !cls || IsOf(m, The(m, As(m, Field<ScriptObject*>(m, *point, u"m_WrappedObject"), u"SHGame.EntityBase")), cls);
             } },
            { u"SHGameAI.SHAIStateHealthPercentage", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { // 82CF0DE8
                 return !(Field<float>(m, ask.State(), u"m_HealthPercentage") > Field<float>(m, condition, u"m_HealthPercentage")) == Field<bool>(m, condition, u"m_LowerOrEqual");
             } },
            { u"SHGameAI.SHAIStateEnemyClose", IsEnemyClose },
            { u"SHGameAI.SHAIStateMy", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { // 82CF0C50, 82CF2BC0
                 return IsInState(m, Field<ScriptObject*>(m, ask.State(), u"m_Me"), Field<uint8_t>(m, condition, u"m_PawnState"));
             } },
            { u"SHGameAI.SHAIStateEnemy", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { // 82CEF120
                 return IsInState(m, Field<ScriptObject*>(m, ask.Memory(), u"m_PriorityEnemy"), Field<uint8_t>(m, condition, u"m_PawnState"));
             } },
            { u"SHGameAI.SHAIStateHasEnemy", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return Field<ScriptObject*>(m, ask.Memory(), u"m_PriorityEnemy") != nullptr; } }, // 82CF0D58
            { u"SHGameAI.SHAIStateHasLeader", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return Field<ScriptObject*>(m, ask.Memory(), u"m_Leader") != nullptr; } }, // 82CF0D88
            { u"SHGameAI.SHAIStateHasWeapon", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { return HasWeapon(m, condition, ask.State()); } },
            { u"SHGameAI.SHAIStateAdventureDifficulty", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { return ComparesTo(m, condition, Field<uint8_t>(m, ask.State(), u"m_AdventureDifficulty")); } },
            { u"SHGameAI.SHAIStateGameDifficulty", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { return ComparesTo(m, condition, Field<uint8_t>(m, ask.State(), u"m_GameDifficulty")); } },
            { u"SHGameAI.SHAIStateLocomotion", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { // 82CF1E28
                 return Field<ScriptObject*>(m, ask.State(), u"m_LocomotionStyle") == Field<ScriptObject*>(m, condition, u"m_LocomotionStyleType");
             } },
            { u"SHGameAI.SHAIStateIsInCloseCombat", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { // 82CF1718
                 ScriptObject* const enemy = Field<ScriptObject*>(m, ask.State(), u"m_CloseCombatEnemy");
                 ScriptObject* const person = enemy ? PersonOf(m, The(m, enemy)) : nullptr;
                 return person && IsOf(m, *person, Field<ScriptObject*>(m, condition, u"m_SpecificPawn"));
             } },
            { u"SHGameAI.SHAIStateIsPushingObject", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { // 82CF4C28
                 ScriptObject* const pushed = Field<ScriptObject*>(m, ask.State(), u"m_PushedObject");
                 return pushed && IsThere(m, The(m, pushed));
             } },
            { u"SHGameAI.SHAIStateIsPeeking", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { // 82CF4BD8
                 ScriptObject* const door = Field<ScriptObject*>(m, ask.State(), u"m_DoorPeeked");
                 return door && Field<ScriptObject*>(m, The(m, door), u"m_WrappedObject");
             } },
            { u"SHGameAI.SHAIStateIsBeingInjured", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return Field<ScriptObject*>(m, ask.Resources(), u"m_DamageInProgress") != nullptr; } }, // 82CF16E8
            { u"SHGameAI.SHAIStatePotentialCloseCombatInitiation", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return MayBecomeClose(m, ask.Resources()); } },
            { u"SHGameAI.SHAIStatePlayingBodyAnimation", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return IsPlaying(m, ask.Resources(), u"m_AnimBody"); } },
            { u"SHGameAI.SHAIStatePlayingHandAnimation", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return IsPlaying(m, ask.Resources(), u"m_AnimHands"); } },
            { u"SHGameAI.SHAIStatePlayerInput", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { return HasInput(m, condition, ask.Input()); } },
            { u"SHGameAI.SHAIStateIsMoving", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { // 82CF1B58
                 const Vector way = Field<Vector>(m, The(m, ask.Input()), u"m_LastMoveGlobal");
                 return MulAdd(way.z, way.z, MulAdd(way.y, way.y, way.x * way.x)) > 0.0f;
             } },
            { u"SHGameAI.SHAIStateCameraFrozen", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { // 82CEE760
                 ScriptObject* const input = ask.Input();
                 return input && Field<bool>(m, *input, u"m_CameraFrozen");
             } },
            { u"SHGameAI.SHAIStateInFlashlightCone", [](ScriptMachine& m, EngineState& state, ScriptObject& condition, const Services& ask) { // 82CF0F20
                 ScriptObject* const me = Field<ScriptObject*>(m, ask.State(), u"m_Me");
                 ScriptObject* const person = me ? PersonOf(m, The(m, me)) : nullptr;
                 return person && IsInLampLight(m, state, *person, Field<float>(m, condition, u"m_Percentage") * 0.01f, Field<uint8_t>(m, condition, u"m_LightType"));
             } },
            { u"SHGameAI.SHAIStateStaticCamera", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return Field<bool>(m, The(m, ask.Input()), u"m_CameraStatic"); } }, // 82CF4208
        };

        // What kind of condition it is. kNone if it is none
        Entry KindOf(ScriptMachine& m, ScriptObject& o)
        {
            if (!Is(m, o, u"OurGameAI.AIState"))
                return {};
            const auto just = [&](const char16_t* cls) { return IsJust(m, o, cls); };
            if (just(u"OurGameAICommon.AIStateAnd"))
                return { Kind::kAll };
            if (just(u"OurGameAICommon.AIStateOr"))
                return { Kind::kAny };
            if (just(u"SHGameAI.SHAIStateClause"))
                return { Kind::kClause };
            if (just(u"OurGameAICommon.AIStateIsInStateForTimePeriod"))
                return { Kind::kLasting };
            if (just(u"SHGameAI.SHAIStateReceivedDamage"))
                return { Kind::kDamage };
            for (const Flag& one : kFlags)
                if (just(one.cls))
                    return { Kind::kFlag, &one };
            for (const Request& one : kRequests)
                if (just(one.cls))
                    return { Kind::kRequest, nullptr, &one };
            for (const Simple& one : kSimple)
                if (just(one.cls))
                    return { Kind::kSimple, nullptr, nullptr, one.holds };
            const std::u16string name = m.Program().Name(m.Use(&o)->type->id);
            throw NotWritten("the condition " + std::string(name.begin(), name.end()));
        }

        bool AllHold(ScriptMachine& m, EngineState& state, ScriptObject& condition) // 82AB4EC0
        {
            const ScriptArray& all = Field<ScriptArray>(m, condition, u"m_MyStates");
            for (int32_t i = 0; i < all.count; i++)
                if (!HoldsAsWanted(m, state, The(m, At(all, i))))
                    return false;
            return true;
        }

        // A condition that others have to meet for a while: since when they do. 82AB54B8, 82AB5408
        void LookSince(ScriptMachine& m, EngineState& state, ScriptObject& condition, bool begins)
        {
            bool& since = Field<bool>(m, condition, u"m_StateValidInLastTick");
            if (!AllHold(m, state, condition))
                since = false;
            else if (begins || !since)
            {
                since = true;
                const float now = Field<float>(m, Services{ m, condition }.State(), u"m_Time");
                Field<float>(m, condition, u"m_LastDesiredPeriod") = Draw(m, Inside(m, condition, u"m_DesiredPeriod"));
                Field<float>(m, condition, u"m_ValidSince") = begins ? now - Field<float>(m, The(m, WorldInfo(state)), u"DeltaSeconds") : now;
            }
        }

        bool Holds(ScriptMachine& m, EngineState& state, ScriptObject& condition) // function 336
        {
            const Entry entry = KindOf(m, condition);
            const Services ask{ m, condition };
            switch (entry.kind)
            {
            case Kind::kAll: return AllHold(m, state, condition);
            case Kind::kAny: // 82AB5AE8
            {
                const ScriptArray& all = Field<ScriptArray>(m, condition, u"m_MyStates");
                for (int32_t i = 0; i < all.count; i++)
                    if (HoldsAsWanted(m, state, The(m, At(all, i))))
                        return true;
                return false;
            }
            case Kind::kLasting: // 82AB5378
                return Field<bool>(m, condition, u"m_StateValidInLastTick") && Field<float>(m, condition, u"m_LastDesiredPeriod") + Field<float>(m, condition, u"m_ValidSince") < Field<float>(m, ask.State(), u"m_Time");
            case Kind::kClause: // 82CEE990
            {
                enum How : uint8_t { kAll, kAny };
                const uint8_t how = Field<uint8_t>(m, condition, u"m_Operation");
                const ScriptArray& all = Field<ScriptArray>(m, condition, u"m_MyStates");
                bool holds = how == kAll;
                for (int32_t i = 0; i < all.count; i++)
                {
                    const bool one = HoldsAsWanted(m, state, The(m, At(all, i)));
                    holds = how == kAll ? holds && one : holds || one;
                    if ((how == kAny && holds) || (how == kAll && !holds))
                        break;
                }
                return holds;
            }
            case Kind::kDamage: return Field<bool>(m, condition, u"m_ReceivedNow"); // 82CF3ED8
            case Kind::kFlag: return Field<bool>(m, ask.State(), entry.flag->name);
            case Kind::kRequest:
            {
                ScriptObject* const by = Field<bool>(m, condition, u"m_PlayerRequest") ? ask.Input() : ask.PlayerResources();
                if (!by)
                    return false;
                return Field<bool>(m, condition, u"m_PlayerRequest") ? Field<bool>(m, *by, entry.request->asked) : Field<bool>(m, Needed(m, *by, entry.request->done), u"m_Act");
            }
            case Kind::kSimple: return entry.holds(m, state, condition, ask);
            default: throw ScriptError("a condition that is none");
            }
        }

        // What belongs to a wish or a condition
        template <typename Use> void EachCondition(ScriptMachine& m, ScriptObject& of, const Use& use)
        {
            for (int32_t i = 0; i < Field<ScriptArray>(m, of, u"m_MyStates").count; i++)
                use(The(m, At(Field<ScriptArray>(m, of, u"m_MyStates"), i)));
        }

        template <typename Use> void EachWish(ScriptMachine& m, ScriptObject& of, const Use& use)
        {
            const ScriptArray& all = Field<ScriptArray>(m, of, u"m_SubDesires");
            for (int32_t i = 0; i < all.count; i++)
                use(The(m, At(all, i)));
        }

        enum class Wish { kNone, kSimple, kConditional, kOneOfMany };
        Wish WishOf(ScriptMachine& m, ScriptObject& o)
        {
            if (IsJust(m, o, u"OurGameAI.AIDesireSimple"))
                return Wish::kSimple;
            if (IsJust(m, o, u"OurGameAI.AIDesireEnvelopeIsInState"))
                return Wish::kConditional;
            if (IsJust(m, o, u"OurGameAI.AIDesireComposite"))
                return Wish::kOneOfMany;
            if (Is(m, o, u"OurGameAI.AIDesire"))
                throw NotWritten("another kind of wish");
            return Wish::kNone;
        }
        float& Strength(ScriptMachine& m, ScriptObject& wish) { return Field<float>(m, wish, u"m_ActualDesirability"); } // function 348
        uint8_t& Status(ScriptMachine& m, ScriptObject& o) { return Field<uint8_t>(m, o, u"m_Status"); }
    }

    bool BeginJudging(ScriptMachine& m, EngineState& state, ScriptObject& thought)
    {
        const auto begin = [&](ScriptObject& one) { ReplaceSettings(m, one), BeginThought(m, state, one); };
        const Wish wish = WishOf(m, thought);
        if (wish != Wish::kNone)
        {
            Status(m, thought) = kGoesOn;
            if (wish == Wish::kConditional) // 82A79AB8, 82A79780
            {
                ScriptObject& inner = Needed(m, thought, u"m_InnerDesire");
                begin(inner);
                Status(m, thought) = Status(m, inner);
                EachCondition(m, thought, begin);
            }
            if (wish == Wish::kOneOfMany) // 82A79328
                EachWish(m, thought, begin);
            return true;
        }
        const Entry entry = KindOf(m, thought);
        if (entry.kind == Kind::kNone)
            return false;
        Status(m, thought) = kGoesOn; // 82A776D8
        if (entry.IsMany()) // 82AB51F8
            EachCondition(m, thought, begin);
        if (entry.kind == Kind::kLasting)
            LookSince(m, state, thought, true);
        if (entry.kind == Kind::kDamage) // 82CF3E10
        {
            Field<float>(m, thought, u"m_LastHealthState") = Field<float>(m, Services{ m, thought }.State(), u"m_HealthPercentage");
            Field<bool>(m, thought, u"m_ReceivedNow") = false;
        }
        if (Is(m, thought, u"SHGameAI.SHAIStateMemoryBase"))
        {
            FindMemory(m, state, thought);
            if (IsJust(m, thought, u"SHGameAI.SHAIStateMemTypedDataCompare_Float") && Field<ScriptObject*>(m, thought, u"m_Memory") && !Field<bool>(m, thought, u"m_DirectCompare")) // 82CF26E8
                Field<float>(m, thought, u"m_LastValue") = KeptNumber(m, state, thought);
        }
        return true;
    }

    bool GoOnJudging(ScriptMachine& m, EngineState& state, ScriptObject& thought)
    {
        const auto go_on = [&](ScriptObject& one) { ReplaceSettings(m, one), GoOnThinking(m, state, one); };
        const Wish wish = WishOf(m, thought);
        if (wish == Wish::kSimple) // 82A795C8
            Strength(m, thought) = Field<float>(m, thought, u"m_BaseDesirability");
        else if (wish == Wish::kConditional) // 82A799C0, 82A797E8
        {
            ScriptObject& inner = Needed(m, thought, u"m_InnerDesire");
            go_on(inner);
            float& strength = Strength(m, thought);
            strength = IsWanted(m, inner) ? Field<float>(m, thought, u"m_BaseDesirability") : 0.0f;
            Status(m, thought) = Status(m, inner);
            EachCondition(m, thought, go_on);
            const ScriptArray& all = Field<ScriptArray>(m, thought, u"m_MyStates");
            for (int32_t i = 0; i < all.count && strength > 0.0f; i++)
                if (!HoldsAsWanted(m, state, The(m, At(all, i))))
                    strength = 0.0f;
        }
        else if (wish == Wish::kOneOfMany) // 82A79340, 82A82B58: the strongest one
        {
            ScriptObject* best = nullptr;
            EachWish(m, thought, [&](ScriptObject& one) {
                go_on(one);
                if (const float strength = Strength(m, one); strength > 0.0f && (!best || strength > Strength(m, *best)))
                    best = &one;
            });
            ScriptObject*& now = Field<ScriptObject*>(m, thought, u"m_ActualDesire");
            Field<ScriptObject*>(m, thought, u"m_LastDesire") = now, now = best;
            Strength(m, thought) = best ? Field<float>(m, thought, u"m_BaseDesirability") : 0.0f;
        }
        if (wish != Wish::kNone)
            return true;
        const Entry entry = KindOf(m, thought);
        if (entry.IsMany()) // 82AB4F48
            EachCondition(m, thought, go_on);
        if (entry.kind == Kind::kLasting)
            LookSince(m, state, thought, false);
        if (entry.kind == Kind::kDamage) // 82CF3E60
        {
            float& last = Field<float>(m, thought, u"m_LastHealthState");
            const float now = Field<float>(m, Services{ m, thought }.State(), u"m_HealthPercentage");
            Field<bool>(m, thought, u"m_ReceivedNow") = last - now > Field<float>(m, thought, u"m_MinimalHealthPercentageLost");
            last = now;
        }
        return entry.kind != Kind::kNone;
    }

    bool HoldsAsWanted(ScriptMachine& m, EngineState& state, ScriptObject& condition) { return Holds(m, state, condition) != Field<bool>(m, condition, u"m_Negated"); }
    bool IsWanted(ScriptMachine& m, ScriptObject& wish) { return Strength(m, wish) > 0.0f; }

    void DoWanted(ScriptMachine& m, EngineState& state, ScriptObject& wish)
    {
        if (WishOf(m, wish) == Wish::kConditional) // 82A798B0
            DoWanted(m, state, Needed(m, wish, u"m_InnerDesire"));
        else if (WishOf(m, wish) == Wish::kOneOfMany) // 82A79408
        {
            ScriptObject *const now = m.Use(Field<ScriptObject*>(m, wish, u"m_ActualDesire")), *const last = m.Use(Field<ScriptObject*>(m, wish, u"m_LastDesire"));
            if (last && last != now)
                GiveUpWish(m, state, *last);
            if (now)
                DoWanted(m, state, *now);
        }
        else // 82A79618
            TakeTurn(m, state, Needed(m, wish, u"m_AssociatedBehaviour"));
    }

    bool IsDone(ScriptMachine& m, ScriptObject& wish)
    {
        const Wish kind = WishOf(m, wish);
        if (kind == Wish::kConditional) // 82AB5360
            return IsDone(m, Needed(m, wish, u"m_InnerDesire"));
        if (kind != Wish::kOneOfMany) // 82A79718
            return Status(m, Needed(m, wish, u"m_AssociatedBehaviour")) == kGoesOn;
        ScriptObject *const now = m.Use(Field<ScriptObject*>(m, wish, u"m_ActualDesire")), *const last = m.Use(Field<ScriptObject*>(m, wish, u"m_LastDesire")); // 82A794E8
        return (now && IsDone(m, *now)) || (last && last != now && IsDone(m, *last));
    }

    void GiveUpWish(ScriptMachine& m, EngineState& state, ScriptObject& wish)
    {
        if (WishOf(m, wish) == Wish::kOneOfMany) // 82A79478
        {
            ScriptObject *const now = m.Use(Field<ScriptObject*>(m, wish, u"m_ActualDesire")), *const last = m.Use(Field<ScriptObject*>(m, wish, u"m_LastDesire"));
            if (now)
                GiveUpWish(m, state, *now);
            if (last && last != now)
                GiveUpWish(m, state, *last);
        }
        else if (IsDone(m, wish))
        {
            if (WishOf(m, wish) == Wish::kConditional) // 82A79950
                GiveUpWish(m, state, Needed(m, wish, u"m_InnerDesire"));
            else // 82A796B8
                Finish(m, state, Needed(m, wish, u"m_AssociatedBehaviour"));
        }
    }

    void CommandAll(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        ScriptObject* const like = Field<ScriptObject*>(m, op, u"m_StateToCheck");
        if (!like || !Field<ScriptObject*>(m, op, u"m_CommandToExecute"))
            return;
        ScriptObject& condition = MakeThoughtLike(m, state, *like); // 82D05990
        ScriptObject& nothing = MakeThought(m, state, u"OurGameAI.AIBehaviourEmpty");
        ScriptObject& inner = MakeThought(m, state, u"OurGameAI.AIDesireSimple");
        Field<ScriptObject*>(m, inner, u"m_AssociatedBehaviour") = &nothing;
        ScriptObject& wish = *m.MakeObject(m.Program().Find(u"OurGameAI.AIDesireEnvelopeIsInState"), state.transient, {}, nullptr);
        Append(m, wish, u"m_MyStates", &condition);
        Field<ScriptObject*>(m, wish, u"m_InnerDesire") = &inner;
        ScriptObject* const info = WorldInfo(state);
        for (ScriptObject* one = info ? Field<ScriptObject*>(m, *info, u"PawnList") : nullptr; one; one = Field<ScriptObject*>(m, *one, u"NextPawn"))
        {
            ScriptObject* const orders = As(m, one, u"SHGame.SHPawn") ? TakesOrders(m, one) : nullptr;
            if (!orders)
                continue;
            JoinMind(m, wish, Field<ScriptObject*>(m, *orders, u"m_BrainWrapper"));
            ReplaceSettings(m, wish);
            BeginThought(m, state, wish);
            ReplaceSettings(m, wish);
            GoOnThinking(m, state, wish);
            if (IsWanted(m, wish))
            {
                ScriptObject& command = MakeThoughtLike(m, state, Needed(m, op, u"m_CommandToExecute")); // 82D03E48
                PassOrder(m, *orders, RequestFor(m, state, command, Field<uint8_t>(m, op, u"m_CommandPriority")));
            }
            Finish(m, state, wish);
            Field<ScriptObject*>(m, wish, u"m_BrainWrapper") = nullptr;
        }
    }

    bool WatchMind(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        ScriptObject*& watched = Field<ScriptObject*>(m, op, u"m_ActualPawn");
        ScriptObject*& wish = Field<ScriptObject*>(m, op, u"m_ActualDesire");
        ScriptObject* const target = Field<ScriptObject*>(m, op, u"m_Target");
        ScriptObject* const controller = As(m, target, u"Engine.Controller");
        ScriptObject* const person = As(m, controller ? Field<ScriptObject*>(m, *controller, u"Pawn") : target, u"SHGame.SHPawn");
        const auto awake = [&](ScriptObject* orders) { // their mind, if it is
            ScriptObject* const mind = orders ? m.Use(Field<ScriptObject*>(m, *orders, u"m_BrainWrapper")) : nullptr;
            return mind && Status(m, *mind) == kAwake ? mind : nullptr;
        };
        const bool stops = HasImpulse(m, op, 1);
        bool is_new = false;
        ScriptObject* const before_them = TakesOrders(m, watched);
        if (person != watched || stops || !awake(before_them))
        {
            if (wish)
            {
                if (before_them)
                    Finish(m, state, The(m, wish));
                Field<ScriptObject*>(m, The(m, wish), u"m_BrainWrapper") = nullptr;
                wish = watched = nullptr;
            }
            if (stops)
                return true;
            if (ScriptObject* const mind = awake(TakesOrders(m, person)))
            {
                ScriptObject& like = Needed(m, op, u"m_DesireToCheck");
                ScriptObject& made = *m.MakeObject(like.type->id, state.transient, {}, &like);
                JoinMind(m, made, mind);
                ReplaceSettings(m, made);
                BeginThought(m, state, made);
                wish = &made, watched = person;
                is_new = true;
            }
        }
        if (!wish)
            return false;
        ScriptObject& now = The(m, wish);
        const bool before = IsWanted(m, now);
        ReplaceSettings(m, now);
        GoOnThinking(m, state, now);
        const bool after = IsWanted(m, now);
        if (after)
            DoWanted(m, state, now);
        for (int32_t* value : Named(Bools, m, op, u"Value"))
            *value = after;
        if (before != after || is_new)
            FireNamed(m, op, after ? u"Activated" : u"Terminated");
        return false;
    }
}
