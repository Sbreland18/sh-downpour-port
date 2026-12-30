#pragma once
// What the player holds before the camera while a book is open (SHGame.GuiScenery): meshes that are part of the player, with an animation for each thing
// that is done with them, a way of the camera to look at them, and the screen whose film is painted on them.

#include "fields.h"

#include <array>

namespace Native
{
    ScriptObject* HolderOf(ScriptMachine& m, EngineState& state, ScriptObject& scenery); // 82AB9868: whose hands hold it, or would if it were open
    bool StartScenery(ScriptMachine& m, EngineState& state, ScriptObject& scenery);      // 82ABA7E0: its meshes go to that person; whether it can be shown
    void EndScenery(ScriptMachine& m, EngineState& state, ScriptObject& scenery);        // 82ABA918
    bool SceneryIsReady(ScriptMachine& m, ScriptObject& scenery);
    bool ShowScenery(ScriptMachine& m, EngineState& state, ScriptObject& scenery);       // 82ABAA18: whether it is or will be
    void HideScenery(ScriptMachine& m, EngineState& state, ScriptObject& scenery);       // 82ABABD8: when it has done what it does now
    void TickScenery(ScriptMachine& m, EngineState& state, ScriptObject& scenery, float seconds); // 82ABAFF0

    // Something it does next, by the variable with its animation; `page`: the number of what it means for a book (books.h). What a validator says no to is left out.
    void AddSceneryAction(ScriptMachine& m, ScriptObject& scenery, const char16_t* action, uint8_t mesh, ScriptObject* validator, int32_t page = 0); // 82AB99C8
    void DoSceneryAction(ScriptMachine& m, EngineState& state, ScriptObject& scenery, const char16_t* action, uint8_t mesh, int32_t page = 0); // 82AB98F8: instead of all that wait

    void SetPageAction(ScriptMachine& m, ScriptObject& scenery, int32_t page);           // for what it does now
    ScriptObject* ScreensOfPlayer(ScriptMachine& m, EngineState& state);                 // 82A35C18, 82ADA8B0: the first player's SHGame.GuiManagerSH

    // The camera
    bool SceneryIsNear(ScriptMachine& m, ScriptObject& scenery);
    void ZoomScenery(ScriptMachine& m, EngineState& state, ScriptObject& scenery, bool near_by);                // function 296
    void PanScenery(ScriptMachine& m, ScriptObject& scenery, std::array<float, 2> to, bool anyway);             // 300
    std::array<float, 2> PanOffset(const EngineState& state);                                                   // 304: parts of the way, from -1 to 1
    void SetPanOffset(ScriptMachine& m, EngineState& state, ScriptObject& scenery, std::array<float, 2> parts); // 308
    void ResetPan(ScriptMachine& m, ScriptObject& scenery);                                                     // 312

    void RegisterScenery(ScriptMachine& machine, EngineState& state);
}
