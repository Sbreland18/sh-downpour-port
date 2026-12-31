// What the steps of level scripts tell people to do (ordered_commands.h). With made-up people and no game data.
// The comparison with the original is native/parity/script_test.cpp.

#include "mind_world.h"
#include "ordered_commands.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace
{
    using namespace MindTest;

    struct Test : BehavingWorld
    {
        ScriptObject *foe = nullptr, *his = nullptr, *box = nullptr, *box_known = nullptr, *request = nullptr;

        Test()
        {
            foe = &Person(u"SHGame.SHPawn", { 300, 0, 0 }), his = &Agent(foe);
            box = &Make(u"SHGame.ActionPoint2"), box_known = &Agent(box, u"SHGameAI.AIAgentActor");
        }
        ScriptObject& Step(const char16_t* kind) { return Make(std::u16string(u"SHGameAI.ScriptControlCommand_") + kind); }
        ScriptObject* Told(ScriptObject& step) // the command itself
        {
            request = OrderedCommand(machine, state, step, murphy);
            return request ? Inside(machine, *request, u"m_ScriptCommand").Get<ScriptObject*>(u"m_AICommand") : nullptr;
        }
        bool Is(ScriptObject* one, const char16_t* kind) { return IsA(one, (std::u16string(u"SHGameAI.SHAICommand") + kind).c_str()); }
        ScriptObject* Part(ScriptObject* command, int32_t i) // of several
        {
            return command && i < Count(*command, u"m_InputCommands") ? InList(machine, *command, u"m_InputCommands", List(*command, u"m_InputCommands"), i).Inside(u"m_Command").Get<ScriptObject*>(u"m_AICommand") : nullptr;
        }
        ScriptObject* Action(ScriptObject* command, const char16_t* kind) // what the body is to do
        {
            ScriptObject* const one = Is(command, u"PawnAction") ? In(*command, u"m_PawnAction") : nullptr;
            return IsA(one, (std::u16string(u"SHGame.PawnAction") + kind).c_str()) ? one : nullptr;
        }
        bool Named(ScriptObject& o, const char16_t* where, const char16_t* what) { return Of<ScriptName>(o, where) == Name(what); }

        void Plain()
        {
            const auto gives = [&](const char16_t* kind, const char16_t* command) { return Is(Told(Step(kind)), command); };
            Expect(gives(u"MoveStop", u"MoveStop") && gives(u"BlockStop", u"BlockStop") && gives(u"CombatStart", u"CombatStart") && gives(u"CombatStop", u"CombatStop") && gives(u"Drop", u"Drop"), "orders of one word");
            Expect(!OrderedCommand(machine, state, Step(u"Drop"), nullptr) && !Told(Make(u"SHGameAI.ScriptControlCommand")), "nobody, and nothing");
            for (const char16_t* kind : { u"LookAt", u"AimAt", u"TurnAt", u"Attack", u"AttackScream", u"Block", u"Interact", u"PickUp", u"Move" })
                if (Told(Step(kind)))
                    Expect(false, "nothing that it could be done to");
            ScriptObject &waits = Step(u"Wait"), &speaks = Step(u"Speech");
            Real(waits, u"m_Time") = 4, Yes(waits, u"m_ForcedExecution") = true;
            ScriptObject* command = Told(waits);
            Expect(Is(command, u"Wait") && Real(*command, u"m_WaitTime") == 4 && Byte(*request, u"m_CommandPriority") == 1, "to wait, whatever they do now");
            Of<ScriptName>(speaks, u"m_ID") = Name(u"Hello"), Yes(speaks, u"m_Generic") = true, command = Told(speaks);
            Expect(Is(command, u"Speech") && Named(*command, u"m_ID", u"Hello") && Yes(*command, u"m_Generic") && Whole(*command, u"m_Priority") == 2 && Byte(*request, u"m_CommandPriority") == 0, "to say something");
            ScriptObject& general = Step(u"General");
            const bool plain = IsA(Told(general), u"OurGameAI.AICommand");
            In(general, u"m_CommandToExecute") = &Make(u"SHGameAI.SHAICommandWait"), Real(*In(general, u"m_CommandToExecute"), u"m_WaitTime") = 7, command = Told(general);
            Expect(plain && Is(command, u"Wait") && command != In(general, u"m_CommandToExecute"), "a copy of any other");
        }

        void Towards()
        {
            const auto at = [&](const char16_t* kind, const char16_t* where, ScriptObject* what) {
                ScriptObject& step = Step(kind);
                In(step, where) = what;
                return Told(step);
            };
            ScriptObject& mind_of_foe = Make(u"SHGame.SHAIController");
            In(mind_of_foe, u"Pawn") = foe;
            const auto to = [&](ScriptObject* command, const char16_t* kind) { return Is(command, kind) && In(*command, u"m_Target") == his; };
            Expect(to(at(u"LookAt", u"m_LookAtTarget", foe), u"LookAt") && to(at(u"LookAt", u"m_LookAtTarget", &mind_of_foe), u"LookAt") && to(at(u"AimAt", u"m_AimAtTarget", foe), u"AimAt") && to(at(u"TurnAt", u"m_TurnAtTarget", foe), u"TurnAnimated"),
                   "to look, aim or turn to somebody");
            ScriptObject* command = at(u"Attack", u"m_AttackTarget", foe);
            const bool attack = to(command, u"Attack") && Named(*command, u"m_Weapon", u"ActualWeapon");
            command = at(u"AttackScream", u"m_AttackTarget", foe);
            Expect(attack && to(command, u"ScreamerAttackScream") && Real(*command, u"m_MinimalDelayAfterAttack") == 10 && Byte(*command, u"m_Type") == 4 && to(at(u"Block", u"m_BlockTarget", foe), u"Block"), "to attack or block");
            ScriptObject& uses = Step(u"Interact");
            In(uses, u"m_InteractionTarget") = box, Byte(uses, u"m_InteractionId") = 1, command = Told(uses);
            Expect(Is(command, u"Interact") && In(*command, u"m_Interaction") && In(*In(*command, u"m_Interaction"), u"m_WrappedObject") == box, "to use something");
            command = at(u"PickUp", u"m_Item", box);
            ScriptObject* const take = Part(command, 1);
            Expect(Is(take, u"PickUp") && Yes(*take, u"m_KeepInHandRequired"), "to go and pick something up");
        }

        void Going()
        {
            ScriptObject& step = Step(u"Move");
            In(step, u"m_Destination") = foe, Byte(step, u"m_Speed") = 2;
            ScriptObject* command = Told(step);
            Expect(command && Is(Part(command, 0), u"WaitForInactivity") && Count(*command, u"m_InputCommands") == 2, "to go somewhere, once nothing else goes on");
            Put(step, u"m_DefinedPath", { box, nullptr }), Way(*box, u"Location") = { 5, 6, 7 }, command = Told(step);
            ScriptObject* path = Part(command, 1) ? In(*Part(command, 1), u"m_Path") : nullptr;
            Expect(path && Count(*path, u"m_Points") == 2 && At(*path, u"m_Points") == box_known && At(*path, u"m_Points", 1) == his && Way(*path, u"m_Destination") == Vector{ 300, 0, 0 }, "along points to somebody");
            In(step, u"m_Destination") = nullptr, command = Told(step), path = Part(command, 1) ? In(*Part(command, 1), u"m_Path") : nullptr;
            Expect(path && Count(*path, u"m_Points") == 1 && Way(*path, u"m_Destination") == Vector{ 5, 6, 7 }, "or only along them");
        }

        void Hands()
        {
            ScriptObject* command = Told(Step(u"Unequip"));
            const bool only = Action(command, u"Unequip");
            ScriptObject &item = Make(u"SHGame.SHInventory"), &kind = Make(u"SHGame.SHInventoryDef");
            More(*bag, u"m_Slots").Get<ScriptObject*>(u"m_Item") = &item, More(*bag, u"m_Slots").Get<ScriptObject*>(u"m_Item") = info, In(*bag, u"m_Hidden") = &item, In(item, u"m_Definition") = &kind;
            Inside(machine, kind, u"m_Data").Get<std::u16string>(u"m_ID") = u"Axe";
            ScriptObject* const swaps = Action(Told(Step(u"Unequip")), u"SwapItem");
            Expect(only && swaps && Of<std::u16string>(*swaps, u"m_ItemID") == u"Axe", "to put away what they hold");
            ScriptObject& moves = Step(u"Gesture");
            Of<ScriptName>(moves, u"m_AnimID") = Name(u"Waves"), Yes(moves, u"m_DoNotFinishRequired") = true, command = Told(moves);
            Expect(Is(command, u"Gesture") && Named(*command, u"m_AnimName", u"Waves") && Yes(*command, u"m_DoNotFinishRequired") && !Yes(*command, u"m_FullBodyAnimation") && Byte(*request, u"m_CommandPriority") == 3, "a gesture of a part of the body");
            Yes(moves, u"m_FullBodyAnimation") = Yes(moves, u"m_SwitchOffLookAtRequired") = true, command = Told(moves);
            Expect(command && Count(*command, u"m_InputCommands") == 3 && Byte(*request, u"m_CommandPriority") == 0, "or of all of it, without looking at anything");
        }

        void Kinds()
        {
            const auto told = [&](const char16_t* kind, uint8_t what, ScriptObject* whom) {
                ScriptObject& step = Step(kind);
                Byte(step, u"m_CommandType") = what;
                if (std::u16string(kind) != u"Human")
                    In(step, u"m_ActionTarget") = whom;
                else
                    In(step, u"m_OtherActor") = whom, Put(step, u"m_AnimSets", { info, engine });
                return Told(step);
            };
            const auto remembers = [&](uint8_t what, const char16_t* name, ScriptObject* whom) {
                ScriptObject* const command = told(u"Human", what, nullptr);
                ScriptObject* const inserts = Is(command, u"Request") ? In(*command, u"m_ServiceRequest") : nullptr;
                return inserts && Named(*inserts, u"m_IndexToInsert", name) && In(*inserts, u"m_ObjectToInsert") == whom;
            };
            Expect(remembers(0, u"ChaseMode", me) && remembers(1, u"ChaseMode", nullptr) && remembers(2, u"SlideStart", me) && remembers(3, u"SlideStart", nullptr), "the player flees and slides");
            ScriptObject* const rides = Action(told(u"Human", 4, box), u"RideEnter");
            Expect(rides && In(*rides, u"m_RideActor") == box && Count(*rides, u"m_AnimSets") == 2 && !told(u"Human", 4, nullptr) && told(u"Human", 5, nullptr) && !told(u"Human", 6, box), "or rides on something");
            const auto with = [&](const char16_t* kind, uint8_t what, const char16_t* weapon) {
                ScriptObject* const command = told(kind, what, foe);
                return Is(command, u"Attack") && Named(*command, u"m_Weapon", weapon) && In(*command, u"m_Target") == his;
            };
            const auto named = [&](const char16_t* kind, uint8_t what, const char16_t* attack) {
                ScriptObject* const action = Action(told(kind, what, foe), u"AttackName");
                return action && Named(*action, u"m_AttackName", attack) && In(*action, u"m_Target") == foe && Way(*action, u"m_TargetPosition") == Vector{ 300, 0, 0 };
            };
            Expect(with(u"Bogeyman", 0, u"BogeymanAttackNormal") && with(u"Bogeyman", 3, u"BogeymanAttackHeal") && !told(u"Bogeyman", 4, foe), "the Bogeyman");
            Expect(with(u"Miner", 0, u"MinerCloseAttackFast") && with(u"Miner", 2, u"MinerAttackFromTheRoof") && named(u"Miner", 3, u"AttackRange") && told(u"Miner", 4, foe) && told(u"Miner", 8, foe) && !told(u"Miner", 9, foe), "a miner");
            Expect(named(u"Prisoner", 0, u"ComboStage1") && named(u"Prisoner", 4, u"ChargeAttack") && Action(told(u"Prisoner", 5, foe), u"PlayGesture") && told(u"Prisoner", 8, foe) && !told(u"Prisoner", 9, foe), "a prisoner");
            Expect(Action(told(u"Screamer", 0, foe), u"NormalStart") && Action(told(u"Screamer", 1, foe), u"CombatStart") && named(u"Screamer", 2, u"CloseAttack") && with(u"Screamer", 3, u"ScreamerScream") && named(u"Screamer", 4, u"MediumrangeAttack") &&
                       with(u"Screamer", 5, u"ScreamerMediumAttackWithBite") && Is(told(u"Screamer", 6, foe), u"Request") && !told(u"Screamer", 6, nullptr) && !told(u"Screamer", 7, foe),
                   "one who screams");
            // With nobody to do it to it is done to a place ahead
            ScriptObject* const air = told(u"Bogeyman", 0, nullptr);
            ScriptObject* const there = air ? In(*air, u"m_Target") : nullptr;
            Expect(IsA(there, u"SHGameAI.AIAgentPseudoActor") && std::fabs(Way(*there, u"m_PseudoPosition").x - 1000) < 1, "into the air");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Plain, &Test::Towards, &Test::Going, &Test::Hands, &Test::Kinds })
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
