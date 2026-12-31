// What the player's keys do for a mind (behaviours.h): contests with an enemy, tables of inputs and commands, and what scripts ask to press. With a
// made-up mind and no game data. The comparison with the original is native/parity/mind_parity.inl.

#include "ai_commands.h"
#include "mind_world.h"
#include "minds.h"

#include <cmath>
#include <cstring>

namespace
{
    using namespace MindTest;

    bool Near(float a, float b) { return std::abs(a - b) < 1e-4f; }

    struct Test : BehavingWorld
    {
        using Objects = std::vector<ScriptObject*>;
        enum Result : uint8_t { kNothing = 0, kWrong = 2, kJustNow = 3 };   // of a rule
        enum Rules : int { kNone = -1, kAsBefore, kThese, kPressed, kOnce }; // what the buttons do from now on
        enum Command : uint8_t { kUnderWay = 1, kDone = 3, kFailed = 4 };

        ScriptObject& Rule(uint8_t result = kNothing)
        {
            ScriptObject& rule = Make(u"OurGameInput.InputRule");
            return Byte(rule, u"Result") = result, rule;
        }
        // What it was asked about buttons, and the rules
        std::pair<int, Objects> RulesAsked()
        {
            std::pair<int, Objects> last{ kNone, {} };
            for (ScriptObject* one : Asked())
                if (IsA(one, u"SHGameAI.SHAIServiceRequestSetInputRules"))
                {
                    last.first = Byte(*one, u"m_Operation"), last.second.clear();
                    for (int32_t i = 0; i < Count(*one, u"m_Rules"); i++)
                        last.second.push_back(At(*one, u"m_Rules", i));
                }
            return last;
        }
        std::vector<uint8_t> BytesOf(ScriptObject& o, const char16_t* list)
        {
            const auto* const first = reinterpret_cast<const uint8_t*>(List(o, list).data);
            return { first, first + Count(o, list) };
        }
        std::u16string Told(ScriptObject* one) // what somebody is told
        {
            return IsA(one, u"SHGameAI.SHAICommandInformAboutActionStatus") ? std::u16string(machine.World().Names().Text(Of<ScriptName>(*one, u"m_ActionName"))) : std::u16string();
        }
        bool Tells(const Objects& all, const std::u16string& what)
        {
            return std::ranges::any_of(all, [&](ScriptObject* one) { return Told(one) == what; });
        }
        ScriptObject* Of(const Objects& all, const char16_t* cls)
        {
            for (ScriptObject* one : all)
                if (IsA(one, cls))
                    return one;
            return nullptr;
        }
        using MindWorld::Of;
        std::u16string& Text(ScriptObject& o, const char16_t* name) { return Of<std::u16string>(o, name); }
        void Ask(ScriptObject* data) { KeepInMind(machine, state, *memory, Name(u"AI_ScriptedInput"), data); }

        void Contest()
        {
            ScriptObject &fight = Behaviour(u"PlayerContest"), &press = Behaviour(u"PlayerContestTypeRepeatedPressing"), &film = Behaviour(u"PlayerContestAnimateVirtualProgress");
            ScriptObject &wins = Behaviour(u"PlayerContestConditionActualIntensity"), &loses = Behaviour(u"PlayerContestConditionActualIntensity"), &stops = Behaviour(u"PlayerContestConditionAIState");
            ScriptObject &cinema = Part(u"SHGameAI.SHAIStateCinematicMode"), &rule = Rule(), &hint = Rule(), &sum = Part(u"SHGameAI.AIUtilFunctionAccumulate"), &by_time = Part(u"SHGameAI.AIUtilFunctionApplyDeltaTime"), &other = Agent(info);
            In(fight, u"m_Contest") = In(film, u"m_Contest") = In(wins, u"m_Contest") = In(loses, u"m_Contest") = &press, In(fight, u"m_Animation") = In(press, u"m_Animation") = &film;
            In(press, u"m_SequenceRule") = &rule, Put(fight, u"m_OnlyHintRules", { nullptr, &hint }), Put(fight, u"m_ContestWinningCondition", { &wins }), Put(fight, u"m_ContestLoosingCondition", { &loses });
            Put(fight, u"m_ContestCancelCondition", { &stops }), In(stops, u"m_State") = &cinema, In(fight, u"m_Instigator") = In(film, u"m_Instigator") = &other, Yes(fight, u"m_InteractionsRequired") = true;
            Real(press, u"m_IntensityMinimal") = 0, Real(press, u"m_IntensityMaximal") = 10, Real(press, u"m_IntensityInitial") = 5, Real(press, u"m_IntensityCorrectInput") = 2, Real(press, u"m_IntensityConstantPerSecond") = -10;
            Real(press, u"m_MaximalIntensityDeltaPerSecond") = 5, Real(wins, u"m_DesiredValue") = 6, Byte(wins, u"m_Operation") = 3, Real(loses, u"m_DesiredValue") = 1, Byte(loses, u"m_Operation") = 0;
            Yes(film, u"m_SendProgressCommandRequired") = true, Put(film, u"m_IntensityToProgressConversion", { &by_time, &sum }), Real(sum, u"m_AccumulatedSumInit") = 0.5f, Real(sum, u"m_AccumulatedSumMinimum") = 0, Real(sum, u"m_AccumulatedSummaximum") = 1;
            Put(wins, u"m_IntensityConversion", { &Curve({ { 0, 0 }, { 10, 10 } }) }), Put(loses, u"m_IntensityConversion", { &Curve({ { 0, 0 }, { 10, 10 } }) });
            Byte(press, u"m_Status") = kBegins;

            const bool begins = Begin(fight) == kGoesOn;
            const Objects asked = Asked();
            Expect(begins && asked.size() == 1 && BytesOf(*asked[0], u"m_AllowedForcedInteractions").size() == 27 && Real(sum, u"m_AccumulatedSum") == 0.5f, "a contest begins");

            GoOn(fight);
            Objects all = Given();
            const ScriptObject* const shown = Of(all, u"SHGameAI.SHAICommandProgress");
            const auto rules = RulesAsked();
            const bool starts = Tells(all, u"Contest Started") && shown && In(*const_cast<ScriptObject*>(shown), u"m_Instigator") == &other && rules.first == kThese && rules.second == Objects{ &rule, &hint };
            const float before = Real(film, u"m_Progress"), first = Real(press, u"m_IntensityActual");
            GoOn(fight), Given();
            Expect(starts && Near(before, 0.5f) && Near(first, 4.5f) && Near(Real(press, u"m_IntensityActual"), 4) && Near(Real(film, u"m_Progress"), 0.95f), "it shows how far it is, which gets less");
            Byte(rule, u"Result") = kJustNow, RulesAsked(), GoOn(fight);
            const bool more = Near(Real(press, u"m_IntensityIdeal"), 4) && RulesAsked().first == kOnce;
            GoOn(fight), GoOn(fight), GoOn(fight);
            Expect(more && Near(Real(press, u"m_IntensityActual"), 5.5f), "pressing helps, but not at once");
            Given(), RulesAsked(), GoOn(fight);
            const bool won = Yes(film, u"m_Winner") && RulesAsked().first == kAsBefore && Given().size() == 1;
            GoOn(fight);
            const bool last = Tells(Given(), u"Contest Success") && Byte(film, u"m_Status") == kGone && Yes(fight, u"m_ContestTimeEnded");
            Expect(won && last && GoOn(fight) == kEnds, "won");

            const auto again = [&](uint8_t pressed) {
                for (ScriptObject* one : { &film, &press })
                    Byte(*one, u"m_Status") = kBegins;
                Byte(rule, u"Result") = pressed, Begin(fight), Begin(press), GoOn(fight), Given();
            };
            const auto end = [&](const char16_t* how) { return GoOn(fight), GoOn(fight), Tells(Given(), how); };
            again(kNothing), Yes(*now, u"m_CinematicMode") = true;
            const bool stopped = end(u"Contest Cancel") && Yes(film, u"m_Canceled");
            Yes(*now, u"m_CinematicMode") = false, Real(press, u"m_IntensityInitial") = 1.2f, again(kNothing), GoOn(fight);
            const bool lost = Yes(film, u"m_Looser") && end(u"Contest Fail");
            Real(press, u"m_IntensityInitial") = 5, again(kNothing), Byte(film, u"m_Status") = kGone;
            Expect(stopped && lost && end(u"Contest Fail") && Yes(film, u"m_Looser"), "given up, lost, or over without a result");

            // Which numbers decide
            const auto decides = [&](uint8_t how, float wanted) {
                Yes(stops, u"m_Negated") = false, Put(fight, u"m_ContestLoosingCondition", {});
                Byte(wins, u"m_Operation") = how, Real(wins, u"m_DesiredValue") = wanted, again(kNothing), Asked(), Yes(film, u"m_Winner") = false, Real(press, u"m_IntensityConstantPerSecond") = 0;
                return GoOn(fight), Yes(film, u"m_Winner");
            };
            Real(press, u"m_IntensityConstantPerSecond") = 0;
            const bool compared = decides(0, 6) && !decides(0, 5) && decides(1, 5) && !decides(1, 4) && decides(2, 5) && !decides(2, 4) && decides(3, 5) && !decides(3, 6) && decides(4, 4) && !decides(4, 5) && !decides(5, 5);
            Yes(wins, u"m_Negated") = true;
            const bool negated = decides(5, 5);
            In(stops, u"m_State") = nullptr;
            Expect(compared && negated && !decides(4, 4), "what decides");

            ScriptObject& else_kind = Make(u"SHGameAI.SHAIBehaviourPlayerContestAnimate");
            const auto refuses = [&](ScriptObject& where, const char16_t* what, ScriptObject& by, const char* why) {
                ScriptObject* const was = In(where, what);
                again(kNothing), Yes(fight, u"m_ContestTimeStarted") = false, In(where, what) = &by;
                const bool refused = Refused([&] { GoOn(fight); }, why);
                return In(where, what) = was, refused;
            };
            Put(film, u"m_IntensityToProgressConversion", { &cinema });
            const bool function = Refused([&] { again(kNothing); }, "a function of");
            Put(film, u"m_IntensityToProgressConversion", {});
            Expect(function && refuses(film, u"m_Contest", else_kind, "how well another kind of contest goes") && refuses(fight, u"m_Contest", else_kind, "the buttons of another kind"), "other kinds are not there yet");
        }

        ScriptObject& Input(const char16_t* id, int interaction = -1) // the player pressed something
        {
            ScriptObject& one = Make(interaction < 0 ? u"SHGame.SHAIServiceRequestInput" : u"SHGame.SHAIServiceRequestInputInteract");
            Of<ScriptName>(one, u"m_ID") = Name(id);
            if (interaction >= 0)
                Byte(*(In(one, u"m_InteractionAgent") = &Make(u"SHGameAI.AIAgentInteract")), u"m_InteractionId") = uint8_t(interaction);
            return one;
        }

        void Buttons()
        {
            ScriptObject &keys_do = Behaviour(u"PlayerCustomizable"), &push = Make(u"SHGameAI.PlayerInteractionPushStop"), &same = Make(u"SHGameAI.PlayerInteractionPushStop"), &odd = Make(u"SHGameAI.PlayerInteraction");
            Byte(push, u"m_InteractionId") = Byte(same, u"m_InteractionId") = 4, Byte(odd, u"m_InteractionId") = 6;
            Put(keys_do, u"m_AllowedInteractions", { &push, &same, &odd }), Yes(keys_do, u"m_InteractionsRequired") = true, Bytes(keys_do, u"m_ForcedInteractionArray", { 1, 2 }), Begin(keys_do);
            Objects asked = Asked();
            using Many = std::vector<uint8_t>;
            const bool some = asked.size() == 1 && BytesOf(*asked[0], u"m_AllowedInteractions") == Many{ 4, 6 } && BytesOf(*asked[0], u"m_AllowedForcedInteractions") == Many{ 1, 2 };
            Yes(keys_do, u"m_ForcedInteractionsExcludeRequired") = true, Begin(keys_do), asked = Asked();
            const Many rest = asked.size() == 1 ? BytesOf(*asked[0], u"m_AllowedForcedInteractions") : Many{};
            Expect(some && rest.size() == 25 && rest[0] == 0 && rest[1] == 3, "which interactions are allowed");

            ScriptObject &pushes = Input(u"Use", 4), &other = Input(u"Use", 5);
            Put(*input, u"m_InputRequests", { &pushes, &other, &Input(u"Jump") }), GoOn(keys_do);
            ScriptObject* const one = OneGiven();
            Put(*input, u"m_InputRequests", { &Input(u"Use", 6) });
            const bool missing = Refused([&] { GoOn(keys_do); }, "how the player does");
            ScriptObject& jumps = Make(u"SHGameAI.PlayerSimpleAction");
            Of<ScriptName>(jumps, u"m_RequestID") = Name(u"Jump"), Put(keys_do, u"m_AllowedSimpleActions", { nullptr, &jumps }), Put(*input, u"m_InputRequests", { &Input(u"Jump") });
            Expect(IsA(one, u"SHGameAI.SHAICommandInteract") && In(*one, u"m_Interaction") == In(pushes, u"m_InteractionAgent") && !In(push, u"m_InputRequest") && missing && Refused([&] { GoOn(keys_do); }, "how the player does"), "one that is allowed is done");

            // On a trajectory
            ScriptObject &on_it = Behaviour(u"PlayerCustomizable"), &leaves = Make(u"SHGameAI.PlayerComplexReactionLeaveTrajectory"), &old = Make(u"SHGame.ActionPointMoveOnTrajectory"), &path = Make(u"SHGame.ActionPoint2_Trajectory");
            const Objects points = { &Make(u"Engine.Actor"), &Make(u"Engine.Actor"), &Make(u"Engine.Actor") };
            for (int i = 0; i < 3; i++)
                Way(*points[size_t(i)], u"Location") = { 100.0f * float(i), 0, 0 };
            Put(old, u"m_AssociatedPathPoints", points), Put(path, u"m_Path", points), Put(on_it, u"m_AllowedComplexReaction", { &leaves });
            ScriptObject& place = *(In(*now, u"m_ActionPoint") = &Agent(&old, u"SHGameAI.AIAgentActor"));
            Put(*input, u"m_InputRequests", {}), Begin(on_it);
            Vector& at = Way(*In(*body, u"m_PosBody"), u"m_Act");
            const auto walk = [&](float where, float way) {
                at = { where, 5, 0 }, Way(*input, u"m_InputMoveGlobal") = { way, 0, 0 }, GoOn(on_it);
                return OneGiven();
            };
            const auto leaving = [&](ScriptObject* command, const char16_t* how) {
                const bool right = IsA(command, u"SHGameAI.SHAICommandBodyAnim") && Of<ScriptName>(*command, u"m_AnimID") == Name(how) && !walk(0, -1);
                return Begin(on_it), right;
            };
            const bool stands = !walk(0, 0);
            ScriptObject* const along = walk(0, 1);
            const bool goes = along && IsA(along, u"OurGameAI.AICommandParallel") && PartsOf(*along).size() == 1 && Real(*PartsOf(*along)[0], u"m_MaximalRelativeSpeed") == 5 && walk(100, -1);
            const bool start = leaving(walk(10, -1), u"LeaveTrajectoryStart");
            In(place, u"m_WrappedObject") = &path;
            const bool finish = leaving(walk(190, 1), u"LeaveTrajectoryEnd");
            In(place, u"m_WrappedObject") = info;
            Expect(stands && goes && start && finish && Refused([&] { walk(0, 1); }, "a trajectory without two points"), "leaving a trajectory at its ends");
            Put(on_it, u"m_AllowedComplexReaction", { &Make(u"SHGameAI.PlayerComplexReactionGetOverStun") });
            Expect(Refused([&] { GoOn(on_it); }, "how the player does") && Refused([&] { Begin(on_it); }, "how the player begins"), "other reactions are not there yet");

            ScriptObject& turns = Behaviour(u"PlayerLockOnEnemy");
            Of<ScriptName>(turns, u"m_StartRetargeting") = Name(u"Start"), Of<ScriptName>(turns, u"m_LeftRetargeting") = Name(u"Left"), Of<ScriptName>(turns, u"m_RightRetargeting") = Name(u"Right"), Real(turns, u"m_DeadStickValue") = 0.5f;
            Begin(turns);
            const auto turned = [&](float stick) {
                Way(*input, u"m_CameraInputVector").y = stick, GoOn(turns);
                ScriptObject* const command = OneGiven();
                return command ? Of<ScriptName>(*command, u"m_AnimID") : ScriptName{};
            };
            ScriptObject* const begins = OneGiven();
            Expect(begins && Of<ScriptName>(*begins, u"m_AnimID") == Name(u"Start") && turned(1) == Name(u"Right") && turned(0.9f) == ScriptName{} && turned(0.1f) == ScriptName{} && turned(-1) == Name(u"Left"), "another enemy to look at");
        }

        void Tables()
        {
            ScriptObject &tables = Behaviour(u"PlayerCustomizable2"), &cinema = Part(u"SHGameAI.SHAIStateCinematicMode");
            Yes(tables, u"m_InteractionSettingRequired") = true, Yes(tables, u"m_InteractionsExcludeRequired") = true, Bytes(tables, u"m_InteractionArray", { 0 }), Bytes(tables, u"m_ForcedInteractionArray", { 7 });
            const auto line = [&](const char16_t* kind) -> ScriptObject& { return Make(u"SHGameAI.SHAIPlayerInputAndAction" + std::u16string(kind)); };
            const auto table = [&](ScriptObject* when, std::initializer_list<ScriptObject*> lines) {
                const Members one = More(tables, u"m_Setting");
                one.Get<ScriptObject*>(u"m_State") = when;
                ScriptArray& all = one.Get<ScriptArray>(u"m_Mapping");
                ResizeArray(one.ElementOf(u"m_Mapping"), all, int32_t(lines.size()));
                std::ranges::copy(lines, reinterpret_cast<ScriptObject**>(all.data));
            };
            ScriptObject &jump = line(u"Simple"), &use = line(u"Interact"), &custom = line(u"Custom"), &wait = Make(u"SHGameAI.SHAICommandWait"), &id = Make(u"SHGameAI.SHAIPlayerInputID");
            Of<ScriptName>(jump, u"m_InputID") = Name(u"Jump"), In(jump, u"m_Command") = &wait, Real(wait, u"m_WaitTime") = 3, Of<ScriptName>(jump, u"m_SemanticTag") = Name(u"Up"), Byte(jump, u"m_OperationAfterFinish") = 2, Byte(jump, u"m_SolveRule") = 1;
            Of<ScriptName>(use, u"m_InputID") = Name(u"Use"), Bytes(use, u"m_InteractionIds", { 4 }), Of<ScriptName>(id, u"m_InputID") = Name(u"Act"), In(custom, u"m_InputID") = &id;
            table(&cinema, { &jump }), table(nullptr, { &use, &custom }), Begin(tables);
            const Objects asked = Asked();
            Expect(asked.size() == 1 && BytesOf(*asked[0], u"m_AllowedInteractions").size() == 26 && BytesOf(*asked[0], u"m_AllowedForcedInteractions") == std::vector<uint8_t>{ 7 }, "the interactions of tables");

            const auto press = [&](std::initializer_list<ScriptObject*> inputs) {
                Put(*input, u"m_InputRequestsBuffered", inputs), GoOn(tables);
                return OneGiven();
            };
            ScriptObject &jumps = Input(u"Jump"), &uses = Input(u"Use", 4), &uses_other = Input(u"Use", 5), &acts = Input(u"Act");
            const bool not_now = !press({ &jumps }) && Count(*input, u"m_InputRequestsBuffered") == 1;
            Yes(*now, u"m_CinematicMode") = true;
            ScriptObject* const first = press({ &jumps });
            const auto doing = [&] { return InList(machine, *input, u"m_ActualPlayerCommands", List(*input, u"m_ActualPlayerCommands"), Count(*input, u"m_ActualPlayerCommands") - 1); };
            const bool does = first && first != &wait && first->type == wait.type && Real(*first, u"m_WaitTime") == 3 && Count(*input, u"m_InputRequestsBuffered") == 0 && Count(*input, u"m_ActualPlayerCommands") == 1;
            Expect(not_now && does && doing().Get<ScriptObject*>(u"m_Input") == &jumps && doing().Get<ScriptName>(u"m_SemanticTag") == Name(u"Up") && doing().Get<uint8_t>(u"m_OperationAfterFinish") == 2, "an input becomes a command");
            ScriptObject* const newest = press({ &jumps, &uses, &uses_other });
            const bool place = IsA(newest, u"SHGameAI.SHAICommandInteract") && In(*newest, u"m_Interaction") == In(uses, u"m_InteractionAgent");
            Yes(use, u"m_InteractionsExcludeRequired") = true;
            ScriptObject* const other = press({ &uses_other, &uses, &Input(u"Use") });
            In(jump, u"m_Command") = nullptr;
            Expect(place && other && In(*other, u"m_Interaction") == In(uses_other, u"m_InteractionAgent") && !press({ &jumps }), "the newest of them");

            // Actions
            const auto action = [&](const char16_t* kind) -> ScriptObject& { return *(In(custom, u"m_Action") = &Make(u"SHGameAI.SHAIPlayerAction" + std::u16string(kind))); };
            const auto act = [&] { return press({ &acts }); };
            Way(*In(*body, u"m_Position"), u"m_Act") = { 0, 0, 50 }, Way(*input, u"m_CameraRotation") = { 0, 1, 0 }, Way(*input, u"m_InputMoveLocal") = Way(*input, u"m_InputMoveGlobal") = { 0, 0, 1 };
            ScriptObject &blow = Make(u"SHGameAI.SHAICommandAttack"), &attacks = action(u"CommandAttack");
            const bool nothing = !act();
            In(attacks, u"m_Command") = &blow, Of<ScriptName>(blow, u"m_Weapon") = Name(u"Axe"), Byte(blow, u"m_Type") = 4;
            ScriptObject* const nowhere = act();
            const bool blind = nowhere && !In(*nowhere, u"m_Target") && Of<ScriptName>(*nowhere, u"m_Weapon") == Name(u"Axe") && Byte(*nowhere, u"m_Type") == 4;
            const auto aims_at = [&] {
                ScriptObject* const one = act();
                return one && In(*one, u"m_Target") ? Way(*In(*one, u"m_Target"), u"m_PseudoPosition") : Vector{};
            };
            Byte(*body, u"m_AttackControl") = 1, Byte(*body, u"m_DefaultAttackDirection") = 1, Byte(*body, u"m_AttackControlFire") = 1, Byte(*body, u"m_DefaultAttackDirectionFire") = 0, Byte(blow, u"m_Type") = 0;
            const bool strikes = aims_at() == Vector{ 200, 0, 50 };
            Byte(blow, u"m_Type") = 2;
            const bool fires = aims_at() == Vector{ 0, 200, 50 };
            ScriptObject& own_way = action(u"CommandAttackCustom");
            const bool none = !act();
            In(own_way, u"m_Command") = &blow, Byte(own_way, u"m_AttackControl") = 0;
            Expect(nothing && blind && strikes && fires && none && aims_at() == Vector{ 0, 0, 250 }, "attacks");

            Of<ScriptName>(action(u"CommandEquip"), u"m_DefaultIdentifier") = Name(u"Torch");
            ScriptObject* const usual = act();
            Text(acts, u"m_Detail") = u"Axe";
            ScriptObject* const named = act();
            const bool equips = usual && Text(*usual, u"m_ItemName") == u"Torch" && named && Text(*named, u"m_ItemName") == u"Axe";
            action(u"CommandInteract");
            const bool no_place = !act();
            ScriptObject& takes = action(u"CommandInteractPickUp");
            const bool no_thing = !act();
            ScriptObject& there = Input(u"Act", 4);
            Whole(takes, u"m_AttachmentIndex") = 2, Yes(takes, u"m_KeepInHandRequired") = true;
            ScriptObject* const taken = press({ &there });
            action(u"CommandInteract");
            ScriptObject* const used = press({ &there });
            const bool interacts = IsA(taken, u"SHGameAI.SHAICommandPickUp") && In(*taken, u"m_Interaction") == In(there, u"m_InteractionAgent") && Whole(*taken, u"m_AttachmentIndex") == 2 && Yes(*taken, u"m_KeepInHandRequired") && used && In(*used, u"m_Interaction") == In(there, u"m_InteractionAgent");
            ScriptObject& plain = action(u"CommandSimple");
            const bool empty = !act();
            In(plain, u"m_Command") = &wait;
            Expect(equips && no_place && no_thing && interacts && empty && IsA(act(), u"SHGameAI.SHAICommandWait"), "other actions");

            // With things
            ScriptObject &kind = Make(u"SHGameAI.AIActorTypeItemID"), &axe = Make(u"SHGame.SHInventory_Weapon"), &torch = Make(u"SHGame.SHInventory_Weapon");
            Text(kind, u"m_ItemID") = u"Axe";
            for (ScriptObject* thing : { &axe, &torch })
                In(*thing, u"m_Definition") = &Make(u"SHGame.SHInventoryDef"), Inside(machine, *In(*thing, u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID") = thing == &axe ? u"Axe" : u"Torch", More(*bag, u"m_Slots").Get<ScriptObject*>(u"m_Item") = thing, Agent(thing, u"SHGameAI.AIAgentActor");
            const auto with = [&](const char16_t* what, ScriptObject& type) {
                ScriptObject& does_it = action(what);
                In(does_it, u"m_ItemType") = &type, Byte(does_it, u"m_ItemPlacement") = 3, Whole(does_it, u"m_NewAttachmentIndex") = 1;
                if (std::u16string(what) == u"SwapItems")
                    Yes(does_it, u"m_HideItem") = true;
                ScriptObject* const command = act();
                return command ? In(*command, u"m_PawnAction") : nullptr;
            };
            ScriptObject *const on = with(u"EquipItem", kind), *const away = with(u"LooseItem", kind), *const swap = with(u"SwapItems", kind);
            const bool things = on && Text(*on, u"m_ItemName") == u"Axe" && Whole(*on, u"m_AttachIndex") == 1 && away && Text(*away, u"m_ItemID") == u"Axe" && swap && Text(*swap, u"m_ItemID") == u"Axe" && Whole(*swap, u"m_AttachIndex") == 1 && Yes(*swap, u"m_Hide");
            Expect(things && !with(u"EquipItem", Make(u"SHGameAI.AIActorTypeWhatever")) && !with(u"EquipItem", Make(u"SHGameAI.AIActorTypeItemID")), "things of the one kind that is meant");
            In(custom, u"m_Action") = &Make(u"SHGameAI.SHAIPlayerAction");
            const bool what = Refused([&] { act(); }, "what the player does with");
            table(nullptr, { &Make(u"SHGameAI.SHAIPlayerInputAndAction") });
            Expect(what && Refused([&] { act(); }, "the input of"), "other lines are not there yet");
        }

        void Finishing()
        {
            ScriptObject &ends = Behaviour(u"PlayerScriptedInputFinish"), &data = Make(u"SHGameAI.SHAIScriptedInputFinishData"), &other = Agent(info), &friend_of = Agent(murphy), &sets = Make(u"Engine.AnimSet");
            Of<ScriptName>(data, u"m_AnimationName") = Name(u"Falls"), Of<ScriptName>(data, u"m_AnimationIdleName") = Name(u"Lies"), Put(data, u"m_AnimSets", { &sets }), Put(data, u"m_OtherActors", { &friend_of }), In(data, u"m_Instigator") = &other;
            Ask(&data), Begin(ends), GoOn(ends);
            ScriptObject* const plays = OneGiven();
            const Members how = Inside(machine, plays ? *plays : Default(u"SHGameAI.SHAICommandScriptedInput"), u"m_AnimationInfo");
            const bool shows = IsA(plays, u"SHGameAI.SHAICommandScriptedInput") && Of<ScriptName>(*plays, u"m_AnimID") == Name(u"Falls") && how.Get<ScriptName>(u"m_AnimationIdle") == Name(u"Lies") && At(*plays, u"m_AnimSets", 0) == &sets && At(*plays, u"m_OtherActors", 0) == &friend_of;
            const bool asks = RulesAsked().first == kAsBefore && GoOn(ends) == kGoesOn && Given().empty();
            Byte(*plays, u"m_Status") = kDone;
            Expect(shows && asks && GoOn(ends) == kEnds && Told(OneGiven()) == u"Finished" && !KeptInMind(machine, state, *memory, Name(u"AI_ScriptedInput")) && RulesAsked().first == kAsBefore, "an animation at the end");
            Yes(data, u"m_DoNotFinish") = true, Ask(&data), Begin(ends), GoOn(ends);
            const bool pressed = RulesAsked().first == kPressed;
            Byte(*OneGiven(), u"m_Status") = kDone;
            const bool stays = GoOn(ends) == kGoesOn && Told(OneGiven()) == u"Finished" && GoOn(ends) == kGoesOn && Given().empty();
            Yes(data, u"m_Kill") = Yes(data, u"m_DoNotStartRagdoll") = true, Begin(ends), GoOn(ends);
            ScriptObject *const command = OneGiven(), *const dies = IsA(command, u"SHGameAI.SHAICommandPawnAction") ? In(*command, u"m_PawnAction") : nullptr;
            const Members harm = Inside(machine, dies ? *dies : Default(u"SHGame.PawnActionDamage"), u"m_PawnDamageInfo");
            Expect(pressed && stays && dies && Yes(*dies, u"bKill") && harm.Get<int32_t>(u"m_Damage") == 10000 && harm.Get<bool>(u"m_DoNotStartRagdoll") && harm.Get<ScriptName>(u"m_Animation") == Name(u"Falls") && harm.Get<ScriptObject*>(u"m_AnimSet") == &sets, "one that stays, or death");
        }

        void Forcing()
        {
            ScriptObject &forces = Behaviour(u"PlayerScriptedInputForce"), &data = Make(u"SHGameAI.SHAIScriptedInputForceData"), &rule = Rule(), &cancel = Rule(), &hint = Rule(), &other = Agent(info);
            Real(data, u"m_MinimalPressPerSecondToGainMaximalSpeed") = 5, Real(data, u"m_TimeToDecreaseToMinimalSpeed") = 2, Real(data, u"m_MaximalSpeed") = 10, Real(data, u"m_InitialSpeed") = 3, In(data, u"m_SequenceRule") = &rule, In(data, u"m_CancelRule") = &cancel;
            Of<ScriptName>(data, u"m_AnimationName") = Name(u"Pulls"), Of<ScriptName>(data, u"m_IdleAnimationNameProgress1") = Name(u"Holds"), Put(data, u"m_OnlyHintRules", { &hint, nullptr }), In(data, u"m_Instigator") = &other, Put(data, u"m_OtherActors", { &other });
            Ask(&data), Begin(forces), GoOn(forces);
            Objects all = Given();
            ScriptObject *const pose = Of(all, u"SHGameAI.SHAICommandBlendStart"), *shown = Of(all, u"SHGameAI.SHAICommandProgress");
            const auto rules = RulesAsked();
            const bool begins = all.size() == 2 && pose && shown && Of<ScriptName>(*pose, u"m_Pose0") == Name(u"Pulls") && Of<ScriptName>(*pose, u"m_IdleProgress1") == Name(u"Holds") && Byte(*pose, u"m_ProgressType") == 2 && At(*pose, u"m_OtherActors", 0) == &other;
            Expect(begins && rules.first == kThese && rules.second == Objects{ &rule, &cancel, &hint } && Real(*shown, u"m_Progress") == 0 && GoOn(forces) == kGoesOn && Given().empty(), "one button again and again");
            const auto next = [&](uint8_t pressed) {
                Byte(rule, u"Result") = pressed, Byte(*shown, u"m_Status") = kDone, GoOn(forces), all = Given();
                ScriptObject* const progress = Of(all, u"SHGameAI.SHAICommandProgress");
                shown = progress ? progress : shown;
                return Real(forces, u"m_Progress");
            };
            const bool more = Near(next(kJustNow), 1.5f) && RulesAsked().first == kOnce && Real(*shown, u"m_Progress") == 1.5f, less = Near(next(kNothing), 1) && RulesAsked().first == kNone, wrong = Near(next(kWrong), 0.5f) && RulesAsked().first == kOnce;
            Byte(*pose, u"m_Status") = kFailed;
            const bool anew = Near(next(kNothing), 3);
            ScriptObject* const second = Of(all, u"SHGameAI.SHAICommandBlendStart");
            Real(data, u"m_InitialSpeed") = 0, Byte(*second, u"m_Status") = kFailed;
            const bool stopped = Near(next(kNothing), 0) && all.empty();
            Expect(more && less && wrong && anew && second && stopped, "faster when pressed, slower when not");

            const auto again = [&] {
                Ask(&data), Begin(forces), RulesAsked(), Byte(rule, u"Result") = Byte(cancel, u"Result") = kNothing, GoOn(forces), all = Given();
                shown = Of(all, u"SHGameAI.SHAICommandProgress");
                return Of(all, u"SHGameAI.SHAICommandBlendStart");
            };
            Byte(*again(), u"m_Status") = kDone, RulesAsked(), GoOn(forces);
            const bool well = Told(OneGiven()) == u"Success" && RulesAsked().first == kPressed && GoOn(forces) == kGoesOn && Given().empty();
            Real(data, u"m_MaximalTimeToTriggerFail") = 5;
            ScriptObject* const late = again();
            Time(16), RulesAsked(), GoOn(forces);
            const bool fails = Yes(forces, u"m_ContestFailed") && RulesAsked().first == kPressed && !Yes(forces, u"m_ProcessingFinished");
            Byte(*late, u"m_Status") = kFailed, GoOn(forces);
            const bool told = Told(OneGiven()) == u"Fail" && Yes(forces, u"m_ProcessingFinished");
            Time(10), Yes(data, u"m_AllowFailOrCancelFromMiddle") = true, again(), Byte(cancel, u"Result") = kJustNow, GoOn(forces), Given(), GoOn(forces);
            Expect(well && fails && told && Told(OneGiven()) == u"Fail", "done, too late, or given up");
        }

        void Searching()
        {
            ScriptObject &looks = Behaviour(u"PlayerScriptedInputSearchingInRadius"), &data = Make(u"SHGameAI.SHAIScriptedInputSearchingInRadiusData"), &rule = Rule(), &wave = Make(u"Engine.ForceFeedbackWaveform"), &other = Agent(info);
            In(looks, u"m_VibrationWaveform") = &wave, In(data, u"m_SequenceRule") = &rule, In(data, u"m_Instigator") = &other, Real(data, u"m_RandomPointMinimalRange") = Real(data, u"m_RandomPointMaximalRange") = 1, Real(data, u"m_MaximalProgressDeltaPerSecond") = 5;
            Of<ScriptName>(data, u"m_AliasUp") = Name(u"Up"), Text(looks, u"m_CommandUp") = u"GBA_Up", Of<ScriptName>(data, u"m_AnimationName2") = Name(u"Far"), Real(data, u"m_MaximaToleranceForSuccessfullUsage") = 0.2f;
            const auto place = [&](float at, uint8_t left, float seconds) {
                const Members one = More(data, u"m_ForceFeedback"), how = one.Inside(u"m_Setting");
                one.Get<float>(u"m_Progress") = at, how.Get<uint8_t>(u"LeftAmplitude") = left, how.Get<uint8_t>(u"RightAmplitude") = uint8_t(left / 2), how.Get<uint8_t>(u"LeftFunction") = 1, how.Get<float>(u"Duration") = seconds;
            };
            place(0.2f, 10, 1), place(0.8f, 110, 3);
            Ask(&data), Begin(looks);
            Vector& stick = Way(*input, u"m_InputMoveLocal");
            stick = {}, GoOn(looks);
            const Vector point = Way(looks, u"m_ChosenPoint");
            Objects all = Given();
            ScriptObject *const pose = Of(all, u"SHGameAI.SHAICommandBlendStart"), *shown = Of(all, u"SHGameAI.SHAICommandProgress"), *shakes = Of(all, u"OurGameAI.AICommandParallel");
            const Objects asked = Asked();
            const Members key = InList(machine, asked.empty() ? data : *asked[0], u"m_CustomBinding", List(asked.empty() ? data : *asked[0], u"m_CustomBinding"), 0);
            const bool begins = pose && Of<ScriptName>(*pose, u"m_Pose1") == Name(u"Far") && Near(point.x * point.x + point.y * point.y, 1) && shown && Real(*shown, u"m_Progress") < 1e-5f && Count(*asked[0], u"m_CustomBinding") >= 4 && key.Get<ScriptName>(u"Name") == Name(u"Up") && key.Get<std::u16string>(u"Command") == u"GBA_Up";
            const auto sample = [&] { return InList(machine, wave, u"Samples", List(wave, u"Samples"), 0); };
            const std::vector<ScriptObject*> parts = shakes ? PartsOf(*shakes) : Objects{};
            const bool weak = parts.size() == 2 && Near(Real(*parts[0], u"m_WaitTime"), 0.9f) && In(*parts[1], u"m_WaveForm") == &wave && sample().Get<uint8_t>(u"LeftAmplitude") == 10 && sample().Get<uint8_t>(u"LeftFunction") == 1;
            Expect(begins && weak && GoOn(looks) == kGoesOn && Given().empty(), "looking for the right place with the stick");
            const auto next = [&] {
                Byte(*shown, u"m_Status") = kDone;
                if (shakes)
                    Byte(*shakes, u"m_Status") = kDone;
                GoOn(looks), all = Given(), shown = Of(all, u"SHGameAI.SHAICommandProgress"), shakes = Of(all, u"OurGameAI.AICommandParallel");
                return Real(looks, u"m_Progress");
            };
            stick = point;
            const bool nearer = Near(next(), 0.5f) && sample().Get<uint8_t>(u"LeftAmplitude") >= 59 && sample().Get<uint8_t>(u"LeftAmplitude") <= 60 && Near(sample().Get<float>(u"Duration"), 2);
            const bool there = Near(next(), 1) && sample().Get<uint8_t>(u"LeftAmplitude") == 110;
            stick = {};
            const bool away = Near(next(), 0);
            Byte(rule, u"Result") = kJustNow, GoOn(looks);
            const bool wrong = Told(OneGiven()) == u"Fail" && RulesAsked().first == kPressed && GoOn(looks) == kGoesOn && Given().empty();
            Byte(rule, u"Result") = kNothing, Begin(looks), stick = {}, GoOn(looks), stick = Way(looks, u"m_ChosenPoint"), GoOn(looks), Given(), Byte(rule, u"Result") = kJustNow, GoOn(looks);
            Expect(nearer && there && away && wrong && Told(OneGiven()) == u"Success", "the nearer, the more it shakes");
        }

        void Sequence()
        {
            ScriptObject &follows = Behaviour(u"PlayerScriptedInputSequence"), &data = Make(u"SHGameAI.SHAIScriptedInputSequenceData"), &first = Rule(), &second = Rule(), &other = Agent(info);
            Put(data, u"m_SequenceRules", { &first, &second }), In(data, u"m_Instigator") = &other, Real(data, u"m_MaximalTimeToTriggerFail") = 3;
            const auto again = [&] { Ask(&data), Byte(first, u"Result") = Byte(second, u"Result") = kNothing, Time(10), Begin(follows), GoOn(follows); };
            again();
            const auto rules = RulesAsked();
            const bool waits = rules.first == kThese && rules.second == Objects{ &first, &second } && Given().empty() && !Yes(follows, u"m_ProcessingFinished");
            Byte(second, u"Result") = kJustNow, GoOn(follows);
            const bool well = Told(OneGiven()) == u"Rule 1 Success" && RulesAsked().first == kPressed && GoOn(follows) == kGoesOn && Given().empty();
            again(), Byte(first, u"Result") = kWrong, GoOn(follows);
            const bool wrong = Told(OneGiven()) == u"Rule 0 Fail";
            again(), Time(14), GoOn(follows);
            const bool late = Told(OneGiven()) == u"Rule 0 Fail";
            Of<ScriptName>(data, u"m_AnimationName") = Name(u"Climbs"), again();
            ScriptObject* const plays = OneGiven();
            const bool shows = IsA(plays, u"SHGameAI.SHAICommandScriptedInput") && Yes(*plays, u"m_DoNotFinish");
            Byte(*plays, u"m_Status") = kDone, GoOn(follows);
            Expect(waits && well && wrong && late && shows && Told(OneGiven()) == u"Rule 0 Fail", "several buttons");
        }

        // The commands for two bodies in a request
        Objects Together(ScriptObject* command, const Objects& whom)
        {
            Objects commands, who;
            if (IsA(command, u"SHGameAI.SHAICommandRequest"))
            {
                const Members all = Inside(machine, *In(*command, u"m_ServiceRequest"), u"m_Commands");
                for (int32_t i = 0; i < all.Get<ScriptArray>(u"m_Commands").count; i++)
                {
                    const Members one = all.InList(u"m_Commands", i);
                    who.push_back(one.Get<ScriptObject*>(u"m_Target")), commands.push_back(one.Inside(u"m_Command").Get<ScriptObject*>(u"m_AICommand"));
                }
            }
            return who == whom ? commands : Objects{};
        }

        void Screamer()
        {
            ScriptObject &fights = Behaviour(u"PlayerCombatScreamer2"), &rule = Rule(), &enemy = Agent(&Person(u"SHGame.SHPawn"));
            In(*now, u"m_CloseCombatEnemy") = &enemy, In(fights, u"m_SequenceRule") = &rule, In(*info, u"Game") = nullptr;
            Real(fights, u"m_MinimalPressPerSecondToGainMaximalSpeed") = 5, Real(fights, u"m_TimeToDecreaseToMinimalSpeed") = 2, Real(fights, u"m_MaximalSpeed") = 10, Real(fights, u"m_InitialSpeed") = 4, Real(fights, u"m_InitialFlipSpeed") = 5;
            Real(fights, u"m_FlipSpeedWillBeIncreasedToMaximalIn") = 100, Real(fights, u"m_MinimalSpeedToWin") = 5, Real(fights, u"m_WinSpeedInterval") = 2, Begin(fights);
            const auto rules = RulesAsked();
            const Objects both{ &enemy, me };
            GoOn(fights);
            ScriptObject* command = OneGiven();
            Objects parts = Together(command, both);
            const bool begins = rules.first == kThese && rules.second == Objects{ &rule } && parts.size() == 2 && Near(Real(*parts[0], u"m_Progress"), 3.5f) && Whole(*parts[1], u"m_Phase") == 1;
            Byte(*command, u"m_Status") = kDone, Byte(rule, u"Result") = kJustNow, GoOn(fights), command = OneGiven(), parts = Together(command, both);
            Expect(begins && parts.size() == 2 && Near(Real(*parts[1], u"m_Progress"), 5) && RulesAsked().first == kOnce, "a screamer that holds the player");
            const auto harm = [&](int32_t much) {
                ScriptObject &request = Make(u"SHGameAI.SHAIServiceRequestDamage"), &how = Make(u"SHGameAI.SHAIDamageInfo");
                In(request, u"m_DamageInfo") = &how, Inside(machine, how, u"m_PawnDamageInfo").Get<int32_t>(u"m_Damage") = much, Put(*input, u"m_OtherRequests", { info, &request });
            };
            harm(20), GoOn(fights);
            ScriptObject* const hurts = OneGiven();
            const bool hurt = IsA(hurts, u"SHGameAI.SHAICommandDamage") && In(*hurts, u"m_DamageInfo") == In(*At(*input, u"m_OtherRequests", 1), u"m_DamageInfo");
            const auto names = [&](const char16_t* his, const char16_t* mine) {
                command = OneGiven(), parts = Together(command, both);
                return parts.size() == 2 && Of<ScriptName>(*parts[0], u"m_AnimID") == Name(his) && Of<ScriptName>(*parts[1], u"m_AnimID") == Name(mine) && Yes(fights, u"m_CombatEnded");
            };
            harm(100), GoOn(fights);
            const bool dies = names(u"CloseCombatEndWinner", u"CloseCombatEndLooser");
            const bool waits = GoOn(fights) == kGoesOn;
            Byte(*command, u"m_Status") = kDone;
            const bool ends = GoOn(fights) == kEnds;
            Asked(), Real(fights, u"m_InitialSpeed") = 9, Begin(fights), Given(), Asked(), Time(13), GoOn(fights);
            Objects all = Given();
            Expect(hurt && dies && waits && ends && all.size() == 2 && Yes(fights, u"m_CombatEnded") && Together(all[1], both).size() == 2 && Of<ScriptName>(*Together(all[1], both)[1], u"m_AnimID") == Name(u"CloseCombatEndWinner"), "lost, or won after a while");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Contest, &Test::Buttons, &Test::Tables, &Test::Finishing, &Test::Forcing, &Test::Searching, &Test::Sequence, &Test::Screamer })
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
