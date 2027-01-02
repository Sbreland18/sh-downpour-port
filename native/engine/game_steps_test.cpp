// The steps of game_steps.cpp, with people and things made here (no game data): pictures over the screen, what hangs on what, what people carry,
// values that outlast a level, damage, and the light around people. The comparison with the original is native/parity/script_test.cpp.

#include "things_people.h"

#include "level_steps.h"
#include "sequences.h"

#include <array>
#include <set>
#include <string>

namespace
{
    struct GameSteps : Things
    {
        using Things::Things;

        auto text(ScriptObject& o, const char16_t* n) -> std::u16string& { return Field<std::u16string>(machine, o, n); }
        auto text_in(ScriptObject& o, const char16_t* n, const char16_t* what)
        {
            ResizeArray(ElementOf(machine, o, n), list(o, n), list(o, n).count + 1);
            reinterpret_cast<std::u16string*>(list(o, n).data)[list(o, n).count - 1] = what;
        }
        auto step(const char16_t* cls, int32_t inputs = 1, int32_t outputs = 2) -> ScriptObject&
        {
            ScriptObject& op = make(cls);
            for (int32_t i = 0; i < inputs; i++)
                more(op, u"InputLinks");
            for (int32_t i = 0; i < outputs; i++)
                more(op, u"OutputLinks");
            return op;
        }
        std::set<uint32_t> told_targets; // the kinds that did

        // Starts it with something at one input, and says which output it fires; -1 for none, 9 for several
        auto runs(Person& p, ScriptObject& op, uint32_t function, int32_t input = 0) -> int32_t
        {
            for (int32_t i = 0; i < list(op, u"InputLinks").count; i++)
                at(op, u"InputLinks", i).Get<bool>(u"bHasImpulse") = i == input;
            for (int32_t i = 0; i < list(op, u"OutputLinks").count; i++)
                at(op, u"OutputLinks", i).Get<bool>(u"bHasImpulse") = false;
            yes(op, u"bCallHandler") = true, named(op, u"HandlerName") = {}; // whoever tells its targets finds the name of their function
            if (!ActivateGameStep(machine, p.state, op, function))
                return -2;
            if (!(named(op, u"HandlerName") == ScriptName{}))
                told_targets.insert(function);
            int32_t fired = -1;
            for (int32_t i = 0; i < list(op, u"OutputLinks").count; i++)
                if (at(op, u"OutputLinks", i).Get<bool>(u"bHasImpulse"))
                    fired = fired == -1 ? i : 9;
            return fired;
        }
        auto linked(ScriptObject& op, const char16_t* called, ScriptObject* what) // a variable at one of its links
        {
            ScriptObject& variable = make(u"Engine.SeqVar_Object");
            in(variable, u"ObjValue") = what;
            const Members link = more(op, u"VariableLinks");
            link.Get<std::u16string>(u"LinkDesc") = called, link.Get<ScriptObject*>(u"ExpectedType") = kind(u"Engine.SeqVar_Object");
            ScriptArray& all = link.Get<ScriptArray>(u"LinkedVariables");
            ResizeArray(link.ElementOf(u"LinkedVariables"), all, 1);
            *reinterpret_cast<ScriptObject**>(all.data) = &variable;
            return &variable;
        }

        // ---- Pictures ----

        struct Screen
        {
            ScriptObject *player = nullptr, *mind = nullptr, *pictures = nullptr;
        };
        auto screen(Person& p) -> Screen
        {
            Screen s{ &make(u"Engine.LocalPlayer"), &make(u"Engine.PlayerController"), &make(u"OurEngine.OurPostProcessManager") };
            ScriptObject& view = *(in(*s.player, u"ViewportClient") = &make(u"OurEngine.OurEngineViewportClient"));
            in(view, u"PostProcessManager") = s.pictures, in(*s.player, u"Actor") = s.mind, in(*s.mind, u"Player") = s.player;
            if (!p.state.engine)
                p.state.engine = &make(u"Engine.GameEngine");
            put(*p.state.engine, u"GamePlayers", s.player);
            return s;
        }
        uint32_t pictures_made = 0;
        auto picture() -> ScriptObject&
        {
            ScriptObject& one = make(u"Engine.PostProcessChain");
            put(one, u"Effects", &make(u"OurEngine.OurUberPostProcessEffect")), named(one, u"Name") = { world.Names().Index(u"Picture"), ++pictures_made };
            return one;
        }
        auto shows(Screen& s, ScriptObject& chain)
        {
            for (int32_t i = 0; i < list(*s.pictures, u"DesiredState").count; i++)
                if (at(*s.pictures, u"DesiredState", i).Get<ScriptObject*>(u"ProcessChain") == &chain)
                    return true;
            return false;
        }

        void OverTheScreen()
        {
            constexpr uint32_t kStep = 0x82A5AC00;
            Holder h = holder();
            Person& p = h.p();
            p.state.engine = nullptr, p.state.world = &make(u"Engine.Object");
            Screen one = screen(p), two = screen(p);
            put(*p.state.engine, u"GamePlayers", nullptr), put(*p.state.engine, u"GamePlayers", &make(u"Engine.Object"));
            ScriptObject &op = step(u"SHGame.Step_Picture", 3), &a = picture(), &b = picture(), &usual = picture(), &world_own = picture();
            put(op, u"PostProcesses", &a);
            runs(p, op, kStep, 1);
            Expect(byte(op, u"CurrentState") == 1 && !shows(one, a) && !in(op, u"ActivatedPostProcess"), "each input but the first has a picture, or none is shown");
            put(op, u"PostProcesses", &b), byte(op, u"CurrentState") = 0;
            Expect(runs(p, op, kStep, 2) == -1 && byte(op, u"CurrentState") == 0 && shows(one, b) && shows(two, b) && !shows(one, a) && in(op, u"ActivatedPostProcess") == &b, "a picture lies over the screens of all players");
            runs(p, op, kStep, 1);
            Expect(shows(one, a) && !shows(one, b) && in(*one.pictures, u"KismetPostProcessChain") == &a, "another takes its place");
            put(op, u"Targets", two.mind), runs(p, op, kStep, 2);
            Expect(shows(one, a) && shows(two, b), "or only over that of one");
            slot_of(op, u"Targets", 0) = &make(u"Engine.Actor"), runs(p, op, kStep, 2);
            Expect(shows(one, b), "the first player's is that of everybody else");
            in(*p.state.engine, u"DefaultPostProcess") = &usual, runs(p, op, kStep, 0);
            const bool default_one = shows(one, usual) && !shows(one, b);
            in(*p.info, u"WorldPostProcessChain") = &world_own, runs(p, op, kStep, 0);
            Expect(default_one && shows(one, world_own) && byte(op, u"CurrentState") == 0, "the first input is for the usual one, which a level can have for itself");
            byte(op, u"PostProcessChannel") = 1, runs(p, op, kStep, 0);
            const bool other_channel = byte(op, u"CurrentState") == 1;
            byte(op, u"PostProcessChannel") = 0, byte(op, u"CurrentState") = 0, in(*p.info, u"WorldPostProcessChain") = in(*p.state.engine, u"DefaultPostProcess") = nullptr, runs(p, op, kStep, 0);
            const bool nothing = byte(op, u"CurrentState") == 1;
            text(*p.state.engine, u"DefaultPostProcessName") = u"Some.Picture";
            Expect(other_channel && nothing && fails([&] { runs(p, op, kStep, 0); }, "usual picture"), "if there is one");
            slot_of(op, u"PostProcesses", 1) = nullptr, byte(op, u"CurrentState") = 0, runs(p, op, kStep, 2);
            Expect(byte(op, u"CurrentState") == 1 && shows(one, world_own), "no picture changes nothing");

            constexpr uint32_t kAnother = 0x82A5B190;
            ScriptObject &more_of = step(u"SHGame.Step_Picture", 2), &c = picture();
            Inside(machine, more_of, u"PostProcess").Get<ScriptObject*>(u"PostProcess") = &c, Inside(machine, more_of, u"PostProcess").Get<int32_t>(u"Priority") = 4;
            runs(p, more_of, kAnother, 0);
            bool above = false;
            for (int32_t i = 0; i < list(*one.pictures, u"DesiredState").count; i++)
                above |= at(*one.pictures, u"DesiredState", i).Get<ScriptObject*>(u"ProcessChain") == &c && at(*one.pictures, u"DesiredState", i).Get<int32_t>(u"Priority") == 5;
            Expect(above && shows(one, world_own) && in(more_of, u"ActivatedPostProcess") == &c && byte(more_of, u"CurrentState") == 0, "one with a place of its own lies over the others");
            runs(p, more_of, kAnother, 1);
            Expect(!shows(one, c) && shows(one, world_own) && !in(more_of, u"ActivatedPostProcess"), "until it is taken away");
            Inside(machine, more_of, u"PostProcess").Get<ScriptObject*>(u"PostProcess") = nullptr, runs(p, more_of, kAnother, 1);
            const bool gone = byte(more_of, u"CurrentState") == 1;
            byte(more_of, u"CurrentState") = 0, runs(p, more_of, kAnother, 0);
            Expect(gone && byte(more_of, u"CurrentState") == 1, "there has to be one");
        }

        // ---- What hangs on what ----

        void Hanging()
        {
            constexpr uint32_t kStep = 0x82C0C620;
            Holder h = holder();
            Person& p = world_of(h);
            ScriptObject &op = step(u"SHGame.Step_Socket", 2), &box = post(p, 100, 0), &other = post(p, 200, 0), &leaving = post(p, 300, 0);
            Expect(runs(p, op, kStep) == -1, "nothing to hang something on");
            in(op, u"m_Target") = p.mind, in(*p.mind, u"Pawn") = p.person, named(op, u"m_Socket") = name(u"LeftHand");
            put(*p.person, u"Components", &make(u"Engine.SkeletalMeshComponent")), put(*p.person, u"Components", p.mesh), put(*p.person, u"Components", &make(u"Engine.CylinderComponent"));
            p.state.skeletons[h.skin].bones = { name(u"root"), name(u"LeftHand") }, yes(*p.mesh, u"bAttached") = true, in(*p.mesh, u"Owner") = p.person;
            for (ScriptObject* one : { static_cast<ScriptObject*>(nullptr), &box, &leaving, &make(u"Engine.Object") })
                put(op, u"m_Actors", one);
            yes(leaving, u"bDeleteMe") = true;
            const int32_t hung = runs(p, op, kStep);
            Expect(hung == 0 && in(box, u"Base") == p.person && in(box, u"BaseSkelComponent") == p.mesh && named(box, u"BaseBoneName") == name(u"LeftHand") && !in(leaving, u"Base") && !in(other, u"Base"), "actors hang on a point of somebody's mesh");
            in(box, u"Base") = &other;
            Expect(runs(p, op, kStep, 1) == 0 && in(box, u"Base") == &other, "what hangs on something else stays there");
            in(box, u"Base") = nullptr, runs(p, op, kStep), runs(p, op, kStep, 1);
            Expect(!in(box, u"Base") && !in(box, u"BaseSkelComponent"), "the others can be taken off");
            named(op, u"m_Socket") = name(u"Nose");
            Expect(runs(p, op, kStep) == 0 && !in(box, u"Base"), "without the point nothing happens");
            in(*p.mind, u"Pawn") = nullptr;
            Expect(runs(p, op, kStep) == -1, "nor without a person");
        }

        void Events()
        {
            constexpr uint32_t kStep = 0x826E2060;
            Holder h = holder();
            Person& p = world_of(h);
            ScriptObject &op = step(u"SHGame.Step_Events"), &graph = make(u"Engine.Sequence"), &event = make(u"Engine.SequenceEvent"), &box = post(p, 100, 0);
            Expect(fails([&] { runs(p, op, kStep); }, "without a link"), "there has to be a link for events");
            const Members link = more(op, u"EventLinks");
            ResizeArray(link.ElementOf(u"LinkedEvents"), link.Get<ScriptArray>(u"LinkedEvents"), 3);
            ScriptObject** const events = reinterpret_cast<ScriptObject**>(link.Get<ScriptArray>(u"LinkedEvents").data);
            events[0] = events[2] = &event, in(op, u"ParentSequence") = &graph, count(event, u"MaxTriggerCount") = 7;
            runs(p, op, kStep);
            Expect(list(graph, u"SequenceObjects").count == 0, "nobody waits for them");
            in(*p.mind, u"Pawn") = p.person, linked(op, u"Attachee", p.mind), linked(op, u"Attachee", p.person), linked(op, u"Attachee", &box), linked(op, u"Other", &post(p, 200, 0)), linked(op, u"Attachee", &make(u"Engine.Object"));
            runs(p, op, kStep);
            const bool two = list(graph, u"SequenceObjects").count == 2 && list(event, u"DuplicateEvts").count == 2 && list(*p.person, u"GeneratedEvents").count == 1 && list(box, u"GeneratedEvents").count == 1 && list(*p.mind, u"GeneratedEvents").count == 0;
            ScriptObject* const copy = two ? slot_of(*p.person, u"GeneratedEvents") : nullptr;
            Expect(two && copy != &event && in(*copy, u"Originator") == p.person && in(*copy, u"ParentSequence") == &graph && count(*copy, u"MaxTriggerCount") == 7 && copy->type == event.type &&
                       in(*slot_of(box, u"GeneratedEvents"), u"Originator") == &box,
                   "an event waits at each actor, as a copy of its own; a person stands for their controller");
            Expect(two && copy->path.find(u"SequenceEvent_AttachDup") != std::u16string::npos, "whose name says so");
            yes(op, u"bPreferController") = true;
            runs(p, op, kStep);
            Expect(list(*p.mind, u"GeneratedEvents").count == 1 && list(*p.person, u"GeneratedEvents").count == 1 && list(box, u"GeneratedEvents").count == 2, "or the other way round");
        }

        void Before()
        {
            constexpr uint32_t kStep = 0x82C0FFD0;
            Holder h = holder();
            Person& p = world_of(h);
            ScriptObject &op = step(u"SHGame.Step_Before"), &box = post(p, 500, 500), &player = make(u"SHGame.SHPlayerController"), &camera = make(u"SHGame.SHPlayerCamera");
            at(op, u"OutputLinks", 0).Get<std::u16string>(u"LinkDesc") = u"Finished", at(op, u"OutputLinks", 1).Get<std::u16string>(u"LinkDesc") = u"Failed";
            in(op, u"Target") = &box, in(op, u"Player") = &player, real(op, u"DistanceFromPlayer") = 200, real(op, u"HeightOffset") = 8;
            in(player, u"Pawn") = p.person;
            Expect(runs(p, op, kStep) == -1, "a player without a view");
            in(player, u"PlayerCamera") = &camera, in(player, u"Player") = &make(u"Engine.LocalPlayer");
            Expect(runs(p, op, kStep) == -1 && vector(box, u"Location").x == 500, "nor without somebody who plays");
            in(*in(player, u"Player"), u"Actor") = &player, Field<Rotator>(machine, camera, u"Rotation") = { -5000, 16384, 0 };
            const float high = vector(*p.person, u"Location").z;
            const int32_t fired = runs(p, op, kStep);
            const Rotator turned = Field<Rotator>(machine, box, u"Rotation");
            Expect(fired == 0 && Near(vector(box, u"Location"), { 0, 200, high + 8 }, 0.1f) && std::abs(turned.yaw + 16384) < 3 && turned.pitch == 0, "something stands before the player and looks back");
            post(p, 0, 300), real(op, u"DistanceFromPlayer") = 300;
            blocks(box, true);
            Expect(runs(p, op, kStep) == 1 && std::abs(vector(box, u"Location").y - 200) < 1, "if there is room");
            in(player, u"Pawn") = nullptr;
            Expect(runs(p, op, kStep) == 1, "and if the player has a body");
            in(op, u"Target") = nullptr;
            Expect(runs(p, op, kStep) == -1, "nothing");

            ScriptObject &aim = step(u"SHGame.Step_Camera"), &other = post(p, 0, 900);
            in(aim, u"CameraTarget") = &other;
            runs(p, aim, 0x826DDA08);
            const bool none = !in(aim, u"CameraTarget");
            linked(aim, u"Target", &other), linked(aim, u"Cam Target", &make(u"Engine.Object")), linked(aim, u"Cam Target", &box), linked(aim, u"Cam Target", &other);
            runs(p, aim, 0x826DDA08);
            Expect(none && in(aim, u"CameraTarget") == &box, "the camera looks at the first actor of its link");
        }

        // ---- What people carry ----

        auto removable(ScriptObject& weapon) -> bool& { return Inside(machine, *in(weapon, u"m_WeaponSpec"), u"m_10Basic").Get<bool>(u"m_Removable"); }
        auto carried(Holder& h, const char16_t* id) { return PlaceInBag(machine, *h.bag, id) != -1; }

        void Taking()
        {
            Holder h = holder();
            Person& p = h.p();
            in(*p.person, u"m_InventoryManager") = h.bag, yes(*h.bag, u"m_InformController") = false;
            ScriptObject &op = step(u"SHGame.Step_Thing"), &axe = weapon(u"axe"), &pipe = weapon(u"pipe"), &shells = cartridges(u"shells", 2);
            stow(h, axe), stow(h, shells, 5), stow(h, pipe), removable(axe) = true;
            text(op, u"m_ItemID") = u"shells";
            Expect(runs(p, op, 0x82BFD2E8) == -1 && slots(h) == 3, "nobody to take something from");
            in(op, u"m_Pawn") = p.mind, in(*p.mind, u"Pawn") = p.person;
            Expect(runs(p, op, 0x82BFD2E8) == 0 && slots(h) == 3 && slot(h, 1).Get<int32_t>(u"m_Amount") == 4, "one of several is taken");
            yes(op, u"m_RemoveAll") = true;
            Expect(runs(p, op, 0x82BFD2E8) == 0 && slots(h) == 2 && runs(p, op, 0x82BFD2E8) == 1, "or all; then there is nothing");
            text(op, u"m_ItemID") = u"pipe";
            const bool stays = runs(p, op, 0x82BFD2E8) == 1 && slots(h) == 2;
            text(op, u"m_ItemID") = u"axe";
            Expect(stays && runs(p, op, 0x82BFD2E8) == 0 && !carried(h, u"axe"), "some weapons cannot be taken away");

            stow(h, axe), stow(h, shells, 5), stow(h, axe, 2);
            put(op, u"m_Classes", kind(u"SHGame.SHInventory_Ammo"));
            Expect(runs(p, op, 0x82BFD450) == 0 && !carried(h, u"shells") && carried(h, u"axe"), "all things of a kind");
            stow(h, shells, 5), slot_of(op, u"m_Classes") = kind(u"SHGame.SHInventory_Weapon");
            Expect(runs(p, op, 0x82BFD450) == 0 && carried(h, u"shells") && !carried(h, u"axe") && carried(h, u"pipe"), "but not those that cannot be taken");
            stow(h, axe), slot_of(op, u"m_Classes") = nullptr;
            Expect(runs(p, op, 0x82BFD450) == 0 && slots(h) == 1 && carried(h, u"pipe"), "or of every kind");
            in(op, u"m_Pawn") = nullptr;
            Expect(runs(p, op, 0x82BFD450) == 0, "nobody has nothing");
        }

        void Giving()
        {
            constexpr uint32_t kStep = 0x82BFBD20;
            Holder h = holder();
            Person& p = world_of(h);
            in(*p.person, u"m_InventoryManager") = h.bag, yes(*h.bag, u"m_InformController") = false;
            ScriptObject &skin = shape_with({}), &nothing = step(u"SHGame.SeqAct_AddInventory"), &all = *(p.state.surfaces = &make(u"SHGame.SHSemanticMaterial2Manager"));
            put(*(in(all, u"m_DefMaterialStandard") = &make(u"SHGame.SHSemanticMaterial2_Standard")), u"m_Definitions", &make(u"SHGame.SHSemanticMaterial2Def_Standard"));
            const auto [definition, spec] = complete(u"handle", skin);
            in(nothing, u"m_Pawn") = p.person;
            Expect(runs(p, nothing, kStep) == 0 && slots(h) == 0, "a step that gives nothing in particular");
            const auto gives = [&, d = definition](const char16_t* cls, const char16_t* what, ScriptObject* part) -> ScriptObject& {
                ScriptObject& op = step(cls);
                const Members asked = Inside(machine, op, u"m_Data");
                asked.Get<ScriptObject*>(u"m_ItemDef") = d, in(op, u"m_Pawn") = p.person;
                if (what)
                    asked.Get<ScriptObject*>(what) = part;
                return op;
            };
            const auto last = [&] { return slot(h, slots(h) - 1).Get<ScriptObject*>(u"m_Item"); };
            const auto is = [&](ScriptObject* o, const char16_t* cls) { return o && o->type->id == program.Find(cls); };

            ScriptObject &club = gives(u"SHGame.SeqAct_AddInventory_Weapon", u"m_WeaponSpec", spec), &puzzle = gives(u"SHGame.SeqAct_AddInventory_Puzzle", nullptr, nullptr);
            Expect(fails([&] { runs(p, club, kStep); }, "missing"), "a weapon is of some class");
            Inside(machine, club, u"m_Data").Get<ScriptObject*>(u"m_WeaponClass") = kind(u"SHGame.SHInventory_Weapon"), in(club, u"m_Pawn") = nullptr;
            const bool nobody = runs(p, club, kStep) == 0 && slots(h) == 0;
            in(club, u"m_Pawn") = p.person;
            Expect(nobody && runs(p, club, kStep) == 0 && slots(h) == 1 && is(last(), u"SHGame.SHInventory_Weapon") && in(*last(), u"m_WeaponSpec") == spec && in(*last(), u"m_Owner") == p.person && !in(*last(), u"m_Creater"), "somebody gets a weapon");
            in(*p.person, u"m_InventoryController") = h.hands;
            ResizeArray(ElementOf(machine, *h.bag, u"m_Slots"), list(*h.bag, u"m_Slots"), 0);
            const bool free = runs(p, club, kStep) == 0 && slots(h) == 1;
            ResizeArray(ElementOf(machine, *h.bag, u"m_Slots"), list(*h.bag, u"m_Slots"), 0);
            hand(h, 0).Get<ScriptObject*>(u"m_Weapon") = &weapon(u"axe");
            const bool full = runs(p, club, kStep) == 0 && slots(h) == 0;
            Inside(machine, *definition, u"m_Data").Get<ScriptName>(u"m_LinkSocket") = name(u"Belt");
            Expect(free && full && runs(p, club, kStep) == 0 && slots(h) == 1, "with something in the hand only what can hang on the body");
            hand(h, 0).Get<ScriptObject*>(u"m_Weapon") = nullptr;

            yes(puzzle, u"m_Ignore") = true;
            const bool had = runs(p, puzzle, kStep) == 0 && slots(h) == 1;
            Inside(machine, *definition, u"m_Data").Get<std::u16string>(u"m_ID") = u"key"; // the weapon, too
            yes(puzzle, u"m_Ignore") = false;
            const bool more_of = runs(p, puzzle, kStep) == 0 && slots(h) == 2 && is(last(), u"SHGame.SHInventory_Puzzle");
            ResizeArray(ElementOf(machine, *h.bag, u"m_Slots"), list(*h.bag, u"m_Slots"), 0), yes(puzzle, u"m_Ignore") = true;
            Expect(had && more_of && runs(p, puzzle, kStep) == 0 && slots(h) == 1, "or only what they do not have");

            ScriptObject &kit = make(u"SHGame.MedikitDefinition"), &heals = gives(u"SHGame.SeqAct_AddInventory_Medikit", u"m_MedikitDef", &kit), &lamp = gives(u"SHGame.SeqAct_AddInventory_Gadget", nullptr, nullptr);
            const bool useless = runs(p, heals, kStep) == 0 && slots(h) == 1;
            count(kit, u"m_ModHealth") = 5;
            Expect(useless && runs(p, heals, kStep) == 0 && slots(h) == 2 && is(last(), u"SHGame.SHInventory_Medikit") && in(*last(), u"m_MedikitDef") == &kit, "medicine");
            const bool of_no_kind = runs(p, lamp, kStep) == 0 && slots(h) == 2;
            Inside(machine, lamp, u"m_Data").Get<ScriptObject*>(u"m_GadgetClass") = kind(u"SHGame.SHInventory_Gadget");
            Expect(of_no_kind && runs(p, lamp, kStep) == 0 && slots(h) == 3 && is(last(), u"SHGame.SHInventory_Gadget"), "gadgets");
            ScriptObject &shells = make(u"SHGame.AmmoDefinition"), &box = gives(u"SHGame.SeqAct_AddInventory_Ammo", u"m_AmmoDef", &shells);
            count(shells, u"m_ShellsNum") = 12, byte(shells, u"m_GunType") = 2;
            for (int32_t i = 0; i < 3; i++)
                more(*h.bag, u"m_GunTypeAmmo");
            at(*h.bag, u"m_GunTypeAmmo", 2).Get<ScriptObject*>(u"m_ItemDef") = definition, at(*h.bag, u"m_GunTypeAmmo", 2).Get<ScriptObject*>(u"m_AmmoDef") = &shells;
            Expect(runs(p, box, kStep) == 0 && is(last(), u"SHGame.SHInventory_Ammo"), "cartridges");
        }

        void PuttingDown()
        {
            constexpr uint32_t kStep = 0x82BFD0A8;
            Holder h = holder();
            Person& p = world_of(h);
            in(*p.person, u"m_InventoryManager") = h.bag, yes(*h.bag, u"m_InformController") = false;
            ScriptObject &op = step(u"SHGame.Step_PutDown"), &axe = found_thing(u"axe"), &pipe = found_thing(u"pipe"), &club = found_thing(u"club"), &there = post(p, 300, 50);
            stow(h, axe), stow(h, pipe), stow(h, club);
            const auto lies = [&](ScriptObject& item, const Vector& where, int32_t yaw, bool free) {
                ScriptObject* const pickup = in(item, u"m_Owner");
                return pickup && pickup->type->id == program.Find(u"SHGame.SHPickup") && Near(vector(*pickup, u"Location"), where, 0.05f) && std::abs(Field<Rotator>(machine, *pickup, u"Rotation").yaw - yaw) < 2 && yes(*pickup, u"m_Dynamic") == free &&
                       yes(*in(item, u"m_Mesh"), u"bNotifyRigidBodyCollision") == free;
            };
            in(*p.person, u"m_InventoryController") = h.hands;
            Expect(runs(p, op, kStep) == 0 && slots(h) == 3, "nobody puts anything down");
            in(op, u"m_Pawn") = p.person, yes(op, u"m_DropCurrent") = true;
            Expect(runs(p, op, kStep) == 0 && slots(h) == 3, "nor an empty hand");
            hand(h, 0).Get<ScriptObject*>(u"m_Item") = &axe, count(axe, u"m_AttachPointIndex") = 0, put_at(axe, { 60, 0, 60 }, { 0, 4000, 0 }), Field<Rotator>(machine, *p.person, u"Rotation") = { 4000, 8192, 0 };
            yes(op, u"m_DropCurrent") = false;
            const bool keeps = runs(p, op, kStep) == 0 && slots(h) == 3;
            yes(op, u"m_DropCurrent") = true, in(*h.bag, u"m_Hidden") = nullptr;
            Expect(keeps && runs(p, op, kStep) == 0 && slots(h) == 2 && !hand(h, 0).Get<ScriptObject*>(u"m_Item") && lies(axe, { 60, 0, 60 }, 4000, true), "what is in the hand falls where it is");
            const Vector own = vector(*p.person, u"Location");
            stow(h, axe), hand(h, 0).Get<ScriptObject*>(u"m_Item") = &axe, in(*h.bag, u"m_Hidden") = &pipe;
            Expect(runs(p, op, kStep) == 0 && slots(h) == 1 && lies(pipe, { own.x + 52.454f, own.y + 52.454f, own.z + 29.95f }, 0, true), "and what was put away for it before the person");
            hand(h, 0).Get<ScriptObject*>(u"m_Item") = nullptr, stow(h, axe), Field<Rotator>(machine, there, u"Rotation") = { 0, 500, 0 };
            ScriptObject& elsewhere = post(p, 300, -200);
            for (const auto& [id, where, free] : { std::tuple{ u"none", &there, false }, { u"CLUB", static_cast<ScriptObject*>(nullptr), false }, { u"CLUB", &there, false }, { u"axe", &elsewhere, true } })
            {
                const Members one = more(op, u"m_RecList");
                one.Get<std::u16string>(u"m_ItemID") = id, one.Get<ScriptObject*>(u"m_Proxy") = where, one.Get<bool>(u"m_Dynamic") = free;
            }
            Expect(runs(p, op, kStep) == 0 && slots(h) == 0 && lies(club, vector(there, u"Location"), 500, false) && lies(axe, vector(elsewhere, u"Location"), 0, true), "others go where the step says");
            in(*p.person, u"m_InventoryController") = nullptr, stow(h, axe);
            Expect(runs(p, op, kStep) == 0 && slots(h) == 1, "nobody without hands puts anything down");
        }

        void Counting()
        {
            Holder h = holder();
            Person& p = h.p();
            in(*p.person, u"m_InventoryManager") = h.bag;
            ScriptObject &op = step(u"SHGame.Step_Thing"), &gun = weapon(u"gun", true), &club = weapon(u"club"), &two = cartridges(u"two", 2), &three = cartridges(u"three", 3);
            stow(h, gun), stow(h, two, 4), stow(h, club), stow(h, three, 9), stow(h, two, 1);
            count(gun, u"m_Ammo") = 6, count(club, u"m_Ammo") = 30, count(op, u"m_Ammo") = 5, byte(op, u"m_GunType") = 2;
            Expect(runs(p, op, 0x82BFC858) == -1 && count(op, u"m_Ammo") == 0, "nobody's cartridges");
            in(op, u"m_Target") = p.person;
            Expect(runs(p, op, 0x82BFC858) == 0 && count(op, u"m_Ammo") == 11, "those in the bag, and in the gun that they are for");
            byte(op, u"m_GunType") = 3;
            Expect(runs(p, op, 0x82BFC858) == 0 && count(op, u"m_Ammo") == 9, "of one kind");
            in(*p.person, u"m_InventoryManager") = nullptr;
            Expect(fails([&] { runs(p, op, 0x82BFC858); }, "missing"), "in a bag");

            for (const char16_t* one : { u"RightHand", u"LeftHand", u"Jaw" })
                more(*p.person, u"m_ItemsAttachement").Get<ScriptName>(u"m_Socket") = name(one);
            in(*p.person, u"m_InventoryController") = h.hands, hand(h, 0).Get<ScriptObject*>(u"m_Item") = &gun, hand(h, 1).Get<ScriptObject*>(u"m_Item") = &club;
            text(op, u"m_ItemID") = u"before";
            const bool nobody = runs(p, op, 0x82BFC950) == 0 && text(op, u"m_ItemID").empty();
            in(op, u"m_Pawn") = p.person;
            const bool right = runs(p, op, 0x82BFC950) == 0 && text(op, u"m_ItemID") == u"gun";
            byte(op, u"m_ItemAPoint") = 1;
            const bool left = runs(p, op, 0x82BFC950) == 0 && text(op, u"m_ItemID") == u"club";
            byte(op, u"m_ItemAPoint") = 2;
            const bool jaw = runs(p, op, 0x82BFC950) == 0 && text(op, u"m_ItemID").empty();
            byte(op, u"m_ItemAPoint") = 4;
            const bool special = runs(p, op, 0x82BFC950) == 0 && text(op, u"m_ItemID").empty();
            byte(op, u"m_ItemAPoint") = 0, hand(h, 0).Get<ScriptObject*>(u"m_Item") = nullptr, text(op, u"m_ItemID") = u"before";
            const bool empty = runs(p, op, 0x82BFC950) == 0 && text(op, u"m_ItemID").empty();
            in(*p.person, u"m_InventoryController") = nullptr;
            const bool handless = runs(p, op, 0x82BFC950) == 0 && text(op, u"m_ItemID").empty();
            byte(op, u"m_ItemAPoint") = 6;
            Expect(nobody && right && left && jaw && special && empty && handless && fails([&] { runs(p, op, 0x82BFC950); }, "a hand"), "what is in a hand has a name");
        }

        void Rooms()
        {
            constexpr uint32_t kStep = 0x82BFDCA0;
            Holder h = holder();
            Person& p = world_of(h);
            in(*p.person, u"m_InventoryManager") = h.bag;
            ScriptObject &op = step(u"SHGame.Step_Room"), &room = make(u"Engine.Volume"), &lies = make(u"SHGame.SHPickup"), &place = make(u"SHGame.SHPickupFactory"), &axe = weapon(u"axe"), &pipe = weapon(u"pipe"), &club = weapon(u"club");
            text_in(op, u"m_ItemID", u"nothing"), text_in(op, u"m_ItemID", u"AXE");
            Expect(runs(p, op, kStep) == 1, "no room");
            in(op, u"m_Volume") = &post(p, 100, 0);
            const bool no_room = runs(p, op, kStep) == 1;
            in(op, u"m_Volume") = &room;
            Expect(no_room && runs(p, op, kStep) == 1, "with nothing in it");
            in(lies, u"m_Item") = &axe, put(room, u"Touching", &lies);
            const bool there = runs(p, op, kStep) == 0;
            yes(lies, u"bDeleteMe") = true;
            const bool goes = runs(p, op, kStep) == 1;
            yes(lies, u"bDeleteMe") = false, in(lies, u"m_Item") = &pipe;
            Expect(there && goes && runs(p, op, kStep) == 1, "a thing lies there");
            in(place, u"m_ItemDef") = in(axe, u"m_Definition"), byte(place, u"m_State") = 2, put(room, u"Touching", &place), put(room, u"Touching", nullptr), put(room, u"Touching", &post(p, 200, 0));
            const bool shown = runs(p, op, kStep) == 0;
            byte(place, u"m_State") = 1;
            const bool not_yet = runs(p, op, kStep) == 1;
            byte(place, u"m_State") = 2, in(place, u"m_ItemDef") = in(club, u"m_Definition");
            Expect(shown && not_yet && runs(p, op, kStep) == 1, "or in its place");
            put(room, u"Touching", p.person), stow(h, axe), yes(op, u"m_CheckMonster") = true;
            const bool not_asked = runs(p, op, kStep) == 1;
            yes(op, u"m_CheckMonster") = false, yes(op, u"m_CheckPlayer") = true;
            const bool player = runs(p, op, kStep) == 0;
            in(*p.person, u"Controller") = nullptr;
            const bool other = runs(p, op, kStep) == 1;
            yes(op, u"m_CheckMonster") = true, yes(op, u"m_CheckPlayer") = false;
            Expect(not_asked && player && other && runs(p, op, kStep) == 0, "or somebody has it: the player, or somebody else");
            slot(h, 0).Get<ScriptObject*>(u"m_Item") = &pipe;
            Expect(runs(p, op, kStep) == 1, "if it is that one");
        }

        void Wearing()
        {
            constexpr uint32_t kStep = 0x82BFC1F8;
            Holder h = holder();
            Person& p = world_of(h);
            ScriptObject &op = step(u"SHGame.Step_Thing"), &axe = weapon(u"axe"), &basic = *Inside(machine, *in(axe, u"m_WeaponSpec"), u"m_10Basic").Get<ScriptObject*>(u"m_Definition");
            count(basic, u"m_Durability") = 90, Inside(machine, *in(axe, u"m_WeaponSpec"), u"m_10Basic").Get<float>(u"m_DurabilityCoef") = 0.5f, real(axe, u"m_Durability") = 100;
            in(axe, u"m_Owner") = p.person, count(op, u"m_DamageVal") = 10;
            Expect(runs(p, op, kStep) == -1, "nobody's weapon");
            in(op, u"m_Pawn") = p.person;
            Expect(runs(p, op, kStep) == 0, "nor an empty hand");
            hand(h, 1).Get<ScriptObject*>(u"m_Weapon") = &axe;
            runs(p, op, kStep);
            const bool other = real(axe, u"m_Durability") == 100;
            hand(h, 1).Get<ScriptObject*>(u"m_Weapon") = nullptr, hand(h, 0).Get<ScriptObject*>(u"m_Item") = hand(h, 0).Get<ScriptObject*>(u"m_Weapon") = &axe;
            runs(p, op, kStep);
            Expect(other && real(axe, u"m_Durability") == 90, "a weapon in the first hand wears off");
            count(op, u"m_DamagePct") = 40; // of 45
            runs(p, op, kStep);
            Expect(real(axe, u"m_Durability") == 72, "by a part of what it lasts");
            count(op, u"m_DamagePct") = 0, count(op, u"m_DamageVal") = 0;
            runs(p, op, kStep);
            const bool nothing = real(axe, u"m_Durability") == 72;
            count(op, u"m_DamageVal") = -5, runs(p, op, kStep);
            Expect(nothing && real(axe, u"m_Durability") == 72, "or not at all");
            count(op, u"m_DamagePct") = 1; // of 50 and a half: 0.505 and a half make 1
            count(basic, u"m_Durability") = 101, runs(p, op, kStep);
            Expect(real(axe, u"m_Durability") == 71, "of a whole number, as near as it gets"), real(axe, u"m_Durability") = 72, count(op, u"m_DamagePct") = 0;
            ScriptObject& game = *(in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo"));
            float* const factors = reinterpret_cast<float*>(game.data + game.type->by_name.at({ world.Names().Index(u"m_WeaponDurabilityMultiplier"), 0 })->offset);
            factors[0] = 1, factors[1] = 0.1f, factors[2] = 4, byte(game, u"SHGameDifficulty") = 1, count(op, u"m_DamageVal") = 7;
            runs(p, op, kStep); // 1, which the weapon itself makes 10
            Expect(real(axe, u"m_Durability") == 62, "how hard the game is counts");
            factors[1] = 0.25f, count(op, u"m_DamageVal") = 10, runs(p, op, kStep); // 2.5 and a half: 3, which the weapon makes 12
            Expect(real(axe, u"m_Durability") == 50, "to the nearest");
            const auto fired_last = [&] { count(op, u"m_DamageVal") = 400; return runs(p, op, kStep); };
            Expect(fired_last() == 0 && !hand(h, 0).Get<ScriptObject*>(u"m_Weapon"), "a weapon that breaks is no longer in the hand");
            hand(h, 0).Get<ScriptObject*>(u"m_Weapon") = &axe, real(axe, u"m_Durability") = 50;
            byte(game, u"SHGameDifficulty") = 4;
            Expect(fails([&] { runs(p, op, kStep); }, "a difficulty"), "as far as it is known");
        }

        // ---- People ----

        void Harm()
        {
            constexpr uint32_t kStep = 0x82C71CB0;
            Holder h = holder();
            Person& p = world_of(h);
            ScriptObject &op = step(u"SHGame.Step_Harm"), &attacker = thing(p, u"SHGame.SHPlayerPawn", { 0, 100, 42 }, 20, 40), &decides = make(u"Engine.PlayerController"), &input = told_of_harm(p);
            const Members harm = Inside(machine, op, u"DamageInfo");
            harm.Get<int32_t>(u"m_Damage") = 17, harm.Get<ScriptObject*>(u"m_Instigator") = &op, in(attacker, u"Controller") = &decides, in(decides, u"Pawn") = &attacker;
            const auto heard = [&] { return list(input, u"m_OtherRequests").count; };
            Expect(runs(p, op, kStep) == -1 && heard() == 0, "nobody is hurt");
            ScriptObject* const whom = in(*p.person, u"Controller");
            in(*whom, u"Pawn") = p.person, linked(op, u"Target", whom), linked(op, u"Target", &make(u"Engine.Object")), linked(op, u"Other", p.person);
            in(op, u"Instigator") = &decides, runs(p, op, kStep);
            Expect(heard() == 1 && harm_in(input, 0).Get<int32_t>(u"m_Damage") == 17 && harm_in(input, 0).Get<ScriptObject*>(u"m_Instigator") == &decides && harm.Get<ScriptObject*>(u"m_Instigator") == &op, "somebody is hurt by another person's controller");
            in(op, u"Instigator") = nullptr, runs(p, op, kStep);
            Expect(heard() == 2 && !harm_in(input, 1).Get<ScriptObject*>(u"m_Instigator"), "or by nobody");
        }

        void Looks()
        {
            Holder h = holder();
            Person& p = world_of(h);
            ScriptObject &op = step(u"SHGame.Step_Numbers"), &skin = make(u"Engine.MaterialInstanceConstant"), &plain = make(u"Engine.MaterialInterface"), &doll = thing(p, u"Engine.SkeletalMeshActor", { 100, 0, 42 }, 5, 30), &clothes = make(u"Engine.MaterialInstanceConstant"),
                         &under = make(u"Engine.MaterialInstanceConstant");
            in(op, u"NewTexture") = &make(u"Engine.Object"), named(op, u"ParamName") = name(u"Paint");
            for (const auto& [n, value] : { std::pair{ u"Wet", 0.5f }, { u"Cold", 2.0f } })
            {
                const Members one = more(op, u"Parameters");
                one.Get<ScriptName>(u"ParamName") = name(n), one.Get<float>(u"ScalarValue") = value;
            }
            ResizeArray(ElementOf(machine, *p.mesh, u"Materials"), list(*p.mesh, u"Materials"), 0);
            put(*p.mesh, u"Materials", nullptr), put(*p.mesh, u"Materials", &plain), put(*p.mesh, u"Materials", &skin);
            ScriptObject& mesh = *(in(doll, u"SkeletalMeshComponent") = &make(u"Engine.SkeletalMeshComponent"));
            put(mesh, u"Materials", &clothes);
            ScriptObject& player = make(u"SHGame.SHPlayerController");
            in(player, u"Pawn") = p.person;
            for (ScriptObject* one : { static_cast<ScriptObject*>(nullptr), &player, &doll, &post(p, 200, 0) })
                put(op, u"Targets", one);
            const auto has = [&](ScriptObject& material, const char16_t* n) {
                for (int32_t i = 0; i < list(material, u"ScalarParameterValues").count; i++)
                    if (const Members v = at(material, u"ScalarParameterValues", i); v.Get<ScriptName>(u"ParameterName") == name(n))
                        return v.Get<float>(u"ParameterValue");
                return -1.0f;
            };
            runs(p, op, 0x82C0E5D8);
            Expect(has(skin, u"Wet") == 0.5f && has(skin, u"Cold") == 2.0f && has(clothes, u"Wet") == -1, "the materials of people have numbers");
            put(*(in(mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh")), u"Materials", &under), runs(p, op, 0x82C0E5D8);
            Expect(has(clothes, u"Wet") == 0.5f && has(under, u"Cold") == 2.0f, "and those of dolls, with a shape");
            runs(p, op, 0x82C0E860);
            const auto painted = [&](ScriptObject& material) { return list(material, u"TextureParameterValues").count == 1 && at(material, u"TextureParameterValues", 0).Get<ScriptObject*>(u"ParameterValue") == in(op, u"NewTexture") &&
                                                                    at(material, u"TextureParameterValues", 0).Get<ScriptName>(u"ParameterName") == name(u"Paint"); };
            Expect(painted(skin) && !painted(clothes), "pictures are only for people");
        }

        void Light()
        {
            constexpr uint32_t kStep = 0x82C0D110;
            Holder h = holder();
            Person& p = world_of(h);
            ScriptObject &op = step(u"SHGame.Step_Light", 2), &light = *(in(*p.person, u"LightEnvironment") = &make(u"Engine.DynamicLightEnvironmentComponent"));
            const Members own = Inside(machine, op, u"UserSettings");
            put(op, u"Targets", &post(p, 100, 0)), put(op, u"Targets", p.person), yes(op, u"Enabled") = true;
            real(light, u"LightDistance") = 3, real(light, u"ShadowDistance") = 4, yes(light, u"bDynamic") = true, yes(light, u"bCastShadows") = true;
            runs(p, op, kStep);
            Expect(yes(light, u"bEnabled") && real(light, u"LightDistance") == 3 && yes(light, u"bCastShadows") && yes(light, u"bDynamic"), "the light around a person goes on");
            own.Get<float>(u"LightDistance") = 12, own.Get<bool>(u"bSynthesizeSHLight") = own.Get<bool>(u"bDynamic") = true, own.Get<std::array<float, 4>>(u"AmbientGlow") = { 1, 2, 3, 4 }, yes(op, u"Enabled") = false;
            runs(p, op, kStep);
            Expect(!yes(light, u"bEnabled") && real(light, u"LightDistance") == 12 && real(light, u"ShadowDistance") == 4 && yes(light, u"bSynthesizeSHLight") && yes(light, u"bCastShadows") &&
                       Field<std::array<float, 4>>(machine, light, u"AmbientGlow") == std::array<float, 4>{ 1, 2, 3, 4 },
                   "and off, and takes over what is not as usual");
            put(op, u"Targets", nullptr), put(op, u"Targets", &make(u"Engine.Object"));
            Expect(!yes(light, u"bDynamic"), "one of them from the step's class, as in the original");
            Expect(fails([&] { runs(p, op, kStep, 1); }, "as it was at first"), "how it was at first is not known yet");
            in(*p.person, u"LightEnvironment") = nullptr;
            Expect(fails([&] { runs(p, op, kStep); }, "missing"), "everybody has one");
        }

        // ---- Values ----

        void Values()
        {
            Holder h = holder();
            Person& p = h.p();
            ScriptObject &op = step(u"SHGame.Step_Value"), &back = step(u"SHGame.Step_Value"), &game = make(u"SHGame.SHGameInfo");
            constexpr uint32_t kStore = 0x82A5CAE0, kRetrieve = 0x82A5C9A8;
            in(*p.info, u"Game") = nullptr;
            named(op, u"VariableName") = named(back, u"VariableName") = name(u"Key"), text(op, u"StringData") = u"words", real(op, u"FloatData") = 1.5f, count(op, u"IntData") = 3, yes(op, u"BoolData") = true, in(op, u"ObjectData") = &game;
            const bool nowhere = runs(p, op, kStore) == -1 && runs(p, back, kRetrieve) == 1;
            in(*p.info, u"Game") = &game;
            Expect(nowhere && runs(p, back, kRetrieve) == 1, "a value that nobody has stored");
            named(op, u"VariableName") = name(u"Other"), runs(p, op, kStore), named(op, u"VariableName") = name(u"Key");
            Expect(runs(p, op, kStore) == -1 && runs(p, back, kRetrieve) == 0 && text(back, u"StringData") == u"words" && real(back, u"FloatData") == 1.5f && count(back, u"IntData") == 3 && yes(back, u"BoolData") && in(back, u"ObjectData") == &game,
                   "a stored one comes back");
            count(op, u"IntData") = 8, runs(p, op, kStore), runs(p, back, kRetrieve);
            Expect(count(back, u"IntData") == 8 && list(game, u"StoredKismetVariables").count == 2, "the last one of a name");
        }

        void Changes()
        {
            Holder h = holder();
            Person& p = h.p();
            ScriptObject& op = step(u"SHGame.Step_Change");
            const auto change = [&](const char16_t* n, const char16_t* value, bool on = true) {
                const Members one = more(op, u"Properties");
                one.Get<ScriptName>(u"PropertyName") = name(n), one.Get<std::u16string>(u"PropertyValue") = value, one.Get<bool>(u"bModifyProperty") = on;
            };
            put(op, u"Targets", nullptr), put(op, u"Targets", p.mind), in(*p.mind, u"Pawn") = p.person;
            const float step_height = real(*p.person, u"MaxStepHeight");
            runs(p, op, 0x82953410);
            change(u"GroundSpeed", u"250"), change(u"MaxStepHeight", u"5", false), change(u"Location", u"(X=1,Y=2,Z=3)");
            runs(p, op, 0x82953410);
            Expect(real(*p.person, u"GroundSpeed") == 250 && real(*p.person, u"MaxStepHeight") == step_height, "what a controller does not have, their person has");
            Expect(list(op, u"Targets").count == 3 && vector(*p.mind, u"Location") == Vector{ 1, 2, 3 } && vector(*p.person, u"Location") == Vector{ 1, 2, 3 }, "who then gets everything");
        }

        void Kept() // what the game keeps for the whole level
        {
            constexpr uint32_t kSaved = 0x82C0FBD0, kWind = 0x82C0E568, kForget = 0x82C12020, kPuddles = 0x82C12120;
            Holder h = holder();
            Person& p = world_of(h);
            ScriptObject& plain = step(u"SHGame.Step_Value");
            Expect(runs(p, plain, kSaved) == 0, "a level that begins anew");
            p.state.game_was_loaded = true;
            const bool loaded = runs(p, plain, kSaved) == 1;
            p.state.chapter_was_chosen = true;
            Expect(loaded && runs(p, plain, kSaved) == 0, "or goes on from a saved game, unless a chapter was chosen");

            ScriptObject &wind = step(u"SHGame.Step_Wind"), &game = make(u"SHGame.SHGameInfo"), &effects = make(u"SHGame.GameEffects");
            in(*p.info, u"Game") = &game, real(wind, u"WindStrength") = 0.75f;
            Expect(fails([&] { runs(p, wind, kWind); }, "without its effects"), "the wind needs the game's effects");
            in(game, u"SHSpecialEffects") = &effects, more(effects, u"GlobalParameterValues"), more(effects, u"GlobalParameterValues");
            Expect(fails([&] { runs(p, wind, kWind); }, "for all materials"), "and their numbers");
            using Four = std::array<float, 4>;
            more(effects, u"GlobalParameterValues").Get<Four>(u"Data") = { 5, 6, 7, 8 };
            Expect(runs(p, wind, kWind) == 0 && real(effects, u"DefaultWindStrength") == 0.75f && at(effects, u"GlobalParameterValues", 2).Get<Four>(u"Data") == Four{ 0, 0, 0, 0.75f } &&
                       at(effects, u"GlobalParameterValues", 1).Get<Four>(u"Data") == Four{},
                   "how strong it usually is");

            ScriptObject &forget = step(u"SHGame.Step_Value"), &wet = step(u"SHGame.Step_Puddles", 2), &traces = make(u"SHGame.Traces");
            Expect(runs(p, forget, kForget) == -1 && runs(p, wet, kPuddles) == -1, "nobody keeps traces of feet");
            p.state.foot_steps = &traces;
            for (int32_t i = 1; i <= 5; i++)
            {
                const Members trace = more(traces, u"m_FootStepRecords");
                trace.Get<ScriptObject*>(u"m_Mesh") = i == 1 || i == 3 || i == 5 ? p.mesh : nullptr, trace.Get<int32_t>(u"m_Steps") = i;
            }
            const auto left = [&] {
                std::string all;
                for (int32_t i = 0; i < list(traces, u"m_FootStepRecords").count; i++)
                    all += char('0' + at(traces, u"m_FootStepRecords", i).Get<int32_t>(u"m_Steps"));
                return all;
            };
            put(forget, u"Targets", nullptr), put(forget, u"Targets", &post(p, 100, 0));
            Expect(runs(p, forget, kForget) == 0 && left() == "12345", "traces of nobody");
            in(*p.mind, u"Pawn") = p.person, put(forget, u"Targets", p.mind);
            Expect(runs(p, forget, kForget) == 0 && left() == "42", "those of a person are forgotten, the last takes the place of each");

            const auto mark = [&](float x) -> ScriptObject& {
                ScriptObject& one = make(u"SHGame.MarkOnGround");
                ScriptObject& decal = *(in(one, u"Decal") = &make(u"Engine.DecalComponent"));
                real(decal, u"Width") = 100, real(decal, u"Height") = 60, vector(one, u"Location") = { x, 2, 3 }, real(one, u"DrawScale") = 1, vector(one, u"DrawScale3D") = { 1, 1, 1 };
                return one;
            };
            const auto asked = [&](ScriptObject* actor, float w, float height) {
                const Members one = more(wet, u"m_Data");
                one.Get<ScriptObject*>(u"m_Actor") = actor, one.Get<float>(u"m_ShrinkW") = w, one.Get<float>(u"m_ShrinkH") = height;
            };
            ScriptObject &a = mark(10), &b = mark(20), &c = mark(30), &leaving = mark(40);
            yes(leaving, u"bDeleteMe") = true;
            asked(nullptr, 0, 0), asked(&a, -10, 5), asked(&a, 0, 0), asked(&b, 50, 0), asked(&b, 0, -30), asked(&leaving, 0, 0), asked(&c, 0, 0);
            const auto puddle = [&](int32_t i) { return at(traces, u"m_Splashes", i); };
            const bool two = runs(p, wet, kPuddles, 0) == 0 && list(traces, u"m_Splashes").count == 2 && puddle(0).Get<ScriptObject*>(u"m_Decal") == in(a, u"Decal") && puddle(1).Get<ScriptObject*>(u"m_Decal") == in(c, u"Decal");
            Expect(two && puddle(0).Get<Vector>(u"m_Dim") == Vector{ 15, 40, 25 } && puddle(0).Get<float>(u"m_RemainingTime") == 1000000 && puddle(0).Get<int32_t>(u"m_Flags") == 1 &&
                       puddle(0).Get<Matrix>(u"m_Matrix").m[3][0] == 10 && puddle(1).Get<Vector>(u"m_Dim") == Vector{ 15, 50, 30 },
                   "feet splash on marks that stay large enough, each once");
            ResizeArray(ElementOf(machine, wet, u"m_Data"), list(wet, u"m_Data"), 0), asked(nullptr, 0, 0), asked(&b, 0, 0), asked(&a, 0, 0);
            Expect(runs(p, wet, kPuddles, 1) == 1 && list(traces, u"m_Splashes").count == 1 && puddle(0).Get<ScriptObject*>(u"m_Decal") == in(c, u"Decal"), "and no longer");
            in(b, u"Decal") = nullptr;
            Expect(runs(p, wet, kPuddles, 1) == 1 && fails([&] { runs(p, wet, kPuddles, 0); }, "missing"), "a mark without its picture");
        }

        void Quiet()
        {
            Holder h = holder();
            ScriptObject& op = step(u"SHGame.Step_Value");
            Expect(runs(h.p(), op, 0x82A5A168) == -1 && runs(h.p(), op, 0x82000000) == -2, "the console's own music is nothing here, and other steps are others'");
            Expect(told_targets == std::set<uint32_t>{ 0x82A5A168, 0x82A5AC00, 0x82A5B190, 0x82BFBD20, 0x82BFC1F8, 0x82BFC858, 0x82BFC950, 0x82BFD0A8, 0x82BFD2E8, 0x82BFD450, 0x82C0C620, 0x82C0D110, 0x82C0E568, 0x82C0FFD0, 0x82C12020, 0x82C12120, 0x82C71CB0, 0x826DDA08 }, "most steps tell their targets");
        }

        void Run() { OverTheScreen(), Hanging(), Events(), Before(), Taking(), Giving(), PuttingDown(), Counting(), Rooms(), Wearing(), Harm(), Looks(), Light(), Values(), Changes(), Kept(), Quiet(); }
    };
}

int main() { return RunTest<GameSteps>(); }
