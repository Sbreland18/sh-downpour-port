// Which people, things and inputs the parts of a mind mean (conditions.h), with made-up ones and no game data. The comparison with the original is
// native/parity/mind_parity.inl.

#include "animation_notes.h"
#include "conditions.h"
#include "level_steps.h"
#include "mind_world.h"
#include "static_cameras.h"
#include "minds.h"

#include <cmath>

namespace
{
    using namespace MindTest;

    struct Test : MindWorld
    {
        ScriptObject& Kind(const char16_t* name) { return Make(u"SHGameAI.AIActorType" + std::u16string(name)); }
        bool Is(ScriptObject& kind, ScriptObject* who) { return IsOfKind(machine, state, kind, who); }
        ScriptObject& Weapon(uint8_t gun)
        {
            ScriptObject &weapon = Make(u"SHGame.SHInventory_Weapon"), &spec = Make(u"SHGame.SHInventoryDef_WeaponSpec");
            In(weapon, u"m_WeaponSpec") = &spec, In(weapon, u"m_Definition") = &Make(u"SHGame.SHInventoryDef"), In(weapon, u"m_Owner") = murphy;
            Inside(machine, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition") = &Make(u"SHGame.SHInventoryDef_Weapon"), Inside(machine, spec, u"m_30Fire").Get<uint8_t>(u"m_GunType") = gun;
            return weapon;
        }
        std::u16string& NameOf(ScriptObject& thing) { return Inside(machine, *In(thing, u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID"); }
        void May(ScriptObject& weapon, const char16_t* what, bool can) { Inside(machine, *Inside(machine, *In(weapon, u"m_WeaponSpec"), u"m_10Basic").Get<ScriptObject*>(u"m_Definition"), what).Get<bool>(u"m_Allowed") = can; }
        void Carry(ScriptObject& item, int32_t amount = 1)
        {
            const Members slot = More(*bag, u"m_Slots");
            slot.Get<ScriptObject*>(u"m_Item") = &item, slot.Get<int32_t>(u"m_Amount") = amount;
        }

        void Kinds()
        {
            ScriptObject &direct = Kind(u"Direct"), &any = Kind(u"DirectObject"), &both = Kind(u"Indirect"), &none = Kind(u"None"), &all = Kind(u"Whatever");
            Put(direct, u"m_ActorType", { Class(u"SHGame.SHPawn"), Class(u"SHGame.SHPlayerPawn") }), Put(any, u"m_ObjectType", { Class(u"SHGame.SHInventory") });
            ScriptObject &enemy = Person(u"SHGame.SHPawn"), &gun = Weapon(1);
            const bool every = Is(direct, murphy) && !Is(direct, &enemy) && !Is(direct, nullptr);
            Byte(direct, u"m_Operation") = 1;
            const bool one = Is(direct, &enemy) && !Is(direct, info);
            Byte(direct, u"m_Operation") = 2;
            Expect(every && one && !Is(direct, murphy) && Is(any, &gun) && !Is(any, murphy), "people and things of a class");
            Byte(direct, u"m_Operation") = 1, Put(both, u"m_SubTest", { &direct, &any });
            const bool not_both = !Is(both, murphy);
            Byte(both, u"m_Operation") = 1;
            Expect(not_both && Is(both, murphy) && Is(both, &gun) && !Is(both, info), "several kinds");
            Expect(Is(all, nullptr) && Is(none, nullptr) && !Is(none, info), "whoever it is, and nobody");
            Yes(none, u"m_Negated") = true;
            Expect(Is(none, info) && !Is(none, nullptr), "anybody");
            Expect(Refused([&] { Is(Make(u"SHGameAI.AIActorTypeBase"), murphy); }, "another kind"), "a kind that nobody knows");

            ScriptObject &broken = Kind(u"SmashableActor"), &vase = Make(u"SHGame.SmashableActor"), &named = Kind(u"ItemID");
            Byte(broken, u"m_SmashableState") = 2;
            const bool whole = !Is(broken, &vase);
            Byte(vase, u"State") = 2, NameOf(gun) = u"Pistol", Text(named) = u"pistol";
            const bool right = Is(named, &gun) && !Is(named, murphy);
            Text(named) = u"Rifle";
            Expect(whole && Is(broken, &vase) && !Is(broken, &gun) && right && !Is(named, &gun), "what is broken, and what has a name");

            // Weapons
            ScriptObject& weapon = Kind(u"Weapon");
            const auto fits = [&](uint8_t way, uint8_t loaded = 0) { return Byte(weapon, u"m_WeaponType") = way, Byte(weapon, u"m_FireAmmo") = loaded, Is(weapon, &gun); };
            const bool nothing = !fits(0) && !fits(1) && !fits(2) && !fits(3) && !Is(weapon, murphy);
            May(gun, u"m_XFire", true), May(gun, u"m_XMelee", true);
            const bool empty = fits(0) && !fits(1) && fits(2) && !fits(2, 1) && !fits(2, 2) && !fits(2, 3);
            for (const auto& [type, amount] : { std::pair{ uint8_t(2), 5 }, std::pair{ uint8_t(1), 0 } })
            {
                ScriptObject& ammo = Make(u"SHGame.SHInventory_Ammo");
                Byte(*(In(ammo, u"m_AmmoDef") = &Make(u"SHGame.SHInventoryDef_Ammo")), u"m_GunType") = type, Carry(ammo, amount);
            }
            Carry(gun);
            const bool wrong = !fits(2, 2);
            Whole(gun, u"m_Ammo") = 1, InList(machine, *bag, u"m_Slots", List(*bag, u"m_Slots"), 1).Get<int32_t>(u"m_Amount") = 3;
            Expect(nothing && empty && wrong && fits(2, 1) && fits(2, 2), "what a weapon can do, and whether it is loaded");
            In(gun, u"m_Owner") = info;
            Expect(!fits(2, 2), "one that nobody has");
        }
        std::u16string& Text(ScriptObject& kind) { return Of<std::u16string>(kind, u"m_ItemID"); }

        void Places()
        {
            ScriptObject &enemy = Person(u"SHGame.SHPawn", { 100, 0, 0 }), &volume = Make(u"SHGame.SHWaterVolume"), &inside = Kind(u"InVolume"), &water = Kind(u"Direct");
            Put(water, u"m_ActorType", { Class(u"SHGame.SHWaterVolume") }), In(inside, u"m_SupportedVolumes") = &water;
            const bool dry = !Is(inside, &enemy) && !Is(inside, &Weapon(0));
            Put(enemy, u"Touching", { info, &volume });
            Expect(dry && Is(inside, &enemy), "somebody in the water");

            const auto of_mind = [&](ScriptObject& kind) -> ScriptObject& { return In(kind, u"m_BrainWrapper") = mind, kind; };
            ScriptObject &sphere = Make(u"SHGameAI.SHAISphereOfInfluence"), &near_me = of_mind(Kind(u"InMySphere")), &seen = Agent(&sphere, u"SHGameAI.AIAgentZone"), &round = Make(u"SHGameAI.SHAIAreaCoveringSphere"), &tall = Make(u"SHGameAI.SHAIAreaCoveringCylinder");
            const bool nowhere = !Is(near_me, &enemy);
            Put(*me, u"m_PotencialSpheresOfInfluence", { &Agent(nullptr, u"SHGameAI.AIAgentZone"), &Agent(info, u"SHGameAI.AIAgentZone"), &seen });
            Real(round, u"m_Radius") = 120, Real(tall, u"m_Radius") = 120, Real(tall, u"m_Height") = 10, In(sphere, u"m_AreaCovering") = &round;
            const bool off = !Is(near_me, &enemy);
            Yes(sphere, u"m_IsEnabled") = true;
            const bool in_ball = Is(near_me, &enemy);
            Way(enemy, u"Location") = { 100, 0, 70 };
            const bool above = !Is(near_me, &enemy);
            In(sphere, u"m_AreaCovering") = &tall;
            const bool above_cylinder = !Is(near_me, &enemy);
            Way(enemy, u"Location") = { 100, 60, 0 };
            const bool beside = Is(near_me, &enemy);
            Way(enemy, u"Location") = { 110, 60, 0 };
            Expect(nowhere && off && in_ball && above && above_cylinder && beside && !Is(near_me, &enemy), "somebody in a sphere of influence");
            Way(enemy, u"Location") = { 100, 0, 0 };
            In(near_me, u"m_SphereOfInfluence") = Class(u"SHGameAI.SHAISphereOfInfluenceSpeedLimiter");
            const bool other = !Is(near_me, &enemy);
            In(near_me, u"m_SphereOfInfluence") = nullptr, In(sphere, u"m_AreaCovering") = &Make(u"SHGameAI.SHAIAreaCoveringVolume");
            const bool no_volume = !Is(near_me, &enemy);
            In(sphere, u"m_AreaCovering") = &Make(u"SHGameAI.SHAIAreaCovering");
            Expect(other && no_volume && !Is(near_me, &enemy), "not in one of another kind or without a shape");

            ScriptObject& above_me = of_mind(Kind(u"ZAngleTo"));
            Way(enemy, u"Location") = { 100, 0, 100 }, Real(above_me, u"m_DesiredAngle") = 44;
            const auto angle = [&](uint8_t how) { return Byte(above_me, u"m_Operation") = how, Is(above_me, &enemy); };
            const bool steep = !angle(0) && !angle(1) && !angle(2) && angle(3) && angle(4) && !angle(5);
            Way(enemy, u"Location") = {}, Real(above_me, u"m_DesiredAngle") = 0;
            const bool here = angle(2) && angle(1) && !angle(0);
            Way(enemy, u"Location") = { 0, 0, 1 }, Real(above_me, u"m_DesiredAngle") = 90;
            Expect(steep && here && angle(2), "how high somebody is");

            // Where things are
            ScriptObject &made_up = Make(u"SHGameAI.AIAgentPseudoActor"), &use = Agent(&enemy, u"SHGameAI.AIAgentInteract");
            Way(made_up, u"m_PseudoPosition") = { 5, 6, 7 };
            const auto at = [&](ScriptObject& o) { return PlaceOf(machine, o); };
            Expect(at(made_up) == Vector{ 5, 6, 7 } && at(use) == Vector{ 0, 0, 41 } && Refused([&] { at(Make(u"SHGameAI.AIAgentInventory")); }, "of another kind"), "where what a mind knows is");
        }

        void Things()
        {
            ScriptObject &first = Weapon(0), &back = Weapon(1), &hidden = Weapon(2), &kind = Kind(u"ItemID");
            const auto held = [&](uint8_t where, ScriptObject* what = nullptr) { return ThingsHeld(machine, state, *me, where, what); };
            using All = std::vector<ScriptObject*>;
            Expect(held(3).empty(), "an empty bag");
            Whole(back, u"m_AttachPointIndex") = 1, Whole(hidden, u"m_AttachPointIndex") = 2, Yes(back, u"m_InHolster") = true, In(*bag, u"m_Hidden") = &hidden, NameOf(back) = Text(kind) = u"Rifle";
            Carry(first), Carry(back), Carry(hidden);
            Expect(held(0) == All{ &first } && held(1) == All{ &back } && held(2) == All{ &hidden } && held(3) == All{ &hidden, &back, &first } && held(4).empty() && held(3, &kind) == All{ &back }, "what is in the hand, on the back or hidden");
            In(*murphy, u"m_InventoryManager") = nullptr;
            Expect(held(3).empty(), "no bag");
            In(*murphy, u"m_InventoryManager") = bag;

            // The player's inputs
            std::vector<ScriptObject*> inputs;
            const auto add = [&](const char16_t* name, ScriptObject* what = nullptr, bool uses = false) -> ScriptObject& {
                ScriptObject& one = Make(uses ? u"SHGame.SHAIServiceRequestInputInteract" : u"SHGame.SHAIServiceRequestInput");
                Of<ScriptName>(one, u"m_ID") = Name(name), In(one, uses ? u"m_InteractionAgent" : u"m_ContextDependentVariable") = what;
                return *inputs.emplace_back(&one);
            };
            const auto id = [&](const char16_t* what, const char16_t* name) -> ScriptObject& {
                ScriptObject& one = Make(u"SHGameAI.SHAIPlayerInput" + std::u16string(what));
                Of<ScriptName>(one, u"m_InputID") = Name(name);
                return one;
            };
            ScriptObject& holder = Make(u"SHGameAI.UtilArrayOfAgents");
            const auto meant = [&](ScriptObject& one) { return Put(holder, u"m_Array", inputs), InputMeant(machine, state, one, List(holder, u"m_Array"), *actions); };
            add(u"Use"), add(u"Attack"), add(u"Use"), add(u"Release"), add(u"Equip", &back), add(u"Equip", &first), add(u"Equip");
            ScriptObject &released = id(u"IDAttackReleased", u"Release"), &equip = id(u"Equip", u"Equip");
            Of<ScriptName>(released, u"m_AttackID") = Name(u"Attack"), In(equip, u"m_ItemType") = &kind;
            const bool waits = meant(released) == -1;
            Of<ScriptName>(released, u"m_AttackID") = Name(u"Other");
            Expect(meant(id(u"ID", u"Use")) == 2 && meant(id(u"ID", u"None of these")) == -1 && waits && meant(released) == 3 && meant(equip) == 4, "the last input of a name, letting go of an attack, and taking something in hand");
            ScriptObject &pistol = Make(u"SHGame.SHPickup"), &door = Agent(info, u"SHGameAI.AIAgentInteract"), &lies = Agent(&pistol, u"SHGameAI.AIAgentInteract");
            Byte(door, u"m_InteractionId") = 10, Byte(lies, u"m_InteractionId") = 7;
            add(u"Act", &lies, true), add(u"Act", &door, true), add(u"Act", nullptr, true);
            const auto with = [&](ScriptObject& one, std::initializer_list<uint8_t> ways) -> ScriptObject& {
                ResizeArray(ElementOf(machine, one, u"m_InteractionIds"), List(one, u"m_InteractionIds"), int32_t(ways.size())), std::copy(ways.begin(), ways.end(), reinterpret_cast<uint8_t*>(List(one, u"m_InteractionIds").data));
                return one;
            };
            ScriptObject &acts = id(u"Interaction", u"Act"), &others = id(u"InteractionAnyBut", u"Act");
            const bool those = meant(with(acts, { 7, 8 })) == 7 && meant(with(acts, { 9 })) == -1 && meant(with(others, { 10 })) == 7 && meant(with(others, { 10, 7 })) == -1;
            Yes(acts, u"m_InteractionsExcludeRequired") = true;
            Expect(those && meant(with(acts, { 7 })) == 8, "ways to use what is there");
            ScriptObject &takes = id(u"InteractionPickUp", u"Act"), &same = Kind(u"ItemID");
            In(takes, u"m_ItemTypeCheck") = &Kind(u"Whatever"), In(takes, u"m_IDChecker") = &same, In(pistol, u"m_Item") = &first;
            const bool any = meant(takes) == 7;
            Yes(takes, u"m_ItemIDInInventoryCheckRequired") = true, NameOf(first) = u"Pistol";
            const bool has = meant(takes) == 7;
            Put(*bag, u"m_Slots");
            const bool has_not = meant(takes) == -1;
            In(takes, u"m_ItemTypeCheck") = &kind;
            Expect(any && has && has_not && meant(takes) == -1, "taking what one has already");
            Expect(Refused([&] { meant(Make(u"SHGameAI.SHAIPlayerInputAndActionSimple")); }, "another kind"), "an input of an unknown kind");
        }
        // Conditions, and wishes that depend on them
        ScriptObject& Judge(const char16_t* kind) { return Part(kind); }
        bool Holds(ScriptObject& condition) { return HoldsAsWanted(machine, state, condition); }
        void Begin(ScriptObject& thought) { BeginJudging(machine, state, thought); }
        void GoOn(ScriptObject& thought) { GoOnJudging(machine, state, thought); }

        void Conditions()
        {
            Real(*now, u"m_Time") = 20;
            ScriptObject &spared = Judge(u"SHGameAI.SHAIStateStunImunity"), &until = Make(u"SHGameAI.SHAIMemStunImunityInfo");
            const bool not_yet = !Holds(spared);
            KeepInMind(machine, state, *memory, Name(u"AI_StunImunity"), &until), Real(until, u"m_EndImunity") = 21;
            const bool is_spared = Holds(spared);
            Real(until, u"m_EndImunity") = 20;
            Expect(not_yet && is_spared && !Holds(spared), "who cannot be stunned for a while");

            // What the mind keeps, or all minds together
            ScriptObject &kept = Judge(u"SHGameAI.SHAIStateMemDataPresent"), &typed = Judge(u"SHGameAI.SHAIStateMemTypedDataPresent"), &number = Make(u"SHGameAI.SHAIHolderFloat");
            Of<ScriptName>(kept, u"m_MemoryTag") = Of<ScriptName>(typed, u"m_MemoryTag") = Name(u"Thing"), In(typed, u"m_DataType") = Class(u"SHGame.SHPawn");
            const bool no_memory = !Holds(kept);
            Begin(kept), Begin(typed);
            const bool nothing = !Holds(kept) && !Holds(typed);
            KeepInMind(machine, state, *memory, Name(u"Thing"), &number);
            const bool there = Holds(kept) && !Holds(typed);
            In(typed, u"m_DataType") = nullptr;
            Expect(no_memory && nothing && there && Holds(typed), "whether something is kept in mind");
            AddTo(*for_all, u"Memory", Make(u"SHGameAI.SHAIServiceMemoryBase"));
            Byte(kept, u"m_MemoryType") = 1, Begin(kept);
            const bool shared = In(kept, u"m_Memory") && In(kept, u"m_Memory") != memory;
            Byte(kept, u"m_MemoryType") = 2, Begin(kept);
            Expect(shared && !In(kept, u"m_Memory"), "whose memory it is");
            ScriptObject& compare = Judge(u"SHGameAI.SHAIStateMemTypedDataCompare_Float");
            Byte(compare, u"m_CmpOp") = 4, Real(compare, u"m_CmpVal") = 2, Real(number, u"m_Value") = 5, Begin(compare);
            const bool unnamed = !Holds(compare);
            Of<ScriptName>(compare, u"m_MemRec") = Name(u"Thing"), Yes(compare, u"m_DirectCompare") = true;
            const bool direct = Holds(compare);
            Yes(compare, u"m_DirectCompare") = false, Begin(compare);
            const bool same = !Holds(compare);
            Real(number, u"m_Value") = 8;
            Expect(unnamed && direct && same && Holds(compare) && !Holds(compare), "a number, or how much it changes");
            ScriptObject& late = Judge(u"SHGameAI.SHAIStateTimeStampExpired");
            Begin(late);
            const bool no_time = Holds(late);
            Of<ScriptName>(late, u"m_TimeStampName") = Name(u"Thing");
            const bool over = Holds(late);
            Real(number, u"m_Value") = 11;
            Expect(no_time && over && !Holds(late), "a time that is over");

            // An enemy in the middle of the picture
            ScriptObject &sees = Judge(u"SHGameAI.SHAIStateEnemyVisibleByPlayer"), &enemy = Person(u"SHGame.SHPawn", { 300, 0, 0 }), &his = Agent(&enemy), &wrong = Kind(u"None");
            Real(sees, u"m_Distance") = 200, Real(*input, u"m_CameraFOV") = 40, Way(*input, u"m_CameraRotation") = { 1, 0, 0 }, Put(*memory, u"m_MyEnemies", { nullptr, &his });
            const bool far_away = !Holds(sees);
            Real(sees, u"m_Distance") = 400, Real(enemy, u"LastRenderTime") = 22;
            const bool long_ago = !Holds(sees);
            Real(enemy, u"LastRenderTime") = 20, In(sees, u"m_EnemyType") = &wrong;
            const bool of_another_kind = !Holds(sees);
            In(sees, u"m_EnemyType") = nullptr;
            const bool drawn = Holds(sees);
            Byte(sees, u"m_VisibilityType") = 1;
            const bool ahead = Holds(sees);
            Way(*input, u"m_CameraRotation") = { 0, 1, 0 };
            const bool aside = !Holds(sees);
            Way(*input, u"m_CameraPosition") = { 300, 0, 0 };
            Expect(far_away && long_ago && of_another_kind && drawn && ahead && aside && !Holds(sees), "whether the player sees an enemy");

            // What the camera does
            ScriptObject &camera = Judge(u"SHGameAI.SHAIStateCamera"), &mode = *Class(u"SHGame.CameraMode"), &zoomed = *Class(u"SHGame.CameraModeLinked"), &normal = *Class(u"SHGame.CameraModeReverse");
            In(*input, u"m_CameraMode") = &mode;
            const bool none = !Holds(camera);
            In(Default(u"SHGame.CameraMode"), u"NormalMode") = &normal, In(camera, u"m_CameraMode") = &mode;
            const bool this_one = Holds(camera);
            In(camera, u"m_CameraMode") = &normal;
            const bool stands_for = Holds(camera);
            In(camera, u"m_CameraMode") = &zoomed;
            Expect(none && this_one && stands_for && !Holds(camera), "how the camera moves");

            // Attacks
            ScriptObject &attacks = Judge(u"SHGameAI.SHAIStateIsAtacking"), &blow = Make(u"SHGame.PawnActionAttackStandard");
            const bool peace = !Holds(attacks);
            In(*body, u"m_AttackInProgress") = &Agent(&blow, u"SHGameAI.AIAgentActor");
            const auto attack = [&](uint8_t type, const char16_t* wanted) {
                for (const char16_t* one : { u"m_Fire", u"m_Melee", u"m_Throw", u"m_Special" })
                    Yes(attacks, one) = std::u16string(one) == wanted;
                return Byte(blow, u"m_Type") = type, Holds(attacks);
            };
            Yes(attacks, u"m_PowerChargeGreaterThenOrEqual") = true, Real(attacks, u"m_PowerChargeValue") = 0.5f;
            const bool weak = !attack(1, u"m_Melee");
            Real(blow, u"m_PowerAttackCharge") = 0.5f;
            const bool strong = attack(1, u"m_Melee") && attack(0, u"m_Fire") && attack(2, u"m_Throw") && !attack(1, u"m_Fire") && !attack(1, u"m_Special");
            In(*body, u"m_AttackInProgress") = &Agent(&Make(u"SHGame.PawnActionAttackSpecial"), u"SHGameAI.AIAgentActor");
            Expect(peace && weak && strong && attack(0, u"m_Special") && !attack(0, u"m_Fire"), "what attack goes on");

            // Harm that is about to be done
            ScriptObject &hurts = Judge(u"SHGameAI.SHAIStateDamageRequest"), &request = Make(u"SHGameAI.SHAIServiceRequestDamage"), &harm = Make(u"SHGame.PawnActionDamage");
            Put(*input, u"m_OtherRequests", { &number });
            const bool unhurt = !Holds(hurts);
            Put(*input, u"m_OtherRequests", { &number, &request }), In(request, u"m_DamageInfo") = &harm;
            const bool any = Holds(hurts);
            Yes(hurts, u"m_CheckDamageTypeRequired") = true, In(hurts, u"m_DamageType") = Class(u"SHGame.SHPawn");
            const bool no_type = !Holds(hurts);
            Inside(machine, harm, u"m_PawnDamageInfo").Get<ScriptObject*>(u"m_DamageType") = Class(u"SHGame.SHPlayerPawn");
            const bool its_type = Holds(hurts);
            Yes(hurts, u"m_CheckAttackTypeRequired") = true, Byte(hurts, u"m_AttackType") = 3;
            const bool other_attack = !Holds(hurts);
            Inside(machine, harm, u"m_PawnDamageInfo").Get<uint8_t>(u"m_OriginalAttackType") = 3;
            Expect(unhurt && any && no_type && its_type && other_attack && Holds(hurts), "harm of a kind");

            // What one has and does
            ScriptObject &has = Judge(u"SHGameAI.SHAIStateInventory"), &gun = Weapon(0);
            Byte(has, u"m_ItemPlacement") = 3;
            const bool empty = !Holds(has);
            Carry(gun);
            const bool some = Holds(has);
            In(*now, u"m_Me") = nullptr;
            const bool nobody = !Holds(has);
            In(*now, u"m_Me") = me;
            ScriptObject &presses = Judge(u"SHGameAI.SHAIStateInputRequest"), &key = Make(u"SHGame.SHAIServiceRequestInput"), &id = Make(u"SHGameAI.SHAIPlayerInputID");
            Of<ScriptName>(key, u"m_ID") = Of<ScriptName>(id, u"m_InputID") = Name(u"Use"), Put(*input, u"m_InputRequestsBuffered", { &key });
            const bool no_id = !Holds(presses);
            In(presses, u"m_InputID") = &id;
            Expect(empty && some && nobody && no_id && Holds(presses), "what one carries, and which button is pressed");
            ScriptObject& does = Judge(u"SHGameAI.SHAIStatePlayerCommandInProgress");
            const bool idle = !Holds(does);
            More(*input, u"m_ActualPlayerCommands").Get<ScriptName>(u"m_SemanticTag") = Name(u"Open");
            const bool busy = Holds(does);
            Yes(does, u"m_SemanticTagCheckRequired") = true;
            const bool other = !Holds(does);
            Of<ScriptName>(does, u"m_SemanticTag") = Name(u"Open");
            Expect(idle && busy && other && Holds(does), "a command that goes on");
            ScriptObject &in_sphere = Judge(u"SHGameAI.SHAIStateIsInSphereOfInfluence"), &sphere = Make(u"SHGameAI.SHAISphereOfInfluence");
            const bool outside = !Holds(in_sphere);
            Put(*me, u"m_SpheresOfInfluence", { &Agent(nullptr, u"SHGameAI.AIAgentZone"), &Agent(&sphere, u"SHGameAI.AIAgentZone") });
            const bool inside = Holds(in_sphere);
            In(in_sphere, u"m_SphereOfInfluence") = Class(u"SHGameAI.SHAISphereOfInfluenceSpeedLimiter");
            ScriptObject &on_point = Judge(u"SHGameAI.SHAIStateIsOnActionPoint"), &point = Make(u"SHGame.ActionPoint2");
            const bool elsewhere = !Holds(on_point);
            In(*now, u"m_ActionPoint") = &Agent(&point, u"SHGameAI.AIAgentActor");
            const bool there_now = Holds(on_point);
            In(on_point, u"m_Entity") = Class(u"SHGame.ActionPoint2_Trajectory");
            const bool not_that = !Holds(on_point);
            In(on_point, u"m_Entity") = Class(u"SHGame.ActionPoint2");
            Expect(outside && inside && !Holds(in_sphere) && elsewhere && there_now && not_that && Holds(on_point), "spheres of influence and places");
            ScriptObject& lit = Judge(u"SHGameAI.SHAIStateInFlashlightCone");
            const bool dark = !Holds(lit);
            In(*now, u"m_Me") = nullptr;
            Expect(dark && !Holds(lit), "nobody has a lamp");
            Expect(Refused([&] { Holds(*info); }, "that is none"), "what is no condition");
            ScriptObject& stands = Judge(u"SHGameAI.SHAIStateBasedOn");
            const bool nowhere = !Holds(stands);
            In(*now, u"m_BasedOn") = &Agent(&Make(u"SHGame.ActionPoint2"), u"SHGameAI.AIAgentActor");
            const bool anywhere = Holds(stands);
            In(stands, u"m_BaseType") = Class(u"SHGame.SHPawn");
            const bool not_on_somebody = !Holds(stands);
            In(stands, u"m_BaseType") = Class(u"SHGame.ActionPoint2");
            Expect(nowhere && anywhere && not_on_somebody && Holds(stands), "on what somebody stands"), In(*now, u"m_BasedOn") = nullptr;
        }

        void Wishes()
        {
            // A condition that has to last
            ScriptObject &lasts = Judge(u"OurGameAICommon.AIStateIsInStateForTimePeriod"), &calm = Judge(u"SHGameAI.SHAIStateCinematicMode");
            Put(lasts, u"m_MyStates", { &calm }), Real(*now, u"m_Time") = 20, Inside(machine, lasts, u"m_DesiredPeriod").Get<float>(u"m_Value") = 5;
            Begin(lasts);
            const bool before = !Yes(lasts, u"m_StateValidInLastTick") && !Holds(lasts);
            Yes(*now, u"m_CinematicMode") = true, GoOn(lasts);
            const bool since = Real(lasts, u"m_ValidSince") == 20 && Real(lasts, u"m_LastDesiredPeriod") == 5 && !Holds(lasts);
            Real(*now, u"m_Time") = 26, GoOn(lasts);
            const bool long_enough = Holds(lasts) && Real(lasts, u"m_ValidSince") == 20;
            Begin(lasts);
            Expect(before && since && long_enough && std::abs(Real(lasts, u"m_ValidSince") - 25.9f) < 1e-4f, "a condition that lasts for a while");

            // The strongest of several wishes, each with what is done for it
            std::vector<ScriptObject*> wishes, deeds;
            for (const float strength : { 1.0f, 3.0f })
            {
                ScriptObject &wish = *wishes.emplace_back(&Judge(u"OurGameAI.AIDesireSimple")), &deed = *deeds.emplace_back(&Judge(u"OurGameAI.AIBehaviourEmpty"));
                Real(wish, u"m_BaseDesirability") = strength, In(wish, u"m_AssociatedBehaviour") = &deed, Byte(deed, u"m_Status") = 1;
            }
            ScriptObject &only_if = Judge(u"OurGameAI.AIDesireEnvelopeIsInState"), &many = Judge(u"OurGameAI.AIDesireComposite");
            In(only_if, u"m_InnerDesire") = wishes[1], Real(only_if, u"m_BaseDesirability") = 3, Put(only_if, u"m_MyStates", { &calm });
            Put(many, u"m_SubDesires", { wishes[0], &only_if }), Real(many, u"m_BaseDesirability") = 7;
            const auto status = [&](size_t i) { return Byte(*deeds[i], u"m_Status"); };
            const uint8_t new_one = status(0);
            Begin(many), GoOn(many);
            const bool strongest = In(many, u"m_ActualDesire") == &only_if && Real(many, u"m_ActualDesirability") == 7 && IsWanted(machine, many) && !IsDone(machine, many);
            DoWanted(machine, state, many);
            const bool does = status(1) == 2 && status(0) == new_one && IsDone(machine, many) && IsDone(machine, only_if);
            ScriptObject& active = Judge(u"OurGameAICommon.AIStateIsBehaviourActive");
            In(active, u"m_ParentDesire") = &many;
            Expect(strongest && does && Holds(active), "the strongest wish has its turn");
            Yes(*now, u"m_CinematicMode") = false, GoOn(many);
            const bool turns = In(many, u"m_ActualDesire") == wishes[0] && In(many, u"m_LastDesire") == &only_if && IsDone(machine, many);
            DoWanted(machine, state, many);
            Expect(turns && status(0) == 2 && status(1) != 2, "another one ends it");
            Yes(*now, u"m_CinematicMode") = true, GoOn(many), GiveUpWish(machine, state, many);
            Expect(status(0) != 2 && !IsDone(machine, many), "all of them end");
            Real(*wishes[0], u"m_BaseDesirability") = 0, Yes(*now, u"m_CinematicMode") = false, GoOn(many);
            Expect(!In(many, u"m_ActualDesire") && !IsWanted(machine, many), "nothing is wanted");

            // One that is wanted more under a condition, and one that needs the enemy to be near
            ScriptObject &rather = Judge(u"OurGameAICommon.AIDesireEnvelopePreffereIf"), &close = Judge(u"SHGameAI.SHAIDesireEnvelopeEnemyClose");
            In(rather, u"m_InnerDesire") = In(close, u"m_InnerDesire") = wishes[1], Real(rather, u"m_BaseDesirability") = Real(close, u"m_BaseDesirability") = 2;
            Put(rather, u"m_MyStates", { &calm }), Real(rather, u"m_IncreaseDesirabilityBy") = 1.5f;
            Begin(rather), GoOn(rather);
            const bool plain = Real(rather, u"m_ActualDesirability") == 2;
            Yes(*now, u"m_CinematicMode") = true, GoOn(rather);
            Expect(plain && Real(rather, u"m_ActualDesirability") == 3.5f && !IsDone(machine, rather), "wanted more while something holds");
            DoWanted(machine, state, rather);
            const bool done = IsDone(machine, rather);
            GiveUpWish(machine, state, rather);
            Expect(done && !IsDone(machine, rather), "it does what the wish in it is for");
            const float by = std::exchange(Real(*wishes[1], u"m_BaseDesirability"), 0.0f);
            GoOn(rather);
            Expect(!IsWanted(machine, rather), "but not if that isn't wanted");
            Real(*wishes[1], u"m_BaseDesirability") = by;
            ScriptObject& monster = Person(u"SHGame.SHPawn", { 100, 0, 0 });
            ScriptObject*& enemy = In(*memory, u"m_PriorityEnemy");
            enemy = nullptr, Real(close, u"m_Distance") = 100, Begin(close), GoOn(close);
            const bool alone = !IsWanted(machine, close);
            enemy = &Agent(&monster);
            const Vector here = Way(*In(*body, u"m_Position"), u"m_Act");
            Way(monster, u"Location") = { here.x + 100, here.y, here.z }, GoOn(close);
            const bool there = Real(close, u"m_ActualDesirability") == 2;
            Way(monster, u"Location") = { here.x + 101, here.y, here.z }, GoOn(close);
            Expect(alone && there && !IsWanted(machine, close), "wanted only with the enemy near");
        }

        // A camera of the level that takes the player's controls
        void Judgements()
        {
            Real(*now, u"m_Time") = 20;
            ScriptObject &enemy = Person(u"SHGame.SHPawn", { 100, 0, 0 }), &his = Agent(&enemy);
            const auto hunts = [&](ScriptObject* whom) { In(*memory, u"m_PriorityEnemy") = whom; };
            const auto time = [&](float t) { Real(*now, u"m_Time") = t; };

            // A chance, which is drawn again and again
            ScriptObject& chance = Judge(u"SHGameAI.SHAIStateRandom");
            Inside(machine, chance, u"m_Randomness").Get<float>(u"m_ChanceOfTrue") = 1, Inside(machine, chance, u"m_RollAgainIn").Get<float>(u"m_Value") = 3;
            Begin(chance);
            const bool drawn = Holds(chance) && Real(chance, u"m_RollAgainTime") == 23;
            Inside(machine, chance, u"m_Randomness").Get<float>(u"m_ChanceOfTrue") = -1, time(22), GoOn(chance);
            const bool stays = Holds(chance);
            time(24), GoOn(chance);
            Expect(drawn && stays && !Holds(chance) && Real(chance, u"m_RollAgainTime") == 27, "a chance holds for some time, then it is drawn again");

            // Only so many times
            ScriptObject &twice = Judge(u"OurGameAICommon.AIStateLimitedValidity"), &often = Judge(u"OurGameAICommon.AIStateLimitedValidityInTime"), &calm = Judge(u"SHGameAI.SHAIStateCinematicMode");
            for (ScriptObject* const one : { &twice, &often })
                Put(*one, u"m_MyStates", { &calm }), Inside(machine, *one, u"m_Limit").Get<int32_t>(u"m_MinValue") = Inside(machine, *one, u"m_Limit").Get<int32_t>(u"m_MaxValue") = 2;
            Inside(machine, often, u"m_TimeLimit").Get<float>(u"m_Value") = 10;
            Whole(twice, u"m_Counter") = 9, Begin(twice), Begin(often);
            const auto both = [&](bool on) { Yes(*now, u"m_CinematicMode") = on, GoOn(twice), GoOn(often); };
            const auto once = [&](float t) { time(t), both(true), both(true), both(false); };
            Expect(Whole(twice, u"m_ChosenLimit") == 2 && Whole(twice, u"m_Counter") == 0 && Real(often, u"m_ChosenTimeLimit") == 10 && Holds(twice) && Holds(often), "nothing has been counted when it begins");
            once(30);
            Expect(Holds(twice) && Holds(often) && Whole(twice, u"m_Counter") == 1 && Count(often, u"m_Activations") == 1, "once, however long it lasts");
            once(35);
            Expect(!Holds(twice) && !Holds(often), "twice is enough");
            time(41), both(false);
            Expect(!Holds(twice) && Holds(often) && Count(often, u"m_Activations") == 1, "but the first time is forgotten after a while");
            once(42), once(43);
            Inside(machine, often, u"m_TimeLimit").Get<float>(u"m_Value") = 7;
            const bool too_often = Count(often, u"m_Activations") == 3 && !Holds(often);
            time(46), both(false);
            Expect(too_often && Count(often, u"m_Activations") == 2 && Real(often, u"m_ChosenTimeLimit") == 7, "who did it too often gets a new limit");

            // How many things are kept
            ScriptObject &number = Judge(u"SHGameAI.SHAIStateMemObjectNumber"), &several = Make(u"SHGameAI.UtilArrayOfAgents");
            Of<ScriptName>(number, u"m_MemoryTag") = Name(u"Thing"), Byte(number, u"m_Operation") = 2;
            const bool no_memory = !Holds(number);
            Begin(number);
            const bool nothing = Holds(number);
            Put(several, u"m_Array", { &his, me, nullptr }), KeepInMind(machine, state, *memory, Name(u"Thing"), &several);
            const auto is = [&](uint8_t how, int32_t many) { return Byte(number, u"m_Operation") = how, Whole(number, u"m_Number") = many, Holds(number); };
            Expect(no_memory && nothing && is(2, 3) && !is(2, 2) && is(0, 4) && !is(0, 3) && is(1, 3) && !is(1, 2) && is(3, 3) && !is(3, 4) && is(4, 2) && !is(4, 3) && !is(5, 3), "how many things are kept");
            KeepInMind(machine, state, *memory, Name(u"Thing"), &his);
            Expect(is(2, 1), "one is one");

            // Who is kept
            ScriptObject &kept = Judge(u"SHGameAI.SHAIStateMemTypedAgentPresent"), &type = Kind(u"Direct");
            Of<ScriptName>(kept, u"m_MemoryTag") = Name(u"Nobody"), In(kept, u"m_SupportedObject") = &type, Put(type, u"m_ActorType", { Class(u"SHGame.SHPlayerPawn") }), Begin(kept);
            const bool nobody = !Holds(kept);
            Of<ScriptName>(kept, u"m_MemoryTag") = Name(u"Thing");
            const bool no_player = !Holds(kept);
            KeepInMind(machine, state, *memory, Name(u"Thing"), me);
            const bool a_player = Holds(kept);
            Yes(kept, u"m_MeAsAgentTestRequired") = true;
            const bool myself = Holds(kept);
            KeepInMind(machine, state, *memory, Name(u"Thing"), &his);
            Expect(nobody && no_player && a_player && myself && !Holds(kept), "somebody of a kind, or oneself");

            // Areas that one is in
            ScriptObject &inside = Judge(u"SHGameAI.SHAIStateIsInVolume"), &area = Make(u"Engine.Actor"), &areas = Kind(u"Direct");
            In(inside, u"m_SupportedVolumes") = &areas, Put(areas, u"m_ActorType", { Class(u"SHGame.SHPawn") });
            const bool in_none = !Holds(inside);
            Put(*murphy, u"Touching", { &area });
            const bool in_another = !Holds(inside);
            Put(*murphy, u"Touching", { &area, &enemy });
            Expect(in_none && in_another && Holds(inside), "an area of a kind"), Put(*murphy, u"Touching", {});

            // A way to walk up and down
            ScriptObject& walks = Judge(u"SHGameAI.SHAIStateIsPatrollingPossible");
            Of<ScriptName>(walks, u"m_PatrolPointsMemTag") = Name(u"Points");
            const bool unknown = !Holds(walks);
            ScriptObject& points = Make(u"SHGameAI.UtilArrayOfAgents");
            KeepInMind(machine, state, *memory, Name(u"Points"), &points);
            const bool empty = !Holds(walks);
            Put(points, u"m_Array", { &his });
            Expect(unknown && empty && Holds(walks), "a way to walk up and down");

            // An enemy at the foot of a wall
            ScriptObject& below = Judge(u"SHGameAI.SHAIStateEnemyBelow");
            Real(below, u"m_MaxVerticalDistance") = 500, Real(below, u"m_Distance") = 60, Way(*In(*body, u"m_Position"), u"m_Act") = { 0, 0, 300 };
            Stand(Make(u"Engine.Actor"), { 0, 0, -10 }, 200, 10), Yes(*state.levels[0].actors.back(), u"bWorldGeometry") = true;
            Begin(below);
            const Vector ground = Way(below, u"m_LastCheckResult");
            Expect(std::fabs(ground.z - 0.5f) < 0.01f && Way(below, u"m_MyLastPos") == Vector{ 0, 0, 300 } && !Holds(below), "the ground below; nobody is there");
            hunts(&his);
            const bool too_far = !Holds(below);
            Way(enemy, u"Location") = { 50, 0, 0 };
            const bool is_below = Holds(below);
            Way(*In(*body, u"m_Position"), u"m_Act") = { 120, 0, 300 };
            const bool moved_away = !Holds(below);
            Expect(too_far && is_below && moved_away && Way(below, u"m_LastCheckResult").x == 120, "an enemy is, until one moves away");

            // A place in a group
            ScriptObject& placed = Judge(u"SHGameAI.SHAIStateCorrectGroupPosition");
            Real(placed, u"m_DistFromEnemy") = 100, Real(placed, u"m_MaxDistanceFromCorrectPosition") = 20, Way(enemy, u"Location") = { 0, 2000, 0 }, Way(*now, u"m_DirectionFromEnemy") = { 100, 0, 0 };
            const auto at = [&](const Vector& place) { return Way(*In(*body, u"m_Position"), u"m_Act") = place, Holds(placed); };
            hunts(nullptr);
            const bool without = at({ 999, 0, 0 });
            hunts(&his); // it is to be 100 away
            Expect(without && at({ 100, 2000, 0 }) && at({ 85, 2000, 0 }) && !at({ 130, 2000, 0 }), "a place around the enemy");
            Way(*now, u"m_DirectionFromEnemy") = {};
            Expect(at({ 0, 1900, 0 }) && !at({ 0, 1800, 0 }), "on any side, if there is no order");

            // Whom it is worth running to
            ScriptObject &runs = Judge(u"SHGameAI.SHAIStateNapierRunToAP"), &goal = Person(u"SHGame.SHPawn", { 0, 300, 0 }), &of_goal = Agent(&goal);
            Of<ScriptName>(runs, u"m_ActorMemTag") = Name(u"Goal"), Real(runs, u"m_CoefMy") = 1, Real(runs, u"m_CoefEnemy") = -1, Byte(runs, u"m_Operation") = 0;
            const bool to_nobody = !Holds(runs);
            KeepInMind(machine, state, *memory, Name(u"Goal"), &of_goal), Way(*In(*body, u"m_PosBody"), u"m_Act") = {};
            const bool first_there = Holds(runs);
            Way(enemy, u"Location") = { 0, 200, 0 };
            const bool second = !Holds(runs);
            hunts(nullptr);
            Expect(to_nobody && first_there && second && Holds(runs), "whether one is there before the enemy");

            // An enemy that is reserved
            ScriptObject& reserved = Judge(u"SHGameAI.SHAIStateReserveEnemy");
            hunts(&his), Of<ScriptName>(reserved, u"m_Purpose") = Name(u"Fight"), Whole(reserved, u"m_AllowedLockNumber") = 3, Yes(reserved, u"m_StateChecked") = true;
            Of<ScriptName>(Default(u"SHGameAI.SHAIServiceRequestExternal"), u"m_ServiceID") = Name(u"ExternalCommunication"), Byte(Default(u"SHGameAI.SHAIServiceRequestReserve"), u"m_Status") = 1;
            Begin(reserved);
            const bool unasked = !Yes(reserved, u"m_StateChecked");
            const bool refused = !Holds(reserved);
            ScriptObject *const request = In(reserved, u"m_ReservationRequest"), *const news = At(*others, u"m_NewRequests");
            Expect(unasked && refused && request && In(*request, u"m_DesiredResource") == &his && In(*request, u"m_Requester") == me && Of<ScriptName>(*request, u"m_Purpose") == Name(u"Fight") && Whole(*request, u"m_AllowedLockNumber") == 3, "one asks for an enemy");
            Expect(news && In(*news, u"m_RequestToPass") == request && !In(*news, u"m_Target") && Count(*others, u"m_NewRequests") == 1, "all others");
            Byte(*request, u"m_Status") = 0;
            Expect(Holds(reserved) && Count(*others, u"m_NewRequests") == 1, "and gets them");
            GoOn(reserved);
            const bool still = In(reserved, u"m_ReservationRequest") == request && !Yes(reserved, u"m_StateChecked");
            GoOn(reserved);
            Expect(still && !In(reserved, u"m_ReservationRequest") && Byte(*request, u"m_Status") == 2, "until nobody wants to know any more");

            // What the enemy thinks. Here it is one's own mind
            ScriptObject &asks = Judge(u"SHGameAI.SHAIStateEnemyState"), &wish = Judge(u"OurGameAI.AIDesireSimple");
            In(asks, u"m_DesireToCheck") = &wish, In(wish, u"m_AssociatedBehaviour") = &Judge(u"OurGameAI.AIBehaviourEmpty"), Real(wish, u"m_BaseDesirability") = 1, Byte(*mind, u"m_Status") = 2, hunts(nullptr);
            GoOn(asks);
            const bool no_enemy = !Holds(asks) && !In(asks, u"m_ActualDesire");
            hunts(&his), GoOn(asks);
            const bool no_mind = !Holds(asks) && !In(asks, u"m_ActualPawn");
            hunts(me), GoOn(asks);
            ScriptObject* const copy = In(asks, u"m_ActualDesire");
            Expect(no_enemy && no_mind && copy && copy != &wish && In(*copy, u"m_BrainWrapper") == mind && In(asks, u"m_ActualPawn") == me && Holds(asks), "what the enemy wants");
            GoOn(asks);
            const bool the_same = In(asks, u"m_ActualDesire") == copy;
            Of<ScriptName>(asks, u"m_ActualPawnName") = Name(u"Somebody"), GoOn(asks);
            const bool anew = In(asks, u"m_ActualDesire") && In(asks, u"m_ActualDesire") != copy;
            hunts(nullptr), GoOn(asks);
            Expect(the_same && anew && !In(asks, u"m_ActualDesire") && !In(asks, u"m_ActualPawn") && !Holds(asks), "for as long as it is the same");

            // Parts of a place, and people who can still come
            ScriptObject &part = Judge(u"SHGameAI.SHAIStateIsOnActionComponent"), &place = Make(u"SHGame.ActionPoint2"), &first = Make(u"Engine.Object");
            const bool on_none = !Holds(part);
            In(*now, u"m_ActionPoint") = &Agent(&place, u"SHGameAI.AIAgentActor"), Whole(place, u"m_ActiveCompIndex") = -1;
            const bool any_part = Holds(part);
            Put(place, u"m_CompList", { &first }), Whole(place, u"m_ActiveCompIndex") = 0, In(part, u"m_ActionComponent") = Class(u"SHGame.SHPawn");
            const bool another = !Holds(part);
            In(part, u"m_ActionComponent") = Class(u"Engine.Object");
            Expect(on_none && any_part && another && Holds(part), "a part of a place where something is done");
            ScriptObject &room = Judge(u"SHGameAI.SHAIStateCanSpawnPawn"), &loader = Make(u"SHGame.LoadingSubsystem");
            const bool nobody_counts = Holds(room);
            state.subsystems = { nullptr, &loader };
            const bool full = !Holds(room);
            Whole(loader, u"m_FrameSpawnedPawnsLimit") = 1;
            Expect(nobody_counts && full && Holds(room), "whether one more person can come");
        }

        void Cameras()
        {
            ScriptObject &op = Make(u"SHGame.SeqAct_StaticCamera"), &eye = Make(u"SHGame.SHCameraActor"), &hud = Make(u"SHGame.SHHudWorker"), &rules = Make(u"OurGameInput.InputLayer_Rules");
            ScriptObject& layers = *In(*keys, u"Layers");
            Put(layers, u"Layers", { &rules }), Of<ScriptName>(rules, u"Name") = Name(u"Rules"), In(rules, u"Outer") = &layers, In(*game, u"HUD") = &hud;
            In(*player, u"PlayerCamera") = nullptr, In(op, u"Observer") = &eye, Yes(op, u"bCaptureInput") = Yes(op, u"bUserCanDeactivate") = true;
            More(op, u"InputLinks"), More(op, u"InputLinks");
            const Members set = Inside(machine, op, u"CommandSet");
            set.Get<ScriptName>(u"Name") = Name(u"Camera"), set.Get<ScriptName>(u"InputAliases") = Name(u"Rules");
            const Members back = More(op, u"CommonInputActions");
            back.Get<ScriptName>(u"Ident") = Name(u"Back"), back.Get<ScriptName>(u"Callback") = Name(u"OnBackPressed"), back.Get<ScriptName>(u"KeyAlias") = Name(u"input_ButtonB");
            More(op, u"Bindings").Get<ScriptName>(u"Name") = Name(u"own");
            Yes(eye, u"bEnableZoom") = Yes(eye, u"bRotationControlledByPlayerCamera") = true;

            const auto layout = [&] { return Inside(machine, hud, u"LayoutType").Get<int32_t>(u"PendingType"); };
            const auto shown = [&] { return Inside(machine, hud, u"PendingActions").Get<ScriptArray>(u"Actions").count; };
            const auto sets = [&] { return Count(rules, u"CommandSets"); };
            const auto turn = [&] { return KeepCamera(machine, state, op, 0.0f); };
            const auto pulse = [&](int32_t i, bool on) { InList(machine, op, u"InputLinks", List(op, u"InputLinks"), i).Get<bool>(u"bHasImpulse") = on; };
            pulse(0, true), AskForCamera(machine, state, op), pulse(0, false);
            turn(); // enters
            Expect(Byte(op, u"State") == 3 && Yes(*keys, u"bIgnoreInput") && layout() == 1 && sets() == 0 && shown() == 0, "no key counts while it begins");
            Byte(op, u"Mode") = 2; // without a player's camera nobody else says so
            turn(); // shows
            Expect(Byte(op, u"State") == 2 && !Yes(*keys, u"bIgnoreInput") && sets() == 1 && Count(rules, u"Rules") == 1, "then the camera has keys of its own");
            const Members given = InList(machine, rules, u"CommandSets", List(rules, u"CommandSets"), 0);
            const auto key = [&](int32_t i) { return given.InList(u"Bindings", i); };
            Expect(given.Get<ScriptArray>(u"Bindings").count == 7 && key(0).Get<ScriptName>(u"Name") == Name(u"input_MoveForward") && key(0).Get<std::u16string>(u"Command") == u"cmd_MoveForward" &&
                       key(5).Get<std::u16string>(u"Command") == u"cmd_LookRight" && key(6).Get<ScriptName>(u"Name") == Name(u"own"),
                "to look closer, to turn, and what its level wants");
            const Members actions = Inside(machine, hud, u"PendingActions"), leave = actions.InList(u"Actions", 0);
            Expect(shown() == 3 && leave.Get<ScriptName>(u"Ident") == Name(u"Back") && leave.Get<ScriptArray>(u"Keys").count == 1 &&
                       *reinterpret_cast<const ScriptName*>(leave.Get<ScriptArray>(u"Keys").data) == Name(u"Rules:input_ButtonB") && actions.InList(u"Actions", 2).Get<ScriptName>(u"Ident") == Name(u"Look"),
                "which the screen names");

            // Something else changes the screen, and it takes the controls again
            Inside(machine, hud, u"LayoutType").Get<int32_t>(u"CurrentType") = 1;
            ScriptObject* const before = At(rules, u"Rules");
            turn();
            const bool stays = At(rules, u"Rules") == before;
            Inside(machine, hud, u"LayoutType").Get<int32_t>(u"CurrentType") = 2;
            turn();
            Expect(stays && At(rules, u"Rules") != before && Count(rules, u"Rules") == 1 && sets() == 1 && shown() == 3, "only if the screen is not its own any more");

            ScriptObject& rule = *At(rules, u"Rules");
            CameraHearsBack(machine, op, rule);
            const bool not_yet = Byte(op, u"PendingState") == 2;
            Byte(rule, u"State") = 1, Byte(rule, u"Result") = 3, CameraHearsBack(machine, op, rule);
            Expect(not_yet && Byte(op, u"PendingState") == 1, "its key leaves it");
            turn();
            Expect(Byte(op, u"State") == 1 && Yes(*keys, u"bIgnoreInput") && sets() == 0 && Count(rules, u"Rules") == 0 && shown() == 0 && layout() == 1, "again no key counts");
            Expect(turn() && Byte(op, u"State") == 0 && !Yes(*keys, u"bIgnoreInput") && layout() == 2, "and the player has the controls back");

            Yes(op, u"bUserCanDeactivate") = false, Yes(eye, u"bEnableZoom") = false, EndCamera(machine, state, op);
            pulse(0, true), AskForCamera(machine, state, op), pulse(0, false);
            turn(), Byte(op, u"Mode") = 2, turn();
            Expect(Count(rules, u"Rules") == 0 && shown() == 1, "some cameras cannot be left, or do not look closer");
        }

        // A material that is like another one
        void Materials()
        {
            RegisterMaterials(machine);
            ScriptObject &one = Make(u"Engine.MaterialInstanceConstant"), &first = Make(u"Engine.MaterialInstanceConstant"), &second = Make(u"Engine.MaterialInstanceConstant");
            SetMaterialNumber(machine, first, Name(u"Glow"), 1), SetMaterialNumber(machine, second, Name(u"Glow"), 2);
            machine.Tell(one, u"SetParent", &first);
            const bool like_first = MaterialNumber(machine, one, Name(u"Glow")) == 1.0f;
            machine.Tell(one, u"SetParent", &second);
            Expect(like_first && MaterialNumber(machine, one, Name(u"Glow")) == 2.0f, "a material takes what it does not say from another one");
        }

        // What an animation tells somebody
        void Notes()
        {
            ScriptObject &note = Make(u"SHGame.SHAnimNotify_Pawn"), &node = Make(u"Engine.AnimNodeSequence"), &its = Make(u"SHGame.SHAnimSkelMeshComponent");
            In(node, u"SkelComponent") = &its;
            const auto hears = [&](ScriptObject& who, const char16_t* what) {
                In(its, u"Owner") = &who, Of<ScriptName>(note, u"m_ID") = Name(what);
                HearNote(machine, state, note, node);
            };

            // A miner comes down from the ceiling
            ScriptObject &miner = Person(u"SHGame.SHPawnMinerBase", { 100, 0, 0 }), &far_one = Person(u"SHGame.SHPawn", { 400, 0, 0 }), &friendly = Person(u"SHGame.SHPawn", { 110, 0, 0 }), &dead = Person(u"SHGame.SHPawn", { 90, 0, 0 });
            ScriptObject &his = Agent(&far_one), &theirs = Agent(&dead);
            Agent(&friendly), Whole(dead, u"Health") = 0, Real(miner, u"m_LandedDamageRadius") = 150;
            In(*murphy, u"NextPawn") = &miner, In(miner, u"NextPawn") = &far_one, In(far_one, u"NextPawn") = &friendly, In(friendly, u"NextPawn") = &dead;
            for (ScriptObject* one : { &miner, &far_one, &friendly, &dead }) // all of one mind, which hears who was hurt
            {
                ScriptObject& thinks = Make(u"SHGame.SHAIController");
                In(*one, u"Controller") = &thinks, In(thinks, u"Pawn") = one, In(thinks, u"m_BrainWrapper") = mind;
            }
            Of<ScriptName>(Default(u"SHGameAI.SHAIServiceRequestDamage"), u"m_ServiceID") = Name(u"Input");
            Put(*memory, u"m_MyEnemies", { me, &his, &theirs });
            hears(miner, u"Else");
            const bool quiet = Count(*input, u"m_OtherRequests") == 0;
            hears(miner, u"Landed");
            const bool once = Count(*input, u"m_OtherRequests") == 1;
            ScriptObject* const hurt = At(*input, u"m_OtherRequests");
            Expect(quiet && once && IsA(hurt, u"SHGameAI.SHAIServiceRequestDamage"), "a miner who lands hurts an enemy, but nobody far away, no friend and nobody dead");
            const Members harm = Inside(machine, *In(*hurt, u"m_DamageInfo"), u"m_PawnDamageInfo");
            Expect(harm.Get<ScriptObject*>(u"m_Instigator") == &miner && harm.Get<int32_t>(u"m_Reaction") == 4 && harm.Get<Vector>(u"m_Normal").z == 1, "and says how");
            Real(miner, u"m_LandedDamageRadius") = -1, hears(miner, u"Landed");
            Expect(Count(*input, u"m_OtherRequests") == 3, "without a limit everybody");
            hears(miner, u"BatsRelease");
            In(miner, u"m_BatArchetype") = info, In(miner, u"m_BatMaterial") = info;
            Expect(Refused([&] { hears(miner, u"BatsRelease"); }, "bats"), "nobody in the game has bats");

            // The big Wheelman
            ScriptObject &boss = Person(u"SHGame.SHPawnBoss_WheelmanBigBase"), &blocks = Make(u"SHGame.SHPawn"), &harms = Make(u"SHGame.SHPawn"), &gone = Make(u"SHGame.SHPawn"), &rider = Make(u"SHGame.SHPawn"), &rides = Make(u"SHGame.SHAIController");
            std::vector<std::pair<ScriptObject*, int>> switched;
            machine.Register(u"SHGame.SHPawn.OnToggle", [&](NativeCall& call) {
                ScriptObject& step = *call.Get<ScriptObject*>(0);
                const auto pulse = [&](int32_t i) { return InList(machine, step, u"InputLinks", List(step, u"InputLinks"), i).Get<bool>(u"bHasImpulse"); };
                switched.emplace_back(call.self, pulse(0) ? 1 : pulse(1) ? 0 : 2);
            });
            for (int i = 0; i < 3; i++)
                More(Default(u"Engine.SeqAct_Toggle"), u"InputLinks");
            In(rides, u"Pawn") = &rider, Yes(gone, u"bDeleteMe") = true;
            Put(boss, u"m_RHandVolBlock", { &blocks, nullptr, &gone, info, &rides }), Put(boss, u"m_RHandVolDamage", { &harms });
            Yes(boss, u"m_BashAttackCanShift") = true;
            hears(boss, u"EnableBlocking"), hears(boss, u"DisableBlocking"), hears(boss, u"EnableDamage"), hears(boss, u"DisableDamage");
            Expect(switched == std::vector<std::pair<ScriptObject*, int>>{ { &rider, 1 }, { &blocks, 1 }, { &rider, 0 }, { &blocks, 0 }, { &harms, 1 }, { &harms, 0 } }, "what hangs on his hand is switched");
            hears(boss, u"EnableAttackBreak");
            const bool breaks = Yes(boss, u"m_CanBreakAttack") && Yes(boss, u"m_BashAttackCanShift");
            hears(boss, u"DisableAttackBreak"), hears(boss, u"ShiftEnd");
            Expect(breaks && !Yes(boss, u"m_CanBreakAttack") && !Yes(boss, u"m_BashAttackCanShift"), "and his blow can be broken, or move on, for a time");

            ScriptObject& victim = Person(u"SHGame.SHPawn");
            hears(victim, u"PlayerKilledByShade");
            Expect(IsA(At(victim, u"m_NewActions"), u"SHGame.PawnActionSetGameSpeed"), "a shade that kills changes how fast the game goes");
        }
        void Put(ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(machine, o, list), List(o, list), 0); }
        using MindWorld::Put;
    };
}

int main()
{
    more_tasks = { { "SHPawn", "OnToggle", "one: Action" }, { "MaterialInstance", "SetParent", "one: To", false } };
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Kinds, &Test::Places, &Test::Things, &Test::Conditions, &Test::Judgements, &Test::Wishes, &Test::Notes, &Test::Cameras, &Test::Materials })
        try
        {
            Test t; // each begins anew
            (t.*part)();
            failures += t.failures;
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n", e.what());
            failures++;
        }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
