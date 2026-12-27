#pragma once
// What the things of a level let somebody do with them (SHGame.SHInteractionInterface): each says in which ways it can be used by whoever
// stands there now. The numbers are those of the interface's functions in the original.

#include "fields.h"

#include <vector>

namespace Native
{
    bool CanBeUsed(ScriptMachine& m, ScriptObject& what); // whether it has the interface at all

    // 20: adds the ways in which somebody can use something now
    void OffersOf(ScriptMachine& m, EngineState& state, ScriptObject& what, ScriptObject& who, std::vector<ScriptObject*>& found);

    void BeginChoice(ScriptMachine& m, ScriptObject& what); // 36: the player would use it now
    void EndChoice(ScriptMachine& m, ScriptObject& what);   // 40
    bool GlowsWhenChosen(ScriptMachine& m, ScriptObject& what); // 44
    bool GlowsNearby(ScriptMachine& m, ScriptObject& what);     // 48
}
