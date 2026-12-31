#pragma once
// The parts of a level that come and go while the game goes on (Engine.LevelStreaming). One that is loaded takes several frames to enter the
// world, a few milliseconds in each.

#include "fields.h"

namespace Native
{
    // 827640A8: each part of the world is loaded, shown, hidden or given back, as it is wanted now
    void UpdateStreaming(ScriptMachine& m, EngineState& state);

    // 82763F70: a level that was asked for has been loaded. All parts of the world that wait for its package get it.
    void LevelHasCome(ScriptMachine& m, EngineState& state, const std::u16string& package, ScriptObject* level);

    // 82762E58: the loaded level of a part enters the world, or goes on with that. Whether it is there says the part's bIsVisible.
    void AddToWorld(ScriptMachine& m, EngineState& state, ScriptObject& part, const Vector& moved = {});
    void TakeFromWorld(ScriptMachine& m, EngineState& state, ScriptObject& part); // 827638C8; not while another one enters

    // 82763CD0, before everything that nobody needs is cleared away: the levels of the parts that are no longer wanted belong to nobody from now on
    void GiveBackLevels(ScriptMachine& m, EngineState& state);

    // Steps of any level that enters, which the first one of a world takes at once (world_loading.h)
    void EnterAll(ScriptMachine& m, EngineState& state, Level& level, bool bodies); // the parts of its actors, 825FFF48, or their solid bodies, 827A5238
    void StartActors(ScriptMachine& m, EngineState& state, Level& level);           // 826019E8
    void BeginLevel(ScriptMachine& m, EngineState& state, Level& level);            // 82601BA8
    void SortActors(ScriptMachine& m, Level& level);                                // 825FF1B8: first those that never move, and of these first those that only this computer knows

    // Function 356 of a step of an event graph: it is about to go with its level. A graph tells all that is in it.
    void StepGoes(ScriptMachine& m, EngineState& state, ScriptObject& op);
    void ForgetWays(ScriptMachine& m, EngineState& state, ScriptObject& controller, const ScriptObject& level); // function 1052 of a controller, 82541268: ways through a level that goes
}
