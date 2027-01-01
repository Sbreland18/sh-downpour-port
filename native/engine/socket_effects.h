#pragma once
// SHGame.SocketDataInstanceComponent: what the points of somebody's mesh have for them, such as the sparks and the sound with which a body dissolves.
// The script has no way to read these (Instances), so they are kept in EngineState::socket_effects.

#include "engine.h"
#include "fields.h"

namespace Native
{
    void AttachSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder, ScriptObject& socket);             // 82BAB930
    void StartSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder, ScriptName which);                  // 82BABB40; with no name all of them
    void StopSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder, ScriptName which, bool only_sounds); // 82BABC78; so too
    void RemoveSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder);                                   // 82BABA58
    void TickSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder, float seconds);                      // 82BABDB8

    // One of them that somebody leads through the world after it began at its point: functions 12, 82BAB620, and 16, 82BAB6E8. Where the point is now: 82712090
    Vector PlaceOfEffect(ScriptMachine& m, const EngineState& state, const EngineState::SocketEffect& effect);
    void LeadEffect(ScriptMachine& m, EngineState& state, EngineState::SocketEffect& effect);
    void MoveEffect(ScriptMachine& m, EngineState::SocketEffect& effect, const Vector& to);
    void StopEffect(ScriptMachine& m, EngineState& state, EngineState::SocketEffect& effect); // function 4, 82BAB570
}
