// A radio in a level (radios.h): its tracks one after the other, blending, how loud it is and its words, with made-up tracks and no game data.

#include "radios.h"

#include "mind_world.h"
#include "sounds.h"

namespace
{
    using namespace MindTest;

    struct Test : MindWorld
    {
        enum class Now : uint8_t { Off, ComesIn, Plays, GoesOut, Quiet };
        enum class Kind : uint8_t { Music, Speech, Both };

        ScriptObject& Wave(float seconds)
        {
            ScriptObject& one = Make(u"Engine.SoundNodeWave");
            Real(one, u"Duration") = seconds;
            return one;
        }
        Members Track(ScriptObject& radio, Kind kind, ScriptObject* first, ScriptObject* second = nullptr, float blend = 0, const char16_t* list = u"TrackList")
        {
            const Members one = More(radio, list);
            one.Get<uint8_t>(u"Type") = uint8_t(kind), one.Get<ScriptObject*>(u"Wave1") = first, one.Get<ScriptObject*>(u"Wave2") = second, one.Get<float>(u"BlendTime") = blend;
            return one;
        }
        ScriptObject& Radio(ScriptObject* idle)
        {
            ScriptObject &radio = Make(u"SHGame.Radio"), &cue = Make(u"Engine.SoundCue"), &between = Make(u"Engine.SoundNodeLooping");
            In(cue, u"FirstNode") = &between, In(radio, u"RadioPresetCue") = &cue, In(radio, u"IdleLoopWave") = idle, Whole(radio, u"CurrentTrackIndex") = -1;
            Real(radio, u"TurnOnFadeInTime") = 2, Real(radio, u"TurnOffFadeOutTime") = 4, Real(radio, u"SubtitlesRadius") = 500;
            return radio;
        }
        Now StateOf(ScriptObject& radio) { return Now(Byte(radio, u"InternalState")); }
        std::vector<ScriptObject*> Sounds(ScriptObject& radio, const char16_t* which = u"CurrentTrack")
        {
            const ScriptArray& all = Inside(machine, radio, which).Get<ScriptArray>(u"AudioComponents");
            const auto* const first = reinterpret_cast<ScriptObject* const*>(all.data);
            return { first, first + all.count };
        }
        void Played(ScriptObject& radio, float seconds)
        {
            for (ScriptObject* const one : Sounds(radio))
                Yes(*one, u"bWasPlaying") = true, Yes(*one, u"bFinished") = seconds < 0, Real(*one, u"PlaybackTime") = seconds;
        }

        void OnAndOff()
        {
            ScriptObject &silent = Radio(nullptr);
            TurnRadioOn(machine, state, silent);
            Expect(!Yes(silent, u"bIsTurnedOn") && StateOf(silent) == Now::Off, "a radio without tracks stays silent");
            TickLevelRadio(machine, state, silent, 0.1f);

            ScriptObject& radio = Radio(&Wave(3));
            Track(radio, Kind::Music, &Wave(30)), Track(radio, Kind::Both, &Wave(10), &Wave(20), 2), Track(radio, Kind::Music, nullptr), Track(radio, Kind(9), nullptr);
            TurnRadioOn(machine, state, radio);
            const std::vector<ScriptObject*> first = Sounds(radio);
            Expect(Yes(radio, u"bIsTurnedOn") && StateOf(radio) == Now::ComesIn && Whole(radio, u"CurrentTrackIndex") == 0 && first.size() == 1 && Yes(*first[0], u"bUseOwnerLocation") && Inside(machine, radio, u"CurrentTrack").Get<float>(u"Duration") == 30, "its first track");
            TurnRadioOn(machine, state, radio);
            Expect(Sounds(radio) == first, "once");

            Played(radio, 1), TickLevelRadio(machine, state, radio, 1);
            Expect(StateOf(radio) == Now::ComesIn && Real(radio, u"CurrentVolume") == 0.5f && Real(*first[0], u"VolumeMultiplier") == 0.5f, "it comes in");
            TickLevelRadio(machine, state, radio, 4);
            Expect(StateOf(radio) == Now::Plays && Real(radio, u"CurrentVolume") == 1, "until it is as loud as it can be");
            Played(radio, 27.5f), TickLevelRadio(machine, state, radio, 0.1f);
            Expect(Sounds(radio) == first, "the track goes on");
            Played(radio, 28), TickLevelRadio(machine, state, radio, 0.1f);
            const std::vector<ScriptObject*> second = Sounds(radio);
            Expect(second.size() == 2 && Sounds(radio, u"LastTrack") == first && Whole(radio, u"CurrentTrackIndex") == 1 && Inside(machine, radio, u"CurrentTrack").Get<float>(u"Duration") == 20, "the next one blends into it");
            Expect(!Yes(*second[1], u"bUseOwnerLocation") && Yes(*second[0], u"bUseOwnerLocation"), "one half of it comes from everywhere");
            Played(radio, -1), TickLevelRadio(machine, state, radio, 0.1f);
            Expect(Whole(radio, u"CurrentTrackIndex") == 4 && Sounds(radio).size() == 1 && !Yes(*Sounds(radio)[0], u"bStopWhenOwnerDestroyed"), "after the last, the sound between tracks");

            TurnRadioOff(machine, state, radio);
            Expect(!Yes(radio, u"bIsTurnedOn") && StateOf(radio) == Now::GoesOut, "it goes out");
            Played(radio, 1), TickLevelRadio(machine, state, radio, 1);
            const float half = Real(radio, u"CurrentVolume");
            TickLevelRadio(machine, state, radio, 4);
            Expect(half == 0.75f && StateOf(radio) == Now::Quiet && Real(radio, u"CurrentVolume") == 0, "little by little, but plays on unheard");
            TickLevelRadio(machine, state, radio, 1), TurnRadioOff(machine, state, radio);
            Expect(StateOf(radio) == Now::Quiet && Real(radio, u"CurrentVolume") == 0, "once");
            TurnRadioOn(machine, state, radio);
            Expect(StateOf(radio) == Now::ComesIn && Whole(radio, u"CurrentTrackIndex") == 4, "it goes on where it is");
            TurnRadioOff(machine, state, radio), Yes(radio, u"bResetTrackList") = true, TurnRadioOn(machine, state, radio);
            Expect(Whole(radio, u"CurrentTrackIndex") == 0, "or from the beginning");
            SilenceRadio(machine, state, radio);
            Expect(StateOf(radio) == Now::Off && Whole(radio, u"CurrentTrackIndex") == -1 && !Yes(radio, u"bIsTurnedOn"), "silence");

            ScriptObject& again = Radio(nullptr);
            Track(again, Kind::Music, &Wave(5)), Yes(again, u"bLoopTrackList") = true, TurnRadioOn(machine, state, again), Played(again, -1), TickLevelRadio(machine, state, again, 0.1f);
            Expect(Whole(again, u"CurrentTrackIndex") == 0 && Sounds(again, u"LastTrack").size() == 1, "one that begins again");
            Yes(again, u"bLoopTrackList") = false, Played(again, -1), TickLevelRadio(machine, state, again, 0.1f);
            Expect(StateOf(again) == Now::Off && !Yes(again, u"bIsTurnedOn"), "or ends");
        }

        void Saved()
        {
            ScriptObject& radio = Radio(&Wave(3));
            Track(radio, Kind::Music, &Wave(30), nullptr, 0, u"TrackList2"), Whole(radio, u"CurrentTrackListIndex") = 1;
            GoOnWithRadio(machine, state, radio, 0, 0), GoOnWithRadio(machine, state, radio, 5, 0);
            Expect(StateOf(radio) == Now::Off, "one that was off in the saved game");
            GoOnWithRadio(machine, state, radio, uint8_t(Now::Plays), 0);
            Expect(StateOf(radio) == Now::ComesIn && Yes(radio, u"bIsTurnedOn") && Whole(radio, u"CurrentTrackIndex") == 0, "one that played");
            SilenceRadio(machine, state, radio), GoOnWithRadio(machine, state, radio, uint8_t(Now::Quiet), 0);
            Expect(StateOf(radio) == Now::Quiet && !Yes(radio, u"bIsTurnedOn"), "one that played unheard");
            SilenceRadio(machine, state, radio), GoOnWithRadio(machine, state, radio, uint8_t(Now::GoesOut), 1);
            Expect(StateOf(radio) == Now::Off && Whole(radio, u"CurrentTrackIndex") == 1, "one that was at its end");
            In(radio, u"IdleLoopWave") = nullptr, GoOnWithRadio(machine, state, radio, uint8_t(Now::Plays), 1);
            Expect(StateOf(radio) == Now::Off, "and has nothing more");
            ResizeArray(ElementOf(machine, radio, u"TrackList2"), List(radio, u"TrackList2"), 0);
            Inside(machine, radio, u"CurrentTrack").Inside(u"Track").Get<int32_t>(u"Dummy") = 1 << 24 | 1;
            Expect(Refused([&] { SilenceRadio(machine, state, radio); }, "whose track is gone"), "a track that is gone");
        }

        void Speaking()
        {
            ScriptObject &file = Make(u"SHGame.LocalizedPackageInfo"), &lines = Make(u"SHGame.LocalizationTable"), &voice = Wave(8);
            In(file, u"mLocalizationTable") = &lines, state.texts.emplace_back(u"LOC_Radio", &file);
            for (const char16_t* name : { u"News", u"Mute" })
            {
                const Members line = More(lines, u"Chunks");
                line.Get<ScriptName>(u"Token") = Name(name), line.Get<std::u16string>(u"Text") = u"Rain", line.Get<ScriptObject*>(u"Sound") = name[0] == u'N' ? &voice : nullptr;
            }
            ScriptObject& radio = Radio(nullptr);
            Track(radio, Kind::Speech, nullptr).Get<std::u16string>(u"SpeechID") = u"Radio.Mute";
            Track(radio, Kind::Speech, nullptr).Get<std::u16string>(u"SpeechID") = u"Radio.Nothing";
            Track(radio, Kind::Speech, nullptr).Get<std::u16string>(u"SpeechID") = u"Radio.News";
            TurnRadioOn(machine, state, radio);
            Expect(Whole(radio, u"CurrentTrackIndex") == 2 && Sounds(radio).size() == 1 && Yes(radio, u"bSubtitlesVisible"), "a voice has words; lines without a voice are passed over");
            ScriptObject& camera = Make(u"SHGame.SHPlayerCamera");
            In(*player, u"PlayerCamera") = &camera, Way(camera, u"Location") = { 530, 0, 0 }, Played(radio, 1), TickLevelRadio(machine, state, radio, 0.1f);
            const bool still = Yes(radio, u"bSubtitlesVisible");
            Way(camera, u"Location") = { 550, 0, 0 }, TickLevelRadio(machine, state, radio, 0.1f);
            const bool away = !Yes(radio, u"bSubtitlesVisible");
            Way(camera, u"Location") = { 470, 0, 0 }, TickLevelRadio(machine, state, radio, 0.1f);
            const bool not_yet = !Yes(radio, u"bSubtitlesVisible");
            Way(camera, u"Location") = { 450, 0, 0 }, TickLevelRadio(machine, state, radio, 0.1f);
            Expect(still && away && not_yet && Yes(radio, u"bSubtitlesVisible"), "only who is near reads them");
            TurnRadioOff(machine, state, radio);
            Expect(!Yes(radio, u"bSubtitlesVisible"), "and only while it is on");
        }
    };
}

int main()
{
    Test t;
    t.Yes(*t.engine, u"bUseSound") = true;
    try
    {
        t.OnAndOff(), t.Saved(), t.Speaking();
    }
    catch (const std::exception& e)
    {
        t.Expect(false, e.what());
    }
    std::printf("%d failures\n", t.failures);
    return t.failures != 0;
}
