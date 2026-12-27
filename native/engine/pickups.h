#pragma once
// Things of the inventory that lie in the level: SHGame.SHPickup, an actor around one thing that somebody dropped, threw or put there, and
// SHGame.SHPickupFactory, a place where the level lays one out.

#include "fields.h"

namespace Native
{
    // 82AF0B18: where a thing that `person` lets go of can lie without being in something else: where it is, or beside them. False if it is not where
    // it was, at their own place if nothing else is free.
    bool FindFreePlace(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& item, Vector& at, Rotator& turned);

    // 82AF7B28 and 82C330A0: the pickup around a thing. Null if there is no room for it; `anywhere`: that does not matter.
    ScriptObject* LayOut(ScriptMachine& m, EngineState& state, ScriptObject& creater, ScriptObject& item, const Vector& at, const Rotator& turned, bool anywhere);
    void LetFall(ScriptMachine& m, EngineState& state, ScriptObject& pickup, const Vector& velocity, const Vector& spin, float fast_for = -1.0f); // 82C33578. So long it looks for others along its way
    void LetFly(ScriptMachine& m, EngineState& state, ScriptObject& pickup, const Vector& velocity, const Vector& spin);  // 82C33628: thrown, so that it hits persons too

    // 82BA3088: what lay there is in the person's hand now, and the pickup or the place where it was is told.
    void TakeFromLevel(ScriptMachine& m, EngineState& state, ScriptObject& action);

    void ForgetPickup(ScriptMachine& m, EngineState& state, ScriptObject& pickup); // 82C33778: it goes, and nobody knows of it any more

    void EnableBodies(ScriptMachine& m, EngineState& state, ScriptObject& item, bool fast, bool free); // 82AFFBB0: a thing's own solid bodies

    void RegisterPickups(ScriptMachine& machine, EngineState& state);
}
