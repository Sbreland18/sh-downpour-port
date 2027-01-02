#pragma once
// Animation trees of their own for meshes: a mesh gets a copy of the tree that its template names, with all nodes, controls and states.

#include "fields.h"

namespace Native
{
    // 82AA5008: a copy of a whole tree. `outer`: what it belongs to, if anything.
    ScriptObject& CopyTree(ScriptMachine& m, EngineState& state, ScriptObject& tree, ScriptObject* outer);
    // 827118A0: gives a mesh a copy of `tree_template` in place of the tree that it has, and starts it; null: no tree.
    void GiveTree(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject* tree_template);

    void DropTree(ScriptMachine& m, EngineState& state, ScriptObject& mesh); // 82706EF8: nothing is left of the tree that it has

    void RegisterTrees(ScriptMachine& machine, EngineState& state);
}
