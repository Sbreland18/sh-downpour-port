#pragma once
// The client of the main menu's and the pause menu's screen (SHGame.GuiClient_Frontend). Its pages are films of their own: one is seen at a time, and
// a pile of them says where the player comes back to.

#include "fields.h"

namespace Native
{
    void OpenMenuPages(ScriptMachine& m, EngineState& state, ScriptObject& client);                 // function 572, 82ABEE70: when its screen gets the keys
    void TickMenuPages(ScriptMachine& m, EngineState& state, ScriptObject& client, float seconds);  // 568, 82ABEDF0
    void CleanMenuPages(ScriptMachine& m, EngineState& state, ScriptObject& client);                // 308, 82ABEEF0: its screen goes away
    void ShowMenuPage(ScriptMachine& m, EngineState& state, ScriptObject& client, ScriptName page); // 384, 82ABFB18
    void LeaveMenuPage(ScriptMachine& m, EngineState& state, ScriptObject& client);                 // 388, 82ABFCE0: back to the one before, or out of the menu

    void StopMenuKeys(ScriptMachine& m, EngineState& state, ScriptObject& client);                 // 82ABF268: nobody gets keys until the next page is there

    void ForgetChapterInAddress(ScriptMachine& m, EngineState& state); // 8275E138: the address of the map no longer says which chapter

    void RegisterMainMenu(ScriptMachine& machine, EngineState& state);
}
