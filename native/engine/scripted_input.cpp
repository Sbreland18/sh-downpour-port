// What scripts ask the player to press (SHGameAI.SHAIBehaviourPlayerScriptedInput...): one button again and again, the right place with the
// stick, or several buttons one after the other. The mind's memory keeps what is asked; the character shows how far it is. And the fight
// with a screamer, which is much the same.

#include "behaviour_parts.h"
#include "conditions.h"
#include "mind_deeds.h"
#include "scalar_math.h"

#include <cmath>

namespace Native::Behaviours
{
    namespace
    {
        constexpr uint8_t kJustNow = 3; // Result of a rule; 0: nothing yet, others: wrong
        constexpr const char16_t *kSpecialAnim = u"SHGameAI.SHAICommandSpecialAnim", *kAsked = u"AI_ScriptedInput";

        float Chance(ScriptMachine& m, float low, float high) { return MulAdd(float(m.random.Next()) * (high - low), 0x1.0002p-15f, low); } // 82463C90
        float Within(float value, float least, float most) { return value < least ? least : value < most ? value : most; }

        struct Scripted
        {
            const Behaviour& b;
            ScriptMachine& m = b.m;
            ScriptObject& data = Needed(m, b.self, u"m_CurrentData");

            template <typename T> T& Of(const char16_t* name) const { return Field<T>(m, data, name); }
            const ScriptArray& Others() const { return Of<ScriptArray>(u"m_OtherActors"); }
            void Tell(const char16_t* what) const { b.Tell(Of<ScriptObject*>(u"m_Instigator"), what, u"FinishContest"); }
            uint8_t Rule(const char16_t* name) const { return Field<uint8_t>(m, Needed(m, data, name), u"Result"); }
            uint8_t RuleIfAny(const char16_t* name) const
            {
                ScriptObject* const rule = m.Use(Of<ScriptObject*>(name));
                return rule ? Field<uint8_t>(m, *rule, u"Result") : uint8_t(0);
            }
            void AskForHints(ScriptObject& rules) const
            {
                const ScriptArray& hints = Of<ScriptArray>(u"m_OnlyHintRules");
                for (int32_t i = 0; i < hints.count; i++)
                    if (ScriptObject* const hint = At(hints, i))
                        Append(m, rules, u"m_Rules", hint);
                b.Ask(rules);
            }
            ScriptObject& Play(const char16_t* name, const char16_t* idle, bool does_not_finish) const // 82CB14C8
            {
                ScriptObject& command = MakeThought(m, b.state, u"SHGameAI.SHAICommandScriptedInput");
                const Members animation = Inside(m, command, u"m_AnimationInfo");
                Field<ScriptName>(m, command, u"m_AnimID") = Of<ScriptName>(name);
                animation.Get<ScriptName>(u"m_Animation") = Of<ScriptName>(name);
                animation.Get<ScriptName>(u"m_AnimationIdle") = idle ? Of<ScriptName>(idle) : ScriptName{};
                Field<ScriptName>(m, command, u"m_Trigger") = {};
                Field<bool>(m, command, u"m_DoNotFinish") = does_not_finish;
                for (int32_t i = 0; i < Others().count; i++)
                    Append(m, command, u"m_OtherActors", At(Others(), i));
                return command;
            }
            // Between two poses: how far it is decides
            ScriptObject& Blend(const char16_t* pose0, const char16_t* pose1, const char16_t* idle0, const char16_t* idle1, uint8_t type) const // 82CB0958
            {
                ScriptObject& command = MakeThought(m, b.state, u"SHGameAI.SHAICommandBlendStart");
                const auto name = [&](const char16_t* to, const char16_t* from) { Field<ScriptName>(m, command, to) = from ? Of<ScriptName>(from) : ScriptName{}; };
                name(u"m_Pose0", pose0), name(u"m_Pose1", pose1), name(u"m_IdleProgress0", idle0), name(u"m_IdleProgress1", idle1), name(u"m_AttachmentBone", nullptr);
                for (int32_t i = 0; i < Others().count; i++)
                    Append(m, command, u"m_OtherActors", At(Others(), i));
                Field<uint8_t>(m, command, u"m_ProgressType") = type, Field<uint8_t>(m, command, u"m_AttachmentType") = 0;
                return command;
            }
        };

        // Function 356: whether something else is asked for than before
        bool AsksAnew(const Behaviour& b, const char16_t* cls)
        {
            ScriptObject* const now = As(b.m, KeptInMind(b.m, b.state, b.mind.Memory(), b.m.NameFrom(kAsked)), cls);
            ScriptObject*& data = b.Of<ScriptObject*>(u"m_CurrentData");
            const bool anew = now != data;
            data = now;
            return anew;
        }
        bool IsActing(const Behaviour& b) // looks after a copy of it
        {
            const CommandPlace own = b.Place(u"m_ActualCommand");
            HeldCommand copy(b.m, own.command, own.status);
            return IsUnderWay(LookAfter(b.m, copy.Place()));
        }
        void StopActing(const Behaviour& b)
        {
            const CommandPlace own = b.Place(u"m_ActualCommand");
            HeldCommand copy(b.m, own.command, own.status);
            GiveUp(b.m, copy.Place());
        }
        float EndOfTime(const Behaviour& b, float seconds) { return seconds > 0.0f ? b.Now() + seconds : -1.0f; }

        uint8_t BeginScripted(const Behaviour& b) // 82CC3E68
        {
            BeginCustomizable(b);
            b.Of<ScriptObject*>(u"m_CurrentData") = nullptr;
            return kGoesOn;
        }

        // ---- The end: an animation, or death ----

        void StartFinish(const Behaviour& b) // 82CC2988
        {
            if (!AsksAnew(b, u"SHGameAI.SHAIScriptedInputFinishData"))
                return;
            ScriptMachine& m = b.m;
            const Scripted s{ b };
            b.Of<bool>(u"m_ProcessingFinished") = false;
            const ScriptArray& sets = s.Of<ScriptArray>(u"m_AnimSets");
            if (s.Of<bool>(u"m_Kill"))
            {
                constexpr int32_t kDeadly = 10000;
                ScriptObject &dies = Deeds::Make(m, b.state, u"SHGame.PawnActionDamage", &b.self), &command = MakeThought(m, b.state, u"SHGameAI.SHAICommandPawnAction");
                const Members how = Inside(m, dies, u"m_PawnDamageInfo");
                for (const char16_t* flag : { u"m_DoNotStartRagdoll", u"m_DoNotUseDefaultDeathCamera" })
                    how.Get<bool>(flag) = s.Of<bool>(flag);
                how.Get<ScriptName>(u"m_Animation") = s.Of<ScriptName>(u"m_AnimationName"), how.Get<int32_t>(u"m_Damage") = kDeadly;
                if (sets.count > 0)
                    how.Get<ScriptObject*>(u"m_AnimSet") = At(sets, 0);
                Field<bool>(m, dies, u"bKill") = true;
                Field<ScriptObject*>(m, command, u"m_PawnAction") = &dies; // 82CB0018
                b.HoldAndGive(u"m_ActualCommand", command);
            }
            else
            {
                ScriptObject& command = s.Play(u"m_AnimationName", u"m_AnimationIdleName", s.Of<bool>(u"m_DoNotFinish"));
                for (int32_t i = 0; i < sets.count; i++)
                    Append(m, command, u"m_AnimSets", At(sets, i));
                b.HoldAndGive(u"m_ActualCommand", command);
            }
            b.Ask(b.NewRules(s.Of<bool>(u"m_DoNotFinish") ? Behaviour::kPressed : Behaviour::kAsBefore));
        }
        void FinishOn(const Behaviour& b) // 82CC2810
        {
            StartFinish(b);
            GoOnCustomizable(b);
            bool& finished = b.Of<bool>(u"m_ProcessingFinished");
            if (finished || IsActing(b))
                return;
            const Scripted s{ b };
            s.Tell(u"Finished");
            finished = true;
            if (s.Of<bool>(u"m_DoNotFinish"))
                return;
            KeepInMind(b.m, b.state, b.mind.Memory(), b.m.NameFrom(kAsked), nullptr);
            b.Ask(b.NewRules(Behaviour::kAsBefore));
            b.Ends();
        }

        // ---- One button again and again ----

        void BlendByForce(const Behaviour& b, const Scripted& s)
        {
            constexpr uint8_t kByProgress = 2; // m_ProgressType
            b.HoldAndGive(u"m_ControlCommand", s.Blend(u"m_AnimationName", nullptr, u"m_IdleAnimationNameProgress0", u"m_IdleAnimationNameProgress1", kByProgress));
        }
        void StartForce(const Behaviour& b) // 82CC30B0
        {
            if (!AsksAnew(b, u"SHGameAI.SHAIScriptedInputForceData"))
                return;
            const Scripted s{ b };
            const float range = s.Of<float>(u"m_MaximalSpeed") - s.Of<float>(u"m_MinimalSpeed");
            b.Of<float>(u"m_ButtonPressIncreasesProgressSpeed") = range / s.Of<float>(u"m_MinimalPressPerSecondToGainMaximalSpeed");
            b.Of<float>(u"m_ProgressDecreasePerSecond") = range / s.Of<float>(u"m_TimeToDecreaseToMinimalSpeed");
            b.Of<float>(u"m_Progress") = 0.0f;
            b.Of<float>(u"m_FinishAtThisTime") = EndOfTime(b, s.Of<float>(u"m_MaximalTimeToTriggerFail"));
            b.Of<bool>(u"m_ProcessingFinished") = b.Of<bool>(u"m_ContestFailed") = false;
            BlendByForce(b, s);
            StopActing(b);
            ScriptObject& rules = b.NewRules(Behaviour::kThese); // 82CB18A8
            Append(b.m, rules, u"m_Rules", s.Of<ScriptObject*>(u"m_SequenceRule"));
            if (ScriptObject* const cancel = s.Of<ScriptObject*>(u"m_CancelRule"))
                Append(b.m, rules, u"m_Rules", cancel);
            s.AskForHints(rules);
        }
        void ForceOn(const Behaviour& b) // 82CC2BB0
        {
            GoOnCustomizable(b);
            StartForce(b);
            bool &finished = b.Of<bool>(u"m_ProcessingFinished"), &failed = b.Of<bool>(u"m_ContestFailed");
            if (finished)
                return;
            ScriptObject& now = b.State();
            const CommandPlace control = b.Place(u"m_ControlCommand");
            const auto lasts = [&] { return IsUnderWay(LookAfter(b.m, control)); };
            if (LookAfter(b.m, control) == CommandStatus::Done)
            {
                Scripted{ b }.Tell(u"Success");
                finished = true;
                return b.Ask(b.NewRules(Behaviour::kPressed));
            }
            if (failed)
            {
                const CommandStatus status = LookAfter(b.m, control);
                if (const Scripted s{ b }; status == CommandStatus::Failed || status == CommandStatus::New || s.Of<bool>(u"m_AllowFailOrCancelFromMiddle"))
                {
                    s.Tell(u"Fail");
                    finished = true;
                    return;
                }
            }
            const Scripted s{ b };
            if (!failed)
                if (const float end = b.Of<float>(u"m_FinishAtThisTime"); (end > 0.0f && Field<float>(b.m, now, u"m_Time") > end) || s.RuleIfAny(u"m_CancelRule") == kJustNow)
                    failed = true, b.Ask(b.NewRules(Behaviour::kPressed));
            if (IsActing(b))
                return;
            float& progress = b.Of<float>(u"m_Progress");
            float speed = s.Of<float>(u"m_InitialSpeed");
            if (lasts())
                speed = LessMul(b.Of<float>(u"m_ProgressDecreasePerSecond"), Field<float>(b.m, now, u"m_DeltaTime"), progress);
            if (!failed)
            {
                const uint8_t pressed = s.Rule(u"m_SequenceRule");
                if (pressed == kJustNow)
                    speed = b.Of<float>(u"m_ButtonPressIncreasesProgressSpeed") + speed;
                if (pressed != 0 || s.RuleIfAny(u"m_CancelRule") != 0)
                    b.Ask(b.NewRules(Behaviour::kOnce));
            }
            progress = speed = Within(speed, s.Of<float>(u"m_MinimalSpeed"), s.Of<float>(u"m_MaximalSpeed"));
            if (!lasts() && !(speed > 0.0f))
                return;
            if (!lasts())
                BlendByForce(b, s);
            b.HoldAndGive(u"m_ActualCommand", b.Progress(speed, s.Others(), nullptr));
        }

        // ---- The right place with the stick ----

        void StartSearch(const Behaviour& b) // 82CC36B8
        {
            if (!AsksAnew(b, u"SHGameAI.SHAIScriptedInputSearchingInRadiusData"))
                return;
            ScriptMachine& m = b.m;
            const Scripted s{ b };
            b.Of<bool>(u"m_UsePressed") = b.Of<bool>(u"m_ProcessingFinished") = false;
            b.Of<float>(u"m_Progress") = 0.0f;
            const float angle = Chance(m, 0.0f, 0x1.921fb6p+2f), radius = Chance(m, s.Of<float>(u"m_RandomPointMinimalRange"), s.Of<float>(u"m_RandomPointMaximalRange"));
            b.Of<Vector>(u"m_ChosenPoint") = { float(Cos(double(angle))) * radius, float(Sin(double(angle))) * radius, 0.0f };
            b.Give(s.Blend(u"m_AnimationName1", u"m_AnimationName2", nullptr, nullptr, 0));
            StopActing(b);
            GiveUp(m, b.Place(u"m_VibrationCommand"));
            ScriptObject& rules = b.NewRules(Behaviour::kThese); // 82CB1940
            Append(m, rules, u"m_Rules", s.Of<ScriptObject*>(u"m_SequenceRule"));
            constexpr const char16_t* kKeys[][2] = { { u"m_AliasUp", u"m_CommandUp" }, { u"m_AliasDown", u"m_CommandDown" }, { u"m_AliasLeft", u"m_CommandLeft" }, { u"m_AliasRight", u"m_CommandRight" } };
            for (const auto& [alias, command] : kKeys)
            {
                ScriptArray& all = Field<ScriptArray>(m, rules, u"m_CustomBinding");
                InsertInArray(ElementOf(m, rules, u"m_CustomBinding"), all, all.count, 1);
                const Members key = InList(m, rules, u"m_CustomBinding", all, all.count - 1);
                key.Get<ScriptName>(u"Name") = s.Of<ScriptName>(alias), key.Get<std::u16string>(u"Command") = b.Of<std::u16string>(command);
            }
            s.AskForHints(rules);
        }
        void Vibrate(const Behaviour& b, const Scripted& s) // 82CC3A28: as strongly as the places before and after in its list say
        {
            struct Setting
            {
                uint8_t left, right, left_function, right_function;
                float seconds;
            };
            ScriptMachine& m = b.m;
            const ScriptArray& all = s.Of<ScriptArray>(u"m_ForceFeedback");
            const auto place = [&](int32_t i) { return InList(m, s.data, u"m_ForceFeedback", all, i).Get<float>(u"m_Progress"); };
            const auto setting = [&](int32_t i) {
                const Members one = InList(m, s.data, u"m_ForceFeedback", all, i).Inside(u"m_Setting");
                const auto byte = [&](const char16_t* name) { return one.Get<uint8_t>(name); };
                return Setting{ byte(u"LeftAmplitude"), byte(u"RightAmplitude"), byte(u"LeftFunction"), byte(u"RightFunction"), one.Get<float>(u"Duration") };
            };
            const float now = b.Of<float>(u"m_Progress");
            int32_t next = 0;
            while (next < all.count && place(next) < now)
                next++;
            Setting how = setting(next == 0 ? 0 : next - 1);
            if (next > 0 && next < all.count)
            {
                const Setting after = setting(next);
                const float part = (now - place(next - 1)) / (place(next) - place(next - 1)), rest = 1.0f - part;
                const auto between = [&](uint8_t from, uint8_t to) { return uint8_t(int64_t(MulAdd(float(from), rest, float(to) * part))); };
                how.left = between(how.left, after.left), how.right = between(how.right, after.right);
                how.seconds = MulAdd(rest, after.seconds, how.seconds * part); // the wrong way round
            }
            ScriptObject& wave = Needed(m, b.self, u"m_VibrationWaveform");
            Field<bool>(m, wave, u"bIsLooping") = false;
            ScriptArray& samples = Field<ScriptArray>(m, wave, u"Samples");
            ResizeArray(ElementOf(m, wave, u"Samples"), samples, 0), ResizeArray(ElementOf(m, wave, u"Samples"), samples, 1);
            const Members sample = InList(m, wave, u"Samples", samples, 0);
            sample.Get<uint8_t>(u"LeftAmplitude") = how.left, sample.Get<uint8_t>(u"RightAmplitude") = how.right;
            sample.Get<uint8_t>(u"LeftFunction") = how.left_function, sample.Get<uint8_t>(u"RightFunction") = how.right_function;
            sample.Get<float>(u"Duration") = how.seconds;

            ScriptObject &both = MakeThought(m, b.state, u"OurGameAI.AICommandParallel"), &wait = MakeThought(m, b.state, u"SHGameAI.SHAICommandWait");
            Field<uint8_t>(m, both, u"m_ParallelType") = 0;
            const HeldCommand held(m, &both);
            Field<float>(m, wait, u"m_WaitTime") = how.seconds * 0.9f; // 82CB0218
            AddCommand(m, both, wait, true);
            ScriptObject& shakes = MakeThought(m, b.state, u"SHGameAI.SHAICommandVibrate");
            Field<ScriptObject*>(m, shakes, u"m_WaveForm") = &wave;
            AddCommand(m, both, shakes, false);
            b.HoldAndGive(u"m_VibrationCommand", both);
        }
        void SearchOn(const Behaviour& b) // 82CC3330
        {
            GoOnCustomizable(b);
            StartSearch(b);
            bool& finished = b.Of<bool>(u"m_ProcessingFinished");
            if (finished)
                return;
            const Vector off = From(Field<Vector>(b.m, b.Input(), u"m_InputMoveLocal"), b.Of<Vector>(u"m_ChosenPoint"));
            const float close = Within(1.0f - std::sqrt(MulAdd(off.x, off.x, MulAdd(off.z, off.z, off.y * off.y))), 0.0f, 1.0f);
            const Scripted s{ b };
            const float quick = s.Of<float>(u"m_MaximalProgressDeltaPerSecond"), seconds = Field<float>(b.m, b.State(), u"m_DeltaTime");
            float& progress = b.Of<float>(u"m_Progress");
            progress = Within(progress < close ? MulAdd(quick, seconds, progress) : LessMul(quick, seconds, progress), 0.0f, close);
            if (s.Rule(u"m_SequenceRule") == kJustNow)
            {
                finished = true;
                s.Tell(s.Of<float>(u"m_MaximaToleranceForSuccessfullUsage") + progress > 1.0f ? u"Success" : u"Fail");
                return b.Ask(b.NewRules(Behaviour::kPressed));
            }
            if (IsActing(b))
                return;
            b.HoldAndGive(u"m_ActualCommand", b.Progress(progress, s.Others(), nullptr));
            if (!IsUnderWay(LookAfter(b.m, b.Place(u"m_VibrationCommand"))) && s.Of<ScriptArray>(u"m_ForceFeedback").count > 0)
                Vibrate(b, s);
        }

        // ---- Several buttons, one after the other ----

        void StartSequence(const Behaviour& b) // 82CC42D8
        {
            if (!AsksAnew(b, u"SHGameAI.SHAIScriptedInputSequenceData"))
                return;
            const Scripted s{ b };
            b.Of<bool>(u"m_ProcessingFinished") = false;
            b.Of<float>(u"m_FinishAtThisTime") = EndOfTime(b, s.Of<float>(u"m_MaximalTimeToTriggerFail"));
            if (s.Of<ScriptName>(u"m_AnimationName") == ScriptName{})
                StopActing(b);
            else
                b.HoldAndGive(u"m_ActualCommand", s.Play(u"m_AnimationName", nullptr, true));
            ScriptObject& rules = b.NewRules(Behaviour::kThese);
            const ScriptArray& all = s.Of<ScriptArray>(u"m_SequenceRules");
            for (int32_t i = 0; i < all.count; i++)
                Append(b.m, rules, u"m_Rules", At(all, i));
            s.AskForHints(rules);
        }
        void SequenceOn(const Behaviour& b) // 82CC3EA0
        {
            GoOnCustomizable(b);
            StartSequence(b);
            const float now = b.Now();
            bool& finished = b.Of<bool>(u"m_ProcessingFinished");
            if (finished || IsActing(b))
                return;
            const Scripted s{ b };
            const auto finish = [&](const std::u16string& how) {
                s.Tell(how.c_str());
                b.Ask(b.NewRules(Behaviour::kPressed));
                finished = true;
            };
            const ScriptArray& rules = s.Of<ScriptArray>(u"m_SequenceRules");
            for (int32_t i = 0; i < rules.count && !finished; i++)
                if (const uint8_t result = Field<uint8_t>(b.m, The(b.m, At(rules, i)), u"Result"); result != 0)
                {
                    const std::string number = std::to_string(i);
                    finish(u"Rule " + std::u16string(number.begin(), number.end()) + (result == kJustNow ? u" Success" : u" Fail"));
                }
            const CommandPlace own = b.Place(u"m_ActualCommand");
            HeldCommand copy(b.m, own.command, own.status);
            const float end = b.Of<float>(u"m_FinishAtThisTime");
            if ((LookAfter(b.m, copy.Place()) == CommandStatus::Done || (end > 0.0f && now > end)) && !finished)
                finish(u"Rule 0 Fail");
        }

        // ---- A screamer that holds the player ----

        uint8_t BeginScreamer(const Behaviour& b) // 82CBCD68
        {
            BeginCustomizable(b);
            ScriptObject& rules = b.NewRules(Behaviour::kThese);
            Append(b.m, rules, u"m_Rules", b.Of<ScriptObject*>(u"m_SequenceRule"));
            b.Ask(rules);
            const float range = b.Of<float>(u"m_MaximalSpeed") - b.Of<float>(u"m_MinimalSpeed");
            b.Of<float>(u"m_Progress") = b.Of<float>(u"m_InitialSpeed");
            b.Of<float>(u"m_ButtonPressIncreasesProgressSpeed") = range / b.Of<float>(u"m_MinimalPressPerSecondToGainMaximalSpeed");
            b.Of<float>(u"m_ProgressDecreasePerSecond") = range / b.Of<float>(u"m_TimeToDecreaseToMinimalSpeed");
            b.Of<float>(u"m_WiningSpeedSince") = b.Now();
            b.Of<float>(u"m_ActualFlipSpeed") = b.Of<float>(u"m_InitialFlipSpeed");
            b.Of<bool>(u"m_CombatEnded") = false;
            return kGoesOn;
        }

        // Two bodies do something together: a request with a command for each of them, and a command that is this request
        struct Together
        {
            const Behaviour& b;
            ScriptObject& request = MakeThought(b.m, b.state, u"SHGameAI.SHAIServiceRequestSynchronizedCommands"); // 82D03990

            void Add(ScriptObject* who, ScriptObject& command) const // 82CA3DB0
            {
                const Members all = Inside(b.m, request, u"m_Commands");
                ScriptArray& list = all.Get<ScriptArray>(u"m_Commands");
                InsertInArray(all.ElementOf(u"m_Commands"), list, list.count, 1);
                const Members one = all.InList(u"m_Commands", list.count - 1);
                one.Get<ScriptObject*>(u"m_Target") = who;
                Hold(b.m, CommandPlace(one.Inside(u"m_Command")), &command);
            }
            void Animate(ScriptObject* who, const char16_t* name) const
            {
                ScriptObject& command = MakeThought(b.m, b.state, kSpecialAnim);
                Field<ScriptName>(b.m, command, u"m_AnimID") = b.m.NameFrom(name);
                Add(who, command);
            }
            void Give() const // 82CB1468
            {
                ScriptObject& command = MakeThought(b.m, b.state, u"SHGameAI.SHAICommandRequest");
                Field<ScriptObject*>(b.m, command, u"m_ServiceRequest") = &request, Field<uint8_t>(b.m, command, u"m_TargetType") = 1;
                b.HoldAndGive(u"m_ActualCommand", command);
            }
        };

        void ScreamerOn(const Behaviour& b) // 82CBCE98
        {
            ScriptMachine& m = b.m;
            GoOnCustomizable(b);
            if (b.Of<bool>(u"m_CombatEnded"))
            {
                if (!IsActing(b))
                    b.Ends();
                return;
            }
            ScriptObject &input = b.Input(), &now = b.mind.State();
            const auto of_state = [&](const char16_t* name) { return Field<float>(m, now, name); };
            ScriptObject *const me = Field<ScriptObject*>(m, now, u"m_Me"), *const enemy = Field<ScriptObject*>(m, now, u"m_CloseCombatEnemy");
            float& progress = b.Of<float>(u"m_Progress");
            if (!IsActing(b))
            {
                float speed = LessMul(b.Of<float>(u"m_ProgressDecreasePerSecond"), of_state(u"m_DeltaTime"), progress);
                const uint8_t pressed = Field<uint8_t>(m, Needed(m, b.self, u"m_SequenceRule"), u"Result");
                if (pressed == kJustNow)
                    speed = b.Of<float>(u"m_ButtonPressIncreasesProgressSpeed") + speed;
                if (pressed != 0)
                    b.Ask(b.NewRules(Behaviour::kOnce));
                const float most = b.Of<float>(u"m_MaximalSpeed");
                progress = speed = Within(speed, b.Of<float>(u"m_MinimalSpeed"), most);
                const Together both{ b };
                float& flips = b.Of<float>(u"m_ActualFlipSpeed");
                flips = MulAdd(most / b.Of<float>(u"m_FlipSpeedWillBeIncreasedToMaximalIn"), of_state(u"m_DeltaTime"), flips);
                const int32_t phase = speed > flips ? 0 : 1;
                for (ScriptObject* who : { enemy, me })
                {
                    ScriptObject& command = b.Progress(progress, ScriptArray{}, nullptr);
                    Field<int32_t>(m, command, u"m_Phase") = phase;
                    both.Add(who, command);
                }
                both.Give();
            }
            std::vector<ScriptObject*> hurts;
            const ScriptArray& others = Field<ScriptArray>(m, input, u"m_OtherRequests");
            for (int32_t i = 0; i < others.count; i++) // 82D04378
                if (ScriptObject& one = The(m, At(others, i)); Is(m, one, u"SHGameAI.SHAIServiceRequestDamage"))
                    hurts.push_back(&one);
            int32_t sum = 0;
            for (ScriptObject* one : hurts)
            {
                const Members how = Inside(m, Needed(m, *one, u"m_DamageInfo"), u"m_PawnDamageInfo");
                int32_t& damage = how.Get<int32_t>(u"m_Damage");
                damage = DamageToMind(b, now, how, float(damage));
                sum += damage;
            }
            const auto end = [&](const char16_t* enemys, const char16_t* mine) {
                const Together both{ b };
                both.Animate(enemy, enemys), both.Animate(me, mine);
                b.Of<bool>(u"m_CombatEnded") = true;
                both.Give();
                b.Ask(b.NewRules(Behaviour::kAsBefore));
            };
            if (!(float(sum) / of_state(u"m_HealthMax") * 100.0f < of_state(u"m_HealthPercentage")))
                return end(u"CloseCombatEndWinner", u"CloseCombatEndLooser");
            for (ScriptObject* one : hurts)
            {
                ScriptObject& command = MakeThought(m, b.state, u"SHGameAI.SHAICommandDamage"); // 82CB02E8
                Field<ScriptObject*>(m, command, u"m_DamageInfo") = Field<ScriptObject*>(m, *one, u"m_DamageInfo");
                b.Give(command);
            }
            float& since = b.Of<float>(u"m_WiningSpeedSince");
            if (progress < b.Of<float>(u"m_MinimalSpeedToWin"))
                since = of_state(u"m_Time");
            if (since + b.Of<float>(u"m_WinSpeedInterval") < of_state(u"m_Time"))
                end(u"CloseCombatEndLooser", u"CloseCombatEndWinner");
        }
    }

    const KindsOfThese& ScriptedInput()
    {
        static const KindsOfThese kAll = {
            { u"SHAIBehaviourPlayerScriptedInputFinish", { BeginScripted, FinishOn } },
            { u"SHAIBehaviourPlayerScriptedInputForce", { BeginScripted, ForceOn } },
            { u"SHAIBehaviourPlayerScriptedInputSearchingInRadius", { BeginScripted, SearchOn } },
            { u"SHAIBehaviourPlayerScriptedInputSequence", { BeginScripted, SequenceOn } },
            { u"SHAIBehaviourPlayerCombatScreamer2", { BeginScreamer, ScreamerOn } },
        };
        return kAll;
    }
}
