#pragma once
// What the player has earned, kept and shown by the port's own list and pop-up (runtime/kernel/achievements.h, runtime/gpu/achievement_popup.h).

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>

namespace Native::Show
{
    using Earned = std::map<int32_t, uint64_t>; // by the platform's number for each: when, in 100 ns since 1601

    // What the file of the player knows; an empty name: nothing is kept. `data` has the names and pictures (tools/xex_unpack.py --resource); without a name for it, none can be shown. Throws if that cannot be read
    Earned KeepAchievements(const std::filesystem::path& file, const std::filesystem::path& data);
    void KeepNew(const Earned& now); // writes down those that are new, and lets the pop-up show them
}
