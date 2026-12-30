#pragma once
// How a character walks along the path that its mind has found: a point on the path is ahead of the body, and the body is steered towards it.

#include "fields.h"

namespace Native
{
    void FollowPath(ScriptMachine& m, EngineState& state, ScriptObject& service); // 82CFE178: the turn of SHGameAI.SHAIServicePathFollowingSteering2, after the brain's
}
