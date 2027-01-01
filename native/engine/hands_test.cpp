// What people have in their hands and in the bag, with people and things made here (no game data). The comparison with the original is
// native/parity/script_test.cpp.

#include "hands_people.h"

namespace
{
    struct Hands : Holders
    {
        using Holders::Holders;

        // ---- The bag ----

        void Bag()
        {
            Holder h = holder();
            Person& p = h.p();
            ScriptObject &axe = weapon(u"Axe"), &pipe = weapon(u"pipe"), &second = weapon(u"Axe"), &like = weapon(u"Axe");
            stow(h, pipe), stow(h, axe);
            Expect(PlaceInBag(machine, *h.bag, u"aXE") == 1 && PlaceInBag(machine, *h.bag, u"PIPE") == 0 && PlaceInBag(machine, *h.bag, u"club") == -1, "a thing in a bag is found by its name");

            ScriptObject& lonely = make(u"SHGame.Bag");
            Expect(PutInBag(machine, p.state, nullptr, &axe) == -1 && PutInBag(machine, p.state, h.bag, nullptr) == -1 && PutInBag(machine, p.state, &lonely, &axe) == -1, "nothing comes into no bag");
            yes(*h.bag, u"m_InformController") = false, yes(*h.bag, u"m_Sorted") = true, count(second, u"m_Amount") = 3;
            Expect(PutInBag(machine, p.state, h.bag, &second) == 1 && slots(h) == 2 && slot(h, 1).Get<int32_t>(u"m_Amount") == 4 && slot(h, 1).Get<ScriptObject*>(u"m_Item") == &axe && !yes(*h.bag, u"m_Sorted") && in(second, u"m_Owner") == p.person,
                   "more of the same comes to the same");
            data(axe).Get<int32_t>(u"m_MaxAmount") = 6;
            PutInBag(machine, p.state, h.bag, &second);
            const bool full = slot(h, 1).Get<int32_t>(u"m_Amount") == 6;
            count(second, u"m_Amount") = -2;
            Expect(PutInBag(machine, p.state, h.bag, &second) == -1 && full && slot(h, 1).Get<int32_t>(u"m_Amount") == 6, "up to a number");
            data(axe).Get<int32_t>(u"m_MaxAmount") = 0, count(second, u"m_Amount") = 5000, PutInBag(machine, p.state, h.bag, &second);
            Expect(slot(h, 1).Get<int32_t>(u"m_Amount") == 999, "and 999 at the most");
            in(like, u"m_WeaponSpec") = &make(u"SHGame.WeaponSpec");
            ScriptObject &shells = cartridges(u"shells", 3), &odd = weapon(u"odd");
            in(odd, u"m_Definition") = in(axe, u"m_Definition");
            Expect(PutInBag(machine, p.state, h.bag, &like) == 2 && slots(h) == 3 && slot(h, 2).Get<ScriptObject*>(u"m_Item") == &like && slot(h, 2).Get<int32_t>(u"m_Amount") == 1 && PutInBag(machine, p.state, h.bag, &odd) == 3,
                   "another weapon of the same name is something else");
            stow(h, shells, 7), count(shells, u"m_Amount") = 2;
            Expect(PutInBag(machine, p.state, h.bag, &shells) == -1 && slot(h, 4).Get<int32_t>(u"m_Amount") == 9 && slots(h) == 5, "cartridges come to their like");
            ScriptObject &lamp = make(u"SHGame.SHInventory_GadgetFlashUV"), &bright = make(u"SHGame.SHInventory_WeaponFlashlight");
            Holder other = holder();
            yes(*other.bag, u"m_InformController") = false, stow(other, lamp);
            const bool gadget = PutInBag(machine, p.state, other.bag, &axe) >= 0;
            slot(other, 0).Get<ScriptObject*>(u"m_Item") = &bright;
            const bool torch = fails([&] { PutInBag(machine, p.state, other.bag, &axe); }, "a bright flashlight");
            slot(other, 0).Get<ScriptObject*>(u"m_Item") = nullptr;
            Expect(gadget && torch && fails([&] { PutInBag(machine, p.state, other.bag, &axe); }, "without something"), "a gadget may lie there, a lamp on a weapon not yet");
        }

        void Leaving()
        {
            Holder h = holder();
            Person& p = h.p();
            ScriptObject &axe = weapon(u"axe"), &pipe = weapon(u"pipe"), &club = weapon(u"club");
            stow(h, axe, 3), stow(h, pipe, 2), stow(h, club);
            yes(*h.bag, u"m_InformController") = false, in(*h.bag, u"m_Hidden") = &pipe, in(pipe, u"m_Owner") = p.person, count(axe, u"m_Amount") = 5;
            TakeOutOfBag(machine, p.state, *h.bag, 0, false);
            Expect(slot(h, 0).Get<int32_t>(u"m_Amount") == 2 && count(axe, u"m_Amount") == 1 && in(*h.bag, u"m_Hidden") == &pipe && slots(h) == 3, "one of several leaves the bag");
            TakeOutOfBag(machine, p.state, *h.bag, 1, true);
            Expect(slots(h) == 2 && slot(h, 1).Get<ScriptObject*>(u"m_Item") == &club && count(pipe, u"m_Amount") == 2 && !in(pipe, u"m_Owner") && !in(*h.bag, u"m_Hidden"), "or all of them");
            in(club, u"m_Owner") = p.person, TakeOutOfBag(machine, p.state, *h.bag, 1, false);
            Expect(slots(h) == 1 && !in(club, u"m_Owner"), "the last one is all of them");

            // The hands hear of it.
            fresh_cache(p), HoldAnimations(machine, p.state, u"club", 1);
            yes(*h.bag, u"m_InformController") = true, stow(h, club);
            TakeInHand(machine, p.state, *h.hands, 1, 1);
            const bool held = hangs(h, club) == u"LeftHand" && hand(h, 1).Get<ScriptObject*>(u"m_Weapon") == &club;
            const int32_t before = news(h);
            TakeOutOfBag(machine, p.state, *h.bag, 1, true);
            const bool gone = !hand(h, 1).Get<ScriptObject*>(u"m_Item") && !hand(h, 1).Get<ScriptObject*>(u"m_Weapon") && hangs(h, club).empty() && free(club) && holds(*p.state.animations, u"club") == -1 && count(club, u"m_AttachPointIndex") == -1;
            Expect(held && gone && news(h) == before + 1 && last_news(h).type->id == program.Find(u"SHGame.PawnActionWeaponChanged") && byte(last_news(h), u"m_Cause") == 7 && count(last_news(h), u"m_AttachIndex") == 1 && !in(last_news(h), u"m_Weapon") &&
                       !yes(last_news(h), u"m_ChangeGrasp"),
                   "what leaves the bag leaves the hand");
            yes(axe, u"m_InHolster") = true, TakeOutOfBag(machine, p.state, *h.bag, 0, true);
            Expect(news(h) == before + 1 && !yes(axe, u"m_InHolster"), "if it was in one");
        }

        void Cartridges()
        {
            Holder h = holder();
            Person& p = h.p();
            ScriptObject &two = cartridges(u"two", 2), &more_two = cartridges(u"more", 2), &three = cartridges(u"three", 3), &axe = weapon(u"axe");
            data(two).Get<int32_t>(u"m_MaxAmount") = data(more_two).Get<int32_t>(u"m_MaxAmount") = 10;
            stow(h, two, 4), stow(h, three, 5), stow(h, axe), stow(h, more_two, 8);
            const auto left = [&](int32_t a, int32_t b, int32_t c, int32_t d) {
                return slots(h) == 4 && slot(h, 0).Get<int32_t>(u"m_Amount") == a && slot(h, 1).Get<int32_t>(u"m_Amount") == b && slot(h, 2).Get<int32_t>(u"m_Amount") == c && slot(h, 3).Get<int32_t>(u"m_Amount") == d;
            };
            Expect(PutCartridges(machine, p.state, *h.bag, 2, 0, true) == -1 && left(4, 5, 1, 8), "no cartridges");
            count(more_two, u"m_AttachPointIndex") = count(two, u"m_AttachPointIndex") = 5;
            Expect(PutCartridges(machine, p.state, *h.bag, 2, 5, true) == 3 && left(7, 5, 1, 10) && count(more_two, u"m_AttachPointIndex") == -1 && count(two, u"m_AttachPointIndex") == 5, "cartridges come to those of their kind, first to the last");
            count(two, u"m_AttachPointIndex") = -1;
            Expect(PutCartridges(machine, p.state, *h.bag, 3, 1, false) == -1 && left(7, 6, 1, 10), "without telling anybody if that is not wanted");
            Expect(PutCartridges(machine, p.state, *h.bag, 2, 3, false) == -1 && left(10, 6, 1, 10),
                   "as long as there is room");
            for (int32_t i = 0; i < 3; i++)
                more(*h.bag, u"m_GunTypeAmmo");
            Expect(PutCartridges(machine, p.state, *h.bag, 2, 1, false) == -1 && slots(h) == 4, "others only if it is known how they look");
            Expect(TakeCartridges(machine, p.state, *h.bag, 2, 4) == 4 && left(10, 6, 1, 6) && TakeCartridges(machine, p.state, *h.bag, 1, 4) == 0, "they are taken from the last");
            Expect(TakeCartridges(machine, p.state, *h.bag, 2, 8) == 8 && slots(h) == 3 && slot(h, 0).Get<int32_t>(u"m_Amount") == 8 && slot(h, 2).Get<ScriptObject*>(u"m_Item") == &axe && !in(more_two, u"m_Owner"), "then from the others");
            Expect(TakeCartridges(machine, p.state, *h.bag, 2, 20) == 8 && slots(h) == 2 && TakeCartridges(machine, p.state, *h.bag, 2, 1) == 0, "until there are none");
            in(three, u"m_AmmoDef") = nullptr;
            Expect(fails([&] { TakeCartridges(machine, p.state, *h.bag, 2, 1); }, "without something"), "cartridges are for a gun");
        }

        // ---- The hands ----

        // Which animations a name brings: the player's table, made for each test
        void Taking()
        {
            Holder h = holder();
            Person& p = h.p();
            ScriptObject &kept = fresh_cache(p), &axe = weapon(u"axe"), &pipe = weapon(u"pipe"), &gun = weapon(u"gun", true), &blow = *hand(h, 0).Get<ScriptObject*>(u"m_AttackM"), &shot = *hand(h, 0).Get<ScriptObject*>(u"m_AttackF");
            ScriptObject& effect = *(in(*p.person, u"DitherEffect") = &make(u"SHGame.SHPawnDitherEffect"));
            stow(h, axe), stow(h, pipe), breaks_into(axe, u"axe_broken");
            for (const auto& [i, from] : { std::pair{ 0, -1 }, { 0, 2 }, { -1, 0 }, { 2, 0 } })
                TakeInHand(machine, p.state, *h.hands, i, from);
            Expect(!hand(h, 0).Get<ScriptObject*>(u"m_Item") && list(*p.mesh, u"Attachments").count == 0, "there is nothing to take, or no such hand");
            hand(h, 0).Get<int32_t>(u"m_Flags") = 7, yes(shot, u"m_ValidWeapon") = true, yes(axe, u"m_InHolster") = true;
            Inside(machine, *in(axe, u"m_WeaponSpec"), u"m_30Melee").Get<bool>(u"m_Stuck") = true;
            TakeInHand(machine, p.state, *h.hands, 0, 0);
            ScriptObject& mesh = *in(axe, u"m_Mesh");
            Expect(hand(h, 0).Get<ScriptObject*>(u"m_Item") == &axe && hand(h, 0).Get<ScriptObject*>(u"m_Weapon") == &axe && hand(h, 0).Get<int32_t>(u"m_Flags") == 5 && !hand(h, 1).Get<ScriptObject*>(u"m_Item") && count(axe, u"m_AttachPointIndex") == 0 &&
                       !yes(axe, u"m_InHolster"),
                   "a thing of the bag is in a hand");
            Expect(hangs(h, axe) == u"RightHand" && belongs(h, axe) && !yes(mesh, u"bSyncActorLocationToRootRigidBody") && !yes(mesh, u"bAllowAmbientOcclusion"), "it can be seen there");
            Expect(list(effect, u"Materials").count == 1 && in(*reinterpret_cast<ScriptObject**>(list(effect, u"Materials").data)[0], u"Parent"), "it fades with the person");
            Expect(in(blow, u"m_Weapon") == &axe && yes(blow, u"m_StuckAllowed") && !yes(shot, u"m_ValidWeapon") && !in(shot, u"m_Weapon"), "one strikes with it");
            Expect(holds(kept, u"axe_broken") == 1 && list(kept, u"m_ItemRecords").count == 1 && at(kept, u"m_ItemRecords", 0).Get<uint8_t>(u"m_Priority") == 1, "what it breaks into is ready");

            // Others than players
            in(*p.person, u"Controller") = &make(u"Engine.AIController");
            breaks_into(pipe, u"pipe_broken"), TakeInHand(machine, p.state, *h.hands, 1, 1);
            Expect(hangs(h, pipe) == u"LeftHand" && holds(kept, u"pipe_broken") == -1, "nobody else needs that");
            in(*p.person, u"Controller") = p.mind;

            // A hand with a gun, and one that blocks
            stow(h, gun);
            TakeInHand(machine, p.state, *h.hands, 0, 2);
            Expect(hand(h, 0).Get<ScriptObject*>(u"m_Weapon") == &gun && hangs(h, gun) == u"RightHand" && !yes(shot, u"m_ValidWeapon"), "a gun without a muzzle is only held");
            TakeInHand(machine, p.state, *h.hands, 0, 0), in(gun, u"m_Mesh") = nullptr, hand(h, 0).Get<ScriptObject*>(u"m_AttackF") = nullptr;
            yes(*h.hands, u"m_Blocking") = true, TakeInHand(machine, p.state, *h.hands, 0, 2);
            Expect(hand(h, 0).Get<ScriptObject*>(u"m_Weapon") == &gun, "a weapon without a shape is in a hand, too");
            ScriptObject& form_of = *in(*in(pipe, u"m_Mesh"), u"SkeletalMesh");
            p.state.skeletons[&form_of].bones = { name(u"root") };
            socket(form_of, u"any", u"root"), socket(form_of, u"splits", u"root", u"SHGame.SHSkeletalMeshSocket_WeaponBreakup");
            in(pipe, u"m_Mesh") = &make(u"SHGame.SHAnimSkelMeshComponent"), in(*in(pipe, u"m_Mesh"), u"SkeletalMesh") = &form_of, put(*in(pipe, u"m_Mesh"), u"SocketsData", nullptr), put(*in(pipe, u"m_Mesh"), u"SocketsData", nullptr);
            TakeInHand(machine, p.state, *h.hands, 1, 1);
            const ScriptArray& followed = list(*in(pipe, u"m_Mesh"), u"SocketsData");
            Expect(!reinterpret_cast<ScriptObject**>(followed.data)[0] && reinterpret_cast<ScriptObject**>(followed.data)[1], "who blocks sees where the weapon may break");
        }

        void Forms() // what is known of a weapon that strikes
        {
            Holder h = holder();
            Person& p = h.p();
            fresh_cache(p);
            ScriptObject &axe = weapon(u"axe"), &fist = weapon(u"fist"), &blow = *hand(h, 0).Get<ScriptObject*>(u"m_AttackM"), &model = *in(blow, u"m_DmgModel"), &blows = *(p.state.blows = &make(u"SHGame.MeleeAttackCache"));
            in(fist, u"m_Mesh") = nullptr, real(*p.person, u"m_MeleeAttack_SamplingAccuracy") = 5;
            const auto known = [&](ScriptObject* skin, const char16_t* at_socket, int32_t nodes, int32_t segments, float extent) -> ScriptObject& {
                ScriptObject& one = make(u"SHGame.MeleeAttackCache_WpnRecord");
                in(one, u"m_WpnModel") = skin, named(one, u"m_Socket") = name(at_socket), count(one, u"m_RefCount") = 1;
                const Members f = Inside(machine, one, u"m_DmgModel");
                ResizeArray(f.ElementOf(u"m_Nodes"), f.Get<ScriptArray>(u"m_Nodes"), nodes), ResizeArray(f.ElementOf(u"m_Segments"), f.Get<ScriptArray>(u"m_Segments"), segments), f.Get<float>(u"m_MinSegExtent") = extent;
                put(blows, u"m_WpnRecords", &one);
                return one;
            };
            stow(h, axe), stow(h, fist);
            TakeInHand(machine, p.state, *h.hands, 0, 0);
            Expect(list(blows, u"m_WpnRecords").count == 1 && in(model, u"m_WpnCacheRec") == slot_of(blows, u"m_WpnRecords") && count(*slot_of(blows, u"m_WpnRecords"), u"m_RefCount") == 1 && list(model, u"m_NData").count == 0, "a form that is not known is looked for");
            PutAway(machine, p.state, *h.hands, 0, false);
            ScriptObject &of_axe = known(in(*in(axe, u"m_Mesh"), u"SkeletalMesh"), u"", 3, 2, 10), &wrong = known(h.skin, u"LeftHand", 9, 9, 1), &of_fist = known(h.skin, u"RightHand", 1, 4, 5.9f);
            TakeInHand(machine, p.state, *h.hands, 0, 0);
            Expect(count(of_axe, u"m_RefCount") == 2 && in(model, u"m_WpnCacheRec") == &of_axe && in(model, u"m_WeaponModel") == in(axe, u"m_Mesh") && list(model, u"m_NData").count == 3 && list(model, u"m_SData").count == 2 && real(model, u"m_HitAccuracy") == 8,
                   "the form of a weapon is known");
            in(model, u"m_AnimCacheRec") = &blows, yes(model, u"m_AddSpecSeg") = yes(model, u"m_DbgDrawTrails") = true;
            for (const char16_t* trail : { u"m_DbgTrailsN", u"m_DbgTrailsS" })
                InsertInArray(ElementOf(machine, model, trail), list(model, trail), 0, 2);
            TakeInHand(machine, p.state, *h.hands, 0, 1);
            Expect(count(of_axe, u"m_RefCount") == 1 && count(of_fist, u"m_RefCount") == 2 && count(wrong, u"m_RefCount") == 1 && in(model, u"m_WpnCacheRec") == &of_fist && in(model, u"m_WeaponModel") == p.mesh && !in(model, u"m_AnimCacheRec") &&
                       yes(model, u"m_AddSpecSeg") && !yes(model, u"m_DbgDrawTrails") && list(model, u"m_DbgTrailsN").count == 0 && list(model, u"m_DbgTrailsS").count == 0 && list(model, u"m_NData").count == 1 && list(model, u"m_SData").count == 4 && real(model, u"m_HitAccuracy") == 5,
                   "a fist is part of the person");
            PutAway(machine, p.state, *h.hands, 0, false);
            Expect(count(of_fist, u"m_RefCount") == 1 && !in(model, u"m_WpnCacheRec") && !in(model, u"m_WeaponModel") && !in(blow, u"m_Weapon"), "an empty hand has none");
            ScriptObject& attack = *(in(blow, u"m_AttackAction") = &make(u"SHGame.PawnActionAttackStandard"));
            in(attack, u"m_Target") = &make(u"Engine.Actor"), TakeInHand(machine, p.state, *h.hands, 0, 0);
            Expect(!in(blow, u"m_AttackAction") && !in(attack, u"m_Target"), "blows end first");
        }

        void Away()
        {
            Holder h = holder();
            Person& p = h.p();
            ScriptObject &kept = fresh_cache(p), &axe = weapon(u"axe"), &pipe = weapon(u"pipe"), &effect = *(in(*p.person, u"DitherEffect") = &make(u"SHGame.SHPawnDitherEffect"));
            stow(h, axe), stow(h, pipe), breaks_into(axe, u"axe_broken"), real(kept, u"m_CleanupPeriod") = 0;
            ScriptObject &other = make(u"Engine.MaterialInstanceConstant"), &old = make(u"Engine.MaterialInstanceConstant"), &paint = *reinterpret_cast<ScriptObject**>(list(*in(*in(axe, u"m_Mesh"), u"SkeletalMesh"), u"Materials").data)[0];
            in(other, u"Parent") = &make(u"Engine.MaterialInterface"), put(effect, u"Materials", &old), put(effect, u"Materials", &old), put(effect, u"Materials", nullptr), put(effect, u"Materials", &other);
            PutAway(machine, p.state, *h.hands, 0, true);
            Expect(!in(*h.bag, u"m_Hidden") && fails([&] { PutAway(machine, p.state, *h.hands, 2, true); }, "does not have"), "an empty hand has nothing to put away");
            TakeInHand(machine, p.state, *h.hands, 0, 0);
            const bool faded = list(effect, u"Materials").count == 5;
            more(paint, u"ScalarParameterValues").Get<ScriptName>(u"ParameterName") = name(u"codeDitherStrength"), at(paint, u"ScalarParameterValues", 0).Get<float>(u"ParameterValue") = 0.5f;
            PutAway(machine, p.state, *h.hands, 0, false);
            Expect(!hand(h, 0).Get<ScriptObject*>(u"m_Item") && !hand(h, 0).Get<ScriptObject*>(u"m_Weapon") && hangs(h, axe).empty() && free(axe) && !in(*h.bag, u"m_Hidden") && !yes(axe, u"m_InHolster") && count(axe, u"m_AttachPointIndex") == -1 &&
                       holds(kept, u"axe_broken") == -1 && list(kept, u"m_ItemRecords").count == 0,
                   "what is put away is only in the bag");
            Expect(faded && list(effect, u"Materials").count == 1 && reinterpret_cast<ScriptObject**>(list(effect, u"Materials").data)[0] == &other && at(paint, u"ScalarParameterValues", 0).Get<float>(u"ParameterValue") == 0, "and is not faded any more");

            // Where it is worn
            data(axe).Get<ScriptName>(u"m_LinkSocket") = name(u"Nowhere"), TakeInHand(machine, p.state, *h.hands, 0, 0), PutAway(machine, p.state, *h.hands, 0, true);
            const bool nowhere = !yes(axe, u"m_InHolster") && hangs(h, axe).empty() && in(*h.bag, u"m_Hidden") == &axe;
            data(axe).Get<ScriptName>(u"m_LinkSocket") = name(u"Belt"), TakeInHand(machine, p.state, *h.hands, 0, 0);
            ScriptArray& lit = list(*in(*p.person, u"LightEnvironment"), u"AffectedComponents");
            put(*in(*p.person, u"LightEnvironment"), u"AffectedComponents", in(axe, u"m_Mesh")), yes(*in(axe, u"m_Mesh"), u"bAttached") = true, PutAway(machine, p.state, *h.hands, 0, false);
            Expect(lit.count == 0 && !in(*in(axe, u"m_Mesh"), u"PreviousLightEnvironment"), "the light around the person leaves it");
            Expect(nowhere && yes(axe, u"m_InHolster") && hangs(h, axe) == u"Belt" && belongs(h, axe) && yes(*in(axe, u"m_Mesh"), u"bAllowAmbientOcclusion"), "or is worn where it can be seen");
        }

        void Finding() // picking up
        {
            Holder h = holder();
            Person& p = h.p();
            ScriptObject &kept = fresh_cache(p), &axe = weapon(u"axe"), &action = make(u"SHGame.PawnActionPickUp"), &graph = make(u"Engine.Sequence"), &inner = make(u"Engine.Sequence");
            const auto waits = [&](ScriptObject& where, const char16_t* id, uint8_t what) -> ScriptObject& {
                ScriptObject& event = make(u"SHGame.SeqEvent_Inventory");
                Field<std::u16string>(machine, event, u"m_ItemID") = id, byte(event, u"m_EventID") = what;
                yes(*(in(event, u"ParentSequence") = &make(u"Engine.Sequence")), u"bEnabled") = yes(event, u"bEnabled") = true, more(event, u"OutputLinks"), more(event, u"OutputLinks");
                put(where, u"SequenceObjects", &event);
                return event;
            };
            ScriptObject &its = waits(graph, u"AXE", 0), &deep = waits(inner, u"axe", 0), &leaves = waits(graph, u"axe", 1), &other = waits(graph, u"pipe", 0);
            put(graph, u"NestedSequences", &inner), p.state.levels[0].graphs = { &graph };
            const auto hears_it = [&](ScriptObject& event) { return count(event, u"TriggerCount") == 1 && at(event, u"OutputLinks", 0).Get<bool>(u"bHasImpulse") && !at(event, u"OutputLinks", 1).Get<bool>(u"bHasImpulse"); };

            in(action, u"m_Item") = &axe, count(action, u"m_AttachIndex") = 1, yes(action, u"m_KeepInHand") = true, hand(h, 1).Get<int32_t>(u"m_Flags") = 7;
            KeepFound(machine, p.state, *h.hands, action);
            Expect(slots(h) == 1 && hand(h, 1).Get<ScriptObject*>(u"m_Item") == &axe && hand(h, 1).Get<int32_t>(u"m_Flags") == 1 && hangs(h, axe) == u"LeftHand" && in(axe, u"m_Owner") == p.person && count(axe, u"m_AttachPointIndex") == 1 &&
                       yes(*h.bag, u"m_InformController") && holds(kept, u"axe") == 1,
                   "what is found stays in the hand");
            ScriptObject& mesh = *in(axe, u"m_Mesh");
            Expect(!yes(mesh, u"BlockActors") && !yes(mesh, u"CollideActors") && !yes(mesh, u"BlockRigidBody"), "and is in nobody's way");
            Expect(hears_it(its) && hears_it(deep) && !count(leaves, u"TriggerCount") && !count(other, u"TriggerCount") && in(its, u"Originator") == p.person && in(its, u"Instigator") == p.person, "the level hears of it");

            ScriptObject& pipe = weapon(u"pipe");
            in(action, u"m_Item") = &pipe, yes(action, u"m_KeepInHand") = false, count(action, u"m_AttachIndex") = 0, data(pipe).Get<ScriptName>(u"m_LinkSocket") = name(u"Belt");
            KeepFound(machine, p.state, *h.hands, action);
            Expect(slots(h) == 2 && !hand(h, 0).Get<ScriptObject*>(u"m_Item") && hangs(h, pipe) == u"Belt" && yes(pipe, u"m_InHolster") && count(pipe, u"m_AttachPointIndex") == -1 && holds(kept, u"pipe") == 1 && hears_it(other), "or comes into the bag");
            ScriptObject& club = weapon(u"club");
            ScriptObject &game = make(u"SHGame.SHGameInfo"), &all = *(in(game, u"GameStats") = &make(u"SHGame.GameStats"));
            in(*p.info, u"Game") = &game, count(club, u"m_Flags") = 0, in(action, u"m_Item") = &club;
            KeepFound(machine, p.state, *h.hands, action);
            const auto counts = [&](int32_t i, const char16_t* what) { return list(all, u"Keys").count > i && reinterpret_cast<ScriptName*>(list(all, u"Keys").data)[i] == machine.NameFrom(what) && at(all, u"Values", i).Get<int32_t>(u"Int") == 1; };
            const bool counted = counts(0, u"items.pickedup.weapon") && list(all, u"Keys").count == 1;
            ScriptObject& shells = cartridges(u"shells", 3);
            count(shells, u"m_Flags") = 0, data(shells).Get<int32_t>(u"m_MaxAmount") = 10, stow(h, shells, 1), PutCartridges(machine, p.state, *h.bag, 3, 2, true);
            Expect(counted && counts(1, u"items.pickedup.ammo") && (count(shells, u"m_Flags") & 8), "what the player picks up is counted");
            ScriptObject &stick = riddle(u"stick"), &bare = weapon(u"bare");
            in(action, u"m_Item") = &stick, Inside(machine, *in(stick, u"m_Definition"), u"m_Desc").Get<ScriptObject*>(u"m_Picture") = &graph;
            KeepFound(machine, p.state, *h.hands, action);
            const bool kept_it = (count(stick, u"m_Flags") & 8) && in(stick, u"m_Owner") == p.person;
            in(bare, u"m_Mesh") = nullptr, in(action, u"m_Item") = &bare;
            Expect(kept_it && fails([&] { KeepFound(machine, p.state, *h.hands, action); }, "without a shape"), "a thing with a picture is kept without a screen to show it, one without a shape never");

            ScriptObject& next = weapon(u"axe");
            in(action, u"m_Item") = &next, count(action, u"m_AttachIndex") = 0;
            in(*(in(action, u"m_Desc") = &make(u"SHGame.SHInteraction")), u"m_Target") = p.person;
            TouchFound(machine, p.state, *h.hands, action);
            Expect(hangs(h, next) == u"RightHand" && in(next, u"m_Owner") == p.person && hand(h, 0).Get<int32_t>(u"m_Flags") == 4, "a hand closes around it first");
        }

        void Guns() // a gun like one that is there
        {
            Holder h = holder();
            Person& p = h.p();
            fresh_cache(p);
            ScriptObject &old = weapon(u"gun", true), &found = weapon(u"gun"), &shells = cartridges(u"shells", 2), &action = make(u"SHGame.PawnActionPickUp"), &axe = weapon(u"axe");
            for (int32_t i = 0; i < 2; i++)
                hand(h, i).Get<ScriptObject*>(u"m_AttackF") = nullptr; // what fires is not there yet
            stow(h, axe), stow(h, shells, 3), stow(h, old), in(action, u"m_Item") = &found, count(action, u"m_AttachIndex") = 1;
            count(old, u"m_Ammo") = 4, count(found, u"m_Ammo") = 6, real(old, u"m_Durability") = 30, real(found, u"m_Durability") = 20;
            data(old).Get<ScriptName>(u"m_LinkSocket") = name(u"Belt");
            const int32_t before = news(h);
            KeepFound(machine, p.state, *h.hands, action);
            Expect(slots(h) == 3 && slot(h, 2).Get<ScriptObject*>(u"m_Item") == &found && slot(h, 1).Get<int32_t>(u"m_Amount") == 9 && count(found, u"m_Ammo") == 4 && real(found, u"m_Durability") == 30 && !in(old, u"m_Owner") && hangs(h, found) == u"Belt" &&
                       yes(found, u"m_InHolster") && news(h) == before,
                   "another gun of the same kind takes the place of the first, its cartridges come into the bag");

            // While the first is in a hand
            ScriptObject& third = weapon(u"gun");
            ScriptObject& worn = *in(found, u"m_Mesh"); // only what is part of the world leaves its place
            yes(worn, u"bAttached") = true, in(worn, u"Owner") = p.person, put(*p.person, u"AllComponents", p.mesh);
            TakeInHand(machine, p.state, *h.hands, 0, 2);
            real(third, u"m_Durability") = 50, in(action, u"m_Item") = &third;
            KeepFound(machine, p.state, *h.hands, action);
            Expect(hand(h, 0).Get<ScriptObject*>(u"m_Item") == &third && hand(h, 0).Get<ScriptObject*>(u"m_Weapon") == &third && hangs(h, third) == u"RightHand" && hangs(h, found).empty() && count(third, u"m_AttachPointIndex") == 0 && real(third, u"m_Durability") == 50 &&
                       count(third, u"m_Ammo") == 4 && in(*hand(h, 0).Get<ScriptObject*>(u"m_AttackM"), u"m_Weapon") == &third && news(h) == before,
                   "also in the hand");
            ScriptObject &fourth = weapon(u"GUN", true), &shape_of = *in(fourth, u"m_Mesh");
            yes(shape_of, u"CollideActors") = true, in(action, u"m_Item") = &fourth;
            KeepFound(machine, p.state, *h.hands, action);
            Expect(hand(h, 0).Get<ScriptObject*>(u"m_Item") == &fourth && news(h) == before + 1 && in(last_news(h), u"m_Weapon") == &fourth && count(last_news(h), u"m_AttachIndex") == 0 && !yes(shape_of, u"CollideActors"), "who has one of another name hears of it");
        }

        void Loading()
        {
            Holder h = holder();
            Person& p = h.p();
            ScriptObject &gun = weapon(u"gun", true), &pipe = weapon(u"pipe"), &shells = cartridges(u"shells", 2), &action = make(u"SHGame.PawnActionReload"), &engine = make(u"Engine.GameEngine"), &cue = make(u"Engine.SoundCue");
            p.state.engine = &engine, stow(h, shells, 5), count(action, u"m_AmmoAmout") = 3, count(action, u"m_AttachIndex") = 1;
            const auto load = [&] { LoadWeapon(machine, p.state, *h.hands, action); };
            load();
            const bool none = slot(h, 0).Get<int32_t>(u"m_Amount") == 5;
            hand(h, 1).Get<ScriptObject*>(u"m_Weapon") = &gun, load();
            Expect(none && count(gun, u"m_Ammo") == 1 && slot(h, 0).Get<int32_t>(u"m_Amount") == 4, "one cartridge at a time comes from the bag");
            yes(action, u"m_AllAtOnce") = true, load();
            Expect(count(gun, u"m_Ammo") == 4 && slot(h, 0).Get<int32_t>(u"m_Amount") == 1, "or several");
            hand(h, 1).Get<ScriptObject*>(u"m_Weapon") = &pipe, load();
            Expect(count(pipe, u"m_Ammo") == 0 && slots(h) == 0, "a pipe is not loaded");
            hand(h, 1).Get<ScriptObject*>(u"m_Weapon") = &gun, load();
            Expect(count(gun, u"m_Ammo") == 4, "nor is it from an empty bag");
            // It can be heard, also while others play along (the controllers made here cannot hear: asking them fails).
            ScriptObject& player = make(u"Engine.LocalPlayer");
            in(player, u"Actor") = p.mind, put(engine, u"GamePlayers", &player), byte(*p.info, u"NetMode") = 1;
            stow(h, shells, 5), Inside(machine, *in(gun, u"m_WeaponSpec"), u"m_30Fire").Inside(u"m_XEffects").Get<ScriptObject*>(u"m_ReloadSound") = &cue;
            real(cue, u"MaxAudibleDistance") = 42, load();
            const bool far_away = count(gun, u"m_Ammo") == 7;
            real(cue, u"MaxAudibleDistance") = 43, stow(h, shells, 5);
            Expect(far_away && fails(load, "ClientHearSound") && count(gun, u"m_Ammo") == 10, "it makes a sound");
        }

        // ---- The animations that are ready ----

        void Ready()
        {
            auto kept_person = born();
            Person& p = *kept_person;
            ScriptObject &kept = fresh_cache(p), &here = make(u"Engine.AnimSet");
            brings(u"axe", u"heavy"), brings(u"axe", u"axes", u"tool"), brings(u"tool", u"tools"), brings(u"tool", u"", u"axe"), brings(u"pipe", u"heavy");
            std::u16string asked;
            p.state.animations_in_memory = [&](const std::u16string& called) { asked += called + u" "; return called == u"tools" ? &here : nullptr; };
            const auto item = [&](int32_t i) { return at(kept, u"m_ItemRecords", i); };
            const auto set = [&](const char16_t* called) {
                for (int32_t i = 0; i < list(kept, u"m_AnimSetRecords").count; i++)
                    if (at(kept, u"m_AnimSetRecords", i).Get<ScriptName>(u"m_Name") == name(called))
                        return at(kept, u"m_AnimSetRecords", i);
                throw std::runtime_error("no such animations");
            };
            const auto times = [&](const char16_t* called) { return set(called).Get<int32_t>(u"m_RefCount"); };
            const auto soon = [&](const char16_t* called) { return set(called).Get<uint8_t>(u"m_Priority"); };

            HoldAnimations(machine, p.state, u"", 1);
            const bool nothing = list(kept, u"m_ItemRecords").count == 0;
            HoldAnimations(machine, p.state, u"axe", 1);
            const ScriptArray& sets = item(0).Get<ScriptArray>(u"m_AnimSetNames");
            const auto called = [&](int32_t i) { return world.Names().Text(reinterpret_cast<ScriptName*>(sets.data)[i]); };
            Expect(nothing && list(kept, u"m_ItemRecords").count == 1 && sets.count == 3 && called(0) == u"heavy" && called(1) == u"tools" && called(2) == u"axes" && asked == u"axes tools heavy ", "a thing brings its animations, after those of what it is like");
            const ScriptArray& ready = item(0).Get<ScriptArray>(u"m_AnimSets");
            Expect(item(0).Get<int32_t>(u"m_ToLoad") == 2 && ready.count == 3 && reinterpret_cast<ScriptObject**>(ready.data)[1] == &here && !reinterpret_cast<ScriptObject**>(ready.data)[0] && !reinterpret_cast<ScriptObject**>(ready.data)[2] && yes(kept, u"m_Dirty") &&
                       set(u"tools").Get<ScriptObject*>(u"m_AnimSet") == &here && item(0).Get<int32_t>(u"m_RefCount") == 1 && item(0).Get<uint8_t>(u"m_Priority") == 1 && times(u"axes") == 1 && soon(u"axes") == 1,
                   "those that are not there are wanted");
            HoldAnimations(machine, p.state, u"pipe", 3), HoldAnimations(machine, p.state, u"Bat", 0), HoldAnimations(machine, p.state, u"tool", 2);
            Expect(item(0).Get<std::u16string>(u"m_ItemID") == u"axe" && item(1).Get<std::u16string>(u"m_ItemID") == u"Bat" && item(2).Get<std::u16string>(u"m_ItemID") == u"pipe" && item(3).Get<std::u16string>(u"m_ItemID") == u"tool", "things are in order");
            Expect(times(u"heavy") == 3 && soon(u"heavy") == 3 && times(u"tools") == 2 && soon(u"tools") == 1 && times(u"axes") == 2 && soon(u"axes") == 2 && list(kept, u"m_AnimSetRecords").count == 3, "sets are there once for all of them");

            yes(kept, u"m_Dirty") = false, HoldAnimations(machine, p.state, u"AXE", 1);
            const bool same = item(0).Get<int32_t>(u"m_RefCount") == 2 && !yes(kept, u"m_Dirty") && times(u"axes") == 2;
            HoldAnimations(machine, p.state, u"axe", 7);
            const bool sooner = item(0).Get<int32_t>(u"m_RefCount") == 3 && item(0).Get<uint8_t>(u"m_Priority") == 7 && yes(kept, u"m_Dirty") && times(u"axes") == 2 && soon(u"axes") == 7 && soon(u"tools") == 7;
            item(0).Get<int32_t>(u"m_ToLoad") = 0, yes(kept, u"m_Dirty") = false, HoldAnimations(machine, p.state, u"axe", 9);
            Expect(same && sooner && item(0).Get<uint8_t>(u"m_Priority") == 7 && !yes(kept, u"m_Dirty"), "they come sooner if somebody wants that, as long as they are not there");

            real(kept, u"m_CleanupPeriod") = 0.3f;
            for (int i = 0; i < 4; i++)
                LetGoOfAnimations(machine, p.state, i == 3 ? u"axe" : i ? u"axe" : u"club");
            const bool still = item(0).Get<int32_t>(u"m_RefCount") == 1 && real(kept, u"m_Time2Cleanup") == 0 && times(u"axes") == 2;
            LetGoOfAnimations(machine, p.state, u"axe");
            const bool later = item(0).Get<int32_t>(u"m_RefCount") == 0 && real(kept, u"m_Time2Cleanup") == 0.3f && times(u"axes") == 1 && times(u"heavy") == 2 && list(kept, u"m_ItemRecords").count == 4;
            real(kept, u"m_Time2Cleanup") = 4, LetGoOfAnimations(machine, p.state, u"tool");
            Expect(still && later && real(kept, u"m_Time2Cleanup") == 4 && times(u"axes") == 0 && list(kept, u"m_AnimSetRecords").count == 3, "what nobody needs goes after a time");
            item(0).Get<int32_t>(u"m_ToLoad") = 0, item(0).Get<uint8_t>(u"m_Priority") = 7, yes(kept, u"m_Dirty") = false;
            HoldAnimations(machine, p.state, u"axe", 2);
            Expect(item(0).Get<int32_t>(u"m_RefCount") == 1 && item(0).Get<uint8_t>(u"m_Priority") == 2 && times(u"axes") == 1 && times(u"tools") == 1 && yes(kept, u"m_Dirty"), "or is needed again");

            real(kept, u"m_CleanupPeriod") = 0, brings(u"saw", u"tools"), brings(u"saw", u"axes"), HoldAnimations(machine, p.state, u"saw", 200);
            Expect(soon(u"axes") == 200 && soon(u"tools") < 200 && times(u"tools") == 2, "what is there does not have to come sooner");
            LetGoOfAnimations(machine, p.state, u"saw"), yes(kept, u"m_Dirty") = true;
            LetGoOfAnimations(machine, p.state, u"pipe");
            const bool one = list(kept, u"m_ItemRecords").count == 3 && list(kept, u"m_AnimSetRecords").count == 3 && yes(kept, u"m_Dirty");
            LetGoOfAnimations(machine, p.state, u"axe");
            Expect(one && list(kept, u"m_ItemRecords").count == 2 && list(kept, u"m_AnimSetRecords").count == 0 && !yes(kept, u"m_Dirty") && item(0).Get<std::u16string>(u"m_ItemID") == u"Bat", "at once if it should");
            brings(u"kit", u"tools"), HoldAnimations(machine, p.state, u"kit", 1);
            Expect(times(u"tools") == 1 && !yes(kept, u"m_Dirty"), "nothing is wanted that is there");
            p.state.animations = nullptr;
            HoldAnimations(machine, p.state, u"axe", 1), LetGoOfAnimations(machine, p.state, u"axe");
        }

        void Switched() // a lamp that is off is held in another way
        {
            auto kept_person = born();
            Person& p = *kept_person;
            ScriptObject &kept = fresh_cache(p), &table = *machine.DefaultObject(kind(u"SHGame.GadgetSwitchTable"));
            for (const auto& [on, off] : { std::pair{ u"torch", u"" }, { u"lamp", u"lampOff" } })
            {
                const Members row = more(table, u"GadgetNames");
                row.Get<ScriptName>(u"Enabled") = name(on), row.Get<ScriptName>(u"Disabled") = name(off);
            }
            brings(u"lampOff", u"dark");
            HoldAnimations(machine, p.state, u"torch", 4);
            const bool alone = list(kept, u"m_ItemRecords").count == 1;
            HoldAnimations(machine, p.state, u"lamp", 4), HoldAnimations(machine, p.state, u"lampOff", 1);
            const bool all = alone && holds(kept, u"lamp") == 1 && holds(kept, u"lampOff") == 2 && holds(kept, u"torch") == 1 && list(kept, u"m_ItemRecords").count == 3 && at(kept, u"m_AnimSetRecords", 0).Get<uint8_t>(u"m_Priority") == 4;
            LetGoOfAnimations(machine, p.state, u"lamp"), LetGoOfAnimations(machine, p.state, u"torch");
            Expect(all && holds(kept, u"lamp") == -1 && holds(kept, u"lampOff") == 1 && list(kept, u"m_ItemRecords").count == 1, "a lamp is ready on and off");
            at(kept, u"m_AnimSetRecords", 0).Get<ScriptName>(u"m_Name") = name(u"else");
            at(kept, u"m_ItemRecords", 0).Get<int32_t>(u"m_RefCount") = 0;
            Expect(fails([&] { HoldAnimations(machine, p.state, u"lampOff", 1); }, "nobody wrote down") && fails([&] { LetGoOfAnimations(machine, p.state, u"lampOff"); }, "nobody wrote down"), "both lists belong together");
            ResizeArray(ElementOf(machine, table, u"GadgetNames"), list(table, u"GadgetNames"), 0);
        }

        // ---- Sockets ----

        void Sockets()
        {
            auto kept_person = born();
            Person& p = *kept_person;
            p.state.transient = p.info;
            ScriptObject &mesh = make(u"SHGame.SHAnimSkelMeshComponent"), &skin = *(in(mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh"));
            p.state.skeletons[&skin].bones = { name(u"root"), name(u"blade") };
            socket(skin, u"a", u"root"), socket(skin, u"b", u"blade", u"SHGame.SHSkeletalMeshSocket_WeaponBreakup"), socket(skin, u"c", u"root", u"SHGame.SHSkeletalMeshSocket_WeaponBreakup");
            put(mesh, u"SocketsData", nullptr), put(mesh, u"SocketsData", nullptr);
            Field<Matrix>(machine, mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 1, 2, 3 });
            const auto followed = [&](int32_t i) { return reinterpret_cast<ScriptObject**>(list(mesh, u"SocketsData").data)[i]; };
            constexpr const char16_t* kBreaks = u"SHGame.SHSkeletalMeshSocket_WeaponBreakup";
            FollowSockets(machine, p.state, mesh, kBreaks, true);
            ScriptObject* const first = followed(1);
            Expect(!followed(0) && first && count(*first, u"Index") == 1 && count(*first, u"BoneIndex") == 1 && vector(*first, u"CurrPos") == Vector{ 1, 2, 3 } && Field<Quaternion>(machine, *first, u"CurrRot").w == 1, "sockets of a kind are followed");
            FollowSockets(machine, p.state, mesh, nullptr, true);
            const bool all = followed(0) && followed(1) == first;
            FollowSockets(machine, p.state, mesh, kBreaks, false);
            Expect(all && followed(0) && !followed(1), "or all, until they are not");
        }

        // ---- What somebody does with things ----

        struct Doer
        {
            Holder h;
            ScriptObject *kept = nullptr, *all = nullptr; // the animations that are ready, and what is counted
            Person& p() const { return h.p(); }
        };
        auto doer() -> Doer
        {
            kinds.clear();
            Doer d{ holder() };
            Person& p = d.p();
            p.state.transient = p.info, d.kept = &fresh_cache(p);
            ScriptObject& game = *(in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo"));
            d.all = in(game, u"GameStats") = &make(u"SHGame.GameStats");
            return d;
        }
        auto counted(Doer& d, const char16_t* what)
        {
            for (int32_t i = 0; i < list(*d.all, u"Keys").count; i++)
                if (reinterpret_cast<ScriptName*>(list(*d.all, u"Keys").data)[i] == machine.NameFrom(what))
                    return at(*d.all, u"Values", i).Get<int32_t>(u"Int");
            return 0;
        }
        auto does(Doer& d, const char16_t* cls, bool at_once = false) // a kind of action that the hands know
        {
            const Members one = more(*d.h.hands, u"m_Actions");
            one.Get<ScriptObject*>(u"m_Class") = kind(cls), one.Get<bool>(u"m_FullControl") = at_once;
            return list(*d.h.hands, u"m_Actions").count - 1;
        }
        auto active(Doer& d, int32_t i, const char16_t* which = u"m_Active") -> ScriptArray& { return at(*d.h.hands, u"m_Actions", i).Get<ScriptArray>(which); }
        auto asks(Doer& d, ScriptObject& action, ActionStatus as = ActionStatus::Busy) { count(action, u"m_Status") = int32_t(as), DoWithHands(machine, d.p().state, *d.h.hands, &action); }
        auto goes_on(Doer& d) { GoOnWithHands(machine, d.p().state, *d.h.hands); }
        auto is_a(ScriptObject& o, const char16_t* cls) { return o.type->id == program.Find(cls); }
        auto text(ScriptObject& o, const char16_t* n) -> std::u16string& { return Field<std::u16string>(machine, o, n); }
        auto kit(const char16_t* id) -> ScriptObject&
        {
            ScriptObject& one = thing_called(id, u"SHGame.SHInventory_Medikit");
            in(one, u"m_MedikitDef") = &make(u"SHGame.MedikitDefinition"), in(one, u"m_Mesh") = &form(), count(one, u"m_Amount") = 1, count(one, u"m_AttachPointIndex") = -1;
            return one;
        }
        auto riddle(const char16_t* id) -> ScriptObject&
        {
            ScriptObject& one = thing_called(id, u"SHGame.SHInventory_Puzzle");
            in(one, u"m_Mesh") = &form(), count(one, u"m_Amount") = 1, count(one, u"m_AttachPointIndex") = -1;
            return one;
        }
        auto level_waits(Doer& d, const char16_t* id, uint8_t what) -> ScriptObject& // an event of the level for what is done with a thing
        {
            ScriptObject &event = make(u"SHGame.SeqEvent_Inventory"), &graph = make(u"Engine.Sequence");
            Field<std::u16string>(machine, event, u"m_ItemID") = id, byte(event, u"m_EventID") = what;
            yes(*(in(event, u"ParentSequence") = &make(u"Engine.Sequence")), u"bEnabled") = yes(event, u"bEnabled") = true, more(event, u"OutputLinks"), more(event, u"OutputLinks");
            put(graph, u"SequenceObjects", &event), d.p().state.levels[0].graphs = { &graph };
            return event;
        }
        auto heard(Doer& d, ScriptObject& event) // once
        {
            d.p().state.levels[0].graphs.clear();
            return count(event, u"TriggerCount") == 1;
        }
        auto gadget(const char16_t* id) -> ScriptObject&
        {
            ScriptObject& one = thing_called(id, u"SHGame.SHInventory_Gadget");
            in(one, u"m_Mesh") = &form(), count(one, u"m_AttachPointIndex") = -1;
            return one;
        }
        auto item(Doer& d, int32_t i = 0) { return hand(d.h, i).Get<ScriptObject*>(u"m_Item"); }

        void Acting() // what goes on, what waits and what is over
        {
            Doer d = doer();
            const int32_t stands = does(d, u"SHGame.PawnActionLand"), kits = does(d, u"SHGame.PawnActionUseMedikit", true);
            ScriptObject &land = make(u"SHGame.PawnActionLand"), &heals = make(u"SHGame.PawnActionUseMedikit"), &other = make(u"SHGame.PawnActionStand");
            asks(d, land, ActionStatus::Done), asks(d, land, ActionStatus::Failed), asks(d, other), DoWithHands(machine, d.p().state, *d.h.hands, nullptr);
            Expect(active(d, stands).count == 0 && active(d, kits).count == 0 && active(d, stands, u"m_Buffered").count == 0, "hands do what they know, unless it is over");
            asks(d, land, ActionStatus::New), goes_on(d);
            const bool waits = active(d, stands, u"m_Buffered").count == 1 && active(d, stands).count == 0;
            count(land, u"m_Status") = int32_t(ActionStatus::Taken), goes_on(d);
            const bool still = active(d, stands, u"m_Buffered").count == 1;
            count(land, u"m_Status") = int32_t(ActionStatus::Busy), goes_on(d);
            Expect(waits && still && active(d, stands, u"m_Buffered").count == 0 && active(d, stands).count == 1, "they wait for the person"), goes_on(d);
            const bool on = active(d, stands).count == 1;
            count(land, u"m_Status") = int32_t(ActionStatus::Done), goes_on(d);
            Expect(on && active(d, stands).count == 0, "and go on until it is over");
            asks(d, land, ActionStatus::New), count(land, u"m_Status") = int32_t(ActionStatus::Failed), goes_on(d);
            Expect(active(d, stands, u"m_Buffered").count == 0 && active(d, stands).count == 0, "what never began is forgotten");
            asks(d, heals, ActionStatus::New);
            Expect(active(d, kits).count == 1 && status(heals) == ActionStatus::Failed, "some things are done at once");
        }

        void Following() // how hands move, during a blow and when something leaves them
        {
            Doer d = doer();
            Person& p = d.p();
            does(d, u"SHGame.PawnActionAttackStandard"), does(d, u"SHGame.PawnActionDrop"), does(d, u"SHGame.PawnActionStartStun"), does(d, u"SHGame.PawnActionLand");
            ScriptObject &axe = weapon(u"axe"), &mesh = form(u"SHGame.SHAnimSkelMeshComponent"), &skin = *in(mesh, u"SkeletalMesh"), &first = make(u"SHGame.PawnActionAttackStandard"), &second = make(u"SHGame.PawnActionAttackStandard");
            in(axe, u"m_Mesh") = &mesh, socket(skin, u"joint", u"", u"SHGame.SHSkeletalMeshSocket_WeaponBreakup"), put(mesh, u"SocketsData", nullptr);
            for (int32_t i = list(*p.mesh, u"SocketsData").count; i < 3; i++)
                put(*p.mesh, u"SocketsData", nullptr);
            p.state.skeletons[&skin];
            hand(d.h, 1).Get<ScriptObject*>(u"m_Weapon") = &axe;
            const auto own = [&](int32_t i) { return slot_of(*p.mesh, u"SocketsData", i) != nullptr; };
            const auto its = [&] { return slot_of(mesh, u"SocketsData") != nullptr; };
            const auto over = [&](ScriptObject& a) { count(a, u"m_Status") = int32_t(ActionStatus::Done), goes_on(d); };
            asks(d, first);
            const bool followed = !own(0) && own(1) && !own(2) && its();
            slot_of(mesh, u"SocketsData") = nullptr, asks(d, second);
            Expect(followed && !its(), "a blow follows the weapon and the hand that has it");
            ScriptObject& blow = *hand(d.h, 1).Get<ScriptObject*>(u"m_AttackM");
            in(blow, u"m_AttackAction") = &first, FollowSockets(machine, p.state, mesh, nullptr, true), over(second);
            const bool on = own(1) && its() && in(blow, u"m_AttackAction") == &first;
            more(*in(blow, u"m_DmgModel"), u"m_NData"), more(*in(blow, u"m_DmgModel"), u"m_NData"), over(first);
            Expect(on && !own(1) && !its() && !in(blow, u"m_AttackAction"), "until the last one is over");
            for (const char16_t* cls : { u"SHGame.PawnActionDrop", u"SHGame.PawnActionStartStun" })
            {
                ScriptObject& a = make(cls);
                asks(d, a);
                const bool only = own(1) && !own(0) && !its();
                over(a);
                Expect(only && !own(1), "what is dropped moves on like the hand");
            }
            asks(d, make(u"SHGame.PawnActionLand"));
            Expect(!own(1) && !its(), "else nobody asks how it moves");
        }

        void Holding() // taking in the hand at once, and out of it
        {
            Doer d = doer();
            for (const char16_t* cls : { u"SHGame.PawnActionEquipInstant", u"SHGame.PawnActionUnequipInstant", u"SHGame.PawnActionSwapItem", u"SHGame.PawnActionLooseItem", u"SHGame.PawnActionOpenInventory" })
                does(d, cls);
            ScriptObject &axe = weapon(u"axe"), &pipe = weapon(u"pipe"), &equip = make(u"SHGame.PawnActionEquipInstant"), &away = make(u"SHGame.PawnActionUnequipInstant"), &swap = make(u"SHGame.PawnActionSwapItem");
            stow(d.h, axe), stow(d.h, pipe), text(equip, u"m_ItemName") = u"PIPE", count(equip, u"m_AttachIndex") = 1, asks(d, equip);
            Expect(item(d, 1) == &pipe && !item(d) && status(equip) == ActionStatus::Done, "a thing comes into the hand at once");
            text(equip, u"m_ItemName") = u"club", asks(d, equip);
            Expect(item(d, 1) == &pipe && status(equip) == ActionStatus::Failed, "if they have it");
            count(away, u"m_AttachIndex") = 1, asks(d, away);
            Expect(!item(d, 1) && status(away) == ActionStatus::Busy && !in(*d.h.bag, u"m_Hidden"), "or out of it");

            text(equip, u"m_ItemName") = u"axe", count(equip, u"m_AttachIndex") = 0, asks(d, equip);
            in(*d.h.bag, u"m_Hidden") = &pipe, text(swap, u"m_ItemID") = u"pipe", asks(d, swap);
            Expect(item(d) == &axe && !in(*d.h.bag, u"m_Hidden") && status(swap) == ActionStatus::Busy, "another thing comes when the animation says so");
            yes(swap, u"m_Instant") = yes(swap, u"m_Hide") = true, asks(d, swap);
            Expect(item(d) == &pipe && in(*d.h.bag, u"m_Hidden") == &axe && status(swap) == ActionStatus::Done, "or at once");
            yes(swap, u"m_Hide") = false, text(swap, u"m_ItemID") = u"axe", asks(d, swap);
            const bool back = item(d) == &axe && !in(*d.h.bag, u"m_Hidden");
            text(swap, u"m_ItemID") = u"club", asks(d, swap);
            Expect(back && item(d) == &axe && status(swap) == ActionStatus::Done, "the old one stays if there is no other");

            ScriptObject& loose = make(u"SHGame.PawnActionLooseItem");
            text(loose, u"m_ItemID") = u"axe", asks(d, loose);
            Expect(status(loose) == ActionStatus::Failed && item(d) == &axe, "what is in the hand is not put down");
            // The bag on the screen; how it opens is in interface_screens_test.cpp
            ScriptObject &looks = make(u"SHGame.PawnActionOpenInventory"), &sack = make(u"SHGame.SHInventoryUI");
            in(*in(*d.p().info, u"Game"), u"Inventory") = &sack, asks(d, looks);
            Expect(status(looks) == ActionStatus::Failed, "without a screen the bag does not open");
            count(looks, u"m_Status") = int32_t(ActionStatus::Busy), BagWasClosed(machine, *d.h.hands, nullptr), BagWasClosed(machine, *d.h.hands, &looks);
            const bool still = status(looks) == ActionStatus::Busy;
            const int32_t opens = list(*d.h.hands, u"m_Actions").count - 1;
            ResizeArray(at(*d.h.hands, u"m_Actions", opens).ElementOf(u"m_Active"), active(d, opens), 0), BagWasClosed(machine, *d.h.hands, &sack);
            InsertInArray(at(*d.h.hands, u"m_Actions", opens).ElementOf(u"m_Active"), active(d, opens), 0, 1), reinterpret_cast<ScriptObject**>(active(d, opens).data)[0] = &looks;
            BagWasClosed(machine, *d.h.hands, &sack);
            Expect(still && status(looks) == ActionStatus::Failed, "closed without a choice, nothing comes of it");
        }

        void Changing() // another weapon for the one that broke, once the person has the new grip
        {
            Doer d = doer();
            does(d, u"SHGame.PawnActionWeaponChanged");
            ScriptObject &axe = weapon(u"axe"), &stick = weapon(u"stick"), &action = make(u"SHGame.PawnActionWeaponChanged");
            const auto ends = [&] { asks(d, action), count(action, u"m_Status") = int32_t(ActionStatus::Done), goes_on(d); };
            stow(d.h, axe), in(action, u"m_Weapon") = &stick, yes(action, u"m_ChangeGrasp") = true, ends();
            Expect(slot(d.h, 0).Get<ScriptObject*>(u"m_Item") == &axe, "an empty hand has nothing to change");
            TakeInHand(machine, d.p().state, *d.h.hands, 0, 0), yes(action, u"m_ChangeGrasp") = false, ends();
            Expect(item(d) == &axe, "nor one that keeps its grip");
            yes(action, u"m_ChangeGrasp") = true, ends();
            Expect(item(d) == &stick && slots(d.h) == 1 && slot(d.h, 0).Get<ScriptObject*>(u"m_Item") == &stick && hangs(d.h, axe).empty() && hangs(d.h, stick) == u"RightHand" && yes(*d.h.bag, u"m_InformController"), "the new weapon takes the place of the old");
            // its model until then
            ScriptObject& shown = weapon(u"model");
            stow(d.h, shown), TakeInHand(machine, d.p().state, *d.h.hands, 1, 1);
            in(action, u"m_WeaponModel") = in(shown, u"m_Mesh"), in(action, u"m_Weapon") = &axe, ends();
            Expect(item(d) == &axe && hangs(d.h, shown).empty() && hangs(d.h, stick) == u"RightHand" && hangs(d.h, axe) == u"RightHand", "or that of what was shown");
        }

        void Warding() // what a weapon goes through that wards off a blow; and a gun without cartridges
        {
            Doer d = doer();
            Person& p = d.p();
            does(d, u"SHGame.PawnActionDamage"), does(d, u"SHGame.PawnActionGunOutOfAmmo");
            float* const lasts = &real(*in(*p.info, u"Game"), u"m_WeaponDurabilityMultiplier");
            lasts[0] = lasts[1] = lasts[2] = 1, in(*in(*p.info, u"Game"), u"WorldState") = &make(u"SHGame.WorldState");
            ScriptObject &axe = weapon(u"axe"), &harm = make(u"SHGame.PawnActionDamage");
            const Members how = Inside(machine, harm, u"m_PawnDamageInfo");
            how.Get<bool>(u"m_Blocked") = true, how.Get<int32_t>(u"m_WearOut") = 7, asks(d, harm);
            count(*Inside(machine, *in(axe, u"m_WeaponSpec"), u"m_10Basic").Get<ScriptObject*>(u"m_Definition"), u"m_Durability") = 60, real(axe, u"m_Durability") = 50, stow(d.h, axe), TakeInHand(machine, p.state, *d.h.hands, 0, 0), asks(d, harm);
            const float after = real(axe, u"m_Durability");
            how.Get<bool>(u"m_Blocked") = false, asks(d, harm);
            Expect(after == 43 && real(axe, u"m_Durability") == 43 && status(harm) == ActionStatus::Busy, "warding off wears a weapon off");
            how.Get<bool>(u"m_Blocked") = true, real(axe, u"m_Durability") = 6, asks(d, harm);
            Expect(slots(d.h) == 0 && !item(d) && byte(last_news(d.h), u"m_Cause") == 2 && !in(last_news(d.h), u"m_Weapon"), "until it breaks");

            ScriptObject &gun = weapon(u"gun", true), &empty = make(u"SHGame.PawnActionGunOutOfAmmo"), &loud = make(u"Engine.SoundCue"), &player = make(u"Engine.LocalPlayer");
            in(player, u"Actor") = p.mind, put(*(p.state.engine = &make(u"Engine.GameEngine")), u"GamePlayers", &player), real(loud, u"MaxAudibleDistance") = 5000;
            for (ScriptObject* one : { &axe, &gun })
                Inside(machine, *in(*one, u"m_WeaponSpec"), u"m_30Fire").Inside(u"m_XEffects").Get<ScriptObject*>(u"m_EmptySound") = &loud;
            asks(d, empty);
            Expect(status(empty) == ActionStatus::Done, "an axe has no cartridges to run out of");
            hand(d.h, 0).Get<ScriptObject*>(u"m_Weapon") = nullptr, asks(d, empty);
            Expect(status(empty) == ActionStatus::Done, "nor has an empty hand");
            hand(d.h, 0).Get<ScriptObject*>(u"m_Weapon") = &gun;
            Expect(fails([&] { asks(d, empty); }, "ClientHearSound"), "an empty gun clicks");
        }

        void Healing()
        {
            Doer d = doer();
            Person& p = d.p();
            does(d, u"SHGame.PawnActionUseMedikit");
            ScriptObject &first = kit(u"kit"), &last = kit(u"kit"), &axe = weapon(u"axe"), &action = make(u"SHGame.PawnActionUseMedikit");
            stow(d.h, axe), asks(d, action);
            Expect(status(action) == ActionStatus::Failed && news(d.h) == 0, "without a medikit nobody is healed");
            in(first, u"m_Owner") = in(last, u"m_Owner") = p.person, stow(d.h, first, 2), stow(d.h, last), HoldAnimations(machine, p.state, u"kit", 1), HoldAnimations(machine, p.state, u"kit", 1);
            asks(d, action);
            Expect(status(action) == ActionStatus::Done && news(d.h) == 1 && is_a(last_news(d.h), u"SHGame.PawnActionHeal") && in(last_news(d.h), u"m_Medikit") == in(last, u"m_MedikitDef") && counted(d, u"items.used.medikit") == 1, "the last medikit heals");
            Expect(slots(d.h) == 3 && slot(d.h, 1).Get<int32_t>(u"m_Amount") == 1 && slot(d.h, 2).Get<int32_t>(u"m_Amount") == 1 && holds(*d.kept, u"kit") == 1 && yes(*d.h.bag, u"m_InformController"), "one of that name leaves the bag");
            ScriptObject& hears = level_waits(d, u"kit", 2);
            in(last, u"m_Owner") = nullptr, asks(d, action);
            Expect(heard(d, hears), "the level hears that it is used up");
            Expect(news(d.h) == 1 && slots(d.h) == 2, "one that belongs to nobody is of no use");

            // two of a kind
            ScriptObject& more_of = kit(u"kit");
            yes(*d.h.bag, u"m_InformController") = false;
            in(more_of, u"m_Definition") = in(last, u"m_Definition"), PutInBag(machine, p.state, d.h.bag, &more_of);
            const bool apart = slots(d.h) == 3;
            in(more_of, u"m_MedikitDef") = in(last, u"m_MedikitDef"), PutInBag(machine, p.state, d.h.bag, &more_of);
            Expect(apart && slots(d.h) == 3 && slot(d.h, 1).Get<int32_t>(u"m_Amount") == 2, "medikits of a kind come to each other");
            ScriptObject &key = riddle(u"key"), &like = riddle(u"key"), &different = riddle(u"key");
            in(like, u"m_Definition") = in(key, u"m_Definition"), PutInBag(machine, p.state, d.h.bag, &key), PutInBag(machine, p.state, d.h.bag, &like), PutInBag(machine, p.state, d.h.bag, &different);
            Expect(slots(d.h) == 5 && slot(d.h, 3).Get<int32_t>(u"m_Amount") == 2, "and so do parts of riddles");
        }

        void Hearing() // a sound of a medikit
        {
            Doer d = doer();
            Person& p = d.p();
            does(d, u"SHGame.PawnActionUseMedikit");
            ScriptObject &one = kit(u"kit"), &loud = make(u"Engine.SoundCue"), &player = make(u"Engine.LocalPlayer");
            in(player, u"Actor") = p.mind, put(*(p.state.engine = &make(u"Engine.GameEngine")), u"GamePlayers", &player), real(loud, u"MaxAudibleDistance") = 5000;
            in(one, u"m_Owner") = p.person, in(*in(one, u"m_MedikitDef"), u"m_Sound") = &loud, stow(d.h, one);
            Expect(fails([&] { asks(d, make(u"SHGame.PawnActionUseMedikit")); }, "ClientHearSound"), "a medikit is heard");
        }

        // Something new in the bag
        void Coming()
        {
            for (const char16_t* id : { u"axe", u"kit", u"key" })
            {
                Doer d = doer();
                Person& p = d.p();
                ScriptObject &one = id[0] == 'a' ? weapon(id) : id[1] == 'i' ? kit(id) : riddle(id), &other = weapon(u"pipe");
                const bool axe = is_a(one, u"SHGame.SHInventory_Weapon");
                ScriptObject& hears = level_waits(d, id, 0);
                count(one, u"m_Flags") = 0, data(one).Get<ScriptName>(u"m_LinkSocket") = name(u"Belt");
                Expect(PutInBag(machine, p.state, d.h.bag, &one) == 0 && in(one, u"m_Owner") == p.person && holds(*d.kept, id) == 1 && count(one, u"m_Flags") == 8, "something new comes into the bag"), Expect(heard(d, hears), "the level hears of it");
                Expect(counted(d, u"items.pickedup.puzzle") == (id[0] == 'k' && id[1] == 'e') && counted(d, u"items.pickedup.medikit") == 0 && counted(d, u"items.pickedup.weapon") == 0, "without anybody seeing it");
                if (!axe)
                {
                    Expect(news(d.h) == 0 && hangs(d.h, one) == u"Belt" && yes(one, u"m_InHolster"), "it is worn");
                    count(one, u"m_Flags") = 0, PutInBag(machine, p.state, d.h.bag, &one, true);
                    Expect(counted(d, id[1] == 'i' ? u"items.pickedup.medikit" : u"items.pickedup.puzzle") == (id[1] == 'i' ? 1 : 2), "it counts once it is shown");
                    continue;
                }
                ScriptObject& told = *slot_of(*p.person, u"m_NewActions");
                Expect(news(d.h) == 2 && is_a(told, u"SHGame.PawnActionEquipInstant") && text(told, u"m_ItemName") == id && count(told, u"m_AttachIndex") == 0 && byte(last_news(d.h), u"m_Cause") == 7 && in(last_news(d.h), u"m_Weapon") == &one && !yes(last_news(d.h), u"m_ChangeGrasp") &&
                           hand(d.h, 0).Get<int32_t>(u"m_Flags") == 2 && !yes(one, u"m_InHolster") && hangs(d.h, one).empty(),
                       "a player with an empty hand takes a weapon in it");
                data(other).Get<ScriptName>(u"m_LinkSocket") = name(u"Belt"), PutInBag(machine, p.state, d.h.bag, &other);
                Expect(news(d.h) == 2 && hangs(d.h, other) == u"Belt" && yes(other, u"m_InHolster"), "only the first one");
                hand(d.h, 0).Get<int32_t>(u"m_Flags") = 0, hand(d.h, 0).Get<ScriptObject*>(u"m_Item") = &one, PutInBag(machine, p.state, d.h.bag, &other);
                Expect(news(d.h) == 2, "or if the hand has nothing");
                hand(d.h, 0).Get<ScriptObject*>(u"m_Item") = nullptr, in(*p.person, u"Controller") = &make(u"SHGame.SHAIController"), PutInBag(machine, p.state, d.h.bag, &other);
                Expect(news(d.h) == 2 && holds(*d.kept, u"pipe") == 2, "others do not");
            }
            Doer d = doer();
            ScriptObject &one = kit(u"kit"), &axe = weapon(u"hatchet"), &found = make(u"SHGame.PawnActionPickUp");
            ScriptObject& torch = gadget(u"new");
            in(found, u"m_Item") = &torch, KeepFound(machine, d.p().state, *d.h.hands, found);
            Expect(slots(d.h) == 1 && in(torch, u"m_Owner") == d.p().person && count(torch, u"m_AttachPointIndex") == -1 && counted(d, u"items.pickedup.gadget") == 1, "a gadget comes into the bag, and is counted");
            for (ScriptObject* thing : { &one, &axe })
                Inside(machine, *in(*thing, u"m_Definition"), u"m_Desc").Get<ScriptObject*>(u"m_Picture") = &one;
            yes(*d.h.bag, u"m_InformController") = true, PutInBag(machine, d.p().state, d.h.bag, &axe, true);
            PutInBag(machine, d.p().state, d.h.bag, &one, true);
            Expect(slots(d.h) == 3, "so do things with pictures"); // found_things_test.cpp has how those are shown
        }

        auto uses(const char16_t* how, std::initializer_list<int32_t> which) -> ScriptObject&
        {
            ScriptObject& a = make(u"SHGame.PawnActionInventory");
            named(a, u"m_ID") = machine.NameFrom(how), count(a, u"m_ResultIndex") = 77;
            for (const int32_t i : which)
            {
                ScriptArray& all = list(a, u"m_Indices");
                InsertInArray(ElementOf(machine, a, u"m_Indices"), all, all.count, 1), reinterpret_cast<int32_t*>(all.data)[all.count - 1] = i;
            }
            return a;
        }

        void Using() // things out of the open bag
        {
            Doer d = doer();
            Person& p = d.p();
            const int32_t bag = does(d, u"SHGame.PawnActionInventory"), opens = does(d, u"SHGame.PawnActionInteraction");
            ScriptObject &one = kit(u"kit"), &axe = weapon(u"axe"), &open = make(u"SHGame.PawnActionOpenInventory");
            in(one, u"m_Owner") = p.person, stow(d.h, axe), stow(d.h, one, 2), HoldAnimations(machine, p.state, u"kit", 1), HoldAnimations(machine, p.state, u"kit", 1);
            const auto results = [&](ScriptObject& a, int32_t i) { return asks(d, a), count(a, u"m_ResultIndex") == i && status(a) == (i == -1 ? ActionStatus::Failed : ActionStatus::Done); };
            ScriptObject& hears = level_waits(d, u"kit", 2);
            Expect(results(uses(u"Use", { 1, 0 }), 1) && heard(d, hears) && news(d.h) == 1 && slot(d.h, 1).Get<int32_t>(u"m_Amount") == 1 && holds(*d.kept, u"kit") == 1, "a medikit is used");
            Expect(results(uses(u"Use", { 5 }), -1) && results(uses(u"Use", { -1 }), -1) && results(uses(u"Use", {}), -1) && news(d.h) == 1 && slots(d.h) == 2, "but nothing that is not there");
            Expect(results(uses(u"Look", { 0, 1 }), 1) && results(uses(u"Look", { 0, -1 }), -1) && fails([&] { asks(d, uses(u"Look", {})); }, "with nothing"), "the last one is what they chose");
            ScriptObject &lamp = gadget(u"lamp"), &other = gadget(u"other"), &next = gadget(u"new");
            stow(d.h, lamp), hand(d.h, 1).Get<ScriptObject*>(u"m_Item") = &other;
            ScriptObject& found = make(u"SHGame.PawnActionPickUp");
            in(found, u"m_Item") = &next, yes(other, u"m_InHolster") = true;
            PutAway(machine, p.state, *d.h.hands, 1, false), KeepFound(machine, p.state, *d.h.hands, found);
            Expect(slots(d.h) == 4 && !hand(d.h, 1).Get<ScriptObject*>(u"m_Item") && count(other, u"m_AttachPointIndex") == -1 && !yes(other, u"m_InHolster"), "gadgets are found and put away");
            const bool on = results(uses(u"Switch_on", { 2 }), 2) && yes(lamp, u"m_Enabled"), off = results(uses(u"Switch_off", { 2 }), 2) && !yes(lamp, u"m_Enabled");
            Expect(on && off && results(uses(u"Switch_on", { 1 }), 1) && results(uses(u"Switch_off", { 9 }), 9) &&
                       results(uses(u"Look", { 2 }), 2) && results(uses(u"Switch_on", { -1 }), -1),
                   "and switched in the bag");

            // The bag closes with it
            const auto closes = [&](bool well) {
                InsertInArray(at(*d.h.hands, u"m_Actions", opens).ElementOf(u"m_Active"), active(d, opens), 0, 1), reinterpret_cast<ScriptObject**>(active(d, opens).data)[0] = &open, count(open, u"m_Status") = int32_t(ActionStatus::Busy);
                ScriptObject& a = uses(u"Look", { well ? 0 : -1 });
                asks(d, a), goes_on(d);
                const ActionStatus end = status(open);
                return goes_on(d), end;
            };
            ResizeArray(at(*d.h.hands, u"m_Actions", bag).ElementOf(u"m_Active"), active(d, bag), 0);
            const bool well = closes(true) == ActionStatus::Done && active(d, opens).count == 0;
            Expect(well && closes(false) == ActionStatus::Failed, "the bag closes afterwards");
        }

        void Loads() // a gun, out of the bag
        {
            Doer d = doer();
            does(d, u"SHGame.PawnActionInventory");
            ScriptObject &pipe = weapon(u"pipe"), &rifle = weapon(u"rifle", true), &gun = weapon(u"gun", true), &same = weapon(u"gun", true), &two = cartridges(u"two", 2), &three = cartridges(u"three", 3);
            Inside(machine, *in(rifle, u"m_WeaponSpec"), u"m_30Fire").Get<uint8_t>(u"m_GunType") = 3;
            for (ScriptObject* one : { &rifle, &gun, &pipe })
                Inside(machine, *in(*one, u"m_WeaponSpec"), u"m_30Fire").Inside(u"m_XAmmo").Get<int32_t>(u"m_ClipAmmo") = 6;
            stow(d.h, two, 20), stow(d.h, three, 1), stow(d.h, pipe), stow(d.h, rifle), stow(d.h, gun), stow(d.h, same), count(gun, u"m_Ammo") = 2;
            const auto reload = [&](std::initializer_list<int32_t> from) -> ScriptObject& { ScriptObject& a = uses(u"Reload", from); return asks(d, a), a; };
            const auto has = [&](int32_t p, int32_t r, int32_t g, int32_t s) { return count(pipe, u"m_Ammo") == p && count(rifle, u"m_Ammo") == r && count(gun, u"m_Ammo") == g && count(same, u"m_Ammo") == s; };
            ScriptObject& first = reload({ 0 });
            Expect(has(0, 0, 6, 0) && slot(d.h, 0).Get<int32_t>(u"m_Amount") == 16 && status(first) == ActionStatus::Done && count(first, u"m_ResultIndex") == 0, "cartridges go into the first gun that they fit");
            reload({ 0 });
            Expect(has(0, 0, 6, 0) && slot(d.h, 0).Get<int32_t>(u"m_Amount") == 16, "until it is full");
            reload({ 2 }), reload({ 9 }), reload({ -1 });
            Expect(has(0, 0, 6, 0), "nothing else goes in");
            reload({ 1, 0 });
            Expect(has(0, 1, 6, 0) && slots(d.h) == 5, "the last ones too");
        }

        void Offering() // something for a place that asks for it
        {
            Doer d = doer();
            Person& p = d.p();
            does(d, u"SHGame.PawnActionInventory");
            ScriptObject &key = riddle(u"Key"), &axe = weapon(u"axe"), &lamp = make(u"SHGame.SHInventory_GadgetFlashUV"), &open = make(u"SHGame.PawnActionOpenInventory"), &use = make(u"SHGame.SHInteraction"), &wants = make(u"SHGame.SHInteractionData_OpenInventory");
            in(lamp, u"m_Definition") = &make(u"SHGame.ThingDefinition"), data(lamp).Get<std::u16string>(u"m_ID") = u"lamp", count(lamp, u"m_AttachPointIndex") = -1;
            in(key, u"m_Owner") = p.person, stow(d.h, axe), stow(d.h, key, 2), stow(d.h, lamp), HoldAnimations(machine, p.state, u"key", 1), HoldAnimations(machine, p.state, u"key", 1);
            const auto set = [&](std::initializer_list<const char16_t*> names, bool takes) {
                const Members one = more(wants, u"m_Sets");
                ScriptArray& all = one.Get<ScriptArray>(u"m_Items");
                ResizeArray(one.ElementOf(u"m_Items"), all, int32_t(names.size()));
                std::copy(names.begin(), names.end(), reinterpret_cast<std::u16string*>(all.data)), one.Get<bool>(u"m_Remove") = takes;
            };
            set({}, true), set({ u"key", u"lamp" }, true), set({ u"KEY" }, true), set({ u"key" }, false), set({ u"axe" }, false), set({ u"lamp" }, true);
            reinterpret_cast<ScriptObject**>(p.person->data + p.person->type->by_name.at({ world.Names().Index(u"m_PawnStateData"), 0 })->offset)[14] = &open;
            in(open, u"m_Desc") = &use, byte(use, u"m_ID") = 17, in(use, u"m_Data") = &wants, in(use, u"m_Target") = p.person, in(use, u"m_Instigator") = p.person;
            const auto offers = [&](int32_t i) {
                ScriptObject& a = uses(u"Use", { i });
                count(wants, u"m_UsedSetIndex") = -1, asks(d, a);
                return count(a, u"m_ResultIndex") == (status(a) == ActionStatus::Done ? 0 : -1) ? count(wants, u"m_UsedSetIndex") : 99;
            };
            ScriptObject& hears = level_waits(d, u"key", 2);
            Expect(offers(1) == 2 && heard(d, hears) && slot(d.h, 1).Get<int32_t>(u"m_Amount") == 1 && counted(d, u"items.used.puzzle") == 1 && holds(*d.kept, u"key") == 1 && yes(*d.h.bag, u"m_InformController"), "a place takes what it asks for");
            Expect(offers(0) == 4 && slots(d.h) == 3 && counted(d, u"items.used.puzzle") == 1, "or only looks at it");
            const bool in_hand = offers(2) == 5 && slots(d.h) == 3 && news(d.h) == 1 && is_a(last_news(d.h), u"SHGame.PawnActionEquipInstant") && text(last_news(d.h), u"m_ItemName") == u"lamp";
            hand(d.h, 0).Get<ScriptObject*>(u"m_Item") = &axe;
            ScriptObject& told = (offers(2), last_news(d.h));
            Expect(in_hand && news(d.h) == 2 && is_a(told, u"SHGame.PawnActionSwapItem") && text(told, u"m_ItemID") == u"lamp" && yes(told, u"m_Hide") && yes(told, u"m_Instant") && count(told, u"m_AttachIndex") == 0, "lamps come into the hand");
            count(lamp, u"m_AttachPointIndex") = 0;
            Expect(offers(2) == 5 && news(d.h) == 2, "unless they are there");

            // whether they can begin there
            ScriptObject &place = make(u"SHGame.ActionPoint2"), &entry = make(u"SHGame.ActionPoint2Entry_None"), &nobody = make(u"SHGame.SHAIController");
            in(use, u"m_Target") = &place, in(entry, u"m_ActionPoint") = &place;
            const bool closed = offers(0) == -1;
            yes(place, u"m_IsEnabled") = true;
            const bool nowhere = offers(0) == -1;
            in(place, u"m_Entry") = &entry, in(entry, u"m_ActionPoint") = nullptr;
            const bool lost = fails([&] { offers(0); }, "without a place");
            in(entry, u"m_ActionPoint") = &place;
            const bool begins = offers(0) == 4;
            yes(place, u"m_IsEnabled") = false;
            const bool off = offers(0) == -1;
            yes(place, u"m_IsEnabled") = true, in(use, u"m_Instigator") = &nobody;
            const bool other = offers(0) == -1;
            in(use, u"m_Instigator") = nullptr;
            Expect(closed && nowhere && lost && begins && off && other && offers(0) == -1, "a place has to be open to them");
            in(use, u"m_Target") = p.person;
            Inside(machine, *in(axe, u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID") = u"spoon";
            Expect(offers(0) == -1 && news(d.h) == 2, "nobody asks for a spoon");
            byte(use, u"m_ID") = 5, offers(0);
            Expect(slots(d.h) == 2, "in another use of theirs a thing is only used up");
            in(use, u"m_Data") = nullptr, byte(use, u"m_ID") = 17;
            Expect(fails([&] { offers(0); }, "without something"), "it is known what is asked for");
        }

        void Hanging() // on another mesh of the person
        {
            Doer d = doer();
            Person& p = d.p();
            does(d, u"SHGame.PawnActionSwapModelNotify");
            ScriptObject &axe = weapon(u"axe"), &pipe = weapon(u"pipe"), &club = weapon(u"club"), &action = make(u"SHGame.PawnActionSwapModelNotify");
            stow(d.h, axe), stow(d.h, pipe), stow(d.h, club), TakeInHand(machine, p.state, *d.h.hands, 1, 0);
            yes(pipe, u"m_InHolster") = true, data(pipe).Get<ScriptName>(u"m_LinkSocket") = data(club).Get<ScriptName>(u"m_LinkSocket") = name(u"Belt");
            ResizeArray(ElementOf(machine, *p.mesh, u"Attachments"), list(*p.mesh, u"Attachments"), 0);
            ScriptObject& blow = *hand(d.h, 1).Get<ScriptObject*>(u"m_AttackM");
            in(blow, u"m_Weapon") = nullptr, yes(*in(pipe, u"m_Mesh"), u"bAllowAmbientOcclusion") = true, asks(d, action);
            Expect(hangs(d.h, axe) == u"LeftHand" && hangs(d.h, pipe) == u"Belt" && hangs(d.h, club).empty() && in(blow, u"m_Weapon") == &axe && status(action) == ActionStatus::Done, "things hang on another mesh as they did");
            Expect(!yes(*in(axe, u"m_Mesh"), u"bAllowAmbientOcclusion") && yes(*in(pipe, u"m_Mesh"), u"bAllowAmbientOcclusion"), "and are drawn like before");
            asks(d, action);
            Expect(hangs(d.h, axe) == u"LeftHand" && hangs(d.h, pipe) == u"Belt", "each only once");
            stow(d.h, *slot(d.h, 0).Get<ScriptObject*>(u"m_Item")), slot(d.h, 3).Get<ScriptObject*>(u"m_Item") = nullptr;
            Expect(fails([&] { asks(d, action); }, "without something"), "there is a thing at each place of the bag");
        }

        void Run()
        {
            Bag(), Leaving(), Cartridges(), Taking(), Forms(), Away(), Finding(), Guns(), Loading(), Ready(), Switched(), Sockets();
            Acting(), Following(), Holding(), Changing(), Warding(), Healing(), Hearing(), Coming(), Using(), Loads(), Offering(), Hanging();
        }
    };
}

int main() { return RunTest<Hands>(); }
