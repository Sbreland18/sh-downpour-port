#pragma once
// Marks on surfaces (decals) as they are drawn: the part of a mesh that lies within a mark's six sides, and how its picture is put on that.

#include "drawn_meshes.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Native::Scene
{
    struct MarkCorner
    {
        Vector place;                          // seen from the mesh
        uint16_t of = 0;                       // the corner of the mesh from which it has the rest
        std::array<float, 2> place_of_light{}; // on the picture with the surface's light
    };

    struct DrawnMark
    {
        std::vector<MarkCorner> corners;
        std::vector<uint16_t> order; // three corners for each triangle
        // For the shaders: from the mesh to the mark's picture, where the mark is, its sides, and how it goes away on slopes
        Matrix onto;
        Vector place, across, up, away;
        std::array<float, 2> offset{}, slopes{}; // cosines
        float far_side = 0;                      // how deep it reaches
    };

    // 8274A4D0, 823AFEC8: `mark` (Engine.DecalComponent) on `surface` (Engine.StaticMeshComponent) with the finest level of its mesh. `light_set`: which of
    // a corner's places on pictures is that for stored light. No triangles: it does not reach any.
    DrawnMark CutMark(ScriptMachine& m, const EngineState& state, ScriptObject& mark, ScriptObject& surface, const DrawnLevel& level, int32_t light_set, StoredLight::Kind light);

    // 823AE5F0, 829135D8, 82920488: `mark` on a part of ground, which is drawn whole again. Its pixels find their places on the picture in the world.
    DrawnMark MarkOnGround(ScriptMachine& m, ScriptObject& mark, ScriptObject& ground);
}
