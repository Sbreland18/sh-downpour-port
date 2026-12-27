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
}
