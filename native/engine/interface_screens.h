#pragma once
// The screens of the interface (OurGameGFx.GuiScreen): menus, books, the bag, puzzles. Each has a film, a client that the film's scripts call, and
// a place on the pile of their manager (OurGFxGuiManager), which lets them fade in and out, says which of them gets the player's keys and stops the
// game under them.

#include "fields.h"

#include <span>
#include <optional>
#include <string>
#include <vector>

namespace Native
{
    // ---- The manager ----
    enum class ScreenState : uint8_t { Gone = 0, Closed = 1, Under = 2, Aside = 3, Open = 4 }; // under another one; aside for a question to the player
    ScriptObject* ScreensOf(ScriptMachine& m, ScriptObject& controller); // 82A381E0: the manager of the window that somebody plays in
    void TickScreens(ScriptMachine& m, EngineState& state, ScriptObject& manager, float seconds);                                    // function 284, 82A3A098
    bool ScreenIsOpen(ScriptMachine& m, ScriptObject& manager, ScriptName name);                                                     // 288, 82A3A100
    // `kind`: what the new one is made like, which gives it its name; `handler` hears its commands first (OurGameGFx.GuiCommandHandler)
    ScriptObject* OpenScreen(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScriptObject* kind, ScriptObject* handler); // 292, 82A3A130
    void CloseScreen(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScriptObject* kind, bool at_once);                 // 296, 82A3A1F8
    void FocusScreen(ScriptMachine& m, ScriptObject& manager, ScriptObject* kind, bool focused);                                     // 300, 82A3A320
    void CloseAllScreens(ScriptMachine& m, EngineState& state, ScriptObject& manager);                                               // 304, 82A39448
    bool ScreensLetTheGameGoOn(ScriptMachine& m, ScriptObject& manager);                                                             // 308, 82A3A2B8
    void ArrangeScreens(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScreenState to);                                // 316, 82A39BF8 and 82AB8F40

    void SceneryActs(ScriptMachine& m, ScriptObject& manager, bool acts);                                                            // 320, 82AB8D00: of SHGame.GuiManagerSH

    // ---- The player's bag, SHGame.SHInventoryUI ----
    ScriptObject* BagScreen(ScriptMachine& m, EngineState& state);              // 82AE0480: of the game
    bool OpenBag(ScriptMachine& m, EngineState& state, ScriptObject& bag);      // function 300, 82AE0640: whether it is open now
    void CloseBag(ScriptMachine& m, EngineState& state, ScriptObject& bag);     // 304, 82AE06B8

    // ---- One screen ----
    bool ScreenShows(ScriptMachine& m, EngineState& state, ScriptObject& screen, float strength);                     // 300, 82A39108 and 82C6F590; whether it has a film that can
    bool PrepareScreen(ScriptMachine& m, EngineState& state, ScriptObject& screen);                                   // 308, 82A38868 and 82C6F238: gets it its film and its client
    // What a film of the interface asks of the screen that it belongs to. 304, 82A391F8 and 82AD5960; whether somebody did something
    bool ScreenCommand(ScriptMachine& m, EngineState& state, ScriptObject& screen, const ScriptObject* film, const std::u16string& command, const std::u16string& values);

    // ---- Steps of level scripts that open them: screen_steps.cpp, by the original's functions ----
    bool ActivateScreenStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function); // GuiScreen, IsGuiScreenOpen, GuiCloud, Frontend, InteractiveDialogue
    std::optional<bool> UpdateScreenStep(ScriptMachine& m, ScriptObject& op, uint32_t function, float seconds);
    bool DeactivateScreenStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    void RegisterScreenSteps(ScriptMachine& machine);

    // What the films of the player's own screens ask their clients for (SHGame.GuiClientSH and those made from it)
    void RegisterScreenClients(ScriptMachine& machine, EngineState& state);
    void RegisterInterfaceScreens(ScriptMachine& machine, EngineState& state);
}
