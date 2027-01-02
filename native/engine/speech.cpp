#include "speech.h"
#include "ai_orders.h"
#include "components.h"
#include "face_meshes.h"
#include "notices.h"
#include "sequences.h"
#include "sound_modes.h"
#include "sounds.h"
#include "text.h"

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr const char16_t* kDucking = u"VODucking"; // the mode in which all but the thoughts are quieter
        constexpr const char16_t* kStop = u"!stop_speech!"; // in place of a line: whoever speaks is to stop

        // 82C53A78
        std::optional<Members> LineIn(ScriptMachine& m, ScriptObject& package, ScriptName name)
        {
            ScriptObject* table = Field<ScriptObject*>(m, package, u"mLocalizationTable");
            if (!table)
                return {};
            const ScriptArray& lines = Field<ScriptArray>(m, *table, u"Chunks");
            for (int32_t i = lines.count - 1; i >= 0; i--) // of two with a name the later one counts
                if (const Members line = InList(m, *table, u"Chunks", lines, i); line.Get<ScriptName>(u"Token") == name)
                    return line;
            return {};
        }

        // What the step says now: 82C0D8F0
        ScriptName Line(ScriptMachine& m, ScriptObject& op, bool stops)
        {
            const std::u16string& line = Field<std::u16string>(m, op, u"Id");
            return stops ? m.NameFrom(kStop) : line.empty() ? ScriptName{} : m.NameFrom(line);
        }

        bool Stops(ScriptMachine& m, ScriptObject& op) { return Links(m, op, u"InputLinks").count > 1 && HasImpulse(m, op, 1); }

        ScriptObject* SpeaksFrom(ScriptMachine& m, ScriptObject& op) // somebody, or a thing
        {
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            ScriptObject* target = As(m, targets.count ? At(targets, 0) : nullptr, u"Engine.Actor");
            if (target && Is(m, *target, u"Engine.Controller"))
                target = Field<ScriptObject*>(m, *target, u"Pawn");
            return m.Use(target);
        }
        ScriptObject* Speaker(ScriptMachine& m, ScriptObject& op) { return As(m, SpeaksFrom(m, op), u"SHGame.SHPawn"); }

        // 82C0DD50: what is said where a thing is, with no mouth that moves
        void SayFrom(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject& thing, ScriptName says)
        {
            const std::optional<Members> line = LineNamed(m, state, Line(m, op, false));
            if (!line)
                return;
            const bool stops = says == m.NameFrom(kStop);
            ScriptObject *const wave = m.Use(line->Get<ScriptObject*>(u"Sound")), *const cue = m.Use(line->Get<ScriptObject*>(u"SoundCue"));
            if (wave && cue && stops)
            {
                const ScriptArray& parts = Field<ScriptArray>(m, thing, u"Components");
                for (int32_t i = 0; i < parts.count; i++)
                    if (ScriptObject* const sound = As(m, At(parts, i), u"Engine.AudioComponent"); sound && Field<ScriptObject*>(m, *sound, u"SoundCue") == cue)
                    {
                        HaltSound(m, state, *sound);
                        break;
                    }
            }
            else if (wave && cue)
                if (ScriptObject* const sound = MakeSound(m, state, cue, &thing, false, true))
                {
                    Field<float>(m, *cue, u"Duration") = Field<float>(m, *wave, u"Duration");
                    SetSoundWave(m, *sound, m.NameFrom(u"SpeechSoundCueWave"), wave);
                    for (const char16_t* flag : { u"bAlwaysPlay", u"bUseOwnerLocation", u"bAutoDestroy", u"bShouldRemainActiveIfDropped", u"bAllowSpatialization" })
                        Field<bool>(m, *sound, flag) = true;
                    Field<bool>(m, *sound, u"bStopWhenOwnerDestroyed") = false;
                    StartSound(m, state, *sound);
                }
            const float letters = float(line->Get<std::u16string>(u"Text").size());
            ScriptObject* const notices = letters > 0.0f ? Notices(m, state) : nullptr;
            if (!notices)
                return;
            if (stops)
                HideSubtitle(m, *notices, Line(m, op, false));
            else
                ShowSubtitle(m, state, *notices, says, wave ? float(MulAdd(double(Field<float>(m, *wave, u"Duration")), 1.25, 0.5)) : MulAdd(letters, 0.05f, 0.5f), 0.0f);
        }

        // 82C0DB80: lines that people think, not say, make everything else quieter for as long as they last
        void QuietenFor(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptName name)
        {
            Field<float>(m, op, u"VODuckingStartTime") = Field<float>(m, op, u"VODuckingEndTime") = 0.0f;
            if (name == m.NameFrom(kStop))
                return;
            const std::optional<Members> line = LineNamed(m, state, name);
            ScriptObject* cue = line ? line->Get<ScriptObject*>(u"SoundCue") : nullptr;
            if (cue && Field<ScriptName>(m, *cue, u"SoundClass") == m.NameFrom(u"SelfTalksDucking"))
            {
                float &from = Field<float>(m, op, u"VODuckingStartTime"), &to = Field<float>(m, op, u"VODuckingEndTime");
                if (state.audio)
                    if (const auto mode = state.mixer.modes.find(m.NameFrom(kDucking)); mode != state.mixer.modes.end())
                        if (const float fades = Field<float>(m, *m.Use(mode->second), u"FadeInTime"); !(-fades >= 0.0f))
                            from = fades;
                ScriptObject* sound = line->Get<ScriptObject*>(u"Sound");
                to = Field<float>(m, sound ? *sound : *cue, u"Duration") + from;
            }
        }
    }

    std::optional<Members> LineNamed(ScriptMachine& m, EngineState& state, ScriptName name)
    {
        const std::u16string text = m.World().Names().Text(name);
        if (const size_t dot = text.find(u'.'); dot != std::u16string::npos)
        {
            const std::u16string package = Folded(u"loc_" + text.substr(0, dot));
            for (const auto& [called, one] : state.texts)
                if (Folded(called) == package)
                    return LineIn(m, *one, m.NameFrom(text.substr(dot + 1)));
            return {};
        }
        for (const auto& [called, one] : state.texts)
            if (const std::optional<Members> line = LineIn(m, *one, name))
                return line;
        return {};
    }

    void GiveUpTexts(ScriptMachine& m, EngineState& state, ScriptObject& holder)
    {
        constexpr uint32_t kStays = 0x4000;
        const ScriptArray& names = Field<ScriptArray>(m, holder, u"mPackages");
        for (int32_t i = 0; i < names.count; i++)
        {
            const std::u16string name = Folded(reinterpret_cast<const std::u16string*>(names.data)[i]);
            const auto one = std::find_if(state.texts.begin(), state.texts.end(), [&](const auto& text) { return Folded(text.first) == name; });
            if (one == state.texts.end() || !one->second) // 82C52910
                continue;
            ScriptObject& file = *m.Use(one->second);
            const int32_t loading = Field<int32_t>(m, file, u"mPackageLoadingCount");
            if (--Field<int32_t>(m, file, u"mRefCount") != 0 || loading > 0)
                continue;
            ScriptArray& packages = Field<ScriptArray>(m, file, u"mLoadedPackages");
            if (loading == 0 && packages.count > 0) // 82C52ED8
            {
                if (ScriptObject*& table = Field<ScriptObject*>(m, file, u"mLocalizationTable"); table)
                    Field<bool>(m, *m.Use(table), u"mGroupStringsInited") = false, table = nullptr; // 82C53D40: natively nobody keeps lines by group
                for (int32_t k = 0; k < packages.count; k++)
                    m.Warn("a file with lines that nobody needs any more");
                ResizeArray(ElementOf(m, file, u"mLoadedPackages"), packages, 0);
            }
            state.texts.erase(one); // 82C61FD8
            Inside(m, file, u"ObjectFlags").Get<uint32_t>(u"B") &= ~kStays;
        }
    }

    float LengthOfSpeech(ScriptMachine& m, EngineState& state, ScriptObject& person, const std::u16string& line, bool reads)
    {
        const std::optional<Members> what = LineNamed(m, state, line.empty() ? ScriptName{} : m.NameFrom(line));
        if (!what)
            return 0.0f;
        float length = 0.0f;
        if (reads)
            length = MulAdd(Field<float>(m, person, u"ReadSpeed"), float(what->Get<std::u16string>(u"Text").size()), 0.5f);
        ScriptObject* sound = what->Get<ScriptObject*>(u"Sound");
        return sound && Field<float>(m, *sound, u"Duration") > length ? Field<float>(m, *sound, u"Duration") : length;
    }

    namespace
    {
        // 82C14898: the person has one cue and one thing that sounds for all that they say
        bool Say(ScriptMachine& m, EngineState& state, ScriptObject& person, const Members& line, const std::u16string& text)
        {
            ScriptObject* const wave = m.Use(line.Get<ScriptObject*>(u"Sound"));
            if (!wave)
            {
                m.Warn("a line without a sound");
                return false;
            }
            ScriptObject* like = m.Use(line.Get<ScriptObject*>(u"SoundCue"));
            if (!like && state.text_manager)
                like = m.Use(Field<ScriptObject*>(m, *m.Use(state.text_manager), u"DefaultSpeechCue"));
            if (!like)
            {
                m.Warn("a line that nothing can play");
                return false;
            }
            ScriptObject*& cue = Field<ScriptObject*>(m, person, u"m_SpeechSoundCue");
            const std::u16string name = m.NameOf(like) + u"_" + m.NameOf(&person);
            if (!cue || Folded(m.NameOf(m.Use(cue))) != Folded(name))
                cue = m.MakeObject(m.Program().Find(u"Engine.SoundCue"), &person, name, like);
            if (!cue)
                throw ScriptError("no cue for what somebody says");
            ScriptObject*& sound = Field<ScriptObject*>(m, person, u"m_SpeechAudioComponent");
            if (!sound)
            {
                sound = MakeSound(m, state, cue, &person, false, false);
                if (!sound || !Field<ScriptObject*>(m, *sound, u"SoundCue"))
                {
                    m.Warn("nothing that somebody could speak with");
                    return false;
                }
                AttachToActor(m, state, person, sound);
            }
            Field<ScriptObject*>(m, person, u"FacialAudioComp") = sound;
            if (Field<bool>(m, *sound, u"bWasPlaying") && !Field<bool>(m, *sound, u"bFinished"))
                HaltSound(m, state, *sound);
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, person, u"Mesh"));
            if (WornFace* const face = mesh ? FaceOn(state, *mesh) : nullptr; face && face->state != WornFace::kRests)
                StopFace(m, state, *mesh);
            HaltSound(m, state, *sound);
            Field<ScriptObject*>(m, *sound, u"SoundCue") = cue;
            Field<ScriptDelegate>(m, *sound, u"__OnAudioFinished__Delegate") = { &person, m.NameFrom(u"OnAudioFinished") };
            Field<float>(m, *cue, u"Duration") = Field<float>(m, *wave, u"Duration");
            SetSoundWave(m, *sound, m.NameFrom(u"SpeechSoundCueWave"), wave);
            for (const char16_t* flag : { u"bAlwaysPlay", u"bStopWhenOwnerDestroyed", u"bUseOwnerLocation", u"bAllowSpatialization" })
                Field<bool>(m, *sound, flag) = true;
            ScriptObject* const lips = m.Use(line.Get<ScriptObject*>(u"AnimSetFX"));
            if (const std::optional<std::u16string> group = mesh && lips ? GroupOfFaceSet(m, state, *lips) : std::nullopt)
            {
                Field<ScriptObject*>(m, *cue, u"FaceFXAnimSetRef") = lips;
                Field<std::u16string>(m, *cue, u"FaceFXGroupName") = *group;
                Field<std::u16string>(m, *cue, u"FaceFXAnimName") = text;
                if (PlayFace(m, state, *mesh, lips, text, *group, cue))
                    return true;
            }
            StartSound(m, state, *sound);
            return true;
        }

        // Function 1348: 82C143C8
        bool SayLine(ScriptMachine& m, EngineState& state, ScriptObject& person, const std::u16string& text)
        {
            const ScriptName name = text.empty() ? ScriptName{} : m.NameFrom(text);
            const std::optional<Members> line = LineNamed(m, state, name);
            if (!line)
            {
                if (Folded(text) == kStop)
                    StopSpeaking(m, state, person);
                return false;
            }
            const float seconds = LengthOfSpeech(m, state, person, text, true);
            if (!Say(m, state, person, *line, text))
                return false;
            if (ScriptObject* const notices = Notices(m, state)) // function 1364, 82C147A8
            {
                ShowSubtitle(m, state, *notices, name, seconds, 0.0f);
                state.subtitle = name;
            }
            return true;
        }

        // Function 1352: 82C14540, one by chance of those that anybody may say or that are for such a person
        bool SayAnyOf(ScriptMachine& m, EngineState& state, ScriptObject& person, const std::u16string& group)
        {
            constexpr uint8_t kAnybody = 1;
            const uint8_t kind = Field<uint8_t>(m, person, u"m_PawnType");
            const std::u16string wanted = Folded(group);
            std::vector<Members> fits;
            bool known = false;
            for (const auto& [called, one] : state.texts)
            {
                ScriptObject* const table = one ? m.Use(Field<ScriptObject*>(m, *m.Use(one), u"mLocalizationTable")) : nullptr;
                if (!table || wanted.empty())
                    continue;
                const ScriptArray& lines = Field<ScriptArray>(m, *table, u"Chunks");
                std::vector<ScriptName> before;
                for (int32_t i = 0; i < lines.count; i++) // 82C53B80
                {
                    const ScriptName token = InList(m, *table, u"Chunks", lines, i).Get<ScriptName>(u"Token");
                    if (std::ranges::find(before, token) != before.end())
                        continue;
                    before.push_back(token);
                    const Members line = *LineIn(m, *m.Use(one), token);
                    if (Folded(line.Get<std::u16string>(u"Group")) != wanted)
                        continue;
                    known = true;
                    if (const uint8_t whose = line.Get<uint8_t>(u"PawnType"); line.Get<ScriptObject*>(u"Sound") && (whose == kAnybody || whose == kind))
                        fits.push_back(line);
                }
            }
            if (fits.empty())
            {
                m.Warn(known ? "a group without a line for such a person" : "a group of lines that there is not");
                return false;
            }
            return Say(m, state, person, fits[size_t(int32_t(float(m.random.Next()) * float(fits.size()) * 0x1p-15f))], group);
        }
    }

    bool Speak(ScriptMachine& m, EngineState& state, ScriptObject& person, const std::u16string& line, bool of_group, ScriptObject* action)
    {
        enum : int32_t { kSucceeded = 3, kDidNotSucceed = 4 };
        const bool speaks = line.empty() || (of_group ? SayAnyOf(m, state, person, line) : SayLine(m, state, person, line));
        if (action)
            Field<int32_t>(m, *action, u"m_Status") = speaks ? kSucceeded : kDidNotSucceed;
        return speaks;
    }

    void SpeechEnds(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject* sound)
    {
        ScriptObject* const said = sound ? m.Use(Field<ScriptObject*>(m, *sound, u"SoundCue")) : nullptr;
        if (ScriptObject* const mesh = said && Field<ScriptObject*>(m, *said, u"FaceFXAnimSetRef") ? m.Use(Field<ScriptObject*>(m, person, u"Mesh")) : nullptr)
            StopFace(m, state, *mesh);
        if (ScriptObject* const cue = m.Use(Field<ScriptObject*>(m, person, u"m_SpeechSoundCue")))
            Field<ScriptObject*>(m, *cue, u"FaceFXAnimSetRef") = nullptr;
        TellDelegate(m, person, u"__OnSpeechFinished__Delegate", sound);
    }

    bool StopSpeaking(ScriptMachine& m, EngineState& state, ScriptObject& person)
    {
        ScriptObject* const sound = m.Use(Field<ScriptObject*>(m, person, u"m_SpeechAudioComponent"));
        if (!sound || !Field<bool>(m, *sound, u"bWasPlaying") || Field<bool>(m, *sound, u"bFinished"))
            return false;
        HaltSound(m, state, *sound);
        if (ScriptObject* const notices = Notices(m, state)) // function 1368, 82C14818
            HideSubtitle(m, *notices, std::exchange(state.subtitle, ScriptName{}));
        return true;
    }

    void RegisterSpeech(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHPawn.OnAudioFinished", [&state](NativeCall& call) { SpeechEnds(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); });
        const auto person = [&](const char16_t* name, auto body) {
            machine.Register(std::u16string(u"SHGame.SHPawn.") + name, [&state, body](NativeCall& call) { body(call, call.machine, state, *call.self); });
        };
        using C = NativeCall;
        using M = ScriptMachine;
        using S = EngineState;
        using O = ScriptObject;
        person(u"PlaySpeech", [](C& c, M& m, S& s, O& self) { c.Return(Speak(m, s, self, c.Get<std::u16string>(0), c.Get(1, false), c.Get<O*>(2, nullptr))); });   // 82B8A698
        person(u"PlaySpecificSpeech", [](C& c, M& m, S& s, O& self) { c.Return(SayLine(m, s, self, c.Get<std::u16string>(0))); });                                     // 82B8A808
        person(u"PlayGenericSpeech", [](C& c, M& m, S& s, O& self) { c.Return(SayAnyOf(m, s, self, c.Get<std::u16string>(0))); });                                    // 82B8A8B0
        person(u"StopSpeech", [](C& c, M& m, S& s, O& self) { c.Return(StopSpeaking(m, s, self)); });                                                                 // 82B8AA50
        person(u"GetSpeechLength", [](C& c, M& m, S& s, O& self) { c.Return(LengthOfSpeech(m, s, self, c.Get<std::u16string>(0), c.Get(1, true))); });               // 82B8A958
    }

    void StartSpeech(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        const auto time = [&](const char16_t* name) -> float& { return Field<float>(m, op, name); };
        time(u"PlayTimer") = time(u"VODuckingEndTime") = time(u"SpeechEndTime") = time(u"VODuckingStartTime") = 0.0f;
        CallTargets(m, state, op);
        const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
        if (!targets.count)
        {
            m.Warn("speech without anybody who could speak"); // 82C0D68C
            return void(FireNamed(m, op, u"Out"));
        }
        const ScriptName line = Line(m, op, Stops(m, op));
        QuietenFor(m, state, op, line);
        ScriptObject* player = As(m, At(targets, 0), u"SHGame.SHPlayerController");
        if (player && !Field<bool>(m, op, u"ForceInCM") && Field<bool>(m, *player, u"bCinematicMode")) // function 1244: 82BF7BB8
            return void(FireNamed(m, op, u"Out"));
        if (ScriptObject* person = Speaker(m, op))
        {
            if (state.audio && time(u"VODuckingStartTime") != 0.0f)
                SetSoundMode(m, state, m.NameFrom(kDucking));
            time(u"SpeechEndTime") = LengthOfSpeech(m, state, *person, m.World().Names().Text(line), Field<bool>(m, op, u"CountSubtitleLength")) + time(u"VODuckingStartTime");
        }
        FireNamed(m, op, u"Out");
    }

    bool GoOnSpeaking(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds)
    {
        if (!Field<ScriptArray>(m, op, u"Targets").count)
            return true;
        float& time = Field<float>(m, op, u"PlayTimer");
        const float before = time;
        time += seconds;
        const bool stops = Stops(m, op);
        const auto passed = [&](const char16_t* moment) { const float at = Field<float>(m, op, moment); return stops || (!(before > at) && time > at); };
        if (passed(u"VODuckingStartTime"))
        {
            constexpr uint8_t kPriority = 3;
            constexpr int32_t kImportance = 2;
            const ScriptName says = Line(m, op, stops);
            if (ScriptObject* const person = Speaker(m, op); !person)
            {
                if (ScriptObject* const from = SpeaksFrom(m, op))
                    SayFrom(m, state, op, *from, says);
            }
            else
            {
                ScriptObject& command = MakeThought(m, state, u"SHGameAI.SHAICommandSpeech"); // 82C075E0
                Field<ScriptName>(m, command, u"m_ID") = says;
                Field<int32_t>(m, command, u"m_Priority") = kImportance;
                Field<bool>(m, command, u"m_Generic") = Field<bool>(m, op, u"IsGenericSpeech");
                GiveOrder(m, *person, RequestFor(m, state, command, kPriority));
            }
        }
        if (passed(u"VODuckingEndTime") && state.audio)
            ClearSoundMode(m, state, m.NameFrom(kDucking));
        if (!passed(u"SpeechEndTime"))
            return false;
        FireNamed(m, op, u"Finished");
        return true;
    }
}
