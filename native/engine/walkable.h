#pragma once
// Whether somebody could go straight to a place: they are moved there step by step in thought, up steps, down edges and over what they can jump on.

#include "fields.h"

namespace Native
{
    // 825435B0, function 1068 of a pawn: whether they could go straight to `place`. 0 if not, else what they would do on the way.
    enum StraightWay : uint32_t { kOnFoot = 1, kByFlying = 2, kBySwimming = 4, kByJumping = 8 };
    uint32_t CanWalkTo(ScriptMachine& m, EngineState& state, ScriptObject& pawn, Vector place);

    // Function 924, 826842B0: how fast to jump off at `from` to come down at `place`. False if they can't jump that far; then it is as well as they can.
    // `falling`: they have to be on their way down when they get there
    bool SuggestJump(ScriptMachine& m, EngineState& state, ScriptObject& pawn, const Vector& place, const Vector& from, bool falling, Vector& velocity);

    void RegisterWalking(ScriptMachine& machine, EngineState& state);
}
