#pragma once
// What the engine keeps about light besides the variables of its objects.

#include "collision_tree.h"
#include "light_waves.h"

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace Native
{
    // The lights of the world. A light that leaves makes a place that the next one takes, so that the others keep theirs.
    class LightList
    {
    public:
        LightList() = default;
        LightList(std::vector<ScriptObject*> all, std::vector<size_t> free) : m_all(std::move(all)), m_free(std::move(free)) {}
        bool operator==(const LightList&) const = default;
        size_t Add(ScriptObject& light) // 823EB710: its place
        {
            size_t at = m_all.size();
            if (m_free.empty())
                m_all.push_back(&light);
            else
                at = m_free.back(), m_free.pop_back(), m_all[at] = &light;
            return at;
        }
        void Remove(size_t at) { m_all.at(at) = nullptr, m_free.push_back(at); } // 82828F08
        const std::vector<ScriptObject*>& All() const { return m_all; }          // nothing where one left
        const std::vector<size_t>& Free() const { return m_free; }               // the next one last

    private:
        std::vector<ScriptObject*> m_all;
        std::vector<size_t> m_free;
    };

    // Light that was worked out for points in the air of a level when it was made (FPrecomputedLightVolume).
    struct LightSample
    {
        Vector place;
        float radius = 0;                      // how far it counts
        std::array<uint8_t, 4> directions{};   // of the first two: from the top and around, each a part of the angle
        std::array<std::array<uint8_t, 4>, 3> colours{}; // an exponent, then red, green, blue; the third comes from all around
        bool in_shadow = false;                // the level's strongest light does not reach it
    };
    struct LightCube
    {
        static constexpr uint32_t kNone = ~0u;
        std::vector<LightSample> samples{};
        std::array<uint32_t, 8> parts{ kNone, kNone, kNone, kNone, kNone, kNone, kNone, kNone }; // the bits of a number: 4 beyond the middle in x, 2 in y, 1 in z
    };
    struct StoredLight
    {
        Vector centre;
        float extent = 0;
        std::vector<LightCube> cubes{}; // the first holds all
    };

    // The strongest light of some, taken out of them, and what is left of the light beneath it.
    struct Strongest
    {
        Vector direction{ 0, 0, -1 };
        float reach = 0; // how much of the level's strongest light gets here
        Colour colour{ 0, 0, 0, 1 }, all{ 0, 0, 0, 1 };
    };

    // The light around an actor (FDynamicLightEnvironmentState).
    struct Surroundings
    {
        Box bounds;
        float radius = 0;
        Vector place;
        uint32_t channels = 0; // the lights that count
        std::u16string package;
        float looked = 0;      // when all was last worked out
        float between_unseen = 0, between = 0; // how long until the next time
        Vector looked_from;
        float factor = 0;      // of the level's strongest light
        std::vector<ScriptObject*> lights; // made for it
        // From lights that never change, as it slowly turns into `still_new`; and from others
        ColourWaves still, still_shadow, moving, moving_shadow, still_new, still_shadow_new;
        Strongest strongest, strongest_moving, strongest_new;
        // What the lights were last made from
        ColourWaves used, used_shadow;
        Strongest used_strongest;
        ScriptObject* shadow = nullptr; // the light that casts one
        bool first = true;
        std::vector<Vector> points; // where in it to look at a light from, in parts of its size
    };
}
