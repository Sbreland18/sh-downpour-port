#pragma once
// A whole frame of the world (8260B890): its clocks, its level scripts, everybody's turns with the solid bodies between them, the players' cameras,
// and what is put in order afterwards.

#include "fields.h"

namespace Native
{
    void TickWorld(ScriptMachine& m, EngineState& state, float seconds);

    // The solid bodies move for so long, with the world's gravity and in its steps. 827A5970, 827A7740
    void StepBodies(ScriptMachine& m, EngineState& state, float seconds);
}
