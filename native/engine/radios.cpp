#include "radios.h"
#include "components.h"
#include "level_steps.h"
#include "notices.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sounds.h"
#include "speech.h"

#include <cmath>
#include <optional>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum class Now : uint8_t { Off, ComesIn, Plays, GoesOut, Quiet }; // InternalState: it may play without being heard
        enum class Kind : uint8_t { Music, Speech, Both };                // RadioTrack.Type

        constexpr int32_t kIdle = 0; // no track, only the sound between them
        constexpr float kMargin = 40.0f;

        Vector operator-(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }

        uint8_t& StateOf(ScriptMachine& m, ScriptObject& radio) { return Field<uint8_t>(m, radio, u"InternalState"); }
        bool IsIn(ScriptMachine& m, ScriptObject& radio, Now what) { return StateOf(m, radio) == uint8_t(what); }

        const char16_t* ListName(int32_t list) { return list == 0 ? u"TrackList" : u"TrackList2"; }
        int32_t ListOf(ScriptMachine& m, ScriptObject& radio) { return Field<int32_t>(m, radio, u"CurrentTrackListIndex") != 0; }

        // What sounds of a track. The original keeps a pointer to the track (RadioTrackPlaybackInfo.Track); here it is which one, counted from 1, and the list above that.
        struct Sounding
        {
            std::vector<ScriptObject*> sounds;
            float duration = 0.0f;
            int32_t track = kIdle;
        };
        std::optional<Members> TrackOf(ScriptMachine& m, ScriptObject& radio, int32_t track)
        {
            if (track == kIdle)
                return {};
            const char16_t* const list = ListName(track >> 24);
            const ScriptArray& all = Field<ScriptArray>(m, radio, list);
            const int32_t i = (track & 0xffffff) - 1;
            if (i >= all.count)
                throw ScriptError("a radio whose track is gone");
            return InList(m, radio, list, all, i);
        }
        int32_t& TrackIn(const Members& playing) { return playing.Inside(u"Track").Get<int32_t>(u"Dummy"); }

        ScriptObject& New(ScriptMachine& m, EngineState& state, const char16_t* cls, ScriptObject* like)
        {
            ScriptObject* const made = m.MakeObject(m.Program().Find(cls), state.transient, {}, like);
            return made ? *made : throw ScriptError("a radio's sound that cannot be made");
        }

        // 82B2E418: a sound for a recording, from the radio or from nowhere
        ScriptObject* SoundFor(ScriptMachine& m, EngineState& state, ScriptObject& radio, ScriptObject* wave, bool from_here, bool again_and_again)
        {
            if (!wave)
                return nullptr;
            ScriptObject& cue = New(m, state, u"Engine.SoundCue", Field<ScriptObject*>(m, radio, u"RadioPresetCue"));
            if (again_and_again)
            {
                ScriptObject& loop = New(m, state, u"Engine.SoundNodeLooping", nullptr);
                ScriptObject*& first = Field<ScriptObject*>(m, cue, u"FirstNode");
                Append(m, loop, u"ChildNodes", first);
                first = &loop;
            }
            Field<float>(m, cue, u"Duration") = again_and_again ? 10000.0f : Field<float>(m, *wave, u"Duration");
            ScriptObject* const sound = MakeSound(m, state, &cue, from_here ? &radio : nullptr, false, true);
            if (!sound)
                return nullptr;
            SetSoundWave(m, *sound, Field<ScriptName>(m, radio, u"AudioNodeName"), wave);
            Field<bool>(m, *sound, u"bUseOwnerLocation") = Field<bool>(m, *sound, u"bAllowSpatialization") = from_here;
            Field<bool>(m, *sound, u"bStopWhenOwnerDestroyed") = Field<bool>(m, *sound, u"bShouldRemainActiveIfDropped") = true;
            Field<bool>(m, *sound, u"bIsMusic") = false, Field<bool>(m, *sound, u"bAlwaysPlay") = true;
            return sound;
        }

        // 82B2E610: whether there is something to hear of a track
        bool Prepare(ScriptMachine& m, EngineState& state, ScriptObject& radio, int32_t i, Sounding& to)
        {
            if (i < 0) // the original reads what lies before its list
                throw ScriptError("a radio whose track is gone");
            to.track = ListOf(m, radio) << 24 | (i + 1), to.duration = 0.0f;
            const Members track = *TrackOf(m, radio, to.track);
            const auto add = [&](ScriptObject* wave, bool from_here) {
                ScriptObject* const sound = SoundFor(m, state, radio, wave, from_here, false);
                if (!sound)
                    return;
                if (const float length = Field<float>(m, *wave, u"Duration"); to.sounds.empty() || length > to.duration)
                    to.duration = length;
                to.sounds.push_back(sound);
            };
            switch (Kind(track.Get<uint8_t>(u"Type")))
            {
            case Kind::Music: add(m.Use(track.Get<ScriptObject*>(u"Wave1")), true); break;
            case Kind::Speech:
            {
                const std::optional<Members> line = LineNamed(m, state, m.NameFrom(track.Get<std::u16string>(u"SpeechID")));
                ScriptObject* const spoken = line ? m.Use(line->Get<ScriptObject*>(u"Sound")) : nullptr;
                if (!spoken)
                    return false;
                add(spoken, true);
                break;
            }
            case Kind::Both:
                add(m.Use(track.Get<ScriptObject*>(u"Wave1")), true);
                add(m.Use(track.Get<ScriptObject*>(u"Wave2")), Field<bool>(m, radio, u"bAllowMovieTrackAttenuation"));
                break;
            default: break;
            }
            return !to.sounds.empty();
        }

        // 82B2EB78: the track after one. With `any`, those that cannot be heard are passed over, and in the end there is the sound between tracks. The number
        // of the track, or how many there are.
        std::optional<int32_t> TrackAfter(ScriptMachine& m, EngineState& state, ScriptObject& radio, bool any, int32_t i, Sounding& to)
        {
            const auto count = [&] { return Field<ScriptArray>(m, radio, ListName(ListOf(m, radio))).count; };
            i++;
            for (bool again = Field<bool>(m, radio, u"bLoopTrackList");; again = false, i = 0)
            {
                for (; i < count(); i++)
                    if (Prepare(m, state, radio, i, to))
                        return i;
                    else if (!any)
                        return {};
                if (!again)
                    break;
            }
            if (i != count())
                return {};
            ScriptObject* const idle = SoundFor(m, state, radio, m.Use(Field<ScriptObject*>(m, radio, u"IdleLoopWave")), true, true);
            if (!idle)
                return {};
            Field<bool>(m, *idle, u"bStopWhenOwnerDestroyed") = false;
            to.track = kIdle, to.duration = 0.0f, to.sounds.push_back(idle);
            return i;
        }

        std::vector<ScriptObject*> SoundsOf(ScriptMachine& m, ScriptObject& radio, const char16_t* which)
        {
            const ScriptArray& all = Inside(m, radio, which).Get<ScriptArray>(u"AudioComponents");
            std::vector<ScriptObject*> sounds;
            for (int32_t i = 0; i < all.count; i++)
                sounds.push_back(At(all, i));
            return sounds;
        }
        void Halt(ScriptMachine& m, EngineState& state, ScriptObject& radio, const char16_t* which) // 82B2E1F8: they stay in the list
        {
            for (ScriptObject* const sound : SoundsOf(m, radio, which))
                HaltSound(m, state, *sound), DetachFromAny(m, state, *sound);
        }
        float PlayedFor(ScriptMachine& m, ScriptObject& radio) // 82B2DEF8: below zero if the track is over
        {
            float most = -1.0f;
            for (ScriptObject* const sound : SoundsOf(m, radio, u"CurrentTrack"))
                if (Field<bool>(m, *sound, u"bWasPlaying") && !Field<bool>(m, *sound, u"bFinished") && Field<float>(m, *sound, u"PlaybackTime") > most)
                    most = Field<float>(m, *sound, u"PlaybackTime");
            return most;
        }

        // The name of the line that is spoken now
        std::optional<ScriptName> Words(ScriptMachine& m, ScriptObject& radio)
        {
            const std::optional<Members> track = TrackOf(m, radio, TrackIn(Inside(m, radio, u"CurrentTrack")));
            if (!track || Kind(track->Get<uint8_t>(u"Type")) != Kind::Speech)
                return {};
            return m.NameFrom(track->Get<std::u16string>(u"SpeechID"));
        }
        void ShowWords(ScriptMachine& m, EngineState& state, ScriptName name, float from) // 82B2EF60
        {
            const std::optional<Members> line = LineNamed(m, state, name);
            if (!line)
                return;
            float seconds = 0.5f - from;
            if (ScriptObject* const sound = m.Use(line->Get<ScriptObject*>(u"Sound")))
                seconds = float(std::fma(double(Field<float>(m, *sound, u"Duration")), 1.25, double(seconds)));
            else
                seconds = MulAdd(float(line->Get<std::u16string>(u"Text").size()), 0.05f, seconds);
            if (!(seconds > 0.75f))
                return;
            if (ScriptObject* const screen = Notices(m, state))
                ShowSubtitle(m, state, *screen, name, seconds, from);
        }
        void HideWords(ScriptMachine& m, EngineState& state, ScriptObject& radio) // 82B2F0B8
        {
            Field<bool>(m, radio, u"bSubtitlesVisible") = false;
            const std::optional<ScriptName> name = Words(m, radio);
            ScriptObject* const screen = name ? Notices(m, state) : nullptr;
            if (screen && LineNamed(m, state, *name))
                HideSubtitle(m, *screen, *name);
        }

        void Play(ScriptMachine& m, EngineState& state, ScriptObject& radio, int32_t i, const Sounding& what) // 82B2E7B0
        {
            Halt(m, state, radio, u"LastTrack");
            const Members now = Inside(m, radio, u"CurrentTrack"), last = Inside(m, radio, u"LastTrack");
            const auto put = [&](const Members& to, const std::vector<ScriptObject*>& sounds, float duration, int32_t track) {
                ScriptArray& list = to.Get<ScriptArray>(u"AudioComponents");
                ResizeArray(to.ElementOf(u"AudioComponents"), list, int32_t(sounds.size()));
                std::ranges::copy(sounds, reinterpret_cast<ScriptObject**>(list.data));
                to.Get<float>(u"Duration") = duration, TrackIn(to) = track;
            };
            put(last, SoundsOf(m, radio, u"CurrentTrack"), now.Get<float>(u"Duration"), TrackIn(now));
            put(now, what.sounds, what.duration, what.track);
            for (ScriptObject* const sound : what.sounds) // 82B2E058
                StartSound(m, state, *sound);
            Field<int32_t>(m, radio, u"CurrentTrackIndex") = i;
            if (!Field<bool>(m, radio, u"bIsTurnedOn"))
                return;
            if (const std::optional<ScriptName> name = Words(m, radio))
            {
                Field<bool>(m, radio, u"bSubtitlesVisible") = true;
                ShowWords(m, state, *name, 0.0f);
            }
        }
        bool PlayNext(ScriptMachine& m, EngineState& state, ScriptObject& radio, bool any) // 82B2ED48
        {
            Sounding what;
            const std::optional<int32_t> next = TrackAfter(m, state, radio, any, Field<int32_t>(m, radio, u"CurrentTrackIndex"), what);
            if (next)
                Play(m, state, radio, *next, what);
            return next.has_value();
        }

        void SetVolume(ScriptMachine& m, ScriptObject& radio, float seconds) // 82B2E910
        {
            float &volume = Field<float>(m, radio, u"CurrentVolume"), &faded = Field<float>(m, radio, u"FadeTime");
            const float before = faded, in = Field<float>(m, radio, u"TurnOnFadeInTime"), out = Field<float>(m, radio, u"TurnOffFadeOutTime");
            if (IsIn(m, radio, Now::ComesIn)) // each of the two ends by the time of the other, as in the original
            {
                if (faded = before + seconds; faded > out)
                    StateOf(m, radio) = uint8_t(Now::Plays), volume = 1.0f;
                else
                    volume = MulAdd((1.0f - volume) / (in - before), seconds, volume);
            }
            else if (IsIn(m, radio, Now::GoesOut))
            {
                if (faded = before + seconds; faded > in)
                    StateOf(m, radio) = uint8_t(Now::Quiet), volume = 0.0f;
                else
                    volume = MulAdd(-volume / (out - before), seconds, volume);
            }
            else
                volume = IsIn(m, radio, Now::Quiet) ? 0.0f : 1.0f;
            for (const char16_t* const which : { u"LastTrack", u"CurrentTrack" })
                for (ScriptObject* const sound : SoundsOf(m, radio, which))
                    Field<float>(m, *sound, u"VolumeMultiplier") = volume;
        }

        void FollowListener(ScriptMachine& m, EngineState& state, ScriptObject& radio) // 82B2EE48: who is too far away does not see the words
        {
            const std::optional<ScriptName> name = Field<bool>(m, radio, u"bIsTurnedOn") ? Words(m, radio) : std::nullopt;
            if (!name)
                return;
            float away = 1000000.0f;
            if (ScriptObject* const player = FirstPlayer(m, state))
                if (ScriptObject* const camera = As(m, Field<ScriptObject*>(m, *player, u"PlayerCamera"), u"SHGame.SHPlayerCamera"))
                {
                    const Vector way = Field<Vector>(m, radio, u"Location") - Field<Vector>(m, *camera, u"Location");
                    away = std::sqrt(MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y)));
                }
            const float reach = Field<float>(m, radio, u"SubtitlesRadius");
            if (bool& shown = Field<bool>(m, radio, u"bSubtitlesVisible"); shown)
            {
                if (away > reach + kMargin)
                    HideWords(m, state, radio);
            }
            else if (away < reach - kMargin)
            {
                shown = true;
                if (const float from = PlayedFor(m, radio); !(from < 0.0f))
                    ShowWords(m, state, *name, from);
            }
        }

        void Click(ScriptMachine& m, EngineState& state, ScriptObject& radio, const char16_t* cue)
        {
            if (ScriptObject* const sound = m.Use(Field<ScriptObject*>(m, radio, cue)))
                PlayFor(m, state, radio, sound, Field<Vector>(m, radio, u"Location"), false, false);
        }
    }

    void TurnRadioOn(ScriptMachine& m, EngineState& state, ScriptObject& radio)
    {
        bool& on = Field<bool>(m, radio, u"bIsTurnedOn");
        if (on)
            return;
        const bool anew = Field<bool>(m, radio, u"bResetTrackList"), off = IsIn(m, radio, Now::Off);
        const int32_t last = Field<ScriptArray>(m, radio, ListName(ListOf(m, radio))).count - 1;
        const bool past = Field<int32_t>(m, radio, u"CurrentTrackIndex") > last;
        Sounding what;
        std::optional<int32_t> first;
        if (off || (anew && past)) // otherwise it has never stopped, it only could not be heard
        {
            first = TrackAfter(m, state, radio, true, off && !anew && past ? last : -1, what);
            if (!first)
                return;
            if (!off)
                Halt(m, state, radio, u"CurrentTrack");
        }
        on = true, StateOf(m, radio) = uint8_t(Now::ComesIn), Field<float>(m, radio, u"FadeTime") = 0.0f;
        if (first)
            Play(m, state, radio, *first, what);
        Click(m, state, radio, u"TurnOnEffectCue"); // function 948, 82B2EDC8
    }

    void TurnRadioOff(ScriptMachine& m, EngineState& state, ScriptObject& radio)
    {
        bool& on = Field<bool>(m, radio, u"bIsTurnedOn");
        if (!on)
            return;
        if (!IsIn(m, radio, Now::Off))
            StateOf(m, radio) = uint8_t(Now::GoesOut), Field<float>(m, radio, u"FadeTime") = 0.0f;
        on = false;
        HideWords(m, state, radio); // function 952, 82B2EDF0
        Click(m, state, radio, u"TurnOffEffectCue");
    }

    void TickLevelRadio(ScriptMachine& m, EngineState& state, ScriptObject& radio, float seconds)
    {
        if (IsIn(m, radio, Now::Off))
            return;
        const char16_t* const list = ListName(ListOf(m, radio));
        const ScriptArray& tracks = Field<ScriptArray>(m, radio, list);
        const int32_t next = Field<int32_t>(m, radio, u"CurrentTrackIndex") + 1;
        const float blend = next < tracks.count ? InList(m, radio, list, tracks, next).Get<float>(u"BlendTime") : 0.0f;
        if (const float played = PlayedFor(m, radio); played < 0.0f)
        {
            if (!PlayNext(m, state, radio, true))
            {
                StateOf(m, radio) = uint8_t(Now::Off);
                Halt(m, state, radio, u"CurrentTrack"), Halt(m, state, radio, u"LastTrack");
                return TurnRadioOff(m, state, radio);
            }
        }
        else if (played + blend + 0.1f > Inside(m, radio, u"CurrentTrack").Get<float>(u"Duration"))
            PlayNext(m, state, radio, false);
        SetVolume(m, radio, seconds);
        FollowListener(m, state, radio);
    }

    void SilenceRadio(ScriptMachine& m, EngineState& state, ScriptObject& radio)
    {
        HideWords(m, state, radio);
        Halt(m, state, radio, u"CurrentTrack"), Halt(m, state, radio, u"LastTrack");
        StateOf(m, radio) = uint8_t(Now::Off), Field<int32_t>(m, radio, u"CurrentTrackIndex") = -1;
        Field<bool>(m, radio, u"bIsTurnedOn") = false, Field<float>(m, radio, u"FadeTime") = 0.0f;
    }

    void GoOnWithRadio(ScriptMachine& m, EngineState& state, ScriptObject& radio, uint8_t was, int32_t track)
    {
        if (was < uint8_t(Now::ComesIn) || was > uint8_t(Now::Quiet))
            return;
        const bool heard = was <= uint8_t(Now::Plays);
        Sounding what;
        const std::optional<int32_t> first = TrackAfter(m, state, radio, true, track - 1, what);
        if (!first)
            return;
        if (const int32_t count = Field<ScriptArray>(m, radio, ListName(ListOf(m, radio))).count; !heard && *first >= count)
        {
            StateOf(m, radio) = uint8_t(Now::Off), Field<int32_t>(m, radio, u"CurrentTrackIndex") = count;
            return;
        }
        if (heard)
            Field<bool>(m, radio, u"bIsTurnedOn") = true;
        StateOf(m, radio) = uint8_t(heard ? Now::ComesIn : Now::Quiet);
        Play(m, state, radio, *first, what);
    }

    void RegisterRadios(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.Radio.TurnOn", [&state](NativeCall& call) { TurnRadioOn(call.machine, state, *call.self); });    // 82B819F0
        machine.Register(u"SHGame.Radio.TurnOff", [&state](NativeCall& call) { TurnRadioOff(call.machine, state, *call.self); }); // 82B81A10
        machine.Register(u"SHGame.Radio.BeforeLoad", [&state](NativeCall& call) { SilenceRadio(call.machine, state, *call.self); });
    }
}
