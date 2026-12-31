#pragma once
// Rain in a level (SHGame.SHSceneRainActor): curtains of rain before the camera, splashes on what is around it, water on the lens, and
// what keeps the rain off a place.

#include "fields.h"

#include <optional>

namespace Native
{
    // Functions of the effects of a picture (SHGame.SHSpecialEffectsManager): 380 at 82C4AFE0 and 384 at 82C4B1B0. `planes` are the
    // curtains (a list of SeqAct_ToggleWeatherSystem.SceneRainPlane), `rain` is an SFxObject.SceneRainInfo, `camera` one that is not the player's.
    void StartRain(ScriptMachine& m, EngineState& state, ScriptObject& effects, const ScriptArray& planes, const Members& rain, ScriptObject* camera);
    void StopRain(ScriptMachine& m, EngineState& state, ScriptObject& effects);

    void ChangeRain(ScriptMachine& m, EngineState& state, ScriptObject& rain, const Members& wanted); // function 904: 82C489E8
    void SoundOfRain(ScriptMachine& m, EngineState& state, float strength, float seconds);            // 82C49D70

    void Shelter(ScriptMachine& m, EngineState& state, ScriptObject& shelter, ScriptObject* rain); // function 888 of SHGame.SHRainOcclusionActor, 82C47E90

    int32_t SplashesOf(ScriptMachine& m, EngineState& state, ScriptObject& rain);    // how many there are now, on the way from one number to another
    std::optional<float> SeenAngle(ScriptMachine& m, EngineState& state);            // how much of the way around the first player sees. 826C3D38, 82BF7CE8
    Vector SizeOfCurtain(ScriptMachine& m, ScriptObject& curtains, const Members& curtain, float angle); // 82C44588

    // Each frame: SHGame.SHSceneRainActor, function 380 at 82C49420, and SHGame.SHFxSceneRainSurfaceComponent, function 308 at 82C450E8
    void TickRain(ScriptMachine& m, EngineState& state, ScriptObject& rain, float seconds);
    void TickCurtains(ScriptMachine& m, EngineState& state, ScriptObject& curtains, float seconds);

    void RegisterRain(ScriptMachine& machine, EngineState& state);
}
