#pragma once
// The surface of water (Engine.FluidSurfaceComponent): a grid of heights in the part of it that somebody is near, on which waves spread. They stop when nobody
// has been near for a while, and begin again when something strikes the surface.
//
// The original moves the waves on in a thread of its own after the turn of the component, and draws them a frame later. Here that is done at the end of the turn.
// It also gives up after a part of a frame's time and does the rest never, which depends on the console's speed and is left out.

#include "engine.h"
#include "fields.h"

#include <array>
#include <vector>

namespace Native
{
    struct Water
    {
        struct Push
        {
            Vector place; // on the surface, from its middle
            float strength, radius;
            bool once; // for one step, instead of for as long as the frame takes
        };
        using Place = std::array<int32_t, 2>;

        int32_t now = 0;                   // which of the two grids is the newer one. 204
        Place points{};                    // of the grid that has waves. 208
        int32_t row = 0;                   // how many numbers a row has. 364
        std::array<float, 2> step{};       // from one point to the next. 224
        std::array<float, 2> reach{};      // how large the part with waves is. 232
        Place all_points{};                // of the whole surface. 316
        std::array<float, 2> size{};       // 324
        float rate = 1.0f, left_over = 0.0f; // steps in each second, and the time that was too short for one. 240, 244
        bool waves = false, ripples = false; // whether it has such, and fine ones that the graphics card works out. 284, 288
        bool begun = false, seen = false;  // moves; is drawn. 352, 360
        Place wanted{};                    // where the part with waves is to begin. 292
        std::array<Place, 2> begins{};     // where it does, for each grid. 300
        float unrest = 0.0f;               // stops below 5. 356
        std::array<float, 2> sums{};       // of all heights, in the newer grid and before. 376, 372
        bool struck = false;               // 380
        std::array<std::vector<float>, 2> heights; // 192
        std::array<std::vector<Push>, 2> pushes;   // those that the waves follow, and those that come meanwhile. 484
        int32_t turn = 0;                  // which of them. 3644
        float seconds = 0.0f;              // 516
        std::array<float, 2> ripples_near{}, ripples_at{}; // where the fine ones are wanted, and are in whole steps. 3456, 3468
        int32_t ripple_points = 0;
        float ripples_size = 0.0f;
        bool ripples_begun = false;        // there are pictures of them, which move on in their own time. 3632
    };

    void MoveWaves(Water& water, const Water::Push& push);   // 828EC520: strikes it
    void SpreadWaves(Water& water, float damping, float travel_speed); // 828EC7C8: one step

    void MakeWater(ScriptMachine& m, EngineState& state, ScriptObject& c, bool with_waves); // 828F0E60: from the beginning, still
    MeshBounds MeasureWater(ScriptMachine& m, ScriptObject& c);                             // 828F07C0
    void StrikeWater(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& place, float strength, float radius, bool once); // 828F17D0
    void PlaceWaves(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& place);   // 828F1E38: they are to be around it
    void PlaceRipples(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& place); // 828F1C10
    void TickWater(ScriptMachine& m, EngineState& state, ScriptObject& c, float seconds);          // 828F1380
    void RegisterWater(ScriptMachine& m, EngineState& state);
}
