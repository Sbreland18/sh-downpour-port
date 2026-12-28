#pragma once
// What the hands attack with, when an animation says that it is time (SHGame.SHInventoryController).

#include "fields.h"

namespace Native
{
    // 82AF4110: the weapon in the first hand flies to where `action`, an attack, wants it. `time` is where in the animation that is.
    void ThrowWeapon(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action, float time);

    Vector UnitVector(const Vector& v, float squared); // `squared`: the square of its length
    Vector DirectionNear(ScriptMachine& m, const Vector& way, float spread); // 82A02848: by chance. `spread` at a distance of 100.
}
