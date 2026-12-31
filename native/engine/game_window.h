#pragma once
// The game's window (Engine.GameViewportClient) with its layers that listen to keys, and the players in front of it (Engine.LocalPlayer)

#include "fields.h"

namespace Native
{
    void RegisterWindow(ScriptMachine& machine, EngineState& state);
}
