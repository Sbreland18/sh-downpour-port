#pragma once
// People who fall down like a doll: the solid bodies of their bones move them, held together by joints (solid_joints.h).

#include "solid_bodies.h"

namespace Native
{
    // A person falls down, or is moved by the game again. False if they cannot.
    bool FallAsDoll(ScriptMachine& m, EngineState& state, ScriptObject& pawn);    // function 976: 82773B08, 82C163B0
    bool EndDoll(ScriptMachine& m, EngineState& state, ScriptObject& pawn);       // function 980: 82773D90, 82C16420

    // The same for the mesh of a character. `animated`: springs in the joints turn the bones as the animation has them; `root`: one pulls the hips too.
    bool StartDoll(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool animated, bool root); // function 728, 82BAFCA0
    void SteerDoll(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool root); // 82BB0120
    void LoosenDoll(ScriptMachine& m, EngineState& state, ScriptObject& mesh);           // 82BB05C8: no springs any more
    void FollowAnimation(ScriptMachine& m, EngineState& state, ScriptObject& mesh);      // 82BAFD68: the hips are pulled as the animation moves them

    void LeadFixed(ScriptMachine& m, EngineState& state, ScriptObject& mesh); // the game leads all of its bodies again, but for those that are always free

    ScriptObject* BodyOfBone(ScriptMachine& m, ScriptObject& mesh, ScriptName bone); // 8277DFB8: its Engine.RB_BodyInstance, or null

    void RegisterRagdolls(ScriptMachine& machine, EngineState& state);
}
