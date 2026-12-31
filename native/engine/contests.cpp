// Contests with an enemy: whoever plays presses a button again and again (SHGameAI.SHAIBehaviourPlayerContest). How well that goes is a number
// that functions change into others. Conditions decide with those who wins, and an animation shows how far it is.

#include "behaviour_parts.h"
#include "conditions.h"
#include "mind_body.h"
#include "scalar_math.h"

#include <algorithm>

namespace Native::Behaviours
{
    // Function 336 of what makes a number of another one
    float Converted(ScriptMachine& m, ScriptObject& by, float value)
    {
        if (IsJust(m, by, u"SHGameAI.AIUtilFunctionAccumulate")) // 82CB84C0
        {
            float& sum = Field<float>(m, by, u"m_AccumulatedSum");
            const float now = sum + value, least = Field<float>(m, by, u"m_AccumulatedSumMinimum"), most = Field<float>(m, by, u"m_AccumulatedSummaximum");
            return sum = now < least ? least : now < most ? now : most;
        }
        if (IsJust(m, by, u"SHGameAI.AIUtilFunctionApplyDeltaTime")) // 82CB8520
            return Field<float>(m, The(m, Mind{ m, by }.Find(u"State", u"OurGameAI.AIServiceState")), u"m_DeltaTime") * value;
        if (IsJust(m, by, u"SHGameAI.AIUtilFunctionCurve")) // 82CB8560
            return AlongCurve(Inside(m, by, u"m_Curve"), value);
        throw NotWritten("a function of " + NameOf(m, by));
    }

    float ConvertedBy(const Behaviour& b, const char16_t* list, float value)
    {
        b.Each(list, [&](ScriptObject& one) { value = Converted(b.m, one, value); });
        return value;
    }

    namespace
    {
        uint8_t BeginSum(const Behaviour& b) // 82CB8508
        {
            b.Of<float>(u"m_AccumulatedSum") = b.Of<float>(u"m_AccumulatedSumInit");
            return kGoesOn;
        }

        // ---- How well it goes: pressing one button again and again ----

        float Within(float value, float least, float most) { return value < least ? least : value < most ? value : most; }
        float Intensity(const Behaviour& b, ScriptObject& contest) // function 336
        {
            if (!IsJust(b.m, contest, u"SHGameAI.SHAIBehaviourPlayerContestTypeRepeatedPressing") && !IsJust(b.m, contest, u"SHGameAI.SHAIBehaviourPlayerContestTypeTurning")) // 831F0B40, 82CC6B28
                throw NotWritten("how well another kind of contest goes");
            return Field<float>(b.m, contest, u"m_IntensityActual");
        }
        void Approach(const Behaviour& b, float seconds, float least, float most)
        {
            const float ideal = b.Of<float>(u"m_IntensityIdeal"), quick = b.Of<float>(u"m_MaximalIntensityDeltaPerSecond");
            float& actual = b.Of<float>(u"m_IntensityActual");
            if (actual < ideal)
                actual = Within(MulAdd(quick, seconds, actual), least, ideal);
            else if (actual > ideal)
                actual = Within(LessMul(quick, seconds, actual), ideal, most);
        }
        uint8_t BeginPressing(const Behaviour& b) // 82CC65A8
        {
            b.Of<float>(u"m_IntensityActual") = b.Of<float>(u"m_IntensityIdeal") = b.Of<float>(u"m_IntensityInitial");
            return kGoesOn;
        }
        void PressOn(const Behaviour& b) // 82CC65C0
        {
            constexpr uint8_t kJustNow = 3; // Result of a rule
            ScriptMachine& m = b.m;
            ScriptObject& film = Needed(m, b.self, u"m_Animation");
            float& ideal = b.Of<float>(u"m_IntensityIdeal");
            if (Field<bool>(m, film, u"m_Winner"))
                ideal = b.Of<float>(u"m_IntensityCorrectInput") + ideal;
            else if (!Field<bool>(m, film, u"m_Canceled") && !Field<bool>(m, film, u"m_Looser") && Field<uint8_t>(m, Needed(m, b.self, u"m_SequenceRule"), u"Result") == kJustNow)
            {
                ideal = b.Of<float>(u"m_IntensityCorrectInput") + ideal;
                b.Ask(b.NewRules(Behaviour::kOnce));
            }
            const float seconds = Field<float>(m, b.State(), u"m_DeltaTime"), least = b.Of<float>(u"m_IntensityMinimal"), most = b.Of<float>(u"m_IntensityMaximal");
            ideal = Within(MulAdd(b.Of<float>(u"m_IntensityConstantPerSecond"), seconds, ideal), least, most);
            Approach(b, seconds, least, most);
        }

        // ---- Turning a stick round and round ----

        uint8_t BeginTurning(const Behaviour& b) // 82CC6740
        {
            b.Of<float>(u"m_IntensityActual") = b.Of<float>(u"m_IntensityIdeal") = b.Of<float>(u"m_IntensityInitial");
            b.Of<Vector>(u"m_LastDirection") = {};
            if (float& turns = b.Of<float>(u"m_TurnsPerSecondToGainMaximalSpeed"); !(turns > 0.0f))
                turns = 1.0f;
            return kGoesOn;
        }
        void TurnOn(const Behaviour& b) // 82CC67C0
        {
            ScriptMachine& m = b.m;
            const float seconds = Field<float>(m, b.mind.State(), u"m_DeltaTime"), least = b.Of<float>(u"m_IntensityMinimal"), most = b.Of<float>(u"m_IntensityMaximal");
            ScriptObject& film = Needed(m, b.self, u"m_Animation");
            float& ideal = b.Of<float>(u"m_IntensityIdeal");
            Vector& last = b.Of<Vector>(u"m_LastDirection");
            if (Field<bool>(m, film, u"m_Winner"))
                ideal = most;
            else if (Field<bool>(m, film, u"m_Canceled") || Field<bool>(m, film, u"m_Looser"))
                ideal = least;
            else
            {
                const auto stick = [&](const char16_t* rule) {
                    ScriptObject* const one = m.Use(b.Of<ScriptObject*>(rule));
                    return one ? Field<float>(m, *one, u"Value") : 0.0f;
                };
                ideal = 0.0f;
                const float x = stick(u"m_RuleHorizontal"), y = stick(u"m_RuleVertical"), dead = b.Of<float>(u"m_MinimalDistanceFromCentreToRead"), squares = MulAdd(y, y, x * x);
                if (squares > dead * dead)
                {
                    Vector now{ x, y, 0.0f };
                    if (squares < 1.0e-8f)
                        now = {};
                    else if (squares != 1.0f)
                    {
                        const float by = float(1.0 / std::sqrt(double(squares)));
                        now = { by * x, y * by, by * 0.0f };
                    }
                    if (MulAdd(last.z, last.z, MulAdd(last.x, last.x, last.y * last.y)) > 0.0f && seconds > 0.0f)
                    {
                        const bool forward = (MulAdd(now.z, 0.0f, MulAdd(last.x, now.y, -last.y * now.x)) > 0.0f) != b.Of<bool>(u"m_FlipSides");
                        const float straight = MulAdd(now.z, last.z, MulAdd(last.x, now.x, last.y * now.y));
                        const float angle = float(Acos(double(straight < -1.0f ? -1.0f : straight < 1.0f ? straight : 1.0f))); // 82343DD8
                        ideal = float(double(angle) / (double(seconds * 2.0f) * 3.141592653589793)) / b.Of<float>(u"m_TurnsPerSecondToGainMaximalSpeed");
                        if (!forward)
                            ideal = -ideal;
                    }
                    last = now;
                }
                else
                    last = {};
            }
            ideal = Within(ideal, least, most);
            Approach(b, seconds, least, most);
        }

        // ---- What decides ----

        bool Decides(const Behaviour& b, ScriptObject& condition) // function 336 as m_Negated wants it
        {
            enum Operation : uint8_t { kLess, kAtMost, kSame, kAtLeast, kMore }; // m_Operation. 82D03BC0
            ScriptMachine& m = b.m;
            bool holds = false;
            if (IsJust(m, condition, u"SHGameAI.SHAIBehaviourPlayerContestConditionActualIntensity")) // 82CC60C8
            {
                if (Status(m, Needed(m, condition, u"m_Contest")) >= kGoesOn)
                {
                    const float now = Field<float>(m, condition, u"m_ActualValue"), wanted = Field<float>(m, condition, u"m_DesiredValue");
                    switch (Field<uint8_t>(m, condition, u"m_Operation"))
                    {
                    case kLess: holds = now < wanted; break;
                    case kAtMost: holds = now <= wanted; break;
                    case kSame: holds = now == wanted; break;
                    case kAtLeast: holds = now >= wanted; break;
                    case kMore: holds = now > wanted; break;
                    }
                }
            }
            else if (IsJust(m, condition, u"SHGameAI.SHAIBehaviourPlayerContestConditionAIState")) // 82CC6268
            {
                ScriptObject* const asked = m.Use(Field<ScriptObject*>(m, condition, u"m_State"));
                holds = asked && HoldsAsWanted(m, b.state, *asked);
            }
            else if (IsJust(m, condition, u"SHGameAI.SHAIBehaviourPlayerContestConditionTimeExpired")) // 82CC6550
                holds = Field<float>(m, condition, u"m_Started") + Field<float>(m, condition, u"m_ExpirationTime") < b.Now();
            else if (IsJust(m, condition, u"SHGameAI.SHAIBehaviourPlayerContestConditionClause")) // 82CC63E8
            {
                constexpr uint8_t kAny = 1; // m_Operation
                const ScriptArray& all = Field<ScriptArray>(m, condition, u"m_Conditions");
                const bool any = Field<uint8_t>(m, condition, u"m_Operation") == kAny;
                holds = !any;
                for (int32_t i = 0; i < all.count && holds != any; i++)
                    holds = Decides(b, The(m, At(all, i)));
            }
            else if (IsJust(m, condition, u"SHGameAI.SHAIBehaviourPlayerContestConditionButtonPressed")) // 82BAC420
                holds = Field<bool>(m, condition, u"m_Fulfilled");
            else if (IsJust(m, condition, u"SHGameAI.SHAIBehaviourPlayerContestConditionContestOrAnimationStarted")) // 82CC6540
                holds = Field<bool>(m, Needed(m, condition, u"m_Animation"), u"m_InInitialPosition");
            else if (IsJust(m, condition, u"SHGameAI.SHAIBehaviourPlayerContestConditionContestOrAnimationEnded")) // 82CC6528
                holds = Status(m, Needed(m, condition, u"m_Contest")) == kGone;
            else
                throw NotWritten("whether " + NameOf(m, condition) + " holds");
            return holds != Field<bool>(m, condition, u"m_Negated");
        }
        bool AllDecide(const Behaviour& b, const char16_t* list) // 82CC4568. None at all decides nothing
        {
            const ScriptArray& all = b.Of<ScriptArray>(list);
            for (int32_t i = 0; i < all.count; i++)
                if (!Decides(b, The(b.m, At(all, i))))
                    return false;
            return all.count > 0;
        }
        uint8_t BeginAsking(const Behaviour& b) // 82CC6180
        {
            Status(b.m, b.self) = kGoesOn;
            if (ScriptObject* const asked = b.m.Use(b.Of<ScriptObject*>(u"m_State")))
                b.Begin(*asked);
            return kGoesOn;
        }
        void AskOn(const Behaviour& b) // 82CC61D8
        {
            if (ScriptObject* const asked = b.m.Use(b.Of<ScriptObject*>(u"m_State")))
                ReplaceSettings(b.m, *asked), GoOnThinking(b.m, b.state, *asked);
        }

        // ---- How it looks ----

        constexpr const char16_t* kResults[] = { u"m_Winner", u"m_Looser", u"m_Canceled" };
        bool IsDecided(const Behaviour& b, ScriptObject& film)
        {
            return std::ranges::any_of(kResults, [&](const char16_t* one) { return Field<bool>(b.m, film, one); });
        }
        uint8_t BeginShowing(const Behaviour& b) // 82CC5E88
        {
            for (const char16_t* one : { u"m_Winner", u"m_Looser", u"m_Canceled", u"m_InInitialPosition" })
                b.Of<bool>(one) = false;
            b.BeginAll(u"m_IntensityToProgressConversion");
            return kGoesOn;
        }
        enum Progress : uint8_t { kBetweenTwo, kOnce, kAsFast, kAsFastAgainAndAgain }; // m_ProgressType
        ScriptObject& StartFilm(const Behaviour& b, Progress type, const char16_t* first, const char16_t* second, const char16_t* at_start, const char16_t* at_end) // 82CB0958
        {
            ScriptObject& command = MakeThought(b.m, b.state, u"SHGameAI.SHAICommandBlendStart");
            const auto name = [&](const char16_t* to, const char16_t* from) { Field<ScriptName>(b.m, command, to) = from ? b.Of<ScriptName>(from) : ScriptName{}; };
            name(u"m_Pose0", first), name(u"m_Pose1", second), name(u"m_IdleProgress0", at_start), name(u"m_IdleProgress1", at_end), name(u"m_AttachmentBone", u"m_AttachmentBone");
            const ScriptArray& others = b.Of<ScriptArray>(u"m_OtherActors");
            for (int32_t i = 0; i < others.count; i++)
                Append(b.m, command, u"m_OtherActors", At(others, i));
            Field<uint8_t>(b.m, command, u"m_ProgressType") = type, Field<uint8_t>(b.m, command, u"m_AttachmentType") = b.Of<uint8_t>(u"m_AttachmentType");
            return command;
        }
        uint8_t BeginLoop(const Behaviour& b) // 82CC5C98
        {
            BeginShowing(b), b.Give(StartFilm(b, kAsFastAgainAndAgain, u"m_AnimationName", nullptr, nullptr, nullptr));
            return kGoesOn;
        }
        uint8_t BeginBlend(const Behaviour& b) // 82CC51C0
        {
            BeginShowing(b), b.Give(StartFilm(b, kBetweenTwo, u"m_AnimationName0", u"m_AnimationName1", nullptr, nullptr));
            return kGoesOn;
        }
        float HowFar(const Behaviour& b) { return ConvertedBy(b, u"m_IntensityToProgressConversion", Intensity(b, Needed(b.m, b.self, u"m_Contest"))); }
        void ShowProgress(const Behaviour& b, float how_far)
        {
            b.HoldAndGive(u"m_ActualCommand", b.Progress(how_far, b.Of<ScriptArray>(u"m_OtherActors"), b.Of<ScriptObject*>(u"m_Instigator")));
        }
        void BlendOn(const Behaviour& b) // 82CC5D48, 82CC5268
        {
            const float how_far = HowFar(b);
            if (IsDecided(b, b.self))
                b.Ends();
            b.Of<float>(u"m_Progress") = how_far, ShowProgress(b, how_far);
        }

        // A film that runs once: it may be left before its end only if that is possible
        bool MayLeave(const Behaviour& b) { return b.Of<bool>(b.Of<bool>(u"m_Canceled") ? u"m_CancelFromMiddlePossible" : u"m_FailFromMiddlePossible"); }
        bool IsLost(const Behaviour& b) { return b.Of<bool>(u"m_Canceled") || b.Of<bool>(u"m_Looser"); }
        uint8_t BeginOnce(const Behaviour& b) // 82CC53F8
        {
            for (const char16_t* flag : { u"m_Winner", u"m_Looser", u"m_Canceled", u"m_InInitialPosition" })
                b.Of<bool>(flag) = false;
            for (const char16_t* note : { u"m_ContestStartNotification", u"m_ContestEndNotification" })
                if (const ScriptName name = b.Of<ScriptName>(note); !(name == ScriptName{}))
                    KeepInMind(b.m, b.state, b.mind.Memory(), name, nullptr);
            b.BeginAll(u"m_IntensityToProgressConversion");
            b.HoldAndGive(u"m_ControlCommand", StartFilm(b, kOnce, u"m_AnimationName0", u"m_AnimationName1", nullptr, nullptr));
            return kGoesOn;
        }
        void GoOnOnce(const Behaviour& b) // 82CC5558
        {
            if (!IsUnderWay(LookAfter(b.m, b.Place(u"m_ControlCommand"))))
                return b.Ends();
            float how_far = 0.0f;
            if (b.Of<bool>(u"m_Winner"))
                how_far = 1.0f;
            else if (!IsLost(b))
                how_far = HowFar(b);
            else if (MayLeave(b))
                b.Ends();
            b.Of<float>(u"m_Progress") = how_far, ShowProgress(b, how_far);
        }
        uint8_t BeginRun(const Behaviour& b) // 82CC58B0
        {
            BeginShowing(b);
            b.HoldAndGive(u"m_ControlCommand", StartFilm(b, kAsFast, u"m_AnimationName", nullptr, u"m_IdleAnimationNameProgress0", u"m_IdleAnimationNameProgress1"));
            return kGoesOn;
        }
        void RunOn(const Behaviour& b) // 82CC5968
        {
            const float how_far = HowFar(b);
            if (b.Of<bool>(u"m_Winner") || (b.Of<bool>(u"m_Canceled") && b.Of<bool>(u"m_CancelFromMiddlePossible")) || (b.Of<bool>(u"m_Looser") && b.Of<bool>(u"m_FailFromMiddlePossible")))
                b.Ends();
            const CommandStatus film = LookAfter(b.m, b.Place(u"m_ControlCommand"));
            if (IsUnderWay(film))
                ShowProgress(b, how_far);
            else if (film == CommandStatus::Done)
                b.Ends(), b.Of<bool>(u"m_Winner") = true;
            else if (how_far > 0.0f) // once more
            {
                b.HoldAndGive(u"m_ControlCommand", StartFilm(b, kAsFast, u"m_AnimationName", nullptr, u"m_IdleAnimationNameProgress0", u"m_IdleAnimationNameProgress1"));
                ShowProgress(b, how_far), b.Of<bool>(u"m_InInitialPosition") = false;
            }
            else
            {
                b.Of<bool>(u"m_InInitialPosition") = true;
                if ((b.Of<bool>(u"m_Canceled") && !b.Of<bool>(u"m_CancelFromMiddlePossible")) || (b.Of<bool>(u"m_Looser") && !b.Of<bool>(u"m_FailFromMiddlePossible")))
                    b.Ends();
            }
            b.Of<float>(u"m_Progress") = how_far;
        }
        void ShowOn(const Behaviour& b) // 82CC5EA8
        {
            const float how_far = HowFar(b);
            if (IsDecided(b, b.self))
                b.Ends();
            b.Of<float>(u"m_Progress") = how_far;
            if (b.Of<bool>(u"m_SendProgressCommandRequired"))
                ShowProgress(b, how_far);
        }
        bool Shows(const Behaviour& b, ScriptObject& film) // function 340
        {
            if (!IsJust(b.m, film, u"SHGameAI.SHAIBehaviourPlayerContestAnimateBlend2NonLooped"))
                return Status(b.m, film) == kGoesOn; // 82CC5160
            const auto known = [&](const char16_t* note, bool without) { // 82CC57C0: between two notes that the animation leaves in the memory
                const ScriptName name = Field<ScriptName>(b.m, film, note);
                return name == ScriptName{} ? without : KeptInMind(b.m, b.state, b.mind.Memory(), name) != nullptr;
            };
            return Status(b.m, film) == kGoesOn && known(u"m_ContestStartNotification", true) && !known(u"m_ContestEndNotification", false);
        }

        // ---- The contest ----

        constexpr const char16_t *kWins = u"m_ContestWinningCondition", *kLoses = u"m_ContestLoosingCondition", *kStops = u"m_ContestCancelCondition";
        constexpr const char16_t* kDecisions[] = { kWins, kLoses, kStops };

        uint8_t BeginContest(const Behaviour& b) // 82CC44F0
        {
            Status(b.m, b.self) = kGoesOn;
            if (b.Of<bool>(u"m_InteractionsRequired")) // 82CBCB40, 82CBCC40: all of them
            {
                constexpr uint8_t kInteractions = 27;
                ScriptObject& request = MakeThought(b.m, b.state, u"SHGameAI.SHAIServiceRequestAllowedInteractions");
                ScriptArray& all = Field<ScriptArray>(b.m, request, u"m_AllowedForcedInteractions");
                const int32_t first = all.count;
                ResizeArray(ElementOf(b.m, request, u"m_AllowedForcedInteractions"), all, first + kInteractions);
                for (uint8_t i = 0; i < kInteractions; i++)
                    reinterpret_cast<uint8_t*>(all.data)[first + i] = i;
                b.Ask(request);
            }
            b.Begin(Needed(b.m, b.self, u"m_Animation"));
            for (const char16_t* list : kDecisions)
                b.BeginAll(list);
            b.Of<bool>(u"m_ContestTimeStarted") = b.Of<bool>(u"m_ContestTimeEnded") = false;
            return kGoesOn;
        }
        void AddRulesOf(const Behaviour& b, ScriptObject& condition, ScriptObject& rules) // function 344
        {
            if (IsJust(b.m, condition, u"SHGameAI.SHAIBehaviourPlayerContestConditionButtonPressed")) // 82CC62D8
                Append(b.m, rules, u"m_Rules", Field<ScriptObject*>(b.m, condition, u"m_SequenceRule"));
            else if (IsJust(b.m, condition, u"SHGameAI.SHAIBehaviourPlayerContestConditionClause")) // 82CC64C8
                for (int32_t i = 0; i < Field<ScriptArray>(b.m, condition, u"m_Conditions").count; i++)
                    AddRulesOf(b, The(b.m, At(Field<ScriptArray>(b.m, condition, u"m_Conditions"), i)), rules);
        }
        void SetRules(const Behaviour& b) // 82CC4998: which buttons there are, and hints
        {
            ScriptObject& contest = Needed(b.m, b.self, u"m_Contest");
            ScriptObject& rules = b.NewRules(Behaviour::kThese); // 82CB18A8
            if (IsJust(b.m, contest, u"SHGameAI.SHAIBehaviourPlayerContestTypeRepeatedPressing"))
                Append(b.m, rules, u"m_Rules", Field<ScriptObject*>(b.m, contest, u"m_SequenceRule")); // 82CC6730
            else if (IsJust(b.m, contest, u"SHGameAI.SHAIBehaviourPlayerContestTypeTurning")) // 82CC6AB8
            {
                for (const char16_t* one : { u"m_RuleVertical", u"m_RuleHorizontal" })
                    if (ScriptObject* const rule = Field<ScriptObject*>(b.m, contest, one))
                        Append(b.m, rules, u"m_Rules", rule);
            }
            else
                throw NotWritten("the buttons of another kind of contest");
            for (const char16_t* list : kDecisions)
                b.Each(list, [&](ScriptObject& one) { AddRulesOf(b, one, rules); });
            const ScriptArray& hints = b.Of<ScriptArray>(u"m_OnlyHintRules");
            for (int32_t i = 0; i < hints.count; i++)
                if (ScriptObject* const hint = At(hints, i))
                    Append(b.m, rules, u"m_Rules", hint);
            b.Ask(rules);
        }
        void ContestOn(const Behaviour& b) // 82CC4608
        {
            ScriptMachine& m = b.m;
            ScriptObject& film = Needed(m, b.self, u"m_Animation");
            if (Status(m, film) == kGone)
                b.Ends();
            else
                TakeTurn(m, b.state, film);
            bool &started = b.Of<bool>(u"m_ContestTimeStarted"), &ended = b.Of<bool>(u"m_ContestTimeEnded");
            const auto tell = [&](const char16_t* what) {
                if (ScriptObject* const other = b.Of<ScriptObject*>(u"m_Instigator"))
                    b.Tell(other, what, u"NotNeeded");
            };
            if (!started)
            {
                if (!Shows(b, film))
                    return;
                started = true;
                SetRules(b);
                tell(u"Contest Started");
            }
            else if (!ended && !Shows(b, film))
            {
                ended = true;
                const bool won = Field<bool>(m, film, u"m_Winner"), stopped = Field<bool>(m, film, u"m_Canceled");
                if (!won && !stopped)
                    Field<bool>(m, film, u"m_Looser") = true;
                tell(won ? u"Contest Success" : stopped ? u"Contest Cancel" : u"Contest Fail");
            }
            TakeTurn(m, b.state, Needed(m, b.self, u"m_Contest"));
            if (ended || IsDecided(b, film))
                return;
            for (const char16_t* list : kDecisions) // 82D04810
                b.Each(list, [&](ScriptObject& one) { ReplaceSettings(m, one), GoOnThinking(m, b.state, one); });
            const char16_t* const result = AllDecide(b, kWins) ? u"m_Winner" : AllDecide(b, kStops) ? u"m_Canceled" : AllDecide(b, kLoses) ? u"m_Looser" : nullptr;
            if (result)
                Field<bool>(m, film, result) = true, b.Ask(b.NewRules(Behaviour::kAsBefore));
        }
    }

    const KindsOfThese& Contests()
    {
        static const KindsOfThese kAll = {
            { u"AIUtilFunctionAccumulate", { BeginSum, nullptr } },
            { u"AIUtilFunctionApplyDeltaTime", { nullptr, nullptr } },
            { u"AIUtilFunctionCurve", { nullptr, nullptr } },
            { u"SHAIBehaviourPlayerContest", { BeginContest, ContestOn } },
            { u"SHAIBehaviourPlayerContestTypeRepeatedPressing", { BeginPressing, PressOn } },
            { u"SHAIBehaviourPlayerContestAnimateVirtualProgress", { BeginShowing, ShowOn } },
            { u"SHAIBehaviourPlayerContestConditionActualIntensity", { [](const Behaviour& b) { // 82CC6030
                  b.BeginAll(u"m_IntensityConversion");
                  return uint8_t(kGoesOn);
              }, [](const Behaviour& b) { // 82CC6048
                  b.Of<float>(u"m_ActualValue") = ConvertedBy(b, u"m_IntensityConversion", Intensity(b, Needed(b.m, b.self, u"m_Contest")));
              } } },
            { u"SHAIBehaviourPlayerContestTypeTurning", { BeginTurning, TurnOn } },
            { u"SHAIBehaviourPlayerContestAnimateSpeedLooped", { BeginLoop, BlendOn } },
            { u"SHAIBehaviourPlayerContestAnimateBlend2Looped", { BeginBlend, BlendOn } },
            { u"SHAIBehaviourPlayerContestAnimateBlend2NonLooped", { BeginOnce, GoOnOnce } },
            { u"SHAIBehaviourPlayerContestAnimateSpeed", { BeginRun, RunOn } },
            { u"SHAIBehaviourPlayerContestConditionTimeExpired", { [](const Behaviour& b) { // 82CC9D58
                  b.Of<float>(u"m_Started") = b.Now();
                  return uint8_t(kGoesOn);
              }, nullptr } },
            { u"SHAIBehaviourPlayerContestConditionClause", { [](const Behaviour& b) { // 82CC6030
                  b.BeginAll(u"m_Conditions");
                  return uint8_t(kGoesOn);
              }, [](const Behaviour& b) { // 82CC6388
                  b.Each(u"m_Conditions", [&](ScriptObject& one) { ReplaceSettings(b.m, one), GoOnThinking(b.m, b.state, one); });
              } } },
            { u"SHAIBehaviourPlayerContestConditionButtonPressed", { nullptr, [](const Behaviour& b) { // 82CC6280
                  constexpr uint8_t kJustNow = 3; // Result of a rule
                  if (Field<uint8_t>(b.m, Needed(b.m, b.self, u"m_SequenceRule"), u"Result") == kJustNow)
                      b.Of<bool>(u"m_Fulfilled") = true;
              } } },
            { u"SHAIBehaviourPlayerContestConditionContestOrAnimationStarted", { nullptr, nullptr } },
            { u"SHAIBehaviourPlayerContestConditionContestOrAnimationEnded", { nullptr, nullptr } },
            { u"SHAIBehaviourPlayerContestConditionAIState", { BeginAsking, AskOn } },
        };
        return kAll;
    }
}
