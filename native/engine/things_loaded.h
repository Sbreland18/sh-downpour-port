#pragma once
// What some things of the game do right after they are read from a package: they find out whether all that they need is there, and bring what an older
// editor wrote up to date. (Function 6 of each class, PostLoad)

#include "fields.h"

namespace Native
{
    // After the actor, component or step itself was loaded. `state`: also what others keep about it
    void ThingLoaded(ScriptMachine& m, ScriptObject& thing, EngineState* state);
}
