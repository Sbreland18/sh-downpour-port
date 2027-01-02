#pragma once
// The player's camera (SHGame.SHPlayerCamera): its ways to look at the player (SHGame.CameraMode), one of which is active while others
// fade; the paths that it can follow; and films for a camera (Engine.CameraAnim), such as its shaking.

#include "fields.h"

namespace Native
{
    ScriptObject* PlayerCameraOf(ScriptMachine& m, EngineState& state); // 82C08020: the first player's

    // Ways to look. Classes, as the steps and scripts name them.
    ScriptObject* ActiveMode(ScriptMachine& m, ScriptObject& camera);                                                              // function 928
    ScriptObject* ModeOf(ScriptMachine& m, ScriptObject& camera, const ScriptObject* cls);                                         // function 936: its mode of a class
    void ZoomCamera(ScriptMachine& m, EngineState& state, ScriptObject& camera, bool on, float time); // function 956, 82B46A48
    ScriptObject* SetMode(ScriptMachine& m, EngineState& state, ScriptObject& camera, const ScriptObject* cls, float blend_time); // function 924
    void TurnMode(ScriptMachine& m, ScriptObject& mode, const Rotator& to);                                                        // function 288 of a mode
    Rotator BetweenTurns(const Rotator& from, const Rotator& to, float part);                                                      // 82B92358: the shorter way around
    void Freeze(ScriptMachine& m, ScriptObject& camera, bool frozen);                                                              // function 940

    // The player looks through an actor of the level, or no longer. An SHCameraActor has its own way of passing over.
    struct Passage
    {
        float seconds = 0.0f;
        uint8_t kind = 1; // Engine.Camera.EViewTargetBlendFunction
        float exponent = 2.0f;
    };
    // 8251A8B8: looks at something else, or at the player if that is nothing; it may take a while to get there.
    void SetView(ScriptMachine& m, EngineState& state, ScriptObject& camera, ScriptObject* what, const Passage& how, bool locks);
    ScriptObject* ViewOf(ScriptMachine& m, EngineState& state, ScriptObject& camera);                                    // 8251AE20: what it looks at, or soon will
    void LookThrough(ScriptMachine& m, ScriptObject& camera, ScriptObject* actor, const Passage& how);                   // function 988
    void LookAway(ScriptMachine& m, EngineState& state, ScriptObject& camera, ScriptObject* actor, const Passage& how); // function 992

    // Films that move a camera (Engine.CameraAnim)
    struct CameraFilm
    {
        ScriptObject* film = nullptr;
        float blend_in = 0.0f, blend_out = 0.0f;
        bool loops = false;
        float lasts = 0.0f;
        float rate = 1.0f, scale = 1.0f;
        bool anywhere = false; // begins somewhere in it
        bool only_once = true; // one that plays already goes on instead
    };
    bool ShakeCamera(ScriptMachine& m, EngineState& state, ScriptObject& camera, int32_t strength); // function 948, 82B46778: with one of its four films
    ScriptObject* PlayCameraFilm(ScriptMachine& m, EngineState& state, ScriptObject& camera, const CameraFilm& how); // function 896
    void StopCameraFilm(ScriptMachine& m, EngineState& state, ScriptObject& film, bool at_once = true);              // function 908

    ScriptObject* FollowPath(ScriptMachine& m, EngineState& state, ScriptObject& camera, ScriptObject* path); // 82B45BE8
    void LeavePath(ScriptMachine& m, ScriptObject& camera, ScriptObject& path);                               // 82B45D98

    void CameraTeleported(ScriptMachine& m, ScriptObject& camera, const Vector& by, const Rotator& turn); // function 952: the player is moved and turned at once

    void TurnCamera(ScriptMachine& m, EngineState& state, ScriptObject& camera, float seconds, Rotator& view, Rotator& input); // function 964: by the sticks. camera_turns.cpp
    Rotator LookFromEyes(ScriptMachine& m, ScriptObject& actor, const Rotator& now);                        // 82B922A8: where an actor looks

    void RegisterPlayerCamera(ScriptMachine& machine, EngineState& state);
    void RegisterCameraFrame(ScriptMachine& machine, EngineState& state); // camera_frame.cpp

    // The step SHGame.SeqAct_PlayerCamera: 82C080A0
    void ChangePlayerCamera(ScriptMachine& m, EngineState& state, ScriptObject& op);
}
