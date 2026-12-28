#pragma once
// Where a person's mesh is, which is not always where the person is.

#include "fields.h"

namespace Native
{
    // 82BAE1B8: the mesh of a person in this frame: its feet on the ground, though the person goes up or down in steps, and away from walls that what they hold would go into.
    void PlaceMeshOfPerson(ScriptMachine& m, EngineState& state, ScriptObject& mesh, float seconds);
}
