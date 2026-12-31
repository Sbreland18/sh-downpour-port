#include "speech.h"
#include "ai_orders.h"
#include "sequences.h"
#include "sound_modes.h"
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

        ScriptObject* Speaker(ScriptMachine& m, ScriptObject& op)
        {
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            ScriptObject* target = As(m, targets.count ? At(targets, 0) : nullptr, u"Engine.Actor");
            if (target && Is(m, *target, u"Engine.Controller"))
                target = Field<ScriptObject*>(m, *target, u"Pawn");
            return As(m, target, u"SHGame.SHPawn");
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
            ScriptObject* person = Speaker(m, op);
            if (!person)
                throw NotWritten("speech without a person");
            ScriptObject& command = MakeThought(m, state, u"SHGameAI.SHAICommandSpeech"); // 82C075E0
            Field<ScriptName>(m, command, u"m_ID") = Line(m, op, stops);
            Field<int32_t>(m, command, u"m_Priority") = kImportance;
            Field<bool>(m, command, u"m_Generic") = Field<bool>(m, op, u"IsGenericSpeech");
            GiveOrder(m, *person, RequestFor(m, state, command, kPriority));
        }
        if (passed(u"VODuckingEndTime") && state.audio)
            ClearSoundMode(m, state, m.NameFrom(kDucking));
        if (!passed(u"SpeechEndTime"))
            return false;
        FireNamed(m, op, u"Finished");
        return true;
    }
}
