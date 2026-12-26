#pragma once
// SHGame.SeqAct_StaticCamera: the player sees through a camera of the level, or as a film moves theirs, until the level's script or the
// player ends it. Those that are asked for at the same time wait for each other.

#include "fields.h"

namespace Native
{
    void AskForCamera(ScriptMachine& m, EngineState& state, ScriptObject& op);                 // 82C09180
    bool KeepCamera(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds);    // 82C09278: whether it is over
    void EndCamera(ScriptMachine& m, EngineState& state, ScriptObject& op);                    // function 464 (82C096E0)
}
