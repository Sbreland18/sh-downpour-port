// The services of a character's mind (mind_services.h), with a made-up person and no game data. The comparison with the original is
// native/parity/mind_parity.inl.

#include "ai_commands.h"
#include "ai_orders.h"
#include "mind_services.h"
#include "mind_world.h"
#include "minds.h"
#include "player_turn.h"

namespace
{
    using namespace MindTest;

    enum PersonState : uint32_t { kStrafes, kFights, kBlocks, kCloseCombat, kPushes, kArmed, kScripted, kStunned, kPeeks, kAtPoint = 10, kLies, kMayAttack = 13, kInteracts, kHoldsItem = 17, kHoldsGadget };
    constexpr uint8_t kWaits = 0, kDone = 1, kFailed = 2;

    struct Test : MindWorld
    {
        void Early(ScriptObject* service) { Expect(TickServiceOfMind(machine, state, *service, false), "its turn before the brain"); }
        void Late(ScriptObject* service) { Expect(TickServiceOfMind(machine, state, *service, true), "its turn after the brain"); }
        uint8_t& Answer(ScriptObject& request) { return Byte(request, u"m_Status"); }
        ScriptObject* Known(const char16_t* name) { return KeptInMind(machine, state, *memory, Name(name)); }
        ScriptObject& Command(const char16_t* kind = u"SHGameAI.SHAICommandWait")
        {
            ScriptObject& command = Make(kind);
            Yes(command, u"m_ReferenceCountingEnabled") = true, Byte(command, u"m_Status") = 1;
            return command;
        }
        ScriptObject& Order(ScriptObject& command, uint8_t priority)
        {
            ScriptObject& order = Make(u"SHGameAI.AIServiceRequestScriptControlCommand");
            Byte(order, u"m_CommandPriority") = priority;
            Hold(machine, CommandPlace(Inside(machine, order, u"m_ScriptCommand")), &command);
            return order;
        }

        // Commands of the level's scripts
        void Orders()
        {
            ScriptObject &first = Command(), &second = Command(), &forced = Command(), &odd = Make(u"SHGameAI.AIServiceRequestScriptControlSetLeader"), &done = Make(u"SHGameAI.AIServiceRequestScriptControlSetLeader");
            ScriptObject &one = Order(first, 0), &two = Order(second, 0), &three = Order(forced, 1), &four = Order(first, 9);
            Answer(done) = kDone;
            Put(*orders, u"m_NewRequests", { &one, &odd, &two, &three, &done, &four });
            Early(orders);
            ScriptObject *const all = Known(u"AI_ScriptControlCommand"), *const other = Known(u"AI_ForcedScriptControlCommand");
            Expect(IsA(all, u"OurGameAI.AICommandParallel") && Count(*all, u"m_InputCommands") == 2 && Byte(*all, u"m_ParallelType") == 1, "the usual commands become one");
            Expect(other && Count(*other, u"m_InputCommands") == 1 && !Known(u"AI_ParallelControlCommand"), "the forced ones another");
            Expect(Count(*orders, u"m_NewRequests") == 0 && Count(*orders, u"m_LongTimeRequests") == 4 && Answer(odd) == kFailed && Answer(done) == kDone, "other requests fail, if they are not done yet");
            Expect(Whole(first, u"m_ReferencersNumber") == 3 && Count(*orders, u"m_AICommandsForExecution") == 0, "a command knows how many places have it");

            Answer(two) = kFailed, Answer(three) = kDone, Byte(first, u"m_Status") = 3;
            Late(orders);
            Expect(Answer(one) == kDone && Byte(second, u"m_Status") == 4 && Byte(forced, u"m_Status") == 4, "each request knows what became of its command");
            Expect(!Known(u"AI_ScriptControlCommand") && !Known(u"AI_ForcedScriptControlCommand"), "what has not begun is given up");
            ScriptObject &fails = Command(), &lost = Order(fails, 0);
            Put(*orders, u"m_LongTimeRequests", { &lost, &odd }), Byte(fails, u"m_Status") = 4;
            Late(orders);
            Expect(Answer(lost) == kFailed, "a request fails with its command");
            Put(*orders, u"m_LongTimeRequests", {});
        }

        ScriptObject*& Thing(ScriptObject& person, PersonState which) { return (&In(person, u"m_PawnStateData"))[which]; }

        // What is around
        ScriptObject& Thing(const char16_t* kind, float x)
        {
            ScriptObject &thing = Make(kind), &shape = Make(u"Engine.CylinderComponent");
            Way(thing, u"Location") = { x, 0, 0 }, In(shape, u"Owner") = &thing;
            Inside(machine, shape, u"Bounds").Get<Vector>(u"Origin") = { x, 0, 0 }, Inside(machine, shape, u"Bounds").Get<Vector>(u"BoxExtent") = { 1, 1, 1 };
            state.tree.Add(shape, { { x, 0, 0 }, { 1, 1, 1 } }, false);
            Agent(&thing, u"SHGameAI.AIAgentActor");
            return thing;
        }
        void Around()
        {
            ScriptObject &near_one = Thing(u"SHGame.InterestingPoint", 20), &far_one = Thing(u"SHGame.InterestingPoint", 60), &off = Thing(u"SHGame.InterestingPoint", 30), &away = Thing(u"SHGame.InterestingPoint", 500), &chair = Thing(u"Engine.StaticMeshActor", 10);
            Yes(near_one, u"m_LookAt") = Yes(far_one, u"m_AimAt") = Yes(away, u"m_LookAt") = true;
            ScriptObject &wanted = Make(u"SHGameAI.SHAIServiceRequestInformationEntities"), &once = Make(u"SHGameAI.SHAIServiceRequestInformation"), &kind = Make(u"SHGameAI.AIActorTypeDirect");
            Put(kind, u"m_ActorType", { Class(u"SHGame.InterestingPoint") });
            In(wanted, u"m_SupportedObject") = &kind, Real(wanted, u"m_Radius") = 100, Of<ScriptName>(wanted, u"m_MemoryStoreID") = Name(u"Near"), Yes(wanted, u"m_Persistent") = true, Real(wanted, u"m_UpdateTimeDelta") = 2;
            Real(*now, u"m_Time") = 5;
            Put(*around, u"m_Requests", { &wanted, &once });
            Early(around), Late(around);
            ScriptObject* const found = Known(u"Near");
            const auto what = [&](int32_t i) { ScriptObject* const agent = found ? At(*found, u"m_Array", i) : nullptr; return agent ? In(*agent, u"m_WrappedObject") : nullptr; };
            Expect(found && Count(*found, u"m_Array") == 2 && what(0) == &near_one && what(1) == &far_one, "things of a kind that are near, the nearest first");
            Expect(Real(wanted, u"m_NextUpdateTime") == 7 && Count(*around, u"m_Requests") == 1 && Answer(once) == kFailed, "asked for again and again, or not at all");
            Yes(near_one, u"m_LookAt") = false;
            Early(around);
            Expect(Count(*found, u"m_Array") == 2, "but not before its time");
            Real(*now, u"m_Time") = 7, Yes(wanted, u"m_Persistent") = false;
            Early(around);
            Expect(Known(u"Near") == found && Count(*found, u"m_Array") == 1 && Answer(wanted) == kDone && Count(*around, u"m_Requests") == 0, "or only once");
            static_cast<void>(off), static_cast<void>(chair);

            // Who hides where the player is
            ScriptObject &hidden = Make(u"SHGameAI.SHAIServiceRequestInformationHiddenEnemy"), &all = Make(u"SHGameAI.SHAIManager"), &services_of_all = Make(u"OurGameAI.AIServiceLayerSimple"), &shared = Make(u"SHGameAI.SHAIGlobalServiceMemory"), &cupboard = Make(u"SHGame.Hidespot");
            In(*game, u"m_AIManager") = &all, In(all, u"m_Services") = &services_of_all;
            const auto look = [&] { Answer(hidden) = kWaits, Put(*around, u"m_Requests", { &hidden }), Early(around); };
            Of<ScriptName>(hidden, u"m_MemoryStoreID") = Name(u"Hides"), Real(hidden, u"m_NextUpdateTime") = 8;
            look();
            Expect(Count(*around, u"m_Requests") == 1, "it waits for its time");
            Real(hidden, u"m_NextUpdateTime") = 0;
            look();
            Expect(Count(*around, u"m_Requests") == 1, "or for a memory that all share");
            AddTo(services_of_all, u"Memory", shared);
            KeepInMind(machine, state, shared, Name(u"AI_PlayerIsUsingThisAP"), murphy);
            look();
            Expect(!Known(u"Hides") && Answer(hidden) == kFailed, "somebody who does not hide");
            Thing(*murphy, kAtPoint) = &cupboard;
            look();
            Expect(Known(u"Hides") == me, "and somebody who does");
            Thing(*murphy, kAtPoint) = nullptr;

            // What is worth a look, and what to aim at
            ScriptObject &pickup = Make(u"SHGame.SHPickup"), &puzzle = Make(u"SHGame.SHPickupFactory_Puzzle"), &chairs = *AgentOf(machine, state, &chair), &of_pickup = Agent(&pickup, u"SHGameAI.AIAgentActor"), &of_puzzle = Agent(&puzzle, u"SHGameAI.AIAgentActor");
            Expect(IsInteresting(machine, chairs, false) && !IsInteresting(machine, chairs, true), "a chair may be looked at");
            Expect(IsInteresting(machine, of_pickup, false) && !IsInteresting(machine, of_pickup, true), "something to pick up");
            In(pickup, u"m_Item") = &Make(u"SHGame.SHInventory_Ammo");
            const bool shells = IsInteresting(machine, of_pickup, false);
            In(pickup, u"m_Item") = &Make(u"SHGame.SHInventory_Puzzle");
            Expect(!shells && IsInteresting(machine, of_pickup, false), "if it belongs to a puzzle");
            const bool gone = IsInteresting(machine, of_puzzle, false);
            Byte(puzzle, u"m_State") = 2;
            Expect(!gone && IsInteresting(machine, of_puzzle, false), "and is still there");
        }

        // What it remembers of others
        ScriptObject& Event(const char16_t* kind, ScriptObject* who)
        {
            ScriptObject& event = Make(kind);
            In(event, u"m_EventMaker") = who;
            return event;
        }
        bool Has(const char16_t* list, std::initializer_list<ScriptObject*> all) { return Count(*memory, list) == int32_t(all.size()) && std::equal(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(List(*memory, list).data)); }
        void Others()
        {
            ScriptObject &friendly = Person(u"SHGame.SHPawn", { 50, 0, 0 }), &hostile = Person(u"SHGame.SHPawn", { 30, 0, 0 }), &other = Person(u"SHGame.SHPawn", { 10, 0, 0 }), &nearer = Person(u"SHGame.SHPawn", { 5, 0, 0 });
            ScriptObject &a = Agent(&friendly), &b = Agent(&hostile), &c = Agent(&other), &d = Agent(&nearer);
            ScriptObject &leads = Make(u"SHGameAI.AIServiceRequestScriptControlSetLeader"), &against = Make(u"SHGameAI.AIServiceRequestScriptControlSetEnemy"), &insert = Make(u"SHGameAI.SHAIServiceRequestMemoryInsert"), &nameless = Make(u"SHGameAI.SHAIServiceRequestMemoryInsert");
            ScriptObject &odd = Make(u"SHGameAI.AIRequestPath"), &also = Make(u"SHGameAI.AIServiceRequestScriptControlSetEnemy");
            In(leads, u"m_Leader") = &a, In(against, u"m_Enemy") = &b, In(also, u"m_Enemy") = &d, Of<ScriptName>(insert, u"m_IndexToInsert") = Name(u"Thought"), In(insert, u"m_ObjectToInsert") = &odd;
            Put(*memory, u"m_NewRequests", { &leads, &against, &insert, &nameless, &odd, &also });
            Early(memory), Late(memory);
            Expect(Has(u"m_MyFriends", { &a }) && Has(u"m_MyEnemies", { &b, &d }) && In(*memory, u"m_Leader") == &a, "a leader is a friend, others are enemies");
            Expect(Known(u"Thought") == &odd && Answer(insert) == kDone && Answer(nameless) == kFailed && Answer(odd) == kFailed && Answer(leads) == kDone, "something to remember needs a name");

            Put(*player, u"m_IncomingEvents", { &Event(u"OurGameAI.AIEventSeeActor", &friendly), &Event(u"OurGameAI.AIEventSound", &hostile), &Event(u"OurGameAI.AIEventSeeActor", &other), &Event(u"OurGameAI.AIEventSeeActor", info), &Event(u"OurGameAI.AIEvent", &nearer), &Event(u"OurGameAI.AIEventSound", &nearer) });
            Early(memory);
            Expect(Has(u"m_Friends", { &a }) && Has(u"m_Enemies", { &d, &b }) && Has(u"m_Neutrals", { &c }) && Count(*memory, u"m_AllAgents") == 4 && In(*memory, u"m_PriorityEnemy") == &d, "who is seen or heard, the nearest first");
            Expect(Real(a, u"m_LastSeen") == 10 && Real(b, u"m_LastSeen") == 0 && Real(b, u"m_LastHeard") == 10 && Way(b, u"m_LastKnownPosition").x == 30, "when, and where");
            ScriptObject& strange = Make(u"Engine.Controller");
            In(other, u"Controller") = &strange, Real(*info, u"TimeSeconds") = 12;
            Early(memory);
            Expect(Real(c, u"m_LastSeen") == 10 && Real(a, u"m_LastSeen") == 12 && Count(*memory, u"m_AllAgents") == 4, "again, but not who has an odd controller");

            // Somebody who is here changes sides
            Put(*player, u"m_IncomingEvents", {}), In(against, u"m_Enemy") = &c, Put(*memory, u"m_NewRequests", { &against });
            Way(other, u"Location") = { 1, 0, 0 };
            Early(memory);
            Expect(Has(u"m_Neutrals", {}) && Has(u"m_Enemies", { &c, &d, &b }) && Has(u"m_MyEnemies", { &b, &d, &c }) && In(*memory, u"m_PriorityEnemy") == &c, "somebody becomes an enemy");
            Whole(friendly, u"Health") = Whole(other, u"Health") = 0;
            Early(memory);
            Expect(!In(*memory, u"m_Leader") && Has(u"m_MyFriends", {}) && Has(u"m_Enemies", { &d, &b }), "the dead are forgotten");
            KeepInMind(machine, state, *memory, Name(u"ResetPawnKnowledge"), murphy);
            Early(memory);
            Expect(Count(*memory, u"m_AllAgents") == 0 && Has(u"m_Enemies", {}) && !In(*memory, u"m_PriorityEnemy") && !Known(u"ResetPawnKnowledge") && Has(u"m_MyEnemies", { &b, &d }), "or all are, by a request");

            // They learn it as well
            ScriptObject &his_mind = Make(u"OurGameAI.AIBrainWrapper"), &his_services = Make(u"OurGameAI.AIServiceLayerSimple"), &his_memory = Make(u"SHGameAI.SHAIServiceMemory"), &his_orders = Make(u"SHGame.SHPlayerController");
            In(hostile, u"Controller") = &his_orders, In(his_orders, u"Pawn") = &hostile, In(his_orders, u"m_BrainWrapper") = &his_mind, In(his_mind, u"m_Services") = &his_services;
            AddTo(his_services, u"Memory", his_memory);
            for (const char16_t* request : { u"SHGameAI.AIServiceRequestScriptControlSetFriend", u"SHGameAI.AIServiceRequestScriptControlSetEnemy" })
                Of<ScriptName>(Default(request), u"m_ServiceID") = Name(u"Memory");
            ScriptObject &friends = Make(u"SHGameAI.AIServiceRequestScriptControlSetFriend"), &enemies = Make(u"SHGameAI.AIServiceRequestScriptControlSetEnemy");
            In(friends, u"m_Friend") = In(enemies, u"m_Enemy") = &b;
            Put(*memory, u"m_NewRequests", { &friends });
            Early(memory);
            ScriptObject* const told = At(his_memory, u"m_NewRequests");
            Expect(Has(u"m_MyFriends", { &b }) && IsA(told, u"SHGameAI.AIServiceRequestScriptControlSetFriend") && In(*told, u"m_Friend") == me && Count(his_memory, u"m_NewRequests") == 1, "a friend is told");
            Put(his_memory, u"m_NewRequests", {}), Put(*memory, u"m_NewRequests", { &enemies });
            In(*manager, u"m_Services") = &his_services; // where the manager hears of it too
            Early(memory);
            Expect(Count(his_memory, u"m_NewRequests") == 2 && In(*At(his_memory, u"m_NewRequests"), u"m_Enemy") == me && In(*At(his_memory, u"m_NewRequests", 1), u"m_AffectedPawn") == &b, "an enemy, and the manager");
            Put(*memory, u"m_MyEnemies", {});
            In(*bridge, u"m_Controller") = nullptr;
            Expect(Refused([&] { TickServiceOfMind(machine, state, *memory, false); }, "hears nothing"), "somebody has to hear");
            In(*bridge, u"m_Controller") = player, In(*manager, u"m_Services") = for_all, state.thoughts = nullptr;
            Early(memory);
            state.thoughts = manager;
        }

        // How the body is
        ScriptObject& Item(ScriptObject& item, const char16_t* socket)
        {
            ScriptObject& definition = Make(u"SHGame.SHInventoryDef");
            Inside(machine, definition, u"m_Data").Get<ScriptName>(u"m_LinkSocket") = Name(socket);
            In(item, u"m_Definition") = &definition;
            return item;
        }
        ScriptObject& Weapon(const char16_t* socket, bool strikes, bool shoots, bool flies, uint8_t gun = 0, uint8_t hands = 1)
        {
            ScriptObject &weapon = Item(Make(u"SHGame.SHInventory_Weapon"), socket), &spec = Make(u"SHGame.SHInventoryDef_WeaponSpec"), &ways_to_use = Make(u"SHGame.SHInventoryDef_Weapon");
            In(weapon, u"m_WeaponSpec") = &spec, Inside(machine, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition") = &ways_to_use;
            Inside(machine, spec, u"m_20Animation").Get<uint8_t>(u"m_XOperability") = hands, Inside(machine, spec, u"m_30Fire").Get<uint8_t>(u"m_GunType") = gun;
            for (const auto& [way, allowed] : { std::pair{ u"m_XMelee", strikes }, std::pair{ u"m_XFire", shoots }, std::pair{ u"m_XThrow", flies } })
                Inside(machine, ways_to_use, way).Get<bool>(u"m_Allowed") = allowed;
            return weapon;
        }
        void Carry(std::initializer_list<ScriptObject*> all)
        {
            ResizeArray(ElementOf(machine, *bag, u"m_Slots"), List(*bag, u"m_Slots"), 0);
            for (ScriptObject* one : all)
            {
                const Members slot = More(*bag, u"m_Slots");
                slot.Get<ScriptObject*>(u"m_Item") = one, slot.Get<int32_t>(u"m_Amount") = 3;
            }
        }
        bool Is(const char16_t* what) { return Yes(*now, what); }
        void Body()
        {
            ScriptObject &tired = Make(u"SHGameAI.SHAIHolderFloat"), &weak = Make(u"SHGameAI.SHAIHolderFloat");
            KeepInMind(machine, state, *memory, Name(u"AI_StaminaRunPercentage"), &tired), KeepInMind(machine, state, *memory, Name(u"AI_StaminaCombatPercentage"), &weak);
            Real(*murphy, u"m_Stamina") = 1, Real(*murphy, u"m_CombatStamina") = 4, Real(*bridge, u"m_DeltaTime") = 0.25f, Yes(*murphy, u"bJumpCapable") = true, Yes(*game, u"bGameIsReadyToGo") = true;
            Byte(*game, u"SHGameDifficulty") = 2, Byte(*game, u"SHAdventureDifficulty") = 1;
            Early(now);
            Expect(Real(*now, u"m_Time") == 10 && Real(*now, u"m_DeltaTime") == 0.25f && Real(*now, u"m_HealthPercentage") == 50 && Real(*now, u"m_HealthMax") == 200, "how healthy it is");
            Expect(Real(tired, u"m_Value") == 25 && Real(weak, u"m_Value") == 50, "how tired");
            Expect(Is(u"m_PlayerDriven") && !Is(u"m_CinematicMode") && Is(u"m_GameReady") && Byte(*now, u"m_GameDifficulty") == 2 && Byte(*now, u"m_AdventureDifficulty") == 1 && Is(u"m_CanJump") && Is(u"m_CanBeAnAttacker"), "a player, and how hard the game is");
            Expect(!Is(u"m_WeaponReady") && Is(u"m_InteractWeapon") && !Is(u"m_DropOfCurrentItemRequired") && !Known(u"DefaultMeleeWeaponIdentifier"), "with empty hands");

            // What it holds
            ScriptObject &pipe = Weapon(u"Hand", true, false, true, 0, 0), &gun = Weapon(u"Belt", false, true, false, 2), &shells = Make(u"SHGame.SHInventory_Ammo"), &wrong = Make(u"SHGame.SHInventory_Ammo"), &lighter = Item(Make(u"SHGame.SHInventory_Gadget"), u"Hand");
            for (const auto& [ammo, type] : { std::pair{ &shells, uint8_t(2) }, std::pair{ &wrong, uint8_t(1) } })
            {
                Item(*ammo, u"Pocket"), In(*ammo, u"m_AmmoDef") = &Make(u"SHGame.SHInventoryDef_Ammo");
                Byte(*In(*ammo, u"m_AmmoDef"), u"m_GunType") = type;
            }
            for (ScriptObject* one : { &pipe, &gun, &lighter })
                Agent(one, u"SHGameAI.AIAgentInventory");
            Carry({ &pipe, &gun, &wrong });
            SetPawnState(machine, *murphy, kArmed, true, &pipe), SetPawnState(machine, *murphy, kHoldsItem, true, &pipe);
            Early(now);
            Expect(Is(u"m_WeaponReady") && Is(u"m_InteractWeapon") && Is(u"m_ThrowWeaponReady") && !Is(u"m_FireWeaponReady") && !Is(u"m_DropOfCurrentItemRequired"), "a weapon that can be thrown");
            Expect(In(*now, u"m_CurrentItem") && In(*In(*now, u"m_CurrentItem"), u"m_WrappedObject") == &pipe && Known(u"AI_ItemCurrent") == In(*now, u"m_CurrentItem"), "it knows what it holds");
            Expect(Known(u"DefaultMeleeWeaponIdentifier") == now && !Known(u"DefaultFireWeaponIdentifier") && !Known(u"DefaultGadgetIdentifier"), "a gun without anything to shoot does not count");
            Carry({ &pipe, &gun, &shells, &lighter });
            Early(now);
            Expect(Known(u"DefaultFireWeaponIdentifier") == now && Known(u"DefaultGadgetIdentifier") == now && Is(u"m_DropOfCurrentItemRequired"), "with the right shells it does; and two things have the same place");
            SetPawnState(machine, *murphy, kArmed, true, &gun), SetPawnState(machine, *murphy, kHoldsItem, true, &Item(Weapon(u"", false, false, false), u"")), Whole(gun, u"m_Ammo") = 5;
            Agent(Thing(*murphy, kHoldsItem), u"SHGameAI.AIAgentInventory");
            Early(now);
            Expect(Is(u"m_DropOfCurrentItemRequired") && !Is(u"m_InteractWeapon") && Is(u"m_FireWeaponReady") && Whole(*now, u"m_FireWeaponAmmoActual") == 5, "or something has no place at all");
            SetPawnState(machine, *murphy, kHoldsGadget, true, nullptr);
            Early(now);
            Expect(!Is(u"m_DropOfCurrentItemRequired"), "but not while it holds a gadget");

            // Its states
            ScriptObject &enemy = Person(u"SHGame.SHPawn", {}), &door = Make(u"SHGame.Door"), &spot = Make(u"SHGame.Hidespot"), &floor = Make(u"Engine.StaticMeshActor");
            ScriptObject &his = Agent(&enemy), &of_door = Agent(&door, u"SHGameAI.AIAgentDoor"), &of_spot = Agent(&spot, u"SHGameAI.AIAgentActor"), &of_floor = Agent(&floor, u"SHGameAI.AIAgentActor");
            SetPawnState(machine, *murphy, kCloseCombat, true, &enemy), SetPawnState(machine, *murphy, kPeeks, true, &door), SetPawnState(machine, *murphy, kAtPoint, true, &spot), SetPawnState(machine, *murphy, kPushes, true, &spot);
            for (const PersonState one : { kStrafes, kFights, kBlocks, kScripted, kStunned, kLies, kInteracts })
                SetPawnState(machine, *murphy, one, true, nullptr);
            In(*murphy, u"Base") = &floor, Yes(*mesh, u"bIsLooking") = true, In(*mesh, u"LocomotionStyle") = Class(u"SHGame.LocomotionStyleNormal"), Yes(*player, u"bCinematicMode") = true;
            for (int i = 0; i < 2; i++) // the second time it knows them
                Early(now);
            Expect(In(*now, u"m_CloseCombatEnemy") == &his && In(*now, u"m_DoorPeeked") == &of_door && In(*now, u"m_ActionPoint") == &of_spot && In(*now, u"m_PushedObject") == &of_spot && In(*now, u"m_BasedOn") == &of_floor, "whom it wrestles, and what it uses or stands on");
            bool all = true;
            for (const char16_t* name : { u"m_InStrafeMode", u"m_InCombat", u"m_Blocking", u"m_ScriptDriven", u"m_Stunned", u"m_KnockedDown", u"m_Interacting", u"m_CinematicMode", u"m_LookAtEnabled" })
                all = all && Is(name);
            Expect(all && !Is(u"m_LocomotionStyleFrozen") && In(*now, u"m_LocomotionStyle") == In(*mesh, u"LocomotionStyle"), "its states");
            for (const PersonState one : { kStrafes, kFights, kBlocks, kCloseCombat, kPushes, kArmed, kScripted, kStunned, kPeeks, kAtPoint, kLies, kInteracts, kHoldsItem, kHoldsGadget })
                SetPawnState(machine, *murphy, one, false, nullptr);
            In(*murphy, u"Base") = nullptr, Yes(*player, u"bCinematicMode") = false;
            Carry({});
            Early(now);
            Expect(!In(*now, u"m_CloseCombatEnemy") && !In(*now, u"m_BasedOn") && !In(*now, u"m_DoorPeeked") && !Is(u"m_InCombat"), "all of that is over");
        }

        // Films with keys, and what the manager decides
        void Decisions()
        {
            ScriptObject &first = Make(u"SHGameAI.SHAIServiceRequestScriptedInput"), &second = Make(u"SHGameAI.SHAIServiceRequestScriptedInput");
            ScriptObject *&film = In(*now, u"m_ScriptedInput"), *&next = In(*now, u"m_ScriptedInputNew");
            next = &first;
            Early(now);
            const bool began = film == &first && !next;
            next = &second;
            Early(now);
            Expect(began && film == &second && Answer(first) == kFailed && Answer(second) == kWaits, "a new film with keys ends the one before");
            Answer(second) = kDone;
            Early(now);
            Expect(!film, "one that is over goes");
            film = &first, Answer(first) = kDone, Yes(*now, u"m_CanJump") = false, Yes(*now, u"m_CanBeAnAttacker") = true;
            Late(now);
            Expect(!film && !Yes(*murphy, u"bJumpCapable") && HasPawnState(machine, *murphy, kMayAttack), "and the body learns what the mind wants");
            film = &first, next = &second, Answer(second) = kWaits, In(*bridge, u"m_Controller") = nullptr;
            Early(now);
            Expect(!film && !next && Answer(first) == kWaits && Answer(second) == kFailed && !Is(u"m_PlayerDriven"), "nobody but a player has them");
            In(*bridge, u"m_Controller") = player, In(*info, u"Game") = nullptr;
            Early(now);
            Expect(Byte(*now, u"m_GameDifficulty") == 1 && Byte(*now, u"m_AdventureDifficulty") == 1 && !Is(u"m_GameReady"), "without a game it is of the middle kind");
            In(*info, u"Game") = game;

            ScriptObject &chooses = Make(u"SHGameAI.SHAIGlobalServiceAttackerSelection"), &divides = Make(u"SHGameAI.SHAIGlobalServiceSpaceDivision"), &somebody = Agent(&Person(u"SHGame.SHPawn"));
            AddTo(*for_all, u"AttackerSelection", chooses), AddTo(*for_all, u"SpaceDivision", divides);
            In(chooses, u"m_ActiveAttacker") = &somebody;
            Early(now);
            Expect(!Is(u"m_Attacker"), "somebody else may attack");
            In(chooses, u"m_ActiveAttacker") = me;
            ScriptObject &his = Make(u"SHGameAI.SHAIServiceRequestGroupBase"), &mine = Make(u"SHGameAI.SHAIServiceRequestGroupBase");
            In(his, u"m_Me") = &somebody, In(mine, u"m_Me") = me;
            for (ScriptObject* one : { &his, &mine })
            {
                const Members group = More(divides, u"m_PositionRequests");
                ScriptArray& all = group.Get<ScriptArray>(u"m_GroupPositionRequests");
                ResizeArray(*VariableOf(machine, group.Type(), u"m_GroupPositionRequests").element, all, 1);
                *reinterpret_cast<ScriptObject**>(all.data) = one;
                group.Get<Vector>(u"m_DesiredDirection") = { one == &mine ? 1.0f : 2.0f, 0, 0 };
            }
            Early(now);
            Expect(Is(u"m_Attacker") && Way(*now, u"m_DirectionFromEnemy").x == 1, "now it may, from where the manager wants it to");
            In(*now, u"m_Me") = nullptr;
            const bool with = (Early(now), Is(u"m_Attacker"));
            In(chooses, u"m_ActiveAttacker") = nullptr;
            Early(now);
            Expect(!with && Is(u"m_Attacker"), "one that is nobody may if nobody else does");
            More(divides, u"m_PositionRequests");
            Expect(Refused([&] { TickServiceOfMind(machine, state, *now, false); }, "nobody asked for"), "a group has somebody");
            ResizeArray(ElementOf(machine, divides, u"m_PositionRequests"), List(divides, u"m_PositionRequests"), 0);
            state.thoughts = nullptr;
            Early(now);
            Expect(!Is(u"m_Attacker"), "without a manager nobody may");
            state.thoughts = manager, In(*now, u"m_Me") = me;
        }

        // What others ask of the body
        void Changes()
        {
            ScriptObject &off = Make(u"SHGameAI.AIServiceRequestScriptControlSetAI"), &sees = Make(u"SHGameAI.AIServiceRequestScriptControlSetSightRange"), &hears = Make(u"SHGameAI.AIServiceRequestScriptControlSetHearRange");
            ScriptObject &wrestle = Make(u"SHGameAI.SHAIServiceRequestCloseCombatStart"), &odd = Make(u"SHGameAI.AIRequestPath"), &allow = Make(u"SHGameAI.SHAIServiceRequestAllowedInteractions"), &reach = Make(u"SHGame.SHInteractionManager");
            Real(sees, u"m_Range") = 30, Real(hears, u"m_Range") = 40;
            const auto bytes = [&](ScriptObject& o, const char16_t* list, uint8_t value) { ResizeArray(ElementOf(machine, o, list), List(o, list), 1), *reinterpret_cast<uint8_t*>(List(o, list).data) = value; };
            bytes(allow, u"m_AllowedInteractions", 7), bytes(allow, u"m_AllowedForcedInteractions", 8);
            Put(*now, u"m_NewRequests", { &off, &sees, &hears, &wrestle, &odd, &allow });
            Late(now);
            Expect(HasPawnState(machine, *murphy, kScripted) && Is(u"m_ScriptDriven") && Real(*murphy, u"SightRadius") == 30 && Real(*murphy, u"HearingThreshold") == 40, "scripts take over, and it sees and hears farther");
            Expect(Answer(off) == kDone && Answer(wrestle) == kDone && Answer(odd) == kFailed && Answer(allow) == kFailed && Count(*now, u"m_NewRequests") == 0, "what cannot be done fails");
            In(*murphy, u"m_InteractionManager") = &reach, Yes(off, u"m_Value") = true, Answer(allow) = kWaits;
            Put(*now, u"m_NewRequests", { &off, &allow });
            Late(now);
            Expect(!HasPawnState(machine, *murphy, kScripted) && Answer(allow) == kDone && *reinterpret_cast<uint8_t*>(List(reach, u"m_Allowed").data) == 7 && *reinterpret_cast<uint8_t*>(List(reach, u"m_AllowedForced").data) == 8, "what it may do from now on");
            In(*murphy, u"m_InteractionManager") = nullptr;
        }

        // What the player presses
        void Input()
        {
            Way(*murphy, u"InputMove") = { 1, 2, 0 }, Real(*keys, u"aLookUp") = 100, Real(*keys, u"aTurn") = -50, Yes(*player, u"PressedRun") = true, Real(*murphy, u"EyeHeight") = 60;
            Of<Rotator>(*murphy, u"ViewRotation") = { 0, 16384, 0 }, Way(*murphy, u"Location") = { 5, 0, 0 };
            Early(input);
            const Vector way = Way(*input, u"m_InputMoveGlobal"), sees = Way(*input, u"m_InputRotation");
            Expect(std::abs(way.x + 2) < 1e-4f && std::abs(way.y - 1) < 1e-4f && std::abs(sees.y - 1) < 1e-4f && Way(*input, u"m_CameraInputVector").x == 100 && Way(*input, u"m_CameraInputVector").y == -50, "sticks, as the player looks");
            Expect(Yes(*input, u"m_RunningDesired") && !Yes(*input, u"m_BlockingDesired") && Real(*input, u"m_CameraFOV") == 90 && Way(*input, u"m_CameraPosition").x == 10 && Way(*input, u"m_CameraPosition").z == 60 && !In(*input, u"m_CameraMode"), "without a camera, from its eyes");
            ScriptObject &camera = Make(u"SHGame.SHPlayerCamera"), &looks = Make(u"SHGame.CameraModeReverse");
            In(*player, u"PlayerCamera") = &camera, In(camera, u"ActiveCameraMode") = &looks, Yes(camera, u"bCameraStateFrozen") = true;
            const Members seen = Inside(machine, camera, u"CameraCache").Inside(u"POV");
            seen.Get<Vector>(u"Location") = { 7, 8, 9 }, seen.Get<float>(u"FOV") = 70;
            Early(input);
            const Vector again = Way(*input, u"m_InputMoveGlobal");
            Expect(In(*input, u"m_CameraMode") == Class(u"SHGame.CameraModeReverse") && Yes(*input, u"m_CameraFrozen") && !Yes(*input, u"m_CameraStatic") && Way(*input, u"m_CameraPosition").z == 9 && Real(*input, u"m_CameraFOV") == 70 && std::abs(again.x + 2) < 1e-4f, "with one, from there");
            More(camera, u"CameraActors").Get<ScriptObject*>(u"CameraActor") = info;
            In(camera, u"ActiveCameraMode") = nullptr;
            Early(input);
            Expect(Yes(*input, u"m_CameraStatic") && !In(*input, u"m_CameraMode"), "a camera of the level");
            In(*player, u"PlayerCamera") = nullptr;
        }
        std::vector<ScriptObject*> Waiting()
        {
            std::vector<ScriptObject*> all;
            for (int32_t i = 0; i < Count(*input, u"m_InputRequestsBuffered"); i++)
                all.push_back(At(*input, u"m_InputRequestsBuffered", i));
            return all;
        }
        void Presses()
        {
            ScriptObject &a = Make(u"SHGame.SHAIServiceRequestInput"), &b = Make(u"SHGame.SHAIServiceRequestInput"), &c = Make(u"SHGame.SHAIServiceRequestInput"), &goes_on = Command(), &over = Command();
            enum : uint8_t { kOnlyIt, kThoseBefore, kAllOthers };
            const auto after = [&](uint8_t how, uint8_t rule, ScriptObject& pressed) {
                Put(*input, u"m_InputRequestsBuffered", { &a, &b, &c }), Put(*input, u"m_InputRequests", {});
                ResizeArray(ElementOf(machine, *input, u"m_ActualPlayerCommands"), List(*input, u"m_ActualPlayerCommands"), 0);
                for (ScriptObject* command : { &goes_on, &over })
                {
                    const Members one = More(*input, u"m_ActualPlayerCommands");
                    Hold(machine, CommandPlace(one.Inside(u"m_Command")), command);
                    one.Get<ScriptObject*>(u"m_Input") = &pressed, one.Get<uint8_t>(u"m_OperationAfterFinish") = how, one.Get<uint8_t>(u"m_SolveRule") = rule;
                }
                Byte(over, u"m_Status") = 3;
                Early(input);
                return Waiting();
            };
            using All = std::vector<ScriptObject*>;
            Expect(after(kOnlyIt, 0, b) == All{ &a, &c } && Count(*input, u"m_ActualPlayerCommands") == 1, "a command that is over takes its press with it");
            Expect(after(kOnlyIt, 1, b) == All{ &a, &b, &c } && after(kThoseBefore, 0, b) == All{ &c } && after(kThoseBefore, 1, b) == All{ &b, &c }, "or those before");
            Expect(after(kAllOthers, 0, b).empty() && after(kAllOthers, 1, b) == All{ &b } && after(3, 0, b).size() == 3, "or all, or all others");
            Put(*input, u"m_InputRequests", { &a });
            Early(input);
            Expect(Waiting().size() == 4 && Waiting().back() == &a, "new presses wait");
            Late(input);
            const bool kept = Waiting().size() == 4 && Count(*input, u"m_InputRequests") == 0;
            ResizeArray(ElementOf(machine, *input, u"m_ActualPlayerCommands"), List(*input, u"m_ActualPlayerCommands"), 0);
            Answer(b) = kDone;
            Late(input);
            Expect(kept && Waiting().empty() && Answer(a) == kFailed && Answer(b) == kDone && Way(*input, u"m_LastMoveGlobal").y == Way(*input, u"m_InputMoveGlobal").y, "until nothing is done with them any more");
        }

        // Other keys for a while
        void Keys()
        {
            ScriptObject &wanted = Make(u"SHGameAI.SHAIServiceRequestSetInputRules"), &odd = Make(u"SHGameAI.AIRequestPath"), &layers = *In(*keys, u"Layers"), &rules = Make(u"OurGameInput.InputLayer_Rules"), &rule = Make(u"OurGameInput.InputRule");
            const auto ask = [&](uint8_t how) { Byte(wanted, u"m_Operation") = how, Answer(wanted) = kWaits, Put(*input, u"m_OtherRequests", { &odd, &wanted }), Late(input); };
            Put(wanted, u"m_Rules", { nullptr, &rule });
            More(wanted, u"m_CustomBinding").Get<ScriptName>(u"Name") = Name(u"KeyA");
            ask(1);
            Expect(Answer(wanted) == kFailed && Count(*input, u"m_OtherRequests") == 0, "without a layer for rules nothing happens");
            Put(layers, u"Layers", { &rules }), Of<ScriptName>(rules, u"Name") = Name(u"Rules"), In(rules, u"Outer") = &layers;
            ask(1);
            Expect(Count(rules, u"Rules") == 1 && In(rule, u"Owner") == &rules && Count(rules, u"CommandSets") == 1 && Count(rules, u"Disablers") == 0 && Count(rules, u"AcceptableEvents") == 1 && *reinterpret_cast<uint8_t*>(List(rules, u"AcceptableEvents").data) == 4, "rules and keys of a step");
            const Members set = InList(machine, rules, u"CommandSets", List(rules, u"CommandSets"), 0);
            Expect(set.Get<ScriptName>(u"Name") == Name(u"CommandSetForScriptedKismetInput") && set.Get<ScriptName>(u"Base") == Name(u"Default") && set.Get<ScriptArray>(u"Bindings").count == 1, "the keys have a set of their own");
            ask(1);
            Expect(Count(rules, u"CommandSets") == 1 && Count(rules, u"AcceptableEvents") == 1, "only one, if it is asked for again");
            Yes(rules, u"bEnabled") = true;
            ask(3);
            Expect(Count(rules, u"Rules") == 1, "the rules begin again");
            ask(0);
            Expect(Count(rules, u"Disablers") == 1 && Count(rules, u"CommandSets") == 0 && Count(rules, u"Rules") == 1, "the layer is switched off");
            ask(2);
            Expect(Count(rules, u"Rules") == 0 && Count(rules, u"Disablers") == 0, "and as usual again");
        }

        // Requests for other minds
        void Tell()
        {
            ScriptObject &friendly = Person(u"SHGame.SHPawn"), &his = Agent(&friendly), &his_controller = Make(u"SHGame.SHPlayerController"), &odd = Agent(&Make(u"Engine.StaticMeshActor"), u"SHGameAI.AIAgentActor");
            ScriptObject &a = Make(u"SHGameAI.SHAIServiceRequestExternal"), &b = Make(u"SHGameAI.SHAIServiceRequestExternal"), &c = Make(u"SHGameAI.SHAIServiceRequestExternal"), &news = Make(u"SHGameAI.SHAIServiceRequestMemoryInsert"), &shared = Make(u"SHGameAI.SHAIGlobalServiceMemory");
            In(friendly, u"Controller") = &his_controller, In(his_controller, u"m_BrainWrapper") = mind, AddTo(*for_all, u"Memory", shared);
            Of<ScriptName>(news, u"m_ServiceID") = Name(u"Memory");
            In(a, u"m_Target") = &his, In(b, u"m_Target") = &odd;
            for (ScriptObject* one : { &a, &b, &c })
                In(*one, u"m_RequestToPass") = &news;
            Put(*others, u"m_NewRequests", { &a, &b, &c });
            Early(others), Late(others);
            Expect(Answer(a) == kDone && Answer(b) == kFailed && Answer(c) == kDone && Count(*others, u"m_NewRequests") == 0, "requests are passed on");
            Expect(At(*memory, u"m_NewRequests") == &news && At(shared, u"m_NewRequests") == &news, "to somebody, or to the manager");
            state.thoughts = nullptr;
            Put(*others, u"m_NewRequests", { &c });
            Late(others);
            Expect(Answer(c) == kFailed, "which has to be there");
            state.thoughts = manager, Put(*memory, u"m_NewRequests", {});
        }

        // Ways
        void Ways()
        {
            ScriptObject &a = Make(u"SHGameAI.AIRequestPath"), &b = Make(u"SHGameAI.AIRequestPath"), &c = Make(u"SHGameAI.AIRequestPath"), &odd = Make(u"SHGameAI.SHAIServiceRequestExternal"), &shared = Make(u"SHGameAI.SHAIGlobalServiceNavigation");
            for (ScriptObject* one : { &a, &b, &c })
                Yes(*one, u"m_Suspended") = true;
            Byte(c, u"m_PathRequestType") = 1;
            Put(*ways, u"m_NewRequests", { &a, &odd });
            Late(ways);
            Expect(!Yes(a, u"m_Suspended") && Count(*ways, u"m_Requests") == 2 && Count(*ways, u"m_NewRequests") == 0 && Answer(odd) == kWaits, "without a manager's help a search begins at once");
            Early(ways);
            Expect(Answer(a) == kFailed && Answer(odd) == kFailed, "but it has to say what for"), Answer(a) = Answer(odd) = kWaits, Put(*ways, u"m_Requests", { &a, &odd });
            AddTo(*for_all, u"Navigation", shared), Yes(a, u"m_Suspended") = true;
            Put(*ways, u"m_NewRequests", { &c, &odd, &b });
            Late(ways);
            Expect(Count(shared, u"m_Requests") == 2 && Answer(odd) == kFailed && Yes(b, u"m_Suspended") && Answer(a) == kFailed && Answer(b) == kWaits && Answer(c) == kWaits, "the manager lets them search; only the newest of the usual kind counts");
            Early(ways);
            Expect(Count(*ways, u"m_Requests") == 2 && At(*ways, u"m_Requests") == &c && At(*ways, u"m_Requests", 1) == &b, "those that failed go");
            Put(*ways, u"m_Requests", { &Make(u"SHGameAI.SHAIServiceRequestExternal") });
            Early(ways);
            Expect(Count(*ways, u"m_Requests") == 0, "as others do");
            Expect(TickServiceOfMind(machine, state, Make(u"SHGameAI.SHAIServiceDebug"), true) && !TickServiceOfMind(machine, state, *info, false), "something else is no service of a mind");
        }

        void Idle()
        {
            TickMind(machine, state, *mind);
            Expect(Real(*now, u"m_Time") == 10 && Yes(*now, u"m_PlayerDriven"), "a turn of a mind that has nothing to do");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Orders, &Test::Around, &Test::Others, &Test::Body, &Test::Decisions, &Test::Changes, &Test::Input, &Test::Presses, &Test::Keys, &Test::Tell, &Test::Ways, &Test::Idle })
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
