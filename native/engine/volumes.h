#pragma once
// Pieces of a level that hold a part of its space (Engine.Volume), and what is in them.

#include "engine.h"

namespace Native
{
    struct Plane
    {
        Vector normal;
        float distance = 0; // from the middle, along the normal
    };
    // A plane put in its place. `of_normals`: the NormalMatrix of `world`. `mirrored`: that turns things inside out. 823D2530
    Plane Placed(const Plane& plane, const Matrix& world, const Matrix& of_normals, bool mirrored);

    // Whether a place is on the inner side of a brush, which is `world` in the world. 82619EC0
    bool IsInBrush(const BrushTree& brush, const Matrix& world, const Vector& place, int32_t* last = nullptr); // `last`: twice the last node, and 1 if in front of it

    // Whether a place is in a volume, whatever that runs into. 82693290
    bool IsInVolume(ScriptMachine& m, const EngineState& state, ScriptObject& volume, const Vector& place);

    // Engine.Volume.Encompasses and EncompassesPoint
    void RegisterVolumes(ScriptMachine& machine, EngineState& state);
}
