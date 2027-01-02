#pragma once
// SHGame.SeqAct_StaticCamera: the player sees through a camera of the level, or as a film moves theirs, until the level's script or the
// player ends it. Those that are asked for at the same time wait for each other.

#include "fields.h"

namespace Native
{
    void AskForCamera(ScriptMachine& m, EngineState& state, ScriptObject& op);                 // 82C09180
    bool KeepCamera(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds);    // 82C09278: whether it is over
    // An output of one of a step's groups of links, by their names. 82BFA710, 82BFA610
    void FireNamedOf(ScriptMachine& m, ScriptObject& op, const std::u16string& group, const std::u16string& output);

    // Of a SHGame.DitherEffect. 82C2C5C8, 82C2CA98: how much of the player's person is left out of the picture, a few points of it or all
    void FadeIntoPoints(ScriptMachine& m, ScriptObject& effect, bool goes_on, float strength);
    ScriptObject* LinkCamera(ScriptMachine& m, EngineState& state, ScriptObject& camera, float seconds); // the player's looks from where an actor is; its SHGame.CameraModeLinked
    void LinkTo(ScriptMachine& m, ScriptObject& linked, ScriptObject& actor, const Vector& from_it, const Rotator& turned); // 82B4CF48: which one

    void CameraHearsBack(ScriptMachine& m, ScriptObject& op, ScriptObject& rule);              // function 448, 82C0B190: the key that leaves it
    void LeaveCameras(ScriptMachine& m, EngineState& state, bool with_controls_only);          // 82C09800: those that show, or only those that the player may end
    void EndCamera(ScriptMachine& m, EngineState& state, ScriptObject& op);                    // function 464 (82C096E0)
}
