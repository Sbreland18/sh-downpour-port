#pragma once
// Fog that lies in layers over a level (Engine.HeightFogComponent), up to four of them.

#include "shader_values.h"
#include "vector_math.h"

#include <array>
#include <vector>

namespace Native
{
    class ScriptMachine;
}

namespace Native::Scene
{
    class Fog // as seen from one place
    {
    public:
        struct Layer
        {
            float height = 0, density = 0, end = 0, start = 0, near_power = 0, clip = 0; // end: from where on nothing else is seen; clip: from where on it isn't there
            Vector light;                                                                // that it has itself
        };
        Fog() = default;
        Fog(std::vector<Layer> layers, const Vector& eye); // in the order in which they came to be

        size_t Count() const { return m_count; }
        std::string CornerKind() const { return "THeightFogVertexShader" + Layers(); }
        std::string PixelKind() const { return "THeightFogPixelShader" + Layers(); }
        // `ways`: what a step to the right, one up and the middle of the picture are in the world, for things that are 1 away
        void Fill(const CompiledShader& corners, Constants& corner_values, const CompiledShader& pixels, Constants& values, const std::array<Color, 3>& ways) const;

        // What is seen through hears of it at each corner. `allowed`: its material lets fog lie on it
        void FillThing(const CompiledShader& corners, Constants& values, bool allowed) const;

    private:
        std::string Layers() const { return m_count == 1 ? "<1>" : "<4>"; }

        size_t m_count = 0;
        // What the view hears of them (3664 to 3824 in the original), for layers that are not there, too
        std::array<float, 4> m_from{}, m_to{}, m_scale{}, m_end, m_start{}, m_near_power;
        std::array<Color, 4> m_light;
        float m_clip = 0, m_eye = 0; // m_eye: the height that m_from and m_to count from
    };

    Fog FogOf(ScriptMachine& m, const Vector& eye);
}
