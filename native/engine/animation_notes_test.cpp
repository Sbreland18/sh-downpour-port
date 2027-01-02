// What notes in animations do, with people made here (no game data). The comparison with the original is native/parity/script_test.cpp.

#include "solid_people.h"

#include "animation_notes.h"

namespace
{
    struct Notes : Solids
    {
        using Solids::Solids;

        using Texts = std::initializer_list<const char16_t*>;

        // Somebody in a state on the body, whose branch shows its first animation; `of` is what the state does now.
        struct Hearer
        {
            Actor a;
            Branch plays;
            ScriptObject *state = nullptr, *of = nullptr;
            Person& p() const { return *a.p; }
            ScriptObject& node(size_t i = 0) const { return *plays.plays[i]; }
        };
        auto hearer(const char16_t* cls, const char16_t* branch, Texts children, const char16_t* action = nullptr)
        {
            Hearer h{ able(cls, u"SHGame.PawnActionLand", false), {}, {} };
            Person& p = h.p();
            h.state = h.a.body, h.plays = grow(p, *p.body, branch, children), h.of = action ? &make(action) : nullptr;
            in(*p.body, u"m_TransitionState") = h.state, in(*p.body, u"m_ActiveAction") = h.of;
            if (h.of)
                count(*h.of, u"m_Status") = 2;
            PlayOnBranch(machine, p.state, *h.plays.node, 0, 0, true, true, false);
            real(h.node(), u"NodeTotalWeight") = 1;
            return h;
        }
        std::vector<ScriptObject*> events; // of level scripts, which have done their work by the next note
        auto hears(Hearer& h, ScriptObject& note, size_t i = 0)
        {
            for (ScriptObject* one : events)
                yes(*one, u"bActive") = false;
            return HearNote(machine, h.p().state, note, h.node(i));
        }
        auto info(int32_t what) -> ScriptObject&
        {
            ScriptObject& note = make(u"SHGame.AnimNotifySHInfo");
            byte(note, u"Info") = uint8_t(what);
            return note;
        }
        auto thing_note(int32_t id) -> ScriptObject&
        {
            ScriptObject& note = make(u"SHGame.SHInventoryAnimNotify");
            byte(note, u"m_ID") = uint8_t(id);
            return note;
        }
        auto called_note(const char16_t* cls, const char16_t* field, const char16_t* what) -> ScriptObject&
        {
            ScriptObject& note = make(cls);
            named(note, field) = name(what);
            return note;
        }
        auto turn(ScriptObject& state, const char16_t* which) -> uint8_t& { return Inside(machine, state, which).Get<uint8_t>(u"TurnState"); }

        // ---- States ----

        void Turning()
        {
            for (const auto& [cls, field, flag] : { std::tuple{ u"SHGame.AnimStateBlock", u"BlockTurnInfo", u"bTurnEndNotify" }, std::tuple{ u"SHGame.AnimStateLocomotionStyle", u"LocoTurnInfo", u"bTransitionFinished" } })
            {
                Hearer h = hearer(cls, u"Turns", { u"Turn" });
                hears(h, info(2));
                const bool still = !yes(*h.state, flag);
                turn(*h.state, field) = 1, hears(h, info(3)), real(h.node(), u"NodeTotalWeight") = 0.00005f, hears(h, info(2));
                const bool other = !yes(*h.state, flag);
                real(h.node(), u"NodeTotalWeight") = 0.0002f, hears(h, info(2));
                Expect(still && other && yes(*h.state, flag), "the end of a turn is heard while one turns and it is seen");
            }
            Hearer h = hearer(u"SHGame.AnimStateActionPoint", u"ActionPoint", { u"MainAnim1" });
            turn(*h.state, u"APTurnInfo") = 1, hears(h, info(2)), hears(h, info(20));
            const bool kept = turn(*h.state, u"APTurnInfo") == 1 && !yes(*h.state, u"bEnableRateChange");
            yes(*h.state, u"bWalkToTarget") = true, hears(h, info(3));
            const bool same = turn(*h.state, u"APTurnInfo") == 1;
            hears(h, info(2));
            Expect(kept && same && turn(*h.state, u"APTurnInfo") == 0, "who goes to a place turns on the way");

            const auto stands = [&](uint8_t kind, bool player, int32_t what, float seen) {
                auto one = born();
                Person& p = *one;
                turn(*p.stand, u"StandTurnInfo") = kind, real(*p.turns[1], u"NodeTotalWeight") = seen;
                if (!player)
                    in(*p.person, u"Controller") = &make(u"Engine.Controller");
                HearNote(machine, p.state, info(what), *p.turns[1]);
                return std::pair{ yes(*p.stand, u"bTurnEndNotify"), in(*p.body, u"m_ActiveState") == p.stand && !list(*p.person, u"m_NewActions").count };
            };
            using Two = std::pair<bool, bool>;
            Expect(stands(1, true, 2, 1) == Two{ true, true } && !stands(0, true, 2, 1).first && !stands(5, true, 2, 1).first && !stands(1, false, 2, 1).first && !stands(1, true, 3, 1).first && !stands(1, true, 2, 0.00005f).first,
                   "a player who stands hears of the end of a turn");
            auto one = born();
            turn(*one->stand, u"StandTurnInfo") = 1, real(*one->turns[1], u"NodeTotalWeight") = 1, wish(*one) = { 100, 0, 0 }, real(*one->stand, u"PawnMovingTime") = 0.5f;
            HearNote(machine, one->state, info(2), *one->turns[1]);
            Expect(shown(*one) == one->step && Near(real(*one->step, u"CurrentTime"), 0.6f), "and goes on when they want to");
            in(*one->stand, u"m_AnimStageNode") = nullptr;
            turn(*one->stand, u"StandTurnInfo") = 1;
            in(*one->body, u"m_ActiveState") = one->stand, in(*one->body, u"m_TransitionState") = nullptr;
            Expect(fails([&] { HearNote(machine, one->state, info(2), *one->turns[1]); }, "nobody stands"), "somebody has to stand there");
        }

        void Fighting()
        {
            Hearer h = hearer(u"SHGame.AnimStateAttack", u"Combat", { u"AttackSmash", u"AttackThrow" }, u"SHGame.PawnActionAttackStandard");
            hears(h, info(3)), hears(h, info(7));
            const bool other = !yes(*h.state, u"bAttackAnimFinished") && !yes(*h.of, u"m_SwingPhase");
            in(*h.state, u"ActiveSequenceNode") = &h.node(), hears(h, info(7));
            const bool swings = yes(*h.of, u"m_SwingPhase") && !yes(*h.state, u"bAttackAnimFinished");
            yes(*h.of, u"m_SwingPhase") = false, hears(h, info(3));
            Expect(other && swings && yes(*h.state, u"bAttackAnimFinished") && !yes(*h.of, u"m_SwingPhase"), "a blow swings and ends with its own animation");
            yes(*h.state, u"bAttackAnimFinished") = false, hears(h, info(8)), hears(h, thing_note(4));
            in(*h.p().body, u"m_ActiveAction") = nullptr, hears(h, info(7)), in(*h.state, u"m_AnimStageNode") = nullptr, hears(h, info(3));
            Expect(!yes(*h.state, u"bAttackAnimFinished"), "nothing else does that");

            Hearer f = hearer(u"SHGame.AnimStateFire", u"Fire", { u"Fire" }, u"SHGame.PawnActionAttackStandard");
            yes(*f.state, u"bReloadAvailable") = true, hears(f, info(16));
            yes(*f.state, u"bReloadAvailable") = false, hears(f, info(15)), real(f.node(), u"NodeTotalWeight") = 0, hears(f, info(16));
            const bool waits = byte(*f.state, u"ShotStatus") == 0 && status(*f.of) == ActionStatus::Busy;
            real(f.node(), u"NodeTotalWeight") = 0.00001f, hears(f, info(16));
            const bool done = byte(*f.state, u"ShotStatus") == 2 && status(*f.of) == ActionStatus::Done;
            count(*f.of, u"m_Status") = 4, byte(*f.state, u"ShotStatus") = 0, hears(f, info(16));
            Expect(waits && done && status(*f.of) == ActionStatus::Failed && byte(*f.state, u"ShotStatus") == 2, "a shot is over at its note, unless one loads next");
            in(*f.p().body, u"m_ActiveAction") = nullptr, byte(*f.state, u"ShotStatus") = 0, hears(f, info(16));
            in(*f.state, u"m_AnimStageNode") = nullptr;
            Expect(byte(*f.state, u"ShotStatus") == 2 && fails([&] { hears(f, info(16)); }, "on no stage"), "also one that nobody asked for");
        }

        void Falling()
        {
            Hearer h = hearer(u"SHGame.AnimStateDamage", u"Damage", { u"FinishedFront" }, u"SHGame.PawnActionDamage");
            hears(h, info(8)), yes(*h.state, u"bKnockdownSequence") = true, hears(h, info(8)), hears(h, info(7));
            Expect(!yes(*h.state, u"bDamageFinished"), "with room one lies down");
            Person& p = h.p();
            thing(p, u"Engine.Actor", { 60, 0, -50 }, 10, 60), yes(*h.state, u"bDoNotCheckKnockdown") = true;
            vector(*p.person, u"Location").z = 1000;
            hears(h, info(8)), yes(*h.state, u"bDoNotCheckKnockdown") = false;
            vector(*p.person, u"Location").z = 42.19f;
            thing(p, u"Engine.Actor", { 25, 0, 10 }, 8, 10);
            hears(h, info(8));
            Expect(yes(*h.state, u"bPawnKilled") && list(*p.person, u"m_NewActions").count == 1 && yes(*reinterpret_cast<ScriptObject**>(list(*p.person, u"m_NewActions").data)[0], u"bKill"), "without room they die");
            in(*h.state, u"m_AnimStageNode") = nullptr;
            Expect(fails([&] { hears(h, info(8)); }, "nobody falls"), "somebody has to");
        }

        void Using()
        {
            Hearer h = hearer(u"SHGame.AnimStateActionPoint", u"ActionPoint", { u"ProgressRate1", u"ProgressRate2" }, u"SHGame.PawnActionStartProgress");
            Person& p = h.p();
            hears(h, info(20));
            const bool changes = yes(*h.state, u"bEnableRateChange");
            for (size_t i = 0; i < 2; i++)
                real(h.node(i), u"Rate") = 3;
            hears(h, info(21));
            const bool stays = !yes(*h.state, u"bEnableRateChange") && real(h.node(0), u"Rate") == 3;
            byte(*h.of, u"AnimProgressType") = 2, yes(*h.state, u"bEnableRateChange") = true;
            auto other = born();
            const Branch theirs = grow(*other, *other->body, u"ActionPoint", { u"ProgressRate1" });
            real(*theirs.plays[0], u"Rate") = 5, put(*h.state, u"OtherMeshes", other->mesh), put(*h.state, u"OtherMeshes", nullptr);
            hears(h, info(21));
            const bool first = !yes(*h.state, u"bEnableRateChange") && real(h.node(0), u"Rate") == 1 && real(h.node(1), u"Rate") == 3 && real(*theirs.plays[0], u"Rate") == 1;
            real(h.node(0), u"Rate") = 3, count(*h.state, u"ActiveLinkId") = 1, hears(h, info(21));
            Expect(changes && stays && first && real(h.node(0), u"Rate") == 3 && real(h.node(1), u"Rate") == 1, "how fast something goes may change from one note to the next");
            in(*p.body, u"SkelComponent") = nullptr, yes(*h.state, u"bEnableRateChange") = true, hears(h, info(21));
            Expect(yes(*h.state, u"bEnableRateChange"), "with a mesh");

            Hearer u = hearer(u"SHGame.AnimStateActionPoint", u"ActionPoint", { u"MainAnim1" }, u"SHGame.PawnActionActionPointUse");
            yes(*u.of, u"bDoNotFinish") = true, hears(u, info(3));
            const bool busy = status(*u.of) == ActionStatus::Busy && !yes(*u.state, u"bEnableInputCheck");
            yes(*u.of, u"bDoNotFinish") = false, hears(u, info(4)), HearNote(machine, u.p().state, info(3), *u.p().still);
            const bool elsewhere = status(*u.of) == ActionStatus::Busy;
            hears(u, info(3));
            Expect(busy && elsewhere && status(*u.of) == ActionStatus::Done && yes(*u.state, u"bEnableInputCheck"), "one may do something else before the animation is over");
            in(*u.state, u"m_AnimStageNode") = nullptr, yes(*u.state, u"bEnableInputCheck") = false, hears(u, info(3));
            Expect(!yes(*u.state, u"bEnableInputCheck"), "on a stage");
            Hearer odd = hearer(u"SHGame.AnimStateTurn", u"Turns", { u"Turn" });
            ScriptObject& loose = animation(u.p(), 1);
            Expect(fails([&] { hears(odd, info(2)); }, "unusual character") && HearNote(machine, u.p().state, info(2), loose) && !HearNote(machine, u.p().state, *u.p().still, loose), "others do not hear it yet");
            in(*odd.p().body, u"m_ActiveState") = in(*odd.p().body, u"m_TransitionState") = nullptr;
            Expect(hears(odd, info(2)), "without a state nothing hears it");
        }

        // From one thing in the hand to the next: the animation of putting away stops, and that of taking begins where it says so.
        void Swapping()
        {
            Hearer h = hearer(u"SHGame.AnimStatePickUp", u"Item", { u"Unequip" }, u"SHGame.PawnActionSwapItem");
            Person& p = h.p();
            ScriptObject &both = node(p, u"Engine.AnimNodeBlend"), &one = animation(p, 2), &two = animation(p, 4), &hands = make(u"SHGame.Hands"), &silent = animation(p, 1), &empty = animation(p, 0);
            below(both, one), below(both, two), below(both, silent), below(both, empty), below(*h.plays.node, both, u"Equip"), more(*h.plays.node, u"SubTreeInfos");
            const auto weigh = [&](float a, float b) { at(both, u"Children", 0).Get<float>(u"Weight") = a, at(both, u"Children", 1).Get<float>(u"Weight") = b; };
            weigh(0.25f, 0.75f), at(both, u"Children", 2).Get<float>(u"Weight") = at(both, u"Children", 3).Get<float>(u"Weight") = 1;
            const auto says = [&](ScriptObject& at_node, float time) {
                const Members note = more(*in(at_node, u"AnimSeq"), u"Notifies");
                byte(*(note.Get<ScriptObject*>(u"Notify") = &info(25)), u"Info") = 25, note.Get<float>(u"Time") = time;
            };
            says(one, 1), says(two, 1);
            in(*p.person, u"m_InventoryController") = &hands, in(*p.person, u"m_InventoryManager") = &make(u"SHGame.Bag"), more(hands, u"m_AttachPoints");
            Field<std::u16string>(machine, *h.of, u"m_ItemID") = u"AXE";
            hears(h, info(5));
            const bool only_things = yes(h.node(), u"bPlaying") && !yes(*h.state, u"bDisableLocomotionStyleChange");
            in(*p.person, u"m_InventoryController") = nullptr; // what the hands do is refused so far
            hears(h, thing_note(4));
            const bool only_five = yes(h.node(), u"bPlaying");
            real(h.node(), u"NodeTotalWeight") = 0.7f, hears(h, thing_note(5));
            const bool shown = !yes(h.node(), u"bPlaying") && yes(*h.state, u"bDisableLocomotionStyleChange") && at(*p.body, u"Children", top(*p.body).Get<int32_t>(u"Index")).Get<ScriptObject*>(u"Anim") == h.plays.node &&
                               top(*p.body).Get<int32_t>(u"LinkIndex") == 1;
            Expect(only_things && only_five && shown && top(*p.body).Get<float>(u"BlendTime") == 0.2f, "putting one thing away turns into taking the next");
            // 0.25 of 1/2, and 0.75 of 1/4
            Expect(Near(real(one, u"CurrentTime"), 0.625f) && Near(real(two, u"CurrentTime"), 1.25f), "from the moment on that the animations say, each as much as it counts");
            Expect(named(*p.mesh, u"RequestedWeaponName") == name(u"AXE") || named(*p.mesh, u"ActualWeaponName") == name(u"AXE"), "with the animations for that thing");
            in(*p.body, u"m_ActiveAction") = nullptr, yes(*h.state, u"bDisableLocomotionStyleChange") = false, HearNote(machine, p.state, thing_note(5), one);
            Expect(!yes(*h.state, u"bDisableLocomotionStyleChange"), "but only for that");
            in(*h.state, u"m_AnimStageNode") = nullptr;
            Expect(fails([&] { HearNote(machine, p.state, thing_note(5), one); }, "on no stage"), "on a stage");
        }

        // ---- Things in the hands ----

        void Things()
        {
            Hearer h = hearer(u"SHGame.AnimStateDrop", u"Item", { u"Drop", u"Drop" });
            Person& p = h.p();
            ScriptObject &hands = *(in(*p.person, u"m_InventoryController") = &make(u"SHGame.Hands")), &weapon = make(u"SHGame.SHInventory_Weapon"), &strikes = make(u"SHGame.SHAttack_Melee"), &shoots = make(u"SHGame.SHAttack_Fire");
            for (const char16_t* bone : { u"RightHand", u"LeftHand" })
                more(hands, u"m_AttachPoints").Get<ScriptName>(u"m_Socket") = name(bone);
            const auto point = [&](int32_t i) { return at(hands, u"m_AttachPoints", i); };
            const auto says = [&](const char16_t* action, int32_t id, const char* refused, int32_t index = 0, uint8_t type = 0) {
                ScriptObject* const act = action ? &make(action) : nullptr;
                in(*p.body, u"m_ActiveAction") = act;
                for (const char16_t* field : { u"m_AttachIndex", u"m_Type" })
                    if (act && act->type->by_name.contains(name(field)))
                        field[2] == u'T' ? void(byte(*act, field) = type) : void(count(*act, field) = index);
                if (*refused)
                    return fails([&] { hears(h, thing_note(id)); }, refused);
                hears(h, thing_note(id));
                return true;
            };
            Expect(says(nullptr, 1, "") && says(u"SHGame.PawnActionDrop", 1, "") && says(u"SHGame.PawnActionStand", 1, "") && says(u"SHGame.PawnActionPickUp", 2, ""), "a hand takes something up");
            Expect(says(u"SHGame.PawnActionDrop", 2, "", 1) && says(u"SHGame.PawnActionStand", 3, "") && (point(1).Get<ScriptObject*>(u"m_Item") = &weapon, says(u"SHGame.PawnActionDrop", 2, "something that they need", 1)) && says(u"SHGame.PawnActionStand", 3, "") &&
                       says(u"SHGame.PawnActionStand", 2, "", 1) && (point(0).Get<ScriptObject*>(u"m_Item") = &weapon, says(u"SHGame.PawnActionStand", 3, "something that they need")),
                   "or lets go of it");
            point(0).Get<ScriptObject*>(u"m_Item") = point(1).Get<ScriptObject*>(u"m_Item") = nullptr;
            Expect(says(u"SHGame.PawnActionEquip", 4, "without a bag") && says(u"SHGame.PawnActionUnequip", 4, ""), "things come from a bag");
            {
                // What each of them does: hands.cpp, hands_test.cpp
                ScriptObject &bag = *(in(hands, u"m_InvManager") = &make(u"SHGame.Bag")), &axe = thing_called(u"axe"), &shells = thing_called(u"shells", u"SHGame.SHInventory_Ammo"), &spec = *(in(axe, u"m_WeaponSpec") = &make(u"SHGame.WeaponSpec"));
                in(hands, u"m_Pawn") = p.person, in(bag, u"m_Controller") = &hands;
                Inside(machine, *(Inside(machine, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition") = &make(u"SHGame.WeaponDefinition")), u"m_XFire").Get<bool>(u"m_Allowed") = true;
                in(shells, u"m_AmmoDef") = &make(u"SHGame.AmmoDefinition"), count(axe, u"m_Flags") = 8;
                in(axe, u"m_Mesh") = &make(u"Engine.SkeletalMeshComponent"), in(*in(axe, u"m_Mesh"), u"SkeletalMesh") = &make(u"Engine.SkeletalMesh");
                for (ScriptObject* one : { &shells, &axe })
                    more(bag, u"m_Slots").Get<ScriptObject*>(u"m_Item") = one, at(bag, u"m_Slots", 0).Get<int32_t>(u"m_Amount") = 5;
                const auto acts = [&](const char16_t* cls, int32_t id, int32_t index, const auto& with) {
                    ScriptObject& act = *(in(*p.body, u"m_ActiveAction") = &make(cls));
                    if (act.type->by_name.contains(name(u"m_AttachIndex")))
                        count(act, u"m_AttachIndex") = index;
                    with(act), hears(h, thing_note(id));
                };
                const auto called = [&](const char16_t* field) { return [&, field](ScriptObject& act) { Field<std::u16string>(machine, act, field) = u"AXE"; }; };
                const auto plain = [](ScriptObject&) {};
                const auto held_in = [&] { return (point(0).Get<ScriptObject*>(u"m_Item") == &axe) + 2 * (point(1).Get<ScriptObject*>(u"m_Item") == &axe); };
                acts(u"SHGame.PawnActionEquip", 4, 1, called(u"m_ItemName"));
                const bool out = held_in() == 2;
                acts(u"SHGame.PawnActionEquip", 5, 1, plain);
                const bool stays = held_in() == 2;
                acts(u"SHGame.PawnActionReload", 9, 1, plain);
                const bool loaded = count(axe, u"m_Ammo") == 1 && at(bag, u"m_Slots", 0).Get<int32_t>(u"m_Amount") == 4;
                acts(u"SHGame.PawnActionStand", 9, 1, plain), acts(u"SHGame.PawnActionUnequip", 5, 1, plain);
                const bool away = held_in() == 0 && !in(bag, u"m_Hidden") && count(axe, u"m_Ammo") == 1;
                acts(u"SHGame.PawnActionSwapItem", 4, 0, called(u"m_ItemID"));
                const bool swapped = held_in() == 1;
                acts(u"SHGame.PawnActionSwapItem", 5, 0, plain);
                const bool for_good = held_in() == 0 && !in(bag, u"m_Hidden");
                acts(u"SHGame.PawnActionSwapItem", 4, 0, called(u"m_ItemID")), acts(u"SHGame.PawnActionSwapItem", 5, 0, [&](ScriptObject& act) { yes(act, u"m_Hide") = true; });
                Expect(out && stays && loaded && away && swapped && for_good && held_in() == 0 && in(bag, u"m_Hidden") == &axe, "a thing comes out of the bag, is loaded, and goes back");

                ScriptObject& found = thing_called(u"pipe");
                in(found, u"m_WeaponSpec") = &make(u"SHGame.WeaponSpec"), Inside(machine, *in(found, u"m_WeaponSpec"), u"m_10Basic").Get<ScriptObject*>(u"m_Definition") = &make(u"SHGame.WeaponDefinition"), count(found, u"m_Flags") = 8, in(found, u"m_Mesh") = &make(u"Engine.SkeletalMeshComponent"), in(*in(found, u"m_Mesh"), u"SkeletalMesh") = &make(u"Engine.SkeletalMesh");
                const auto of_it = [&](bool puts_away) { return [&, puts_away](ScriptObject& act) { in(act, u"m_Item") = &found, yes(act, u"m_Unequip") = puts_away, in(*(in(act, u"m_Desc") = &make(u"SHGame.SHInteraction")), u"m_Target") = p.person; }; };
                acts(u"SHGame.PawnActionPickUp", 1, 0, of_it(false));
                const bool touched = in(found, u"m_Owner") == p.person;
                in(found, u"m_Owner") = nullptr;
                acts(u"SHGame.PawnActionPickUp", 5, 0, of_it(true));
                const bool before = list(bag, u"m_Slots").count == 2;
                acts(u"SHGame.PawnActionPickUp", 5, 0, of_it(false));
                Expect(touched && before && list(bag, u"m_Slots").count == 3 && in(found, u"m_Owner") == p.person, "what is found is touched, then kept");
                acts(u"SHGame.PawnActionEquip", 4, 0, called(u"m_ItemName")), acts(u"SHGame.PawnActionPickUp", 5, 0, of_it(true));
                Expect(held_in() == 0 && list(bag, u"m_Slots").count == 3, "unless the hand is only emptied for it");
                in(hands, u"m_InvManager") = nullptr;
            }
            const bool empty = says(u"SHGame.PawnActionReload", 9, "") && says(u"SHGame.PawnActionReload", 10, "");
            point(0).Get<ScriptObject*>(u"m_Weapon") = &weapon;
            const bool loads = says(u"SHGame.PawnActionReload", 9, "", 1) && says(u"SHGame.PawnActionStand", 9, "") && says(u"SHGame.PawnActionReload", 10, "");
            const bool clubs = says(u"SHGame.PawnActionAttackStandard", 8, "") && says(u"SHGame.PawnActionAttackStandard", 10, "") && says(u"SHGame.PawnActionAttackStandard", 6, "") &&
                               says(u"SHGame.PawnActionAttackStandard", 7, "", 0, 2);
            point(0).Get<ScriptObject*>(u"m_AttackF") = &shoots;
            Expect(empty && loads && says(u"SHGame.PawnActionReload", 10, "") && says(u"SHGame.PawnActionReload", 11, "") && says(u"SHGame.PawnActionStand", 10, ""), "loads a weapon");
            Expect(clubs && (count(weapon, u"m_Ammo") = 2, says(u"SHGame.PawnActionAttackStandard", 8, "a shot without something")) && (yes(shoots, u"m_EjectShell") = true, in(shoots, u"m_Weapon") = &weapon, says(u"SHGame.PawnActionAttackStandard", 10, "a shot without something")) && says(u"SHGame.PawnActionAttackStandard", 8, "", 0, 1) && says(u"SHGame.PawnActionAttackStandard", 10, "", 0, 2),
                   "shoots or throws it");
            point(0).Get<ScriptObject*>(u"m_Weapon") = nullptr;
            Expect(says(u"SHGame.PawnActionAttackStandard", 7, "", 0, 2) && says(u"SHGame.PawnActionAttackStandard", 7, "") && says(u"SHGame.PawnActionAttackStandard", 6, "", 0, 2) && says(u"SHGame.PawnActionAttackStandard", 8, "") &&
                       says(u"SHGame.PawnActionReload", 11, ""),
                   "if there is one");

            // Blows
            const auto blow = [&](int32_t id, const char* refused, ActionStatus after) { return says(u"SHGame.PawnActionAttackStandard", id, refused) && status(*in(*p.body, u"m_ActiveAction")) == after; };
            const bool none = blow(15, "", ActionStatus::New) && blow(19, "", ActionStatus::New);
            point(0).Get<ScriptObject*>(u"m_AttackM") = &strikes;
            const bool gives_up = blow(15, "", ActionStatus::Failed) && blow(16, "", ActionStatus::Failed) && blow(17, "", ActionStatus::New) && blow(18, "", ActionStatus::New) && blow(19, "", ActionStatus::New) && blow(14, "", ActionStatus::New);
            in(strikes, u"m_Weapon") = &weapon;
            const bool begins = blow(15, "something that it needs", ActionStatus::New) && blow(16, "something that it needs", ActionStatus::New) && blow(17, "", ActionStatus::New);
            in(strikes, u"m_AttackAction") = &weapon;
            Expect(none && gives_up && begins && blow(15, "", ActionStatus::New) && blow(17, "something that it needs", ActionStatus::New) && blow(18, "", ActionStatus::New), "each part of the body strikes for its own time");
            in(strikes, u"m_AttackAction") = nullptr;
            bool all = true;
            for (const auto& [bone, first] : { std::pair{ u"Jaw", 11 }, { u"LeftHand", 19 }, { u"MeleeSpecA", 23 }, { u"MeleeSpecB", 27 }, { u"MeleeSpecC", 31 } })
                point(0).Get<ScriptName>(u"m_Socket") = name(bone), all &= says(u"SHGame.PawnActionAttackStandard", first, "something that it needs") && says(u"SHGame.PawnActionAttackStandard", first - 1, "") && says(u"SHGame.PawnActionAttackStandard", first + 4, "");
            Expect(all, "also a jaw and other weapons that grow");

            // Who and when
            point(0).Get<ScriptObject*>(u"m_Item") = &weapon;
            ScriptObject& over = *(in(*p.body, u"m_ActiveAction") = &make(u"SHGame.PawnActionStand"));
            count(over, u"m_Status") = 3, hears(h, thing_note(3));
            count(*(in(*p.body, u"m_ActiveAction") = &make(u"SHGame.PawnActionDamage")), u"m_Status") = 3;
            Expect(fails([&] { hears(h, thing_note(3)); }, "something that they need"), "what is over does nothing, except for a blow that hit");
            count(*in(*p.body, u"m_ActiveAction"), u"m_Status") = 2;
            real(h.node(1), u"NodeTotalWeight") = 0.79f, hears(h, thing_note(3), 1);
            real(h.node(1), u"NodeTotalWeight") = 0.8f;
            const bool seen = fails([&] { hears(h, thing_note(3), 1); }, "something that they need");
            real(h.node(), u"NodeTotalWeight") = 0;
            const bool last = fails([&] { hears(h, thing_note(3)); }, "something that they need");
            p.state.playing = false, hears(h, thing_note(3)), p.state.playing = true, hears(h, thing_note(0));
            Expect(seen && last, "one that is hardly seen neither, unless the stage came to it last");
            HearNote(machine, p.state, thing_note(3), animation(p, 1));
            in(*p.mesh, u"Owner") = &thing(p, u"Engine.Actor", { 500, 0, 0 }, 5, 5), hears(h, thing_note(3)), in(*p.mesh, u"Owner") = p.person;
            in(*p.body, u"m_ActiveAction") = &make(u"SHGame.PawnActionDrop"), count(*in(*p.body, u"m_ActiveAction"), u"m_AttachIndex") = 2;
            const bool third = fails([&] { hears(h, thing_note(2)); }, "does not have");
            count(*in(*p.body, u"m_ActiveAction"), u"m_AttachIndex") = -1;
            Expect(third && fails([&] { hears(h, thing_note(2)); }, "does not have"), "hands are counted");

            in(*p.body, u"m_ActiveAction") = nullptr;
            ScriptObject &note = thing_note(9), &other = thing_note(9), &strange = thing_note(9);
            for (const auto& [which, time] : { std::pair{ &other, 0.25f }, { &note, 0.5f }, { &note, 0.75f } })
            {
                const Members entry = more(*in(h.node(), u"AnimSeq"), u"Notifies");
                entry.Get<ScriptObject*>(u"Notify") = which, entry.Get<float>(u"Time") = time;
            }
            real(note, u"m_Time") = real(strange, u"m_Time") = -1, hears(h, note), hears(h, other), hears(h, strange);
            Expect(real(note, u"m_Time") == 0.5f && real(other, u"m_Time") == 0 && real(strange, u"m_Time") == -1, "a note finds out once when it is");
            in(h.node(), u"AnimSeq") = nullptr;
            Expect(fails([&] { hears(h, strange); }, "of no animation"), "in its animation");
            in(h.node(), u"SkelComponent") = nullptr;
            Expect(fails([&] { hears(h, thing_note(3)); }, "of no mesh"), "of a mesh");
        }

        // ---- Joints ----

        void Joints()
        {
            const auto toggle = [&](bool aims, int32_t what, const char16_t* called, bool only_aiming, bool title = true) {
                auto one = born(title);
                Person& p = *one;
                ScriptObject &hand = control(p, u"Engine.SkelControlBase", u"LeftHandIK", u"root"), &elbow = control(p, u"Engine.SkelControlBase", u"Elbow", u"root"), &next = make(u"Engine.SkelControlBase");
                in(elbow, u"NextControl") = &next, named(next, u"ControlName") = name(u"Elbow"), real(next, u"BlendInTime") = real(next, u"BlendOutTime") = 0.5f;
                for (ScriptObject* c : { &hand, &elbow, &next })
                    real(*c, u"StrengthTarget") = real(*c, u"ControlStrength") = 0.5f;
                ScriptObject& note = called_note(u"SHGame.AnimNotifyToggleSkelControl", u"SkelControlName", called);
                byte(note, u"Operation") = uint8_t(what), yes(note, u"bEnableOnlyWhenAiming") = only_aiming;
                if (title)
                    yes(*p.mesh, u"bIsAiming") = aims, yes(*p.mesh, u"bIsLeftHandIK") = what == 1;
                HearNote(machine, p.state, note, *p.still);
                const int hands = title ? int(yes(*p.mesh, u"bIsLeftHandIK")) : 7;
                in(*p.mesh, u"Animations") = nullptr, HearNote(machine, p.state, note, *p.still); // without a tree nothing
                return std::array<float, 4>{ real(hand, u"StrengthTarget"), real(elbow, u"StrengthTarget"), real(next, u"StrengthTarget"), float(hands) };
            };
            using Four = std::array<float, 4>;
            Expect(toggle(false, 0, u"Elbow", false) == Four{ 0.5f, 1, 1, 0 } && toggle(false, 1, u"Elbow", false) == Four{ 0.5f, 0, 0, 1 }, "a note switches joints on and off");
            Expect(toggle(false, 0, u"Elbow", true) == Four{ 0.5f, 0.5f, 0.5f, 0 } && toggle(true, 0, u"Elbow", true) == Four{ 0.5f, 1, 1, 0 } && toggle(false, 1, u"Elbow", true) == Four{ 0.5f, 0, 0, 1 }, "some only while one aims");
            Expect(toggle(false, 2, u"Elbow", false) == Four{ 0.5f, 0.5f, 0.5f, 0 } && toggle(false, 0, u"Knee", false) == Four{ 0.5f, 0.5f, 0.5f, 0 }, "others not");
            Expect(toggle(false, 1, u"LeftHandIK", false)[3] == 0 && toggle(false, 1, u"LeftHandIK", false)[1] == 0.5f && toggle(false, 1, u"LeftHandIK", false, false) == Four{ 0, 0.5f, 0.5f, 7 }, "the left hand has its own way");
            Expect(toggle(false, 0, u"LeftHandIK", false, false) == Four{ 1, 0.5f, 0.5f, 7 } && toggle(false, 0, u"Elbow", true, false) == Four{ 0.5f, 1, 1, 7 }, "but not on other meshes");
        }

        // ---- What an animation does to people and things ----

        void Harm()
        {
            Hearer h = hearer(u"SHGame.AnimStateDrop", u"Item", { u"Hurts" }, u"SHGame.PawnActionAttackStandard");
            Person& p = h.p();
            with_bones(p);
            ScriptObject &note = make(u"SHGame.SHPawnDamageAnimNotify"), &weapon = make(u"SHGame.ThingDefinition"), &spot = make(u"Engine.SkeletalMeshSocket"), &enemy = thing(p, u"SHGame.SHPawn", { 50, 0, 42.19f }, 20, 40);
            put(*in(*p.mesh, u"SkeletalMesh"), u"Sockets", &spot), named(spot, u"SocketName") = name(u"chest"), yes(*in(*p.mesh, u"SkeletalMesh"), u"bUseSimpleLineCollision") = yes(hips_setup, u"bBlockZeroExtent") = yes(head_setup, u"bBlockZeroExtent") = true, named(spot, u"BoneName") = name(u"Hips"), vector(spot, u"RelativeScale") = { 1, 1, 1 };
            named(note, u"m_Socket") = name(u"chest"), count(note, u"m_DmgValue") = 12, in(note, u"m_DmgType") = kind(u"SHGame.SHDamageType"), byte(note, u"m_WpnChar") = 3, in(note, u"m_WpnDef") = nullptr;
            const auto hurts = [&](ScriptObject& whom) { // what they hear of: the only one
                ScriptObject& ears = told_of_harm(p);
                in(*p.person, u"Controller") = nullptr, in(whom, u"Controller") = p.mind;
                hears(h, note);
                const int32_t all = list(ears, u"m_OtherRequests").count;
                in(whom, u"Controller") = nullptr;
                return all == 1 ? std::optional(harm_in(ears, 0)) : std::nullopt;
            };
            const auto own = hurts(*p.person);
            Expect(own && own->Get<int32_t>(u"m_Damage") == 12 && own->Get<ScriptObject*>(u"m_Instigator") == p.person && own->Get<uint8_t>(u"m_WpnCharacter") == 3 && own->Get<ScriptName>(u"m_BoneName") == name(u"Hips") && own->Get<ScriptObject*>(u"m_Component") == p.mesh &&
                       own->Get<bool>(u"m_WithoutImpactSound") && own->Get<ScriptObject*>(u"m_DamageType") == kind(u"SHGame.SHDamageType"),
                   "an animation may hurt whoever plays it");

            // Whom they strike, or hold on to
            yes(note, u"m_ForEnemy") = yes(note, u"m_ImpactSfx") = true;
            Expect(!hurts(enemy) && machine.Warnings().size() == 1, "an enemy has to be there"), machine.ClearWarnings();
            in(enemy, u"Mesh") = p.mesh, in(*h.of, u"m_Target") = &enemy, real(*h.of, u"m_PowerAttackCharge") = 0.5f;
            const auto struck = hurts(enemy);
            in(*h.of, u"m_Target") = nullptr, (&Field<ScriptObject*>(machine, *p.person, u"m_PawnStateData"))[3] = &enemy;
            const auto held = hurts(enemy);
            Expect(struck && struck->Get<float>(u"m_PowerAttackCharge") == 0.5f && struck->Get<ScriptObject*>(u"m_Instigator") == p.person && !struck->Get<bool>(u"m_WithoutImpactSound") && held && held->Get<float>(u"m_PowerAttackCharge") == 0, "or whom they strike or hold");
            in(note, u"m_WpnDef") = &weapon;
            Expect(fails([&] { hurts(enemy); }, ""), "a weapon has to say how much it hurts");
            in(note, u"m_WpnDef") = nullptr, real(h.node(), u"NodeTotalWeight") = 0.05f;
            Expect(!hurts(enemy) && machine.Warnings().empty(), "but not if it is hardly seen");
            real(h.node(), u"NodeTotalWeight") = 1, named(note, u"m_Socket") = name(u"tail");
            Expect(!hurts(enemy) && machine.Warnings().size() == 1, "nor at a place that they do not have"), machine.ClearWarnings();
            named(note, u"m_Socket") = name(u"chest"), vector(spot, u"RelativeLocation") = { 0, 500, 0 };
            Expect(!hurts(enemy) && machine.Warnings().size() == 1, "nor beside them"), machine.ClearWarnings();
            in(enemy, u"Mesh") = nullptr;
            Expect(fails([&] { hurts(enemy); }, "without a body"), "and a body they must have");
        }

        void Links()
        {
            Hearer h = hearer(u"SHGame.AnimStateDrop", u"Item", { u"Takes" });
            Person& p = h.p();
            ScriptObject &mesh = *p.mesh, &person = *p.person, &skin = make(u"Engine.SkeletalMesh"), &crank = thing(p, u"Engine.Actor", { 100, 0, 0 }, 10, 10), &shape = make(u"Engine.StaticMeshComponent"), &second = make(u"Engine.StaticMeshComponent");
            ScriptObject &own = *(in(person, u"LightEnvironment") = &make(u"Engine.DynamicLightEnvironmentComponent")), &its = make(u"Engine.DynamicLightEnvironmentComponent");
            in(mesh, u"SkeletalMesh") = &skin, p.state.skeletons[&skin].bones = { name(u"root"), name(u"hand") }, p.state.skeletons[&skin].parents = { 0, 0 }, p.state.skeletons[&skin].rest = { {}, {} };
            put(crank, u"Components", &its);
            for (ScriptObject* one : { &shape, &second })
                put(crank, u"Components", one), put(its, u"AffectedComponents", one), in(*one, u"Owner") = &crank, vector(*one, u"Scale3D") = { 1, 1, 1 }, real(*one, u"Scale") = 1;
            const Members known = more(person, u"m_AnimLinkActors");
            known.Get<ScriptObject*>(u"m_Actor") = &crank, known.Get<ScriptName>(u"m_ActorNameId") = name(u"Crank");
            ScriptObject &link = called_note(u"SHGame.AnimNotifyActionPointLink", u"ActorNameId", u"Lever"), &ends = called_note(u"SHGame.AnimNotifyActionPointLink", u"ActorNameId", u"Crank");
            named(link, u"BoneName") = name(u"hand"), vector(link, u"RelativeLocation") = { 1, 2, 3 }, yes(ends, u"bUnlink") = yes(ends, u"bKeepTransformationOnUnlink") = true;
            hears(h, link);
            const bool nothing = !list(mesh, u"Attachments").count;
            named(link, u"ActorNameId") = name(u"Crank"), hears(h, link);
            const auto hangs = [&] { return std::array{ list(mesh, u"Attachments").count, list(mesh, u"ActionPointAttachments").count, list(its, u"AffectedComponents").count }; };
            Expect(nothing && hangs() == std::array{ 2, 2, 0 } && at(mesh, u"Attachments", 0).Get<ScriptName>(u"BoneName") == name(u"hand") && at(mesh, u"Attachments", 0).Get<Vector>(u"RelativeLocation") == Vector{ 1, 2, 3 } && in(shape, u"LightEnvironment") == &own,
                   "what somebody turns hangs on their hand for a while, in their light");
            Field<Matrix>(machine, shape, u"LocalToWorld") = Matrix::FromRotationAndOrigin({ 0, 16384, 0 }, { 110, 20, 0 }), hears(h, ends);
            Expect(hangs()[1] == 1 && hangs()[2] == 1 && Near(vector(shape, u"Translation"), { 10, 20, 0 }, 0.01f) && std::abs(Field<Rotator>(machine, shape, u"Rotation").yaw - 16384) < 2 && !in(shape, u"LightEnvironment"), "then it is the thing's again, where it was last");
            hears(h, ends);
            Expect(hangs()[1] == 0 && hangs()[2] == 2, "as in the original, a second part needs a second note");
        }

        // ---- The level ----

        auto event_of(ScriptObject& who, const char16_t* cls, const char16_t* field, const char16_t* what) -> ScriptObject&
        {
            ScriptObject& event = called_note(cls, field, what);
            yes(*(in(event, u"ParentSequence") = &make(u"Engine.Sequence")), u"bEnabled") = yes(event, u"bEnabled") = true;
            put(who, u"GeneratedEvents", &event), events.push_back(&event);
            for (int i = 0; i < 3; i++)
                more(event, u"OutputLinks");
            return event;
        }
        auto fired(ScriptObject& event) // how often, and which ways out
        {
            int all = count(event, u"TriggerCount") * 1000;
            for (int32_t i = 0; i < 3; i++)
                all += at(event, u"OutputLinks", i).Get<bool>(u"bHasImpulse") << i;
            return all;
        }

        void Scripts()
        {
            Hearer h = hearer(u"SHGame.AnimStateDrop", u"Item", { u"Drop" });
            Person& p = h.p();
            ScriptObject &one = event_of(*p.person, u"Engine.SeqEvent_AnimNotify", u"NotifyName", u"Bang"), &two = event_of(*p.person, u"Engine.SeqEvent_AnimNotify", u"NotifyName", u"Bang"),
                         &other = event_of(*p.person, u"Engine.SeqEvent_AnimNotify", u"NotifyName", u"Whisper"), &kind_of = event_of(*p.person, u"SHGame.SeqEvent_InteractionAnimNotify", u"m_NotifyID", u"Bang"),
                         &blank = event_of(*p.person, u"Engine.SeqEvent_AnimNotify", u"NotifyName", u"");
            put(*p.person, u"GeneratedEvents", nullptr);
            ScriptObject& note = called_note(u"Engine.AnimNotify_Kismet", u"NotifyName", u"Bang");
            yes(*p.info, u"bBegunPlay") = false, hears(h, note), yes(*p.info, u"bBegunPlay") = true;
            const bool early = !fired(one);
            hears(h, note);
            Expect(early && fired(one) == 1007 && fired(two) == 1007 && !fired(other) && !fired(kind_of) && in(one, u"Originator") == p.person && in(one, u"Instigator") == p.person, "the scripts of a level hear a note by its name");
            hears(h, called_note(u"Engine.AnimNotify_Kismet", u"NotifyName", u""));
            in(*p.mesh, u"Owner") = nullptr, hears(h, note);
            Expect(!fired(blank) && fired(one) == 1007, "if it has one and somebody plays it");
        }

        void Used()
        {
            Hearer h = hearer(u"SHGame.AnimStateDrop", u"Item", { u"Drop" });
            Person& p = h.p();
            ScriptObject &action = make(u"SHGame.PawnActionOpen"), &use = *(in(action, u"m_Desc") = &make(u"SHGame.SHInteraction")), &target = thing(p, u"SHGame.SHPickup", { 200, 0, 0 }, 5, 5);
            const ObjectVariable& data = *p.person->type->by_name.at(name(u"m_PawnStateData"));
            ScriptObject*& doing = reinterpret_cast<ScriptObject**>(p.person->data + data.offset)[14];
            in(use, u"m_Target") = &target, in(use, u"m_Instigator") = p.person;
            ScriptObject &mine = event_of(*p.person, u"SHGame.SeqEvent_InteractionAnimNotify", u"m_NotifyID", u"Click"), &its = event_of(target, u"SHGame.SeqEvent_InteractionAnimNotify", u"m_NotifyID", u"Click"),
                         &other = event_of(target, u"SHGame.SeqEvent_InteractionAnimNotify", u"m_NotifyID", u"Clack");
            ScriptObject& note = called_note(u"SHGame.SHInteractionAnimNotify", u"Id", u"Click");
            hears(h, note);
            const bool idle = !fired(mine) && !fired(its);
            doing = &action, p.state.playing = false, hears(h, note), p.state.playing = true;
            const bool quiet = !fired(mine) && !fired(its);
            hears(h, note);
            Expect(idle && quiet && fired(mine) == 1001 && fired(its) == 1001 && !fired(other) && in(mine, u"Originator") == &target && in(mine, u"Instigator") == p.person && in(its, u"Originator") == &target, "both sides of a use have scripts that hear of it");
            doing = &make(u"SHGame.PawnActionStand"), hears(h, note), doing = nullptr;
            Expect(fired(mine) == 1001, "while they use it");
            int32_t before = fired(its);
            bool all = true;
            for (const auto& [cls, field] : { std::pair{ u"SHGame.SHPickup", u"m_Interaction" }, { u"SHGame.SHPickupFactory", u"m_CurrInteraction" } })
            {
                ScriptObject& played = thing(p, cls, { 300, 0, 0 }, 5, 5);
                in(played, field) = &use, in(*p.mesh, u"Owner") = &played, hears(h, note);
                all &= fired(its) == before + 1000, before = fired(its);
            }
            in(*p.mesh, u"Owner") = &thing(p, u"Engine.Actor", { 400, 0, 0 }, 5, 5), hears(h, note), in(*p.mesh, u"Owner") = nullptr, hears(h, note);
            Expect(all && fired(its) == before, "a thing that is used has such notes too");

            // Whom a use tells
            const auto tells = [&](ScriptObject* what, const char16_t* text) { Persons::HearsWhenUsed(machine, p.state, what, name(text)); };
            tells(p.person, u"Click"), tells(nullptr, u"Click"), tells(&target, u"Click");
            machine.ClearWarnings(), tells(p.person, u"PlayDoorLock"), tells(p.person, u"playdoorunlock"), tells(p.person, u"PlayDoorOpen");
            Expect(machine.Warnings().size() == 2, "locks are heard near a door only"), machine.ClearWarnings();
        }

        void Doors()
        {
            Hearer h = hearer(u"SHGame.AnimStateDrop", u"Item", { u"Drop" });
            Person& p = h.p();
            ScriptObject &door = thing(p, u"SHGame.Door", { 100, 0, 40 }, 5, 40), &mesh = *(in(door, u"SkeletalMeshComponent") = &make(u"Engine.SkeletalMeshComponent")), &tree = *(in(mesh, u"Animations") = &make(u"Engine.AnimNodeBlendBase")),
                         &moves = make(u"Engine.AnimNodeBlendList");
            in(mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh"), in(mesh, u"Owner") = &door;
            named(moves, u"NodeName") = name(u"Swing"), put(mesh, u"AnimTickArray", &tree), put(mesh, u"AnimTickArray", &moves);
            ResizeArray(ElementOf(machine, moves, u"TargetWeight"), list(moves, u"TargetWeight"), 16);
            for (int i = 0; i < 16; i++)
                more(moves, u"Children").Get<ScriptObject*>(u"Anim") = &make(u"Engine.AnimNodeSequence");
            std::map<std::u16string, ScriptObject*> cues;
            for (const char16_t* one : { u"Check", u"Close", u"Latch", u"Lock", u"Open", u"Slam", u"Release", u"Unlock" })
                cues[one] = in(door, (std::u16string(u"Sound") + one).c_str()) = &make(u"Engine.SoundCue");
            const auto heard = [&] {
                std::u16string all;
                for (auto& [text, cue] : cues)
                    if (count(*cue, u"CurrentPlayCount"))
                        all += text, count(*cue, u"CurrentPlayCount") = 0;
                for (const char16_t* one : { u"AudioComponent", u"AudioComponentClose", u"AudioComponentLatch", u"AudioComponentRelease" })
                    in(door, one) = nullptr;
                return all;
            };
            ScriptObject& played = node(p, u"Engine.AnimNodeSequence");
            in(*p.mesh, u"Owner") = &door;
            bool all = true;
            for (const auto& [text, cue] : cues)
                for (const std::u16string& called : { text, u"PlayDoor" + text, u"playdoor" + text })
                {
                    ScriptObject& note = called_note(u"SHGame.AnimNotifyEntityBase", u"Id", called.c_str());
                    in(note, u"Node") = &note, HearNote(machine, p.state, note, played);
                    all &= heard() == text && !in(note, u"Node");
                }
            HearNote(machine, p.state, called_note(u"SHGame.AnimNotifyEntityBase", u"Id", u"Squeak"), played);
            Expect(all && in(door, u"AudioComponent") && heard().empty(), "a door has a sound for each of its notes");
            in(*p.mesh, u"Owner") = p.person, HearNote(machine, p.state, called_note(u"SHGame.AnimNotifyEntityBase", u"Id", u"Lock"), played);
            in(*p.mesh, u"Owner") = &thing(p, u"SHGame.SmashableActor", { 300, 0, 0 }, 5, 5);
            HearNote(machine, p.state, called_note(u"SHGame.AnimNotifyEntityBase", u"Id", u"Lock"), played);
            Expect(heard().empty(), "nobody else, and a thing that breaks without an animation neither"); // the others: found_things_test.cpp

            const auto tells = [&](const char16_t* text) {
                count(moves, u"ActiveChildIndex") = 15, byte(door, u"WingState") = 2;
                Persons::HearsWhenUsed(machine, p.state, &door, name(text));
                return count(moves, u"ActiveChildIndex");
            };
            Expect(tells(u"PlayDoorLock") == 15 && heard().empty(), "a door without a node hears nothing");
            named(door, u"NodeName") = name(u"Swing");
            Expect(tells(u"PlayDoorLock") == 15 && heard() == u"Lock", "people make it sound");
            for (const bool near_by : { true, false })
            {
                const Vector at = { near_by ? 60.0f : 600.0f, 0, 40 };
                Inside(machine, mesh, u"Bounds").Get<Vector>(u"Origin") = at, p.state.tree.Remove(mesh), p.state.tree.Add(mesh, { at, { 5, 5, 40 } }, false);
                for (const char16_t* const lock : { u"Lock", u"Unlock" })
                {
                    Persons::HearsWhenUsed(machine, p.state, p.person, name((std::u16string(u"PlayDoor") + lock).c_str()));
                    const std::u16string now = heard();
                    Expect(near_by ? now == lock : now.empty(), "and those who stand beside it");
                }
            }
            real(door, u"AutocloseTimeout") = 9;
            bool right = true;
            for (const bool to_min : { true, false })
            {
                yes(door, u"OpenToMin") = to_min;
                const int32_t side = to_min ? 0 : 1;
                right &= tells(u"NotifyOpenStart") == 4 + side && tells(u"NotifyPeekStart") == side && tells(u"NotifyUnpeekStart") == 6 + side && byte(door, u"WingState") == 2;
                yes(door, u"Autoclose") = !to_min;
                right &= tells(u"NotifyOpenFromPeekStart") == 2 + side && byte(door, u"WingState") == side && real(door, u"AutocloseTimer") == (to_min ? 0 : 9);
                right &= tells(u"NotifyCloseFrontLeft") == 8 && tells(u"NotifyCloseFrontRight") == 9 && tells(u"NotifyCloseBackLeft") == 10 && tells(u"NotifyCloseBackRight") == 11;
            }
            Expect(right && tells(u"NotifyNothing") == 15, "and move it");
        }

        void Holsters()
        {
            Hearer h = hearer(u"SHGame.AnimStateDrop", u"Item", { u"Drop" });
            Person& p = h.p();
            const auto says = [&](const char16_t* what) { hears(h, called_note(u"SHGame.SHAnimNotify_Pawn", u"m_ID", what)); };
            says(u"HideHolsteredItems"); // no hands
            ScriptObject &hands = *(in(*p.person, u"m_InventoryController") = &make(u"SHGame.Hands"));
            Expect(fails([&] { says(u"HideHolsteredItems"); }, "without a bag"), "things are in a bag");
            ScriptObject &bag = *(in(hands, u"m_InvManager") = &make(u"SHGame.Bag")), &away = make(u"SHGame.SHInventory_Weapon"), &held_one = make(u"SHGame.SHInventory_Weapon"), &lamp = make(u"SHGame.SHInventory_WeaponFlashlight");
            for (ScriptObject* one : { &away, &held_one, &lamp })
                more(bag, u"m_Slots").Get<ScriptObject*>(u"m_Item") = one, in(*one, u"m_Mesh") = &make(u"Engine.SkeletalMeshComponent");
            const auto hidden = [&](ScriptObject& one) -> bool& { return yes(*in(one, u"m_Mesh"), u"HiddenGame"); };
            yes(away, u"m_InHolster") = true;
            yes(*in(away, u"m_Mesh"), u"bAttached") = true, says(u"HideHolsteredItems");
            const bool hides = hidden(away) && !hidden(held_one) && yes(*in(away, u"m_Mesh"), u"bNeedsReattach");
            hidden(held_one) = true, says(u"Else"), says(u"ShowHolsteredItems");
            Expect(hides && !hidden(away) && hidden(held_one), "what is in a holster is hidden and shown");
            yes(lamp, u"m_InHolster") = true;
            const bool lit = fails([&] { says(u"HideHolsteredItems"); }, "a lamp on a weapon");
            yes(lamp, u"m_InHolster") = false, in(away, u"m_Mesh") = nullptr;
            const bool unseen = fails([&] { says(u"HideHolsteredItems"); }, "without something that it needs");
            more(bag, u"m_Slots");
            Expect(lit && unseen && fails([&] { says(u"HideHolsteredItems"); }, "with nothing"), "nor a lamp on a weapon, and nothing without a shape");
            in(*p.mesh, u"Owner") = nullptr, says(u"HideHolsteredItems");
        }

        // ---- Sounds ----

        void Sounds()
        {
            Hearer h = hearer(u"SHGame.AnimStateDrop", u"Item", { u"Drop", u"Drop" }, u"SHGame.PawnActionDrop");
            Person& p = h.p();
            EngineState& state = p.state;
            ScriptObject &engine = make(u"Engine.GameEngine"), &noises = make(u"SHGame.Noises"), &cue = make(u"Engine.SoundCue");
            state.engine = &engine, state.noises = &noises, yes(engine, u"bUseSound") = true;
            yes(*machine.DefaultObject(kind(u"Engine.AudioComponent")), u"bAllowSpatialization") = true, real(*machine.DefaultObject(kind(u"Engine.AudioComponent")), u"FadeOutTargetVolume") = 1;
            real(*machine.DefaultObject(kind(u"Engine.AudioComponent")), u"FadeOutStopTime") = -1;
            Field<Matrix>(machine, *p.mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 10, 20, 30 });
            reinterpret_cast<BoneAtom&>(more(*p.mesh, u"SpaceBases").Get<Quaternion>(u"Rotation")) = { {}, { 1, 2, 3 }, 1 };
            const auto played = [&] { return count(cue, u"CurrentPlayCount"); };
            const auto note = [&](const char16_t* bone = u"") -> ScriptObject& {
                ScriptObject& one = make(u"SHGame.SHSoundAnimNotify");
                in(one, u"m_SoundCue") = &cue, named(one, u"m_BoneName") = name(bone), yes(one, u"m_AllowOverlaps") = true, real(one, u"m_FTimeOnFailure") = 0.5f, real(one, u"m_FTimeOnStop") = 0.25f;
                return one;
            };
            const auto record = [&](int32_t i) { return at(noises, u"m_Records", i); };
            const auto sound = [&](int32_t i, int32_t k) -> ScriptObject& { return *record(i).InList(u"m_Sounds", k).Get<ScriptObject*>(u"m_Sound"); };
            const auto place = [&](ScriptObject& s) { return vector(s, u"Location"); };
            hears(h, note());
            Expect(played() == 1 && list(noises, u"m_Records").count == 1 && record(0).Get<ScriptObject*>(u"m_Actor") == p.person && record(0).Get<ScriptObject*>(u"m_Action") == h.of && record(0).Get<int32_t>(u"m_Status") == 0, "a sound belongs to what somebody does");
            {
                ScriptObject& s = sound(0, 0);
                const Members kept = record(0).InList(u"m_Sounds", 0);
                Expect(place(s) == Vector{ 10, 20, 30 } && !yes(s, u"bUseOwnerLocation") && yes(s, u"bAllowSpatialization") && yes(s, u"bAutoDestroy") && !yes(s, u"bIsUISound") && yes(s, u"bStopWhenOwnerDestroyed") && !yes(s, u"bShouldRemainActiveIfDropped") &&
                           kept.Get<float>(u"m_FTimeOnDestroy") == 0 && kept.Get<float>(u"m_FTimeOnFailure") == 0.5f && kept.Get<float>(u"m_FTimeOnStop") == 0.25f && kept.Get<bool>(u"m_AllowOverlaps") && kept.Get<int32_t>(u"m_Status") == 0,
                       "it comes from where they are");
            }
            ScriptObject &at_bone = note(u"root"), &nowhere = note(u"tail");
            real(at_bone, u"m_FTimeOnDestroy") = 2, yes(at_bone, u"bShouldRemainActiveIfDropped") = true;
            hears(h, at_bone), hears(h, nowhere);
            Expect(record(0).Get<ScriptArray>(u"m_Sounds").count == 3 && place(sound(0, 1)) == Vector{ 11, 22, 33 } && place(sound(0, 2)) == Vector{} && !yes(sound(0, 1), u"bStopWhenOwnerDestroyed") && yes(sound(0, 1), u"bShouldRemainActiveIfDropped"), "or one of their bones");

            // When it is not heard
            const auto silent = [&](const auto& before, const auto& after) {
                const int32_t was = played();
                before(), hears(h, note()), after();
                return played() == was;
            };
            const auto flag = [&](bool& what) { return silent([&] { what = true; }, [&] { what = false; }); };
            const bool hidden = flag(yes(*p.person, u"bHidden")), leaving = flag(yes(*p.person, u"bDeleteMe"));
            const bool over = silent([&] { count(*h.of, u"m_Status") = 3; }, [&] { count(*h.of, u"m_Status") = 2; }), nobody = silent([&] { in(*p.mesh, u"Owner") = nullptr; }, [&] { in(*p.mesh, u"Owner") = p.person; });
            const bool off = silent([&] { yes(engine, u"bUseSound") = false; }, [&] { yes(engine, u"bUseSound") = true; });
            const bool alone = silent([&] { record(0).InList(u"m_Sounds", 1).Get<bool>(u"m_AllowOverlaps") = false; }, [&] { record(0).InList(u"m_Sounds", 1).Get<bool>(u"m_AllowOverlaps") = true; });
            const int32_t was = played();
            ScriptObject& mute = note();
            in(mute, u"m_SoundCue") = nullptr, hears(h, mute), real(h.node(1), u"NodeTotalWeight") = 0.89f, hears(h, note(), 1);
            in(h.node(), u"SkelComponent") = nullptr, hears(h, note()), in(h.node(), u"SkelComponent") = p.mesh;
            const bool unseen = played() == was;
            real(h.node(1), u"NodeTotalWeight") = 0.9f, hears(h, note(), 1);
            const bool seen = played() == was + 1;
            real(h.node(), u"NodeTotalWeight") = 0, hears(h, note()), yes(*p.person, u"bHidden") = true;
            ScriptObject& always = note();
            yes(always, u"m_PlayIfHidden") = true, hears(h, always), yes(*p.person, u"bHidden") = false;
            Expect(hidden && leaving && over && nobody && off && unseen && seen && played() == was + 3, "somebody who is seen has to do something for it");
            ScriptObject& other_man = thing(p, u"Engine.Actor", { 500, 0, 0 }, 5, 5);
            record(0).Get<ScriptObject*>(u"m_Actor") = &other_man, record(0).InList(u"m_Sounds", 1).Get<bool>(u"m_AllowOverlaps") = false, hears(h, note());
            Expect(alone && played() == was + 4 && list(noises, u"m_Records").count == 2, "some sounds are heard alone, but others make their own");
            state.playing = false, in(*p.mesh, u"Owner") = nullptr, hears(h, note()), in(*p.mesh, u"Owner") = p.person, state.playing = true;
            Expect(played() == was + 5 && list(noises, u"m_Records").count == 2, "outside of the game a sound belongs to nobody");
            state.noises = nullptr, hears(h, note()), state.noises = &noises;
            Expect(played() == was + 6 && record(1).Get<ScriptArray>(u"m_Sounds").count == 1, "nor without a list");

            // One in the place of those before
            ScriptObject &next = note(), &silent_one = note();
            real(silent_one, u"m_FTimeOnStop") = -1, hears(h, silent_one), hears(h, note()), hears(h, note()), hears(h, note()), yes(next, u"m_StopPrevious") = true;
            yes(sound(1, 2), u"bFinished") = true, real(sound(1, 3), u"FadeOutTargetVolume") = 0, record(0).InList(u"m_Sounds", 0).Get<int32_t>(u"m_Status") = 0;
            in(*p.body, u"m_ActiveAction") = nullptr, hears(h, next);
            const auto fades = [&](int32_t i, int32_t k) { return real(sound(i, k), u"FadeOutTargetVolume") == 0 && real(sound(i, k), u"FadeOutStopTime") == 0.25f && record(i).InList(u"m_Sounds", k).Get<int32_t>(u"m_Status") == 1; };
            Expect(fades(1, 0) && !fades(1, 1) && !fades(1, 2) && !fades(1, 3) && fades(1, 4) && !fades(0, 0) && list(noises, u"m_Records").count == 3 && !fades(2, 0) && !record(2).Get<ScriptObject*>(u"m_Action"), "one takes the place of those before");
        }

        void SoundsEnd()
        {
            auto one = born();
            Person& p = *one;
            ScriptObject &noises = make(u"SHGame.Noises"), &cue = make(u"Engine.SoundCue");
            const auto add = [&](ScriptObject* actor, ScriptObject* action, std::vector<int> kinds) {
                const Members record = more(noises, u"m_Records");
                record.Get<ScriptObject*>(u"m_Actor") = actor, record.Get<ScriptObject*>(u"m_Action") = action, record.Get<int32_t>(u"m_Status") = 1;
                ScriptArray& sounds = record.Get<ScriptArray>(u"m_Sounds");
                InsertInArray(record.ElementOf(u"m_Sounds"), sounds, 0, int32_t(kinds.size()));
                for (int32_t i = 0; i < sounds.count; i++) // 0: heard; 1: none; 2: over; 3: over and kept; 4: fades already; 5: does not mind
                {
                    const Members entry = record.InList(u"m_Sounds", i);
                    const int kind = kinds[size_t(i)];
                    entry.Get<float>(u"m_FTimeOnDestroy") = kind == 5 ? -1.0f : 0.75f, entry.Get<float>(u"m_FTimeOnFailure") = kind == 5 ? -1.0f : 0.25f;
                    if (kind == 1)
                        continue;
                    ScriptObject& sound = *(entry.Get<ScriptObject*>(u"m_Sound") = &make(u"Engine.AudioComponent"));
                    in(sound, u"SoundCue") = &cue, yes(sound, u"bWasPlaying") = true, yes(sound, u"bFinished") = kind == 2 || kind == 3, yes(sound, u"bAutoDestroy") = kind != 3;
                    real(sound, u"FadeOutTargetVolume") = kind == 4 ? 0.0f : 1.0f, real(sound, u"FadeOutStopTime") = real(sound, u"FadeInStopTime") = -1;
                }
            };
            const auto entry = [&](int32_t i, int32_t k) { return at(noises, u"m_Records", i).InList(u"m_Sounds", k); };
            const auto until = [&](int32_t i, int32_t k) { return real(*entry(i, k).Get<ScriptObject*>(u"m_Sound"), u"FadeOutStopTime"); };
            const auto turn_over = [&] { TickNoteSounds(machine, p.state, noises); };
            const auto left = [&](int32_t i) { return at(noises, u"m_Records", i).Get<ScriptArray>(u"m_Sounds").count; };
            const auto how = [&](int32_t i) { return at(noises, u"m_Records", i).Get<int32_t>(u"m_Status"); };
            ScriptObject &action = make(u"SHGame.PawnActionDrop"), &kept = make(u"Engine.Object"), &gone = thing(p, u"Engine.Actor", { 500, 0, 0 }, 5, 5);
            (void)kept, yes(gone, u"bDeleteMe") = true;
            add(p.person, &action, { 0, 3, 5, 1, 2 });
            ScriptObject &stays = *entry(0, 0).Get<ScriptObject*>(u"m_Sound"), &halts = *entry(0, 1).Get<ScriptObject*>(u"m_Sound"), &last = *entry(0, 2).Get<ScriptObject*>(u"m_Sound");
            turn_over();
            Expect(left(0) == 2 && entry(0, 0).Get<ScriptObject*>(u"m_Sound") == &stays && entry(0, 1).Get<ScriptObject*>(u"m_Sound") == &last && !yes(halts, u"bWasPlaying") && yes(halts, u"bAutoDestroy") && yes(stays, u"bWasPlaying") && until(0, 0) == -1 && how(0) == 0,
                   "sounds that are over leave the list");
            count(action, u"m_Status") = 3, turn_over();
            const bool goes_on = until(0, 0) == -1 && how(0) == 0;
            count(action, u"m_Status") = 4, turn_over();
            Expect(goes_on && until(0, 0) == 0.25f && real(stays, u"FadeOutTargetVolume") == 0 && until(0, 1) == -1 && entry(0, 0).Get<int32_t>(u"m_Status") == 2 && entry(0, 1).Get<int32_t>(u"m_Status") == 2 && how(0) == 2, "what fails ends its sounds, except for some");
            real(stays, u"FadeOutTargetVolume") = 1, real(stays, u"FadeOutStopTime") = -1, turn_over();
            const bool once = until(0, 0) == -1;
            in(*p.mesh, u"Owner") = nullptr, at(noises, u"m_Records", 0).Get<ScriptObject*>(u"m_Actor") = &gone, turn_over();
            Expect(once && until(0, 0) == 0.75f && entry(0, 0).Get<int32_t>(u"m_Status") == 3 && how(0) == 3, "who goes does that too");
            ResizeArray(ElementOf(machine, noises, u"m_Records"), list(noises, u"m_Records"), 0);
            add(p.person, nullptr, { 1 }), add(nullptr, nullptr, { 0, 4 }), add(p.person, nullptr, {}), add(p.person, nullptr, { 0 });
            turn_over();
            Expect(list(noises, u"m_Records").count == 2 && left(0) == 1 && at(noises, u"m_Records", 0).Get<ScriptObject*>(u"m_Actor") == p.person && left(1) == 2 && until(1, 0) == 0.75f && until(1, 1) == -1 && entry(1, 1).Get<int32_t>(u"m_Status") == 0,
                   "and those without sounds are forgotten");
        }

        void Run()
        {
            Turning(), Fighting(), Falling(), Using(), Swapping(), Things(), Joints(), Harm(), Links(), Scripts(), Used(), Doors(), Holsters(), Sounds(), SoundsEnd();
        }
    };
}

int main() { return RunTest<Notes>(); }
