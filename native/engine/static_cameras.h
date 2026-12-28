#pragma once
// SHGame.SeqAct_StaticCamera: the player sees through a camera of the level, or as a film moves theirs, until the level's script or the
// player ends it. Those that are asked for at the same time wait for each other.

#include "fields.h"

namespace Native
{
    void AskForCamera(ScriptMachine& m, EngineState& state, ScriptObject& op);                 // 82C09180
    bool KeepCamera(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds);    // 82C09278: whether it is over
    // An output of one of a step's groups of links, by their names. 82BFA710, 82BFA610
    void FireNamedOf(ScriptMachine& m, ScriptObject& op, const std::u16string& group, const std::u16string& output);

    void EndCamera(ScriptMachine& m, EngineState& state, ScriptObject& op);                    // function 464 (82C096E0)
}
