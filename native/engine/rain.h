#pragma once
// Rain in a level (SHGame.SHSceneRainActor): curtains of rain before the camera, splashes on what is around it, water on the lens, and
// what keeps the rain off a place.

#include "fields.h"

namespace Native
{
    // Functions of the effects of a picture (SHGame.SHSpecialEffectsManager): 380 at 82C4AFE0 and 384 at 82C4B1B0. `planes` are the
    // curtains (a list of SeqAct_ToggleWeatherSystem.SceneRainPlane), `rain` is an SFxObject.SceneRainInfo, `camera` one that is not the player's.
    void StartRain(ScriptMachine& m, EngineState& state, ScriptObject& effects, const ScriptArray& planes, const Members& rain, ScriptObject* camera);
    void StopRain(ScriptMachine& m, EngineState& state, ScriptObject& effects);

    void ChangeRain(ScriptMachine& m, EngineState& state, ScriptObject& rain, const Members& wanted); // function 904: 82C489E8
    void SoundOfRain(ScriptMachine& m, EngineState& state, float strength, float seconds);            // 82C49D70

    void RegisterRain(ScriptMachine& machine, EngineState& state);
}
