#pragma once
// What is drawn of a part of a piece of ground (an Engine.TerrainComponent): its corners and triangles, which of the ground's coverings lie on it, and what its shaders hear.

#include "engine.h"
#include "shader_values.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Native::Scene
{
    struct DrawnGround
    {
        // Values of a corner as the console stores them: where it is in squares from the component's own place, and its height's lower and higher half; how steep it is, in both directions
        std::vector<std::array<float, 4>> places;
        std::vector<std::array<float, 2>> slopes;
        std::vector<std::array<float, 4>> coarser; // of ground that melts into coarser ground far away: how many steps coarser a corner is gone, 0, and the height it has before that
        std::vector<uint16_t> order;  // three corners for each triangle
        uint64_t covered = 0;         // by which of Ground::layers

        // For the shaders
        float steep[2] = { 1, 1 };    // how the ground's own scale upwards compares with those along it
        float whole[2] = { 1, 1 };    // the ground's size in places
        float start[2] = {};          // the component's first place
        float far_scale = 1;          // TesselationDistanceScale
        std::array<float, 4> on_light{ 1, 1, 0, 0 }; // from squares to the component's picture of light
        Vector shift;                 // what the places on pictures start from
    };

    // Always as fine as the ground can be. The original draws squares that are far away coarser, each group of them by its distance (82921260): the PC does not need that.
    // Throws FormatError, and NotWritten like the mesh checks do.
    DrawnGround GroundToDraw(ScriptMachine& m, ScriptObject& component, const GroundPart& part);

    void FillGround(const CompiledShader& shader, Constants& values, const DrawnGround& ground, const Matrix& to_eye); // 8290A108
}
