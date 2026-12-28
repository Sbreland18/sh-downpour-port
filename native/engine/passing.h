#pragma once
// A number that passes to another in some time (SHGame's blended values, 82A0EB20).

#include <cmath>

namespace Native
{
    // Before the world's first moment it is 0.
    inline float Passing(float now, float start, float lasts, float from, float to)
    {
        if (now == 0.0f)
            return 0.0f;
        const float gone = now - start, part = (gone - lasts >= 0.0f ? lasts : gone) / lasts;
        return float(std::fma(1.0 - double(part), double(from), double(to * part)));
    }
}
