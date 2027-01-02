#pragma once
// What a character does with its animations: each stage of its tree (animation_stages.h) is in a state, such as standing or moving, and
// goes to another when an action (OurGameFramework.ActorAction) asks for that. States also turn and move their person.

#include "fields.h"

namespace Native
{
    // How far an action has come (m_Status)
    enum class ActionStatus : int32_t
    {
        New,
        Taken, // somebody has it in a queue
        Busy,  // it is being done
        Done,
        Failed,
    };

    // Function 660 of a mesh, 82A98570 and 82BAD3F8: every stage gets the action, unless the mesh does it by itself.
    void DoAction(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject* action);
    // Function 468 of a stage, 82A9B978: it goes through what it has been asked to do, now also `action` if there is one. True if it is in another state now.
    bool Process(ScriptMachine& m, EngineState& state, ScriptObject& stage, ScriptObject* action);
    // 82A97980: the first half of a mesh's frame. Afterwards the bones follow.
    void TickStates(ScriptMachine& m, EngineState& state, ScriptObject& mesh, float seconds);
    void StatesMove(ScriptMachine& m, EngineState& state, ScriptObject& mesh, float seconds); // function 316 of the states: after the pose is made, where they take the person
    // Function 664, 82A98180: soon nobody moves this mesh any more; it goes to its last state with `lasts`, and `stops` its animations then.
    void AskToEnd(ScriptMachine& m, ScriptObject& mesh, ScriptObject* action, bool lasts, bool stops);
    void EndStates(ScriptMachine& m, EngineState& state, ScriptObject& mesh); // function 712, 82A981E8
    void RestartStates(ScriptMachine& m, EngineState& state, ScriptObject& mesh); // function 668, 82A983B8: from the beginning again
    // Functions 796 and 800, 82BADD48 and 82BADE58: something else moves the mesh for a while, and no longer.
    void LeaveStates(ScriptMachine& m, EngineState& state, ScriptObject& mesh);
    void ReturnToStates(ScriptMachine& m, EngineState& state, ScriptObject& mesh);
    // 82A97DB8: the animation of `node`, on a branch of a stage, is over.
    void StatesHearOfEnd(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& stage, ScriptObject& branch, ScriptObject& node);

    void SetStyle(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject* style); // 82BB3360: another way of walking, a class
    void UpdateAiming(ScriptMachine& m, EngineState& state, ScriptObject& mesh);                  // 82BB2CE0: whether what is in the hand is aimed
    void StopAiming(ScriptMachine& m, ScriptObject& mesh, float seconds);                         // 82BB2930: it no longer is, after so long
    void UpdateLooking(ScriptMachine& m, const EngineState& state, ScriptObject& mesh);           // 82BB1CF0: where the head turns to

    // The states' own beginnings, for EnterState
    void EnterStandMiner(ScriptMachine& m, EngineState& state, ScriptObject& stand); // 82BEA3A0
    void EnterStand(ScriptMachine& m, EngineState& state, ScriptObject& stand); // 82BE89E0
    void EnterMove(ScriptMachine& m, ScriptObject& move);                       // 82BDBB20
}
