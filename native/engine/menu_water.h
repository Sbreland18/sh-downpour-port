#pragma once
// Two kinds of actors that are only there to be looked at: the water behind the main menu (SHGame.SHMenuFluidSurfaceActor), on which rain falls and which waves
// cross, and shafts of light (SHGame.SHVolumetricActor), whose material depends on whether a film is being shown.

#include "fields.h"

namespace Native
{
    // The player as the effects of a picture know them (SHGame.SHSpecialEffectsManager): functions 308 and 316. Null if there is none.
    ScriptObject* PlayerOfEffects(ScriptMachine& m, const EngineState& state, ScriptObject& effects); // 82C4B598: the controller
    ScriptObject* EyeOfEffects(ScriptMachine& m, const EngineState& state, ScriptObject& effects);    // 82C4B650: what the player looks out of

    bool TickMenuWater(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds); // 82C31F88
    void PaintShaft(ScriptMachine& m, EngineState& state, ScriptObject& actor);                   // 82C50878
    void RegisterMenuWater(ScriptMachine& machine);
}
