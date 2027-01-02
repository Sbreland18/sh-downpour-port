// What a stage needs to know of somebody who is not the player and walks (SHGame.AnimStateLocomotion). character_walks.cpp
#pragma once

#include "engine.h"

namespace Native::Persons
{
    enum class WalkerSays
    {
        Ask,   // the ways out of the state decide
        No,    // it has no use for the action
        Later, // the action waits until they have turned to their target
    };
    WalkerSays LocomotionAnswers(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action);
    WalkerSays MinerCrawlAnswers(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action); // character_miners.cpp: a miner on the ceiling
    void LocomotionHearsNote(ScriptMachine& m, ScriptObject& state); // an AnimNotifySHInfo for the end of a turn
}
