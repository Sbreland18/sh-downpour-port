#pragma once
// Where a person looks and aims, for the nodes of an animation tree that turn the head or a weapon there.

#include "engine.h"
#include "vector_math.h"

namespace Native
{
    Vector NearestOnWay(const Vector& a, const Vector& b, const Vector& to); // 8234F230: the nearest place on the way from `a` to `b`

    Rotator ToRotator(const Vector& v); // the angles that turn forwards to where a vector points. 8234EF90

    Vector AlongArc(const Vector& from, const Vector& to, float part); // 82B91D10: between two directions

    bool LookAlong(Matrix& to, const Vector& way, const Vector& origin); // 82B91E78: axes with X along `way`; false, and nothing changed, if it is nowhere

    // Two angles: to the side and up.
    struct Aim
    {
        float yaw = 0, pitch = 0;
    };
    // Where its person looks or aims, as the mesh or a bone of it sees it; straight ahead without a person.
    Aim LookedAt(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Quaternion* turned); // for AnimNodeLook, in radians (function 448)
    Aim AimedAt(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Quaternion* turned);  // for AnimNodeLookMulti, in degrees

    // Where the hands of somebody aim, by what their mesh does now: a stage's branch "Aim", or else straight ahead. 82BB2BB8, function 760 of a person's mesh
    Vector HandsAhead(ScriptMachine& m, const EngineState& state, ScriptObject& mesh);

    // Lets a SHGame.AnimNodeLook or SHGame.AnimNodeLookMulti follow its person for `seconds` (function 440).
    // `turned` is how the stage that the node is on turns the actor at this moment, or null.
    void FollowLook(ScriptMachine& m, const EngineState& state, ScriptObject& node, float seconds, const Quaternion* turned);
    // What a OurGameAnim.AnimNodeUVMulti shows.
    Aim FollowAim(ScriptMachine& m, const EngineState& state, ScriptObject& node, float seconds, const Quaternion* turned);
}
