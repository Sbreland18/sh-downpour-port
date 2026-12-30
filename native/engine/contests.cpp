// Contests with an enemy: whoever plays presses a button again and again (SHGameAI.SHAIBehaviourPlayerContest). How well that goes is a number
// that functions change into others. Conditions decide with those who wins, and an animation shows how far it is.

#include "behaviour_parts.h"
#include "conditions.h"
#include "mind_body.h"
#include "scalar_math.h"

#include <algorithm>

namespace Native::Behaviours
{
    namespace
    {
        // Function 336 of what makes a number of another one
        float Converted(const Behaviour& b, ScriptObject& by, float value)
        {
            ScriptMachine& m = b.m;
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
    }
    float ConvertedBy(const Behaviour& b, const char16_t* list, float value)
    {
        b.Each(list, [&](ScriptObject& one) { value = Converted(b, one, value); });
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
            if (!IsJust(b.m, contest, u"SHGameAI.SHAIBehaviourPlayerContestTypeRepeatedPressing")) // 831F0B40
                throw NotWritten("how well another kind of contest goes");
            return Field<float>(b.m, contest, u"m_IntensityActual");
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
            float &ideal = b.Of<float>(u"m_IntensityIdeal"), &actual = b.Of<float>(u"m_IntensityActual");
            if (Field<bool>(m, film, u"m_Winner"))
                ideal = b.Of<float>(u"m_IntensityCorrectInput") + ideal;
            else if (!Field<bool>(m, film, u"m_Canceled") && !Field<bool>(m, film, u"m_Looser") && Field<uint8_t>(m, Needed(m, b.self, u"m_SequenceRule"), u"Result") == kJustNow)
            {
                ideal = b.Of<float>(u"m_IntensityCorrectInput") + ideal;
                b.Ask(b.NewRules(Behaviour::kOnce));
            }
            const float seconds = Field<float>(m, b.State(), u"m_DeltaTime"), least = b.Of<float>(u"m_IntensityMinimal"), most = b.Of<float>(u"m_IntensityMaximal");
            ideal = Within(MulAdd(b.Of<float>(u"m_IntensityConstantPerSecond"), seconds, ideal), least, most);
            const float quick = b.Of<float>(u"m_MaximalIntensityDeltaPerSecond");
            if (actual < ideal)
                actual = Within(MulAdd(quick, seconds, actual), least, ideal);
            else if (actual > ideal)
                actual = Within(LessMul(quick, seconds, actual), ideal, most);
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
        void ShowOn(const Behaviour& b) // 82CC5EA8
        {
            const float how_far = ConvertedBy(b, u"m_IntensityToProgressConversion", Intensity(b, Needed(b.m, b.self, u"m_Contest")));
            if (IsDecided(b, b.self))
                b.Ends();
            b.Of<float>(u"m_Progress") = how_far;
            if (b.Of<bool>(u"m_SendProgressCommandRequired"))
                b.HoldAndGive(u"m_ActualCommand", b.Progress(how_far, b.Of<ScriptArray>(u"m_OtherActors"), b.Of<ScriptObject*>(u"m_Instigator")));
        }
        bool Shows(const Behaviour& b, ScriptObject& film) // function 340
        {
            if (!IsJust(b.m, film, u"SHGameAI.SHAIBehaviourPlayerContestAnimateVirtualProgress"))
                throw NotWritten("whether another kind of contest is shown");
            return Status(b.m, film) == kGoesOn; // 82CC5160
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
        void SetRules(const Behaviour& b) // 82CC4998: which button it is, and hints. These kinds of conditions have none of their own
        {
            ScriptObject& contest = Needed(b.m, b.self, u"m_Contest");
            if (!IsJust(b.m, contest, u"SHGameAI.SHAIBehaviourPlayerContestTypeRepeatedPressing"))
                throw NotWritten("the buttons of another kind of contest");
            ScriptObject& rules = b.NewRules(Behaviour::kThese); // 82CB18A8
            Append(b.m, rules, u"m_Rules", Field<ScriptObject*>(b.m, contest, u"m_SequenceRule")); // 82CC6730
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
            { u"SHAIBehaviourPlayerContestConditionAIState", { BeginAsking, AskOn } },
        };
        return kAll;
    }
}
