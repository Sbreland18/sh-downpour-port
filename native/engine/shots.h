#pragma once
// Weapons that shoot (SHGame.SHAttack_Fire): what they are loaded with, the flash and the sound, the bullets, and the shells that fly out.

#include "fields.h"

namespace Native
{
    void ReadyToShoot(ScriptMachine& m, EngineState& state, ScriptObject& shot, ScriptObject* weapon); // 82B076A8: with this weapon from now on, or none
    // 82AF4458: the weapon in the first hand goes off, at what `action`, an attack, is meant for. The bullets follow a little later.
    void Shoot(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action);
    void GoOnWithShot(ScriptMachine& m, EngineState& state, ScriptObject& shot, float seconds); // in each frame: the flash ends, the bullets fly
    void ThrowShell(ScriptMachine& m, EngineState& state, ScriptObject& shot);                  // 82B08590
}
