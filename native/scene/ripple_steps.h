#pragma once
// The fine ripples on a surface of water (only the main menu has them), which the graphics card works out in pictures: what its steps are.

#include "engine.h"
#include "water.h"

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace Native::Scene
{
    struct RippleStep
    {
        enum Kind : uint8_t { Push, Spread, Steepness };
        using Pair = std::array<float, 2>;
        Kind kind = Push;
        uint32_t points = 0;                  // each picture's width and height
        int32_t into = 0, from = 0, older = 0; // which of the three pictures of heights
        Pair place{};                         // Push: 0 to 1 over the picture
        float radius = 0, strength = 0;
        float keeps = 0, speed = 0;           // Spread: how much of a ripple is left after it, and how fast they go
        Pair moved{}, moved_older{};          // ... where the earlier pictures were
        float scale = 0;                      // Steepness
        std::array<float, 4> within{};        // what it changes: left, top, width, height
    };

    // Where the ripples of one surface have got to
    struct RipplesSoFar
    {
        std::array<std::array<float, 2>, 3> at{}; // the middle of each picture on the surface
        int32_t now = 0;
        float left_over = 0; // seconds that were too short for a step
    };
    struct RippleSettings // of an Engine.FluidSurfaceComponent
    {
        float rate, damping, speed, transfer, scale;
    };

    // What the graphics card has to do for `seconds` more. The water hears where its ripples are now
    std::vector<RippleStep> StepRipples(const RippleSettings& settings, Water& water, RipplesSoFar& so_far, float seconds); // 828F67C0

    // What the game's turns leave for the next picture: EngineState::ripple
    class WaitingRipples
    {
    public:
        void Move(ScriptMachine& m, ScriptObject& component, Water& water); // once in each of the game's turns
        std::vector<RippleStep> Take(const ScriptObject& component);

    private:
        struct Surface
        {
            RipplesSoFar so_far;
            std::vector<RippleStep> steps;
        };
        std::unordered_map<const ScriptObject*, Surface> m_surfaces;
    };
}
