#pragma once
// The shadow monsters (SHGame.SHPawnShadowBase): they are seen by how the player's lamp shines on them.

#include "fields.h"

namespace Native
{
    void TickShadow(ScriptMachine& m, EngineState& state, ScriptObject& shadow, float seconds); // 82C28920, before what every body does
    void HurtHeart(ScriptMachine& m, EngineState& state, ScriptObject& shadow, ScriptObject& heart, const Members& harm); // 82C28C70: what hurts a shadow hurts who throws it
    void RegisterShadows(ScriptMachine& machine, EngineState& state);
}
