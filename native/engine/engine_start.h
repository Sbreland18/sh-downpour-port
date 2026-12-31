#pragma once
// How the engine starts (SHGame.SHGameEngine.Init, 82B64348), once the packages are there that it begins with: its texts, its services, who keeps lists for
// the whole game, the window with the interface, and the first player. The first map is the caller's: GoTo with FirstMap (engine_turn.h).

#include "fields.h"
#include "map_address.h"

namespace Native
{
    void StartEngine(ScriptMachine& m, EngineState& state);
    MapAddress FirstMap(ScriptMachine& m); // 825BF82C: the settings call it LocalMap; the menu, which they call Map, comes after it

    void MakePresence(ScriptMachine& m, EngineState& state); // 82B9D750: what the player's friends are told about where they are
    // 82C52A98: a package of texts in the language of the game. False if there is none.
    bool LoadTexts(ScriptMachine& m, EngineState& state, ScriptObject& manager, const std::u16string& name);
    // 82C53938: something in a level (SHGame.LocalizationResourceReferencer) that needs such packages as long as it is there
    void LoadTextsOf(ScriptMachine& m, EngineState& state, ScriptObject& holder);
}
