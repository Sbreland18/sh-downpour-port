#pragma once
// The start of a mesh's animation tree: which nodes it has and in which order they work, and what each of them does before its first tick.

#include "fields.h"

namespace Native
{
    // 82711A90; `again`: also if the tree has been started before.
    void StartTree(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool again);
    // Function 304: plays all animations at and below a node, from `start` seconds on, or backwards from as much before their end.
    void PlayAnimation(ScriptMachine& m, EngineState& state, ScriptObject& node, bool loops, float rate, float start);
    // Function 308: stops them where they are.
    void StopAnimation(ScriptMachine& m, ScriptObject& node);
    // 82A9E098: a node and all below it, but for what stages carry.
    std::vector<ScriptObject*> NodesBelow(ScriptMachine& m, ScriptObject* node);
    // 82AA0A30: nothing below a branch of the body leads back to a stage any more. 82AA0930: all free places below it do.
    void TakeOffStage(ScriptMachine& m, ScriptObject& node, int32_t branch);
    void PutOnStage(ScriptMachine& m, ScriptObject& node, int32_t branch);
    // Function 464 of a list of nodes, 824EF7B0: goes to another child within `seconds`.
    void ChooseChild(ScriptMachine& m, EngineState& state, ScriptObject& list, int32_t to, float seconds);
    // 824E95B8: what the start of every node begins with.
    void StartAnyNode(ScriptMachine& m, ScriptObject& mesh, ScriptObject& node);
    // Function 316: what one node does then.
    void StartNode(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node);
}
