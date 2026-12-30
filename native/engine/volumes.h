#pragma once
// Pieces of a level that hold a part of its space (Engine.Volume), and what is in them.

#include "engine.h"

namespace Native
{
    // Whether a place is on the inner side of a brush, which is `world` in the world. 82619EC0
    bool IsInBrush(const BrushTree& brush, const Matrix& world, const Vector& place);

    // Whether a place is in a volume, whatever that runs into. 82693290
    bool IsInVolume(ScriptMachine& m, const EngineState& state, ScriptObject& volume, const Vector& place);

    // Engine.Volume.Encompasses and EncompassesPoint
    void RegisterVolumes(ScriptMachine& machine, EngineState& state);
}
