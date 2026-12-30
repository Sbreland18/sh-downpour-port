#pragma once
// What the hands attack with, when an animation says that it is time (SHGame.SHInventoryController).

#include "fields.h"

#include <optional>

namespace Native
{
    // 82AF4110: the weapon in the first hand flies to where `action`, an attack, wants it. `time` is where in the animation that is.
    void ThrowWeapon(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action, float time);

    Vector UnitVector(const Vector& v, float squared); // `squared`: the square of its length

    // 82BB37D0: how fast a bone moves in an animation, over the last four hundredths of a second before `time`. `first`: where the mesh sees it at that time.
    Vector SpeedOfBoneIn(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node, const char16_t* bone, float time, Vector* first = nullptr);
    // 82B064D0: when and where something that flies at `speed`, after it waited so long, meets what goes from `at` with `way` in each second. This is exact
    // only for what comes straight nearer or goes straight away: the original leaves a part out of the root.
    struct Meeting
    {
        float time;
        Vector place;
    };
    std::optional<Meeting> Meet(const Vector& from, float speed, float wait, const Vector& at, const Vector& way);
    std::optional<Vector> Arc(const Vector& from, const Vector& to, float time); // 82B06620: how something has to start to come down at `to` after some time. Nothing if that is too steep.

    Vector DirectionNear(ScriptMachine& m, const Vector& way, float spread); // 82A02848: by chance. `spread` at a distance of 100.
}
