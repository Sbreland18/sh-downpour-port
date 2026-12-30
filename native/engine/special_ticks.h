#pragma once
// What a few kinds of actors do in their turns besides what every actor does.

#include "fields.h"

namespace Native
{
    void TickFootSteps(ScriptMachine& m, EngineState& state, ScriptObject& manager, float seconds); // 82C2E888: old sounds and splashes of feet
    void PushWater(ScriptMachine& m, EngineState& state, ScriptObject& surface);                    // 828EFC88: whoever moves in it makes waves
    void TickNoisyEffect(ScriptMachine& m, EngineState& state, ScriptObject& emitter, float seconds); // 82A60A58: particles with a sound
    void LeadPlayer(ScriptMachine& m, EngineState& state, ScriptObject& double_, float seconds);    // 82C737F0: the player goes where the one goes who acts in their place
}
