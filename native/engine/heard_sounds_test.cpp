// What is heard (heard_sounds.h), with sounds, nodes and rooms made here (no game data), and voices that only write down what they are told.
// The comparison with the original is native/parity/heard_sounds_parity.inl.

#include "heard_sounds.h"

#include "engine.h"
#include "engine_start.h"
#include "sequences.h"
#include "sound_modes.h"
#include "sounds.h"
#include "test_words.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
    bool Close(float a, float b) { return std::abs(a - b) < 1e-4f; }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        words.Usual(), words.Structure("QWord", "whole: A B");
        t.Class("Object", 0, words("one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags"), root);
        words.Structure("Echoes", "flag: bApplyReverb byte: ReverbType real: Volume FadeTime");
        words.Structure("Zone", "flag: bIsWorldInfo real: ExteriorVolume ExteriorTime ExteriorLPF ExteriorLPFTime InteriorVolume InteriorTime InteriorLPF InteriorLPFTime");
        const int32_t actor = cls("Actor", root, "Vector: Location Rotator: Rotation real: DrawScale Vector: DrawScale3D PrePivot one: CollisionComponent Brush");
        cls("WorldInfo", actor, "things: StreamingLevels PortalVolumes one: HighestPriorityReverbVolume Echoes: DefaultReverbSettings Zone: DefaultAmbientZoneSettings"), cls("BrushComponent", root, "");
        cls("ReverbVolume", actor, "flag: bEnabled one: NextLowerPriorityVolume Echoes: Settings Zone: AmbientZoneSettings");
        cls("PlayerController", actor, "one: PlayerCamera CheatManager Pawn");
        words.Structure("Loudness", "real: Volume Pitch StereoBleed LFEBleed VoiceCenterChannelVolume VoiceRadioVolume flag: bApplyEffects bAlwaysPlay bIsUISound bIsMusic bReverb bApplyAmbientZone");
        words.Structure("Equal", "real: HFFrequency HFGain MFCutoffFrequency MFBandwidth MFGain LFFrequency LFGain");
        words.Structure("Adjust", "name: SoundClass real: VolumeAdjuster PitchAdjuster VoiceCenterChannelVolumeAdjuster flag: bApplyToChildren things: SpecialEffects");
        cls("SoundClass", root, "Loudness: Properties names: ChildClassNames flag: bIsChild"), cls("SoundMode", root, "flag: bApplyEQ Equal: EQSettings list-Adjust: SoundClassEffects byte: SoundModeSlot real: InitialDelay FadeInTime Duration FadeOutTime");
        {
            std::vector<Member> device = words("whole: MaxChannels ListenerVolumeIndex real: LowPassFilterResonance TransientMasterVolume HeadphonesMixRatio InteriorVolumeInterp InteriorLPFInterp ExteriorVolumeInterp ExteriorLPFInterp "
                                               "flag: bGameWasTicking bTimeDependentSoundModeAdjuster bHeadphonesOutput bIsOtherWorld name: BaseSoundModeName one: CurrentMode Zone: ListenerInteriorSettings "
                                               "QWord: SoundModeStartTime SoundModeFadeInStartTime SoundModeFadeInEndTime SoundModeEndTime InteriorStartTime InteriorEndTime ExteriorEndTime InteriorLPFEndTime ExteriorLPFEndTime");
            device.push_back({ "SoundModeSlots", "ObjectProperty", 0, root, 0, 10 });
            t.Class("AudioDevice", root, device);
        }
        words.Structure("SoundNumber", "name: ParamName real: FloatParam one: WaveParam");
        {
            std::vector<Member> sound = words("one: Owner SoundCue CueFirstNode LastOwner CurrentNotifyBufferFinishedHook list-SoundNumber: InstanceParameters things: WaveInstances SoundNodeData Vector: Location ComponentLocation LastLocation CurrentLocation QWord: LastUpdateTime "
                                              "flag: bUseOwnerLocation bAutoDestroy bShouldRemainActiveIfDropped bWasPlaying bFinished bWasOccluded bIsUISound bIsMusic bAllowSpatialization bAlwaysPlay bEQFilterApplied bNoReverb bIgnoreForFlushing "
                                              "real: PlaybackTime LastOcclusionCheckTime OcclusionCheckInterval FadeInStartTime FadeInStopTime FadeInTargetVolume FadeOutStartTime FadeOutStopTime FadeOutTargetVolume AdjustVolumeStartTime AdjustVolumeStopTime "
                                              "AdjustVolumeTargetVolume CurrAdjustVolumeTargetVolume SourceInteriorVolume SourceInteriorLPF CurrentInteriorVolume CurrentInteriorLPF PitchMultiplier VolumeMultiplier HighFrequencyGainMultiplier CurrentVoiceCenterChannelVolume "
                                              "CurrentVoiceRadioVolume StereoBleed LFEBleed CurrentVolumeMultiplier CurrentPitchMultiplier CurrentHighFrequencyGainMultiplier CurrentVolume CurrentPitch CurrentHighFrequencyGain whole: CurrentUseSpatialization CurrentNotifyOnLoop "
                                              "LastReverbVolumeIndex Zone: LastInteriorSettings");
            sound.push_back({ "__OnAudioFinished__Delegate", "DelegateProperty" });
            t.Class("AudioComponent", root, sound);
        }
        cls("SoundCue", root, "one: FirstNode name: SoundClass real: VolumeMultiplier PitchMultiplier Duration whole: MaxConcurrentPlayCount CurrentPlayCount");
        const int32_t node = cls("SoundNode", root, "things: ChildNodes");
        cls("SoundNodeWave", node, "real: Volume Pitch Duration whole: NumChannels things: Subtitles");
        const std::string reach = " flag: bAttenuate bSpatialize bAttenuateWithLPF real: RadiusMin RadiusMax dBAttenuationAtMax LPFRadiusMin LPFRadiusMax", chance = " real: VolumeMin VolumeMax PitchMin PitchMax";
        cls("SoundNodeAttenuation", node, "byte: DistanceAlgorithm DistanceType" + reach);
        words.Structure("Slot", "one: Wave real: PitchScale VolumeScale Weight");
        const int32_t ambient = cls("SoundNodeAmbient", node, "byte: DistanceModel list-Slot: SoundSlots" + reach + chance);
        cls("SoundNodeAmbientNonLoop", ambient, "real: DelayMin DelayMax");
        cls("SoundNodeRandom", node, "reals: Weights flag: bRandomizeWithoutReplacement flags: HasBeenUsed whole: NumRandomUsed");
        cls("SoundNodeLooping", node, "flag: bLoopIndefinitely real: LoopCountMin LoopCountMax"), cls("SoundNodeDelay", node, "real: DelayMin DelayMax");
        cls("SoundNodeConcatenator", node, "reals: InputVolume"), cls("SoundNodeMixer", node, "reals: InputVolume"), cls("SoundNodeModulator", node, "real: VolumeMin VolumeMax PitchMin PitchMax");
        words.Structure("Raw", "one: Distribution byte: Op"), cls("SoundNodeModulatorContinuous", node, "Raw: VolumeModulation PitchModulation"), cls("SoundNodeWaveParam", node, "name: WaveParameterName"), cls("SoundNodeOscillator", node, "");
        return m.Finish();
    }
    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Structure("Seen", "one: Target");
        t.Class("SHPlayerController", m.Import("Engine", "PlayerController"), {}), t.Class("SHPlayerCamera", t.anything, words("one: ActiveCameraMode Seen: ViewTarget")), t.Class("CameraMode", t.anything, words("real: AudioListenerFixedDistance"));
        t.Class("SHCheatManager", t.anything, words("real: OverrideAudioListener flag: bFixAudioListenerCentre"));
        return m.Finish();
    }

    // Voices that say what each of them was told last, and end when the test wants
    struct Told final : Voices
    {
        struct One
        {
            ScriptObject* wave = nullptr;
            VoiceSound sound;
            bool plays = false, last = false;
            Now now = Now::Plays;
        };
        std::array<One, 32> all;
        int taken = 0, stopped = 0;
        bool refuses = false;
        Echo echo;
        bool Take(size_t i, const HeardWave& wave, const VoiceSound& sound) override { return refuses ? false : (taken++, all[i] = { wave.wave, sound }, true); }
        void Change(size_t i, const VoiceSound& sound) override { all[i].sound = sound; }
        void Play(size_t i) override { all[i].plays = true; }
        void Pause(size_t i) override { all[i].plays = false; }
        void Stop(size_t i) override { stopped++, all[i] = {}; }
        Now How(size_t i) override { return std::exchange(all[i].now, all[i].now == Now::Ended ? Now::Ended : Now::Plays); }
        void LastRound(size_t i) override { all[i].last = true; }
        float Seconds(size_t) override { return 1.5f; }
        void Tune(const Echo& now, const Equaliser&) override { echo = now; }
        One* Of(const ScriptObject& wave)
        {
            const auto it = std::ranges::find(all, &wave, &One::wave);
            return it == all.end() ? nullptr : &*it;
        }
        size_t Many() const { return size_t(std::ranges::count_if(all, [](const One& one) { return one.wave; })); }
    };
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0); // a crash shows what came before it
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"SHGame", Game() } })
    {
        auto package = Package::Parse(bytes, error);
        if (!package || !program.Add(name, std::move(*package), error))
            return std::printf("FAIL: %s\n", error.c_str()), 1;
    }
    try
    {
        ObjectWorld world(program);
        ScriptMachine m(program, world);
        EngineState state;
        Told voices;
        SoundPlayer player(voices);
        state.sound_player = &player, state.audible = true;
        using S = VoiceSound;
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(m, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(m, o, n); };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(m, o, n); };
        const auto vector = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(m, o, n); };
        const auto add = [&](ScriptObject& o, const char16_t* n, auto what) {
            ScriptArray& all = Field<ScriptArray>(m, o, n);
            InsertInArray(ElementOf(m, o, n), all, all.count, 1);
            reinterpret_cast<decltype(what)*>(all.data)[all.count - 1] = what;
        };
        const auto throws = [](const auto& what, const char* text) {
            try
            {
                what();
            }
            catch (const std::exception& e)
            {
                return std::string(e.what()).find(text) != std::string::npos;
            }
            return false;
        };
        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(std::u16string(u"Engine.") + kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        ScriptObject &info = make(u"WorldInfo"), &device = make(u"AudioDevice");
        state.world = &info, state.levels.resize(1), state.levels[0].actors = { &info }, state.audio = &device;
        Field<int32_t>(m, device, u"MaxChannels") = 32, Field<int32_t>(m, device, u"ListenerVolumeIndex") = -1, real(device, u"TransientMasterVolume") = 1, real(device, u"LowPassFilterResonance") = 0.9f, yes(device, u"bGameWasTicking") = true;

        const auto wave = [&](float volume = 1, int32_t channels = 1, float lasts = 2) -> ScriptObject& {
            ScriptObject& one = make(u"SoundNodeWave");
            real(one, u"Volume") = volume, real(one, u"Pitch") = 1, real(one, u"Duration") = lasts, Field<int32_t>(m, one, u"NumChannels") = channels;
            return one;
        };
        const auto node = [&](const char16_t* kind, std::initializer_list<ScriptObject*> below) -> ScriptObject& {
            ScriptObject& one = make(kind);
            for (ScriptObject* const child : below)
                add(one, u"ChildNodes", child);
            return one;
        };
        const auto sound_of = [&](ScriptObject& first) -> ScriptObject& {
            ScriptObject &cue = make(u"SoundCue"), &sound = make(u"AudioComponent");
            in(cue, u"FirstNode") = &first, real(cue, u"VolumeMultiplier") = real(cue, u"PitchMultiplier") = 1;
            in(sound, u"SoundCue") = &cue;
            for (const char16_t* n : { u"PitchMultiplier", u"VolumeMultiplier", u"HighFrequencyGainMultiplier", u"FadeInTargetVolume", u"FadeOutTargetVolume", u"AdjustVolumeTargetVolume", u"CurrAdjustVolumeTargetVolume", u"CurrentInteriorVolume", u"CurrentInteriorLPF" })
                real(sound, n) = 1;
            real(sound, u"FadeInStopTime") = real(sound, u"FadeOutStopTime") = real(sound, u"AdjustVolumeStopTime") = -1;
            yes(sound, u"bAllowSpatialization") = yes(sound, u"bNoReverb") = true;
            StartSound(m, state, sound);
            return sound;
        };
        const auto turn = [&](float seconds = 0.1f, bool goes_on = true) { state.mixer.clock += seconds, UpdateSounds(m, state, goes_on, seconds); };
        const auto quiet = [&] { StopSounds(m, state, true), EndSounds(m, state), voices = {}; };

        // One sound from everywhere
        {
            ScriptObject &file = wave(0.5f, 2), &sound = sound_of(file);
            real(sound, u"StereoBleed") = 0.25f, real(sound, u"LFEBleed") = 0.5f;
            turn();
            const Told::One* one = voices.Of(file);
            Expect(one && one->plays && one->sound.volumes == std::array<float, 8>{ 0.5f, 0.5f, 0, 0.125f, 0.125f, 0.125f, 0.5f, 0 } && one->sound.echoes && one->sound.pitch == 1 && one->sound.cutoff == 1, "a file with two sides");
            Expect(WhereInSound(state, sound) == 1.5f && !WhereInSound(state, device), "how far it is");
            real(sound, u"VolumeMultiplier") = 4, real(sound, u"PitchMultiplier") = 3, real(sound, u"HighFrequencyGainMultiplier") = 0.5f, turn();
            Expect(one->sound.volumes[0] == 1 && one->sound.pitch == 2 && one->sound.cutoff < 1 && one->sound.cutoff > 0.3f && one->sound.resonance == 0.9f && voices.taken == 1, "it changes, within limits");
            turn(0.1f, false);
            Expect(!one->plays && !yes(device, u"bGameWasTicking"), "it waits while the game does");
            turn(), Expect(one->plays, "and goes on");
            StartSound(m, state, sound), turn();
            Expect(voices.taken == 2 && voices.stopped == 1, "a sound that starts again begins anew");
            voices.Of(file)->now = Voices::Now::Ended, turn(), turn();
            Expect(voices.Many() == 0 && !yes(sound, u"bWasPlaying") && yes(sound, u"bFinished") && state.sounds.empty(), "it has ended");
            quiet();
        }
        // Where it comes from
        {
            const Vector to_right{ 0, 100, 0 };
            Listen(m, state, { { 0, 0, 0 } }), turn();
            ScriptObject &file = wave(), &away = node(u"SoundNodeAttenuation", { &file }), &sound = sound_of(away);
            vector(sound, u"Location") = to_right, yes(away, u"bSpatialize") = yes(away, u"bAttenuate") = true, real(away, u"RadiusMin") = 50, real(away, u"RadiusMax") = 150;
            turn();
            const auto& heard = voices.Of(file)->sound.volumes;
            Expect(heard[S::FrontRight] > 0.1f && heard[S::BackRight] > 0.1f && heard[S::FrontLeft] == 0 && heard[S::BackLeft] == 0 && Close(heard[S::ToEcho], 0.25f), "from the right, half as loud");
            yes(device, u"bHeadphonesOutput") = true, real(device, u"HeadphonesMixRatio") = 0.2f, turn();
            Expect(heard[S::FrontLeft] > 0 && heard[S::FrontLeft] < heard[S::FrontRight], "with headphones the other ear hears it, too"), yes(device, u"bHeadphonesOutput") = false;
            const auto loud = [&](uint8_t how, float least, float where) { return Field<uint8_t>(m, away, u"DistanceAlgorithm") = how, real(away, u"RadiusMin") = least, vector(sound, u"Location") = { 0, where, 0 }, turn(), heard[S::ToEcho] * 2; };
            real(away, u"dBAttenuationAtMax") = -20;
            Expect(Close(loud(1, 50, 100), std::log(100 / 150.0f) / std::log(50 / 150.0f)) && Close(loud(1, 0, 75), 0.25f * std::log(2.0f)) && Close(loud(2, 50, 100), 0.09f) && Close(loud(2, 0, 75), 0.04f), "other ways to get quieter");
            Expect(Close(loud(3, 50, 75), 1 - std::log(2.0f) / std::log(3.0f)) && Close(loud(4, 50, 100), std::pow(10.0f, -0.5f)) && loud(9, 50, 100) == 1 && loud(0, 50, 20) == 1, "and more");
            for (uint8_t axis = 1; axis < 4; axis++)
                Field<uint8_t>(m, away, u"DistanceType") = axis, Expect(Close(loud(0, 50, 100), axis == 2 ? 0.5f : 1.0f), "along one direction");
            Field<uint8_t>(m, away, u"DistanceType") = 0;
            yes(away, u"bAttenuateWithLPF") = true, real(away, u"LPFRadiusMin") = 20, real(away, u"LPFRadiusMax") = 120, loud(0, 200, 70);
            const float half = voices.Of(file)->sound.cutoff;
            loud(0, 200, 130);
            Expect(half < 1 && voices.Of(file)->sound.cutoff < half, "high tones get lost first");
            yes(sound, u"bAllowSpatialization") = false, turn();
            Expect(heard[S::FrontLeft] == heard[S::BackRight], "one that comes from nowhere");
            yes(sound, u"bAllowSpatialization") = true, vector(sound, u"Location") = { 0, 1000, 0 }, turn();
            Expect(voices.Many() == 0 && yes(sound, u"bWasPlaying") == true, "too far away to be heard"), real(away, u"RadiusMax") = 150;
            quiet();
            for (const Vector& at : { Vector{ 0, 0, 1 }, Vector{ 0, 0, -1 }, Vector{ 1, 0, 0.3f }, Vector{ -1, 0.5f, -2 } })
            {
                const std::array<float, 5> all = Spread(at);
                float sum = 0;
                for (const float x : all)
                    sum += x;
                Expect(Close(sum, 1), "all speakers together make one");
            }
            Expect(Spread({ 0, 1, 0 })[3] == 0.2f && Spread({ 0, 0, 1 })[2] == 1 && Spread({ 0, 0, 0x1p-22f })[2] < 1 && Spread({ 0, 0, 0x1p-22f })[0] > 0, "from above, from the front, and from nearly nowhere");
        }
        // Nodes
        {
            ScriptObject &a = wave(), &b = wave(0.5f), &both = node(u"SoundNodeMixer", { &a, &b, nullptr });
            add(both, u"InputVolume", 0.5f), add(both, u"InputVolume", 0.5f), add(both, u"InputVolume", 1.0f);
            sound_of(both), turn();
            Expect(Close(voices.Of(a)->sound.volumes[S::ToEcho], 0.25f) && Close(voices.Of(b)->sound.volumes[S::ToEcho], 0.125f), "two at once"), quiet();

            ScriptObject &chain = node(u"SoundNodeConcatenator", { &a, &b }), &after = sound_of(chain);
            add(chain, u"InputVolume", 1.0f), add(chain, u"InputVolume", 1.0f), turn();
            Expect(voices.Of(a) && !voices.Of(b) && real(*in(after, u"SoundCue"), u"Duration") == 4, "one after the other");
            voices.Of(a)->now = Voices::Now::Ended, turn(), turn();
            Expect(!voices.Of(a) && voices.Of(b), "the second"), voices.Of(b)->now = Voices::Now::Ended, turn(), turn();
            Expect(!yes(after, u"bWasPlaying"), "and then no more"), quiet();

            ScriptObject &waits = node(u"SoundNodeDelay", { &a }), &later = sound_of(waits);
            real(waits, u"DelayMin") = real(waits, u"DelayMax") = 0.25f, turn(), turn();
            Expect(!voices.Of(a) && yes(later, u"bWasPlaying"), "one that waits"), turn(), turn();
            Expect(voices.Of(a), "until its time has come"), quiet();

            ScriptObject &round = node(u"SoundNodeLooping", { &a }), &again = sound_of(round);
            real(round, u"LoopCountMin") = real(round, u"LoopCountMax") = 2, turn();
            voices.Of(a)->now = Voices::Now::CameRound, turn();
            Expect(!voices.Of(a)->last && yes(again, u"bWasPlaying"), "one that comes round"), voices.Of(a)->now = Voices::Now::CameRound, turn();
            Expect(voices.Of(a)->last, "until it was enough"), voices.Of(a)->now = Voices::Now::Ended, turn(), turn();
            Expect(!yes(again, u"bWasPlaying"), "and it ends"), quiet();
            yes(round, u"bLoopIndefinitely") = true, real(*in(sound_of(round), u"SoundCue"), u"Duration") = 0, turn(), voices.Of(a)->now = Voices::Now::CameRound, turn();
            Expect(!voices.Of(a)->last, "or for ever"), quiet();

            ScriptObject& one_of = node(u"SoundNodeRandom", { &a, &b });
            add(one_of, u"Weights", 1.0f), add(one_of, u"Weights", 1.0f), yes(one_of, u"bRandomizeWithoutReplacement") = true;
            std::set<ScriptObject*> came;
            for (int i = 0; i < 2; i++)
                sound_of(one_of), turn(), came.insert(voices.Of(a) ? &a : voices.Of(b) ? &b : nullptr), quiet();
            Expect(came == std::set<ScriptObject*>{ &a, &b }, "any of them, but each before one comes again");
            yes(one_of, u"bRandomizeWithoutReplacement") = false, sound_of(one_of), turn(), Expect(voices.Many() == 1, "or just any"), quiet();

            ScriptObject& changes = node(u"SoundNodeModulator", { &a });
            real(changes, u"VolumeMin") = real(changes, u"VolumeMax") = 0.5f, real(changes, u"PitchMin") = real(changes, u"PitchMax") = 1.5f, sound_of(changes), turn();
            Expect(voices.Of(a)->sound.pitch == 1.5f && voices.Of(a)->sound.volumes[S::ToEcho] == 0.25f, "a little different each time"), quiet();
            sound_of(node(u"SoundNodeModulatorContinuous", { &a })), turn();
            Expect(!voices.Of(a), "one that is made silent"), quiet();

            ScriptObject &given = node(u"SoundNodeWaveParam", { &a }), &which = sound_of(given);
            Field<ScriptName>(m, given, u"WaveParameterName") = m.NameFrom(u"Word"), real(*in(which, u"SoundCue"), u"Duration") = 99, turn();
            Expect(voices.Of(a), "the usual file");
            InsertInArray(ElementOf(m, which, u"InstanceParameters"), Field<ScriptArray>(m, which, u"InstanceParameters"), 0, 1);
            const Members number = InList(m, which, u"InstanceParameters", Field<ScriptArray>(m, which, u"InstanceParameters"), 0);
            number.Get<ScriptName>(u"ParamName") = m.NameFrom(u"Word"), number.Get<ScriptObject*>(u"WaveParam") = &b, turn();
            Expect(!voices.Of(a) && voices.Of(b), "or the one that is asked for"), number.Get<ScriptObject*>(u"WaveParam") = nullptr, turn(), Expect(voices.Many() == 0 || voices.Of(a), "if there is one"), quiet();
            sound_of(node(u"SoundNodeOscillator", {})), Expect(throws([&] { turn(); }, "a sound made by"), "a kind that the game does not have"), quiet();
            add(a, u"Subtitles", static_cast<ScriptObject*>(nullptr)), sound_of(a), Expect(throws([&] { turn(); }, "subtitles"), "words below the picture are not written, and it says so"), quiet();
            Field<ScriptArray>(m, a, u"Subtitles").count = 0;
            sound_of(wave(1, 3)), Expect(throws([&] { turn(); }, "two channels"), "nor are more sides"), quiet();
        }
        // Sounds of a place
        for (const bool rests : { false, true })
        {
            ScriptObject &a = wave(), &b = wave(), &place = make(rests ? u"SoundNodeAmbientNonLoop" : u"SoundNodeAmbient");
            for (ScriptObject* const one : { &a, &b, static_cast<ScriptObject*>(nullptr) })
            {
                ScriptArray& slots = Field<ScriptArray>(m, place, u"SoundSlots");
                InsertInArray(ElementOf(m, place, u"SoundSlots"), slots, slots.count, 1);
                const Members slot = InList(m, place, u"SoundSlots", slots, slots.count - 1);
                slot.Get<ScriptObject*>(u"Wave") = one, slot.Get<float>(u"PitchScale") = 1, slot.Get<float>(u"VolumeScale") = 0.5f, slot.Get<float>(u"Weight") = one ? 1.0f : 0.0f;
            }
            for (const char16_t* n : { u"VolumeMin", u"VolumeMax", u"PitchMin", u"PitchMax" })
                real(place, n) = 1;
            if (rests)
                real(place, u"DelayMin") = real(place, u"DelayMax") = 0.05f;
            ScriptObject& sound = sound_of(place);
            turn();
            Expect(voices.Many() == (rests ? 0u : 2u), rests ? "one that rests first" : "all at once");
            turn();
            Expect(voices.Many() == (rests ? 1u : 2u), rests ? "then one of them" : "all the time");
            if (rests)
                real(place, u"DelayMin") = real(place, u"DelayMax") = 0.5f;
            Told::One& first = *voices.Of(voices.Of(a) ? a : b);
            first.now = rests ? Voices::Now::Ended : Voices::Now::CameRound, turn();
            Expect(voices.Many() == (rests ? 0u : 2u) && yes(sound, u"bWasPlaying"), rests ? "and it rests again" : "which comes round");
            quiet();
        }
        // More than there are voices
        {
            ScriptObject &soft = wave(0.25f), &loud = wave(0.75f), &waits = sound_of(soft), &other = wave(0.1f), &gone = sound_of(other);
            yes(waits, u"bShouldRemainActiveIfDropped") = true, sound_of(loud), Field<int32_t>(m, device, u"MaxChannels") = 1, turn(), turn();
            Expect(voices.Of(loud) && voices.Many() == 1 && yes(waits, u"bWasPlaying") && !yes(gone, u"bWasPlaying"), "the loudest is heard, and some wait for their turn");
            Field<int32_t>(m, device, u"MaxChannels") = 32, turn(), Expect(voices.Of(soft), "which comes"), quiet();
            const size_t free = player.free.size();
            voices.refuses = true;
            ScriptObject& cannot = sound_of(loud);
            turn(), turn(), Expect(voices.Many() == 0 && !yes(cannot, u"bWasPlaying") && player.free.size() == free, "a file that cannot be played"), quiet();
            in(*in(sound_of(loud), u"SoundCue"), u"FirstNode") = nullptr;
            ScriptObject& long_ = sound_of(loud);
            real(long_, u"PlaybackTime") = 100, turn();
            Expect(!yes(long_, u"bWasPlaying"), "one that should long have ended");
            in(sound_of(loud), u"SoundCue") = nullptr, state.sounds.push_back(nullptr), turn();
            Expect(std::ranges::find(state.sounds, nullptr) == state.sounds.end(), "sounds that are not there any more"), quiet();
            Field<int32_t>(m, device, u"MaxChannels") = 40, player.free.clear(), sound_of(loud), Expect(throws([&] { turn(); }, "more sounds than voices"), "more than there are at all");
            for (size_t i = 0; i < 32; i++)
                player.free.push_back(i);
            Field<int32_t>(m, device, u"MaxChannels") = 32, quiet();
            sound_of(loud), yes(sound_of(soft), u"bIsUISound") = true, turn();
            turn(0.1f, false), Expect(!voices.Of(loud)->plays && voices.Of(soft)->plays, "the interface is heard while the game waits");
            StopSounds(m, state, false), Expect(!voices.Of(loud) && voices.Of(soft), "and may go on"), turn(), quiet();
        }
        // Loudness that changes
        {
            ScriptObject &file = wave(), &sound = sound_of(file);
            real(sound, u"AdjustVolumeStartTime") = 0, real(sound, u"AdjustVolumeStopTime") = 0.4f, real(sound, u"AdjustVolumeTargetVolume") = 0.5f, turn(0.2f);
            const auto loud = [&] { return voices.Of(file)->sound.volumes[S::ToEcho] * 2; };
            Expect(loud() < 1 && loud() > 0.5f, "it gets quieter"), turn(0.3f), Expect(loud() == 0.5f, "down to there");
            real(sound, u"AdjustVolumeStartTime") = 0.5f, real(sound, u"AdjustVolumeStopTime") = 0.9f, real(sound, u"AdjustVolumeTargetVolume") = 1, turn(0.2f), Expect(loud() > 0.5f && loud() < 1, "and louder");
            real(sound, u"AdjustVolumeTargetVolume") = real(sound, u"CurrAdjustVolumeTargetVolume"), turn(0), Expect(loud() == real(sound, u"AdjustVolumeTargetVolume"), "or stays");
            quiet();
        }
        // Classes of sounds, and rooms
        {
            const auto named = [&](ScriptObject& o, const char16_t* n) -> ScriptObject& { return Field<ScriptName>(m, o, u"Name") = m.NameFrom(n), o; };
            ScriptObject &all = named(make(u"SoundClass"), u"Master"), &usual = named(make(u"SoundMode"), u"Default");
            const Members its = Inside(m, all, u"Properties");
            its.Get<float>(u"Volume") = 0.5f, its.Get<float>(u"Pitch") = 1, its.Get<float>(u"LFEBleed") = 0.5f, its.Get<float>(u"VoiceCenterChannelVolume") = 1, its.Get<float>(u"VoiceRadioVolume") = 4;
            its.Get<bool>(u"bApplyAmbientZone") = its.Get<bool>(u"bReverb") = its.Get<bool>(u"bApplyEffects") = true;
            FindSoundModes(m, state);
            Expect(state.mixer.classes.size() == 1 && state.mixer.classes[m.NameFrom(u"Master")] == &all && state.mixer.modes.size() == 1 && state.mixer.modes[m.NameFrom(u"Default")] == &usual && state.mixer.now[m.NameFrom(u"Master")].volume == 0.5f
                       && Field<ScriptName>(m, device, u"BaseSoundModeName") == m.NameFrom(u"Default"), "the classes and modes that there are");
            {
                // On the way from one mode to another
                const SoundMixer kept = state.mixer;
                const double from = MomentOf(m, device, u"SoundModeFadeInStartTime"), to = MomentOf(m, device, u"SoundModeFadeInEndTime"), start = MomentOf(m, device, u"SoundModeStartTime");
                const ScriptName master = m.NameFrom(u"Master");
                state.mixer.before[master].volume = 1, state.mixer.before[master].pitch = 2, state.mixer.aimed[master].volume = 0.5f, state.mixer.aimed[master].pitch = 1;
                SetMoment(m, device, u"SoundModeStartTime", 10), SetMoment(m, device, u"SoundModeFadeInStartTime", 12), SetMoment(m, device, u"SoundModeFadeInEndTime", 16);
                const auto at = [&](double clock) { return state.mixer.clock = clock, PassMixing(m, state), state.mixer.now[master]; };
                const ClassSound waits = at(11), goes = at(13), there = at(16);
                Expect(waits.volume == 1 && waits.pitch == 2 && Close(goes.volume, 0.875f) && Close(goes.pitch, 1.75f) && there.volume == 0.5f && there.pitch == 1, "it waits, goes over bit by bit, and is there");
                state.mixer.eq_before.time = 10, state.mixer.eq_aimed.time = 14, state.mixer.eq_before.settings.fill(1), state.mixer.eq_aimed.settings.fill(3);
                const auto tone = [&](double clock) { return state.mixer.clock = clock, PassEqualiser(state.mixer), state.mixer.eq_now; };
                Expect(tone(9).settings[0] == 1 && Close(tone(11).settings[0], 1.5f) && tone(11).time == 11 && tone(14).settings[0] == 3, "and so does the equaliser");
                state.mixer = kept, SetMoment(m, device, u"SoundModeStartTime", start), SetMoment(m, device, u"SoundModeFadeInStartTime", from), SetMoment(m, device, u"SoundModeFadeInEndTime", to);
            }
            ScriptObject &file = wave(), &sound = sound_of(file);
            Field<ScriptName>(m, *in(sound, u"SoundCue"), u"SoundClass") = m.NameFrom(u"Master"), turn();
            const Told::One& one = *voices.Of(file);
            Expect(one.sound.radio && one.sound.equalised && one.sound.volumes[S::ToRadio] == 2 && one.sound.volumes[S::Centre] == 0, "through a radio");
            quiet(), its.Get<float>(u"VoiceRadioVolume") = 0, FindSoundModes(m, state);

            // A room with its own echo, in which the player is, and then is not
            const auto zone = [](const Members& z, bool is_world, float outside, float inside) {
                z.Get<bool>(u"bIsWorldInfo") = is_world, z.Get<float>(u"ExteriorVolume") = z.Get<float>(u"ExteriorLPF") = outside, z.Get<float>(u"InteriorVolume") = z.Get<float>(u"InteriorLPF") = inside;
                for (const char16_t* n : { u"ExteriorTime", u"ExteriorLPFTime", u"InteriorTime", u"InteriorLPFTime" })
                    z.Get<float>(n) = 1;
            };
            zone(Inside(m, info, u"DefaultAmbientZoneSettings"), true, 1, 1);
            ScriptObject &room = make(u"ReverbVolume"), &model = make(u"Object");
            in(info, u"HighestPriorityReverbVolume") = &room, in(room, u"CollisionComponent") = &make(u"BrushComponent"), yes(room, u"bEnabled") = true, real(room, u"DrawScale") = 1, vector(room, u"DrawScale3D") = { 1, 1, 1 };
            in(room, u"Brush") = &model, state.walls[&model].nodes = { { { 1, 0, 0 }, 10, -1, 1, true }, { { -1, 0, 0 }, 10, -1, -1, true } };
            zone(Inside(m, room, u"AmbientZoneSettings"), false, 0.5f, 0.25f);
            const Members echo = Inside(m, room, u"Settings");
            echo.Get<bool>(u"bApplyReverb") = true, echo.Get<uint8_t>(u"ReverbType") = 3, echo.Get<float>(u"Volume") = 0.5f, echo.Get<float>(u"FadeTime") = 1;
            turn(), Listen(m, state, { { 0, 0, 0 } }), turn(0.5f);
            Expect(Field<int32_t>(m, device, u"ListenerVolumeIndex") == 1 && voices.echo.settings[Echo::Volume] > 0 && voices.echo.settings[Echo::Volume] < 0.5f, "a room begins to echo"), turn(1);
            Expect(voices.echo.settings[Echo::Seconds] == 4.32f && voices.echo.settings[Echo::Volume] == 0.5f, "until it does");
            ScriptObject& outside = sound_of(file);
            Field<ScriptName>(m, *in(outside, u"SoundCue"), u"SoundClass") = m.NameFrom(u"Master"), vector(outside, u"Location") = { 500, 0, 0 }, real(*in(outside, u"SoundCue"), u"Duration") = 99, turn();
            Expect(Close(real(outside, u"CurrentInteriorVolume"), 0.5f) && Close(voices.Of(file)->sound.volumes[S::ToEcho], 0.125f), "what is outside is not as loud in there");
            ScriptObject& inside = sound_of(wave());
            Field<ScriptName>(m, *in(inside, u"SoundCue"), u"SoundClass") = m.NameFrom(u"Master"), vector(inside, u"Location") = { 0, 5, 0 }, real(*in(inside, u"SoundCue"), u"Duration") = 99, turn();
            Expect(real(inside, u"CurrentInteriorVolume") == 1, "what is inside is");
            Listen(m, state, { { 500, 0, 0 } }), turn(0.5f);
            Expect(real(inside, u"CurrentInteriorVolume") < 1 && real(inside, u"CurrentInteriorVolume") > 0.25f, "when the player goes, it turns"), turn(1);
            Expect(real(inside, u"CurrentInteriorVolume") == 0.25f && real(outside, u"CurrentInteriorVolume") == 1, "round"), quiet();
            Expect(throws([] { EchoOf(23); }, "unknown"), "there are 23 kinds of echo");
            add(info, u"PortalVolumes", &room), sound_of(file), Expect(throws([&] { turn(); }, "portals"), "doors between rooms are not written, and it says so"), Field<ScriptArray>(m, info, u"PortalVolumes").count = 0, quiet();
            real(sound_of(file), u"OcclusionCheckInterval") = 1, Expect(throws([&] { turn(); }, "behind walls"), "nor walls between"), quiet();
            state.world = nullptr, state.levels.clear(), Expect(throws([&] { Listen(m, state, {}); }, "without a level"), "one hears in a level"), state.world = &info, state.levels.resize(1), state.levels[0].actors = { &info };
        }
        // Where the ears are
        {
            const auto of_game = [&](const char16_t* kind) -> ScriptObject& { return *world.Create(program.Find(std::u16string(u"SHGame.") + kind), std::u16string(u"own") + kind); };
            const auto is = [](const Vector& a, const Vector& b) { return std::abs(a.x - b.x) < 0.1f && std::abs(a.y - b.y) < 0.1f && std::abs(a.z - b.z) < 0.1f; };
            ScriptObject &mind = of_game(u"SHPlayerController"), &camera = of_game(u"SHPlayerCamera"), &mode = of_game(u"CameraMode"), &cheats = of_game(u"SHCheatManager"), &body = make(u"Actor"), &plain = make(u"PlayerController");
            const auto ears = [&] { return EarsOf(m, state, mind, { -300, 40, 0 }, {}); };
            const Vector camera_is{ -300, 40, 0 };
            const Ear straight = EarsOf(m, state, plain, camera_is, {});
            Expect(is(straight.place, camera_is) && is(straight.front, { 1, 0, 0 }) && is(straight.right, { 0, 1, 0 }) && is(straight.up, { 0, 0, 1 }), "where the camera is");
            Expect(is(ears().place, camera_is), "without one of its own"), in(mind, u"PlayerCamera") = &camera;
            Expect(is(ears().place, camera_is), "with nobody to look at"), Inside(m, camera, u"ViewTarget").Get<ScriptObject*>(u"Target") = &body;
            Expect(is(ears().place, camera_is), "with somebody else"), in(mind, u"Pawn") = &body;
            Expect(is(ears().place, { -300, 0, 0 }), "beside it, as far to the side as the person"), in(camera, u"ActiveCameraMode") = &mode, real(mode, u"AudioListenerFixedDistance") = 50;
            Expect(is(ears().place, { -50, 0, 0 }), "and near them"), in(mind, u"CheatManager") = &cheats;
            Expect(is(ears().place, { -50, 40, 0 }), "one can have it otherwise"), real(cheats, u"OverrideAudioListener") = 80;
            Expect(is(ears().place, { -80, 40, 0 }), "and how near");
        }
        // What leaves the memory
        {
            ScriptObject &file = wave(), &sound = sound_of(file);
            turn(), StopVoicesOf(m, state, sound), Expect(voices.Many() == 0 && player.sounds.empty(), "a sound that is taken away"), StopVoicesOf(m, state, sound), quiet();
            state.sound_player = nullptr;
            StopVoicesOf(m, state, sound), StartVoicesAnew(state, sound), Expect(!WhereInSound(state, sound), "without voices nothing is heard");
        }
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        g_failures++;
    }
    std::printf("%s\n", g_failures ? "FAILED" : "passed");
    return g_failures ? 1 : 0;
}
