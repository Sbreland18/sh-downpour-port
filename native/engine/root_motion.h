#pragma once
// What an animation moves of the person that has it, and not only of the bones: the way and the turn of the root bone in this frame.

#include "poses.h"

namespace Native
{
    // 8270DD50. `root`: how far the animations have moved the root bone, in the axes of the mesh, if `moves`; a curve may take their place.
    // The actor moves at once, or the mesh keeps it (RootMotionDelta) until a pawn's next step.
    void MoveByRoot(ScriptMachine& m, EngineState& state, ScriptObject& mesh, BoneAtom& root, bool& moves, float seconds);

    // 8267D5C0: where a pawn wants to look, and how fast it turns there: in so much `time`, or as usual if that is below 0 and `as_usual`. False if it may not.
    bool WishRotation(ScriptMachine& m, ScriptObject& pawn, const Rotator& to, bool lock, bool unlock_when_reached, float time, bool as_usual);
}
