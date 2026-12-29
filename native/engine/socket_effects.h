#pragma once
// SHGame.SocketDataInstanceComponent: what the points of somebody's mesh have for them, such as the sparks and the sound with which a body dissolves.
// The script has no way to read these (Instances), so they are kept in EngineState::socket_effects.

#include "fields.h"

namespace Native
{
    void AttachSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder, ScriptObject& socket);             // 82BAB930
    void StartSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder, ScriptName which);                  // 82BABB40; with no name all of them
    void StopSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder, ScriptName which, bool only_sounds); // 82BABC78; so too
    void RemoveSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder);                                   // 82BABA58
    void TickSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder, float seconds);                      // 82BABDB8
}
