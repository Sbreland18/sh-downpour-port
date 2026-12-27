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
            Expect(fails([&] { PutInBag(machine, p.state, h.bag, &second); }, "by themselves"), "whoever takes it at once is not there yet");
            yes(*h.bag, u"m_InformController") = false, yes(*h.bag, u"m_Sorted") = true, count(second, u"m_Amount") = 3;
            Expect(PutInBag(machine, p.state, h.bag, &second) == 1 && slots(h) == 2 && slot(h, 1).Get<int32_t>(u"m_Amount") == 4 && slot(h, 1).Get<ScriptObject*>(u"m_Item") == &axe && !yes(*h.bag, u"m_Sorted") && in(second, u"m_Owner") == p.person,
                   "more of the same comes to the same");
            data(axe).Get<int32_t>(u"m_MaxAmount") = 6;
            PutInBag(machine, p.state, h.bag, &second);
            const bool full = slot(h, 1).Get<int32_t>(u"m_Amount") == 6;
            count(second, u"m_Amount") = -2, PutInBag(machine, p.state, h.bag, &second);
            Expect(full && slot(h, 1).Get<int32_t>(u"m_Amount") == 6, "up to a number");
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
            const bool gadget = fails([&] { PutInBag(machine, p.state, other.bag, &axe); }, "a gadget");
            slot(other, 0).Get<ScriptObject*>(u"m_Item") = &bright;
            const bool torch = fails([&] { PutInBag(machine, p.state, other.bag, &axe); }, "a gadget");
            slot(other, 0).Get<ScriptObject*>(u"m_Item") = nullptr;
            Expect(gadget && torch && fails([&] { PutInBag(machine, p.state, other.bag, &axe); }, "without something"), "gadgets are not there yet");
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
            Expect(PutCartridges(machine, p.state, *h.bag, 2, 3, false) == -1 && left(10, 6, 1, 10) && fails([&] { PutCartridges(machine, p.state, *h.bag, 2, 1, false); }, "has none of") && fails([&] { PutCartridges(machine, p.state, *h.bag, 1, 1, false); }, "has none of"),
                   "as long as there is room");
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
            Expect(fails([&] { TakeInHand(machine, p.state, *h.hands, 0, 2); }, "the fire of"), "guns are not there yet");
            in(gun, u"m_Mesh") = nullptr, hand(h, 0).Get<ScriptObject*>(u"m_AttackF") = nullptr;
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
            ScriptObject &stick = weapon(u"stick"), &bare = weapon(u"bare");
            in(action, u"m_Item") = &stick, Inside(machine, *in(stick, u"m_Definition"), u"m_Desc").Get<ScriptObject*>(u"m_Picture") = &graph;
            const bool shown_it = fails([&] { KeepFound(machine, p.state, *h.hands, action); }, "the picture");
            in(bare, u"m_Mesh") = nullptr, in(action, u"m_Item") = &bare;
            Expect(shown_it && fails([&] { KeepFound(machine, p.state, *h.hands, action); }, "without a shape"), "some of it is not there yet");

            ScriptObject& next = weapon(u"axe");
            in(action, u"m_Item") = &next, count(action, u"m_AttachIndex") = 0;
            in(*(in(action, u"m_Desc") = &make(u"SHGame.SHInteraction")), u"m_Target") = p.person;
            TouchFound(machine, p.state, *h.hands, action);
            Expect(hangs(h, next) == u"RightHand" && in(next, u"m_Owner") == p.person && hand(h, 0).Get<int32_t>(u"m_Flags") == 4, "a hand closes around it first");
            in(action, u"m_Item") = &make(u"SHGame.SHInventory_GadgetLighter"), in(*in(action, u"m_Item"), u"m_Definition") = in(axe, u"m_Definition");
            Expect(fails([&] { KeepFound(machine, p.state, *h.hands, action); }, "a gadget"), "gadgets come later");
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

        void Run()
        {
            Bag(), Leaving(), Cartridges(), Taking(), Forms(), Away(), Finding(), Guns(), Loading(), Ready(), Switched(), Sockets();
        }
    };
}

int main() { return RunTest<Hands>(); }
