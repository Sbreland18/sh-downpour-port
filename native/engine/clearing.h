#pragma once
// What nobody needs any more goes. From time to time, and when another map comes, the engine looks from the things that always stay to all that they
// know, and to what those know. Whatever it does not come to is gone.

#include "fields.h"

#include <vector>

namespace Native
{
    // 82377AE8: the objects in memory that nobody needs. Who still knows one that has gone already (IsLeaving) forgets it.
    std::vector<ScriptObject*> FindUnneeded(ScriptMachine& m, EngineState& state);
    // What each of them does before it goes (function 28 of an object, BeginDestroy): it leaves the world and the lists of others.
    void SayGoodbye(ScriptMachine& m, EngineState& state, const std::vector<ScriptObject*>& unneeded);
    std::vector<const char16_t*> WhoSaysGoodbye(); // the classes whose objects do something then
    // 823788C8: all that nobody needs goes, and its memory is free again. EngineState::always says what stays anyway. The original gives the memory back
    // bit by bit in later frames unless `whole`; here nothing depends on when, so it is always done at once.
    void Clear(ScriptMachine& m, EngineState& state);
    // Something else may still know a part of a level that went away: a shake of the camera, for example, knows the script that it belongs to. That part
    // stays then, without whatever it knew. Of `all`, what has gone in this way, and what is inside of it, is taken away here, so that it can be read again.
    void TakeLeftOvers(ScriptMachine& m, EngineState& state, const std::vector<ScriptObject*>& all);
}
