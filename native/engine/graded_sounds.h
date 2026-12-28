#pragma once
// SHGame.SHGradedAudioComponent: a sound for each strength of something, such as the wind; one passes into the next.

#include "fields.h"

namespace Native
{
    void TickGrades(ScriptMachine& m, EngineState& state, ScriptObject& sounds, float seconds);                    // function 308: 82C69B28
    void ChangeGrade(ScriptMachine& m, EngineState& state, ScriptObject& sounds, float strength, float seconds);   // 82C69D18
    void PlayGrades(ScriptMachine& m, EngineState& state, ScriptObject& sounds, float seconds);                    // 82C69C40
}
