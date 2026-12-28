#pragma once
// The joints between the bodies of a mesh's bones, and the springs that pull such a body to a place.

#include "solid_bodies.h"

namespace Native
{
    // The Engine.RB_ConstraintInstance of a mesh hold its bodies together as their Engine.RB_ConstraintSetup say. Part of 8277C830, and 8279C680.
    // Joints that something else made are made again.
    void JoinBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh);
    // What an Engine.RB_ConstraintInstance stands for; 0 if there is none
    SolidWorld::Id JointOf(EngineState& state, const ScriptObject& instance);
    // Joints with springs turn the bones to where the animation has them. 82778A10
    void LeadJoints(ScriptMachine& m, EngineState& state, ScriptObject& mesh);
    // The springs of a mesh's joints, on or off; part of 82BB0120 and 82BB05C8
    void DriveJoints(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool on);
    // ... and how strong they are, for an Engine.PhysicsAssetInstance. 8277D618
    void ScaleJoints(ScriptMachine& m, EngineState& state, ScriptObject& bones, float spring, float damping, float most);

    // The body of a bone is pulled to a place, or no longer. 8277B908
    void SpringBody(ScriptMachine& m, EngineState& state, ScriptObject& instance, bool linear, bool angular, const Matrix& place);
    void SetSpring(ScriptMachine& m, EngineState& state, ScriptObject& instance, float linear, float linear_damping, float angular, float angular_damping); // 8277BBA0
    void LeadSpring(ScriptMachine& m, EngineState& state, ScriptObject& instance, const Matrix& place); // 8277BC80
}
