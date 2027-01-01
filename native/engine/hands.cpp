#include "hands.h"

#include "blows.h"
#include "bone_meshes.h"
#include "character_parts.h"
#include "character_states.h"
#include "components.h"
#include "diary.h"
#include "gadgets.h"
#include "interface_screens.h"
#include "offers.h"
#include "pickups.h"
#include "player_animations.h"
#include "level_steps.h"
#include "notices.h"
#include "poses.h"
#include "sequences.h"
#include "shots.h"
#include "solid_bodies.h"
#include "sounds.h"
#include "weapon_breaks.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <span>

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
        // By what things are counted, and what else has to be the same for two of a kind
        struct Sort
        {
            const char16_t *cls, *count, *kind;
        };
        const Sort& SortOf(ScriptMachine& m, ScriptObject& item)
        {
            static constexpr Sort kSorts[] = { { u"SHGame.SHInventory_Weapon", u"items.pickedup.weapon", u"m_WeaponSpec" }, { u"SHGame.SHInventory_Ammo", u"items.pickedup.ammo", u"m_AmmoDef" },
                                               { u"SHGame.SHInventory_Medikit", u"items.pickedup.medikit", u"m_MedikitDef" }, { u"SHGame.SHInventory_Puzzle", u"items.pickedup.puzzle", nullptr },
                                               { u"SHGame.SHInventory_Gadget", u"items.pickedup.gadget", nullptr }, { u"SHGame.SHInventory_Map", u"items.pickedup.map", nullptr },
                                               { u"SHGame.SHInventory_Mystery", u"items.pickedup.mystery", nullptr } };
            if (!Is(m, item, u"SHGame.SHInventory_WeaponFlashlight"))
                for (const Sort& one : kSorts)
                    if (Is(m, item, one.cls))
                        return one;
            throw NotWritten("a bright flashlight, or a thing of an unknown kind, that comes into a hand or the bag, or out of it");
        }
        bool IsForDiary(ScriptMachine& m, ScriptObject& item) { return Is(m, item, u"SHGame.SHInventory_Map") || Is(m, item, u"SHGame.SHInventory_Mystery"); } // not function 300

        void ShowFound(ScriptMachine& m, EngineState& state, ScriptObject& item) // in 82AFFD50
        {
            const Members words = Inside(m, Part(m, item, u"m_Definition"), u"m_Desc");
            ScriptObject *const picture = words.Get<ScriptObject*>(u"m_Picture"), *const screen = picture ? Notices(m, state) : nullptr;
            if (!screen)
                return;
            constexpr float kShown = 3.0f; // seconds
            ShowNewIcon(m, state, *screen, AddressOf(m, Field<ScriptObject*>(m, item, u"m_PickedUpNotifyIcon")), true);
            ShowFoundThing(m, *screen, TextOf(m, state, words.Get<ScriptName>(u"m_BDesc")), picture, kShown); // function 372, 82AE3CC8
        }

        // Functions 324 (82AFFD50, 82B00838, 82AFFFF8, 82B00410, 82B00748, 82B000F0, 82B00258, 82B005D8)
        void BecomesOwn(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& item, bool shows)
        {
            const Sort& sort = SortOf(m, item);
            const bool gadget = IsGadget(m, item), for_diary = IsForDiary(m, item);
            int32_t& flags = Field<int32_t>(m, item, u"m_Flags");
            if ((shows || (!sort.kind && !gadget && !for_diary)) && !(flags & 8))
                CountForPlayer(m, state, &person, sort.count);
            flags |= 8;
            if (for_diary)
                Is(m, item, u"SHGame.SHInventory_Map") ? GetFromMap(m, state, item) : GetFromMystery(m, state, item);
            else if (shows && !WeaponIn(m, &item))
                ShowFound(m, state, item);
            if (ScriptObject* mesh = m.Use(Field<ScriptObject*>(m, item, u"m_Mesh")))
            {
                Field<bool>(m, *mesh, u"BlockActors") = false, Field<bool>(m, *mesh, u"CollideActors") = false;
                SetBlockBodies(m, state, *mesh, false);
            }
            else
                throw ScriptError("a thing without a shape that a person gets");
            Field<int32_t>(m, item, u"m_AttachPointIndex") = -1, Field<bool>(m, item, u"m_InHolster") = false;
            if (gadget)
                GadgetOfPerson(m, state, item, person);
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
                ReadyToShoot(m, state, *shot, weapon);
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
            MoveItem(m, state, item, Goes::Away);
        }

        bool IsSame(ScriptMachine& m, ScriptObject& a, ScriptObject& b) // function 312
        {
            const Sort& sort = SortOf(m, a);
            if (Field<ScriptObject*>(m, a, u"m_Definition") != Field<ScriptObject*>(m, b, u"m_Definition"))
                return false;
            if (Is(m, b, u"SHGame.SHInventory_Mystery")) // 82B00540
                return Is(m, a, u"SHGame.SHInventory_Mystery") && Inside(m, a, u"m_MysteryDef").Get<ScriptObject*>(u"m_GfxMovie") == Inside(m, b, u"m_MysteryDef").Get<ScriptObject*>(u"m_GfxMovie");
            if (Is(m, a, u"SHGame.SHInventory_Map") && Is(m, b, u"SHGame.SHInventory_Map")) // 82B00188
            {
                const auto maps = [&](ScriptObject& of) {
                    const ScriptArray& all = Inside(m, of, u"m_MapDef").Get<ScriptArray>(u"m_Maps");
                    return std::span(reinterpret_cast<ScriptObject* const*>(all.data), size_t(all.count));
                };
                return std::ranges::equal(maps(a), maps(b));
            }
            return Is(m, b, sort.cls) && (!sort.kind || Field<ScriptObject*>(m, a, sort.kind) == Field<ScriptObject*>(m, b, sort.kind));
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

        // Actions of a hand's kind (SHInventoryController.ActionData)
        bool TakesClass(ScriptMachine& m, const Members& kind, DefinitionId cls)
        {
            ScriptObject* const own = m.Use(kind.Get<ScriptObject*>(u"m_Class"));
            return own && m.Program().IsA(cls, own->stored);
        }
        void AddTo(const Members& kind, const char16_t* list, ScriptObject* action)
        {
            ScriptArray& all = kind.Get<ScriptArray>(list);
            InsertInArray(kind.ElementOf(list), all, all.count, 1);
            reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = action;
        }
        void Asks(ScriptMachine& m, const EngineState& state, ScriptObject& person, const char16_t* cls, const std::function<void(ScriptObject&)>& tell) // function 1228 of a person
        {
            ScriptObject& action = *m.MakeObject(m.Program().Find(cls), state.transient, {}, nullptr);
            tell(action);
            Append(m, person, u"m_NewActions", &action);
        }
        void AsksToEquip(ScriptMachine& m, const EngineState& state, ScriptObject& person, const std::u16string& id, int32_t hand = 0) // 82BA29A8
        {
            Asks(m, state, person, u"SHGame.PawnActionEquipInstant", [&](ScriptObject& a) { Field<std::u16string>(m, a, u"m_ItemName") = id, Field<int32_t>(m, a, u"m_AttachIndex") = hand; });
        }

        // 82AF4B58: something new in the bag. A player with nothing in the hand takes it at once
        void ComesIntoBag(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& item, bool shows)
        {
            constexpr int32_t kWillHold = 2; // of a hand's flags
            ScriptObject& person = Owner(m, hands);
            const bool player = IsPlayer(m, person), weapon = WeaponIn(m, &item) != nullptr;
            bool worn = false, takes = false;
            if (player)
            {
                const Members hand = Hand(m, hands, 0);
                int32_t& flags = hand.Get<int32_t>(u"m_Flags");
                if (!hand.Get<ScriptObject*>(u"m_Item") && !(flags & kWillHold) && (weapon || Is(m, item, u"SHGame.SHInventory_Gadget")))
                {
                    AsksToEquip(m, state, person, IdOf(m, item));
                    if (weapon)
                        TellOfWeapon(m, state, person, 7, false, &item, 0);
                    flags |= kWillHold, takes = true;
                }
            }
            if (!takes)
                worn = Holster(m, state, person, item);
            TellsAnimations(m, state, person, IdOf(m, item), true);
            BecomesOwn(m, state, person, item, shows);
            MoveItem(m, state, item, Goes::Bag, -1, worn);
            TellLevel(m, state, hands, 0, item);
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
                return MoveItem(m, state, item, Goes::Bag, -1, Holster(m, state, person, item));
            const Members hand = Hand(m, hands, i);
            Arms(m, state, hand, now);
            hand.Get<ScriptObject*>(u"m_Item") = &item, hand.Get<ScriptObject*>(u"m_Weapon") = now;
            Fasten(m, state, person, Field<ScriptObject*>(m, item, u"m_Mesh"), hand.Get<ScriptName>(u"m_Socket"), true);
            if (IdOf(m, old) != IdOf(m, item))
                TellOfWeapon(m, state, person, 7, false, now, i);
            MoveItem(m, state, item, Goes::Hand, i);
        }
    }

    // Out of a SHGame.SHInventory.InventorySaveData. Null if it is not known, or of a kind that nobody carries around, as maps
    ScriptObject* MakeSaved(ScriptMachine& m, EngineState& state, const Members& saved) // 82AFBD38
    {
        const auto named = [&](const char16_t* name, const char16_t* cls) {
            return m.Use(FindObject(m, saved.Get<std::u16string>(name), ClassObject(m, m.Program().Find(cls)), false));
        };
        ScriptObject *const definition = named(u"m_ResCommon", u"SHGame.SHInventoryDef"), *const kind = named(u"m_ResSpecific", u"Core.Object");
        if (!definition || (!kind && !saved.Get<std::u16string>(u"m_ResSpecific").empty()))
            return nullptr;
        ScriptObject* const cls = m.Use(saved.Get<ScriptObject*>(u"m_Class"));
        const int32_t number = saved.Get<int32_t>(u"m_ItemData");
        const auto exactly = [&](const char16_t* name) { return cls && cls->stored == m.Program().Find(name); };
        const auto sort_of = [&](const char16_t* name) { return cls && m.Program().IsA(cls->stored, m.Program().Find(name)); };
        ScriptObject* item = nullptr;
        if (exactly(u"SHGame.SHInventory_Ammo"))
            item = MakeCartridges(m, state, definition, As(m, kind, u"SHGame.SHInventoryDef_Ammo"));
        else if (exactly(u"SHGame.SHInventory_Medikit"))
            item = MakeMedicine(m, state, nullptr, definition, As(m, kind, u"SHGame.SHInventoryDef_Medikit"));
        else if (exactly(u"SHGame.SHInventory_Puzzle"))
            item = MakeThing(m, state, cls->stored, nullptr, definition);
        else if (sort_of(u"SHGame.SHInventory_Weapon"))
        {
            item = &Needed(MakeWeapon(m, state, nullptr, definition, As(m, kind, u"SHGame.SHInventoryDef_WeaponSpec"), cls));
            if (Shoots(m, *item))
                Field<int32_t>(m, *item, u"m_Ammo") = number;
        }
        else if (sort_of(u"SHGame.SHInventory_Gadget"))
        {
            item = MakeGadget(m, state, nullptr, definition, cls);
            if (item && saved.Get<bool>(u"m_Enabled"))
                SwitchGadget(m, state, *item, true);
            if (sort_of(u"SHGame.SHInventory_GadgetFlashUV"))
                SetLightType(m, state, Needed(item), uint8_t(number));
        }
        if (item)
            Field<int32_t>(m, *item, u"m_Flags") = saved.Get<int32_t>(u"m_Flags");
        return item;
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

    int32_t PutInBag(ScriptMachine& m, EngineState& state, ScriptObject* bag, ScriptObject* item, bool shows)
    {
        ScriptObject* const hands = bag ? m.Use(Field<ScriptObject*>(m, *bag, u"m_Controller")) : nullptr;
        if (!item || !hands)
            return -1;
        if (Is(m, *item, u"SHGame.SHInventory_Ammo"))
            return PutCartridges(m, state, *bag, Field<uint8_t>(m, Part(m, *item, u"m_AmmoDef"), u"m_GunType"), Field<int32_t>(m, *item, u"m_Amount"), false);
        Field<ScriptObject*>(m, *item, u"m_Owner") = Field<ScriptObject*>(m, *hands, u"m_Pawn");
        if (Field<bool>(m, *bag, u"m_InformController"))
            ComesIntoBag(m, state, *hands, *item, shows);
        Field<bool>(m, *bag, u"m_Sorted") = false;

        ScriptArray& slots = Field<ScriptArray>(m, *bag, kSlots);
        int32_t at = 0;
        while (at < slots.count && !IsSame(m, Needed(m.Use(Slot(m, *bag, at).Get<ScriptObject*>(u"m_Item"))), *item))
            at++;
        if (at == slots.count)
            ResizeArray(ElementOf(m, *bag, kSlots), slots, slots.count + 1);
        const Members slot = Slot(m, *bag, at);
        const int32_t most = MostOf(m, *item);
        int32_t& count = slot.Get<int32_t>(u"m_Amount");
        if (count == most)
            return -1; // no more of them fit
        if (!slot.Get<ScriptObject*>(u"m_Item"))
            slot.Get<ScriptObject*>(u"m_Item") = item;
        count = std::min(most, count + Field<int32_t>(m, *item, u"m_Amount"));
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

    // ---- What was saved ----

    namespace
    {
        ScriptObject& New(ScriptMachine& m, const EngineState& state, const char16_t* cls) { return Needed(m.Use(m.MakeObject(m.Program().Find(cls), state.transient, {}, nullptr))); }

        // 82B087A0: how a hand strikes
        ScriptObject& MakeStrikes(ScriptMachine& m, const EngineState& state, ScriptObject& person, ScriptName socket, ScriptName other)
        {
            ScriptObject& strikes = New(m, state, u"SHGame.SHAttack_Melee");
            Field<ScriptObject*>(m, strikes, u"m_Pawn") = &person, Field<ScriptName>(m, strikes, u"m_AttachSocket") = socket;
            const float reach = Field<float>(m, person, u"m_MeleeAttackTargetEnum_Radius");
            Field<float>(m, strikes, u"m_TargetsEnumSqrRad") = reach * reach;

            ScriptObject& form = New(m, state, u"SHGame.SHMeleeWeaponDamageModel");
            Field<ScriptObject*>(m, strikes, u"m_DmgModel") = &form;
            Field<ScriptObject*>(m, form, u"m_Pawn") = &person;
            Field<ScriptName>(m, form, u"m_SocketName") = socket, Field<ScriptName>(m, form, u"m_SocketNameSpec") = other;
            Field<bool>(m, form, u"m_AddSpecSeg") = Field<bool>(m, form, u"m_DbgDrawTrails") = false; // and 82B0A400: it has no form yet

            const ScriptArray& targets = Field<ScriptArray>(m, strikes, u"m_TargetsDef");
            for (int32_t i = targets.count; i-- > 0;)
                if (!InList(m, strikes, u"m_TargetsDef", targets, i).Get<ScriptObject*>(u"m_Class"))
                    RemoveFromArray(ElementOf(m, strikes, u"m_TargetsDef"), Field<ScriptArray>(m, strikes, u"m_TargetsDef"), i, 1);
            return strikes;
        }

        // 82B07588: how it shoots, with the light and the smoke of the shot
        ScriptObject& MakeShots(ScriptMachine& m, EngineState& state, ScriptObject& person)
        {
            ScriptObject &shots = New(m, state, u"SHGame.SHAttack_Fire"), &light = New(m, state, u"Engine.PointLightComponent");
            Field<ScriptObject*>(m, shots, u"m_Pawn") = &person;
            Field<ScriptObject*>(m, shots, u"m_Light") = &light;
            Field<float>(m, light, u"Radius") = 500.0f;
            const Members color = Inside(m, light, u"LightColor");
            color.Get<uint8_t>(u"R") = color.Get<uint8_t>(u"A") = 255, color.Get<uint8_t>(u"G") = 210, color.Get<uint8_t>(u"B") = 100;
            Field<bool>(m, light, u"bUseVolumes") = false;
            Inside(m, light, u"LightingChannels").Get<bool>(u"Dynamic") = true;
            if (bool& on = Field<bool>(m, light, u"bEnabled"); on)
                on = false, MarkComponent(m, state, light, Change::Everything);
            ScriptObject& smoke = New(m, state, u"Engine.ParticleSystemComponent");
            Field<ScriptObject*>(m, shots, u"m_Particle") = &smoke;
            constexpr uint8_t kAfterMoves = 3;
            Field<bool>(m, smoke, u"bAutoActivate") = false, Field<uint8_t>(m, smoke, u"TickGroup") = kAfterMoves;
            return shots;
        }

        // 82AF0F40: one more hand, if the mesh has a point for it
        bool AddHand(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptName socket, ScriptName other, bool attacks)
        {
            constexpr int32_t kAttacks = 1;
            ScriptObject& person = Owner(m, hands);
            const ScriptArray& points = Field<ScriptArray>(m, Part(m, Part(m, person, u"Mesh"), u"SkeletalMesh"), u"Sockets"); // 8271B7A0
            bool there = false;
            for (int32_t i = 0; i < points.count && !there && !(socket == ScriptName{}); i++)
                there = At(points, i) && Field<ScriptName>(m, *m.Use(At(points, i)), u"SocketName") == socket;
            if (!there)
                return false;
            ScriptObject *const strikes = attacks ? &MakeStrikes(m, state, person, socket, other) : nullptr, *const shots = attacks ? &MakeShots(m, state, person) : nullptr;
            ScriptArray& all = Field<ScriptArray>(m, hands, kHands);
            InsertInArray(ElementOf(m, hands, kHands), all, all.count, 1);
            const Members hand = Hand(m, hands, all.count - 1);
            hand.Get<ScriptName>(u"m_Socket") = socket, hand.Get<int32_t>(u"m_Flags") = attacks ? kAttacks : 0;
            hand.Get<ScriptObject*>(u"m_AttackM") = strikes, hand.Get<ScriptObject*>(u"m_AttackF") = shots;
            return true;
        }
    }

    void GetFirstThings(ScriptMachine& m, EngineState& state, ScriptObject& person)
    {
        constexpr int32_t kFromTheStart = 8;
        constexpr uint8_t kSoon = 2;
        const bool player = IsPlayer(m, person);
        bool& tells = Field<bool>(m, Part(m, person, u"m_InventoryManager"), u"m_InformController");
        tells = false;
        const ScriptArray& things = Field<ScriptArray>(m, person, u"m_ItemsAttachement");
        int32_t hand = 0;
        for (int32_t i = 0; i < things.count; i++)
        {
            const Members thing = InList(m, person, u"m_ItemsAttachement", things, i);
            const bool attacks = thing.Get<bool>(u"m_AllowAttacks");
            const bool holds = AddHand(m, state, Part(m, person, u"m_InventoryController"), thing.Get<ScriptName>(u"m_Socket"), thing.Get<ScriptName>(u"m_SocketSpec"), attacks);
            if (ScriptObject* const weapon = MakeWeapon(m, state, nullptr, m.Use(thing.Get<ScriptObject*>(u"m_WpnDef")), m.Use(thing.Get<ScriptObject*>(u"m_WpnSpec"))))
            {
                Field<int32_t>(m, *weapon, u"m_Flags") |= kFromTheStart;
                if (thing.Get<bool>(u"m_ForceEquip") && holds)
                    AsksToEquip(m, state, person, IdOf(m, *weapon), hand);
                PutInBag(m, state, Field<ScriptObject*>(m, person, u"m_InventoryManager"), weapon);
                if (player)
                    HoldAnimations(m, state, IdOf(m, *weapon), kSoon);
            }
            hand += holds;
        }
        tells = true;
    }

    void EmptyBag(ScriptMachine& m, EngineState& state, ScriptObject& bag)
    {
        ScriptObject& person = Owner(m, Part(m, bag, u"m_Controller"));
        const ScriptArray& slots = Field<ScriptArray>(m, bag, kSlots);
        for (int32_t i = 0; i < slots.count && IsPlayer(m, person); i++)
            LetGoOfAnimations(m, state, IdOf(m, Needed(m.Use(Slot(m, bag, i).Get<ScriptObject*>(u"m_Item")))));
        for (int32_t i = slots.count; i-- > 0;)
            if (i < slots.count)
                TakeOutOfBag(m, state, bag, i, true);
        Field<ScriptObject*>(m, bag, u"m_Hidden") = nullptr;
    }

    void FillBag(ScriptMachine& m, EngineState& state, ScriptObject& bag, ScriptObject* data)
    {
        EmptyBag(m, state, bag); // function 292
        ScriptObject* const hands = m.Use(Field<ScriptObject*>(m, bag, u"m_Controller"));
        if (!data || !Is(m, *data, u"SHGame.SHInventoryManagerSaveData") || !hands)
            return;
        ScriptObject& person = Owner(m, *hands);
        ScriptArray& slots = Field<ScriptArray>(m, bag, kSlots);
        const ScriptArray& saved = Field<ScriptArray>(m, *data, kSlots);
        for (int32_t i = 0; i < saved.count; i++)
        {
            const Members one = InList(m, *data, kSlots, saved, i);
            ScriptObject* const item = MakeSaved(m, state, one);
            if (!item)
                continue; // the original notes in its log that it could not be made
            ResizeArray(ElementOf(m, bag, kSlots), slots, slots.count + 1);
            const Members slot = Slot(m, bag, slots.count - 1);
            slot.Get<ScriptObject*>(u"m_Item") = item, slot.Get<int32_t>(u"m_Amount") = one.Get<int32_t>(u"m_Amount");
            Field<ScriptObject*>(m, *item, u"m_Owner") = &person;
            const bool worn = Holster(m, state, person, *item);
            BecomesOwn(m, state, person, *item, false);
            MoveItem(m, state, *item, Goes::Bag, -1, worn);
        }
        Field<bool>(m, bag, u"m_Sorted") = false;
        if (const int32_t hidden = Field<int32_t>(m, *data, u"m_Hidden"); hidden != -1)
            Field<ScriptObject*>(m, bag, u"m_Hidden") = hidden >= 0 && hidden < slots.count ? Slot(m, bag, hidden).Get<ScriptObject*>(u"m_Item") : nullptr;
        if (!IsPlayer(m, person) || !state.animations)
            return;
        for (int32_t i = 0; i < slots.count; i++)
            HoldAnimations(m, state, IdOf(m, *m.Use(Slot(m, bag, i).Get<ScriptObject*>(u"m_Item"))), 2);
        FindAnimations(m, state);
    }

    void FillHands(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject* data)
    {
        if (!data || !Is(m, *data, u"SHGame.SHInventoryControllerSaveData"))
            return;
        ScriptObject* const person = m.Use(Field<ScriptObject*>(m, hands, u"m_Pawn"));
        for (int32_t i = 0; i < Field<ScriptArray>(m, hands, u"m_AttachPoints").count; i++)
        {
            const Members hand = Hand(m, hands, i);
            ScriptObject* const item = m.Use(hand.Get<ScriptObject*>(u"m_Item"));
            if (!item)
                continue;
            Loosen(m, state, Needed(person), Field<ScriptObject*>(m, *item, u"m_Mesh"));
            Arms(m, state, hand, nullptr);
            hand.Get<ScriptObject*>(u"m_Item") = hand.Get<ScriptObject*>(u"m_Weapon") = nullptr;
        }
        const ScriptArray& saved = Field<ScriptArray>(m, *data, u"m_ItemID");
        for (int32_t i = saved.count; i-- > 0;)
        {
            const std::u16string& id = reinterpret_cast<const std::u16string*>(saved.data)[i];
            if (id.empty())
                continue;
            ScriptObject& bag = Part(m, hands, u"m_InvManager");
            if (const int32_t at = PlaceInBag(m, bag, id); at != -1) // otherwise the original notes in its log that it is not there
                AsksToEquip(m, state, Needed(person), IdOf(m, Needed(m.Use(Slot(m, bag, at).Get<ScriptObject*>(u"m_Item")))), i);
        }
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
        const Members ones = InList(m, bag, u"m_GunTypeAmmo", Field<ScriptArray>(m, bag, u"m_GunTypeAmmo"), kind);
        ScriptObject* const item = MakeCartridges(m, state, m.Use(ones.Get<ScriptObject*>(u"m_ItemDef")), m.Use(ones.Get<ScriptObject*>(u"m_AmmoDef")));
        if (!item)
            return told;
        ScriptObject& person = Owner(m, Part(m, bag, u"m_Controller"));
        Field<bool>(m, bag, u"m_Sorted") = false, Field<ScriptObject*>(m, *item, u"m_Owner") = &person;
        if (tells)
            BecomesOwn(m, state, person, *item, true);
        ScriptArray& slots = Field<ScriptArray>(m, bag, kSlots);
        ResizeArray(ElementOf(m, bag, kSlots), slots, slots.count + 1);
        const Members slot = Slot(m, bag, slots.count - 1);
        slot.Get<ScriptObject*>(u"m_Item") = item, slot.Get<int32_t>(u"m_Amount") = count;
        return slots.count - 1;
    }

    int32_t CartridgesFor(ScriptMachine& m, ScriptObject& bag, uint8_t kind)
    {
        int32_t all = 0;
        for (int32_t i = Field<ScriptArray>(m, bag, kSlots).count; i-- > 0;)
        {
            const Members slot = Slot(m, bag, i);
            ScriptObject* const item = slot.Get<ScriptObject*>(u"m_Item");
            if (FitsKind(m, item, kind))
                all += slot.Get<int32_t>(u"m_Amount");
            else if (ScriptObject* const weapon = As(m, item, u"SHGame.SHInventory_Ammo") ? nullptr : WeaponIn(m, item); weapon && Shoots(m, *weapon) && Inside(m, SpecOf(m, *weapon), u"m_30Fire").Get<uint8_t>(u"m_GunType") == kind)
                all += Field<int32_t>(m, *weapon, u"m_Ammo");
        }
        return all;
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
        MoveItem(m, state, *item, Goes::Hand, i);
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
        MoveItem(m, state, *item, Goes::Bag, -1, worn);
    }

    void TellOfWeapon(ScriptMachine& m, const EngineState& state, ScriptObject& person, uint8_t cause, bool other_grasp, ScriptObject* weapon, int32_t hand, ScriptObject* model)
    {
        constexpr const char16_t* kNews = u"SHGame.PawnActionWeaponChanged";
        ScriptObject& news = *m.MakeObject(m.Program().Find(kNews), state.transient, {}, nullptr);
        Field<uint8_t>(m, news, u"m_Cause") = cause, Field<bool>(m, news, u"m_ChangeGrasp") = other_grasp;
        Field<ScriptObject*>(m, news, u"m_Weapon") = weapon, Field<ScriptObject*>(m, news, u"m_WeaponModel") = model, Field<int32_t>(m, news, u"m_AttachIndex") = hand;
        Append(m, person, u"m_NewActions", &news);
    }

    void LeaveHands(ScriptMachine& m, EngineState& state, ScriptObject& hands)
    {
        const ScriptArray& points = Field<ScriptArray>(m, hands, u"m_AttachPoints");
        for (int32_t i = 0; i < points.count; i++)
            Arms(m, state, InList(m, hands, u"m_AttachPoints", points, i), nullptr);
        ScriptObject& bag = Part(m, hands, u"m_InvManager");
        Field<ScriptObject*>(m, bag, u"m_Controller") = nullptr;
        Field<bool>(m, bag, u"m_InformController") = false;
        Field<ScriptObject*>(m, hands, u"m_Pawn") = nullptr;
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

    static int32_t PlaceOfSocket(ScriptMachine& m, ScriptObject& mesh, ScriptName name) // 82BAF540: which of the sockets of a mesh has a name, or -1
    {
        ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, mesh, u"SkeletalMesh"));
        for (int32_t i = shape ? Field<ScriptArray>(m, *shape, u"Sockets").count : 0; i-- > 0;)
            if (ScriptObject* const socket = m.Use(At(Field<ScriptArray>(m, *shape, u"Sockets"), i)); socket && Field<ScriptName>(m, *socket, u"SocketName") == name)
                return i;
        return -1;
    }
    ScriptObject* MovesOfSocket(ScriptMachine& m, ScriptObject& mesh, ScriptName name)
    {
        const int32_t i = PlaceOfSocket(m, mesh, name);
        const ScriptArray& all = Field<ScriptArray>(m, mesh, u"SocketsData");
        return i >= 0 && i < all.count ? m.Use(At(all, i)) : nullptr;
    }

    int32_t PlaceInBag(ScriptMachine& m, ScriptObject& bag, ScriptObject& item)
    {
        const ScriptArray& slots = Field<ScriptArray>(m, bag, kSlots);
        for (int32_t i = 0; i < slots.count; i++)
            if (IsSame(m, Needed(m.Use(Slot(m, bag, i).Get<ScriptObject*>(u"m_Item"))), item))
                return i;
        return -1;
    }

    // 82AF53E0: something else is where a thing was in the bag. -1 if that was not there, or the new one is already
    static int32_t ReplaceInBag(ScriptMachine& m, ScriptObject& bag, ScriptObject& old, ScriptObject& item)
    {
        if (Is(m, old, u"SHGame.SHInventory_Ammo") != Is(m, item, u"SHGame.SHInventory_Ammo"))
            return -1;
        const int32_t at = PlaceInBag(m, bag, old);
        if (at == -1 || PlaceInBag(m, bag, item) != -1)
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
        MoveItem(m, state, *item, Goes::Away);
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
        MoveItem(m, state, *item, Goes::Down);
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
        if (ScriptObject* const pickup = LayOut(m, state, &person, *item, at, turned, false))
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
        MoveItem(m, state, *item, Goes::Down);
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
        if (ScriptObject* const pickup = LayOut(m, state, &person, *item, at, turned, true))
            LetFall(m, state, *pickup, {}, {});
        return true;
    }

    bool PutDownAt(ScriptMachine& m, EngineState& state, ScriptObject& hands, const std::u16string& id, bool falls, const Vector& at, const Rotator& turned)
    {
        ScriptObject &bag = Part(m, hands, u"m_InvManager"), &person = Owner(m, hands);
        const int32_t slot = PlaceInBag(m, bag, id);
        ScriptObject* const item = slot == -1 ? nullptr : m.Use(Slot(m, bag, slot).Get<ScriptObject*>(u"m_Item"));
        if (!item)
            return false;
        Forget(m, state, hands, *item);
        LeaveBag(m, state, hands, *item);
        if (ScriptObject* const pickup = LayOut(m, state, &person, *item, at, turned, true))
            LieDown(m, state, *pickup, falls ? Lying::Free : Lying::Still);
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
            if (Is(m, item, u"SHGame.SHInventory_GadgetWalkieTalkie")) // function 296: it does not stay in the hand
                Field<bool>(m, action, u"m_Unequip") = true;
            return;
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
        bool worn = false;
        if (!IsForDiary(m, item))
        {
            Quietly(m, bag, [&] { return PutInBag(m, state, &bag, &item); });
            worn = Holster(m, state, person, item);
        }
        BecomesOwn(m, state, person, item, true);
        MoveItem(m, state, item, Goes::Bag, -1, worn);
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

    static void FollowOne(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, int32_t i, bool on) // 82BAF5A8
    {
        const ScriptArray& all = Field<ScriptArray>(m, mesh, u"SocketsData");
        if (i < 0 || i >= all.count)
            return;
        ScriptObject*& now = reinterpret_cast<ScriptObject**>(all.data)[i];
        if (!on)
            now = nullptr;
        else if (!now)
        {
            ScriptObject &shape = Part(m, mesh, u"SkeletalMesh"), &socket = Needed(m.Use(At(Field<ScriptArray>(m, shape, u"Sockets"), i)));
            ScriptObject& one = *m.MakeObject(m.Program().Find(u"SHGame.SHSocketRTimeData"), state.transient, {}, nullptr);
            const Matrix& at = Field<Matrix>(m, mesh, u"LocalToWorld");
            Field<int32_t>(m, one, u"Index") = i;
            Field<int32_t>(m, one, u"BoneIndex") = BoneNamed(state, &shape, Field<ScriptName>(m, socket, u"BoneName"));
            Field<Vector>(m, one, u"CurrPos") = { at.m[3][0], at.m[3][1], at.m[3][2] };
            Field<Quaternion>(m, one, u"CurrRot") = { 0, 0, 0, 1 };
            now = &one;
        }
    }

    void FollowSockets(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, const char16_t* cls, bool on)
    {
        const ScriptArray& sockets = Field<ScriptArray>(m, Part(m, mesh, u"SkeletalMesh"), u"Sockets");
        for (int32_t i = sockets.count; i-- > 0;)
            if (!cls || Is(m, Needed(At(sockets, i)), cls))
                FollowOne(m, state, mesh, i, on);
    }

    // ---- What somebody does with things ----

    namespace
    {
        constexpr const char16_t *kAttack = u"SHGame.PawnActionAttackStandard", *kOpen = u"SHGame.PawnActionOpenInventory", *kPieces = u"SHGame.SHSkeletalMeshSocket_WeaponBreakup";

        // Before something leaves the hand by a throw or a fall it is known how the hands with weapons move, and during a blow the weapons themselves too.
        void FollowHands(ScriptMachine& m, EngineState& state, ScriptObject& hands, bool own, bool weapons, bool on)
        {
            ScriptObject* const mesh = As(m, m.Use(Field<ScriptObject*>(m, Owner(m, hands), u"Mesh")), u"SHGame.SHAnimSkelMeshComponent");
            const ScriptArray& points = Field<ScriptArray>(m, hands, kHands);
            for (int32_t i = 0; i < points.count; i++)
            {
                const Members hand = Hand(m, hands, i);
                ScriptObject* const weapon = m.Use(hand.Get<ScriptObject*>(u"m_Weapon"));
                if (!weapon)
                    continue;
                if (own && mesh)
                    FollowOne(m, state, *mesh, PlaceOfSocket(m, *mesh, hand.Get<ScriptName>(u"m_Socket")), on);
                if (ScriptObject* const thing = weapons ? m.Use(Field<ScriptObject*>(m, *weapon, u"m_Mesh")) : nullptr)
                    FollowSockets(m, state, *thing, kPieces, on);
            }
        }

        // Function 340 of a thing
        void UseUp(ScriptMachine& m, EngineState& state, ScriptObject& item)
        {
            SortOf(m, item);
            if (!Is(m, item, u"SHGame.SHInventory_Medikit"))
                return;
            ScriptObject* const person = As(m, m.Use(Field<ScriptObject*>(m, item, u"m_Owner")), u"SHGame.SHPawn"); // 82B00468
            if (!person)
                return;
            ScriptObject* const kind = m.Use(Field<ScriptObject*>(m, item, u"m_MedikitDef"));
            Asks(m, state, *person, u"SHGame.PawnActionHeal", [&](ScriptObject& a) { Field<ScriptObject*>(m, a, u"m_Medikit") = kind; });
            CountForPlayer(m, state, person, u"items.used.medikit");
            PlayFor(m, state, *person, Field<ScriptObject*>(m, Needed(kind), u"m_Sound"), Field<Vector>(m, *person, u"Location"), false, false);
        }
        void TakeOneOut(ScriptMachine& m, EngineState& state, ScriptObject& hands, int32_t at, ScriptObject& item)
        {
            ScriptObject& bag = Part(m, hands, u"m_InvManager");
            Quietly(m, bag, [&] {
                if (at >= 0 && at < Field<ScriptArray>(m, bag, kSlots).count)
                    TakeOutOfBag(m, state, bag, at, false);
                return true;
            });
            TellsAnimations(m, state, Owner(m, hands), IdOf(m, item), false);
        }

        // 82AF3950: something out of the bag is used, on the place that asks for it if there is one. Its number, 0, or -1 if that does not work
        int32_t UseThing(ScriptMachine& m, EngineState& state, ScriptObject& hands, int32_t at)
        {
            ScriptObject &bag = Part(m, hands, u"m_InvManager"), &person = Owner(m, hands);
            ScriptObject* const item = at >= 0 && at < Field<ScriptArray>(m, bag, kSlots).count ? m.Use(Slot(m, bag, at).Get<ScriptObject*>(u"m_Item")) : nullptr;
            if (!item)
                return -1;
            constexpr uint8_t kUseItem = 17; // of an SHInteraction
            ScriptObject* const use = m.Use(UseOf(m, person));
            if (!use || Field<uint8_t>(m, *use, u"m_ID") != kUseItem)
            {
                UseUp(m, state, *item);
                TellLevel(m, state, hands, 2, *item);
                TakeOneOut(m, state, hands, at, *item);
                return at;
            }

            constexpr uint32_t kUses = 14; // of m_PawnStateData
            const ObjectVariable& state_data = *person.type->by_name.at({ m.World().Names().Index(u"m_PawnStateData"), 0 });
            if (!As(m, m.Use(reinterpret_cast<ScriptObject**>(person.data + state_data.offset)[kUses]), kOpen))
                throw ScriptError("something out of a bag that nobody opened");
            ScriptObject& data = Needed(As(m, m.Use(Field<ScriptObject*>(m, *use, u"m_Data")), u"SHGame.SHInteractionData_OpenInventory"));
            if (ScriptObject* const place = As(m, m.Use(Field<ScriptObject*>(m, *use, u"m_Target")), u"SHGame.ActionPoint2"); place && !CanBegin(m, state, *place, m.Use(Field<ScriptObject*>(m, *use, u"m_Instigator"))))
                return -1;
            // Which of the sets that it asks for has only this
            const ScriptArray& sets = Field<ScriptArray>(m, data, u"m_Sets");
            for (int32_t i = 0; i < sets.count; i++)
            {
                const Members set = InList(m, data, u"m_Sets", sets, i);
                const ScriptArray& names = set.Get<ScriptArray>(u"m_Items");
                if (names.count != 1 || CompareText(*reinterpret_cast<const std::u16string*>(names.data), IdOf(m, *item)) != 0)
                    continue;
                Field<int32_t>(m, data, u"m_UsedSetIndex") = i;
                TellLevel(m, state, hands, 2, *item);
                if (Is(m, *item, u"SHGame.SHInventory_Gadget")) // it stays with the person, who only takes it in the hand
                {
                    if (Field<int32_t>(m, *item, u"m_AttachPointIndex") != -1)
                        return 0;
                    if (!Hand(m, hands, 0).Get<ScriptObject*>(u"m_Item"))
                        AsksToEquip(m, state, person, IdOf(m, *item));
                    else // 82BA3370
                        Asks(m, state, person, u"SHGame.PawnActionSwapItem", [&](ScriptObject& a) {
                            Field<std::u16string>(m, a, u"m_ItemID") = IdOf(m, *item), Field<int32_t>(m, a, u"m_AttachIndex") = 0;
                            Field<bool>(m, a, u"m_Hide") = Field<bool>(m, a, u"m_Instant") = true;
                        });
                }
                else if (set.Get<bool>(u"m_Remove"))
                {
                    ScriptObject& one = *item;
                    Quietly(m, bag, [&] { return TakeOutOfBag(m, state, bag, at, false), true; });
                    CountForPlayer(m, state, &person, u"items.used.puzzle");
                    TellsAnimations(m, state, person, IdOf(m, one), false);
                }
                return 0;
            }
            return -1;
        }

        // 82AF3FE8: cartridges out of the bag go into the gun that they fit
        void LoadWith(ScriptMachine& m, EngineState& state, ScriptObject& bag, int32_t at)
        {
            const ScriptArray& slots = Field<ScriptArray>(m, bag, kSlots);
            ScriptObject* const cartridges = at >= 0 && at < slots.count ? As(m, m.Use(Slot(m, bag, at).Get<ScriptObject*>(u"m_Item")), u"SHGame.SHInventory_Ammo") : nullptr;
            if (!cartridges)
                return; // the original notes in its log if nothing is there
            const uint8_t kind = Field<uint8_t>(m, Part(m, *cartridges, u"m_AmmoDef"), u"m_GunType");
            for (int32_t i = 0; i < slots.count; i++) // 82AF57F8
            {
                ScriptObject* const gun = WeaponIn(m, m.Use(Slot(m, bag, i).Get<ScriptObject*>(u"m_Item")));
                if (!gun || !Shoots(m, *gun))
                    continue;
                const Members fire = Inside(m, SpecOf(m, *gun), u"m_30Fire");
                if (fire.Get<uint8_t>(u"m_GunType") != kind)
                    continue;
                int32_t& loaded = Field<int32_t>(m, *gun, u"m_Ammo");
                if (const int32_t taken = TakeCartridges(m, state, bag, kind, fire.Inside(u"m_XAmmo").Get<int32_t>(u"m_ClipAmmo") - loaded); taken > 0)
                    loaded += taken;
                return;
            }
        }

        void UseBag(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action) // an SHGame.PawnActionInventory
        {
            const ScriptArray& places = Field<ScriptArray>(m, action, u"m_Indices");
            const ScriptName what = Field<ScriptName>(m, action, u"m_ID");
            const auto is = [&](const char16_t* name) { return what == m.NameFrom(name); };
            const auto place = [&](int32_t i) {
                if (places.count == 0)
                    throw ScriptError("something is done with nothing out of the bag");
                return reinterpret_cast<const int32_t*>(places.data)[i];
            };
            ScriptObject& bag = Part(m, hands, u"m_InvManager");
            int32_t result = -1;
            if (is(u"Use"))
                result = places.count ? UseThing(m, state, hands, place(0)) : -1;
            else
            {
                result = place(places.count - 1);
                if (is(u"Reload"))
                    LoadWith(m, state, bag, place(0));
                else if (is(u"Switch_on") || is(u"Switch_off"))
                {
                    ScriptObject* const thing = result >= 0 && result < Field<ScriptArray>(m, bag, kSlots).count ? As(m, m.Use(Slot(m, bag, result).Get<ScriptObject*>(u"m_Item")), u"SHGame.SHInventory_Gadget") : nullptr;
                    if (thing)
                        SwitchGadget(m, state, *thing, !Field<bool>(m, *thing, u"m_Enabled"));
                }
            }
            Finish(m, &action, result != -1);
            Field<int32_t>(m, action, u"m_ResultIndex") = result;
        }

        // 82AF3C98: the last one in the bag
        void UseMedikit(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action)
        {
            ScriptObject& bag = Part(m, hands, u"m_InvManager");
            ScriptObject* kit = nullptr;
            for (int32_t i = Field<ScriptArray>(m, bag, kSlots).count; !kit && i-- > 0;)
                kit = As(m, m.Use(Slot(m, bag, i).Get<ScriptObject*>(u"m_Item")), u"SHGame.SHInventory_Medikit");
            if (!kit)
                return Finish(m, &action, false);
            UseUp(m, state, *kit);
            TellLevel(m, state, hands, 2, *kit);
            TakeOneOut(m, state, hands, PlaceInBag(m, bag, IdOf(m, *kit)), *kit);
            Finish(m, &action);
        }

        // 82AF49C8: the person has another mesh. What they carry hangs on that one
        void HangAgain(ScriptMachine& m, EngineState& state, ScriptObject& hands)
        {
            ScriptObject &bag = Part(m, hands, u"m_InvManager"), &person = Owner(m, hands);
            for (int32_t i = Field<ScriptArray>(m, bag, kSlots).count; i-- > 0;)
            {
                ScriptObject& item = Needed(m.Use(Slot(m, bag, i).Get<ScriptObject*>(u"m_Item")));
                ScriptObject* const mesh = Field<ScriptObject*>(m, item, u"m_Mesh");
                if (const int32_t at = Field<int32_t>(m, item, u"m_AttachPointIndex"); at != -1)
                {
                    const Members hand = Hand(m, hands, at);
                    Loosen(m, state, person, mesh);
                    Fasten(m, state, person, mesh, hand.Get<ScriptName>(u"m_Socket"), true);
                    ScriptObject *const weapon = m.Use(hand.Get<ScriptObject*>(u"m_Weapon")), *const blow = m.Use(hand.Get<ScriptObject*>(u"m_AttackM"));
                    if (weapon && blow)
                        Strikes(m, state, *blow, weapon);
                }
                else if (Field<bool>(m, item, u"m_InHolster"))
                {
                    Loosen(m, state, person, mesh);
                    Fasten(m, state, person, mesh, Inside(m, Part(m, item, u"m_Definition"), u"m_Data").Get<ScriptName>(u"m_LinkSocket"), false);
                }
            }
        }

        // 82AF1678. `count`: how many of this kind go on now, with this one
        void BeginWithHands(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action, int32_t count)
        {
            const auto is = [&](const char16_t* cls) { return Is(m, action, cls); };
            ScriptObject &bag = Part(m, hands, u"m_InvManager"), &person = Owner(m, hands);
            const bool strikes = is(kAttack) && count == 1;
            if (is(u"SHGame.PawnActionGunOutOfAmmo"))
            {
                if (ScriptObject* const gun = m.Use(Hand(m, hands, 0).Get<ScriptObject*>(u"m_Weapon")); gun && Shoots(m, *gun))
                    PlayFor(m, state, person, Inside(m, SpecOf(m, *gun), u"m_30Fire").Inside(u"m_XEffects").Get<ScriptObject*>(u"m_EmptySound"), Field<Vector>(m, person, u"Location"), true, false);
                Finish(m, &action);
            }
            else if (is(u"SHGame.PawnActionDamage")) // what wards it off wears off
            {
                const Members harm = Inside(m, action, u"m_PawnDamageInfo");
                ScriptObject* const weapon = m.Use(Hand(m, hands, 0).Get<ScriptObject*>(u"m_Weapon"));
                if (Broken left; harm.Get<bool>(u"m_Blocked") && weapon && WearWeapon(m, state, *weapon, { float(harm.Get<int32_t>(u"m_WearOut")), {}, {} }, left)) // 82AF3620
                    ChangeWeapon(m, state, hands, 0, left.weapon ? 1 : 2, left.weapon, left.model);
                return;
            }
            else if (is(u"SHGame.PawnActionEquipInstant"))
            {
                const int32_t at = PlaceInBag(m, bag, Field<std::u16string>(m, action, u"m_ItemName"));
                if (at != -1)
                    TakeInHand(m, state, hands, Field<int32_t>(m, action, u"m_AttachIndex"), at);
                return Finish(m, &action, at != -1);
            }
            else if (is(u"SHGame.PawnActionUnequipInstant"))
                return PutAway(m, state, hands, Field<int32_t>(m, action, u"m_AttachIndex"), false);
            else if (is(kOpen))
            {
                ScriptObject* const screen = BagScreen(m, state);
                if (!screen)
                    throw ScriptError("a game without a screen for the bag");
                if (!OpenBag(m, state, *screen))
                    return Finish(m, &action, false);
                Field<ScriptDelegate>(m, *screen, u"__NotifyClosed__Delegate") = { &hands, m.NameFrom(u"OnInventoryUIClosed") };
                return;
            }
            else if (is(u"SHGame.PawnActionInventory"))
                return UseBag(m, state, hands, action);
            else if (is(u"SHGame.PawnActionSwapItem"))
            {
                Field<ScriptObject*>(m, bag, u"m_Hidden") = nullptr;
                if (!Field<bool>(m, action, u"m_Instant"))
                    return; // notes in the animation say when
                const int32_t hand = Field<int32_t>(m, action, u"m_AttachIndex");
                if (const int32_t at = PlaceInBag(m, bag, Field<std::u16string>(m, action, u"m_ItemID")); at != -1)
                    PutAway(m, state, hands, hand, Field<bool>(m, action, u"m_Hide")), TakeInHand(m, state, hands, hand, at);
                return Finish(m, &action);
            }
            else if (is(u"SHGame.PawnActionLooseItem"))
                return Finish(m, &action, PutDown(m, state, hands, Field<std::u16string>(m, action, u"m_ItemID")));
            else if (is(u"SHGame.PawnActionUseMedikit"))
                return UseMedikit(m, state, hands, action);
            else if (is(u"SHGame.PawnActionSwapModelNotify"))
                return HangAgain(m, state, hands), Finish(m, &action);
            FollowHands(m, state, hands, strikes || is(u"SHGame.PawnActionDrop") || is(u"SHGame.PawnActionStartStun"), strikes, true);
        }

        // 82AF1DE0. `count`: how many of this kind went on until now
        void EndWithHands(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action, int32_t count)
        {
            const auto is = [&](const char16_t* cls) { return Is(m, action, cls); };
            const ScriptArray& points = Field<ScriptArray>(m, hands, kHands);
            if (is(kAttack))
            {
                for (int32_t i = 0; i < points.count; i++)
                    if (ScriptObject* const blow = m.Use(Hand(m, hands, i).Get<ScriptObject*>(u"m_AttackM")); blow && Field<ScriptObject*>(m, *blow, u"m_AttackAction") == &action)
                        EndBlow(m, *blow);
                if (count == 1)
                    return FollowHands(m, state, hands, true, true, false);
            }
            else if (is(u"SHGame.PawnActionWeaponChanged")) // the person has the new grip, and gets the thing itself in place of its model
            {
                const int32_t i = Field<int32_t>(m, action, u"m_AttachIndex");
                const Members hand = Hand(m, hands, i);
                ScriptObject* const old = m.Use(hand.Get<ScriptObject*>(u"m_Weapon"));
                if (!old || !Field<bool>(m, action, u"m_ChangeGrasp"))
                    return;
                ScriptObject* const model = Field<ScriptObject*>(m, action, u"m_WeaponModel");
                Loosen(m, state, Owner(m, hands), model ? model : Field<ScriptObject*>(m, *old, u"m_Mesh"));
                ScriptObject& bag = Part(m, hands, u"m_InvManager");
                return TakeInHand(m, state, hands, i, Quietly(m, bag, [&] { return ReplaceInBag(m, bag, *old, Part(m, action, u"m_Weapon")); }));
            }
            else if (is(u"SHGame.PawnActionInventory")) // the bag closes too
            {
                const ScriptArray& kinds = Field<ScriptArray>(m, hands, u"m_Actions");
                for (int32_t i = 0; i < kinds.count; i++)
                {
                    const Members kind = InList(m, hands, u"m_Actions", kinds, i);
                    if (!TakesClass(m, kind, m.Program().Find(kOpen)))
                        continue;
                    if (const ScriptArray& open = kind.Get<ScriptArray>(u"m_Active"); open.count > 0)
                        Finish(m, m.Use(At(open, 0)), Field<int32_t>(m, action, u"m_Status") != int32_t(ActionStatus::Failed));
                    break;
                }
            }
            FollowHands(m, state, hands, is(u"SHGame.PawnActionDrop") || is(u"SHGame.PawnActionStartStun"), false, false);
        }
    }

    // Function 292, 82AF1490
    void BagWasClosed(ScriptMachine& m, ScriptObject& hands, ScriptObject* what)
    {
        if (!what || !Is(m, *what, u"SHGame.SHInventoryUI"))
            return;
        const ScriptArray& kinds = Field<ScriptArray>(m, hands, u"m_Actions");
        for (int32_t i = 0; i < kinds.count; i++)
        {
            const Members kind = InList(m, hands, u"m_Actions", kinds, i);
            if (!TakesClass(m, kind, m.Program().Find(kOpen)))
                continue;
            const ScriptArray& open = kind.Get<ScriptArray>(u"m_Active");
            if (ScriptObject* const first = open.count > 0 ? m.Use(At(open, 0)) : nullptr)
                if (const auto now = ActionStatus(Field<int32_t>(m, *first, u"m_Status")); now != ActionStatus::Done && now != ActionStatus::Failed)
                    Finish(m, first, false);
            return;
        }
    }

    void DoWithHands(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject* action)
    {
        if (!action || IsOver(m, *action))
            return;
        const ScriptArray& kinds = Field<ScriptArray>(m, hands, u"m_Actions");
        for (int32_t i = 0; i < kinds.count; i++)
        {
            const Members kind = InList(m, hands, u"m_Actions", kinds, i);
            if (!TakesClass(m, kind, action->type->id))
                continue;
            int32_t& status = Field<int32_t>(m, *action, u"m_Status");
            if (kind.Get<bool>(u"m_FullControl"))
                status = int32_t(ActionStatus::Busy);
            const bool now = status == int32_t(ActionStatus::Busy);
            AddTo(kind, now ? u"m_Active" : u"m_Buffered", action);
            if (now)
                BeginWithHands(m, state, hands, *action, kind.Get<ScriptArray>(u"m_Active").count);
            return;
        }
    }

    std::vector<BagThing> ThingsInBag(ScriptMachine& m, EngineState&, ScriptObject& bag)
    {
        ScriptArray& slots = Field<ScriptArray>(m, bag, kSlots);
        const auto item = [&](int32_t i) -> ScriptObject& { return Needed(m.Use(Slot(m, bag, i).Get<ScriptObject*>(u"m_Item"))); };
        if (!Field<bool>(m, bag, u"m_Sorted"))
        {
            Field<bool>(m, bag, u"m_Sorted") = true;
            struct Kind
            {
                const char16_t* name;
                int32_t rank;
            };
            for (int32_t i = 0; i < slots.count; i++)
            {
                int32_t& rank = Slot(m, bag, i).Get<int32_t>(u"m_SortVal") = 0;
                for (const Kind& kind : { Kind{ u"SHGame.SHInventory_Ammo", 3 }, Kind{ u"SHGame.SHInventory_Gadget", 2 }, Kind{ u"SHGame.SHInventory_Medikit", 1 }, Kind{ u"SHGame.SHInventory_Puzzle", 4 } })
                    if (Is(m, item(i), kind.name))
                        rank = kind.rank;
            }
            struct Row
            {
                ScriptObject* item;
                int32_t amount, rank;
            };
            std::vector<Row> rows;
            for (int32_t i = 0; i < slots.count; i++)
                rows.push_back({ Slot(m, bag, i).Get<ScriptObject*>(u"m_Item"), Slot(m, bag, i).Get<int32_t>(u"m_Amount"), Slot(m, bag, i).Get<int32_t>(u"m_SortVal") });
            std::ranges::stable_sort(rows, {}, &Row::rank);
            for (int32_t i = 0; i < slots.count; i++)
                Slot(m, bag, i).Get<ScriptObject*>(u"m_Item") = rows[i].item, Slot(m, bag, i).Get<int32_t>(u"m_Amount") = rows[i].amount, Slot(m, bag, i).Get<int32_t>(u"m_SortVal") = rows[i].rank;
        }

        ScriptObject& person = Owner(m, Part(m, bag, u"m_Controller"));
        constexpr uint8_t kUseItem = 17; // of an SHInteraction
        ScriptObject* const use = m.Use(UseOf(m, person));
        const bool asked = use && Field<uint8_t>(m, *use, u"m_ID") == kUseItem;
        const auto action = [&](ScriptObject& thing) -> const char16_t* { // 82AF5CF0
            const int32_t hand = Field<int32_t>(m, thing, u"m_AttachPointIndex");
            if (Is(m, thing, u"SHGame.SHInventory_Puzzle"))
                return asked ? u"Use" : nullptr;
            if (Is(m, thing, u"SHGame.SHInventory_Gadget")) // function 296 says of every one that it can be held
                return asked ? u"Use" : hand != -1 ? u"Unequip" : u"Equip";
            if (asked)
                return nullptr;
            if (Is(m, thing, u"SHGame.SHInventory_Medikit"))
                return Field<int32_t>(m, person, u"Health") < Field<int32_t>(m, person, u"HealthMax") ? u"Use" : nullptr;
            if (Is(m, thing, u"SHGame.SHInventory_Ammo"))
            {
                const uint8_t kind = Field<uint8_t>(m, Part(m, thing, u"m_AmmoDef"), u"m_GunType");
                for (int32_t i = 0; i < slots.count; i++) // 82AF57F8
                    if (ScriptObject* const gun = WeaponIn(m, &item(i)); gun && Shoots(m, *gun) && Inside(m, SpecOf(m, *gun), u"m_30Fire").Get<uint8_t>(u"m_GunType") == kind)
                        return u"Reload";
                return nullptr;
            }
            return WeaponIn(m, &thing) && hand == -1 ? u"Equip" : nullptr;
        };
        std::vector<BagThing> things;
        for (int32_t i = 0; i < slots.count; i++)
        {
            ScriptObject& thing = item(i);
            ScriptObject* const weapon = WeaponIn(m, &thing);
            if (weapon && !Shoots(m, *weapon))
                continue;
            const char16_t* const does = action(thing);
            things.push_back({ i, &Part(m, thing, u"m_Definition"), does ? m.NameFrom(does) : ScriptName{},
                               weapon ? Field<int32_t>(m, *weapon, u"m_Ammo") : Slot(m, bag, i).Get<int32_t>(u"m_Amount"),
                               weapon ? Inside(m, SpecOf(m, *weapon), u"m_30Fire").Inside(u"m_XAmmo").Get<int32_t>(u"m_ClipAmmo") : -1 });
        }
        return things;
    }

    void GoOnWithHands(ScriptMachine& m, EngineState& state, ScriptObject& hands)
    {
        const ScriptArray& kinds = Field<ScriptArray>(m, hands, u"m_Actions");
        for (int32_t i = 0; i < kinds.count; i++)
        {
            const Members kind = InList(m, hands, u"m_Actions", kinds, i);
            ScriptArray &now = kind.Get<ScriptArray>(u"m_Active"), &later = kind.Get<ScriptArray>(u"m_Buffered");
            for (int32_t k = now.count; k-- > 0;)
            {
                ScriptObject* const action = m.Use(At(now, k));
                if (action && !IsOver(m, *action))
                    continue;
                if (action)
                    EndWithHands(m, state, hands, *action, now.count);
                RemoveFromArray(kind.ElementOf(u"m_Active"), now, k, 1);
            }
            for (int32_t k = later.count; k-- > 0;)
            {
                ScriptObject* const action = m.Use(At(later, k));
                const auto status = action ? ActionStatus(Field<int32_t>(m, *action, u"m_Status")) : ActionStatus::Done;
                if (status == ActionStatus::New || status == ActionStatus::Taken)
                    continue;
                if (status == ActionStatus::Busy)
                    AddTo(kind, u"m_Active", action), BeginWithHands(m, state, hands, *action, now.count);
                RemoveFromArray(kind.ElementOf(u"m_Buffered"), later, k, 1);
            }
        }
    }
}
