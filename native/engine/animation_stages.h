#pragma once
// The states of a character's animations: a OurGameAnim.AnimStageNode holds branches of the body, and the state it is in says which of them moves the bones.

#include "animation_trees.h"

namespace Native
{
    // 82A98D18: a stage begins in the first state of its graph.
    void StartStage(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& stage);
    // 82A8A930: all states that can be reached from the first one of a graph, which comes first.
    std::vector<ScriptObject*> StatesOf(ScriptMachine& m, ScriptObject& graph);
    // 82A9A310: the branch of a stage with a name, or null.
    ScriptObject* BranchNamed(ScriptMachine& m, ScriptObject& stage, ScriptName name);
    // 82A9A550: goes over to a child of a branch within `seconds`, if its description or an animation says no other time. `plays`: its animations begin,
    // but for those that loop if not `anew`. `exact`: in that time whatever they say.
    void PlayBranch(ScriptMachine& m, EngineState& state, ScriptObject& stage, int32_t branch, int32_t child, float seconds, bool plays, bool anew, bool exact);
    // Function 468 of a branch, 82A9E528: the same for one that is on a stage; its animations begin.
    void PlayOnBranch(ScriptMachine& m, EngineState& state, ScriptObject& branch, int32_t child, float seconds);
    // 82A97F80: the stage of a mesh with a name, or null.
    ScriptObject* StageNamed(ScriptMachine& m, ScriptObject& mesh, ScriptName name);
    // 82A9E5A8: the last child of a branch with a name, or -1.
    int32_t ChildNamed(ScriptMachine& m, ScriptObject& branch, ScriptName name);
    // 82A9A9D0: the branch that a stage went over to last, or null.
    ScriptObject* LastBranch(ScriptMachine& m, ScriptObject& stage);
    // 82A9A950: a stage lets go of the bones, in the time that it has for that or in `seconds`.
    void FadeStage(ScriptMachine& m, ScriptObject& stage, float seconds);
    // Function 336 of a stage, 82A9AF48: how much each of its branches counts now.
    void TickStage(ScriptMachine& m, ScriptObject& stage, float seconds);

    // 826F1F00: lets a control take hold of its bone or let go, and those behind it that follow.
    void SetControl(ScriptMachine& m, ScriptObject& control, bool on);
    // 82BB2F70: the left hand on a weapon, unless a state has other plans for it.
    void SetLeftHand(ScriptMachine& m, ScriptObject& mesh, bool on, bool force);
    // 82BB18A8: the head turns to what the person looks at.
    void LetLook(ScriptMachine& m, ScriptObject& mesh, bool force);
}
