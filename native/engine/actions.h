#pragma once
// What characters do and what is done to them (OurGameFramework.ActorAction and its many kinds, SHGame.PawnAction...): what happens before one
// begins, when it does, and when it is over. The scripts of a person's turn (SHGame.SHPawn.PreProcessActions and what follows it) decide when that is.

#include "fields.h"

namespace Native
{
    // The strength somebody has while none of what they do is a blow, or while one is. 82C19D58
    int32_t BlowsGoingOn(ScriptMachine& m, ScriptObject& person);
    void ShowHealthOf(ScriptMachine& m, EngineState& state, ScriptObject& player); // the end of 82C253D0: how much they bleed, and whether they are dead
    void ShowHurt(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& action); // how it is seen and heard that somebody is hurt
    void EndAction(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& action); // function 1336 of a person, 82C14F20: it is over, well or not
    void RegisterActions(ScriptMachine& machine, EngineState& state);
}
