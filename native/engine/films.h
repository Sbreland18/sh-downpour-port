#pragma once
// The levels' films: steps of an event graph that move, show and change things along tracks over time (the original's
// USeqAct_Interp with its UInterpGroup and UInterpTrack).

#include "sequences.h"

namespace Native::Steps
{
    void StartFilm(ScriptMachine& m, EngineState& state, ScriptObject& film);              // function 384: 825D4920
    bool RunFilm(ScriptMachine& m, EngineState& state, ScriptObject& film, float seconds); // function 380: 825D4CD0; true once it is over
    void EndFilm(ScriptMachine& m, EngineState& state, ScriptObject& film);                // function 388: 825D4E50

    // A group alone, for something else that plays it, such as a camera.
    void PlayGroup(ScriptMachine& m, EngineState& state, ScriptObject& group, ScriptObject& definition, ScriptObject* actor); // function 300: 825D7830
    void HaltGroup(ScriptMachine& m, EngineState& state, ScriptObject& group);                                               // function 304: 825D7A28

    // The points of a camera's path (SHGame.InterpTrackCameraPath); for a number that has none, zero.
    int32_t CameraPoints(ScriptMachine& m, ScriptObject& track);                       // 825E6428
    float CameraPointTime(ScriptMachine& m, ScriptObject& track, int32_t i);           // 82B432B0
    Vector CameraPoint(ScriptMachine& m, ScriptObject& track, int32_t i);
    Vector AlongCamera(ScriptMachine& m, ScriptObject& track, float time);             // 82B432E8
    Quaternion TurnAlongCamera(ScriptMachine& m, ScriptObject& track, float time);     // 82B43628

    // 82696928's half for an actor that a film moves: false if none does. `moved` tells whether it is somewhere else now.
    bool MoveByFilm(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds, bool& moved);
}
