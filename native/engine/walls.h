#pragma once
// A level's walls that are made of brushes: lines through them, places in them, and their solid body. Few levels have any.

#include "world_checks.h"

namespace Native
{
    // 8261B528: a line, or a box of half the size `extent` along it, through the planes of an Engine.Model. Nothing if it meets none.
    std::optional<LineHit> LineThroughWalls(const BrushTree& walls, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags);
    // The loop of 825FBAF8 for one level: a box, or a place if `extent` is 0
    std::optional<LineHit> BoxInWalls(const BrushTree& walls, const Vector& centre, const Vector& extent);

    // 825FB958 and 825FBAF8: the same for all levels. What is hit belongs to the world itself.
    std::optional<LineHit> LineThroughLevels(ScriptMachine& m, const EngineState& state, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags);
    std::optional<LineHit> BoxInLevels(ScriptMachine& m, const EngineState& state, const Vector& centre, const Vector& extent);

    std::vector<uint32_t> WallTriangles(const BrushTree& walls, std::vector<Vector>& points); // 827A4B88: three numbers of `points` for each
}
