#pragma once
// Skeletons whose hands and feet reach for places: a OurGameAnim.IKSkeleton has bones of its own, tasks for some of them and a solver.

#include "fields.h"

namespace Native
{
    // Function 284, 82AA8248: a skeleton takes over where the bones of a mesh are now, and its tasks where theirs should be.
    void StartSkeleton(ScriptMachine& m, const EngineState& state, ScriptObject& skeleton, ScriptObject& mesh);
}
