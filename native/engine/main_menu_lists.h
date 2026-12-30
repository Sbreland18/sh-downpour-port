#pragma once
// What the main menu's pages ask for: saved games, statistics, things that were won, maps and languages (SHGame.GuiClient_Frontend).

#include "fields.h"

namespace Native
{
    ScriptObject* LanguagesOf(ScriptMachine& m, const EngineState& state); // the SHGame.LocalizationManager, or null. -31877:-16356
    void RegisterMenuLists(ScriptMachine& machine, EngineState& state);
}
