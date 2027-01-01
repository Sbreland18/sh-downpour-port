#pragma once
// Fog that fills a shape (Engine.FogVolumeDensityComponent). The shape is a mesh: how much fog lies between the eye and its far sides, less how
// much lies between the eye and its near ones, is how much of it is seen.

#include "shader_values.h"
#include "vector_math.h"

#include <optional>
#include <string>

namespace Native
{
    class ScriptMachine;
    class ScriptObject;
}

namespace Native::Scene
{
    struct Haze
    {
        enum Kind : uint8_t { Even, AbovePlane, Ball } kind = Even;
        Color first{}, second{}; // FirstDensityFunctionParameters, SecondDensityFunctionParameters
        float most = 0;          // that the pictures of it can hold
        float start = 0;         // from here on there is fog

        std::string Policy() const;
        void Fill(const CompiledShader& pixels, Constants& values, const Matrix& from_screen) const; // 82830F88, 828158F8
    };

    // The fog of this kind that the shape `component` has, seen from `eye`
    std::optional<Haze> HazeOf(ScriptMachine& m, ScriptObject& component, const Vector& eye);
}
