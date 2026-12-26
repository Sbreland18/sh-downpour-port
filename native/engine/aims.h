#pragma once
// Where a person looks and aims, for the nodes of an animation tree that turn the head or a weapon there.

#include "engine.h"

namespace Native
{
    // Lets a SHGame.AnimNodeLook or SHGame.AnimNodeLookMulti follow its person for `seconds` (function 440).
    // `turned` is how the stage that the node is on turns the actor at this moment, or null.
    void FollowLook(ScriptMachine& m, const EngineState& state, ScriptObject& node, float seconds, const Quaternion* turned);
    // The angles that a OurGameAnim.AnimNodeUVMulti shows: to the side and up.
    struct Aim
    {
        float yaw = 0, pitch = 0;
    };
    Aim FollowAim(ScriptMachine& m, const EngineState& state, ScriptObject& node, float seconds, const Quaternion* turned);
}
