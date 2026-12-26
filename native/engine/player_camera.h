#pragma once
// The player's camera (SHGame.SHPlayerCamera): its ways to look at the player (SHGame.CameraMode), one of which is active while others
// fade; the paths that it can follow; and films for a camera (Engine.CameraAnim), such as its shaking.

#include "fields.h"

namespace Native
{
    ScriptObject* PlayerCameraOf(ScriptMachine& m, EngineState& state); // 82C08020: the first player's

    // Ways to look. Classes, as the steps and scripts name them.
    ScriptObject* ActiveMode(ScriptMachine& m, ScriptObject& camera);                                                              // function 928
    ScriptObject* ModeOf(ScriptMachine& m, ScriptObject& camera, const ScriptObject* cls);                                         // function 936
    ScriptObject* SetMode(ScriptMachine& m, EngineState& state, ScriptObject& camera, const ScriptObject* cls, float blend_time); // function 924
    void TurnMode(ScriptMachine& m, ScriptObject& mode, const Rotator& to);                                                        // function 288 of a mode
    void Freeze(ScriptMachine& m, ScriptObject& camera, bool frozen);                                                              // function 940

    ScriptObject* FollowPath(ScriptMachine& m, EngineState& state, ScriptObject& camera, ScriptObject* path); // 82B45BE8
    void LeavePath(ScriptMachine& m, ScriptObject& camera, ScriptObject& path);                               // 82B45D98

    void CameraTeleported(ScriptMachine& m, ScriptObject& camera, const Vector& by, const Rotator& turn); // function 952: the player is moved and turned at once

    void RegisterPlayerCamera(ScriptMachine& machine, EngineState& state);

    // The step SHGame.SeqAct_PlayerCamera: 82C080A0
    void ChangePlayerCamera(ScriptMachine& m, EngineState& state, ScriptObject& op);
}
