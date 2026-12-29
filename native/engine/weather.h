#pragma once
// The title's own effects of a whole picture (SHGame.SHSpecialEffectsManager): wind, rain on the screen, lightning, water around the camera,
// and the numbers that all materials get.

#include "fields.h"

namespace Native
{
    void TickEffects(ScriptMachine& m, EngineState& state, ScriptObject& effects, float seconds); // 82C4A040
    void SetUsualWind(ScriptMachine& m, ScriptObject& effects, float strength); // 82C4B6C8
    // What the wind of a level's weather is like (an OurEngine.SFxObject.SceneWindInfo) from now on, and the usual wind again. 82C4B238, 82C4B348
    void StartWind(ScriptMachine& m, EngineState& state, ScriptObject& effects, const Members& wind);
    void StopWind(ScriptMachine& m, EngineState& state, ScriptObject& effects);
    bool ActivateDissolveStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function); // SHGame.SeqAct_DissolveMaterials, 82C71EA0
    void RegisterEffects(ScriptMachine& machine, EngineState& state);
}
