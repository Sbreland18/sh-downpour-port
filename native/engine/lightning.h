#pragma once
// Lightning (SHGame.SHFxSceneRainLightning): the picture and the lights flash, it thunders, and bolts are seen in the volumes for them.

#include "fields.h"

#include <vector>

namespace Native
{
    ScriptObject* RainOf(ScriptMachine& m, ScriptObject& effects); // function 296 of the effects of a picture

    float ToAndFro(float at); // 82C28298: goes from 0 to 1 and back in two seconds

    // Functions of the effects of a picture (SHGame.SHSpecialEffectsManager): 388 at 82C4B3A8 and 392 at 82C4B4B0. `bolts` are pictures of them, `lights` those that flash.
    void StartLightning(ScriptMachine& m, EngineState& state, ScriptObject& effects, const ScriptArray& bolts, ScriptObject* thunder, float delay, const std::vector<ScriptObject*>& lights);
    void StopLightning(ScriptMachine& m, EngineState& state, ScriptObject& effects);

    // Lightning that strikes around the player. 82C4ADB0, 82C4AF70
    struct Strikes
    {
        float range, lasts, damage, delay;
        bool always_seen;
    };
    void StartLethalLightning(ScriptMachine& m, ScriptObject& effects, const Strikes& how);
    void StrikeAt(ScriptMachine& m, EngineState& state, ScriptObject& effects, const Vector& at, float radius, float most, float least); // 82C4AEB8: one, where somebody wants it
    void StrikeDeadly(ScriptMachine& m, EngineState& state, ScriptObject& lightning, const Vector& at, float radius, float most, float least); // its function 284, 82C415A8
    void TickLethalLightning(ScriptMachine& m, EngineState& state, ScriptObject& lightning);                                            // its function 304, 82C417A0
    void RegisterLethalLightning(ScriptMachine& machine, EngineState& state);                                                           // lethal_lightning.cpp
    void StopLethalLightning(ScriptMachine& m, EngineState& state, ScriptObject& effects);

    void ForceLightning(ScriptMachine& m, ScriptObject& lightning);                                     // function 292: 82C43210
    void TickLightning(ScriptMachine& m, EngineState& state, ScriptObject& lightning, float seconds);   // function 308: 82C42AB8
    void TickBolt(ScriptMachine& m, EngineState& state, ScriptObject& bolt);                            // SHFxLightningBoltComponent, function 700: 82C424B0
    struct Corner
    {
        Vector high, low;
    };
    Corner WhereBoltsAre(ScriptMachine& m, ScriptObject& volume); // SHLightningBoltVolume, function 908: 82C3DEC8

    ScriptObject* PaintOf(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, int32_t part); // the material of a part of a StaticMeshComponent

    void RegisterLightning(ScriptMachine& machine, EngineState& state);
}
