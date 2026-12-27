#pragma once
// What passes in an animation tree while a frame goes by: how much each node counts, how far each animation is, and how strong each control.

#include "fields.h"

namespace Native
{
    // 82708B08: all nodes of a mesh that count for something, from the root down.
    void TickTree(ScriptMachine& m, EngineState& state, ScriptObject& mesh, float seconds);
    // 8270C160: and the controls that move single bones.
    void TickControls(ScriptMachine& m, ScriptObject& mesh, float seconds);

    // 824EA370: each child of a node counts for its part of the node.
    void PassWeights(ScriptMachine& m, ScriptObject& node);
}
