#include "hands.h"

#include "blows.h"
#include "bone_meshes.h"
#include "character_parts.h"
#include "components.h"
#include "pickups.h"
#include "player_animations.h"
#include "level_steps.h"
#include "poses.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "sounds.h"
#include "weapon_breaks.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    using namespace Persons;
    using namespace Steps;
    namespace
    {
        constexpr const char16_t *kHands = u"m_AttachPoints", *kSlots = u"m_Slots";
        constexpr int32_t kNoLimit = 999;

        Members Hand(ScriptMachine& m, ScriptObject& hands, int32_t i)
        {
            const ScriptArray& all = Field<ScriptArray>(m, hands, kHands);
            if (i < 0 || i >= all.count)
                throw ScriptError("a hand that a person does not have");
            return InList(m, hands, kHands, all, i);
        }
        Members Slot(ScriptMachine& m, ScriptObject& bag, int32_t i) { return InList(m, bag, kSlots, Field<ScriptArray>(m, bag, kSlots), i); }
        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("a person's things without something that they need");
            return *one;
        }
        ScriptObject& Part(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Needed(m.Use(Field<ScriptObject*>(m, o, name))); }
        ScriptObject& Owner(ScriptMachine& m, ScriptObject& hands) { return Part(m, hands, u"m_Pawn"); }

        bool IsPlayer(ScriptMachine& m, ScriptObject& person) { return As(m, m.Use(Field<ScriptObject*>(m, person, u"Controller")), u"Engine.PlayerController"); } // function 460, 82606E00
        const std::u16string& IdOf(ScriptMachine& m, ScriptObject& item) { return Inside(m, Part(m, item, u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID"); }
        ScriptObject* WeaponIn(ScriptMachine& m, ScriptObject* item) { return As(m, item, u"SHGame.SHInventory_Weapon"); }
        ScriptObject& SpecOf(ScriptMachine& m, ScriptObject& weapon) { return Part(m, weapon, u"m_WeaponSpec"); }
        // A weapon that shoots
        bool Shoots(ScriptMachine& m, ScriptObject& weapon)
        {
            ScriptObject& kind = Needed(m.Use(Inside(m, SpecOf(m, weapon), u"m_10Basic").Get<ScriptObject*>(u"m_Definition")));
            return Inside(m, kind, u"m_XFire").Get<bool>(u"m_Allowed");
        }
        // What only gadgets do differently
        void MustBePlain(ScriptMachine& m, ScriptObject& item)
        {
            if ((!Is(m, item, u"SHGame.SHInventory_Weapon") && !Is(m, item, u"SHGame.SHInventory_Ammo")) || Is(m, item, u"SHGame.SHInventory_WeaponFlashlight"))
                throw NotWritten("a gadget that comes into a hand or the bag, or out of it");
        }

        // Functions 324 (82AFFD50, 82B00838, 82AFFFF8), 332, 336 and 344 of what is no gadget
        void BecomesOwn(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& item, bool shows)
        {
            MustBePlain(m, item);
            int32_t& flags = Field<int32_t>(m, item, u"m_Flags");
            if (shows && !(flags & 8))
                CountForPlayer(m, state, &person, WeaponIn(m, &item) ? u"items.pickedup.weapon" : u"items.pickedup.ammo");
            flags |= 8;
            if (shows && WeaponIn(m, &item) && Inside(m, Part(m, item, u"m_Definition"), u"m_Desc").Get<ScriptObject*>(u"m_Picture"))
                throw NotWritten("the picture of a weapon that the player picks up");
            if (ScriptObject* mesh = m.Use(Field<ScriptObject*>(m, item, u"m_Mesh")))
            {
                Field<bool>(m, *mesh, u"BlockActors") = false, Field<bool>(m, *mesh, u"CollideActors") = false;
                SetBlockBodies(m, state, *mesh, false);
            }
            else
                throw ScriptError("a thing without a shape that a person gets");
            Field<int32_t>(m, item, u"m_AttachPointIndex") = -1, Field<bool>(m, item, u"m_InHolster") = false;
        }
        void Placed(ScriptMachine& m, ScriptObject& item, int32_t hand, bool in_holster)
        {
            MustBePlain(m, item);
            Field<int32_t>(m, item, u"m_AttachPointIndex") = hand, Field<bool>(m, item, u"m_InHolster") = in_holster;
        }

        // What the player's mesh and those on it look like when the camera comes close: 82AEFD68, 82C2C8E0
        void Fades(ScriptMachine& m, ScriptObject& person, ScriptObject& mesh, bool with_person)
        {
            ScriptObject* const effect = Is(m, person, u"SHGame.SHPlayerPawn") ? m.Use(Field<ScriptObject*>(m, person, u"DitherEffect")) : nullptr;
            if (!effect)
                return;
            ScriptArray& all = Field<ScriptArray>(m, *effect, u"Materials");
            const auto own = [&](ScriptObject* one) { return As(m, one, u"Engine.MaterialInstanceConstant"); };
            if (!with_person)
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* one = own(At(all, i)); !one || !Field<ScriptObject*>(m, *one, u"Parent")) // the last takes its place
                    {
                        reinterpret_cast<ScriptObject**>(all.data)[i] = At(all, all.count - 1);
                        ResizeArray(ElementOf(m, *effect, u"Materials"), all, all.count - 1);
                        i--;
                    }
            for (int32_t i = 0; i < MaterialCount(m, mesh); i++)
                if (ScriptObject* one = own(MaterialOf(m, mesh, i)))
                {
                    if (with_person)
                    {
                        AppendNew(m, *effect, u"Materials", one);
                        continue;
                    }
                    SetMaterialNumber(m, *one, m.NameFrom(u"codeDitherStrength"), 0.0f);
                    for (int32_t k = all.count; k-- > 0;)
                        if (At(all, k) == one)
                            RemoveFromArray(ElementOf(m, *effect, u"Materials"), all, k, 1);
                }
        }
        // 82AEFE30
        void Fasten(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject* thing, ScriptName socket, bool seen_near)
        {
            if (!m.Use(thing))
                return;
            ScriptObject& mesh = Part(m, person, u"Mesh");
            Field<bool>(m, *thing, u"bSyncActorLocationToRootRigidBody") = false;
            HangOnSocket(m, state, mesh, *thing, socket);
            SetLightEnvironment(m, state, *thing, Field<ScriptObject*>(m, person, u"LightEnvironment"));
            Field<ScriptObject*>(m, *thing, u"ShadowParent") = &mesh;
            if (seen_near)
                Field<bool>(m, *thing, u"bAllowAmbientOcclusion") = false;
            Fades(m, person, *thing, true);
        }
        void Loosen(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject* thing) // 82AEFEB8
        {
            if (!m.Use(thing))
                return;
            SetLightEnvironment(m, state, *thing, nullptr);
            TakeOffMesh(m, state, Part(m, person, u"Mesh"), *thing);
            Field<ScriptObject*>(m, *thing, u"ShadowParent") = nullptr, Field<bool>(m, *thing, u"bAllowAmbientOcclusion") = true;
            Fades(m, person, *thing, false);
        }
        bool Holster(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& item) // 82AEFF50: whether the person wears it where it can be seen
        {
            const ScriptName place = Inside(m, Part(m, item, u"m_Definition"), u"m_Data").Get<ScriptName>(u"m_LinkSocket");
            ScriptObject* const thing = m.Use(Field<ScriptObject*>(m, item, u"m_Mesh"));
            if (place == ScriptName{} || !thing)
                return false;
            ScriptObject* const shape = Field<ScriptObject*>(m, Part(m, person, u"Mesh"), u"SkeletalMesh");
            if (!shape || !SocketNamed(m, shape, m.World().Names().Text(place).c_str()))
                return false; // the original notes in its log that there is no such place
            Fasten(m, state, person, thing, place, false);
            return true;
        }

        // ---- What a hand strikes and shoots with ----

        void Loads(ScriptMachine& m, ScriptObject& shot, ScriptObject* weapon) // 82B076A8
        {
            Field<bool>(m, shot, u"m_ValidWeapon") = false;
            if (Field<ScriptObject*>(m, shot, u"m_Weapon") || (weapon && Field<ScriptObject*>(m, *weapon, u"m_Mesh") && Shoots(m, *weapon)))
                throw NotWritten("the fire of a weapon that shoots");
        }

        void Empty(ScriptMachine& m, ScriptObject& o, const char16_t* list, int32_t count = 0)
        {
            ScriptArray& all = Field<ScriptArray>(m, o, list);
            ResizeArray(ElementOf(m, o, list), all, 0), ResizeArray(ElementOf(m, o, list), all, count);
        }
        void Strikes(ScriptMachine& m, EngineState& state, ScriptObject& blow, ScriptObject* weapon) // 82B089F8
        {
            EndBlow(m, blow);
            ScriptObject*& now = Field<ScriptObject*>(m, blow, u"m_Weapon");
            if (now)
                MeasureWeapon(m, state, Part(m, blow, u"m_DmgModel"), nullptr);
            now = weapon;
            if (!weapon)
                return;
            MeasureWeapon(m, state, Part(m, blow, u"m_DmgModel"), weapon);
            Field<bool>(m, blow, u"m_StuckAllowed") = Inside(m, SpecOf(m, *weapon), u"m_30Melee").Get<bool>(u"m_Stuck");
        }
        void Arms(ScriptMachine& m, EngineState& state, const Members& hand, ScriptObject* weapon)
        {
            if (ScriptObject* shot = m.Use(hand.Get<ScriptObject*>(u"m_AttackF")))
                Loads(m, *shot, weapon);
            if (ScriptObject* blow = m.Use(hand.Get<ScriptObject*>(u"m_AttackM")))
                Strikes(m, state, *blow, weapon);
        }

        // Some weapons break into others, whose animations are ready as long as the weapon is in a hand.
        std::u16string BrokenId(ScriptMachine& m, ScriptObject& weapon)
        {
            ScriptObject* const broken = m.Use(Inside(m, SpecOf(m, weapon), u"m_40Destruction").Inside(u"m_BrokenVersion").Get<ScriptObject*>(u"m_Definition"));
            return broken ? Inside(m, *broken, u"m_Data").Get<std::u16string>(u"m_ID") : std::u16string();
        }
        void TellsAnimations(ScriptMachine& m, EngineState& state, ScriptObject& person, const std::u16string& id, bool holds)
        {
            if (!IsPlayer(m, person))
                return;
            if (holds)
                HoldAnimations(m, state, id, 1);
            else
                LetGoOfAnimations(m, state, id);
        }
        void Disarm(ScriptMachine& m, EngineState& state, ScriptObject& person, const Members& hand)
        {
            ScriptObject*& weapon = hand.Get<ScriptObject*>(u"m_Weapon");
            if (!weapon)
                return;
            TellsAnimations(m, state, person, BrokenId(m, *m.Use(weapon)), false);
            Arms(m, state, hand, nullptr);
            weapon = nullptr;
        }

        void Forget(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& item) // 82AF4DA8: it is no longer in the bag
        {
            ScriptObject& person = Owner(m, hands);
            TellsAnimations(m, state, person, IdOf(m, item), false);
            if (const int32_t i = Field<int32_t>(m, item, u"m_AttachPointIndex"); i != -1)
            {
                const Members hand = Hand(m, hands, i);
                hand.Get<ScriptObject*>(u"m_Item") = nullptr;
                Disarm(m, state, person, hand);
                TellOfWeapon(m, state, person, 7, false, nullptr, i);
            }
            Loosen(m, state, person, Field<ScriptObject*>(m, item, u"m_Mesh"));
            Placed(m, item, -1, false);
        }

        bool IsSame(ScriptMachine& m, ScriptObject& a, ScriptObject& b) // function 312
        {
            MustBePlain(m, a);
            if (Field<ScriptObject*>(m, a, u"m_Definition") != Field<ScriptObject*>(m, b, u"m_Definition"))
                return false;
            const char16_t *const cls = WeaponIn(m, &a) ? u"SHGame.SHInventory_Weapon" : u"SHGame.SHInventory_Ammo", *const what = WeaponIn(m, &a) ? u"m_WeaponSpec" : u"m_AmmoDef";
            return Is(m, b, cls) && Field<ScriptObject*>(m, a, what) == Field<ScriptObject*>(m, b, what);
        }
        int32_t MostOf(ScriptMachine& m, ScriptObject& item)
        {
            const int32_t most = Inside(m, Part(m, item, u"m_Definition"), u"m_Data").Get<int32_t>(u"m_MaxAmount");
            return most < 1 ? kNoLimit : most;
        }
        bool FitsKind(ScriptMachine& m, ScriptObject* item, uint8_t kind)
        {
            ScriptObject* const cartridges = As(m, m.Use(item), u"SHGame.SHInventory_Ammo");
            return cartridges && Field<uint8_t>(m, Part(m, *cartridges, u"m_AmmoDef"), u"m_GunType") == kind;
        }

        // 82AF4840: event graphs that wait for a thing of this name
        void TellLevel(ScriptMachine& m, EngineState& state, ScriptObject& hands, uint8_t what, ScriptObject& item)
        {
            const std::u16string& id = IdOf(m, item);
            ScriptObject& person = Owner(m, hands);
            ScriptObject* const graph = state.levels.empty() || state.levels[0].graphs.empty() ? nullptr : state.levels[0].graphs[0];
            const std::vector<ScriptObject*> events = AllInside(m, graph, u"SHGame.SeqEvent_Inventory");
            for (size_t i = events.size(); i-- > 0;)
                if (Field<uint8_t>(m, *events[i], u"m_EventID") == what && CompareText(Field<std::u16string>(m, *events[i], u"m_ItemID"), id) == 0)
                    RaiseEvent(m, state, *events[i], &person, &person, 0);
        }

        // The bag tells nobody meanwhile.
        template <typename F> auto Quietly(ScriptMachine& m, ScriptObject& bag, const F& does)
        {
            Field<bool>(m, bag, u"m_InformController") = false;
            const auto result = does();
            Field<bool>(m, bag, u"m_InformController") = true;
            return result;
        }

        void TakeAll(ScriptMachine& m, EngineState& state, ScriptObject& bag, ScriptObject& item) // 82AF54F8
        {
            const ScriptArray& slots = Field<ScriptArray>(m, bag, kSlots);
            for (int32_t i = 0; i < slots.count; i++)
                if (IsSame(m, Needed(m.Use(Slot(m, bag, i).Get<ScriptObject*>(u"m_Item"))), item))
                    return TakeOutOfBag(m, state, bag, i, true);
        }
        void LeaveBag(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& item) // the same, without a word to the hands
        {
            ScriptObject& bag = Part(m, hands, u"m_InvManager");
            Quietly(m, bag, [&] { return TakeAll(m, state, bag, item), true; });
        }

        // 82AF3090: a gun like one that the person has. It takes that one's place, with what is in both
        void Exchange(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& old, ScriptObject& item)
        {
            ScriptObject &person = Owner(m, hands), &bag = Part(m, hands, u"m_InvManager");
            Loosen(m, state, person, Field<ScriptObject*>(m, old, u"m_Mesh"));
            LeaveBag(m, state, hands, old);
            Quietly(m, bag, [&] { return PutInBag(m, state, &bag, &item); });
            BecomesOwn(m, state, person, item, true);
            ScriptObject *const before = WeaponIn(m, &old), *const now = WeaponIn(m, &item);
            if (before && now)
            {
                if (Shoots(m, *now))
                    Field<int32_t>(m, *now, u"m_Ammo") = Field<int32_t>(m, *before, u"m_Ammo");
                float& left = Field<float>(m, *now, u"m_Durability");
                if (const float other = Field<float>(m, *before, u"m_Durability"); other - left >= 0.0f)
                    left = other;
            }
            const int32_t i = Field<int32_t>(m, old, u"m_AttachPointIndex");
            if (i == -1)
                return Placed(m, item, -1, Holster(m, state, person, item));
            const Members hand = Hand(m, hands, i);
            Arms(m, state, hand, now);
            hand.Get<ScriptObject*>(u"m_Item") = &item, hand.Get<ScriptObject*>(u"m_Weapon") = now;
            Fasten(m, state, person, Field<ScriptObject*>(m, item, u"m_Mesh"), hand.Get<ScriptName>(u"m_Socket"), true);
            if (IdOf(m, old) != IdOf(m, item))
                TellOfWeapon(m, state, person, 7, false, now, i);
            Placed(m, item, i, false);
        }
    }

    // ---- The bag ----

    int32_t PlaceInBag(ScriptMachine& m, ScriptObject& bag, const std::u16string& id)
    {
        const ScriptArray& slots = Field<ScriptArray>(m, bag, kSlots);
        for (int32_t i = 0; i < slots.count; i++)
            if (CompareText(IdOf(m, Needed(m.Use(Slot(m, bag, i).Get<ScriptObject*>(u"m_Item")))), id) == 0)
                return i;
        return -1;
    }

    int32_t PutInBag(ScriptMachine& m, EngineState& state, ScriptObject* bag, ScriptObject* item)
    {
        ScriptObject* const hands = bag ? m.Use(Field<ScriptObject*>(m, *bag, u"m_Controller")) : nullptr;
        if (!item || !hands)
            return -1;
        if (Is(m, *item, u"SHGame.SHInventory_Ammo"))
            return PutCartridges(m, state, *bag, Field<uint8_t>(m, Part(m, *item, u"m_AmmoDef"), u"m_GunType"), Field<int32_t>(m, *item, u"m_Amount"), false);
        Field<ScriptObject*>(m, *item, u"m_Owner") = Field<ScriptObject*>(m, *hands, u"m_Pawn");
        if (Field<bool>(m, *bag, u"m_InformController")) // 82AF4B58
            throw NotWritten("a thing in the bag that a person takes in the hand by themselves");
        Field<bool>(m, *bag, u"m_Sorted") = false;

        ScriptArray& slots = Field<ScriptArray>(m, *bag, kSlots);
        int32_t at = 0;
        while (at < slots.count && !IsSame(m, Needed(m.Use(Slot(m, *bag, at).Get<ScriptObject*>(u"m_Item"))), *item))
            at++;
        if (at == slots.count)
            ResizeArray(ElementOf(m, *bag, kSlots), slots, slots.count + 1);
        const Members slot = Slot(m, *bag, at);
        const int32_t most = MostOf(m, *item);
        if (int32_t& count = slot.Get<int32_t>(u"m_Amount"); count != most)
        {
            if (!slot.Get<ScriptObject*>(u"m_Item"))
                slot.Get<ScriptObject*>(u"m_Item") = item;
            count = std::min(most, count + Field<int32_t>(m, *item, u"m_Amount"));
        }
        return at;
    }

    void TakeOutOfBag(ScriptMachine& m, EngineState& state, ScriptObject& bag, int32_t at, bool all)
    {
        const Members slot = Slot(m, bag, at);
        ScriptObject& item = Needed(m.Use(slot.Get<ScriptObject*>(u"m_Item")));
        if (ScriptObject*& hidden = Field<ScriptObject*>(m, bag, u"m_Hidden"); hidden == &item)
            hidden = nullptr;
        if (Field<bool>(m, bag, u"m_InformController"))
            Forget(m, state, Part(m, bag, u"m_Controller"), item);
        if (int32_t& count = slot.Get<int32_t>(u"m_Amount"); count >= 2 && !all)
        {
            Field<int32_t>(m, item, u"m_Amount") = 1;
            count--;
            return;
        }
        Field<int32_t>(m, item, u"m_Amount") = slot.Get<int32_t>(u"m_Amount"), Field<ScriptObject*>(m, item, u"m_Owner") = nullptr;
        RemoveFromArray(ElementOf(m, bag, kSlots), Field<ScriptArray>(m, bag, kSlots), at, 1);
    }

    int32_t PutCartridges(ScriptMachine& m, EngineState& state, ScriptObject& bag, uint8_t kind, int32_t count, bool tells)
    {
        int32_t told = -1;
        if (count < 1)
            return told;
        for (int32_t i = Field<ScriptArray>(m, bag, kSlots).count; i-- > 0;)
        {
            const Members slot = Slot(m, bag, i);
            ScriptObject* const item = slot.Get<ScriptObject*>(u"m_Item");
            if (!FitsKind(m, item, kind))
                continue;
            int32_t& now = slot.Get<int32_t>(u"m_Amount");
            const int32_t room = MostOf(m, *item) - now;
            now += std::min(room, count);
            if (tells)
                BecomesOwn(m, state, Owner(m, Part(m, bag, u"m_Controller")), *item, true), tells = false, told = i;
            count -= room;
            if (count < 1)
                return told;
        }
        throw NotWritten("cartridges that the bag has none of"); // 82AFAF70
    }

    int32_t TakeCartridges(ScriptMachine& m, EngineState& state, ScriptObject& bag, uint8_t kind, int32_t count)
    {
        int32_t taken = 0;
        for (int32_t i = Field<ScriptArray>(m, bag, kSlots).count; i-- > 0;)
        {
            const Members slot = Slot(m, bag, i);
            if (!FitsKind(m, slot.Get<ScriptObject*>(u"m_Item"), kind))
                continue;
            int32_t& there = slot.Get<int32_t>(u"m_Amount");
            const int32_t some = std::min(there, count);
            count -= some, taken += some, there -= some;
            if (there == 0)
                TakeOutOfBag(m, state, bag, i, true);
            if (count == 0)
                break;
        }
        return taken;
    }

    // ---- The hands ----

    void TakeInHand(ScriptMachine& m, EngineState& state, ScriptObject& hands, int32_t i, int32_t from_bag)
    {
        ScriptObject &bag = Part(m, hands, u"m_InvManager"), &person = Owner(m, hands);
        ScriptObject* const item = from_bag >= 0 && from_bag < Field<ScriptArray>(m, bag, kSlots).count ? m.Use(Slot(m, bag, from_bag).Get<ScriptObject*>(u"m_Item")) : nullptr;
        if (!item || i < 0 || i >= Field<ScriptArray>(m, hands, kHands).count)
            return; // the original notes it in its log
        const Members hand = Hand(m, hands, i);
        ScriptObject* const weapon = WeaponIn(m, item);
        hand.Get<ScriptObject*>(u"m_Item") = item, hand.Get<ScriptObject*>(u"m_Weapon") = weapon;
        hand.Get<int32_t>(u"m_Flags") &= ~2;
        Fasten(m, state, person, Field<ScriptObject*>(m, *item, u"m_Mesh"), hand.Get<ScriptName>(u"m_Socket"), true);
        if (weapon)
        {
            TellsAnimations(m, state, person, BrokenId(m, *weapon), true);
            Arms(m, state, hand, weapon);
            if (ScriptObject* thing = m.Use(Field<ScriptObject*>(m, *weapon, u"m_Mesh")); thing && Field<bool>(m, hands, u"m_Blocking"))
                FollowSockets(m, state, *thing, u"SHGame.SHSkeletalMeshSocket_WeaponBreakup", true);
        }
        Placed(m, *item, i, false);
    }

    void PutAway(ScriptMachine& m, EngineState& state, ScriptObject& hands, int32_t i, bool for_now)
    {
        const Members hand = Hand(m, hands, i);
        ScriptObject* const item = m.Use(hand.Get<ScriptObject*>(u"m_Item"));
        if (!item)
            return; // the original notes it in its log
        ScriptObject& person = Owner(m, hands);
        Disarm(m, state, person, hand);
        Loosen(m, state, person, Field<ScriptObject*>(m, *item, u"m_Mesh"));
        const bool worn = Holster(m, state, person, *item);
        if (for_now)
            Field<ScriptObject*>(m, Part(m, hands, u"m_InvManager"), u"m_Hidden") = item;
        hand.Get<ScriptObject*>(u"m_Item") = nullptr;
        Placed(m, *item, -1, worn);
    }

    void TellOfWeapon(ScriptMachine& m, const EngineState& state, ScriptObject& person, uint8_t cause, bool other_grasp, ScriptObject* weapon, int32_t hand, ScriptObject* model)
    {
        constexpr const char16_t* kNews = u"SHGame.PawnActionWeaponChanged";
        ScriptObject& news = *m.MakeObject(m.Program().Find(kNews), state.transient, {}, nullptr);
        Field<uint8_t>(m, news, u"m_Cause") = cause, Field<bool>(m, news, u"m_ChangeGrasp") = other_grasp;
        Field<ScriptObject*>(m, news, u"m_Weapon") = weapon, Field<ScriptObject*>(m, news, u"m_WeaponModel") = model, Field<int32_t>(m, news, u"m_AttachIndex") = hand;
        Append(m, person, u"m_NewActions", &news);
    }

    void MeasureWeapon(ScriptMachine& m, EngineState& state, ScriptObject& model, ScriptObject* weapon)
    {
        if (ScriptObject*& record = Field<ScriptObject*>(m, model, u"m_WpnCacheRec"))
        {
            Field<ScriptObject*>(m, model, u"m_WeaponModel") = nullptr, Field<ScriptObject*>(m, model, u"m_AnimCacheRec") = nullptr;
            if (state.blows)
                Field<int32_t>(m, *m.Use(record), u"m_RefCount")--, record = nullptr;
            Empty(m, model, u"m_DbgTrailsN"), Empty(m, model, u"m_DbgTrailsS");
            Field<bool>(m, model, u"m_DbgDrawTrails") = false;
        }
        if (!weapon || !state.blows)
            return;
        ScriptObject& person = Part(m, model, u"m_Pawn");
        ScriptObject* const thing = Field<ScriptObject*>(m, *weapon, u"m_Mesh");
        ScriptObject& mesh = thing ? Needed(m.Use(thing)) : Part(m, person, u"Mesh");
        const ScriptName socket = thing ? ScriptName{} : Field<ScriptName>(m, model, u"m_SocketName");
        Field<ScriptObject*>(m, model, u"m_WeaponModel") = &mesh;

        ScriptObject& record = FormOf(m, state, mesh, socket);
        Field<ScriptObject*>(m, model, u"m_WpnCacheRec") = &record;
        const Members form = Inside(m, record, u"m_DmgModel");
        Empty(m, model, u"m_NData", form.Get<ScriptArray>(u"m_Nodes").count), Empty(m, model, u"m_SData", form.Get<ScriptArray>(u"m_Segments").count);
        const float smallest = form.Get<float>(u"m_MinSegExtent") * 0.8f, usual = Field<float>(m, person, u"m_MeleeAttack_SamplingAccuracy");
        Field<float>(m, model, u"m_HitAccuracy") = usual - smallest >= 0.0f ? usual : smallest;
    }

    ScriptObject* MovesOfSocket(ScriptMachine& m, ScriptObject& mesh, ScriptName name)
    {
        ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, mesh, u"SkeletalMesh"));
        const ScriptArray& all = Field<ScriptArray>(m, mesh, u"SocketsData");
        for (int32_t i = shape ? Field<ScriptArray>(m, *shape, u"Sockets").count : 0; i-- > 0;)
            if (ScriptObject* const socket = m.Use(At(Field<ScriptArray>(m, *shape, u"Sockets"), i)); socket && Field<ScriptName>(m, *socket, u"SocketName") == name)
                return i < all.count ? m.Use(At(all, i)) : nullptr;
        return nullptr;
    }

    // 82AF53E0: something else is where a thing was in the bag. -1 if that was not there, or the new one is already
    static int32_t ReplaceInBag(ScriptMachine& m, ScriptObject& bag, ScriptObject& old, ScriptObject& item)
    {
        const auto place = [&](ScriptObject& one) { // 82AF5668
            const ScriptArray& slots = Field<ScriptArray>(m, bag, kSlots);
            for (int32_t i = 0; i < slots.count; i++)
                if (IsSame(m, Needed(m.Use(Slot(m, bag, i).Get<ScriptObject*>(u"m_Item"))), one))
                    return i;
            return -1;
        };
        if (Is(m, old, u"SHGame.SHInventory_Ammo") != Is(m, item, u"SHGame.SHInventory_Ammo"))
            return -1;
        const int32_t at = place(old);
        if (at == -1 || place(item) != -1)
            return -1;
        Field<bool>(m, bag, u"m_Sorted") = false;
        Field<ScriptObject*>(m, old, u"m_Owner") = nullptr, Field<ScriptObject*>(m, item, u"m_Owner") = Field<ScriptObject*>(m, Part(m, bag, u"m_Controller"), u"m_Pawn");
        const Members slot = Slot(m, bag, at);
        slot.Get<ScriptObject*>(u"m_Item") = &item, slot.Get<int32_t>(u"m_Amount") = 1;
        return at;
    }

    void ChangeWeapon(ScriptMachine& m, EngineState& state, ScriptObject& hands, int32_t i, uint8_t cause, ScriptObject* weapon, ScriptObject* model)
    {
        const Members hand = Hand(m, hands, i);
        ScriptObject &person = Owner(m, hands), &old = Needed(m.Use(hand.Get<ScriptObject*>(u"m_Weapon"))), &bag = Part(m, hands, u"m_InvManager");
        if (weapon)
            TellsAnimations(m, state, person, IdOf(m, *weapon), true);
        TellsAnimations(m, state, person, IdOf(m, old), false);
        TellsAnimations(m, state, person, BrokenId(m, old), false);
        ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, old, u"m_Mesh"));
        Loosen(m, state, person, mesh);
        if (mesh)
            FollowSockets(m, state, *mesh, nullptr, false);
        Arms(m, state, hand, nullptr);

        Quietly(m, bag, [&] {
            ScriptObject*& item = hand.Get<ScriptObject*>(u"m_Item");
            if (!weapon)
            {
                TakeAll(m, state, bag, Needed(m.Use(item)));
                item = nullptr, hand.Get<ScriptObject*>(u"m_Weapon") = nullptr;
                return true;
            }
            if (model)
                Fasten(m, state, person, model, m.NameFrom(u"RightHand"), true);
            else
                TakeInHand(m, state, hands, i, ReplaceInBag(m, bag, Needed(m.Use(item)), *weapon));
            Field<ScriptObject*>(m, *weapon, u"m_Owner") = &person;
            return true;
        });
        TellOfWeapon(m, state, person, cause, model != nullptr, weapon, i, model);
    }

    void LetGo(ScriptMachine& m, EngineState& state, ScriptObject& hands, int32_t i)
    {
        const Members hand = Hand(m, hands, i);
        ScriptObject* const item = m.Use(hand.Get<ScriptObject*>(u"m_Item"));
        if (!item)
            return;
        ScriptObject& person = Owner(m, hands);
        TellsAnimations(m, state, person, IdOf(m, *item), false);
        Disarm(m, state, person, hand);
        Loosen(m, state, person, Field<ScriptObject*>(m, *item, u"m_Mesh"));
        Placed(m, *item, -1, false);
        LeaveBag(m, state, hands, *item);
        hand.Get<ScriptObject*>(u"m_Item") = nullptr;
    }

    void DropFromHand(ScriptMachine& m, EngineState& state, ScriptObject& hands, int32_t i)
    {
        const Members hand = Hand(m, hands, i);
        ScriptObject* const item = m.Use(hand.Get<ScriptObject*>(u"m_Item"));
        if (!item)
            return;
        ScriptObject& person = Owner(m, hands);
        Placed(m, *item, -1, false);
        TellLevel(m, state, hands, 3, *item);

        LetGo(m, state, hands, i);
        TellOfWeapon(m, state, person, 3, false, nullptr, i);

        // It goes on as the hand moved.
        Vector velocity, spin;
        ScriptObject& mesh = Part(m, person, u"Mesh");
        if (ScriptObject* const moves = MovesOfSocket(m, mesh, m.NameFrom(u"RightHand")))
        {
            const Vector &linear = Field<Vector>(m, *moves, u"CurrLinVel"), &angular = Field<Vector>(m, *moves, u"CurrAngVel");
            velocity = { linear.x * 0.5f, linear.y * 0.5f, linear.z * 0.5f }, spin = { angular.x * 0.08f, angular.y * 0.08f, angular.z * 0.08f };
        }
        Vector at;
        Rotator turned;
        if (!FindFreePlace(m, state, person, *item, at, turned))
            velocity = spin = {};
        else
        {
            constexpr float kFastest = 40000.0f; // squared
            if (const float now = MulAdd(velocity.z, velocity.z, MulAdd(velocity.y, velocity.y, velocity.x * velocity.x)); now > kFastest)
            {
                const float by = std::sqrt(kFastest / now);
                velocity = { by * velocity.x, velocity.y * by, by * velocity.z };
            }
            if (velocity.z > 100.0f)
                velocity.z = -velocity.z;
        }
        if (ScriptObject* const pickup = LayOut(m, state, person, *item, at, turned, false))
            LetFall(m, state, *pickup, velocity, spin);
    }

    bool PutDown(ScriptMachine& m, EngineState& state, ScriptObject& hands, const std::u16string& id)
    {
        ScriptObject &bag = Part(m, hands, u"m_InvManager"), &person = Owner(m, hands);
        const int32_t at_place = PlaceInBag(m, bag, id);
        ScriptObject* const item = at_place == -1 ? nullptr : m.Use(Slot(m, bag, at_place).Get<ScriptObject*>(u"m_Item"));
        if (!item || Field<int32_t>(m, *item, u"m_AttachPointIndex") != -1)
            return false;
        if (ScriptObject*& hidden = Field<ScriptObject*>(m, bag, u"m_Hidden"); hidden == item)
            hidden = nullptr;
        TellsAnimations(m, state, person, IdOf(m, *item), false);
        Loosen(m, state, person, Field<ScriptObject*>(m, *item, u"m_Mesh"));
        LeaveBag(m, state, hands, *item);
        Placed(m, *item, -1, false);
        Matrix hand;
        Vector at;
        Rotator turned;
        if (SocketOnMesh(m, state, Part(m, person, u"Mesh"), u"LeftHand", hand))
            at = { hand.m[3][0], hand.m[3][1], hand.m[3][2] }, turned = hand.ToRotator();
        else
        {
            turned = Field<Rotator>(m, person, u"Rotation");
            const Vector ahead = Ahead(turned), &own = Field<Vector>(m, person, u"Location");
            at = { own.x + ahead.x * 100.0f, own.y + ahead.y * 100.0f, own.z + ahead.z * 100.0f };
        }
        if (ScriptObject* const pickup = LayOut(m, state, person, *item, at, turned, true))
            LetFall(m, state, *pickup, {}, {});
        return true;
    }

    void TouchFound(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action)
    {
        ScriptObject &person = Owner(m, hands), &item = Part(m, action, u"m_Item");
        const Members hand = Hand(m, hands, Field<int32_t>(m, action, u"m_AttachIndex"));
        Field<ScriptObject*>(m, item, u"m_Owner") = &person;
        Fasten(m, state, person, Field<ScriptObject*>(m, item, u"m_Mesh"), hand.Get<ScriptName>(u"m_Socket"), true);
        hand.Get<int32_t>(u"m_Flags") |= 4;
        TakeFromLevel(m, state, action);
    }

    void KeepFound(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action)
    {
        ScriptObject &person = Owner(m, hands), &item = Part(m, action, u"m_Item"), &bag = Part(m, hands, u"m_InvManager");
        const int32_t i = Field<int32_t>(m, action, u"m_AttachIndex");
        const Members hand = Hand(m, hands, i);
        Loosen(m, state, person, Field<ScriptObject*>(m, item, u"m_Mesh"));
        hand.Get<int32_t>(u"m_Flags") &= ~4;
        if (Field<bool>(m, action, u"m_KeepInHand"))
        {
            TellsAnimations(m, state, person, IdOf(m, item), true);
            const int32_t at = Quietly(m, bag, [&] { return PutInBag(m, state, &bag, &item); });
            BecomesOwn(m, state, person, item, true);
            TellLevel(m, state, hands, 0, item);
            TakeInHand(m, state, hands, i, at);
            return; // (function 296 of a radio wants to be put away again)
        }
        ScriptObject* const weapon = WeaponIn(m, &item);
        if (weapon && Shoots(m, *weapon))
            if (const int32_t at = PlaceInBag(m, bag, IdOf(m, item)); at != -1)
            {
                ScriptObject& old = Needed(Slot(m, bag, at).Get<ScriptObject*>(u"m_Item"));
                PutCartridges(m, state, bag, Inside(m, SpecOf(m, *weapon), u"m_30Fire").Get<uint8_t>(u"m_GunType"), Field<int32_t>(m, *weapon, u"m_Ammo"), true);
                return Exchange(m, state, hands, old, item);
            }
        TellsAnimations(m, state, person, IdOf(m, item), true);
        MustBePlain(m, item); // function 300: maps and riddles do not come into the bag
        Quietly(m, bag, [&] { return PutInBag(m, state, &bag, &item); });
        const bool worn = Holster(m, state, person, item);
        BecomesOwn(m, state, person, item, true);
        Placed(m, item, -1, worn);
        TellLevel(m, state, hands, 0, item);
    }

    void LoadWeapon(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action)
    {
        ScriptObject* const weapon = m.Use(Hand(m, hands, Field<int32_t>(m, action, u"m_AttachIndex")).Get<ScriptObject*>(u"m_Weapon"));
        if (!weapon)
            return;
        const Members fire = Inside(m, SpecOf(m, *weapon), u"m_30Fire");
        const int32_t count = Field<bool>(m, action, u"m_AllAtOnce") ? Field<int32_t>(m, action, u"m_AmmoAmout") : 1;
        const int32_t taken = TakeCartridges(m, state, Part(m, hands, u"m_InvManager"), fire.Get<uint8_t>(u"m_GunType"), count);
        if (taken <= 0)
            return;
        if (Shoots(m, *weapon))
            Field<int32_t>(m, *weapon, u"m_Ammo") += taken;
        ScriptObject& person = Owner(m, hands);
        PlayFor(m, state, person, fire.Inside(u"m_XEffects").Get<ScriptObject*>(u"m_ReloadSound"), Field<Vector>(m, person, u"Location"), true, false);
    }

    void FollowSockets(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, const char16_t* cls, bool on)
    {
        ScriptObject& shape = Part(m, mesh, u"SkeletalMesh");
        const ScriptArray& sockets = Field<ScriptArray>(m, shape, u"Sockets");
        for (int32_t i = sockets.count; i-- > 0;)
        {
            ScriptObject* const socket = At(sockets, i);
            if (cls && !Is(m, Needed(socket), cls))
                continue;
            const ScriptArray& all = Field<ScriptArray>(m, mesh, u"SocketsData"); // 82BAF5A8
            if (i >= all.count)
                continue;
            ScriptObject*& now = reinterpret_cast<ScriptObject**>(all.data)[i];
            if (!on)
                now = nullptr;
            else if (!now)
            {
                ScriptObject& one = *m.MakeObject(m.Program().Find(u"SHGame.SHSocketRTimeData"), state.transient, {}, nullptr);
                const Matrix& at = Field<Matrix>(m, mesh, u"LocalToWorld");
                Field<int32_t>(m, one, u"Index") = i;
                Field<int32_t>(m, one, u"BoneIndex") = BoneNamed(state, &shape, Field<ScriptName>(m, Needed(socket), u"BoneName"));
                Field<Vector>(m, one, u"CurrPos") = { at.m[3][0], at.m[3][1], at.m[3][2] };
                Field<Quaternion>(m, one, u"CurrRot") = { 0, 0, 0, 1 };
                now = &one;
            }
        }
    }
}
