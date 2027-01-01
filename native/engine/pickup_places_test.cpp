// Places in a level where things appear, with things made here (no game data): when, as what, how many, and what a script can do about it.
// The comparison with the original is native/parity/script_test.cpp.

#include "things_people.h"

#include "level_steps.h"
#include "pickup_places.h"
#include "sequences.h"
#include "small_steps.h"
#include "things_loaded.h"

namespace
{
    enum : uint8_t { kFirst, kWaits, kShows, kLies, kRemoved, kGone };
    enum : uint8_t { kModel, kThing, kFalling };

    struct Places : Things
    {
        using Things::Things;

        struct Level
        {
            Holder h;
            Around_ around = {};
            ScriptObject *pickups = nullptr, *game = nullptr;
            Person& p() const { return h.p(); }
        };
        auto level() -> Level
        {
            Level l{ holder() };
            Person& p = world_of(l.h);
            l.around = surroundings(p), fresh_cache(p);
            l.pickups = p.state.pickups = &make(u"SHGame.Places"), l.game = in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo");
            in(*l.pickups, u"m_SupplyTable") = &make(u"SHGame.Supplies");
            ScriptObject &all = *(p.state.surfaces = &make(u"SHGame.SHSemanticMaterial2Manager")), &about = make(u"SHGame.SHSemanticMaterial2Def_Standard");
            byte(about, u"m_ID") = 9, put(*(in(all, u"m_DefMaterialStandard") = &make(u"SHGame.SHSemanticMaterial2_Standard")), u"m_Definitions", &about);
            return l;
        }
        auto place(Level& l, const char16_t* cls, uint8_t as, ScriptObject* definition) -> ScriptObject&
        {
            ScriptObject& one = thing(l.p(), cls, { 200, 30, 60 }, 5, 5);
            Field<Rotator>(machine, one, u"Rotation") = { 0, 900, 0 };
            yes(one, u"m_Valid") = yes(one, u"m_Enabled") = true, byte(one, u"m_SpawnEvent") = 1, byte(one, u"m_SpawnType") = as, count(one, u"m_SpawnedLimit") = 2;
            in(one, u"m_ItemDef") = definition, Inside(machine, one, u"m_RenderStuff").Get<bool>(u"m_CastShadows") = true;
            return one;
        }
        auto puzzle(Level& l, uint8_t as) -> ScriptObject& { return place(l, u"SHGame.SHPickupFactory_Puzzle", as, complete(u"key", shape_with({})).first); }
        void appear(Level& l, ScriptObject& at_place, uint8_t event = 1, bool forced = false) { AppearIn(machine, l.p().state, at_place, event, forced); }
        auto is(ScriptObject* o, const char16_t* cls) { return o && program.IsA(o->type->id, program.Find(cls)); }
        auto item_at(ScriptObject& at_place) -> ScriptObject* { return in(at_place, u"m_Pickup") ? in(*in(at_place, u"m_Pickup"), u"m_Item") : nullptr; }

        // ---- When ----

        void Conditions()
        {
            Level l = level();
            const auto appears = [&](const auto& change, uint8_t event = 1, bool forced = false) {
                ScriptObject& one = puzzle(l, kThing);
                change(one), appear(l, one, event, forced);
                return in(one, u"m_Pickup") != nullptr;
            };
            const auto nothing = [](ScriptObject&) {};
            Expect(appears(nothing) && !appears(nothing, 0) && !appears(nothing, 2), "a place waits for its event");
            Expect(!appears([&](ScriptObject& o) { yes(o, u"m_Valid") = false; }) && !appears([&](ScriptObject& o) { yes(o, u"m_Enabled") = false; }) && !appears([&](ScriptObject& o) { byte(o, u"m_State") = kGone; }) &&
                       appears([&](ScriptObject& o) { byte(o, u"m_State") = kRemoved; }) && !appears([&](ScriptObject& o) { byte(o, u"m_SpawnType") = 3; }),
                   "and may be switched off, or used up");

            // How hard the game is
            byte(*l.game, u"SHGameDifficulty") = 1, byte(*l.game, u"SHAdventureDifficulty") = 2;
            const auto on = [&](uint8_t by, const char16_t* which) {
                return [&, by, which](ScriptObject& o) {
                    const Members when = Inside(machine, o, u"m_SpawnDifficulty");
                    when.Get<uint8_t>(u"m_BasedOn") = by, when.Get<bool>(which) = true, byte(o, u"m_SpawnEvent") = 0;
                };
            };
            Expect(appears(on(0, u"m_On2Normal"), 0) && !appears(on(0, u"m_On1Easy"), 0) && !appears(on(0, u"m_On3Hard"), 0) && appears(on(1, u"m_On3Hard"), 0) && !appears(on(1, u"m_On2Normal"), 0), "some are only there when the game is so hard");
            byte(*l.game, u"SHGameDifficulty") = 0;
            Expect(appears(on(0, u"m_On1Easy"), 0) && !appears(on(0, u"m_On2Normal"), 0) && appears(on(0, u"m_On2Normal"), 0, true), "or easy, unless they have to be");
            Expect(appears([&](ScriptObject& o) { Inside(machine, o, u"m_SpawnDifficulty").Get<bool>(u"m_On1Easy") = false; }), "scripts do not ask");

            // Weapons to be won
            const auto winnable = [&](const char16_t* id, bool won) {
                const Members one = more(*l.pickups, u"m_UnlockableRecords");
                one.Get<std::u16string>(u"m_ID") = id, one.Get<bool>(u"m_Unlocked") = won;
            };
            winnable(u"nail gun", false);
            const bool other = appears(nothing);
            winnable(u"KEY", false), winnable(u"key", true);
            Expect(other && !appears(nothing), "some have to be won first");
            at(*l.pickups, u"m_UnlockableRecords", 1).Get<bool>(u"m_Unlocked") = true;
            Expect(appears(nothing), "and then are there");
            l.p().state.pickups = nullptr;
            Expect(appears(nothing), "all are, without a list");
        }

        void Later()
        {
            Level l = level();
            ScriptObject &one = puzzle(l, kFalling), &two = puzzle(l, kFalling);
            real(*l.p().info, u"TimeSeconds") = 7, real(*l.pickups, u"m_TimeToSpawnAttempt") = 3;
            appear(l, one), real(*l.p().info, u"TimeSeconds") = 8, appear(l, two);
            const auto later = [&](int32_t i) { return at(*l.pickups, u"m_SpawnRecords", i); };
            const auto time = [&](int32_t i) { return later(i).Get<float>(u"m_Time"); };
            Expect(!in(one, u"m_Pickup") && list(*l.pickups, u"m_SpawnRecords").count == 2 && later(0).Get<ScriptObject*>(u"m_Factory") == &one && later(1).Get<ScriptObject*>(u"m_Factory") == &two && time(0) == 7 && time(1) == 8 &&
                       real(*l.pickups, u"m_TimeToSpawnAttempt") == 0,
                   "what falls waits for the ground");
            real(*l.p().info, u"TimeSeconds") = 9, real(*l.pickups, u"m_TimeToSpawnAttempt") = 3, appear(l, one);
            Expect(list(*l.pickups, u"m_SpawnRecords").count == 2 && time(0) == 9 && time(1) == 8 && real(*l.pickups, u"m_TimeToSpawnAttempt") == 3, "once");
            l.p().state.pickups = nullptr, appear(l, one);
            Expect(!in(one, u"m_Pickup"), "nobody waits without a list");
            appear(l, one, 1, true);
            ScriptObject* const pickup = in(one, u"m_Pickup");
            Expect(pickup && yes(*pickup, u"m_Dynamic") && !yes(*pickup, u"m_SpawnSplash") && byte(*pickup, u"m_State") == 0 && list(*pickup, u"Timers").count == 1 && timer(*pickup, 0).Get<ScriptName>(u"FuncName") == name(u"CheckForRigidBodySleepState") &&
                       timer(*pickup, 0).Get<float>(u"Rate") == 1 && timer(*pickup, 0).Get<bool>(u"bLoop") && byte(one, u"m_State") == kLies && !yes(*in(*pickup, u"CollisionComponent"), u"bNotifyRigidBodyCollision"),
                   "or it falls at once");
            Expect(falls.size() == 1 && falls[0].fast_for == -1 && real(*in(*in(*pickup, u"m_Item"), u"m_Mesh"), u"CachedMaxDrawDistance") == 900, "with nothing that pushes it");
        }

        // ---- What ----

        void Lying()
        {
            Level l = level();
            ScriptObject& one = puzzle(l, kThing);
            appear(l, one);
            ScriptObject* const pickup = in(one, u"m_Pickup");
            Expect(is(pickup, u"SHGame.SHPickup") && vector(*pickup, u"Location") == Vector{ 200, 30, 60 } && Field<Rotator>(machine, *pickup, u"Rotation").yaw == 900 && in(*pickup, u"m_Creater") == &one && byte(one, u"m_State") == kLies, "a thing lies there");
            if (!pickup)
                return;
            ScriptObject &item = *in(*pickup, u"m_Item"), &mesh = *in(item, u"m_Mesh");
            Expect(is(&item, u"SHGame.SHInventory_Puzzle") && in(item, u"m_Creater") == &one && in(item, u"m_Definition") == in(one, u"m_ItemDef") && count(item, u"m_Flags") == 1 && list(one, u"m_Spawned").count == 0, "of its kind");
            Expect(!yes(*pickup, u"m_Dynamic") && list(*pickup, u"Timers").count == 0 && real(mesh, u"CachedMaxDrawDistance") == 900 && yes(mesh, u"CastShadow"), "asleep, and seen as the place wants");
            Inside(machine, one, u"m_RenderStuff").Get<float>(u"m_DrawDist") = 300, Inside(machine, one, u"m_RenderStuff").Get<bool>(u"m_CastShadows") = false;
            appear(l, one);
            ScriptObject* const next = in(one, u"m_Pickup");
            Expect(next && next != pickup && yes(*pickup, u"bDeleteMe") && real(*in(*in(*next, u"m_Item"), u"m_Mesh"), u"CachedMaxDrawDistance") == 300 && !yes(*in(*in(*next, u"m_Item"), u"m_Mesh"), u"CastShadow"), "another one replaces it");
            Inside(machine, *in(one, u"m_ItemDef"), u"m_Data").Get<std::u16string>(u"m_ID").clear(), appear(l, one);
            Expect(!in(one, u"m_Pickup") && byte(one, u"m_State") == kGone && yes(*next, u"bDeleteMe"), "a thing that nobody knows is not there");
        }

        void Kinds()
        {
            Level l = level();
            const auto [definition, spec] = complete(u"thing", shape_with({}));
            const auto made = [&](ScriptObject& one) { return byte(one, u"m_State") = kFirst, appear(l, one), item_at(one); };

            ScriptObject& gun = place(l, u"SHGame.SHPickupFactory_Weapon", kThing, definition);
            in(gun, u"m_XWeaponSpec") = spec;
            Expect(fails([&] { made(gun); }, "without something"), "a weapon is of a class"), in(gun, u"m_ZWeaponClass") = kind(u"SHGame.SHInventory_Weapon");
            ScriptObject* const weapon = made(gun);
            Expect(is(weapon, u"SHGame.SHInventory_Weapon") && in(*weapon, u"m_WeaponSpec") == spec && real(*weapon, u"m_Durability") == 60 && in(*weapon, u"m_Creater") == &gun, "weapons");
            in(gun, u"m_XWeaponSpec") = nullptr;
            Expect(!made(gun), "that are known");

            ScriptObject &shells = place(l, u"SHGame.SHPickupFactory_Ammo", kThing, definition), &of = *(in(shells, u"m_XAmmoDef") = &make(u"SHGame.AmmoDefinition"));
            const bool empty = !made(shells);
            count(of, u"m_ShellsNum") = 6;
            ScriptObject* const box = made(shells);
            Expect(empty && is(box, u"SHGame.SHInventory_Ammo") && in(*box, u"m_AmmoDef") == &of && count(*box, u"m_Amount") == 6 && in(*box, u"m_Creater") == &shells, "cartridges");

            ScriptObject& gadget = place(l, u"SHGame.SHPickupFactory_Gadget", kThing, definition);
            const bool none = !made(gadget);
            in(gadget, u"m_ZGadgetClass") = kind(u"SHGame.SHInventory_Gadget");
            Expect(none && is(made(gadget), u"SHGame.SHInventory_Gadget"), "gadgets");
            yes(gadget, u"m_ZSpawnEnabled") = true;
            Expect(yes(*made(gadget), u"m_Enabled"), "some are on"), yes(gadget, u"m_ZSpawnEnabled") = false, in(gadget, u"m_ZGadgetClass") = kind(u"SHGame.SHInventory_GadgetLighter");
            Expect(fails([&] { made(gadget); }, "without something that it needs"), "a lighter needs its parts");

            ScriptObject& first_aid = place(l, u"SHGame.SHPickupFactory_Medikit", kThing, definition);
            const bool no_kit = !made(first_aid);
            ScriptObject& kit = *(in(first_aid, u"m_XMedikitDef") = &make(u"SHGame.MedikitDefinition"));
            const auto heals = [&](int32_t health, int32_t less, bool effect, float lasts) {
                count(kit, u"m_ModHealth") = health, count(kit, u"m_ModDamage") = less, in(kit, u"m_Effect") = effect ? &kit : nullptr, real(kit, u"m_Duration") = lasts;
                ScriptObject* const one = made(first_aid);
                return is(one, u"SHGame.SHInventory_Medikit") && in(*one, u"m_MedikitDef") == &kit;
            };
            Expect(no_kit && !heals(0, 0, false, 0) && heals(1, 0, false, 0) && heals(0, 1, false, 0) && heals(0, 100, false, 0) && !heals(0, 101, false, 0) && heals(1, 101, false, 0) && !heals(1, 0, true, 0) && heals(1, 0, true, 0.5f), "medicine that does something");

            ScriptObject& paper = place(l, u"SHGame.SHPickupFactory_Map", kThing, definition);
            const Members maps = Inside(machine, paper, u"m_MapDef");
            const auto add = [&](ScriptObject* o) {
                ScriptArray& all = maps.Get<ScriptArray>(u"m_Maps");
                InsertInArray(maps.ElementOf(u"m_Maps"), all, all.count, 1), reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = o;
            };
            add(nullptr);
            const bool blank = !made(paper);
            add(&kit), add(nullptr), add(&of), maps.Get<bool>(u"m_OpenDiary") = true;
            ScriptObject* const map = made(paper);
            Expect(blank && is(map, u"SHGame.SHInventory_Map"), "maps");
            if (map)
            {
                const Members has = Inside(machine, *map, u"m_MapDef");
                const ScriptArray& all = has.Get<ScriptArray>(u"m_Maps");
                Expect(all.count == 2 && reinterpret_cast<ScriptObject**>(all.data)[0] == &kit && reinterpret_cast<ScriptObject**>(all.data)[1] == &of && has.Get<bool>(u"m_OpenDiary") && !has.Get<bool>(u"m_NotifyPlayer"), "of all that is on them");
            }

            ScriptObject& page = place(l, u"SHGame.SHPickupFactory_Mystery", kThing, definition);
            Inside(machine, page, u"m_MysteryDef").Get<int32_t>(u"m_Number") = 5;
            const bool no_page = !made(page);
            Inside(machine, page, u"m_MysteryDef").Get<ScriptObject*>(u"m_GfxMovie") = &kit;
            ScriptObject* const read = made(page);
            Expect(no_page && is(read, u"SHGame.SHInventory_Mystery") && Inside(machine, *read, u"m_MysteryDef").Get<int32_t>(u"m_Number") == 5 && Inside(machine, *read, u"m_MysteryDef").Get<ScriptObject*>(u"m_GfxMovie") == &kit, "and pages");
            Expect(fails([&] { made(place(l, u"SHGame.SHPickupFactory", kThing, definition)); }, "of no kind"), "but not just anything");
        }

        void Again() // a place that makes more of them
        {
            Level l = level();
            ScriptObject& one = puzzle(l, kThing);
            real(one, u"m_SpawnTime") = -1;
            const auto next = [&]() -> ScriptObject& { return in(one, u"m_Pickup") = nullptr, byte(one, u"m_State") = kFirst, appear(l, one), *in(one, u"m_Pickup"); }; // somebody else has the one before
            const auto items = [&](int32_t i) -> ScriptArray& { return at(one, u"m_Spawned", i).Get<ScriptArray>(u"m_Items"); };
            const auto item = [&](int32_t i) { return reinterpret_cast<ScriptObject**>(items(i).data)[0]; };
            ScriptObject &a = next(), &b = next();
            Expect(count(*in(a, u"m_Item"), u"m_Flags") == 17 && list(one, u"m_Spawned").count == 2 && items(0).count == 1 && item(0) == in(a, u"m_Item") && item(1) == in(b, u"m_Item") && !yes(a, u"bDeleteMe"), "it remembers them");
            ScriptObject& c = next();
            Expect(yes(a, u"bDeleteMe") && !yes(b, u"bDeleteMe") && list(one, u"m_Spawned").count == 2 && item(0) == in(b, u"m_Item") && item(1) == in(c, u"m_Item"), "and takes the oldest away when there are too many");
            in(*in(b, u"m_Item"), u"m_Owner") = l.p().person;
            ScriptObject& d = next();
            Expect(!yes(b, u"bDeleteMe") && yes(c, u"bDeleteMe") && list(one, u"m_Spawned").count == 2 && item(0) == in(b, u"m_Item") && item(1) == in(d, u"m_Item"), "not what somebody carries");
            in(*in(d, u"m_Item"), u"m_Owner") = l.p().person;
            ScriptObject& e = next();
            Expect(list(one, u"m_Spawned").count == 3, "even if there are more then");
            in(*in(b, u"m_Item"), u"m_Owner") = nullptr, reinterpret_cast<ScriptObject**>(items(1).data)[0] = nullptr;
            next();
            Expect(list(one, u"m_Spawned").count == 2 && item(0) == in(e, u"m_Item") && !yes(e, u"bDeleteMe"), "and forgets what is gone");
            RemoveActor(machine, l.p().state, e), next();
            Expect(list(one, u"m_Spawned").count == 2 && item(0) != in(e, u"m_Item"), "or about to go");
        }

        // ---- A model ----

        void Model()
        {
            Level l = level();
            ScriptObject &one = puzzle(l, kModel), &skin = *Inside(machine, *in(one, u"m_ItemDef"), u"m_ModelAssets").Get<ScriptObject*>(u"m_Mesh");
            byte(socket(skin, u"grip", u"root", u"SHGame.SHSkeletalMeshSocket_Interaction"), u"m_Type") = 1;
            appear(l, one);
            ScriptObject* const model = in(one, u"m_Model");
            Expect(model && in(*model, u"SkeletalMesh") == &skin && in(*model, u"PhysicsAsset") == Inside(machine, *in(one, u"m_ItemDef"), u"m_ModelAssets").Get<ScriptObject*>(u"m_PhyAsset") && in(*model, u"Outer") == &one && yes(*model, u"bAttached") &&
                       in(*model, u"Owner") == &one && byte(one, u"m_State") == kShows && !in(one, u"m_Pickup"),
                   "only a model is there");
            if (!model)
                return;
            ScriptObject& light = *in(one, u"m_DynLightEnv");
            const auto colour = [&](const char16_t* n) { return Field<std::array<float, 4>>(machine, light, n); };
            Expect(real(*model, u"CachedMaxDrawDistance") == 900 && yes(*model, u"CastShadow") && in(*model, u"LightEnvironment") == &light && in(light, u"Outer") == &one && yes(light, u"bAttached") && yes(light, u"bCastShadows") &&
                       colour(u"AmbientGlow") == std::array{ 0.01f, 0.01f, 0.01f, 1.0f },
                   "in a light of its own");
            Expect(list(one, u"m_Targeting").count == 1 && reinterpret_cast<ScriptName*>(list(one, u"m_Targeting").data)[0] == name(u"grip"), "with a place for a hand");
            const Members glows = at(*l.around.glows, u"m_Meshes", 0);
            const ScriptArray& own = glows.Get<ScriptArray>(u"m_Materials");
            const auto material = [&](int32_t i) { return reinterpret_cast<ScriptObject**>(own.data)[i]; };
            Expect(at(*l.around.glows, u"m_Actors", 0).Get<ScriptObject*>(u"m_Actor") == &one && glows.Get<ScriptObject*>(u"m_Mesh") == model && glows.Get<int32_t>(u"m_Mask") == 3 && glows.Get<int32_t>(u"m_RefCounter") == 1 && own.count == 2 &&
                       material(0) == slot_of(*model, u"Materials", 1) && material(1) == slot_of(*model, u"Materials", 0) && in(*material(0), u"Parent") == slot_of(skin, u"Materials", 1) && in(*material(1), u"Parent") == slot_of(skin, u"Materials", 0),
                   "that glows with materials of its own");

            Hide(machine, l.p().state, *model, true), byte(one, u"m_State") = kFirst, appear(l, one);
            Expect(in(one, u"m_Model") == model && !yes(*model, u"HiddenGame") && byte(one, u"m_State") == kShows, "it is shown again");
            in(one, u"m_ItemDef") = complete(u"other key", shape_with({})).first, appear(l, one);
            Expect(in(one, u"m_Model") != model && !yes(*model, u"bAttached") && in(one, u"m_DynLightEnv") == &light, "another thing has another");
            in(one, u"m_ItemDef") = nullptr, l.p().state.pickups = nullptr, appear(l, one);
            Expect(!in(one, u"m_Model"), "and nothing has none");
        }

        // ---- On and off ----

        void Switching()
        {
            Level l = level();
            Person& p = l.p();
            ScriptObject &one = puzzle(l, kModel), &two = puzzle(l, kThing);
            const auto off = [&](ScriptObject& o) { DisablePlace(machine, p.state, o); };
            const auto on = [&](ScriptObject& o) { EnablePlace(machine, p.state, o); };
            appear(l, one), appear(l, two);
            ScriptObject &pickup = *in(two, u"m_Pickup"), &model = *in(one, u"m_Model"), &glow = make(u"SHGame.SHInteractionEffect_EnvironmentHighlighting");
            at(*l.around.glows, u"m_Actors", 0).Get<ScriptObject*>(u"m_Effect") = &glow, yes(glow, u"m_Active") = true;
            off(one), off(two);
            Expect(yes(model, u"HiddenGame") && !yes(one, u"m_Enabled") && !yes(glow, u"m_Active") && yes(pickup, u"bDeleteMe") && !in(two, u"m_Pickup") && !yes(two, u"m_Enabled"), "nothing is there when it is off");
            on(one), on(two);
            Expect(!yes(model, u"HiddenGame") && yes(one, u"m_Enabled") && in(two, u"m_Pickup") && in(two, u"m_Pickup") != &pickup && yes(two, u"m_Enabled"), "and there again when it is on");

            // The time until it comes again
            byte(two, u"m_State") = kWaits, SetTimer(machine, two, 5, false, name(u"ReSpawnItem")), SetTimer(machine, two, 5, false, name(u"Tick"));
            const auto stands = [&](int32_t i) { return timer(two, i).Get<bool>(u"bPaused"); };
            off(two);
            const bool stopped = stands(0) && !stands(1) && !yes(two, u"m_Enabled");
            on(two);
            Expect(stopped && !stands(0) && yes(two, u"m_Enabled") && byte(two, u"m_State") == kWaits, "its time stands still meanwhile");

            for (const uint8_t state : { kRemoved, kGone })
            {
                ScriptObject& used = puzzle(l, kThing);
                byte(used, u"m_State") = state, off(used);
                const bool switched = !yes(used, u"m_Enabled");
                on(used);
                Expect(switched == (state == kGone) && yes(used, u"m_Enabled") && !in(used, u"m_Pickup"), "what is used up does not come back");
            }
            ScriptObject& bad = puzzle(l, kThing);
            yes(bad, u"m_Valid") = false, off(bad);
            const bool stays = yes(bad, u"m_Enabled");
            yes(bad, u"m_Enabled") = false, on(bad);
            Expect(stays && !yes(bad, u"m_Enabled"), "a place that is not right is left alone");

            ScriptObject& taken = puzzle(l, kThing);
            appear(l, taken);
            RemoveActor(machine, p.state, *in(taken, u"m_Pickup")), off(taken);
            Expect(byte(taken, u"m_State") == kGone && !in(taken, u"m_Pickup") && !yes(taken, u"m_Enabled"), "nor one whose thing has gone");
            ScriptObject& page = place(l, u"SHGame.SHPickupFactory_Mystery", kThing, nullptr);
            Expect(fails([&] { on(page); }, "without the class of its film"), "a page needs something that shows it");
        }

        // ---- The steps of scripts ----

        auto runs(Level& l, ScriptObject& op, uint32_t function) -> bool // whether its output is on
        {
            at(op, u"OutputLinks", 0).Get<bool>(u"bHasImpulse") = false;
            return ActivateGameStep(machine, l.p().state, op, function) && at(op, u"OutputLinks", 0).Get<bool>(u"bHasImpulse");
        }
        void Steps()
        {
            Level l = level();
            ScriptObject &op = make(u"SHGame.Step_Thing"), &one = puzzle(l, kThing), &two = puzzle(l, kThing), &first = puzzle(l, kThing);
            more(op, u"OutputLinks");
            byte(first, u"m_SpawnEvent") = 0;
            for (ScriptObject* o : { &one, l.p().person, static_cast<ScriptObject*>(nullptr), &two, &first })
                put(op, u"Targets", o);
            Expect(runs(l, op, 0x82BFD5E8) && in(one, u"m_Pickup") && in(two, u"m_Pickup") && !in(first, u"m_Pickup"), "a script lays things out");

            // Only for somebody who needs them
            ScriptObject& table = *in(*l.pickups, u"m_SupplyTable");
            const Members enough = more(table, u"m_Records");
            enough.Get<std::u16string>(u"m_ID") = u"KEY", enough.Get<int32_t>(u"m_OnEasy") = 2, enough.Get<int32_t>(u"m_OnNormal") = 3, enough.Get<int32_t>(u"m_OnHard") = 4;
            Holder& h = l.h;
            in(*l.p().person, u"m_InventoryManager") = h.bag;
            const auto lays = [&](int32_t has, uint8_t difficulty) {
                byte(one, u"m_State") = kFirst, in(one, u"m_Pickup") = nullptr, byte(*l.game, u"SHGameDifficulty") = difficulty;
                ResizeArray(ElementOf(machine, *h.bag, u"m_Slots"), list(*h.bag, u"m_Slots"), 0);
                if (has)
                    stow(h, thing_called(u"key"), has);
                const bool goes_on = runs(l, op, 0x82BFD670);
                return goes_on && in(one, u"m_Pickup");
            };
            Expect(!lays(0, 0), "nobody needs nothing");
            in(op, u"m_Pawn") = l.p().person;
            Expect(lays(0, 0) && lays(1, 0) && !lays(2, 0) && lays(2, 1) && !lays(3, 1) && lays(3, 2) && !lays(4, 2), "somebody who has too few finds more");
            Expect(lays(400, 4), "there is no limit beyond that");
            enough.Get<std::u16string>(u"m_ID") = u"shells";
            Expect(lays(400, 0), "or for anything else");
            count(op, u"ActivateCount") = 2;
            Expect(!lays(0, 0), "but only once");
        }

        // Things in a bag that glow
        void Highlights()
        {
            Level l = level();
            Holder& h = l.h;
            ScriptObject &man = *l.p().person, &op = make(u"SHGame.Step_Highlight"), &player = make(u"SHGame.SHPlayerController");
            in(man, u"m_InventoryManager") = h.bag, in(player, u"Pawn") = &man, more(op, u"OutputLinks"), more(op, u"InputLinks"), more(op, u"InputLinks");
            const auto item = [&](const char16_t* id, int32_t hand, bool hangs, const char16_t* socket) -> ScriptObject& {
                ScriptObject &one = thing_called(id), &skin = shape_with({}), &mesh = make(u"Engine.SkeletalMeshComponent");
                in(mesh, u"Outer") = &one, in(mesh, u"SkeletalMesh") = &skin, in(one, u"m_Mesh") = &mesh, count(one, u"m_AttachPointIndex") = hand, yes(one, u"m_InHolster") = hangs;
                data(one).Get<ScriptName>(u"m_LinkSocket") = name(socket);
                return stow(h, one), one;
            };
            ScriptObject &axe = item(u"axe", 2, false, u"back"), &lamp = item(u"lamp", -1, true, u"belt"), &key = item(u"key", -1, false, u"belt");
            const auto step = [&](bool on) {
                at(op, u"OutputLinks", 0).Get<bool>(u"bHasImpulse") = false, at(op, u"InputLinks", 0).Get<bool>(u"bHasImpulse") = on, at(op, u"InputLinks", 1).Get<bool>(u"bHasImpulse") = !on;
                return ActivateSmallStep(machine, l.p().state, op, 0x82BFCE30) && at(op, u"OutputLinks", 0).Get<bool>(u"bHasImpulse");
            };
            const auto glowing = [&] {
                std::vector<ScriptObject*> meshes;
                for (int32_t i = 0; i < list(*l.around.glows, u"m_Meshes").count; i++)
                    if (at(*l.around.glows, u"m_Meshes", i).Get<int32_t>(u"m_RefCounter") > 0)
                        meshes.push_back(at(*l.around.glows, u"m_Meshes", i).Get<ScriptObject*>(u"m_Mesh"));
                return meshes;
            };
            const auto known = [&] { return list(*l.around.glows, u"m_Actors").count; };
            const auto wants = [&](const char16_t* n, const auto& what) {
                ScriptArray& all = list(op, n);
                InsertInArray(ElementOf(machine, op, n), all, all.count, 1), reinterpret_cast<std::remove_cvref_t<decltype(what)>*>(all.data)[all.count - 1] = what;
            };
            wants(u"m_Equipped", int32_t(2));
            Expect(step(true) && known() == 0, "things of nobody do not glow");
            in(op, u"m_Pawn") = &man;
            Expect(step(true) && known() == 0, "nor where nobody plays");
            in(*l.p().info, u"ControllerList") = &player;
            Expect(step(true) && known() == 1 && glowing() == std::vector{ in(axe, u"m_Mesh") }, "what is in a hand does");
            Expect(step(false) && known() == 0 && glowing().empty(), "until a script ends it");
            in(op, u"m_Pawn") = &player, wants(u"m_Holstered", name(u"belt")), wants(u"m_ItemID", std::u16string(u"KEY"));
            Expect(step(true) && glowing() == std::vector{ in(axe, u"m_Mesh"), in(lamp, u"m_Mesh") } && in(key, u"m_Mesh"), "or what hangs at a belt, but nothing that is not seen");
            step(false), ResizeArray(ElementOf(machine, op, u"m_Equipped"), list(op, u"m_Equipped"), 0), ResizeArray(ElementOf(machine, op, u"m_Holstered"), list(op, u"m_Holstered"), 0);
            Expect(step(true) && known() == 0, "nothing was meant");
            count(key, u"m_AttachPointIndex") = 1;
            Expect(step(true) && glowing() == std::vector{ in(key, u"m_Mesh") }, "or what is called so");
            byte(op, u"m_EffectType") = 3;
            Expect(step(true) && known() == 1, "a glow that there is not");
        }

        // ---- Right after loading ----

        void Loaded()
        {
            Level l = level();
            const auto [thing_, spec] = complete(u"axe", shape_with({}));
            ScriptObject &good = make(u"SHGame.SHPickupFactory_Puzzle"), &nothing = make(u"SHGame.ThingDefinition");
            const auto right = [&](ScriptObject& one, ScriptObject* definition) {
                in(one, u"m_ItemDef") = definition, byte(one, u"m_State") = kGone, in(one, u"m_Model") = &one;
                ThingLoaded(machine, one, nullptr);
                Expect(byte(one, u"m_State") == kFirst && in(one, u"m_Model") != &one, "a place begins anew");
                return yes(one, u"m_Valid");
            };
            Expect(!right(good, nullptr) && !right(good, &nothing) && right(good, thing_), "a place with something whole");
            ScriptObject &body = make(u"Engine.SkeletalMeshComponent"), &light = make(u"Engine.DynamicLightEnvironmentComponent");
            put(good, u"Components", static_cast<ScriptObject*>(nullptr)), put(good, u"Components", &light), put(good, u"Components", &body);
            Expect(right(good, thing_) && in(good, u"m_Model") == &body && in(good, u"m_DynLightEnv") == &light, "its parts");
            ScriptObject& weapon = make(u"SHGame.SHPickupFactory_Weapon");
            in(weapon, u"m_XWeaponSpec") = spec;
            Expect(!right(weapon, thing_), "a weapon without a class");
            in(weapon, u"m_ZWeaponClass") = &nothing;
            Expect(right(weapon, thing_), "a weapon");
            ScriptObject& kind = *Inside(machine, *spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition");
            const int32_t before = count(kind, u"m_Durability");
            count(kind, u"m_Durability") = -1;
            Expect(!right(weapon, thing_), "one that breaks before it is used");
            count(kind, u"m_Durability") = before;
            ScriptObject &box = make(u"SHGame.SHPickupFactory_Ammo"), &shells = make(u"SHGame.AmmoDefinition"), &aid = make(u"SHGame.SHPickupFactory_Medikit"), &kit = make(u"SHGame.MedikitDefinition");
            in(box, u"m_XAmmoDef") = &shells;
            const bool empty = right(box, thing_);
            count(shells, u"m_ShellsNum") = 3;
            Expect(!empty && right(box, thing_), "a box with cartridges in it");
            const bool without = right(aid, thing_);
            in(aid, u"m_XMedikitDef") = &kit;
            const bool useless = right(aid, thing_);
            count(kit, u"m_ModHealth") = 20;
            const bool helps = right(aid, thing_);
            in(kit, u"m_Effect") = &nothing;
            Expect(!without && !useless && helps && !right(aid, thing_), "what helps, and how long");
            real(kit, u"m_Duration") = 2;
            Expect(right(aid, thing_), "what helps for a while");
            ScriptObject &lamp = make(u"SHGame.SHPickupFactory_Gadget"), &paper = make(u"SHGame.SHPickupFactory_Map"), &page = make(u"SHGame.SHPickupFactory_Mystery");
            const bool dark = right(lamp, thing_), blank = right(paper, thing_), unread = right(page, thing_);
            in(lamp, u"m_ZGadgetClass") = &nothing;
            const Members maps = Inside(machine, paper, u"m_MapDef"), film = Inside(machine, page, u"m_GfxSettings");
            ScriptArray& all = maps.Get<ScriptArray>(u"m_Maps");
            InsertInArray(maps.ElementOf(u"m_Maps"), all, 0, 2), reinterpret_cast<ScriptObject**>(all.data)[1] = &nothing;
            Inside(machine, page, u"m_MysteryDef").Get<ScriptObject*>(u"m_GfxMovie") = film.Get<ScriptObject*>(u"m_MoviePlayerClass") = film.Get<ScriptObject*>(u"m_RenderTexture") = &nothing;
            Expect(!dark && !blank && !unread && right(lamp, thing_) && right(paper, thing_) && right(page, thing_), "lamps, maps and pages");

            ScriptObject& heap = make(u"SHGame.SHPickupStack_Weapon");
            const auto stands = [&] { return ThingLoaded(machine, heap, nullptr), yes(heap, u"m_Valid"); };
            Expect(!stands(), "a stack of nothing");
            ScriptArray& weapons = list(heap, u"m_SpawnItem");
            InsertInArray(ElementOf(machine, heap, u"m_SpawnItem"), weapons, 0, 1);
            const Members first = InList(machine, heap, u"m_SpawnItem", weapons, 0);
            first.Get<ScriptObject*>(u"m_Def") = thing_;
            const bool half = stands();
            first.Get<ScriptObject*>(u"m_Spec") = spec;
            Expect(!half && stands(), "a stack of weapons");
        }

        void Run() { Conditions(), Later(), Lying(), Kinds(), Again(), Model(), Switching(), Steps(), Highlights(), Loaded(); }
    };
}

int main() { return RunTest<Places>(); }
