#pragma once
// The big Wheelman, the last enemy but one (SHGame.SHPawnBoss_WheelmanBigBase): things fly around him and then at the player, lightning strikes near the
// player, and he strikes with his hand.

#include "engine.h"
#include "fields.h"

namespace Native
{
    // 82C2B968: he begins an action. False if it is one like everybody's.
    bool WheelmanDoes(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& action);
    // An effect at a point of his mesh began or ended (socket_effects.h): that is when his attacks really begin. 82C29D00
    void TellWheelman(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& holder, size_t effect, bool started);
    // Once in each frame, in place of what all people do. 82C2A3F8
    void TickWheelman(ScriptMachine& m, EngineState& state, ScriptObject& person, float seconds);

    void SwitchAll(ScriptMachine& m, EngineState& engine, ScriptObject& boss, const char16_t* list, bool on); // 82C29488, animation_notes.cpp: what hangs on his hand
}
