#pragma once
// What a weapon changes in the animations of whoever holds it: the sets that they come from, and with them every node that plays one.

#include "fields.h"

#include <string>
#include <vector>

namespace Native
{
    // Function 768 of a title's mesh, 82BB0AA0: the animations for a weapon of this name, or without one ("None"); later, if a state of the person forbids it now.
    void SetWeapon(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptName name, bool force);
    // Function 772, 82BB0DD8: those for a death by a weapon of this name are added.
    void SetDeathAnimations(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptName name);
    // Function 776, 82BB0EE0: what is played between two weapons, or "None".
    ScriptName SwapAnimation(ScriptMachine& m, ScriptObject& mesh, ScriptName from, ScriptName to);
    bool KnowsWeapon(ScriptMachine& m, ScriptObject& mesh, ScriptName name); // function 764, 82BB09F8: whether there are animations for one
    // What an SHGame.SHInventory is called, as a name; "None" for nothing.
    ScriptName WeaponName(ScriptMachine& m, ScriptObject* item);
    std::vector<ScriptObject*> SetsForItem(ScriptMachine& m, ScriptObject& cache, const std::u16string& name); // 82BF5DA8: what the player's own cache holds for a thing with this name
    // 82BAD1D8: a node plays another sequence, which comes from `sets` (objects) alone if there are any.
    void SetSequenceFrom(ScriptMachine& m, EngineState& state, ScriptObject& node, ScriptName name, const ScriptArray* sets);
}
