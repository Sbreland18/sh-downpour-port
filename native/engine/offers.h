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
    bool CanBegin(ScriptMachine& m, EngineState& state, ScriptObject& place, ScriptObject* who); // 12, of an SHGame.ActionPoint2: 82B1C9A0, whether there is somewhere for somebody to begin
    ScriptObject* UseOf(ScriptMachine& m, ScriptObject& what); // 16: how it is used now, or null
    bool GlowsNearby(ScriptMachine& m, ScriptObject& what);     // 48
}
