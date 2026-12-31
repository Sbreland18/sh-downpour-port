#pragma once
// Blows: how a weapon is formed, how an animation swings it, and who is near enough to be hit
// (SHGame.SHAttack_Melee, SHMeleeWeaponDamageModel and MeleeAttackCache).

#include "fields.h"

#include <vector>

namespace Native
{
    struct Broken; // weapon_breaks.h

    // 82B0F280: the form of a weapon, by its mesh. It is found out once, and somebody more uses it now. `socket` is empty for a mesh of its own.
    ScriptObject& FormOf(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptName socket);
    // 82B08A78: a blow begins to hurt. `now` and `noted`: where in the animation of `node` its mesh is, and where the note is. `harm`: what kind of harm, or null for the weapon's.
    void BeginBlow(ScriptMachine& m, EngineState& state, ScriptObject& blow, ScriptObject* action, ScriptObject& node, float now, float noted, ScriptObject* harm);
    void EndBlow(ScriptMachine& m, ScriptObject& blow); // 82B08E70
    // 82B08CC0: a blow goes on (blow_hits.cpp). What its weapon meets on the way is hurt, and the weapon wears off.
    // True if that breaks it: `left` is what the hand holds from now on.
    bool GoOnWithBlow(ScriptMachine& m, EngineState& state, ScriptObject& blow, float seconds, Broken& left);

    void ForgetOldBlows(ScriptMachine& m, ScriptObject& cache); // 82B0F318: what is known of animations and weapons that nobody uses any more

    // A piece of a weapon's edge on a short piece of its way
    struct Stroke
    {
        Vector a, b;        // its ends
        float extent = 0.0f;
        float time = 0.0f;  // since the last time that the weapon was followed
        int32_t part = 0;   // of the weapon's form
    };
    std::vector<Stroke> FollowSwing(ScriptMachine& m, EngineState& state, ScriptObject& model, float seconds); // 82B0A788
    Vector SpeedOfSwing(ScriptMachine& m, ScriptObject& model, const Stroke& at);                             // 82B0B0F0
}
