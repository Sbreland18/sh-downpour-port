#pragma once
// SHGame.SHGradedAudioComponent: a sound for each strength of something, such as the wind; one passes into the next.

#include "fields.h"

namespace Native
{
    void TickGrades(ScriptMachine& m, EngineState& state, ScriptObject& sounds, float seconds);                    // function 308: 82C69B28
    void ChangeGrade(ScriptMachine& m, EngineState& state, ScriptObject& sounds, float strength, float seconds);   // 82C69D18
    void PlayGrades(ScriptMachine& m, EngineState& state, ScriptObject& sounds, float seconds);                    // 82C69C40

    void HaltGrades(ScriptMachine& m, EngineState& state, ScriptObject& sounds);      // a part of 82C695D0: none is heard any more
    void LeaveWithGrades(ScriptMachine& m, EngineState& state, ScriptObject& sounds); // a part of function 300, 82C69B70: they fade out by themselves

    // SHGame.SHDynamicSoundBase, an actor with such sounds: they follow the wind, the rain or the thunder of the level's weather.
    void ChangeDynamicSound(ScriptMachine& m, EngineState& state, ScriptObject& actor, float strength, float seconds); // steps of 82C45600 and 82C49D70
    void BeginDynamicSound(ScriptMachine& m, EngineState& state, ScriptObject& actor); // after PostBeginPlay, 82C69580: as the weather is now
    void ToggleDynamicSound(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& action); // function 888, 82C694D8
    void RegisterDynamicSounds(ScriptMachine& machine, EngineState& state);
}
