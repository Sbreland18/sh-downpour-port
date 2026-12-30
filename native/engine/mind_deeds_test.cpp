// What a character does to carry out a command of their mind (mind_deeds.h), with made-up people and no game data. The comparison with the original is
// native/parity/mind_parity.inl.

#include "ai_orders.h"
#include "components.h"
#include "mind_body.h"
#include "mind_deeds.h"
#include "mind_world.h"
#include "minds.h"
#include "player_turn.h"

#include <cmath>
#include <optional>

namespace
{
    using namespace MindTest;

    bool Near(const Vector& a, const Vector& b) { return std::abs(a.x - b.x) < 1e-2f && std::abs(a.y - b.y) < 1e-2f && std::abs(a.z - b.z) < 1e-2f; }

    struct Test : MindWorld
    {
        ScriptObject& anybody = Service(u"Others", u"SHGameAI.SHAIServiceResources"); // the body of somebody who is no player
        ScriptObject* told_friends = nullptr;

        Test()
        {
            for (const char16_t* name : { u"m_DirHands", u"m_DirHead", u"m_DirBody", u"m_Position", u"m_PosHead", u"m_PosHands", u"m_PosBody", u"m_ActionSuccess", u"m_ActionFail" })
                In(anybody, name) = In(*body, name);
            machine.Register(u"SHGame.RichPresenceManager.UpdateRichPresence", [this](NativeCall& call) { told_friends = call.self; });
        }
        ScriptObject* Success() { return In(*body, u"m_ActionSuccess"); }
        ScriptObject* Failure() { return In(*body, u"m_ActionFail"); }
        ScriptName& Called(ScriptObject& o, const char16_t* name) { return Of<ScriptName>(o, name); }
        std::u16string& Text(ScriptObject& o, const char16_t* name) { return Of<std::u16string>(o, name); }
        ScriptObject* Player(ScriptObject& command) { return DeedFor(machine, state, *body, &command); }
        ScriptObject* Other(ScriptObject& command) { return DeedFor(machine, state, anybody, &command); }
        ScriptObject& Named(const char16_t* name)
        {
            ScriptObject& command = Make(u"SHGameAI.SHAICommandBodyAnim");
            Called(command, u"m_AnimID") = Name(name);
            return command;
        }
        ScriptObject& Weapon(const char16_t* name, bool shoots, int32_t ammo, int32_t harm)
        {
            ScriptObject &weapon = Make(u"SHGame.SHInventory_Weapon"), &spec = Make(u"SHGame.SHInventoryDef_WeaponSpec"), &kind = Make(u"SHGame.SHInventoryDef_Weapon"), &item = Make(u"SHGame.SHInventoryDef");
            In(weapon, u"m_WeaponSpec") = &spec, In(weapon, u"m_Definition") = &item, Whole(weapon, u"m_Ammo") = ammo;
            Inside(machine, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition") = &kind, Inside(machine, item, u"m_Data").Get<std::u16string>(u"m_ID") = name;
            Inside(machine, kind, u"m_XFire").Get<bool>(u"m_Allowed") = shoots, Inside(machine, kind, u"m_XFire").Get<int32_t>(u"m_Range") = 1000;
            Inside(machine, kind, u"m_XMelee").Get<bool>(u"m_Allowed") = harm > 0, Inside(machine, kind, u"m_XMelee").Inside(u"m_Attack").Get<int32_t>(u"m_HitDamage") = harm;
            Inside(machine, spec, u"m_30Melee").Get<float>(u"m_DamageCoef") = 1, Inside(machine, spec, u"m_20Animation").Get<float>(u"m_AttackSpeed") = float(harm);
            return weapon;
        }
        Members Carry(ScriptObject& item, int32_t amount = 1)
        {
            const Members slot = More(*bag, u"m_Slots");
            slot.Get<ScriptObject*>(u"m_Item") = &item, slot.Get<int32_t>(u"m_Amount") = amount;
            return slot;
        }
        void Hold(ScriptObject* weapon) { SetPawnState(machine, *murphy, 5, weapon != nullptr, weapon); }
        ScriptObject& Somebody(const Vector& at)
        {
            ScriptObject &who = Person(u"SHGame.SHPawn", at), &c = Make(u"Engine.CylinderComponent"), &skin = Make(u"SHGame.SHAnimSkelMeshComponent");
            Yes(*info, u"bBegunPlay") = Yes(who, u"bMovable") = Yes(who, u"bCollideActors") = Yes(who, u"bBlockActors") = true, Real(who, u"DrawScale") = 1, Way(who, u"DrawScale3D") = { 1, 1, 1 };
            Way(c, u"Scale3D") = { 1, 1, 1 }, Real(c, u"Scale") = Real(c, u"BoundsScale") = 1, Put(who, u"Components", { &c }), In(who, u"CollisionComponent") = &c, In(who, u"Mesh") = &skin;
            for (const char16_t* flag : { u"CollideActors", u"BlockActors", u"BlockZeroExtent", u"BlockNonZeroExtent" })
                Yes(c, flag) = true;
            Real(c, u"CollisionRadius") = 20, Real(c, u"CollisionHeight") = 60, AttachComponent(machine, state, c, &who, ActorToWorld(machine, who));
            Agent(&who);
            return who;
        }
        bool Styled(ScriptObject* action, const char16_t* style) { return IsA(action, u"SHGame.PawnActionSetLocomotionStyle") && In(*action, u"Style") == Class(style); }

        void Attacks()
        {
            const Vector eyes{ 0, 0, 0 };
            Way(*In(*body, u"m_PosHead"), u"m_Act") = Way(*In(*body, u"m_PosHands"), u"m_Act") = Way(*In(*body, u"m_PosBody"), u"m_Act") = eyes, Way(*In(*body, u"m_DirBody"), u"m_Act") = { 1, 0, 0 };
            for (const char16_t* name : { u"m_MaxTargetAngleMelee", u"m_MaxTargetAngleMeleeFinishing", u"m_MaxTargetAngleBlock", u"m_MaxTargetAngleThrow", u"m_MaxTargetAngleBlindFire" })
                Real(*body, name) = 60;
            for (const char16_t* name : { u"m_TargetDistanceMelee", u"m_TargetDistanceMeleeFinishing", u"m_TargetDistanceBlock", u"m_TargetDistanceThrow" })
                Real(*body, name) = 500;
            Expect(DeedFor(machine, state, *body, nullptr) == nullptr, "without a command nothing is done");
            ScriptObject &enemy = Somebody({ 200, 0, 0 }), &left = Somebody({ 0, 200, 0 }), &right = Somebody({ 0, -200, 0 }), &command = Make(u"SHGameAI.SHAICommandAttack");
            const auto agent = [&](ScriptObject& o) { return AgentOf(machine, state, &o); };
            In(command, u"m_Target") = agent(enemy);
            const auto attack = [&](uint8_t how) { return Byte(command, u"m_Type") = how, Player(command); };
            Expect(IsA(attack(5), u"SHGame.PawnActionAttackReleased") && attack(4) == Failure() && attack(3) == Failure() && attack(2) == Failure(), "letting go, and attacks for which there is no weapon");
            Expect(Refused([&] { attack(1); }, "bare hands"), "a player has bare hands");
            ScriptObject &fists = Weapon(u"Fists", false, 0, 5), &gun = Weapon(u"Gun", true, 3, 1), &rifle = Weapon(u"Rifle", true, 7, 0), &axe = Weapon(u"Axe", false, 0, 30);
            for (ScriptObject* one : { static_cast<ScriptObject*>(nullptr), static_cast<ScriptObject*>(nullptr), &fists })
                More(*hands, u"m_AttachPoints").Get<ScriptObject*>(u"m_Weapon") = one;
            ScriptObject* blow = attack(1);
            Expect(IsA(blow, u"SHGame.PawnActionAttackStandard") && Byte(*blow, u"m_Type") == 1 && In(*blow, u"m_Target") == &enemy && Near(Way(*blow, u"m_Direction"), { 1, 0, 0 }) && Real(*blow, u"m_AnimSpeedCoef") == 5, "a blow at who is ahead");
            KeepInMind(machine, state, *memory, Name(u"Locked"), agent(left)), SetPawnState(machine, left, 11, true, nullptr);
            blow = attack(0);
            Expect(In(*blow, u"m_Target") == &left && Near(Way(*blow, u"m_Direction"), { 0, 1, 0 }) && Yes(*blow, u"m_Finishing"), "or at the one whom the camera is held on, who lies there");
            Expect(In(*attack(1), u"m_Target") == &enemy, "unless it is for who is near");

            // Shots
            Hold(&gun);
            const Members fires = Inside(machine, *In(gun, u"m_WeaponSpec"), u"m_30Fire");
            fires.Get<float>(u"m_BlindfireDispersion") = 7, fires.Get<float>(u"m_BlindfireDispersionDistance") = 300;
            ScriptObject* shot = attack(3);
            const bool near_by = In(*shot, u"m_Target") == &enemy && Byte(*shot, u"m_Type") == 0 && Near(Way(*shot, u"m_TargetPosition"), { 1000, 0, 0 }) && Real(*shot, u"m_FireDispersion") == 0;
            fires.Get<float>(u"m_BlindfireDispersionDistance") = 100, shot = attack(3);
            Expect(near_by && Real(*shot, u"m_FireDispersion") == 7, "a shot without aiming, which is less sure far away");
            SetPawnState(machine, *murphy, 0, true, nullptr), Way(*body, u"m_AimingTarget") = { 0, 0, 800 }, shot = attack(3);
            Expect(!In(*shot, u"m_Target") && Near(Way(*shot, u"m_Direction"), { 0, 0, 1 }) && Near(Way(*shot, u"m_TargetPosition"), { 0, 0, 800 }), "and one with aiming");
            Expect(attack(2) == Failure(), "nothing is thrown without a movement for it");
            KeepInMind(machine, state, *memory, Name(u"Locked"), nullptr);
            Expect(attack(2) == Failure(), "also without a target");
            SetPawnState(machine, *murphy, 0, false, nullptr);
            Expect(attack(2) == Failure(), "or without aiming");

            // Somebody who is no player
            const auto theirs = [&](uint8_t how) { return Byte(command, u"m_Type") = how, Other(command); };
            ScriptObject* one = theirs(3);
            Expect(Byte(*one, u"m_Type") == 0 && Near(Way(*one, u"m_TargetPosition"), { 200, 0, 0 }), "others shoot straight");
            Whole(gun, u"m_Ammo") = 0, one = theirs(0);
            Expect(Byte(*one, u"m_Type") == 1 && In(*one, u"m_Target") == &enemy && Byte(*theirs(1), u"m_Type") == 1, "without ammunition they strike");
            one = theirs(2);
            Expect(Byte(*one, u"m_Type") == 2 && Real(*one, u"m_ThrowHitTime") == -1 && !theirs(4), "they throw");
            Whole(gun, u"m_Ammo") = 3, Hold(nullptr);
            Expect(!theirs(1), "and do nothing with empty hands");

            // Things to take in hand
            for (ScriptObject* item : { &gun, &rifle, &axe })
                Carry(*item);
            const auto takes = [&](const char16_t* name) {
                ScriptObject& equip = Make(u"SHGameAI.SHAICommandEquip");
                Text(equip, u"m_ItemName") = name;
                ScriptObject* const action = Player(equip);
                return action == Failure() ? u"-" : Text(*action, u"m_ItemName");
            };
            Expect(takes(u"defaultfireweaponidentifier") == u"Rifle" && takes(u"DefaultWeaponIdentifier") == u"Axe" && takes(u"DefaultMeleeWeaponIdentifier") == u"Axe" && takes(u"Rope") == u"Rope" && takes(u"") == u"-", "the best weapon, or a thing by its name");
            ScriptObject &lamp = Make(u"SHGame.SHInventory_GadgetFlashlight"), &lamp_kind = *(In(lamp, u"m_Definition") = &Make(u"SHGame.SHInventoryDef"));
            Inside(machine, lamp_kind, u"m_Data").Get<std::u16string>(u"m_ID") = u"Lamp", Carry(lamp);
            Expect(takes(u"") == u"Lamp" && takes(u"DefaultGadgetIdentifier") == u"Lamp", "the lamp");

            // Warding off, and doors
            ScriptObject &block = Make(u"SHGameAI.SHAICommandBlock"), &peek = Make(u"SHGameAI.SHAICommandPeekDoor");
            In(block, u"m_Target") = agent(enemy), Real(peek, u"m_Progress") = 0.5f;
            ScriptObject *const wards = Player(block), *const looks = Player(peek);
            Expect(IsA(wards, u"SHGame.PawnActionBlockStart") && In(*wards, u"m_Target") == &enemy && IsA(looks, u"SHGame.PawnActionPeek") && Real(*looks, u"m_Progress") == 0.5f, "warding off somebody, and looking through a door");
            const Vector straight = Way(*Other(block), u"m_Direction");
            Expect(Near(straight, { 1, 0, 0 }), "others ward off without looking for somebody");

            // Whom the camera is held on
            const auto held = [&] { return KeptInMind(machine, state, *memory, Name(u"Locked")); };
            Byte(*body, u"m_DefaultAttackDirectionFire") = Byte(*body, u"m_DefaultBlockDirection") = 1;
            ScriptObject* look = Player(Named(u"TargetAtEnemy"));
            Expect(IsA(look, u"SHGame.PawnActionSetCameraTarget") && In(*look, u"m_Target") == &enemy && held() == agent(enemy), "the camera is held on an enemy");
            look = Player(Named(u"LeftRetarget"));
            const bool to_left = In(*look, u"m_Target") == &left && held() == agent(left);
            KeepInMind(machine, state, *memory, Name(u"Locked"), agent(enemy)), look = Player(Named(u"RightRetarget"));
            Expect(to_left && In(*look, u"m_Target") == &right, "on the next to the left or right");
            look = Player(Named(u"EndRetargeting"));
            Expect(!In(*look, u"m_Target") && !held(), "and no longer");
            ScriptObject& nobody = *(In(*body, u"m_AutoTargetedEntitiesFireAndThrow") = &Make(u"SHGameAI.AIActorTypeDirect"));
            Put(nobody, u"m_ActorType", { Class(u"SHGame.SHPlayerPawn") });
            Expect(Player(Named(u"LeftRetarget")) == Failure(), "there may be nobody else");
            Expect(In(*Player(Named(u"TargetAtEnemyBlock")), u"m_Target") == &enemy && Near(Way(*Player(Named(u"BlockEnemy")), u"m_DesiredDirection"), { 1, 0, 0 }), "for warding off, too");
        }

        void Names()
        {
            const auto does = [&](const char16_t* name) { return Player(Named(name)); };
            ScriptObject& gun = Weapon(u"Gun", true, 3, 1);
            Expect(Styled(does(u"CombatStart"), u"SHGame.LocomotionStyleCombat") && Styled(does(u"CombatStop"), u"SHGame.LocomotionStyleNormal") && Styled(does(u"StrafeStart"), u"SHGame.LocomotionStyleStrafe") && Styled(does(u"StrafeStop"), u"SHGame.LocomotionStyleCombat"), "ways of walking for a fight");
            Hold(&gun);
            Expect(Styled(does(u"CombatStart"), u"SHGame.LocomotionStyleCombat"), "also with a weapon");
            for (const char16_t* style : { u"Combat", u"Normal", u"Strafe", u"ScaredNormal", u"ScaredDown", u"Block" })
                Expect(Styled(does((u"LocomotionStyle" + std::u16string(style)).c_str()), (u"SHGame.LocomotionStyle" + std::u16string(style)).c_str()), "a way of walking");
            constexpr std::pair<const char16_t*, const char16_t*> kSimple[] = {
                { u"GadgetUse", u"SHGame.PawnActionGadgetUse" }, { u"RideStop", u"SHGame.PawnActionRideLeave" }, { u"ClearTargetedEnemy", u"SHGame.PawnActionSetCameraTarget" }, { u"SlideStart", u"SHGame.PawnActionSlideStart" },
                { u"CameraZoomIn", u"SHGame.PawnActionSetCameraZoom" }, { u"CameraZoomOut", u"SHGame.PawnActionSetCameraZoom" }, { u"Drop", u"SHGame.PawnActionDrop" }, { u"StunStart", u"SHGame.PawnActionStartStun" },
                { u"StunStop", u"SHGame.PawnActionStopStun" }, { u"BlockStop", u"SHGame.PawnActionBlockStop" }, { u"ScriptedInputStop", u"SHGame.PawnActionStopActionPointUse" }, { u"ExternalControlStart", u"SHGame.PawnActionExternalControlStart" },
                { u"ExternalControlStop", u"SHGame.PawnActionExternalControlStop" } };
            bool all = true;
            for (const auto& [name, action] : kSimple)
                all = all && IsA(does(name), action);
            Expect(all && Yes(*does(u"CameraZoomIn"), u"m_Zoom") && !Yes(*does(u"CameraZoomOut"), u"m_Zoom") && !does(u"Nonsense"), "what has a name");
            Expect(IsA(Other(Named(u"Unequip")), u"SHGame.PawnActionUnequip") && does(u"Unequip") == Failure(), "putting away what is not there");
            In(*now, u"m_CurrentItem") = info;
            const bool away = IsA(does(u"Unequip"), u"SHGame.PawnActionUnequip");
            Yes(*now, u"m_DropOfCurrentItemRequired") = true;
            Expect(away && IsA(does(u"Unequip"), u"SHGame.PawnActionDrop"), "or what has to be dropped");
            Expect(Byte(*does(u"CloseCombatEndWinner"), u"Status") == 1 && Byte(*does(u"CloseCombatEndLooser"), u"Status") == 2 && Byte(*does(u"FlashlightXOn"), u"SwitchType") == 0 && Byte(*does(u"FlashlightXOff"), u"SwitchType") == 1 && Byte(*does(u"ToggleFlashLight"), u"SwitchType") == 2, "the end of a struggle, and the lamp");

            ScriptObject& running = *In(*body, u"m_Running");
            const bool runs = does(u"RunStart") == Success() && Yes(running, u"m_Req") && In(running, u"m_KeyOwner") == body, stops = does(u"RunStop") == Success() && !Yes(running, u"m_Req");
            In(running, u"m_KeyOwner") = info;
            Yes(*player, u"PressedRun") = true;
            Expect(runs && stops && does(u"RunStart") == Failure() && does(u"RunInputStop") == Success() && !Yes(*player, u"PressedRun"), "running, unless something else decides on it");
            ScriptObject &back = Weapon(u"Back", true, 0, 0), &pocket = Weapon(u"Pocket", true, 0, 0);
            Yes(back, u"m_InHolster") = true, In(back, u"m_Mesh") = &Make(u"Engine.SkeletalMeshComponent"), Carry(back), Carry(pocket), In(*hands, u"m_InvManager") = bag;
            Expect(does(u"HideHolsteredItems") == Success() && does(u"ShowHolsteredItems") == Success(), "what one carries on the back is shown or not");
            In(*murphy, u"m_InventoryController") = nullptr;
            Expect(does(u"HideHolsteredItems") == Failure(), "not without hands");
            In(*murphy, u"m_InventoryController") = hands;

            // Loading a weapon
            const Members fires = Inside(machine, *In(gun, u"m_WeaponSpec"), u"m_30Fire"), holds = fires.Inside(u"m_XAmmo");
            holds.Get<int32_t>(u"m_ClipAmmo") = 10, holds.Get<bool>(u"m_ReloadAtOnce") = true, fires.Get<uint8_t>(u"m_GunType") = 2;
            for (const auto& [type, amount] : { std::pair{ uint8_t(2), 4 }, std::pair{ uint8_t(1), 50 }, std::pair{ uint8_t(2), 1 } })
            {
                ScriptObject& ammo = Make(u"SHGame.SHInventory_Ammo");
                Byte(*(In(ammo, u"m_AmmoDef") = &Make(u"SHGame.SHInventoryDef_Ammo")), u"m_GunType") = type, Carry(ammo, amount);
            }
            ScriptObject* load = does(u"Reload");
            const int32_t few = Whole(*load, u"m_AmmoAmout");
            Whole(gun, u"m_Ammo") = 9, load = does(u"Reload");
            Expect(few == 5 && Whole(*load, u"m_AmmoAmout") == 1 && Yes(*load, u"m_AllAtOnce"), "a weapon is loaded with what there is and what it holds");
            Hold(nullptr);
            Expect(!does(u"Reload"), "if there is one");

            // Being pulled out of a hiding place
            Expect(!does(u"BeingTakenOut"), "nobody pulls");
            ScriptObject &asked = Make(u"SHGameAI.SHAIGlobalRequest"), &enemy = Person(u"SHGame.SHPawn");
            Called(asked, u"m_TheChosensAnswer") = Name(u"Pulled"), In(asked, u"m_TheChosenOne") = &Agent(&enemy), KeepInMind(machine, state, *memory, Name(u"AI_MemTag_TakeMeOutOfHidespot"), &asked);
            ScriptObject* const pulled = does(u"BeingTakenOut");
            Expect(Called(*pulled, u"m_AnimName") == Name(u"Pulled") && In(*pulled, u"m_Enemy") == &enemy, "somebody pulls");

            // What friends are told about a fight
            Expect(does(u"CombatStarted") == Success() && HasPawnState(machine, *murphy, 28) && !told_friends, "without somebody to tell friends, only the state changes");
            ScriptObject& presence = *(state.presence = &Make(u"SHGame.RichPresenceManager"));
            Expect(does(u"CombatEnded") == Success() && !told_friends && !HasPawnState(machine, *murphy, 28), "friends did not know of the fight");
            ScriptArray& kinds = List(presence, u"m_PawnTypeIndex");
            const auto kinds_are = [&](std::initializer_list<int32_t> v) { ResizeArray(ElementOf(machine, presence, u"m_PawnTypeIndex"), kinds, int32_t(v.size())), std::copy(v.begin(), v.end(), reinterpret_cast<int32_t*>(kinds.data)); };
            kinds_are({ 1, 4, 9 });
            const auto fight = [&](std::initializer_list<uint8_t> types) {
                std::vector<ScriptObject*> enemies;
                for (const uint8_t type : types)
                {
                    ScriptObject& one = Person(u"SHGame.SHPawn");
                    Byte(one, u"m_PawnType") = type, enemies.push_back(&Agent(&one));
                }
                Put(*memory, u"m_MyEnemies", enemies), does(u"CombatStarted");
                return Whole(presence, u"m_CombatVal");
            };
            Expect(fight({}) == 0 && fight({ 0 }) == 1 && fight({ 0, 0 }) == 2 && fight({ 1 }) == 4 && fight({ 1, 1, 1 }) == 5 && fight({ 0, 1 }) == 0 && fight({ 0, 0, 2 }) == 9 && told_friends == &presence && Yes(presence, u"m_InCombat"), "they are told who the enemies are");
            Expect(Refused([&] { fight({ 3 }); }, "of a kind"), "nobody knows what to say of others");
            told_friends = nullptr, does(u"CombatEnded");
            Expect(told_friends && !Yes(presence, u"m_InCombat"), "and when it is over");
            In(*bridge, u"m_Pawn") = nullptr;
            Expect(Other(Named(u"CombatStarted")) == Success() && !Yes(presence, u"m_InCombat"), "nobody fights");
        }

        void Commands()
        {
            ScriptObject &enemy = Person(u"SHGame.SHPawn", { 0, 300, 50 }), &skin = *(In(enemy, u"Mesh") = &Make(u"SHGame.SHAnimSkelMeshComponent")), &his = Agent(&enemy), &figure = Make(u"Engine.SkeletalMeshActor"), &shape = *(In(figure, u"SkeletalMeshComponent") = &Make(u"Engine.SkeletalMeshComponent"));
            ScriptObject &its = Agent(&figure, u"SHGameAI.AIAgentActor"), &thing = Agent(&Make(u"Engine.Actor"), u"SHGameAI.AIAgentActor");
            const auto command = [&](const char16_t* kind) -> ScriptObject& { return Make(u"SHGameAI.SHAICommand" + std::u16string(kind)); };

            ScriptObject &camera = command(u"SetCamera"), &dodge = command(u"Dodge"), &turn = command(u"TurnAnimated"), &speech = command(u"Speech"), &gesture = command(u"Gesture"), &grapple = command(u"CloseCombatStart"), &set = Make(u"Engine.AnimSet");
            In(camera, u"m_Mode") = info, Whole(dodge, u"m_DodgeIndex") = 3, In(turn, u"m_Target") = &his, Called(speech, u"m_ID") = Name(u"Hello"), Yes(speech, u"m_Generic") = true;
            Called(gesture, u"m_AnimName") = Name(u"Wave"), In(gesture, u"m_AnimSet") = &set, Yes(gesture, u"m_FullBodyAnimation") = true, In(grapple, u"m_Enemy") = &his, Yes(grapple, u"m_Attacker") = true, Whole(grapple, u"m_Phase") = 2;
            ScriptObject *const says = Other(speech), *const waves = Other(gesture), *const grabs = Other(grapple);
            Expect(In(*Other(camera), u"m_Mode") == info && Whole(*Other(dodge), u"DodgeIndex") == 3 && Near(Way(*Other(turn), u"m_DesiredDirection"), { 0, 1, 0 }), "the camera, dodging, turning");
            Expect(Called(*says, u"m_ID") == Name(u"Hello") && Yes(*says, u"m_IsGeneric") && Called(*waves, u"m_Animation") == Name(u"Wave") && At(*waves, u"m_AnimSets") == &set && Yes(*waves, u"bFullBodyAnim") && In(*grabs, u"m_Enemy") == &enemy && Yes(*grabs, u"m_AmIAnAttacker") && Whole(*grabs, u"m_Phase") == 2,
                "speaking, gestures, struggles");
            ScriptObject& shade = command(u"ShaderValue");
            const bool other_value = Other(shade) == Success();
            Called(shade, u"m_ID") = Name(u"ShadeCloseToMe"), Real(shade, u"m_FloatValue1") = 5, Yes(shade, u"m_BoolValue1") = true;
            ScriptObject* const effect = Other(shade);
            Expect(other_value && Called(*effect, u"m_ID") == Name(u"ShadeClose") && Real(*effect, u"m_FloatValue1") == 5 && Yes(*effect, u"m_BoolValue1"), "one effect is an action");

            // Being hurt
            ScriptObject &hurt = command(u"Damage"), &harm = *(In(hurt, u"m_DamageInfo") = &Make(u"SHGame.PawnActionDamage"));
            const Members given = Inside(machine, harm, u"m_PawnDamageInfo");
            given.Get<int32_t>(u"m_Damage") = 12, given.Get<ScriptObject*>(u"m_DamageType") = info;
            const auto hurts = [&](uint8_t how, int32_t reaction) {
                Byte(hurt, u"m_DamageModification") = how, given.Get<int32_t>(u"m_Reaction") = reaction;
                ScriptObject& action = *Other(hurt);
                const Members taken = Inside(machine, action, u"m_PawnDamageInfo");
                return std::tuple{ taken.Get<int32_t>(u"m_Reaction"), taken.Get<ScriptObject*>(u"m_DamageType") == nullptr, Yes(action, u"bKill"), Yes(action, u"bPermanentKnockDown") };
            };
            Expect(hurts(0, 1) == std::tuple{ 1, false, false, false } && hurts(1, 1) == std::tuple{ 3, true, false, false } && hurts(2, 1) == std::tuple{ 3, true, false, true } && hurts(3, 3) == std::tuple{ 2, true, false, false } && hurts(3, 1) == std::tuple{ 1, false, false, false } &&
                       hurts(4, 1) == std::tuple{ 1, false, true, false },
                "a wound may be made worse or less");

            // Others who take part
            ScriptObject &blend = command(u"BlendStart"), &progress = command(u"Progress"), &scripted = command(u"ScriptedInput");
            for (ScriptObject* one : { &blend, &progress, &scripted })
                Put(*one, u"m_OtherActors", { &his, nullptr, &thing, &its });
            Called(blend, u"m_Pose0") = Name(u"Pose"), Byte(blend, u"m_AttachmentType") = 2, Real(progress, u"m_Progress") = 0.25f, Whole(progress, u"m_Phase") = 1;
            const auto both = [&](ScriptObject& action) { return Count(action, u"OtherMeshes") == 2 && At(action, u"OtherMeshes") == &skin && At(action, u"OtherMeshes", 1) == &shape; };
            ScriptObject &begins = *Other(blend), &goes = *Other(progress);
            Expect(both(begins) && Called(begins, u"ProgressAnim0") == Name(u"Pose") && Byte(begins, u"AttachmentType") == 2 && both(goes) && Real(goes, u"m_Progress") == 0.25f && Whole(goes, u"m_Phase") == 1, "movements in which others take part");
            Way(*murphy, u"Location") = { 1, 2, 100 }, Real(*(In(*murphy, u"CylinderComponent") = &Make(u"Engine.CylinderComponent")), u"CollisionHeight") = 90;
            Inside(machine, scripted, u"m_AnimationInfo").Get<ScriptName>(u"m_Animation") = Name(u"Push"), Put(scripted, u"m_AnimSets", { nullptr, &set }), Yes(scripted, u"m_DoNotFinish") = true;
            ScriptObject& pushes = *Other(scripted);
            Expect(both(pushes) && Called(pushes, u"AnimName") == Name(u"Push") && Count(pushes, u"m_AnimSets") == 1 && Near(Way(pushes, u"m_StartPos"), { 1, 2, 10 }) && Near(Way(pushes, u"m_StartDir"), { 1, 0, 0 }) && Yes(pushes, u"bDoNotFinish") && Yes(pushes, u"DisableWorldCollision"), "one that a level asks for");
            ScriptObject& step = Make(u"SHGameAI.ScriptControl_ScriptedInputContest");
            In(progress, u"m_Instigator") = &Agent(&step, u"SHGameAI.AIAgentActor");
            Expect(Other(progress) != nullptr, "and a step of it that hears how far it is");

            // Telling a step of the level
            ScriptObject& inform = command(u"InformAboutActionStatus");
            In(inform, u"m_Target") = &thing;
            const bool nobody = Other(inform) == Success();
            In(inform, u"m_Target") = In(progress, u"m_Instigator"), Called(inform, u"m_ActionName") = Name(u"pull"), Called(inform, u"m_ActionStatus") = Name(u"Start");
            for (const char16_t* text : { u"Pull", u"Push", u"PULL" })
                More(step, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = text;
            const auto link = [&](int32_t i) { return InList(machine, step, u"OutputLinks", List(step, u"OutputLinks"), i); };
            link(2).Get<bool>(u"bDisabled") = true, Other(inform);
            const bool heard = link(0).Get<bool>(u"bHasImpulse") && !link(1).Get<bool>(u"bHasImpulse") && !link(2).Get<bool>(u"bHasImpulse") && Byte(step, u"m_Status") == 0;
            Called(inform, u"m_ActionStatus") = Name(u"FinishContest"), Other(inform);
            Expect(nobody && heard && Byte(step, u"m_Status") == 2, "a step hears of what is done");

            // An action that is there already
            ScriptObject &ready = command(u"PawnAction"), &strike = Make(u"SHGame.PawnActionAttackStandard"), &socket = Make(u"SHGame.PawnActionSocketData"), &turns = Make(u"SHGame.PawnActionTurn");
            const auto with = [&](ScriptObject* action) { return In(ready, u"m_PawnAction") = action, Other(ready) == action; };
            const bool alone = with(&strike) && with(&socket) && with(&turns) && with(nullptr) && !In(strike, u"m_Target") && !In(socket, u"m_Target");
            In(*memory, u"m_PriorityEnemy") = &his, Way(*In(*body, u"m_Position"), u"m_Act") = { 0, 0, 0 };
            Way(strike, u"m_TargetPosition") = { 1, 0, 0 };
            const bool aimed = with(&strike) && !In(strike, u"m_Target");
            Way(strike, u"m_TargetPosition") = {};
            Expect(alone && aimed && with(&strike) && In(strike, u"m_Target") == &enemy && with(&strike) && with(&socket) && In(socket, u"m_Target") == &enemy && with(&turns) && Near(Way(turns, u"m_DesiredDirection"), { 0, 1, 0 }), "a ready action gets the enemy for its target");

            // Calling somebody
            ScriptObject& call = command(u"SpawnActor");
            Yes(call, u"m_OnlyTeleportRequired") = true, Called(call, u"m_MemoryTag") = Name(u"Friend");
            const bool unknown = Other(call) == Failure();
            Yes(call, u"m_OnlyTeleportRequired") = false;
            Expect(unknown && Other(call) == Failure(), "one who is not known, or of no kind, does not come");
            Expect(Other(command(u"TriggerKismetEvent")) == Success() && !Other(command(u"Wait")), "nothing in the level listens, and waiting is no deed");
        }

        // What offers come to
        void Offers()
        {
            const Minds::Mind of{ machine, *body };
            ScriptObject &use = Make(u"SHGameAI.SHAICommandInteract"), &taker = Make(u"SHGameAI.SHAICommandPickUp");
            const auto offer = [&](uint8_t id, ScriptObject* target, ScriptObject* data = nullptr) -> ScriptObject& {
                ScriptObject& o = Make(u"SHGame.SHInteraction");
                Byte(o, u"m_ID") = id, In(o, u"m_Target") = target, In(o, u"m_Instigator") = murphy, In(o, u"m_Data") = data;
                return o;
            };
            const auto comes_to = [&](ScriptObject& o) { return Deeds::Offered(machine, state, of, use, o); };
            constexpr std::pair<uint8_t, const char16_t*> kSimple[] = { { 17, u"OpenInventory" }, { 19, u"PushStart" }, { 20, u"PushStop" }, { 16, u"Use" }, { 8, u"Check" }, { 26, u"Check" }, { 10, u"Open" }, { 11, u"Close" }, { 12, u"Lock" }, { 13, u"Unlock" }, { 14, u"Examine" }, { 15, u"Interaction" } };
            bool all = true;
            for (const auto& [id, name] : kSimple)
                all = all && IsA(comes_to(offer(id, info)), (u"SHGame.PawnAction" + std::u16string(name)).c_str());
            Expect(all && !comes_to(offer(9, info)), "what is offered becomes an action");
            ScriptObject &door = Make(u"SHGame.SHInteractionData_DoorOpen"), &text = Make(u"SHGame.SHInteractionData_Examine");
            Byte(door, u"DoorOpenType") = 1, Text(text, u"m_SpeechID") = u"Old";
            const uint8_t softly = Byte(*comes_to(offer(10, info, &door)), u"m_OpenType");
            Byte(door, u"DoorOpenType") = 0;
            Expect(softly == 1 && Byte(*comes_to(offer(11, info, &door)), u"m_CloseType") == 2 && Text(*comes_to(offer(14, info, &text)), u"m_SpeechID") == u"Old", "with what it says about it");
            ScriptObject &places = Make(u"SHGame.SHInteractionExecDesc"), &from = offer(16, info);
            const Members point = More(places, u"m_Points");
            point.Get<Vector>(u"m_Pos") = { 1, 2, 3 }, point.Get<Vector>(u"m_Dir") = { 0, 1, 0 }, In(from, u"m_ExecDesc") = &places;
            Expect(Near(Way(*comes_to(from), u"m_StartPos"), { 1, 2, 3 }), "it begins at the first place");

            // Things that lie there
            ScriptObject &lying = Make(u"SHGame.SHPickup"), &gun = Weapon(u"Gun", true, 1, 1);
            Expect(!comes_to(offer(7, &lying)), "nothing lies there");
            In(lying, u"m_Item") = &gun;
            ScriptObject* taken = comes_to(offer(7, &lying));
            const bool kept = In(*taken, u"m_Item") == &gun && Yes(*taken, u"m_KeepInHand") && In(gun, u"m_Owner") == &lying && !Yes(*taken, u"m_KeepAnimSet");
            const auto takes = [&] { return Deeds::Offered(machine, state, of, taker, offer(7, &lying)); };
            const bool other = !Yes(*takes(), u"m_KeepAnimSet");
            Carry(gun);
            Expect(kept && other && Yes(*takes(), u"m_KeepAnimSet"), "one takes it, and holds it as before if one has such a weapon");

            // Hiding places
            ScriptObject &old_place = Make(u"SHGame.Hidespot"), &place = Make(u"SHGame.ActionPoint2_HideSpot"), &names = Make(u"SHGame.SHInteractionData_HidespotEnter");
            ScriptObject &leaving = Make(u"SHGame.SHInteractionData_HidespotLeave"), &pulling = Make(u"SHGame.SHInteractionData_HidespotTakeOut");
            Called(names, u"AnimName") = Name(u"In"), Called(names, u"AnimNameIdle") = Name(u"Sit"), Called(leaving, u"AnimName") = Name(u"Out"), Called(pulling, u"AnimNameEnemy") = Name(u"Pull"), Called(pulling, u"AnimNamePlayer") = Name(u"Fall");
            Expect(Called(*comes_to(offer(2, &old_place, &names)), u"m_AnimNameIdle") == Name(u"Sit") && Called(*comes_to(offer(3, &old_place, &leaving)), u"m_AnimName") == Name(u"Out") && !comes_to(offer(2, &old_place)) && !comes_to(offer(3, info)), "a hiding place of the old kind");
            Expect(!comes_to(offer(2, &place)) && !comes_to(offer(3, &place)), "one that does not know who comes");
            const Members hides = More(place, u"m_DataHide");
            Inside(machine, place, u"m_Tweaks").Get<bool>(u"m_Snap") = true;
            hides.Get<ScriptName>(u"m_AnimEnter") = Name(u"In"), hides.Get<ScriptName>(u"m_AnimLeave") = Name(u"Out"), hides.Get<ScriptName>(u"m_AnimTakeOut") = Name(u"Fall");
            ScriptObject* const enters = comes_to(offer(2, &place));
            Expect(Called(*enters, u"m_AnimName") == Name(u"In") && Yes(*enters, u"m_SnapToTerrain") && Called(*comes_to(offer(3, &place)), u"m_AnimName") == Name(u"Out"), "one that does");
            ScriptObject &asked = Make(u"SHGameAI.SHAIGlobalRequest"), &hidden = Person(u"SHGame.SHPawn");
            const auto pulls = [&](ScriptObject& target, ScriptObject* data) { return comes_to(offer(4, &target, data)); };
            const bool unasked = !pulls(place, nullptr);
            KeepInMind(machine, state, *memory, Name(u"AI_MemTag_TakeHimOutOfHidespot"), &asked), In(place, u"m_HiddenPawn") = &hidden;
            const bool cannot = !pulls(place, nullptr) && Byte(asked, u"m_Status") == 3 && !pulls(old_place, nullptr);
            More(place, u"m_DataPull").Get<ScriptName>(u"m_AnimTakeOut") = Name(u"Pull");
            ScriptObject* pulled = pulls(place, nullptr);
            const bool well = Byte(asked, u"m_Status") == 2 && Called(asked, u"m_TheChosensAnswer") == Name(u"Fall") && In(*pulled, u"m_HiddenPawn") == &hidden && Called(*pulled, u"m_AnimName") == Name(u"Pull");
            In(old_place, u"Intruder") = murphy, pulled = pulls(old_place, &pulling);
            Expect(unasked && cannot && well && In(*pulled, u"m_HiddenPawn") == murphy && Called(*pulled, u"m_HiddenPawnAnimName") == Name(u"Fall"), "somebody is pulled out");

            // Ways to balance on
            ScriptObject &beam = Make(u"SHGame.ActionPoint2_Trajectory"), &old_beam = Make(u"SHGame.ActionPointMoveOnTrajectory"), &data = Make(u"SHGame.SHInteractionData_ActionPointUse");
            Expect(Refused([&] { comes_to(offer(5, &beam)); }, "does not know"), "a way for others");
            const Members walks = More(beam, u"m_UserData");
            walks.Get<ScriptName>(u"m_Forward") = Name(u"Go"), walks.Get<ScriptName>(u"m_LeaveForward") = Name(u"Off"), walks.Get<ScriptName>(u"m_LeaveBackward") = Name(u"Back"), walks.Get<bool>(u"m_CollideWithWorld") = true, Put(beam, u"m_Path", { info });
            for (int32_t i = 0; i < 3; i++) // however hard the game is
            {
                const auto set = [&](ScriptObject& o, const char16_t* name, const char16_t* flag) {
                    const ObjectVariable& v = VariableOf(machine, *o.type, name);
                    const Members one(machine, *v.structure, o.data + v.offset + size_t(i) * v.element_size);
                    one.Get<bool>(flag) = true, one.Get<float>(u"m_FallTimeout") = 4;
                };
                set(beam, u"m_Settings", u"m_Balance"), set(old_beam, u"DifficultyProperties", u"m_ShouldBalance");
            }
            ScriptObject* walk = comes_to(offer(5, &beam));
            Expect(Called(*walk, u"m_Forward") == Name(u"Go") && Yes(*walk, u"m_ShouldBalance") && Real(*walk, u"m_FallTimeout") == 4 && Yes(*walk, u"m_CollideWithWorld") && At(*walk, u"m_Path") == info, "a way to balance on");
            Put(old_beam, u"m_AssociatedPathPoints", { nullptr, info }), Called(old_beam, u"m_EnterForward") = Name(u"On"), Yes(data, u"DisableActorCollision") = true, Called(old_beam, u"m_LeaveBackward") = Name(u"Back");
            walk = comes_to(offer(5, &old_beam, &data));
            Expect(Count(*walk, u"m_Path") == 1 && Called(*walk, u"m_Enter") == Name(u"On") && Yes(*walk, u"m_ShouldBalance") && !Yes(*walk, u"m_CollideWithActors") && Yes(*walk, u"m_CollideWithWorld") && !comes_to(offer(5, &old_beam)), "one of the old kind");
            const auto leaves = [&](ScriptObject* what, const char16_t* how) { return SetPawnState(machine, *murphy, 10, true, what), Player(Named(how)); };
            Expect(Called(*leaves(&beam, u"LeaveTrajectoryEnd"), u"m_AnimLeave") == Name(u"Off") && Called(*leaves(&beam, u"LeaveTrajectoryStart"), u"m_AnimLeave") == Name(u"Back") && Called(*leaves(&old_beam, u"LeaveTrajectoryStart"), u"m_AnimLeave") == Name(u"Back") && !leaves(info, u"LeaveTrajectoryEnd"),
                "one leaves them at one end or the other");

            // Places where something is done
            ScriptObject &spot = Make(u"SHGame.ActionPoint2"), &moved = Make(u"Engine.Actor"), &skin = Make(u"Engine.SkeletalMeshComponent"), &own = Make(u"SHGame.ActionPoint2Component_CustomAction");
            const bool plain = IsA(comes_to(offer(1, &spot)), u"SHGame.PawnActionActionPointUse");
            Put(moved, u"Components", { info, &skin }), Put(spot, u"m_AnimAnimActors", { nullptr, &moved }), Called(data, u"AnimUseName") = Name(u"Turn"), Yes(data, u"DoNotFinish") = true;
            ScriptObject *const uses = comes_to(offer(1, &spot, &data)), *const elsewhere = comes_to(offer(1, info, &data));
            Expect(plain && Called(*uses, u"AnimName") == Name(u"Turn") && Yes(*uses, u"bDoNotFinish") && Count(*uses, u"OtherMeshes") == 1 && At(*uses, u"OtherMeshes") == &skin && Count(*elsewhere, u"OtherMeshes") == 0, "a place that is used, and what moves with it");
            const Members user = More(own, u"m_AllowedUsers");
            user.Get<ScriptName>(u"m_AnimEntry") = Name(u"Sit"), user.Get<ScriptName>(u"m_AnimLeave") = Name(u"Rise"), user.Get<float>(u"m_CollCylinderHeight") = 30;
            Put(spot, u"m_CompList", { &own }), Inside(machine, spot, u"m_Tweaks").Get<float>(u"m_ApproachSpeed") = 70, Whole(spot, u"m_ActiveCompIndex") = -1;
            ScriptObject &chosen = Make(u"SHGame.SHInteractionData_CustomAction"), &agent = Agent(&spot, u"SHGameAI.AIAgentInteractCustomAction");
            Inside(machine, chosen, u"m_Data").Get<int32_t>(u"Dummy") = 1, In(use, u"m_Interaction") = &agent;
            ScriptObject *const sits = comes_to(offer(21, &spot, &chosen)), *const rises = comes_to(offer(22, &spot, &chosen));
            Expect(Called(*sits, u"AnimName") == Name(u"Sit") && Yes(*sits, u"bDoNotFinish") && Called(*rises, u"AnimName") == Name(u"Rise") && !Yes(*rises, u"bDoNotFinish") && Real(*sits, u"NewPawnCylinderHeight") == 30 && Real(*sits, u"ApproachSpeed") == 70, "a place with an action of its own");
            Real(*(In(*murphy, u"CylinderComponent") = &Make(u"Engine.CylinderComponent")), u"CollisionHeight") = 90;
            const auto goes = [&] { return Player(Named(u"LeaveCurrentAP")); };
            const bool nowhere = goes() == Failure();
            In(*now, u"m_ActionPoint") = &agent;
            const bool inactive = goes() == Failure();
            Whole(spot, u"m_ActiveCompIndex") = 0;
            const bool no_action = goes() == Failure();
            user.Get<ScriptName>(u"m_AnimAction") = Name(u"Read");
            ScriptObject* const left = goes();
            Expect(nowhere && inactive && no_action && Called(*left, u"AnimName") == Name(u"Rise") && Near(Way(*left, u"m_StartPos"), { 0, 0, -90 }), "and leaving the one where one is");
            ScriptObject& peeked = Make(u"SHGame.Door");
            In(*now, u"m_DoorPeeked") = &Agent(&peeked, u"SHGameAI.AIAgentDoor");
            Expect(IsA(Player(Named(u"OpenPeekedDoor")), u"SHGame.PawnActionOpen") && IsA(Player(Named(u"ClosePeekedDoor")), u"SHGame.PawnActionClose"), "a door that is ajar");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Attacks, &Test::Names, &Test::Commands, &Test::Offers })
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
