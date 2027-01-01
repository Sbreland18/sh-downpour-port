#pragma once
// The glow of a lamp in the lens (Engine.LensFlareComponent): a square where the lamp is, and others along the line from it through the middle of the picture.

#include "drawn_particles.h"

#include <optional>

namespace Native::Scene
{
    struct FlareCorner // 828E9868
    {
        Color place{ 0, 0, 0, 1 };
        Color size{};      // and how much longer it is along its axes
        Color distances{}; // from the middle of the picture, from the lamp, how far along the line, how much the lamp looks here
        float turned = 0;
        std::array<float, 2> on_picture{};
        Color color{};
        float nothing = 0;
    };
    static_assert(sizeof(FlareCorner) == 80);

    struct FlareEye
    {
        Matrix onto_screen, back; // from the world, and the other way
        Vector place, ahead;
    };

    struct DrawnFlare // one square
    {
        ScriptObject* material = nullptr;
        std::array<FlareCorner, 4> corners;
        Matrix world;          // from the corners' space
        bool in_front = false; // of everything in the scene
    };

    // 828E9500: how much the lamp looks to the eye, from 0 to 1. Nothing if its glow cannot be seen from there
    std::optional<float> StrengthOfFlare(ScriptMachine& m, ScriptObject& flare, const FlareEye& eye);

    // 828E7C48, 828E80C8, in the order in which they are drawn
    std::vector<DrawnFlare> SquaresOfFlare(ScriptMachine& m, EngineState& state, ScriptObject& flare, const FlareEye& eye, float strength);

    // A box around its middle, a little larger than what is in it: 82839618
    struct FlareBox
    {
        Vector middle, half;
        bool Holds(const Vector& place) const;
        std::array<Vector, 8> Corners() const;
    };
    FlareBox BoxOfFlare(ScriptMachine& m, ScriptObject& flare);

    // 824506F0: how much of a lamp nothing covers, from 0 to 1. It follows what is `counted`, which is a part of the whole picture, in small steps
    float Uncovered(ScriptMachine& m, EngineState& state, float before, float counted, const FlareBox& box, const Matrix& onto_screen, float width, float height);

    void FillFlare(const CompiledShader& corners, Constants& values, const Matrix& world, const Matrix& back); // 828E9BF8, 828E9E60
}
