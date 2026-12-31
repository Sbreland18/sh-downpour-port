#pragma once
// The levels' films: steps of an event graph that move, show and change things along tracks over time (the original's
// USeqAct_Interp with its UInterpGroup and UInterpTrack).

#include "sequences.h"

namespace Native::Steps
{
    void StartFilm(ScriptMachine& m, EngineState& state, ScriptObject& film);              // function 384: 825D4920
    bool RunFilm(ScriptMachine& m, EngineState& state, ScriptObject& film, float seconds); // function 380: 825D4CD0; true once it is over
    void EndFilm(ScriptMachine& m, EngineState& state, ScriptObject& film);                // function 388: 825D4E50
    void AddPlayerToFilm(ScriptMachine& m, EngineState& state, ScriptObject& film, ScriptObject* player); // SeqAct_Interp.AddPlayerToDirectorTracks
    void ResumeFilm(ScriptMachine& m, EngineState& state, ScriptObject& film);             // function 360, 825D3308: as its level begins, if it plays already
    void ShowElsewhere(ScriptMachine& m, EngineState& state, ScriptObject& film);          // makes the actor that tells other machines of it, and tells it
    void JumpInFilm(ScriptMachine& m, EngineState& state, ScriptObject& film, float to, bool jump); // SeqAct_Interp.SetPosition, 825D6848: to another moment of it, now
    // The command CancelMatinee, 8269F940: films with this player that may be left out go to their ends, if they have lasted for so many seconds
    void LeaveOutFilms(ScriptMachine& m, EngineState& state, ScriptObject& controller, float seconds);
    void ForgetFilm(ScriptMachine& m, EngineState& state, ScriptObject& film);             // 825D5FE0: its groups let go of whom they are about

    // A group alone, for something else that plays it, such as a camera.
    void PlayGroup(ScriptMachine& m, EngineState& state, ScriptObject& group, ScriptObject& definition, ScriptObject* actor); // function 300: 825D7830
    void HaltGroup(ScriptMachine& m, EngineState& state, ScriptObject& group);                                               // function 304: 825D7A28

    void UpdateFilmGroup(ScriptMachine& m, EngineState& state, ScriptObject& group, float time, bool jump); // function 284: 825D6E48
    ScriptObject* FilmActorOf(ScriptMachine& m, ScriptObject& group); // whom it is about, or null
    // 82696338, function 560 of an actor: to where a track of a movement has it at a moment. Whether it is somewhere else then.
    bool MoveAlong(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& track, ScriptObject& instance, float time, float seconds);

    // What a film does with an actor (825D6650), or null.
    ScriptObject* InstanceFor(ScriptMachine& m, ScriptObject& film, ScriptObject& actor);
    // Where the animations of a group (some of its Engine.InterpTrackAnimControl) have a bone at a moment, as the one that carries it sees it. False if there is none for it. 82BE2660
    bool BoneInFilm(ScriptMachine& m, const std::vector<ScriptObject*>& tracks, float time, ScriptName bone, bool raw, BoneAtom& at);

    // 826D78D0: the variables of an event graph with a name, each once; `everywhere` also of the graphs in it
    void VariablesNamed(ScriptMachine& m, ScriptObject& graph, ScriptName name, bool everywhere, std::vector<ScriptObject*>& found);

    // The points of a camera's path (SHGame.InterpTrackCameraPath); for a number that has none, zero.
    int32_t CameraPoints(ScriptMachine& m, ScriptObject& track);                       // 825E6428
    float CameraPointTime(ScriptMachine& m, ScriptObject& track, int32_t i);           // 82B432B0
    Vector CameraPoint(ScriptMachine& m, ScriptObject& track, int32_t i);
    Vector AlongCamera(ScriptMachine& m, ScriptObject& track, float time);             // 82B432E8
    Quaternion TurnAlongCamera(ScriptMachine& m, ScriptObject& track, float time);     // 82B43628

    Vector TurningSpeed(const Rotator& from, const Rotator& to, float seconds); // 826897F8: how fast something turns
    // 82696928's half for an actor that a film moves: false if none does. `moved` tells whether it is somewhere else now.
    bool MoveByFilm(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds, bool& moved);
}
