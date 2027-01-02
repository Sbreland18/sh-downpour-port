#pragma once
// What the film says that is over the screen while something is loaded: a piece of advice, and what the player waits for.

#include "fields.h"

#include <functional>
#include <string>
#include <vector>

namespace Native
{
    // All that may be said now. Nothing of the game is needed any more to choose from it.
    struct LoadingHints
    {
        std::vector<std::u16string> special; // about the monster that keeps killing the player
        std::vector<std::u16string> rare, usual;
        std::vector<std::u16string> of_chapter, for_all; // in case there is none of the others

        // "%loading_hint%", 82A3BA78 with 82B639E8 and 82A3BE80. `random`: the next number, not below 0
        std::u16string Choose(const std::function<int32_t()>& random) const;
        bool operator==(const LoadingHints&) const = default;
    };

    std::u16string ChapterOfHints(ScriptMachine& m, EngineState& state); // whose advice is given: that of the address, or "common"
    std::u16string Killer(ScriptMachine& m, EngineState& state);         // 82B63DB8: what killed the player at least three times on end, if they are dead or not there yet; in small letters
    LoadingHints HintsFor(ScriptMachine& m, EngineState& state, const std::u16string& chapter, const std::u16string& killer);
    std::u16string LoadingWord(ScriptMachine& m, EngineState& state);    // "%loading_text%", 82B638C0: that the game is loaded, or saved
}
