#pragma once
// The light that falls on a thing while the game runs: from the light environment around it (engine/light_environments.h), or from the lights of the
// level that are not stored with it.

#include "engine.h"
#include "materials.h"
#include "vector_math.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace Native::Scene
{
    struct ShiningLight
    {
        enum Kind : uint8_t { Directional, Point, Spot } kind = Directional;
        Vector place, axis;      // where it is, and which way it shines
        float by_radius = 0;     // 1 / its radius
        Color color{};           // with its falloff
        ScriptObject* of = nullptr;  // its component
        bool before = false; // the shadows that darken what is there also darken its light. 8281E5B8
        float edge = 0, inside = 0; // of a spot: the cosine at its edge, and 1 / the difference to where it is brightest. 824817A0

        // For the shaders of a material: a part of their names, and "LightDirection" or "LightPositionAndInvRadius" with its value
        const char* Policy() const { return kind == Directional ? "FDirectionalLightPolicy" : kind == Point ? "FPointLightPolicy" : "FSpotLightPolicy"; }
        std::pair<const char*, Color> Where() const;
    };

    struct FallingLight
    {
        std::optional<ShiningLight> directional;     // which is drawn together with the thing itself
        std::optional<std::array<Color, 2>> sky;     // from above and from below
        std::optional<std::array<Color, 7>> waves;   // of Engine.SphericalHarmonicLightComponent: what is the same all around in the first, then two for each colour
        bool waves_before = false;                   // as `before`. 82473080
        std::vector<ShiningLight> more;              // each is added on its own
        bool Any() const { return directional || sky || waves || !more.empty(); }
    };

    ShiningLight ReadShiningLight(ScriptMachine& m, ScriptObject& light); // Engine.DirectionalLightComponent, Engine.PointLightComponent or Engine.SpotLightComponent

    class FallingLights
    {
    public:
        FallingLights(ScriptMachine& m, const EngineState& state) : m_machine(m), m_state(state) {}
        void Begin(); // a new picture: where the lights are now
        // `is_stored`: the light that never changes is stored with it
        FallingLight On(ScriptObject& component, bool is_stored);

    private:
        struct Known
        {
            ScriptObject* light;
            ShiningLight what;
        };
        ScriptMachine& m_machine;
        const EngineState& m_state;
        std::vector<Known> m_moving, m_still;
    };
}
