#pragma once
// Notes in animations: the moments on their way that they tell the rest of the game about.

#include "fields.h"

namespace Native
{
    // Function 284 of a note of one of the title's kinds, or for the scripts of a level, that `node` comes past. False if it is of another kind.
    bool HearNote(ScriptMachine& m, EngineState& state, ScriptObject& note, ScriptObject& node);

    // How a sound goes with what its person does: how long it takes to fade when the person goes, does not succeed or stops
    struct SoundEnds
    {
        float on_destroy = 0.0f, on_failure = 0.0f, on_stop = 0.0f;
        bool allows_overlaps = false, stops_previous = false;
    };
    bool MayBeHeardToo(ScriptMachine& m, ScriptObject& manager, const ScriptObject& actor); // 82C6A7F8: no sound of an actor's wants to be alone
    void KeepSound(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScriptObject& actor, ScriptObject* action, const SoundEnds& ends, ScriptObject& sound); // 82C6A598

    // 82C6A878: the sounds that notes started end with what their persons do.
    void TickNoteSounds(ScriptMachine& m, EngineState& state, ScriptObject& manager);
}
