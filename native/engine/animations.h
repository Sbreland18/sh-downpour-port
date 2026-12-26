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
    int32_t LinkOf(ScriptMachine& m, ScriptObject& sequence, ScriptObject& mesh);

    void SetSequence(ScriptMachine& m, ScriptObject& node, ScriptName name);                 // function 380 of a node with a sequence
    void SetSequencePosition(ScriptMachine& m, EngineState& state, ScriptObject& node, float to, bool notifies); // function 384

    // Function 852 of an actor: how much each of a slot's channels counts, by the slot's name.
    using SlotWeights = std::vector<std::pair<ScriptName, std::vector<float>>>;
    void MixSlots(ScriptMachine& m, ScriptObject& actor, const SlotWeights& weights);

    void RegisterAnimations(ScriptMachine& machine, EngineState& state);
}
