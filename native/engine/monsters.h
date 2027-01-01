#pragma once
// What some monsters do besides their animations: the wave that the Bogeyman's hammer sends over the ground, the one around him when he calls for help,
// and the scream that stuns.

#include "engine.h"
#include "fields.h"

namespace Native
{
    // An effect at a point of his mesh began or ended (socket_effects.h); the blow of the hammer and the call for help begin with theirs. 82C25E90
    void TellBogeyman(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& holder, size_t effect);

    // Once in each frame, before what all people do
    void TickBogeyman(ScriptMachine& m, EngineState& state, ScriptObject& person, float seconds); // 82C26098
    void TickScream(ScriptMachine& m, EngineState& state, ScriptObject& person);                  // 82C27EA8
}
