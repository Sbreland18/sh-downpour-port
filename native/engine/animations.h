#pragma once
// Animations: which sequence a mesh's node plays and where in it, and what films do with it. Poses are not made here.

#include "fields.h"

#include <map>
#include <vector>

namespace Native
{
    // 827005F0 over a list of sets: the sequence with a name, from the last set that has it.
    ScriptObject* SequenceNamed(ScriptMachine& m, const ScriptArray& sets, ScriptName name);

    // 827006A0: which of its set's tracks moves which bone of a mesh; found once for each mesh.
    int32_t LinkOf(ScriptMachine& m, const EngineState& state, ScriptObject& sequence, ScriptObject& mesh);

    void SetSequence(ScriptMachine& m, const EngineState& state, ScriptObject& node, ScriptName name);                 // function 380 of a node with a sequence
    void SetSequencePosition(ScriptMachine& m, EngineState& state, ScriptObject& node, float to, bool notifies); // function 384

    void ForgetPose(ScriptMachine& m, ScriptObject& node); // 824E4288: the pose that a node made last no longer holds
    void SetOff(ScriptMachine& m, EngineState& state, ScriptObject& node, float way); // 824E7430, 824E77E0: everything that its sequence sets off on its way
    float EndsBefore(ScriptMachine& m, ScriptObject& node); // 82A90120: how long before its end a sequence is over

    // Groups of nodes that keep step. 824F0EE8: which of a tree's groups has a name, or -1
    int32_t GroupNamed(ScriptMachine& m, ScriptObject& tree, ScriptName name);
    float RateOf(ScriptMachine& m, ScriptObject& node);                 // function 452, 824E8148: how many of its seconds pass in one
    float TimeLeft(ScriptMachine& m, ScriptObject& node);               // function 460, 824E8288: until it is at its end
    float PartNow(ScriptMachine& m, ScriptObject& node);                // function 448, 824E80A0: how far it is, as its group counts
    float PositionAt(ScriptMachine& m, ScriptObject& node, float part); // function 444, 824E8030: and the other way round

    // Function 852 of an actor: how much each of a slot's channels counts, by the slot's name.
    using SlotWeights = std::vector<std::pair<ScriptName, std::vector<float>>>;
    void MixSlots(ScriptMachine& m, ScriptObject& actor, const SlotWeights& weights);

    void RegisterAnimations(ScriptMachine& machine, EngineState& state);
}
