#pragma once
// What the engine's own part of a controller that is no player does in each frame: looking for enemies, and turning the body to what it is to look at.

#include "fields.h"

namespace Native
{
    // Engine.Actor.BasedPosition: a place that moves with an actor
    Vector BasedPlace(ScriptMachine& m, const Members& place);                                       // 8249D560
    void SetBasedPlace(ScriptMachine& m, const Members& place, ScriptObject* on, const Vector& to); // 8249D718

    void WatchAndTurn(ScriptMachine& m, EngineState& state, ScriptObject& controller, float seconds); // the end of 826071C0
    void TurnBodyTo(ScriptMachine& m, ScriptObject& body, const Vector& to);                          // function 1056, 8267FA38
}
