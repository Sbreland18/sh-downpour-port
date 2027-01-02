#pragma once
// How the bodies of the player and the characters move by themselves: on the ground, in steps that their animations give, and through the air.

#include "world_checks.h"

namespace Native
{
    void PerformPawnPhysics(ScriptMachine& m, EngineState& state, ScriptObject& pawn, float seconds);             // function 496 of a pawn, 8268A7E8
    void StartPawnPhysics(ScriptMachine& m, EngineState& state, ScriptObject& pawn, float seconds, int32_t turn); // function 1164, 8268AAD8
    void PawnHitWall(ScriptMachine& m, EngineState& state, ScriptObject& pawn, const LineHit& hit);              // function 508, 8268F3D8
    // Function 512, 82690278: `seconds` are left of the frame, and this was the `turn`th part of it.
    void PawnLands(ScriptMachine& m, EngineState& state, ScriptObject& pawn, const Vector& normal, ScriptObject* floor, float seconds, int32_t turn);

    // Function 548, 8268EC98 and for a pawn 8268E6D0: over what was `hit` if it is low, else along it. `left`: the rest of the way; `down` and `ahead`: of length 1.
    void StepOver(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& down, const Vector& ahead, const Vector& left, LineHit& hit);

    bool HasGround(ScriptMachine& m, EngineState& state, ScriptObject& pawn, float reach); // 82C217D0: something to stand on within `reach` below
    // 82C1E888: where somebody wants to go (MoveVelocity) turns along the walls that are there in the next `seconds`, and is none if they come nowhere.
    void TryWalking(ScriptMachine& m, EngineState& state, ScriptObject& pawn, float seconds);
}
