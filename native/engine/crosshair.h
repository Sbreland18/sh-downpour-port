#pragma once
// SHGame.Crosshair: the mark in the middle of the picture for aiming. Drawing it is the interface's work.

#include "fields.h"

namespace Native
{
    void ChooseCrosshair(ScriptMachine& m, ScriptObject& mark, ScriptName which); // function 308, 82AE4EC8
    void TickCrosshair(ScriptMachine& m, ScriptObject& mark);                     // function 284, 82AE4BA8

    void RegisterCrosshair(ScriptMachine& machine, EngineState& state);
}
