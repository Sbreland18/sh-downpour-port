#pragma once
// What the hands attack with, when an animation says that it is time (SHGame.SHInventoryController).

#include "fields.h"

namespace Native
{
    // 82AF4110: the weapon in the first hand flies to where `action`, an attack, wants it. `time` is where in the animation that is.
    void ThrowWeapon(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action, float time);
}
