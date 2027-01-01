#pragma once
// What is heard at the moment: which sound files play, how loud and how high they are, and from where they come. Engine.AudioDevice
// asks the nodes of every sound that plays for this in each frame, and gives the most important ones a voice each.

#include "fields.h"

#include <array>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace Native
{
    // A sound file that a component plays. The original's WaveInstance
    struct HeardWave
    {
        enum class Rounds : uint8_t
        {
            One,       // is heard once
            WhileTold, // comes round until the node that it is to tell says that this is enough
            Endless,
        };
        ScriptObject *wave = nullptr, *sound = nullptr; // Engine.SoundNodeWave, Engine.AudioComponent
        ScriptObject* tells = nullptr;                  // Engine.SoundNode: when it has ended
        float volume = 0, times = 1, priority = 0, centre = 0, radio = 0, stereo = 0, bass = 0;
        float treble = 1, pitch = 0; // `treble`: how much is left of the high tones
        Rounds rounds = Rounds::One;
        bool started = false, ended = false, told = false, begins_anew = false;
        bool placed = false; // it comes from a place, and not from everywhere
        bool equalised = false, always = false, interface = false, music = false, echoes = true;
        Vector place{};
        std::pair<const ScriptObject*, int32_t> by{}; // the node that plays it, and which of its children it is
    };

    // What a node keeps for one component
    struct NodeMemory
    {
        bool begins = true; // it is to choose its numbers anew
        float volume = 0, pitch = 0, wait = 0, since = 0;
        int32_t count = 0, ended = 0, index = 0;
    };

    // And what the audio device keeps for one
    struct HeardSound
    {
        std::vector<std::shared_ptr<HeardWave>> waves;
        std::unordered_map<const ScriptObject*, NodeMemory> nodes;
        std::vector<std::pair<const ScriptObject*, std::shared_ptr<HeardWave>>> come_round; // for a node that repeats: those that have ended
    };

    // How a room sounds: Engine.ReverbVolume, as 13 numbers
    struct Echo
    {
        double time = 0;
        std::array<float, 13> settings{ 0, 1, 1, 0.32f, 0.89f, 1.49f, 0.83f, 0.05f, 0.007f, 1.26f, 0.011f, 0.994f, 0 }; // 8250E4F8
        enum Setting { Volume, Density, Diffusion, Gain, TrebleGain, Seconds, TrebleSeconds, FirstGain, FirstDelay, LateGain, LateDelay, AirTreble, Rolloff };
        bool operator==(const Echo&) const = default;
    };

    // Where a player hears from
    struct Ear
    {
        Vector place{}, up{ 0, 0, 1 }, right{ 0, 1, 0 }, front{ 1, 0, 0 };
    };

    // What one voice is to sound like
    struct VoiceSound
    {
        enum Speaker { FrontLeft, FrontRight, Centre, Bass, BackLeft, BackRight, ToEcho, ToRadio, kSpeakers };
        std::array<float, kSpeakers> volumes{}; // of what comes from all of its channels, for each speaker
        float pitch = 1;        // how much faster than it was recorded
        float cutoff = 1;       // of the low pass, as 2 * sin(pi * tone / rate); 1: it lets everything through
        float resonance = 1;    // the same: one over its quality
        bool echoes = false, radio = false; // whether it goes there, too
        bool equalised = false;             // whether the equaliser changes it
    };

    // What gives the voices a sound
    class Voices
    {
    public:
        virtual ~Voices() = default;
        enum class Now { Plays, Ended, CameRound };
        virtual bool Take(size_t voice, const HeardWave& wave, const VoiceSound& sound) = 0; // a new sound file, which waits; false if it cannot be played
        virtual void Change(size_t voice, const VoiceSound& sound) = 0;
        virtual void Play(size_t voice) = 0;
        virtual void Pause(size_t voice) = 0;
        virtual void Stop(size_t voice) = 0;
        virtual Now How(size_t voice) = 0;       // `CameRound` once for each time
        virtual void LastRound(size_t voice) = 0; // it ends when it comes round the next time
        virtual float Seconds(size_t voice) = 0;  // how much of it was heard
        virtual void Tune(const Echo& echo, const Equaliser& equaliser) = 0;
        virtual void Forget(const std::unordered_set<const ScriptObject*>&) {} // these objects leave the memory
    };

    struct SoundPlayer
    {
        struct Voice
        {
            std::shared_ptr<HeardWave> wave;
            uint32_t asked = 0, heard = 0; // the turn in which it was last wanted, and in which it was loud enough to be heard
            bool plays = false, waits = false;
            bool echoes = false, radio = false;
        };
        explicit SoundPlayer(Voices& out, size_t voices = 32) : out(out), voices(voices)
        {
            for (size_t i = 0; i < voices; i++)
                free.push_back(i);
        }
        Voices& out;
        std::vector<Voice> voices;
        std::vector<size_t> free;
        std::unordered_map<const ScriptObject*, HeardSound> sounds;
        std::vector<Ear> ears{ 1 };
        Matrix from_ear{ { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } } } }; // a place as the first player's ears have it, as of the last frame
        std::unordered_map<const ScriptObject*, int32_t> rooms; // the numbers by which the device knows the Engine.ReverbVolumes
        int32_t last_room = 0;
        Echo echo_before, echo_now, echo_aimed;
        uint8_t echo_kind = 0;
        uint32_t turn = 0;
    };

    void UpdateSounds(ScriptMachine& m, EngineState& state, bool goes_on, float seconds);                        // 8250ABB8: one frame
    void PauseSounds(ScriptMachine& m, EngineState& state, bool goes_on);                                        // 8250A498: all but those of the interface
    void Listen(ScriptMachine& m, EngineState& state, const Ear& ear);                                           // 8250A008, 8250E770, 82509C10
    // 82698630, 82BF8D50: of a player who looks from there. They are nearer to the person than the camera is
    Ear EarsOf(ScriptMachine& m, EngineState& state, ScriptObject& controller, const Vector& from, const Rotator& turn);
    void StopSounds(ScriptMachine& m, EngineState& state, bool interface_too);                                   // 8250AD70
    void StartVoicesAnew(EngineState& state, const ScriptObject& sound);                                         // a part of 8250BF20
    void StopVoicesOf(ScriptMachine& m, EngineState& state, ScriptObject& sound);                                // a part of 8250BB88
    void ReadSoundNodes(ScriptMachine& m, EngineState& state, ScriptObject& sound, float seconds, std::vector<std::shared_ptr<HeardWave>>& heard); // 8250C628
    std::optional<float> WhereInSound(EngineState& state, const ScriptObject& sound);                            // 82665090, 829FC288
    VoiceSound SoundOf(ScriptMachine& m, const EngineState& state, const HeardWave& wave, bool echoes, bool radio); // 829FAF88, 829FBAB8, 829FB0E8
    // 82D12580: how much each of five speakers (in front to the left, to the right, in the middle; behind to the left, to the right) gives of a sound from a
    // direction as the player has it: to the right, up, to the front
    std::array<float, 5> Spread(const Vector& direction);
    std::array<float, 13> EchoOf(uint8_t kind); // of an Engine.ReverbVolume.ReverbPreset
    float LengthOf(ScriptMachine& m, EngineState& state, ScriptObject& cue);                                     // 82514B28: in seconds
}
