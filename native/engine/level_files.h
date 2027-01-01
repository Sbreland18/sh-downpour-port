#pragma once
// What the file of a level says about it besides its variables: its actors, its event graphs, its marks for those who walk by themselves, and
// the light that was worked out for places in the air.

#include "fields.h"

namespace Native
{
    // 825FEBB8 and 826018A0: a level that has just been loaded and is not in the world yet
    Level ReadLevel(ScriptMachine& m, ScriptObject& level);
    // The same, and remembers whether its package leaves out the stored light of others (flag 0x01000000: 82822070, 8281F868)
    Level ReadLevel(ScriptMachine& m, EngineState& state, ScriptObject& level);

    // 82448728, 82463278: the samples in cubes that are parted as soon as there are more than a few in one
    StoredLight SortLight(const Vector& low, const Vector& high, std::span<const LightSample> samples);
}
