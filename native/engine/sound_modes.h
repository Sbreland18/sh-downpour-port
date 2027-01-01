#pragma once
// Sound modes: how loud each class of sounds is at the moment, for example while someone speaks, in the pause menu, or in the other
// world. A mode belongs to one of five slots; the first slot that has one decides, and without any it is the ordinary mode.

#include "objects.h"

#include <array>
#include <map>

namespace Native
{
    class ScriptMachine;
    struct EngineState;

    // How a class of sounds is played. Engine.SoundClass.Properties
    struct ClassSound
    {
        float volume = 0, pitch = 0, stereo = 0, bass = 0, voice_centre = 0, voice_radio = 0;
        bool effects = false, always = false, interface = false, music = false, reverb = false, zone = false;
        bool operator==(const ClassSound&) const = default;
    };
    using ClassSounds = std::map<ScriptName, ClassSound>;

    // The equaliser that everything goes through, and since when, or when it is to be reached
    struct Equaliser
    {
        double time = 0;
        std::array<float, 7> settings{}; // Engine.SoundMode.AudioEQEffect
        bool operator==(const Equaliser&) const = default;
    };

    // What the original's Engine.AudioDevice keeps in maps, and its effects in an object of their own.
    struct SoundMixer
    {
        std::map<ScriptName, ScriptObject*> modes, classes; // Engine.SoundMode, Engine.SoundClass
        ClassSounds before, now;    // when the mode changed, and at this moment
        ClassSounds plain, aimed;   // what it goes to: without and with what the mode changes
        Equaliser eq_before, eq_now, eq_aimed;
        ScriptObject* eq_mode = nullptr;
        double clock = 0;           // seconds that the computer counted when this frame began
        bool operator==(const SoundMixer&) const = default;
    };

    bool SetSoundMode(ScriptMachine& m, EngineState& state, ScriptName name);   // 8250A100; "Default" and "Default_OW" end all modes
    bool ClearSoundMode(ScriptMachine& m, EngineState& state, ScriptName name); // 8250A320
    void FindSoundModes(ScriptMachine& m, EngineState& state);                  // 82508978, 82508DF0: all modes and classes that are in memory now
    void RestartMixing(ScriptMachine& m, EngineState& state);                   // 82505CE0: every class at once as it is meant to be
    void MixClasses(ScriptMachine& m, EngineState& state);                      // 825090D8: `aimed` without what a mode changes
    void ApplyMode(ScriptMachine& m, EngineState& state);                       // 82509348: what the mode changes in `aimed`
    void PassMixing(ScriptMachine& m, EngineState& state);                      // 825097E8: how far every class has got on its way to `aimed`
    void PassEqualiser(SoundMixer& mixer);                                      // a part of 8250E988: and the equaliser

    // Moments in time, which objects keep in two halves
    double MomentOf(ScriptMachine& m, ScriptObject& object, const char16_t* name);
    void SetMoment(ScriptMachine& m, ScriptObject& object, const char16_t* name, double seconds);

    void RegisterSoundModes(ScriptMachine& machine, EngineState& state);
}
