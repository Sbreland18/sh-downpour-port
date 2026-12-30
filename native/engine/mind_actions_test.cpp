// How a mind's commands become actions (mind_actions.h), with a made-up mind and no game data. The comparison with the original is
// native/parity/mind_parity.inl.

#include "mind_actions.h"
#include "mind_world.h"
#include "minds.h"
#include "thinking.h"

#include <cmath>

namespace
{
    using namespace MindTest;

    enum Life : uint8_t { kBegins = 1, kGoesOn = 2, kEnds = 3, kGone = 4 };
    enum Told : uint8_t { kUnderWay = 1, kDone = 3, kFailed = 4 }; // m_Status of a command
    enum Asked : uint8_t { kIsAsked = 1, kIsOver = 2, kIsRefused = 3 }; // and of a request to the body

    struct Test : MindWorld
    {
        Test() { Real(*now, u"m_Time") = 10; }

        ScriptObject& Command(const char16_t* kind, const char16_t* name = u"Do")
        {
            ScriptObject& command = Make(kind);
            Of<ScriptName>(command, u"m_CommandName") = Name(name), Real(command, u"m_MaxTime") = 100, Byte(command, u"m_Status") = kUnderWay;
            return command;
        }
        ScriptObject& Action(const char16_t* kind, ScriptObject& command)
        {
            ScriptObject& action = Part(kind);
            Byte(action, u"m_Status") = kBegins, Real(action, u"m_EndTime") = 100;
            Hold(machine, CommandPlace(Inside(machine, action, u"m_MainCommand")), &command);
            return action;
        }
        uint8_t Turn(ScriptObject& action) { return TakeActionTurn(machine, state, action), Byte(action, u"m_Status"); }
        uint8_t How(ScriptObject& o) { return Byte(o, u"m_Status"); }
        ScriptObject& Holder(const char16_t* part) { return *In(*body, part); }
        void Time(float t) { Real(*now, u"m_Time") = t; }
        // What the action layer does for a command
        ScriptObject& Rule(const char16_t* command, ScriptObject* action, std::initializer_list<ScriptObject*> conditions = {})
        {
            const int32_t before = Count(*actions, u"m_CommandBackUp");
            InsertInArray(ElementOf(machine, *actions, u"m_CommandBackUp"), List(*actions, u"m_CommandBackUp"), before, 1);
            reinterpret_cast<ScriptName*>(List(*actions, u"m_CommandBackUp").data)[before] = Name(command);
            ScriptObject &choices = Make(u"OurGameAI.UtilArrayOfObjects"), &choice = Part(u"OurGameAI.AICheckState");
            Put(choice, u"m_MyStates", conditions), In(choice, u"m_MyAction") = action, Put(choices, u"m_Array", { &choice });
            Steps::Append(machine, *actions, u"m_StateBackUp", &choices);
            return choice;
        }
        void Give(ScriptObject& command)
        {
            HeldCommand one(machine, &command);
            TakeCommand(machine, *actions, one.Place());
        }
        void Tick() { TickActions(machine, state, *actions); }

        void Body()
        {
            ScriptObject &command = Command(u"SHGameAI.SHAICommandWait"), &other = Command(u"SHGameAI.SHAICommandWait"), &moves = Action(u"SHGameAI.SHAIActionBodyAnimRequestID", command), &waits = Action(u"SHGameAI.SHAIActionBodyAnimRequestID", other);
            Yes(command, u"m_Interruptible") = true;
            const bool begins = Turn(moves) == kGoesOn;
            ScriptObject &holder = Holder(u"m_AnimBody"), &request = *In(moves, u"m_MainRequest");
            Byte(request, u"m_Status") = kIsAsked;
            const bool holds = In(holder, u"m_Req") == &request && In(holder, u"m_KeyOwner") == &moves && In(Holder(u"m_AnimInjury"), u"m_KeyOwner") == &moves && Yes(request, u"m_Interruptible") && CommandPlace(Inside(machine, request, u"m_Command")).command == &command;
            Expect(begins && holds, "an action asks the body for a movement, and has that part for itself");
            const uint8_t refused = Turn(waits);
            Expect(refused == kGone && How(other) == kFailed && In(holder, u"m_KeyOwner") == &moves, "nobody else has it meanwhile");
            const bool goes_on = Turn(moves) == kGoesOn;
            Byte(request, u"m_Status") = kIsOver;
            Expect(goes_on && Turn(moves) == kGone && How(command) == kDone && !In(holder, u"m_KeyOwner"), "it is over");
            ScriptObject &next = Command(u"SHGameAI.SHAICommandWait"), &hands = Action(u"SHGameAI.SHAIActionHandsAnimRequestID", next), &old = Make(u"OurGameAI.AIRequestCommand"), &arms = Holder(u"m_AnimHands");
            Yes(hands, u"m_OverrideInterruptibleFlagRequired") = true, Byte(old, u"m_Status") = kIsAsked, In(arms, u"m_Req") = &old, In(arms, u"m_Act") = &old;
            Turn(hands);
            const bool replaced = How(old) == kIsRefused && !Yes(*In(hands, u"m_MainRequest"), u"m_Interruptible");
            Byte(*In(hands, u"m_MainRequest"), u"m_Status") = kIsRefused, Byte(old, u"m_Status") = kIsAsked;
            Expect(replaced && Turn(hands) == kGone && How(next) == kFailed && In(arms, u"m_KeyOwner") == &hands, "what cannot be interrupted keeps its part");
            ScriptObject& special = Action(u"SHGameAI.SHAIActionSpecialAnimRequestID", Command(u"SHGameAI.SHAICommandWait"));
            Turn(special);
            Expect(At(*body, u"m_SpecialRequests") == In(special, u"m_MainRequest") && In(special, u"m_MainRequest"), "a movement that needs nothing for itself");
            ScriptObject& stops = Action(u"SHGameAI.SHAIActionMoveStop", Command(u"SHGameAI.SHAICommandWait"));
            In(Holder(u"m_Move"), u"m_Req") = &old, Turn(stops);
            Expect(!In(Holder(u"m_Move"), u"m_Req") && How(old) == kIsRefused, "to stop");

            ScriptObject &walk = Command(u"SHGameAI.SHAICommandPlayerMove"), &walks = Action(u"SHGameAI.SHAIActionPlayerMove", walk);
            Way(walk, u"m_Acceleration") = { 2, 4, 0 }, Real(walk, u"m_MaximalRelativeSpeed") = 0.5f, UnlockMove();
            const uint8_t first = Turn(walks), second = Turn(walks);
            Expect(first == kGoesOn && Way(Holder(u"m_Velocity"), u"m_Req") == Vector{ 1, 2, 0 } && (second == kGone || Turn(walks) == kGone), "the player's walking lasts one turn");
        }
        void UnlockMove() { In(Holder(u"m_Move"), u"m_KeyOwner") = nullptr; }

        void Speech()
        {
            const auto says = [&](int32_t priority) -> ScriptObject& {
                ScriptObject& speech = Command(u"SHGameAI.SHAICommandSpeech");
                return Whole(speech, u"m_Priority") = priority, speech;
            };
            ScriptObject &first = says(2), &quiet = says(1), &speaks = Action(u"SHGameAI.SHAIActionSpeech", first), &whispers = Action(u"SHGameAI.SHAIActionSpeech", quiet);
            Turn(speaks);
            ScriptObject& voice = Holder(u"m_Speech");
            ScriptObject& request = *In(voice, u"m_Req");
            Byte(request, u"m_Status") = kIsAsked, In(voice, u"m_KeyOwner") = nullptr;
            const bool less = Turn(whispers) == kGone && How(quiet) == kFailed && In(voice, u"m_Req") == &request;
            ScriptObject &looks = Command(u"SHGameAI.SHAICommandExamine"), &shouts = Action(u"SHGameAI.SHAIActionSpeech", looks);
            Whole(looks, u"m_SpeechPriority") = 5, In(voice, u"m_KeyOwner") = nullptr, Turn(shouts);
            Expect(less && In(voice, u"m_Req") == In(shouts, u"m_MainRequest") && How(request) == kIsRefused, "what is more important is said");
        }

        void Aiming()
        {
            ScriptObject &enemy = Person(u"SHGame.SHPawn", { 0, 100, 50 }), &his = Agent(&enemy), &at = Command(u"SHGameAI.SHAICommandDoSomethingAt"), &aims = Action(u"SHGameAI.SHAIActionDoSomethingAt", at);
            const auto set = [&](ScriptObject& action) { Of<ScriptName>(action, u"m_DirResourceName") = Name(u"DirHead"), Of<ScriptName>(action, u"m_PosResourceName") = Name(u"PosHead"), Real(action, u"m_DotThresholdForSuccess") = 0.9f; };
            set(aims), In(at, u"m_Target") = &his, Real(at, u"m_MinimalDuration") = 1, Real(at, u"m_MaximalDuration") = 5;
            ScriptObject& head = Holder(u"m_DirHead");
            Way(head, u"m_Act") = { 1, 0, 0 }, Yes(aims, u"m_ZAxisIgnored") = true;
            const bool begins = Turn(aims) == kGoesOn && Real(aims, u"m_MinimalTime") == 11 && Real(aims, u"m_MaximalTime") == 15 && std::abs(Way(head, u"m_Req").y - 0.894f) < 1e-3f;
            Time(12);
            const bool not_yet = Turn(aims) == kGoesOn;
            Way(head, u"m_Act") = { 0, 1, 0 };
            Expect(begins && not_yet && Turn(aims) == kGone && How(at) == kDone, "the head turns to somebody");
            Time(10);
            ScriptObject &late = Command(u"SHGameAI.SHAICommandDoSomethingAt"), &never = Action(u"SHGameAI.SHAIActionDoSomethingAt", late);
            set(never), In(late, u"m_Target") = &his, Real(late, u"m_MaximalDuration") = 5, Way(head, u"m_Act") = { 0, -1, 0 }, Turn(never), Time(16);
            Expect(Turn(never) == kGone && How(late) == kFailed, "not in time");
            ScriptObject &gone = Command(u"SHGameAI.SHAICommandDoSomethingAt"), &nobody = Action(u"SHGameAI.SHAIActionDoSomethingAt", gone);
            set(nobody), In(gone, u"m_Target") = &Agent(nullptr), Way(enemy, u"Location") = {};
            Expect(Turn(nobody) == kGone && How(gone) == kFailed, "at somebody who is gone");
        }

        void Paths()
        {
            ScriptObject &path = Make(u"SHGameAI.AIPath"), &walk = Command(u"SHGameAI.AICommandFollowPath"), &walks = Action(u"SHGameAI.SHAIActionFollowPathComplex", walk), &door = Make(u"SHGame.Door");
            ScriptObject &opens = Command(u"SHGameAI.SHAICommandInteract"), &rule = Make(u"SHGameAI.SHAIPathRuleFirstNPType"), &rules = Make(u"SHGameAI.SHAIPathRuleNPTypes"), &doors = Make(u"SHGameAI.AIActorTypeDirect"), &peace = Part(u"SHGameAI.SHAIStateIsInCombat");
            In(walk, u"m_Path") = &path, Byte(walk, u"m_Speed") = 2, Way(path, u"m_Destination") = { 5, 6, 7 }, Put(doors, u"m_ActorType", { Class(u"SHGame.Door") }), In(rule, u"m_NPType") = &doors, Yes(peace, u"m_Negated") = true, Byte(peace, u"m_Status") = kBegins;
            const Members special = More(walks, u"m_SpecialActions");
            special.Get<ScriptObject*>(u"m_State") = &peace, special.Get<ScriptObject*>(u"m_Rule") = &rule, special.Get<ScriptObject*>(u"m_Command") = &opens;
            Turn(walks);
            ScriptObject& request = *In(Holder(u"m_Move"), u"m_Req");
            Expect(In(request, u"m_Path") == &path && Way(request, u"m_Target") == Vector{ 5, 6, 7 } && Byte(request, u"m_Speed") == 2, "a way to walk along");
            Byte(request, u"m_Status") = kIsAsked;
            const auto other = [&] { return CommandPlace(Inside(machine, walks, u"m_MoveSubCommand")).command; };
            const auto goes = [&] { return Turn(walks), other() != nullptr; };
            const bool no_points = !goes();
            Put(path, u"m_Points", { &Agent(nullptr, u"SHGameAI.AIAgentActor") });
            const bool gone = !goes();
            Put(path, u"m_Points", { &Agent(info, u"SHGameAI.AIAgentActor") });
            const bool other_kind = !goes();
            Put(path, u"m_Points", { &Agent(&door, u"SHGameAI.AIAgentDoor") }), Yes(*now, u"m_InCombat") = true;
            const bool fights = !goes();
            Yes(*now, u"m_InCombat") = false, special.Get<ScriptObject*>(u"m_Rule") = &rules, Put(rules, u"m_NPTypes", { &doors, &doors });
            const bool two = !goes();
            Yes(rules, u"m_Negated") = true, Put(rules, u"m_NPTypes", { &doors });
            const bool negated = !goes();
            Yes(rules, u"m_Negated") = false;
            const bool opens_it = goes();
            ScriptObject* const act = other();
            Expect(no_points && gone && other_kind && fights && two && negated && opens_it && act != &opens && act->type == opens.type && Yes(request, u"m_Suspended") && How(walks) == kGoesOn, "on the way, a door is opened");
            Byte(*act, u"m_Status") = kDone, Byte(request, u"m_Status") = kIsOver;
            Expect(Turn(walks) == kGone && How(walk) == kDone && !Yes(request, u"m_Suspended"), "then the way goes on to its end");

            ScriptObject &find = Command(u"SHGameAI.AICommandFindPath"), &finds = Action(u"SHGameAI.AIActionFindPath", find), &asks = Make(u"SHGameAI.AIRequestPath");
            In(find, u"m_PathRequest") = &asks, Of<ScriptName>(asks, u"m_ServiceID") = Name(u"Navigation");
            const bool searches = Turn(finds) == kGoesOn && Turn(finds) == kGoesOn;
            Byte(asks, u"m_Status") = 1;
            Expect(searches && Turn(finds) == kGone && How(find) == kDone, "a way is looked for");
        }

        void Requests()
        {
            const auto asks = [&](uint8_t whom, ScriptObject& request) -> ScriptObject& {
                ScriptObject& command = Command(u"SHGameAI.SHAICommandRequest");
                Of<ScriptName>(request, u"m_ServiceID") = Name(u"State"), In(command, u"m_ServiceRequest") = &request, In(command, u"m_TargetAgent") = me, Byte(command, u"m_TargetType") = whom;
                return command;
            };
            ScriptObject &wish = Make(u"SHGameAI.SHAIServiceRequestSetInputRules"), &own = asks(0, wish), &action = Action(u"SHGameAI.SHAIActionRequest", own);
            const bool waits = Turn(action) == kGoesOn;
            Byte(wish, u"m_Status") = 1;
            Expect(waits && Turn(action) == kGone && How(own) == kDone, "a service is asked");
            ScriptObject &second = Make(u"SHGameAI.SHAIServiceRequestSetInputRules"), &bad = asks(0, second), &fails = Action(u"SHGameAI.SHAIActionRequest", bad);
            Turn(fails), Byte(second, u"m_Status") = 2;
            Expect(Turn(fails) == kGone && How(bad) == kFailed, "it cannot do it");
            Of<ScriptName>(Default(u"SHGameAI.SHAIServiceRequestExternal"), u"m_ServiceID") = Name(u"ExternalCommunication");
            const auto passed = [&](uint8_t whom) {
                Turn(Action(u"SHGameAI.SHAIActionRequest", asks(whom, Make(u"SHGameAI.SHAIServiceRequestSetInputRules"))));
                ScriptObject* const last = At(*others, u"m_NewRequests", Count(*others, u"m_NewRequests") - 1);
                return last && In(*last, u"m_RequestToPass") ? In(*last, u"m_Target") : info;
            };
            Expect(!passed(1) && passed(2) == me, "somebody else's mind is asked");
            ScriptObject &wrong = Command(u"SHGameAI.SHAICommandWait"), &no = Action(u"SHGameAI.SHAIActionRequest", wrong);
            Expect(Turn(no) == kGone && How(wrong) == kFailed, "a command that asks nothing");
        }

        void Waiting()
        {
            ScriptObject &some = Command(u"SHGameAI.SHAICommandWait"), &waits = Action(u"SHGameAI.SHAIActionWait", some), &any = Command(u"SHGameAI.SHAICommandWaitRandom"), &longer = Action(u"SHGameAI.SHAIActionWait", any);
            Real(some, u"m_WaitTime") = 2, Inside(machine, any, u"m_WaitTime").Get<float>(u"m_Value") = 4;
            const bool begin = Turn(waits) == kGoesOn && Turn(longer) == kGoesOn;
            Time(13);
            const bool first = Turn(waits) == kGone && How(some) == kDone && Turn(longer) == kGoesOn;
            Time(15);
            Expect(begin && first && Turn(longer) == kGone, "waiting for a while");
            ScriptObject &calm = Command(u"SHGameAI.SHAICommandWait"), &rests = Action(u"SHGameAI.SHAIActionWaitForInactivity", calm);
            Real(rests, u"m_MinimalWaitingTime") = 1, Whole(*body, u"m_LastActiveActionNumber") = 1, Turn(rests), Time(17), Turn(rests);
            const bool active = Real(rests, u"m_NextPossibleFinish") == 18;
            Whole(*body, u"m_LastActiveActionNumber") = 0, Turn(rests);
            const bool not_yet = How(rests) == kGoesOn;
            Time(19);
            Expect(active && not_yet && Turn(rests) == kGone && How(calm) == kDone, "until the body does nothing");
            ScriptObject &slow = Command(u"SHGameAI.SHAICommandWait"), &out = Action(u"SHGameAI.SHAIActionWait", slow);
            Real(out, u"m_EndTime") = 18;
            const bool too_late = Turn(out) == kGone && How(slow) == kFailed;
            ScriptObject &fail = Command(u"SHGameAI.SHAICommandWait"), &fails = Action(u"OurGameAI.AIActionFail", fail);
            Expect(too_late && Turn(fails) == kGone && How(fail) == kFailed, "too late, or not at all");
            Expect(Refused([&] { Turn(Action(u"OurGameAI.AIActionTest", Command(u"SHGameAI.SHAICommandWait"))); }, "for tests") && !BeginAction(machine, state, *info) && !GoOnActing(machine, state, *info), "what is not written, and what is no action");
        }

        void Layer()
        {
            ScriptObject &wait = Part(u"SHGameAI.SHAIActionWait"), &rest = Part(u"SHGameAI.SHAIActionWaitForInactivity"), &fight = Part(u"SHGameAI.SHAIStateIsInCombat");
            Byte(wait, u"m_Status") = Byte(rest, u"m_Status") = kBegins;
            Rule(u"Wait", &rest), Rule(u"Wait", &wait, { &fight });
            ScriptObject &first = Command(u"SHGameAI.SHAICommandWait", u"Wait"), &over = Command(u"SHGameAI.SHAICommandWait", u"Wait");
            Byte(over, u"m_Status") = kDone, Give(over);
            const bool forgotten = Count(*actions, u"m_InputCommands") == 0;
            Give(first), Tick();
            const bool not_now = How(first) == kFailed && Count(*actions, u"m_ActionsBeingProcessed") == 0 && Count(*actions, u"m_InputCommands") == 0;
            Yes(*now, u"m_InCombat") = true;
            ScriptObject& second = Command(u"SHGameAI.SHAICommandWait", u"Wait");
            Real(second, u"m_WaitTime") = 3, Give(second), Tick();
            ScriptObject* const goes = At(*actions, u"m_ActionsBeingProcessed");
            Expect(forgotten && not_now && IsA(goes, u"SHGameAI.SHAIActionWait") && goes != &wait && How(*goes) == kGoesOn && Real(*goes, u"m_EndTime") == 110, "the layer finds the action for a command");
            ScriptObject& unknown = Command(u"SHGameAI.SHAICommandWait", u"Dance");
            Give(unknown), Tick();
            Expect(How(unknown) == kFailed && Count(*actions, u"m_ActionsBeingProcessed") == 1, "there is none for an unknown one");
            Time(14), Tick();
            Expect(How(second) == kDone && Count(*actions, u"m_ActionsBeingProcessed") == 0, "it is over");

            // Choices of which one depends on the other
            ScriptObject &then = Rule(u"Sit", &wait), &chain = Rule(u"Lie", nullptr), &none = Rule(u"Stand", nullptr);
            In(chain, u"m_NextCheckState") = &then;
            const auto made = [&](const char16_t* name) {
                ScriptObject& command = Command(u"SHGameAI.SHAICommandWait", name);
                HeldCommand one(machine, &command);
                return MakeAction(machine, state, *actions, one.Place()).type;
            };
            Expect(made(u"Lie") == wait.type && made(u"Stand") != wait.type && none.type == then.type, "a choice after another");

            // Several commands at once, or not
            ScriptObject &multi = Part(u"OurGameAI.AIActionMulti"), &is_not = Part(u"OurGameAI.AIActionNot");
            Byte(multi, u"m_Status") = Byte(is_not, u"m_Status") = kBegins, Rule(u"AICommandParallel", &multi), Rule(u"Not", &is_not), Rule(u"Several", &multi), Rule(u"", &multi);
            ScriptObject &a = Command(u"SHGameAI.SHAICommandWait", u"Wait"), &b = Command(u"SHGameAI.SHAICommandWait", u"Wait"), &all = Command(u"OurGameAI.AICommandParallel", u"Several");
            Real(a, u"m_WaitTime") = 1, Real(b, u"m_WaitTime") = 5, Byte(all, u"m_ParallelType") = 1;
            AddCommand(machine, all, a, false), AddCommand(machine, all, b, false), Give(all), Tick();
            const ScriptObject* const together = At(*actions, u"m_ActionsBeingProcessed");
            const auto parts = [&] { return Count(*At(*actions, u"m_ActionsBeingProcessed"), u"m_ActionsBeingProcessed"); };
            const bool both = IsA(At(*actions, u"m_ActionsBeingProcessed"), u"OurGameAI.AIActionMulti") && parts() == 2;
            Time(16), Tick();
            const bool one_left = together && parts() == 1 && How(a) == kDone && How(b) == kUnderWay;
            Time(20), Tick(), Tick();
            Expect(both && one_left && How(b) == kDone && How(all) == kDone && Count(*actions, u"m_ActionsBeingProcessed") == 0, "several commands at once");
            ScriptObject &inner = Command(u"SHGameAI.SHAICommandWait", u"Wait"), &opposite = Make(u"OurGameAI.AICommandNot");
            Of<ScriptName>(opposite, u"m_CommandName") = Name(u"Not"), Real(opposite, u"m_MaxTime") = 100, Real(inner, u"m_WaitTime") = 1, Hold(machine, CommandPlace(Inside(machine, opposite, u"m_SubCommand")), &inner);
            Give(opposite), Tick();
            ScriptObject* const turned = At(*actions, u"m_ActionsBeingProcessed");
            const bool runs = IsA(turned, u"OurGameAI.AIActionNot") && In(*turned, u"m_SubAction");
            Time(22), Tick(), Tick();
            Expect(runs && How(inner) == kDone && Count(*actions, u"m_ActionsBeingProcessed") == 0, "the opposite of a command");
            ScriptObject &c = Command(u"SHGameAI.SHAICommandWait", u"Wait"), &d = Command(u"SHGameAI.SHAICommandWait", u"Wait");
            Real(c, u"m_WaitTime") = Real(d, u"m_WaitTime") = 5, Give(c), Give(d), Tick();
            Expect(Count(*actions, u"m_InputCommands") == 0, "two commands in one turn go together");
            Expect(Refused([&] {
                HeldCommand one(machine, &c);
                MakeAction(machine, state, Part(u"OurGameAI.AIActionLayerSimpleMapping"), one.Place());
            }, "another kind of layer"), "another kind of layer");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Body, &Test::Speech, &Test::Aiming, &Test::Paths, &Test::Requests, &Test::Waiting, &Test::Layer })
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
