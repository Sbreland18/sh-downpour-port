// How weapons wear off and break, with weapons made here (no game data): what flies off, what drops out, what is left in the hand, and who
// hears of it. The comparison with the original is native/parity/script_test.cpp.

#include "things_people.h"

#include "bone_meshes.h"
#include "meetings.h"
#include "solid_bodies.h"
#include "solid_world.h"
#include "statistics.h"
#include "surfaces.h"
#include "weapon_breaks.h"

namespace
{
    struct Breaks : Things
    {
        struct PieceStart // SHGame.SHSimplePhysObject.SimplePhysObjectInitData
        {
            Vector at;
            Rotator turned;
            uint8_t channel;
            Vector velocity, spin;
            float life, moves, fast;
            bool effects;
        };
        struct Piece
        {
            ScriptObject* what;
            PieceStart start;
            ScriptObject* mesh;
        };
        std::vector<Piece> pieces; // what began to fly

        explicit Breaks(ScriptProgram& given) : Things(given)
        {
            machine.Register(u"SHGame.SHSimplePhysObject.Setup", [this](NativeCall& call) {
                pieces.push_back({ call.self, call.Get<PieceStart>(0), call.Get<ScriptObject*>(1) });
                ScriptObject& mesh = *(in(*call.self, u"CollisionComponent") = call.Get<ScriptObject*>(1));
                if (here->state.bodies)
                {
                    in(mesh, u"Owner") = call.self, real(mesh, u"Scale") = 1, vector(mesh, u"Scale3D") = { 1, 1, 1 }, ResizeArray(ElementOf(machine, mesh, u"SpaceBases"), list(mesh, u"SpaceBases"), 1);
                    at(mesh, u"SpaceBases", 0).Get<Quaternion>(u"Rotation").w = 1, at(mesh, u"SpaceBases", 0).Get<float>(u"Scale") = 1;
                    GiveBoneBodies(machine, here->state, mesh, true), HoldBones(machine, here->state, mesh, false);
                }
            });
        }

        // Somebody with an axe in the right hand, at 100, 0, 60 and turned to the left; its joint is 10 along its x, and 3 up by its bones
        struct Fighter
        {
            Holder h;
            Around_ around = {};
            ScriptObject *axe = nullptr, *kept = nullptr, *surface = nullptr;
            Broken left = {};
            Person& p() const { return h.p(); }
        };
        auto spec_of(ScriptObject& weapon) -> ScriptObject& { return *in(weapon, u"m_WeaponSpec"); }
        auto end_of(ScriptObject& weapon) { return Inside(machine, spec_of(weapon), u"m_40Destruction"); }
        auto fighter() -> Fighter
        {
            Fighter f{ holder() };
            Person& p = world_of(f.h);
            byte(*machine.DefaultObject(kind(u"SHGame.SHSimplePhysObject")), u"Role") = 3;
            f.around = surroundings(p), pieces.clear(), kinds.clear(), f.kept = &fresh_cache(p);
            f.axe = &found_thing(u"axe");
            ScriptObject &mesh = *in(*f.axe, u"m_Mesh"), &skin = *in(mesh, u"SkeletalMesh"), &joint = socket(skin, u"joint", u"blade", u"SHGame.SHSkeletalMeshSocket_WeaponBreakup"), &moves = make(u"SHGame.SHSocketRTimeData");
            vector(joint, u"RelativeLocation") = { 10, 0, 0 }, vector(moves, u"CurrLinVel") = { 100, 0, 0 }, put(mesh, u"SocketsData", &moves);
            Skeleton& bones = p.state.skeletons[&skin];
            bones.bones = { name(u"root"), name(u"blade") }, bones.parents = { 0, 0 }, bones.rest = { { { 0, 0, 0, 1 }, { 0, 0, 1 } }, { { 0, 0, 0, 1 }, { 0, 0, 2 } } }, bones.details = { { { 0, 1 }, {}, false } };
            put_at(*f.axe, { 100, 0, 60 }, { 0, 16384, 0 });
            vector(*slot_of(*f.h.skin, u"Sockets"), u"RelativeScale") = { 1, 1, 1 };
            stow(f.h, *f.axe), in(*f.axe, u"m_Owner") = p.person, count(*Inside(machine, spec_of(*f.axe), u"m_10Basic").Get<ScriptObject*>(u"m_Definition"), u"m_Durability") = 40;
            // a steel world
            ScriptObject &all = *(p.state.surfaces = &make(u"SHGame.SHSemanticMaterial2Manager")), &about = make(u"SHGame.SHSemanticMaterial2Def_Standard");
            f.surface = in(all, u"m_DefMaterialStandard") = &make(u"SHGame.SHSemanticMaterial2_Standard"), byte(about, u"m_ID") = 9, put(*f.surface, u"m_Definitions", &about);
            return f;
        }
        auto adds_part(Fighter& f, ScriptObject& skin) -> ScriptObject& // a piece that flies off; its bodies
        {
            const Members end = end_of(*f.axe);
            ScriptArray& all = end.Get<ScriptArray>(u"m_Parts");
            InsertInArray(end.ElementOf(u"m_Parts"), all, all.count, 1);
            const Members one = end.InList(u"m_Parts", all.count - 1);
            one.Get<ScriptObject*>(u"m_Mesh") = &skin;
            return *(one.Get<ScriptObject*>(u"m_PhyAsset") = &make(u"Engine.PhysicsAsset"));
        }
        auto adds_item(Fighter& f, const std::pair<ScriptObject*, ScriptObject*>& what)
        {
            const Members end = end_of(*f.axe);
            ScriptArray& all = end.Get<ScriptArray>(u"m_Items");
            InsertInArray(end.ElementOf(u"m_Items"), all, all.count, 1);
            const Members one = end.InList(u"m_Items", all.count - 1);
            one.Get<ScriptObject*>(u"m_ItemDef") = what.first, one.Get<ScriptObject*>(u"m_WeaponSpec") = what.second;
        }
        auto leaves(Fighter& f, const std::pair<ScriptObject*, ScriptObject*>& what)
        {
            const Members later = end_of(*f.axe).Inside(u"m_BrokenVersion");
            later.Get<ScriptObject*>(u"m_Definition") = what.first, later.Get<ScriptObject*>(u"m_Specificator") = what.second;
        }
        // It wears off by 5 while it has only so much left
        auto wears(Fighter& f, float from = 5, const Vector& way = {}, float by = 5)
        {
            f.left = {}, pieces.clear(), falls.clear(), real(*f.axe, u"m_Durability") = from;
            return WearWeapon(machine, f.p().state, *f.axe, { by, way, {} }, f.left);
        }

        // ---- Making ----

        void Making()
        {
            Fighter f = fighter();
            EngineState& state = f.p().state;
            ScriptObject &skin = shape_with({}), &from = make(u"Engine.Actor");
            const auto [definition, spec] = complete(u"handle", skin);
            const auto makes = [&, d = definition, s = spec] { return MakeWeapon(machine, state, &from, d, s); };
            ScriptObject* const made_one = makes();
            Expect(made_one && made_one->type->id == program.Find(u"SHGame.SHInventory_Weapon"), "a weapon is made");
            if (!made_one)
                return;
            ScriptObject &one = *made_one, &mesh = *in(one, u"m_Mesh");
            Expect(in(one, u"m_Creater") == &from && in(one, u"m_Definition") == definition && in(one, u"m_WeaponSpec") == spec && !in(one, u"m_Owner") && real(one, u"m_Durability") == 60 && count(one, u"m_Ammo") == 6 && byte(one, u"m_MaterialID") == 9, "with all that belongs to it");
            Expect(in(mesh, u"SkeletalMesh") == &skin && in(mesh, u"Outer") == &one && in(mesh, u"PhysicsAsset") == Inside(machine, *definition, u"m_ModelAssets").Get<ScriptObject*>(u"m_PhyAsset") && real(mesh, u"PhysicsWeight") == 1 && real(mesh, u"CachedMaxDrawDistance") == 900 &&
                       yes(mesh, u"BlockZeroExtent") && yes(mesh, u"BlockNonZeroExtent") && yes(mesh, u"CastShadow") && yes(mesh, u"bCastDynamicShadow") && yes(mesh, u"bSyncActorLocationToRootRigidBody"),
                   "and a shape");
            const Members lit = Inside(machine, mesh, u"LightingChannels");
            const auto shines = [&](const char16_t* by) { return *reinterpret_cast<bool*>(lit.Data() + lit.Type().by_name.at(machine.NameFrom(by))->offset); };
            Expect(shines(u"Dynamic") && shines(u"Unnamed_1") && shines(u"Flashlight") && !shines(u"Static") && !shines(u"bInitialized") && !shines(u"CompositeDynamic"), "that lamps shine on");
            const auto paint = [&](int32_t i) { return slot_of(mesh, u"Materials", i); };
            Expect(list(mesh, u"Materials").count == 2 && paint(0) != paint(1) && in(*paint(0), u"Parent") == slot_of(skin, u"Materials") && in(*paint(1), u"Parent") == slot_of(skin, u"Materials", 1) && in(*paint(0), u"Outer") == state.transient, "with materials of its own");
            yes(mesh, u"bAttached") = true, yes(mesh, u"bNeedsReattach") = false, PaintMesh(machine, state, mesh, 1, paint(1));
            const bool same = !yes(mesh, u"bNeedsReattach");
            PaintMesh(machine, state, mesh, 3, paint(0));
            Expect(same && yes(mesh, u"bNeedsReattach") && list(mesh, u"Materials").count == 4 && !paint(2) && paint(3) == paint(0) && slot_of(mesh, u"Materials", 1) == paint(1), "another material is another look");

            // A box of cartridges
            ScriptObject& shells = make(u"SHGame.AmmoDefinition");
            const auto boxes = [&, d = definition](ScriptObject* what) { return MakeCartridges(machine, state, what ? d : nullptr, what); };
            const bool empty = !boxes(&shells) && !boxes(nullptr) && !MakeCartridges(machine, state, definition, nullptr);
            count(shells, u"m_ShellsNum") = 1;
            const bool one_shell = boxes(&shells) != nullptr;
            count(shells, u"m_ShellsNum") = 12;
            ScriptObject* const box = boxes(&shells);
            Expect(empty && one_shell && box && box->type->id == program.Find(u"SHGame.SHInventory_Ammo") && !in(*box, u"m_Creater") && in(*box, u"m_Definition") == definition && in(*box, u"m_AmmoDef") == &shells && count(*box, u"m_Amount") == 12 && in(*in(*box, u"m_Mesh"), u"SkeletalMesh") == &skin,
                   "a box of cartridges is made");
            // and what does not fit into one comes into another
            Holder& h = f.h;
            for (int32_t i = 0; i < 3; i++)
                more(*h.bag, u"m_GunTypeAmmo");
            const Members kind_of_box = at(*h.bag, u"m_GunTypeAmmo", 2);
            kind_of_box.Get<ScriptObject*>(u"m_ItemDef") = definition, kind_of_box.Get<ScriptObject*>(u"m_AmmoDef") = &shells, byte(shells, u"m_GunType") = 2, yes(*h.bag, u"m_Sorted") = true;
            data(*box).Get<int32_t>(u"m_MaxAmount") = 10;
            const int32_t before = slots(h), at_place = PutCartridges(machine, state, *h.bag, 2, 7, false);
            ScriptObject& fresh = *slot(h, before).Get<ScriptObject*>(u"m_Item");
            Expect(at_place == before && slots(h) == before + 1 && slot(h, before).Get<int32_t>(u"m_Amount") == 7 && in(fresh, u"m_Owner") == f.p().person && count(fresh, u"m_Flags") == 0 && !yes(*h.bag, u"m_Sorted"), "new cartridges come into the bag");
            Expect(PutCartridges(machine, state, *h.bag, 2, 5, false) == before + 1 && slot(h, before).Get<int32_t>(u"m_Amount") == 10 && slot(h, before + 1).Get<int32_t>(u"m_Amount") == 2 ,
                   "what does not fit comes to a place of its own");

            // What it is made of
            ScriptObject &matter = make(u"Engine.PhysicalMaterial"), &child = make(u"Engine.PhysicalMaterial"), &fact = make(u"SHGame.SHPhysicalMaterialProperty"), &wood = make(u"SHGame.SHSemanticMaterial2_Standard"), &about = make(u"SHGame.SHSemanticMaterial2Def_Standard"),
                         &other = make(u"SHGame.SHSemanticMaterial2Def_Standard");
            in(child, u"Parent") = &matter, in(matter, u"PhysicalMaterialProperty") = &fact, in(fact, u"m_SemanticMaterial") = &wood, byte(about, u"m_ID") = 4, byte(other, u"m_ID") = 5, byte(other, u"m_WorldType") = 1, put(wood, u"m_Definitions", &about), put(wood, u"m_Definitions", &other), put(wood, u"m_Definitions", nullptr);
            ScriptObject& setup = *slot_of(*Inside(machine, *definition, u"m_ModelAssets").Get<ScriptObject*>(u"m_PhyAsset"), u"BodySetup");
            in(setup, u"PhysMaterial") = &child;
            Expect(byte(*makes(), u"m_MaterialID") == 4 && SurfaceOf(machine, state, &child) == &wood && SurfaceOf(machine, state, nullptr) == f.surface, "matter is like what it was made from");
            Expect(KnownAbout(machine, state, &wood, 1) == &other && KnownAbout(machine, state, nullptr, 0) == slot_of(*f.surface, u"m_Definitions") && !KnownAbout(machine, state, &wood, 7), "each world knows it another way");
            in(fact, u"m_SemanticMaterial") = nullptr;
            Expect(byte(*makes(), u"m_MaterialID") == 9, "or like most things");
            ScriptObject* const all = state.surfaces;
            state.surfaces = nullptr;
            const bool without = fails([&] { makes(); }, "made of nothing") && fails([&] { SurfaceOf(machine, state, nullptr); }, "knows no surfaces");
            state.surfaces = all;
            Expect(without, "something it has to be");

            // What does not fit is not made.
            const auto needs = [&](auto& what) {
                const auto had = what;
                what = {};
                const bool none = !makes();
                return what = had, none && makes();
            };
            const Members words = Inside(machine, *definition, u"m_Desc"), models = Inside(machine, *definition, u"m_ModelAssets"), may = Inside(machine, *definition, u"m_PickupPermission"), basic = Inside(machine, *spec, u"m_10Basic"), end = Inside(machine, *spec, u"m_40Destruction"),
                          fire = Inside(machine, *spec, u"m_30Fire");
            Expect(needs(Inside(machine, *definition, u"m_Data").Get<std::u16string>(u"m_ID")) && needs(words.Get<ScriptName>(u"m_BDesc")) && needs(words.Get<ScriptName>(u"m_DDesc")) && needs(words.Get<ScriptObject*>(u"m_Picture")) && needs(models.Get<ScriptObject*>(u"m_Mesh")) &&
                       needs(models.Get<ScriptObject*>(u"m_PhyAsset")) && needs(may.Get<bool>(u"m_Charles")),
                   "a thing needs a name, words, a picture, a shape and somebody for it");
            may.Get<bool>(u"m_Charles") = false, may.Get<bool>(u"m_Denise") = true;
            const bool denise = makes();
            may.Get<bool>(u"m_Denise") = false, may.Get<bool>(u"m_Enemies") = true;
            Expect(denise && makes(), "whoever that is");
            Expect(needs(basic.Get<ScriptObject*>(u"m_Definition")) && needs(Inside(machine, *spec, u"m_20Animation").Get<float>(u"m_AttackShift")) && needs(Inside(machine, *spec, u"m_20Animation").Get<float>(u"m_AttackSpeed")) && needs(fire.Get<float>(u"m_DamageCoef")) &&
                       needs(Inside(machine, *spec, u"m_30Melee").Get<float>(u"m_DamageCoef")) && needs(Inside(machine, *spec, u"m_30Throw").Get<float>(u"m_DamageCoef")),
                   "a weapon needs a kind, and has to do harm");
            Inside(machine, *spec, u"m_20Animation").Get<float>(u"m_AttackShift") = 0.001f;
            Expect(makes(), "even if that is little");
            int32_t &tires = Inside(machine, *spec, u"m_15Block").Get<int32_t>(u"m_WearOut"), &clip = fire.Inside(u"m_XAmmo").Get<int32_t>(u"m_ClipAmmo");
            basic.Get<float>(u"m_DurabilityCoef") = -1;
            const bool lasts = !makes();
            basic.Get<float>(u"m_DurabilityCoef") = 0, tires = -1;
            const bool gains = !makes();
            tires = 0, clip = 0;
            const bool strikes = makes();
            Inside(machine, *basic.Get<ScriptObject*>(u"m_Definition"), u"m_XFire").Get<bool>(u"m_Allowed") = true;
            const bool shoots = makes();
            clip = 1;
            Expect(lasts && gains && strikes && !shoots && makes(), "and numbers that can be");
            const Members later = end.Inside(u"m_BrokenVersion");
            later.Get<ScriptObject*>(u"m_Definition") = definition;
            const bool half = !makes();
            later.Get<ScriptObject*>(u"m_Specificator") = spec;
            const bool both = makes();
            const auto adds = [&](const char16_t* where, const char16_t* a, const char16_t* b, bool has_a, bool has_b) {
                InsertInArray(end.ElementOf(where), end.Get<ScriptArray>(where), 0, 1);
                end.InList(where, 0).Get<ScriptObject*>(a) = has_a ? &skin : nullptr, end.InList(where, 0).Get<ScriptObject*>(b) = has_b ? &skin : nullptr;
                const bool r = makes();
                ResizeArray(end.ElementOf(where), end.Get<ScriptArray>(where), 0);
                return r;
            };
            const auto items = [&](bool a, bool b) { return adds(u"m_Items", u"m_ItemDef", u"m_WeaponSpec", a, b); };
            const auto parts = [&](bool a, bool b) { return adds(u"m_Parts", u"m_Mesh", u"m_PhyAsset", a, b); };
            Expect(half && both && items(true, true) && items(false, false) && !items(true, false) && !items(false, true) && parts(true, true) && !parts(false, false) && !parts(true, false) && !parts(false, true), "what comes out of it is known");
            Expect(!MakeWeapon(machine, state, nullptr, nullptr, spec) && !MakeWeapon(machine, state, nullptr, definition, nullptr), "nothing is made of nothing");
        }

        // ---- Breaking ----

        void Parts()
        {
            Fighter f = fighter();
            Person& p = f.p();
            ScriptObject &skin = shape_with({ 0, 0, 5 }), &bodies = adds_part(f, skin);
            Expect(!wears(f, 11) && pieces.empty() && real(*f.axe, u"m_Durability") == 6, "a weapon wears off");
            Expect(wears(f) && real(*f.axe, u"m_Durability") == 0 && pieces.size() == 1 && !f.left.weapon && f.left.pickups.empty() && !f.left.model, "and breaks");
            if (pieces.size() != 1)
                return;
            const Piece piece = pieces[0];
            Expect(Near(piece.start.at, { 100, 10, 58 }, 0.01f) && std::abs(piece.start.turned.yaw - 16384) < 2 && Near(piece.start.velocity, { 20, 0, 0 }, 0.01f), "its parts fly off from where they were");
            Expect(piece.start.channel == 0 && piece.start.spin == Vector{} && piece.start.life == 30 && piece.start.moves == 30 && piece.start.fast == 1 && piece.start.effects, "for a while");
            Expect(piece.what->type->id == program.Find(u"SHGame.SHSimplePhysObject") && in(*piece.mesh, u"SkeletalMesh") == &skin && in(*piece.mesh, u"PhysicsAsset") == &bodies && real(*piece.mesh, u"PhysicsWeight") == 1 && in(*piece.mesh, u"Outer") == piece.what, "as things of their own");
            Expect(list(*piece.what, u"Timers").count == 1 && timer(*piece.what, 0).Get<ScriptName>(u"FuncName") == name(u"DisableCCD") && timer(*piece.what, 0).Get<float>(u"Rate") == 1 && !timer(*piece.what, 0).Get<bool>(u"bLoop"), "that are quick at first");
            wears(f, 5, { 0, 0, 1 });
            Expect(Near(pieces.at(0).start.velocity, { 8.944f, 0, 17.889f }, 0.01f), "away from what the weapon met");
            vector(*slot_of(*in(*f.axe, u"m_Mesh"), u"SocketsData"), u"CurrLinVel") = { 30, 40, 0 }, wears(f, 5, { 0.5f, -0.25f, 1 });
            const bool aside = Near(pieces.at(0).start.velocity, { 6.2045f, 1.1633f, 7.7557f }, 0.001f);
            vector(*slot_of(*in(*f.axe, u"m_Mesh"), u"SocketsData"), u"CurrLinVel") = { 0, 30, 40 }, wears(f);
            Expect(aside && Near(pieces.at(0).start.velocity, { 0, 6, 8 }, 0.001f), "a fifth as fast");
            slot_of(*in(*f.axe, u"m_Mesh"), u"SocketsData") = nullptr;
            wears(f, 5, { 0, 0, 1 });
            Expect(Near(pieces.at(0).start.velocity, {}, 0.01f), "slowly if nobody knows how fast it was");

            // Which of them
            adds_part(f, shape_with({}, u"joint", false)), adds_part(f, shape_with({}, u"elsewhere")), adds_part(f, make(u"Engine.SkeletalMesh"));
            wears(f);
            Expect(pieces.size() == 2 && Near(pieces[1].start.at, { 100, 0, 60 }, 0.01f), "those with a joint; without one in the weapon they come from its middle");
            named(*slot_of(*in(*in(*f.axe, u"m_Mesh"), u"SkeletalMesh"), u"Sockets"), u"BoneName") = name(u"no bone"), wears(f);
            Expect(Near(pieces.at(0).start.at, { 100, 0, 55 }, 0.01f), "or without a bone for it");
            p.state.current = nullptr;
            Expect(fails([&] { wears(f); }, "outside of the levels"), "they need a level");
            p.state.current = p.state.levels[0].object;
            byte(*(in(*in(*f.axe, u"m_Mesh"), u"Owner") = &make(u"Engine.Actor")), u"Physics") = 10;
            const bool rests = wears(f);
            in(*in(*f.axe, u"m_Mesh"), u"PhysicsAssetInstance") = &make(u"Engine.PhysicsAssetInstance");
            Expect(rests && fails([&] { wears(f); }, "while it falls"), "one that falls does not break yet");
            in(*in(*f.axe, u"m_Mesh"), u"PhysicsAssetInstance") = nullptr;

            // When it does not
            Expect(!wears(f, 5, {}, 0) && !wears(f, 5, {}, -1) && real(*f.axe, u"m_Durability") == 5, "without wear nothing happens");
            Inside(machine, spec_of(*f.axe), u"m_30Melee").Get<bool>(u"m_Stuck") = true;
            const bool stuck = wears(f);
            Inside(machine, spec_of(*f.axe), u"m_30Melee").Get<bool>(u"m_Stuck") = false;
            count(*Inside(machine, spec_of(*f.axe), u"m_10Basic").Get<ScriptObject*>(u"m_Definition"), u"m_Durability") = 0;
            Expect(!stuck && !wears(f) && real(*f.axe, u"m_Durability") == 5, "nor if it gets stuck or lasts for ever");
        }

        auto at_first(ScriptObject& o) -> ScriptObject* { return slot_of(o, u"Components"); }

        // What has been thrown meets something
        void Thrown()
        {
            Fighter f = fighter();
            Person& p = f.p();
            Persons::ClassObject(machine, program.Find(u"SHGame.SHPickupSaveData"));
            ScriptObject &man = *p.person, &axe = *f.axe, &mesh = *in(axe, u"m_Mesh"), &harm = *kind(u"SHGame.SHDamageType"), &definition = *Inside(machine, spec_of(axe), u"m_10Basic").Get<ScriptObject*>(u"m_Definition");
            const auto kept = born();
            ScriptObject& other = thing(p, u"SHGame.SHPlayerPawn", { 200, 0, 42 }, 20, 40);
            yes(other, u"CanBeInjured") = true;
            Inside(machine, definition, u"m_XThrow").Get<int32_t>(u"m_HitDamage") = 20, Inside(machine, definition, u"m_XThrow").Get<int32_t>(u"m_WearOut") = 5;
            Inside(machine, spec_of(axe), u"m_30Throw").Get<float>(u"m_DamageCoef") = 1.5f, Inside(machine, spec_of(axe), u"m_30Throw").Get<ScriptObject*>(u"m_DamageType") = &harm;
            const auto flies = [&]() -> ScriptObject& {
                ScriptObject& pickup = make(u"SHGame.SHPickup");
                byte(pickup, u"m_State") = 2, in(pickup, u"m_Creater") = &man, in(pickup, u"m_Item") = &axe, in(pickup, u"CollisionComponent") = &mesh, vector(pickup, u"Velocity") = { 300, 0, 0 };
                Inside(machine, mesh, u"RBCollideWithChannels").Get<bool>(u"Pawn") = true, p.state.levels[0].actors.push_back(&pickup);
                return pickup;
            };
            const auto meets = [&](ScriptObject& pickup, const SolidSide& what, const Vector& place, const Vector& normal = { -1, 0, 0 }) {
                HearMeeting(machine, p.state, pickup, { &pickup, &mesh, 0 }, what, std::array{ SolidTouch{ place, normal, 0, { Vector{ 300, 0, 0 }, Vector{} }, {} } });
            };
            real(axe, u"m_Durability") = 30, vector(man, u"Location").x = 500; // on the other side, so that no marks are left
            {
                ScriptObject &one = flies(), &wall = thing(p, u"SHGame.Vase", { 200, 0, 42 }, 5, 30);
                meets(one, { &wall, in(wall, u"CollisionComponent"), 0 }, { 195, 0, 42 });
                Expect(byte(one, u"m_State") == 3 && !Inside(machine, mesh, u"RBCollideWithChannels").Get<bool>(u"Pawn"), "what was thrown only falls after it has met something");
                Expect(real(axe, u"m_Durability") == 25 && !yes(one, u"bDeleteMe"), "it wears off");
                Expect(list(one, u"Timers").count == 1 && timer(one, 0).Get<ScriptName>(u"FuncName") == name(u"DisableCCD") && timer(one, 0).Get<float>(u"Rate") == 2 && !timer(one, 0).Get<bool>(u"bLoop"), "and is no longer looked after so closely");
                Expect(count(wall, u"Damage") == 30 && in(wall, u"Kind") == &harm && in(wall, u"Causer") == &man && vector(wall, u"Speed") == Vector{ 300, 0, 0 } && Near(vector(wall, u"Place"), { 195, 0, 42 }, 4.5f), "it hurts what it meets");
                blocks(wall, false), yes(wall, u"bCollideActors") = false;
                count(wall, u"Damage") = 0;
                meets(flies(), { &wall, nullptr, 0 }, { 195, 0, 42 }, { 1, 0, 0 });
                Expect(count(wall, u"Damage") == 30 && real(axe, u"m_Durability") == 20, "whichever way the normal points");
            }
            {
                in(*p.info, u"MyEmitterPool") = nullptr;
                ScriptObject &far = thing(p, u"SHGame.Vase", { 200, 400, 42 }, 5, 30), &one = flies();
                meets(one, { &far, in(far, u"CollisionComponent"), 0 }, { 100, 0, 42 });
                Expect(count(far, u"Damage") == 30 && vector(far, u"Place") == Vector{ 100, 0, 42 }, "also if it is not found there");
                Expect(fails([&] { meets(flies(), {}, { 100, 0, 42 }); }, "that it needs"), "something must be there");
                ScriptObject& part_of_level = make(u"Engine.PrimitiveComponent");
                in(part_of_level, u"PhysMaterialOverride") = &make(u"Engine.PhysicalMaterial"), meets(flies(), { nullptr, &part_of_level, 0 }, { 195, 0, 42 });
                Expect(real(axe, u"m_Durability") == 10, "the level itself is enough");
                in(far, u"CollisionComponent") = nullptr, count(far, u"Damage") = 0, meets(flies(), { &far, at_first(far), 0 }, { 195, 400, 42 });
                Expect(count(far, u"Damage") == 30, "or it is made of several");
            }
            {
                // A person, and the end of the weapon
                Person them;
                them.person = &other;
                ScriptObject& ears = told_of_harm(them);
                real(axe, u"m_Durability") = 5, falls.clear();
                ScriptObject& one = flies();
                meets(one, { &other, in(other, u"CollisionComponent"), 0 }, { 180, 0, 42 });
                const bool heard = list(ears, u"m_OtherRequests").count == 1;
                Expect(heard && harm_in(ears, 0).Get<int32_t>(u"m_Damage") == 30 && harm_in(ears, 0).Get<uint8_t>(u"m_OriginalAttackType") == 2 && harm_in(ears, 0).Get<ScriptObject*>(u"m_Instigator") == &man, "people are hurt");
                Expect(yes(one, u"bDeleteMe") && falls.empty(), "and a weapon that breaks is gone");

                const auto skin = &shape_with({});
                leaves(f, complete(u"handle", *skin));
                real(axe, u"m_Durability") = 5, falls.clear();
                ScriptObject& next = flies();
                vector(next, u"AngularVelocity") = { 1, 2, 3 };
                meets(next, { &other, in(other, u"CollisionComponent"), 0 }, { 180, 0, 42 });
                Expect(yes(next, u"bDeleteMe") && falls.size() == 1 && Near(falls[0].spin, { 0.3f, 0.6f, 0.9f }, 1e-4f) && Near(falls[0].velocity, { 90, 0, 0 }, 0.01f), "what is left of it falls on, slower");
            }
        }

        void Items()
        {
            Fighter f = fighter();
            Person& p = f.p();
            ScriptObject &skin = shape_with({ 0, 0, 5 }), &stick_skin = shape_with({}), &place = make(u"Engine.Actor");
            const auto nail = complete(u"nail", skin), stick = complete(u"stick", stick_skin);
            adds_item(f, nail), in(*f.axe, u"m_Creater") = &place, count(*f.axe, u"m_Flags") = 16 | 2;
            Expect(wears(f, 5, { 0, 0, 1 }) && f.left.pickups.size() == 1 && falls.size() == 1 && !f.left.weapon, "something drops out of it");
            if (f.left.pickups.size() != 1 || falls.size() != 1)
                return;
            ScriptObject &pickup = *f.left.pickups[0], &item = *in(pickup, u"m_Item");
            Expect(falls[0].what == &pickup && falls[0].fast_for == 1 && falls[0].spin == Vector{} && Near(falls[0].velocity, { 8.944f, 0, 17.889f }, 0.01f) && Near(vector(pickup, u"Location"), { 100, 10, 58 }, 0.01f) && std::abs(Field<Rotator>(machine, pickup, u"Rotation").yaw - 16384) < 2,
                   "and lies in the level");
            Expect(in(item, u"m_Definition") == nail.first && in(item, u"m_WeaponSpec") == nail.second && in(item, u"m_Creater") == &place && count(item, u"m_Flags") == (4 | 16 | 2), "it is known as the weapon was");
            count(*f.axe, u"m_Flags") = 3 | 32, wears(f);
            const int32_t flags = count(*in(*f.left.pickups.at(0), u"m_Item"), u"m_Flags");
            count(*f.axe, u"m_Flags") = 0, wears(f);
            Expect(flags == (4 | 1) && count(*in(*f.left.pickups.at(0), u"m_Item"), u"m_Flags") == 4, "or is new");
            in(*f.axe, u"m_Owner") = nullptr;
            Expect(fails([&] { wears(f); }, "needs to break"), "somebody has to have had it");
            in(*f.axe, u"m_Owner") = p.person;
            Inside(machine, *nail.first, u"m_Data").Get<std::u16string>(u"m_ID").clear();
            Expect(wears(f) && f.left.pickups.empty(), "what cannot be made does not drop");
            Inside(machine, *nail.first, u"m_ModelAssets").Get<ScriptObject*>(u"m_Mesh") = nullptr;
            Expect(wears(f) && f.left.pickups.empty(), "nor what has no shape");

            // What is left of it
            leaves(f, stick), count(*f.axe, u"m_Flags") = 16 | 1;
            Expect(wears(f) && f.left.weapon && !f.left.model, "the rest of it is another weapon");
            if (!f.left.weapon)
                return;
            Expect(in(*f.left.weapon, u"m_Definition") == stick.first && in(*f.left.weapon, u"m_Owner") == p.person && in(*f.left.weapon, u"m_Creater") == &place && count(*f.left.weapon, u"m_Flags") == (4 | 16 | 1) && Near(f.left.at, { 100, 0, 60 }, 0.01f) && std::abs(f.left.turned.yaw - 16384) < 2,
                   "of the same person");
            end_of(*f.axe).Inside(u"m_BrokenVersion").Get<ScriptObject*>(u"m_TmpMesh") = &skin;
            Expect(wears(f) && f.left.model && in(*f.left.model, u"SkeletalMesh") == &skin && in(*f.left.model, u"Outer") == p.state.transient, "that may look another way at first");

            // Sounds and particles
            ScriptObject &loud = make(u"Engine.SoundCue"), &engine = *(p.state.engine = &make(u"Engine.GameEngine")), &player = make(u"Engine.LocalPlayer");
            real(loud, u"MaxAudibleDistance") = 5000, in(player, u"Actor") = p.mind, put(engine, u"GamePlayers", &player);
            const Members effects = end_of(*f.axe).Inside(u"m_XEffects");
            effects.Get<ScriptObject*>(u"m_Sound") = &loud;
            Expect(fails([&] { wears(f); }, "ClientHearSound"), "it is heard");
            in(*f.axe, u"m_Owner") = nullptr;
            Expect(fails([&] { wears(f); }, "needs to break"), "where its owner is");
            in(*f.axe, u"m_Owner") = p.person, effects.Get<ScriptObject*>(u"m_Sound") = nullptr, effects.Get<ScriptObject*>(u"m_WearOutSound") = &loud;
            const bool not_yet = !wears(f, 11), soon = fails([&] { wears(f, 10); }, "ClientHearSound");
            in(*f.axe, u"m_Owner") = nullptr;
            const bool nobody = !wears(f, 10);
            in(*f.axe, u"m_Owner") = &place;
            Expect(not_yet && soon && nobody && !wears(f, 10), "and when it nearly breaks");
            in(*f.axe, u"m_Owner") = p.person, effects.Get<ScriptObject*>(u"m_WearOutSound") = nullptr;
            ScriptObject &mesh = *in(*f.axe, u"m_Mesh"), &joint = *slot_of(*in(mesh, u"SkeletalMesh"), u"Sockets");
            makes_effects(p);
            ScriptObject& moves = *slot_of(mesh, u"SocketsData");
            vector(moves, u"CurrPos") = { 1, 2, 3 }, Field<Quaternion>(machine, moves, u"CurrRot") = { 0, 0, 0.70710678f, 0.70710678f };
            for (const char16_t* one : { u"m_Particle", u"m_WearOutParticle" })
            {
                const float from = one[2] == u'P' ? 5.0f : 10.0f;
                ScriptObject& splinters = *(effects.Get<ScriptObject*>(one) = &make(u"Engine.ParticleSystem"));
                const auto flown = [&] { return wears(f, from), this->effects(p); };
                const auto made = flown();
                const bool flies = made.size() == 1 && in(*made[0], u"Template") == &splinters && Near(vector(*made[0], u"Translation"), { 1, 2, 3 }) && std::abs(Field<Rotator>(machine, *made[0], u"Rotation").yaw - 16384) < 3;
                yes(joint, u"m_Valid") = true;
                const bool joined = flown().empty();
                yes(joint, u"m_Valid") = false, slot_of(mesh, u"SocketsData") = nullptr;
                const bool unseen = flown().empty();
                slot_of(mesh, u"SocketsData") = &moves, effects.Get<ScriptObject*>(one) = nullptr;
                Expect(flies && joined && unseen, "something flies off where it breaks");
            }
        }

        void PlaceHears() // where the weapon came from
        {
            Fighter f = fighter();
            ScriptObject &skin = shape_with({}), &other = make(u"SHGame.SHInventory_Weapon");
            const auto nail = complete(u"nail", skin), stick = complete(u"stick", skin);
            for (const char16_t* cls : { u"SHGame.SHPickupFactory_Weapon", u"SHGame.SHPickupStack_Weapon" })
            {
                ScriptObject& place = *(in(*f.axe, u"m_Creater") = &make(cls));
                const auto record = [&](int32_t i) { return at(place, u"m_Spawned", i); };
                const auto had = [&](int32_t i) -> ScriptArray& { return record(i).Get<ScriptArray>(u"m_Items"); };
                const auto item = [&](int32_t i, int32_t k) { return reinterpret_cast<ScriptObject**>(had(i).data)[k]; };
                const auto anew = [&](std::initializer_list<ScriptObject*> second) {
                    ResizeArray(ElementOf(machine, place, u"m_Spawned"), list(place, u"m_Spawned"), 0), more(place, u"m_Spawned"), more(place, u"m_Spawned");
                    for (int32_t i = 0; i < 2; i++)
                        for (ScriptObject* one : i ? std::vector<ScriptObject*>(second) : std::vector<ScriptObject*>{ &other })
                            InsertInArray(record(i).ElementOf(u"m_Items"), had(i), had(i).count, 1), reinterpret_cast<ScriptObject**>(had(i).data)[had(i).count - 1] = one;
                };
                count(*f.axe, u"m_Flags") = 16;
                anew({ f.axe, &other }), wears(f);
                Expect(had(1).count == 1 && item(1, 0) == &other && record(1).Get<int32_t>(u"m_Updated") == 1 && had(0).count == 1 && !record(0).Get<int32_t>(u"m_Updated"), "a place hears that its weapon is gone");
                anew({ f.axe }), wears(f);
                Expect(list(place, u"m_Spawned").count == 1 && item(0, 0) == &other, "and forgets what it made if nothing is left");
                adds_item(f, nail), adds_item(f, nail), leaves(f, stick), anew({ &other, f.axe }), wears(f);
                Expect(had(1).count == 4 && item(1, 0) == &other && f.left.pickups.size() == 2 && item(1, 1) == in(*f.left.pickups.at(1), u"m_Item") && item(1, 2) == in(*f.left.pickups.at(0), u"m_Item") && item(1, 3) == f.left.weapon, "or hears of what came out of it");
                anew({ &other }), wears(f);
                const bool unknown = had(1).count == 1 && !record(1).Get<int32_t>(u"m_Updated");
                count(*f.axe, u"m_Flags") = 0, anew({ f.axe }), wears(f);
                Expect(unknown && had(1).count == 1 && item(1, 0) == f.axe, "if it is from there");
                ResizeArray(end_of(*f.axe).ElementOf(u"m_Items"), end_of(*f.axe).Get<ScriptArray>(u"m_Items"), 0), leaves(f, {});
            }
        }

        void Counting()
        {
            Fighter f = fighter();
            Person& p = f.p();
            ScriptObject &game = make(u"SHGame.SHGameInfo"), &all = make(u"SHGame.GameStats");
            in(game, u"WorldState") = &make(u"SHGame.WorldState"), in(game, u"GameStats") = &all;
            float* const lasts = &real(game, u"m_WeaponDurabilityMultiplier");
            lasts[0] = 0.5f, lasts[1] = 1, lasts[2] = 3;
            in(*p.info, u"Game") = &game;
            const auto counted = [&](const char16_t* what) {
                for (int32_t i = 0; i < list(all, u"Keys").count; i++)
                    if (reinterpret_cast<ScriptName*>(list(all, u"Keys").data)[i] == machine.NameFrom(what))
                        return at(all, u"Values", i).Get<uint8_t>(u"Type") == 0 ? at(all, u"Values", i).Get<int32_t>(u"Int") : -1;
                return 0;
            };
            wears(f), wears(f);
            Expect(counted(u"items.smashed.weapon") == 2 && list(all, u"Keys").count == 1, "the player's broken weapons are counted");
            ScriptObject*& mind = in(*p.person, u"Controller");
            ScriptObject* const player = mind;
            mind = nullptr, wears(f);
            mind = &make(u"SHGame.SHAIController"), wears(f), CountForPlayer(machine, p.state, nullptr, u"items.smashed.weapon");
            Expect(counted(u"items.smashed.weapon") == 2, "not those of others");
            mind = player, leaves(f, complete(u"stick", shape_with({}))), wears(f);
            Expect(counted(u"items.smashed.weapon") == 2, "nor one that is still good for something");
            yes(all, u"bSuspended") = true, CountForPlayer(machine, p.state, p.person, u"items.smashed.weapon");
            Expect(counted(u"items.smashed.weapon") == 2, "nor while nothing is counted");

            // How hard the game is
            const auto left = [&](uint8_t how) { return byte(game, u"SHGameDifficulty") = how, wears(f, 50), real(*f.axe, u"m_Durability"); };
            Expect(left(0) == 40 && left(1) == 45 && left(2) == 48 && fails([&] { left(4); }, "a difficulty without"), "weapons last as long as the game wants");
        }

        // ---- In the hand ----

        void InHand()
        {
            Fighter f = fighter();
            Person& p = f.p();
            Holder& h = f.h;
            ScriptObject& skin = shape_with({ 0, 0, 5 });
            const auto stick = complete(u"stick", skin);
            brings(u"axe", u"nothing"), brings(u"stick", u"nothing");
            const auto holds_axe = [&] {
                ResizeArray(ElementOf(machine, *h.bag, u"m_Slots"), list(*h.bag, u"m_Slots"), 0), stow(h, weapon(u"other")), stow(h, *f.axe), TakeInHand(machine, p.state, *h.hands, 0, 1);
                count(*slot_of(*in(*f.axe, u"m_Mesh"), u"SocketsData"), u"Index") = 0;
                return hangs(h, *f.axe) == u"RightHand" && hand(h, 0).Get<ScriptObject*>(u"m_Weapon") == f.axe;
            };
            bool held = holds_axe();
            int32_t before = news(h);
            ChangeWeapon(machine, p.state, *h.hands, 0, 2, nullptr, nullptr);
            Expect(held && hangs(h, *f.axe).empty() && free(*f.axe) && !hand(h, 0).Get<ScriptObject*>(u"m_Weapon") && !hand(h, 0).Get<ScriptObject*>(u"m_Item") && slots(h) == 1 && !in(*f.axe, u"m_Owner") && !slot_of(*in(*f.axe, u"m_Mesh"), u"SocketsData"), "a broken weapon leaves the hand and the bag");
            Expect(news(h) == before + 1 && byte(last_news(h), u"m_Cause") == 2 && !in(last_news(h), u"m_Weapon") && !in(last_news(h), u"m_WeaponModel") && !yes(last_news(h), u"m_ChangeGrasp") && count(last_news(h), u"m_AttachIndex") == 0 && yes(*h.bag, u"m_InformController"), "the person hears of it once");

            const auto next = [&]() -> ScriptObject& { return *MakeWeapon(machine, p.state, nullptr, stick.first, stick.second); };
            slot_of(*in(*f.axe, u"m_Mesh"), u"SocketsData") = &make(u"SHGame.SHSocketRTimeData"), held = holds_axe(), before = news(h);
            ScriptObject& rest = next();
            ChangeWeapon(machine, p.state, *h.hands, 0, 1, &rest, nullptr);
            Expect(held && hangs(h, *f.axe).empty() && hangs(h, rest) == u"RightHand" && belongs(h, rest) && hand(h, 0).Get<ScriptObject*>(u"m_Weapon") == &rest && slots(h) == 2 && slot(h, 1).Get<ScriptObject*>(u"m_Item") == &rest && slot(h, 1).Get<int32_t>(u"m_Amount") == 1 && in(rest, u"m_Owner") == p.person &&
                       !in(*f.axe, u"m_Owner") && !yes(*h.bag, u"m_Sorted"),
                   "what is left of it takes its place");
            Expect(news(h) == before + 1 && byte(last_news(h), u"m_Cause") == 1 && in(last_news(h), u"m_Weapon") == &rest && !yes(last_news(h), u"m_ChangeGrasp") && holds(*f.kept, u"stick") > 0 && holds(*f.kept, u"axe") <= 0, "with its own animations");

            slot_of(*in(*f.axe, u"m_Mesh"), u"SocketsData") = &make(u"SHGame.SHSocketRTimeData"), held = holds_axe();
            ScriptObject &later = next(), &model = ShowThing(machine, p.state, skin, nullptr);
            ChangeWeapon(machine, p.state, *h.hands, 0, 1, &later, &model);
            ScriptObject& shown_model = make(u"SHGame.SHInventory_Weapon");
            in(shown_model, u"m_Mesh") = &model;
            Expect(held && hangs(h, shown_model) == u"RightHand" && belongs(h, shown_model) && hangs(h, later).empty() && slot(h, 1).Get<ScriptObject*>(u"m_Item") == f.axe && in(later, u"m_Owner") == p.person && in(last_news(h), u"m_WeaponModel") == &model && yes(last_news(h), u"m_ChangeGrasp"),
                   "or only looks so until the person has another grip");
            slot_of(*in(*f.axe, u"m_Mesh"), u"SocketsData") = &make(u"SHGame.SHSocketRTimeData"), held = holds_axe(), stow(h, next());
            ScriptObject& twice = next();
            ChangeWeapon(machine, p.state, *h.hands, 0, 1, &twice, nullptr);
            Expect(held && slots(h) == 3 && hangs(h, twice).empty() && slot(h, 1).Get<ScriptObject*>(u"m_Item") == f.axe, "one that is in the bag already does not come again");
            hand(h, 1).Get<ScriptObject*>(u"m_Weapon") = nullptr;
            Expect(fails([&] { ChangeWeapon(machine, p.state, *h.hands, 1, 2, nullptr, nullptr); }, "without"), "an empty hand has nothing that breaks");
        }

        // What a new actor is made of begins with it.
        void Begins()
        {
            Fighter f = fighter();
            Person& p = f.p();
            ScriptObject &like = *machine.DefaultObject(kind(u"SHGame.SHSimplePhysObject")), &lamp = make(u"Engine.DynamicLightEnvironmentComponent"), &calm = make(u"Engine.DynamicLightEnvironmentComponent"), &mesh = form(u"SHGame.SHAnimSkelMeshComponent"), &inner = make(u"Engine.DynamicLightEnvironmentComponent"),
                         &off = make(u"Engine.DynamicLightEnvironmentComponent");
            in(mesh, u"SkeletalMesh") = &shape_with({}), real(like, u"DrawScale") = 1, vector(like, u"DrawScale3D") = { 1, 1, 1 }, real(mesh, u"Scale") = 1, vector(mesh, u"Scale3D") = { 1, 1, 1 };
            for (ScriptObject* one : { &lamp, &inner, &off })
                yes(*one, u"bRequiresNonLatentUpdates") = true;
            const auto starts = [&](std::initializer_list<ScriptObject*> parts) {
                ResizeArray(ElementOf(machine, like, u"Components"), list(like, u"Components"), 0);
                for (ScriptObject* one : parts)
                    byte(*one, u"TickGroup") = 0, yes(*one, u"bAttached") = false, in(*one, u"Owner") = nullptr, put(like, u"Components", one);
                MakeActor(machine, p.state, kind(u"SHGame.SHSimplePhysObject"), nullptr, {}, {}, {}, nullptr, true, nullptr);
            };
            yes(*p.info, u"bBegunPlay") = false, starts({ &lamp, &calm });
            Expect(byte(lamp, u"TickGroup") == 0 && in(lamp, u"Owner"), "nothing begins before the game does");
            yes(*p.info, u"bBegunPlay") = true, starts({ &lamp, &calm });
            Expect(byte(lamp, u"TickGroup") == 3 && byte(calm, u"TickGroup") == 0, "a light that has to be right at once is late in the turn");
            for (ScriptObject* one : { &inner, &off })
                more(mesh, u"Attachments").Get<ScriptObject*>(u"Component") = one;
            more(mesh, u"Attachments");
            byte(inner, u"TickGroup") = 0, yes(inner, u"bAttached") = true, starts({ &mesh });
            Expect(byte(inner, u"TickGroup") == 3 && byte(off, u"TickGroup") == 0, "and so is one that hangs on a mesh");
            ResizeArray(ElementOf(machine, like, u"Components"), list(like, u"Components"), 0);
        }

        void Solid()
        {
            Fighter f = fighter();
            EngineState& state = f.p().state;
            RegisterSolidBodies(machine, state);
            ScriptObject &matter = *(in(*(state.engine = &make(u"Engine.GameEngine")), u"DefaultPhysMaterial") = &make(u"Engine.PhysicalMaterial")), &bodies = adds_part(f, shape_with({})), &setup = make(u"Engine.RB_BodySetup"), &like = *(in(bodies, u"DefaultInstance") = &make(u"Engine.PhysicsAssetInstance")),
                         &one = make(u"Engine.RB_BodyInstance");
            ScriptObject& like_it = *machine.DefaultObject(kind(u"SHGame.SHSimplePhysObject"));
            real(like_it, u"DrawScale") = 1, vector(like_it, u"DrawScale3D") = { 1, 1, 1 }, yes(like_it, u"bMovable") = true;
            real(matter, u"Density") = 1, state.bodies = true, state.world = &make(u"Engine.Object");
            named(setup, u"BoneName") = name(u"root"), put(bodies, u"BodySetup", &setup), box(setup, 10, 10, 10), real(setup, u"MassScale") = 1, real(*machine.DefaultObject(kind(u"Engine.RB_BodyInstance")), u"InstanceMassScale") = 1;
            put(like, u"Bodies", &one), yes(one, u"bEnableCollisionResponse") = true, yes(like, u"bInitBodies") = true;
            real(*f.axe, u"m_Durability") = 1, pieces.clear();
            WearWeapon(machine, state, *f.axe, { 5, {}, { 10, 0, 0 } }, f.left);
            ScriptObject* const instance = pieces.size() == 1 ? in(*pieces[0].mesh, u"PhysicsAssetInstance") : nullptr;
            const SolidWorld::Id id = instance ? BodyOf(machine, state, slot_of(*instance, u"Bodies")) : 0;
            Expect(id && state.solid->world.IsFast(id) && Near(state.solid->world.VelocityOf(id), { 10 / state.solid->world.MassOf(id), 0, 0 }, 0.01f), "a part has a body, and is pushed");
            if (id)
            {
                SolidWorld& world_ = state.solid->world;
                world_.SetGravity({}), world_.SetVelocity(id, { 100, 0, 0 }, { 0, 0, 2 });
                for (int32_t i = 0; i < 60; i++)
                    world_.Step(1.0f / 60, 1.0f / 60, 1);
                Expect(Near(world_.VelocityOf(id), { 74.05f, 0, 0 }, 0.3f) && std::abs(world_.SpinOf(id).z - 2 * 0.6695f) < 0.01f, "it slows down");
            }
            state.bodies = false;
        }

        auto made_as(ScriptObject* o, const char16_t* cls) -> bool { return o && o->type->id == program.Find(cls); }
        // What somebody has in their hands from the start
        void FirstThings()
        {
            Fighter f = fighter();
            Holder& h = f.h;
            Person& p = f.p();
            ScriptObject &man = *p.person, &skin = shape_with({});
            in(man, u"m_InventoryManager") = h.bag;
            const auto [definition, spec] = complete(u"handle", skin);
            brings(u"handle", u"nothing");
            ResizeArray(ElementOf(machine, *h.bag, u"m_Slots"), list(*h.bag, u"m_Slots"), 0);
            ResizeArray(ElementOf(machine, *h.hands, u"m_AttachPoints"), list(*h.hands, u"m_AttachPoints"), 0);
            const auto has = [&, d = definition, s = spec](const char16_t* where, bool attacks, bool armed, bool at_once) {
                const Members one = more(man, u"m_ItemsAttachement");
                one.Get<ScriptName>(u"m_Socket") = name(where), one.Get<ScriptName>(u"m_SocketSpec") = name(u"Belt"), one.Get<bool>(u"m_AllowAttacks") = attacks, one.Get<bool>(u"m_ForceEquip") = at_once;
                if (armed)
                    one.Get<ScriptObject*>(u"m_WpnDef") = d, one.Get<ScriptObject*>(u"m_WpnSpec") = s;
            };
            has(u"Belt", false, false, false), has(u"Nowhere", true, false, false), has(u"RightHand", true, true, true);
            real(man, u"m_MeleeAttackTargetEnum_Radius") = 30;
            more(*machine.DefaultObject(kind(u"SHGame.SHAttack_Melee")), u"m_TargetsDef"), more(*machine.DefaultObject(kind(u"SHGame.SHAttack_Melee")), u"m_TargetsDef").Get<ScriptObject*>(u"m_Class") = kind(u"Engine.Pawn");
            yes(*machine.DefaultObject(kind(u"Engine.PointLightComponent")), u"bEnabled") = true;
            const int32_t before = news(h);
            GetFirstThings(machine, p.state, man);
            Expect(list(*h.hands, u"m_AttachPoints").count == 2 && hand(h, 0).Get<ScriptName>(u"m_Socket") == name(u"Belt") && hand(h, 0).Get<int32_t>(u"m_Flags") == 0 && !hand(h, 0).Get<ScriptObject*>(u"m_AttackM"), "somebody has a hand for each place on their mesh");
            ScriptObject *const strikes = hand(h, 1).Get<ScriptObject*>(u"m_AttackM"), *const shots = hand(h, 1).Get<ScriptObject*>(u"m_AttackF");
            Expect(hand(h, 1).Get<int32_t>(u"m_Flags") == 1 && made_as(strikes, u"SHGame.SHAttack_Melee") && in(*strikes, u"m_Pawn") == &man && real(*strikes, u"m_TargetsEnumSqrRad") == 900 && list(*strikes, u"m_TargetsDef").count == 1, "which may strike");
            ScriptObject* const model = in(*strikes, u"m_DmgModel");
            Expect(model && named(*model, u"m_SocketName") == name(u"RightHand") && named(*model, u"m_SocketNameSpec") == name(u"Belt"), "with a form");
            ScriptObject* const light = in(*shots, u"m_Light");
            Expect(light && real(*light, u"Radius") == 500 && !yes(*light, u"bEnabled") && Inside(machine, *light, u"LightColor").Get<uint8_t>(u"G") == 210 && made_as(in(*shots, u"m_Particle"), u"Engine.ParticleSystemComponent"), "and shoot, with a light and smoke");
            ScriptObject* const own = slots(h) == 1 ? slot(h, 0).Get<ScriptObject*>(u"m_Item") : nullptr;
            Expect(own && in(*own, u"m_WeaponSpec") == spec && (count(*own, u"m_Flags") & 8) && yes(*h.bag, u"m_InformController"), "a weapon is in the bag");
            bool asks = false;
            for (int32_t i = before; i < news(h); i++)
                if (ScriptObject* const one = reinterpret_cast<ScriptObject**>(list(man, u"m_NewActions").data)[i]; made_as(one, u"SHGame.PawnActionEquipInstant"))
                    asks = Field<std::u16string>(machine, *one, u"m_ItemName") == u"handle" && count(*one, u"m_AttachIndex") == 1;
            Expect(asks, "and will be in the hand at once");
        }

        // ---- Out of a saved game ----

        void Saved()
        {
            Fighter f = fighter();
            Holder& h = f.h;
            EngineState& state = f.p().state;
            ScriptObject &skin = shape_with({}), &shells = make(u"SHGame.AmmoDefinition"), &kit = make(u"SHGame.MedikitDefinition"), &data = make(u"SHGame.SHInventoryManagerSaveData"), &held = make(u"SHGame.SHInventoryControllerSaveData");
            count(shells, u"m_ShellsNum") = 12, count(kit, u"m_ModHealth") = 50;
            const auto saves = [&](const char16_t* cls, const char16_t* id, ScriptObject* specific, int32_t number, int32_t amount) {
                const auto [definition, spec] = complete(id, skin);
                const Members one = more(data, u"m_Slots");
                one.Get<ScriptObject*>(u"m_Class") = kind(cls), one.Get<std::u16string>(u"m_ResCommon") = PathOf(machine, definition), one.Get<int32_t>(u"m_Flags") = 8;
                if (ScriptObject* const of = specific == &data ? spec : specific)
                    one.Get<std::u16string>(u"m_ResSpecific") = PathOf(machine, of);
                one.Get<int32_t>(u"m_ItemData") = number, one.Get<int32_t>(u"m_Amount") = amount, one.Get<bool>(u"m_Enabled") = true;
                return one;
            };
            saves(u"SHGame.SHInventory_Ammo", u"shells", &shells, 0, 7);
            saves(u"SHGame.SHInventory_Medikit", u"kit", &kit, 0, 2);
            saves(u"SHGame.SHInventory_Puzzle", u"key", nullptr, 0, 1);
            saves(u"SHGame.SHInventory_Map", u"map", nullptr, 0, 1); // nobody carries it around
            saves(u"SHGame.SHInventory_Weapon", u"gun", &data, 3, 1);
            saves(u"SHGame.SHInventory_Gadget", u"watch", nullptr, 0, 1);
            saves(u"SHGame.SHInventory_Puzzle", u"lost", nullptr, 0, 1).Get<std::u16string>(u"m_ResCommon") = u"Nothing.Like.That";
            saves(u"SHGame.SHInventory_Puzzle", u"gone", nullptr, 0, 1).Get<std::u16string>(u"m_ResSpecific") = u"Nothing.Like.That";
            count(data, u"m_Hidden") = 3;
            const auto item = [&](int32_t i) -> ScriptObject& { return *slot(h, i).Get<ScriptObject*>(u"m_Item"); };
            const auto is = [&](int32_t i, const char16_t* cls, int32_t amount) { return item(i).type->id == program.Find(cls) && slot(h, i).Get<int32_t>(u"m_Amount") == amount && count(item(i), u"m_Flags") == 8 && in(item(i), u"m_Owner") == f.p().person; };

            yes(*h.bag, u"m_Sorted") = true, in(*h.bag, u"m_Hidden") = f.axe;
            FillBag(machine, state, *h.bag, nullptr);
            Expect(slots(h) == 0 && !in(*h.bag, u"m_Hidden") && yes(*h.bag, u"m_Sorted"), "without a saved bag it is empty");
            FillBag(machine, state, *h.bag, &held);
            const bool still_empty = slots(h) == 0;
            FillBag(machine, state, *h.bag, &data);
            Expect(still_empty && slots(h) == 5 && !yes(*h.bag, u"m_Sorted"), "what is known comes back into the bag");
            if (slots(h) != 5)
                return;
            Expect(is(0, u"SHGame.SHInventory_Ammo", 7) && in(item(0), u"m_AmmoDef") == &shells && is(1, u"SHGame.SHInventory_Medikit", 2) && in(item(1), u"m_MedikitDef") == &kit && is(2, u"SHGame.SHInventory_Puzzle", 1), "cartridges, medicine and a key");
            Expect(is(3, u"SHGame.SHInventory_Weapon", 1) && count(item(3), u"m_Ammo") == 6 && in(*h.bag, u"m_Hidden") == &item(3), "a weapon, which is put away for now");
            Expect(is(4, u"SHGame.SHInventory_Gadget", 1) && yes(item(4), u"m_Enabled"), "and something that is on");
            ScriptObject& spec = *in(item(3), u"m_WeaponSpec");
            Inside(machine, *Inside(machine, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition"), u"m_XFire").Get<bool>(u"m_Allowed") = true;
            count(data, u"m_Hidden") = 9, FillBag(machine, state, *h.bag, &data);
            Expect(slots(h) == 5 && count(item(3), u"m_Ammo") == 3 && !in(*h.bag, u"m_Hidden"), "a gun has as many cartridges as before");

            // The hands
            const auto asked = [&] { return list(*f.p().person, u"m_NewActions").count; };
            const int32_t before = asked();
            hand(h, 0).Get<ScriptObject*>(u"m_Item") = hand(h, 0).Get<ScriptObject*>(u"m_Weapon") = &item(3);
            FillHands(machine, state, *h.hands, nullptr), FillHands(machine, state, *h.hands, &data);
            const bool kept = hand(h, 0).Get<ScriptObject*>(u"m_Item") == &item(3);
            ResizeArray(ElementOf(machine, held, u"m_ItemID"), list(held, u"m_ItemID"), 3);
            std::u16string* const ids = reinterpret_cast<std::u16string*>(list(held, u"m_ItemID").data);
            ids[0] = u"GUN", ids[2] = u"nowhere";
            FillHands(machine, state, *h.hands, &held);
            Expect(kept && !hand(h, 0).Get<ScriptObject*>(u"m_Item") && !hand(h, 0).Get<ScriptObject*>(u"m_Weapon") && asked() == before + 1, "what was in a hand is to come back into it");
            ScriptObject& takes = *slot_of(*f.p().person, u"m_NewActions", before);
            Expect(takes.type->id == program.Find(u"SHGame.PawnActionEquipInstant") && Field<std::u16string>(machine, takes, u"m_ItemName") == u"gun" && count(takes, u"m_AttachIndex") == 0, "by its name");
        }

        void Run()
        {
            FirstThings(), Making(), Parts(), Thrown(), Items(), PlaceHears(), Counting(), InHand(), Begins(), Saved();
            try // without the library for solid bodies
            {
                Solid();
            }
            catch (const std::exception& e)
            {
                if (!std::string_view(e.what()).starts_with("built without"))
                    throw;
                std::puts(e.what()); // the rest is tested
            }
        }
    };
}

int main() { return RunTest<Breaks>(); }
