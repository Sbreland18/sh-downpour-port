#pragma once
// SHGame.Crosshair: the mark in the middle of the picture for aiming. Drawing it is the interface's work.

#include "fields.h"

#include <array>

namespace Native
{
    void ChooseCrosshair(ScriptMachine& m, ScriptObject& mark, ScriptName which); // function 308, 82AE4EC8
    void TickCrosshair(ScriptMachine& m, EngineState& state, ScriptObject& mark); // function 284, 82AE4BA8
    bool ShowCrosshair(ScriptMachine& m, const EngineState& state, ScriptObject& mark); // 292, 82AE4C60; whether it is there now
    void HideCrosshair(ScriptMachine& m, EngineState& state, ScriptObject& mark);       // 296, 82AE4D20
    void PutCrosshairAt(ScriptMachine& m, EngineState& state, ScriptObject& mark, const Vector& place); // 304, 82AE4E20: over a place in the level
    void ColourCrosshair(ScriptMachine& m, ScriptObject& mark, const std::array<float, 4>& colour);     // 316, 82AE4F98
    void SizeCrosshair(ScriptMachine& m, ScriptObject& mark, float size);                               // 320, 82AE5010

    void RegisterCrosshair(ScriptMachine& machine, EngineState& state);
}
