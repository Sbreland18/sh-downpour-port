#pragma once
// Things that the player can find in the levels and that stay found in every later game (SHGame.Collectibles, one of the engine's subsystems).

#include "fields.h"

namespace Native
{
    ScriptObject* Collectibles(ScriptMachine& m, EngineState& state);                                         // 82B9DED0: null if there are none
    int32_t UnlockedCollectibles(ScriptMachine& m, ScriptObject& things);                                      // 82B9E370: a bit for each that is found
    void SetCollectibles(ScriptMachine& m, ScriptObject& things, int32_t found);                               // 82B9E2A0: the other way round
    void UnlockCollectible(ScriptMachine& m, EngineState& state, ScriptObject& things, int32_t which); // 82B9DFB0

    // The pictures of the gallery (SHGame.Gallery), each for something that was done once in any game
    void BeginGallery(ScriptMachine& m, ScriptObject& gallery);                      // function 292, 82AEF520
    void TickGallery(ScriptMachine& m, EngineState& state, ScriptObject& gallery); // 288, 82AEF6F0: what was counted meanwhile may bring one

    // SeqAct_UnlockCollectibleItem and SeqCond_IsCollectibleItemUnlocked, by the original's function
    bool ActivateCollectibleStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
}
