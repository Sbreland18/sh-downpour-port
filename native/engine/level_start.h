#pragma once
// What the engine does to a level's objects between reading them and the first tick.

#include "engine.h"

namespace Native
{
    // Function 24 of every class, called for each object once all of a package is read. It may be called only once.
    void AfterLoading(ScriptMachine& machine, ScriptObject& object, EngineState* state = nullptr); // `state`: for what remembers how it was left

    // 826D5088 for a level's event graph (a Sequence) and those inside it, in the order of 826D5458: finds the variables that others
    // name, drops links without variables, and tells the events' owners about them.
    void StartSequence(ScriptMachine& machine, ScriptObject& sequence, EngineState* state = nullptr); // `state` for films that play already

    // Steps of 82762E58, which adds a streamed level: its graph goes into that of the level that streams it, or else into the world's.
    void JoinSequence(ScriptMachine& machine, ScriptObject& sequence, ScriptObject& around);
    bool Streams(ScriptMachine& machine, ScriptObject& world_info, std::u16string_view package);
}
