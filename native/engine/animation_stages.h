#pragma once
// The states of a character's animations: a OurGameAnim.AnimStageNode holds branches of the body, and the state it is in says which of them moves the bones.

#include "animation_trees.h"

#include <functional>
#include <optional>

namespace Native
{
    // 82A98D18: a stage begins in the first state of its graph.
    void StartStage(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& stage);
    // 82A8A930: all states that can be reached from the first one of a graph, which comes first.
    std::vector<ScriptObject*> StatesOf(ScriptMachine& m, ScriptObject& graph, bool marks = true);
    // 82A9A310: the branch of a stage with a name, or null.
    ScriptObject* BranchNamed(ScriptMachine& m, ScriptObject& stage, ScriptName name);
    // 82A9A550: goes over to a child of a branch within `seconds`, if its description or an animation says no other time. `plays`: its animations begin,
    // but for those that loop if not `anew`. `exact`: in that time whatever they say.
    void PlayBranch(ScriptMachine& m, EngineState& state, ScriptObject& stage, int32_t branch, int32_t child, float seconds, bool plays, bool anew, bool exact);
    // Function 468 of a branch, 82A9E528: the same for one that is on a stage; its animations begin.
    void PlayOnBranch(ScriptMachine& m, EngineState& state, ScriptObject& branch, int32_t child, float seconds, bool plays = true, bool anew = true, bool exact = false);
    // 82A97F80: the stage of a mesh with a name, or null.
    ScriptObject* StageNamed(ScriptMachine& m, ScriptObject& mesh, ScriptName name);
    std::optional<BoneAtom> StoredBone(ScriptMachine& m, ScriptObject& stage, ScriptName bone); // 82A9B908: where a stage has kept a bone, if it has
    // 82A980E8: the branch with a name of the first stage of a mesh that has one, or null.
    ScriptObject* AnyBranchNamed(ScriptMachine& m, ScriptObject& mesh, ScriptName name);
    // 82A9E5A8: the last child of a branch with a name, or -1.
    int32_t ChildNamed(ScriptMachine& m, ScriptObject& branch, ScriptName name, bool else_first = true); // "None" is the first child, unless `else_first` is false: function 476
    // 82A9A9D0: the branch that a stage went over to last, or null.
    ScriptObject* LastBranch(ScriptMachine& m, ScriptObject& stage);
    // 82A9A950: a stage lets go of the bones, in the time that it has for that or in `seconds`.
    void FadeStage(ScriptMachine& m, ScriptObject& stage, float seconds);
    // Function 336 of a stage, 82A9AF48: how much each of its branches counts now.
    void TickStage(ScriptMachine& m, const EngineState& state, ScriptObject& stage, float seconds);

    // 826F1F00: lets a control take hold of its bone or let go, and those behind it that follow.
    void SetControl(ScriptMachine& m, ScriptObject& control, bool on);
    // 82BB2F70: the left hand on a weapon, unless a state has other plans for it.
    void SetLeftHand(ScriptMachine& m, ScriptObject& mesh, bool on, bool force);
    uint32_t Forbids(ScriptMachine& m, ScriptObject& state); // function 404 of a state: what else the person may not do meanwhile, a bit for each thing
    // 82BB18A8: the head turns to what the person looks at. 82BB1A48: it lets go.
    void LetLook(ScriptMachine& m, ScriptObject& mesh, bool force);
    void PlayAll(ScriptMachine& m, EngineState& state, ScriptObject& node); // 824E7C60: every animation below a node, from its start
    void StopLooking(ScriptMachine& m, ScriptObject& mesh);
    bool TurnsHead(ScriptMachine& m, ScriptObject& control); // whether a control does that

    // The first stage of a mesh's tree, or null; and what lies under a stage, its last child, if that is one.
    ScriptObject* FirstStage(ScriptMachine& m, ScriptObject& mesh);
    ScriptObject* StageBelow(ScriptMachine& m, ScriptObject& stage);
    // The state that a stage is in, or that it is on its way with.
    ScriptObject* StateNow(ScriptMachine& m, ScriptObject& stage);
    // Function 404 of the states of a mesh, together: a bit for each thing that its person may or may not do. 82BB3EB0; 82BB3DD8 asks for some of them.
    uint32_t AllForbid(ScriptMachine& m, ScriptObject& mesh);
    bool IsForbidden(ScriptMachine& m, ScriptObject& mesh, uint32_t what);
    // A mesh's way of walking (SHGame.LocomotionStyle) as its class describes it, or null.
    ScriptObject* StyleOf(ScriptMachine& m, ScriptObject& mesh);
    // Every control of single bones in a mesh's tree, with the bone that it moves.
    void EachControl(ScriptMachine& m, ScriptObject& mesh, const std::function<void(ScriptObject& control, ScriptName bone)>& what);
    void JoinState(ScriptMachine& m, ScriptObject& state, ScriptObject& stage); // function 304 of a state: it is one of this stage's from now on
    // Function 328 of a state: it begins.
    void EnterState(ScriptMachine& m, EngineState& engine, ScriptObject& state);
}
