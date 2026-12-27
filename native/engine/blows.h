#pragma once
// Blows: how a weapon is formed, how an animation swings it, and who is near enough to be hit
// (SHGame.SHAttack_Melee, SHMeleeWeaponDamageModel and MeleeAttackCache).

#include "fields.h"

namespace Native
{
    // 82B0F280: the form of a weapon, by its mesh. It is found out once, and somebody more uses it now. `socket` is empty for a mesh of its own.
    ScriptObject& FormOf(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptName socket);
    // 82B08A78: a blow begins to hurt. `now` and `noted`: where in the animation of `node` its mesh is, and where the note is. `harm`: what kind of harm, or null for the weapon's.
    void BeginBlow(ScriptMachine& m, EngineState& state, ScriptObject& blow, ScriptObject* action, ScriptObject& node, float now, float noted, ScriptObject* harm);
    void EndBlow(ScriptMachine& m, ScriptObject& blow); // 82B08E70
}
