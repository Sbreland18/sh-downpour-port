#pragma once
// The title's own effects of a whole picture (SHGame.SHSpecialEffectsManager): wind, rain on the screen, lightning, water around the camera,
// and the numbers that all materials get.

#include "fields.h"

namespace Native
{
    void TickEffects(ScriptMachine& m, EngineState& state, ScriptObject& effects, float seconds); // 82C4A040
    void RegisterEffects(ScriptMachine& machine, EngineState& state);
}
