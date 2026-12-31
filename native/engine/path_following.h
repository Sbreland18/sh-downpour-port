#pragma once
// How a character walks along the path that its mind has found: a point on the path is ahead of the body, and the body is steered towards it.

#include "fields.h"

namespace Native
{
    // The turn of SHGameAI.SHAIServicePathFollowingSteering2 after the brain's, 82CFE178, and that of the older SHAIServicePathFollowingSteering, 82CFCD88
    void FollowPath(ScriptMachine& m, EngineState& state, ScriptObject& service);
    void BeginToSteer(ScriptMachine& m, EngineState& state, ScriptObject& service); // 82CFCD08: the older one begins

    bool PathFits(ScriptMachine& m, EngineState& state, ScriptObject& rule, ScriptObject& path); // whether a path is as an SHGameAI.SHAIPathRule wants it. 82C9E4D0
}
