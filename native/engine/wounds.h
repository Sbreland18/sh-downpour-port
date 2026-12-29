#pragma once
// The wounds that can be seen on somebody (SHGame.SHPawnHitEffectBase): a picture of their own, with a spot for each part of their skin that
// was hit, that their materials put on top. Where those parts are is written down for each mesh in the game's m_PawnHitZonesData.

#include "fields.h"

namespace Native
{
    void BeginWounds(ScriptMachine& m, EngineState& state, ScriptObject& wounds, int32_t scars);                              // 82C2F5C8
    void RenewWounds(ScriptMachine& m, EngineState& state, ScriptObject& wounds);                                             // 82C308E0: their person has another mesh now
    void TickWounds(ScriptMachine& m, EngineState& state, ScriptObject& wounds);                                              // 82C305D0
    void HitWounds(ScriptMachine& m, EngineState& state, ScriptObject& wounds, const Vector& where, float strength);          // 82C30340: as many as the person's health tells
    void RegisterWounds(ScriptMachine& machine, EngineState& state);
}
