#pragma once
// Light that reaches a point from all around, as nine numbers for each colour (spherical harmonics of the first three bands).

#include "vector_math.h"

#include <array>

namespace Native
{
    struct Colour
    {
        float r = 0, g = 0, b = 0, a = 0;
        bool operator==(const Colour&) const = default;
        Colour operator+(const Colour& o) const { return { r + o.r, g + o.g, b + o.b, a + o.a }; }
        Colour operator*(float by) const { return { r * by, g * by, b * by, a * by }; }
        Colour operator*(const Colour& o) const { return { r * o.r, g * o.g, b * o.b, a * o.a }; }
    };

    // Something that depends on a direction: the sum of nine shapes, each so strong. The one in the middle is the same all around.
    struct Waves
    {
        std::array<float, 9> of{};
        Waves operator+(const Waves& o) const;
        Waves operator-(const Waves& o) const;
        Waves operator*(float by) const;
        float Dot(const Waves& o) const; // in the console's order: by fours, and within these by twos
    };
    struct ColourWaves
    {
        Waves r, g, b;
        void Add(const Waves& shape, const Colour& strength); // that shape, so strong in each colour
        void Take(const Waves& shape, const Colour& strength);
        ColourWaves operator+(const ColourWaves& o) const { return { r + o.r, g + o.g, b + o.b }; }
        ColourWaves operator*(float by) const { return { r * by, g * by, b * by }; }
        Colour Even() const { return { r.of[0], g.of[0], b.of[0], 0.0f }; } // what is the same all around
    };

    Waves WavesTowards(const Vector& direction); // 823103D0: a point of light in that direction, which has the length 1
    Waves WavesAllAround();                      // 82310CA8
    Waves WavesFromAbove();                      // 82310AF8: half of it, for a sky
    Waves WavesFromBelow();                      // 82310BD0

    // How much of a shape is in some light, and never less than nothing. 823DBAB0
    Colour PartOf(const ColourWaves& light, const Waves& shape);
    // Takes the strongest single light out of it. False, and nothing taken, if none stands out. 823DBC00
    bool TakeStrongest(ColourWaves& light, Vector& direction, Colour& colour, float scale);
    // Takes what comes from above or below, or both, and adds it to `colour`. 823DBE40
    void TakeHalves(ColourWaves& light, Colour& colour, bool below, bool above);
    float Distance(const ColourWaves& a, const ColourWaves& b); // squared. 823DC520
}
