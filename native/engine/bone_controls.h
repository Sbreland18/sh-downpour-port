#pragma once
// What moves a bone besides the animations: hands that reach for something, heads that look and arms that point there.

#include "fields.h"

namespace Native
{
    // 8270AF70: lets the controls that a tree has for a bone move it, once it and the bones that carry it are where the animations have them.
    // `seen`: whether the mesh was drawn lately. `after`: only those that wait until solid bodies have moved the bones, and otherwise only the others.
    void MoveBoneByControls(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& tree, uint8_t bone, bool seen, bool after = false);
}
