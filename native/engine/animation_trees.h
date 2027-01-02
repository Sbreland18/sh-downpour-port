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
    void StopAnimation(ScriptMachine& m, EngineState& state, ScriptObject& node);
    // An animation of the player can move the camera with a film of its own.
    ScriptObject* CameraMovedBy(ScriptMachine& m, ScriptObject& node);                   // 824E7AC0: that of the player whose body plays it
    void StartCameraFilm(ScriptMachine& m, EngineState& state, ScriptObject& node);      // 824E7D18
    void EndCameraFilm(ScriptMachine& m, EngineState& state, ScriptObject& node);        // 824E7DE0
    // 82A9E098: a node and all below it, but for what stages carry.
    std::vector<ScriptObject*> NodesBelow(ScriptMachine& m, ScriptObject* node);
    // 82AA0A30: nothing below a branch of the body leads back to a stage any more. 82AA0930: all free places below it do.
    void TakeOffStage(ScriptMachine& m, ScriptObject& node, int32_t branch);
    void PutOnStage(ScriptMachine& m, ScriptObject& node, int32_t branch);
    // Function 464 of a list of nodes, 824EF7B0: goes to another child within `seconds`.
    void ChooseChild(ScriptMachine& m, EngineState& state, ScriptObject& list, int32_t to, float seconds);
    // 82A8B1B0: the same for the title's own kinds of choices.
    void BeginChoice(ScriptMachine& m, ScriptObject& node, int32_t to);
    // For AnimNodeRandom. 824F66B0: the child to play next. 824F69C0: plays it, `seconds` until it counts alone, and `late` seconds after it should have begun.
    int32_t PickRandom(ScriptMachine& m, ScriptObject& node);
    void PlayRandom(ScriptMachine& m, EngineState& state, ScriptObject& node, float seconds, float late);
    // 82A8D580: another child of an AnimNodeBlendRandom, not `last` if the node wants that; `plays`: its animations begin.
    void ChooseRandom(ScriptMachine& m, EngineState& state, ScriptObject& node, int32_t last, bool plays);
    // Function 328 of a node: its mesh has other animation sets now.
    void RenewNode(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node);
    void RenewAnimations(ScriptMachine& m, EngineState& state, ScriptObject& mesh); // 827160D0: all of them, unless the tree only starts now
    ScriptObject* FirstAbove(ScriptMachine& m, ScriptObject& node); // the first node that it is a child of, or null
    // 82A9FA58: the branch of the body that a node is in, and which of its children leads there; or null.
    ScriptObject* BranchAbove(ScriptMachine& m, ScriptObject& node, int32_t& index);
    // 824E95B8: what the start of every node begins with.
    void StartAnyNode(ScriptMachine& m, ScriptObject& mesh, ScriptObject& node);
    // Function 316: what one node does then.
    void StartNode(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node);
}
