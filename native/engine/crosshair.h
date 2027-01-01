#pragma once
// SHGame.Crosshair: the mark in the middle of the picture for aiming. Drawing it is the interface's work.

#include "fields.h"

#include <array>
#include <optional>

namespace Native
{
    void ChooseCrosshair(ScriptMachine& m, ScriptObject& mark, ScriptName which); // function 308, 82AE4EC8
    void TickCrosshair(ScriptMachine& m, EngineState& state, ScriptObject& mark); // function 284, 82AE4BA8
    bool ShowCrosshair(ScriptMachine& m, const EngineState& state, ScriptObject& mark); // 292, 82AE4C60; whether it is there now
    void HideCrosshair(ScriptMachine& m, EngineState& state, ScriptObject& mark);       // 296, 82AE4D20
    void PutCrosshairAt(ScriptMachine& m, EngineState& state, ScriptObject& mark, const Vector& place); // 304, 82AE4E20: over a place in the level
    // 82A37DF8: where a place in the level is on the screen as the player sees it now, from its upper left corner (0) to the lower right one (1); nothing behind them
    std::optional<std::array<float, 2>> OnScreen(ScriptMachine& m, EngineState& state, ScriptObject& player, const Vector& place);
    // The same for somebody who sees so many degrees from left to right, on a screen that is `shape` as high as it is wide
    std::optional<std::array<float, 2>> PlaceOnScreen(const Vector& eye, const Rotator& turn, float width_angle, float shape, const Vector& place);
    void ColourCrosshair(ScriptMachine& m, ScriptObject& mark, const std::array<float, 4>& colour);     // 316, 82AE4F98
    void SizeCrosshair(ScriptMachine& m, ScriptObject& mark, float size);                               // 320, 82AE5010

    void RegisterCrosshair(ScriptMachine& machine, EngineState& state);
}
