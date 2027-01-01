#pragma once
// What is drawn of a surface of water (an Engine.FluidSurfaceComponent): a flat sheet, or while it has waves, still strips around a finely divided part whose
// heights the graphics card takes from a picture. And what its shaders hear.

#include "engine.h"
#include "shader_values.h"
#include "water.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Native::Scene
{
    struct DrawnWater
    {
        struct Corner
        {
            float height = 0;
            std::array<float, 2> place{}; // 0 to 1 across the surface
            std::array<float, 2> slope{};
            bool operator==(const Corner&) const = default;
        };
        std::vector<Corner> corners;
        std::vector<uint16_t> order; // three corners for each triangle

        // The part with waves
        bool waves = false;
        uint32_t across = 0, down = 0;                // points of the picture of heights
        std::vector<std::array<uint16_t, 4>> heights; // 16-bit floats: how high, how steep across and down, and 0
        std::array<int32_t, 2> patches{};             // four-sided, which the graphics card divides
        float pieces = 1;                             // along each edge of one of them
        bool other_way = false;                       // its triangles go the other way round

        // For the shaders
        Color grid{};     // the size of it all, and what a step of a slope is worth
        Color division{}, first{}, second{}, on_heights{}, spline{};
        Color fine_start{}, fine_size{}; // from places on the surface to the picture of fine ripples
    };

    // `ahead`: where the camera looks, in the world; patches far from it are drawn first. `to_surface`: from the world into the water's own space.
    DrawnWater WaterToDraw(ScriptMachine& m, ScriptObject& component, const Water& water, const Vector& ahead);

    void StripsOfWater(const Water& water, int32_t across, int32_t down, DrawnWater& drawn);   // 828ECFD8, 828EE200
    void HeightsOfWater(const Water& water, DrawnWater& drawn);                                // 828ED8C0
    void DivideWater(ScriptMachine& m, ScriptObject& component, const Water& water, int32_t way, DrawnWater& drawn); // 828EF080
    void PlaceFineRipples(const Water& water, DrawnWater& drawn);                              // 828F9D18

    void FillWater(const CompiledShader& shader, Constants& values, const DrawnWater& water, bool with_waves); // 828F9920
}
