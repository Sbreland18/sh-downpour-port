// What happens when somebody begins and ends to use a thing (things_used.h). With made-up things and no game data.
// The comparison with the original is native/parity/script_test.cpp.

#include "mind_world.h"
#include "player_turn.h"
#include "sequences.h"
#include "things_used.h"

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace MindTest;

    struct Test : BehavingWorld
    {
        enum : uint8_t { kUsePlace = 1, kEnterWay = 5, kLeaveWay = 6, kExamine = 14, kUseItem = 17, kBeginOwn = 21, kEndOwn = 22 };
        ScriptObject *graph = nullptr, *action = nullptr, *use = nullptr;

        Test()
        {
            RegisterUses(machine, state);
            graph = &Make(u"Engine.Sequence"), state.levels[0].graphs = { graph }, Yes(*info, u"bBegunPlay") = Yes(*graph, u"bEnabled") = true;
            action = &Make(u"SHGame.PawnActionInteraction"), use = &Make(u"SHGame.SHInteraction");
        }
        ScriptObject& Event(ScriptObject& of, const char16_t* kind, uint8_t about = 0, int32_t part = 0)
        {
            ScriptObject& e = Make(kind);
            Yes(e, u"bEnabled") = true, In(e, u"ParentSequence") = graph;
            for (int32_t i = 0; i < 4; i++)
                More(e, u"OutputLinks");
            if (Steps::Is(machine, e, u"SHGame.SeqEvent_ActionPoint"))
                Byte(e, u"m_Event") = about;
            if (Steps::Is(machine, e, u"SHGame.SeqEvent_ActionPoint2"))
                Inside(machine, e, u"m_Settings").Get<uint8_t>(u"m_Event") = about, Inside(machine, e, u"m_Settings").Get<int32_t>(u"m_CompIndex") = part;
            std::vector<ScriptObject*> all;
            for (int32_t i = 0; i < Count(of, u"GeneratedEvents"); i++)
                all.push_back(At(of, u"GeneratedEvents", i));
            all.push_back(&e), Put(of, u"GeneratedEvents", all);
            return e;
        }
        int32_t Happened(ScriptObject& event) // by which way out it went last, or -1. Then it is as if nothing had been
        {
            int32_t way = -1;
            for (int32_t i = 0; i < 4; i++)
                if (std::exchange(Steps::Output(machine, event, i).Get<bool>(u"bHasImpulse"), false))
                    way = way < 0 ? i : 100;
            Yes(event, u"bActive") = false, Whole(event, u"TriggerCount") = 0, List(*graph, u"ActiveSequenceOps").count = 0;
            return way;
        }
        void Begin(ScriptObject& what, uint8_t way)
        {
            In(*action, u"m_Desc") = use, In(*use, u"m_Target") = &what, In(*use, u"m_Instigator") = murphy, Byte(*use, u"m_ID") = way, Whole(*action, u"m_Status") = 2;
            BeginUse(machine, state, *action);
        }
        void End(bool well = true) { Whole(*action, u"m_Status") = well ? 3 : 4, EndUse(machine, state, *action); }

        void Things()
        {
            ScriptObject &trigger = Make(u"SHGame.SHTrigger"), &used = Event(trigger, u"SHGame.SeqEvent_OnUse");
            Begin(trigger, kUsePlace);
            const bool once = Happened(used) == 0;
            End();
            Expect(once && Happened(used) == -1 && !In(*action, u"m_Desc"), "a trigger");
            ScriptObject& factory = Make(u"SHGame.SHPickupFactory");
            Begin(factory, kUsePlace);
            const bool taken = Byte(factory, u"m_State") == 4 && In(factory, u"m_CurrInteraction") == use;
            End();
            const bool ready = Byte(factory, u"m_State") == 2 && !In(factory, u"m_CurrInteraction");
            Begin(factory, kUsePlace), Byte(factory, u"m_State") = 1, End();
            Expect(taken && ready && Byte(factory, u"m_State") == 1, "something to pick up");
            ScriptObject &stack = Make(u"SHGame.SHPickupStack"), &plain = Make(u"SHGame.EntityBaseInteractions");
            for (ScriptObject* const one : { &stack, &plain })
            {
                Begin(*one, kUsePlace);
                const bool holds = In(*one, u"m_CurrInteraction") == use;
                End();
                Expect(holds && !In(*one, u"m_CurrInteraction"), "a stack, or anything");
            }
            ScriptObject &pickup = Make(u"SHGame.SHPickup"), &body = Make(u"Engine.StaticMeshComponent");
            In(pickup, u"CollisionComponent") = &body, Inside(machine, body, u"RBCollideWithChannels").Get<bool>(u"Pawn") = true;
            Begin(pickup, kUsePlace);
            const bool passes = Byte(pickup, u"m_State") == 4 && In(pickup, u"m_Interaction") == use && !Inside(machine, body, u"RBCollideWithChannels").Get<bool>(u"Pawn");
            End();
            Expect(passes && Byte(pickup, u"m_State") == 3 && !In(pickup, u"m_Interaction"), "a thing that lies there does not block whoever takes it");
            // What is near a player does not matter meanwhile
            ScriptObject& reach = Make(u"SHGame.SHInteractionManager");
            In(*murphy, u"m_InteractionManager") = &reach, In(reach, u"m_Pawn") = murphy;
            Begin(plain, kUsePlace);
            const bool waits = Byte(reach, u"m_State") == 1;
            End();
            Expect(waits && Byte(reach, u"m_State") == 0, "nothing else can be reached meanwhile");
        }

        void Places()
        {
            ScriptObject& place = Make(u"SHGame.ActionPoint2");
            const auto part = [&](const char16_t* kind) -> ScriptObject& {
                ScriptObject& one = Make(std::u16string(u"SHGame.ActionPoint2Component_") + kind);
                std::vector<ScriptObject*> all;
                for (int32_t i = 0; i < Count(place, u"m_CompList"); i++)
                    all.push_back(At(place, u"m_CompList", i));
                In(one, u"m_Owner") = &place, Whole(one, u"m_Index") = int32_t(all.size()), all.push_back(&one), Put(place, u"m_CompList", all);
                return one;
            };
            ScriptObject &uses = part(u"Use"), &looks = part(u"Examine"), &way = part(u"Trajectory"), &own = part(u"CustomAction"), &item = part(u"UseItem");
            static_cast<void>(uses);
            const auto turn = [&](int32_t which) { Whole(place, u"m_ActiveCompIndex") = which; };
            Whole(place, u"m_ActiveCompIndex") = 9;
            Expect(Refused([&] { Begin(place, kUsePlace); }, "that has none"), "a place without that");
            ScriptObject &use4 = Event(place, u"SHGame.SeqEvent_ActionPoint2", 4, 0), &other = Event(place, u"SHGame.SeqEvent_ActionPoint2", 4, 1);
            turn(0), Begin(place, kUsePlace);
            const bool begins = Happened(use4) == 0;
            End();
            const bool ends = Happened(use4) == 2 && !In(place, u"m_CurrInteraction");
            Begin(place, kUsePlace), Happened(use4), End(false);
            const bool fails = Happened(use4) == 3;
            Begin(place, kExamine);
            Expect(begins && ends && fails && Happened(use4) == -1 && Happened(other) == -1, "to use a place");

            turn(1);
            ScriptObject &first = Event(place, u"SHGame.SeqEvent_ActionPoint2", 2, 1), &later = Event(place, u"SHGame.SeqEvent_ActionPoint2", 3, 1);
            Begin(place, kExamine);
            const bool new_one = Happened(first) == 0 && Happened(later) == -1;
            End(false);
            const bool done = Happened(first) == 2;
            Begin(place, kExamine);
            const bool again = Happened(first) == -1 && Happened(later) == 0;
            End();
            Begin(place, kUsePlace);
            Expect(new_one && done && again && Happened(later) == 2 && Whole(looks, u"m_ExecutionsNum") == 2, "to examine it the first time and later");

            turn(2);
            ScriptObject &on = Event(place, u"SHGame.SeqEvent_ActionPoint2", 13, 2), &back = Event(place, u"SHGame.SeqEvent_ActionPoint2", 14, 2), &end = Event(place, u"SHGame.SeqEvent_ActionPoint2", 15, 2), &leaves = Make(u"SHGame.SHInteractionData_TrajectoryLeave");
            Begin(place, kEnterWay);
            const bool enters = Happened(on) == 0;
            In(*use, u"m_Data") = &leaves, Begin(place, kLeaveWay);
            const bool at_start = Happened(back) == 0 && Happened(end) == -1;
            Yes(leaves, u"m_AtTheEnd") = true, Begin(place, kLeaveWay);
            Expect(enters && at_start && Happened(end) == 0 && Happened(back) == -1 && Whole(way, u"m_Index") == 2, "a way that leads somewhere");

            turn(3);
            ScriptObject &sits = Event(place, u"SHGame.SeqEvent_ActionPoint2", 6, 3), &rises = Event(place, u"SHGame.SeqEvent_ActionPoint2", 7, 3);
            Begin(place, kBeginOwn);
            const bool there = In(own, u"m_CurrentUser") == murphy && Happened(sits) == 0;
            End(), Happened(sits), Begin(place, kEndOwn);
            const bool still = In(own, u"m_CurrentUser") == murphy && Happened(rises) == 0;
            End();
            Expect(there && still && !In(own, u"m_CurrentUser") && Happened(rises) == 2, "something of its own");

            turn(4);
            ScriptObject &opens = Event(place, u"SHGame.SeqEvent_ActionPoint2", 5, 4), &with = Event(place, u"SHGame.SeqEvent_ActionPoint2", 4, 4), &bag_of = Make(u"SHGame.SHInteractionData_OpenInventory");
            Yes(*murphy, u"CanBeInjured") = true, Begin(place, kUseItem);
            const bool safe = !Yes(*murphy, u"CanBeInjured") && Happened(opens) == 0;
            End(false);
            const bool nothing = Yes(*murphy, u"CanBeInjured") && Happened(opens) == 3 && !Yes(item, u"m_Used");
            Begin(place, kUseItem), Happened(opens), Whole(bag_of, u"m_UsedSetIndex") = 7, In(*use, u"m_Data") = &bag_of, Put(place, u"m_AnimSets", { info, nullptr, engine });
            Put(*murphy, u"m_NewActions", {}), End();
            ScriptObject* const next = At(*murphy, u"m_NewActions");
            Expect(safe && nothing && Yes(item, u"m_Used") && Whole(opens, u"m_DataInt") == 7 && Happened(opens) == 2, "an item from the bag");
            Expect(next && Yes(*next, u"DueToItemsUsage") && Count(*next, u"m_AnimSets") == 2, "with which something is done next");
            Yes(*murphy, u"CanBeInjured") = false, Begin(place, kUsePlace);
            const bool used = Happened(with) == 0;
            End();
            Expect(used && Happened(with) == 2 && Yes(*murphy, u"CanBeInjured"), "and afterwards they can be hurt again");
        }

        void OldPlaces()
        {
            ScriptObject &place = Make(u"SHGame.ActionPoint"), &looks = Make(u"SHGame.OfferExamine"), &simple = Make(u"SHGame.OfferSimpleActionPointUse"), &bag_of = Make(u"SHGame.OfferInventoryOpen"), &way = Make(u"SHGame.OfferTrajectory");
            Put(place, u"m_OfferInteractions", { &looks });
            const auto about = [&](uint8_t what) -> ScriptObject& { return Event(place, u"SHGame.SeqEvent_ActionPoint", what); };
            ScriptObject &first = about(1), &later = about(2), &opens = about(3), &uses = about(4), &enters = about(14), &leaves = about(15);
            Begin(place, kExamine);
            const bool begins = Happened(first) == 0;
            End();
            const bool ends = Happened(first) == 2;
            Begin(place, kExamine), Happened(later), End(false);
            Expect(begins && ends && Happened(later) == 1 && Happened(first) == -1, "an old place is examined");
            Begin(place, kUsePlace);
            Expect(Happened(uses) == -1 && Whole(looks, u"m_ExecutionsNum") == 2, "but offers nothing else");
            Put(place, u"m_OfferInteractions", { &simple }), Begin(place, kUsePlace);
            const bool used = Happened(uses) == 0;
            Begin(place, kExamine);
            Expect(used && Happened(uses) == -1, "used");
            Put(place, u"m_OfferInteractions", { &way }), Begin(place, kEnterWay);
            const bool on = Happened(enters) == 0;
            Begin(place, kLeaveWay);
            Expect(on && Happened(leaves) == 0, "a way");
            Put(place, u"m_OfferInteractions", { &bag_of }), Begin(place, kUseItem);
            const bool asks = Happened(opens) == 0 && !Yes(bag_of, u"m_Used");
            End(false);
            const bool none = Happened(opens) == 1;
            Begin(place, kUsePlace);
            Expect(asks && none && Yes(bag_of, u"m_Used") && Happened(uses) == 0, "with something from the bag");
            Begin(place, kUseItem);
            Expect(Refused([&] { End(); }, "out of the bag"), "what is not written");
        }

        void People()
        {
            Yes(*murphy, u"bCollideActors") = true;
            const auto set = [&](uint8_t which) { machine.Tell(*murphy, u"PawnStateSet", which, static_cast<ScriptObject*>(foe)); };
            set(1);
            const bool on = HasPawnState(machine, *murphy, 1);
            machine.Tell(*murphy, u"PawnStateClear", uint8_t(1));
            Expect(on && !HasPawnState(machine, *murphy, 1), "states of a person");
            Begin(*murphy, kUsePlace), End();
            Expect(!In(*action, u"m_Desc"), "people do nothing when they are used");
            ScriptObject& door = Make(u"SHGame.Door");
            Begin(door, 99);
            const bool other = !Yes(door, u"UsedByPlayer") && In(door, u"m_CurrInteraction") == use;
            ScriptObject &checks = Event(door, u"SHGame.SeqEvent_Door_Check"), &opens = Event(door, u"SHGame.SeqEvent_Door_Open"), &peeks = Event(door, u"SHGame.SeqEvent_Door_Peek"), &closes = Event(door, u"SHGame.SeqEvent_Door_Close"), &locks = Event(door, u"SHGame.SeqEvent_Door_Lock"), &unlocks = Event(door, u"SHGame.SeqEvent_Door_Unlock");
            const auto done = [&](uint8_t way, ScriptObject* with, ScriptObject* event) {
                In(door, u"m_CurrInteraction") = use, Byte(*use, u"m_ID") = way, In(*use, u"m_Data") = with, UseEnds(machine, state, door, true);
                for (ScriptObject* const one : { &checks, &opens, &peeks, &closes, &locks, &unlocks })
                    if (Happened(*one) != (one == event ? 1 : -1))
                        return false;
                return !In(door, u"m_CurrInteraction");
            };
            Expect(other && done(8, nullptr, &checks) && done(10, nullptr, &opens) && done(10, info, nullptr) && done(11, nullptr, &peeks) && done(11, info, &closes) && done(12, nullptr, &locks) && done(13, nullptr, &unlocks) && done(99, nullptr, nullptr), "somebody is done with a door");
        }
        void Heavy()
        {
            constexpr uint8_t kStarts = 19, kStops = 20;
            ScriptObject &cart = Make(u"SHGame.PushableObject"), &mesh = Make(u"SHGame.PushableObjectSkelComp"), &light = Make(u"Engine.DynamicLightEnvironmentComponent"), &pushed = Event(cart, u"SHGame.SeqEvent_PushableObject");
            ScriptObject &his_mesh = Make(u"Engine.SkeletalMeshComponent"), &his_light = Make(u"Engine.DynamicLightEnvironmentComponent");
            In(cart, u"m_AudioComponent") = &Make(u"SHGame.SHAudioComponent"), In(cart, u"m_SkelMesh") = &mesh, In(cart, u"m_DynLightEnv") = &light, In(*murphy, u"Mesh") = &his_mesh, In(*murphy, u"LightEnvironment") = &his_light;
            Begin(cart, kStarts);
            Expect(In(cart, u"m_Manipulator") == murphy && In(mesh, u"ShadowParent") == &his_mesh && In(mesh, u"LightEnvironment") == &his_light && Happened(pushed) == 0, "somebody takes hold of something heavy");
            End();
            Expect(In(cart, u"m_Manipulator") == murphy && !In(cart, u"m_CurrInteraction"), "and holds it");
            Begin(cart, kStops);
            const bool lets = Happened(pushed) == 1;
            state.surroundings[&light].first = false, End();
            Expect(lets && !In(cart, u"m_Manipulator") && !In(mesh, u"ShadowParent") && In(mesh, u"LightEnvironment") == &light && state.surroundings[&light].first && Yes(cart, u"m_OfferHack"), "until they let go");
            In(*use, u"m_Instigator") = nullptr;
            Expect(Refused([&] { In(*use, u"m_Target") = &cart, Byte(*use, u"m_ID") = kStarts, UseBegins(machine, state, cart, *use); }, "pushed by nobody"), "nobody cannot push");
        }
        ScriptObject* foe = nullptr;
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Things, &Test::Places, &Test::OldPlaces, &Test::People, &Test::Heavy })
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
