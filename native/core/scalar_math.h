#pragma once
// The title's own sine, cosine, exponential, their inverses and rounding. The host's C library gives other last digits, and the
// game's movement and animation are built on these.
//
// Every multiply-add here rounds twice, as in the reference build. The console rounds once (docs/phase8-baseline.md).

#include <bit>
#include <cmath>
#include <cstdint>

namespace Native
{
    double Sin(double x); // NaN from 220,000,000 on, as in the original
    double Cos(double x);
    double Tan(double x);
    double Exp(double x); // infinity above 709.78, 0 below -708.39, a tiny negative number for NaN
    double Floor(double x);
    double Ceil(double x); // +0 for -1 < x < 0, where the C library gives -0
    double Log(double x); // natural; -infinity for 0, NaN below
    double Asin(double x);
    double Acos(double x);
    double Atan2(double y, double x);
    int32_t WholeNumber(float value); // fctiwz: towards zero, and the nearest end for what does not fit

    // The C library's generator: 15 bits at a time. Every thread of the original has its own, which starts at 1.
    class RandomNumbers
    {
    public:
        explicit RandomNumbers(uint32_t start = 1) : seed(start) {}
        int32_t Next() // sub_82FE5058
        {
            seed = seed * 214013 + 2531011;
            return int32_t(seed >> 16 & 0x7FFF);
        }
        uint32_t seed;
    };

    // The engine's own quick one, from 0 up to but not 1.
    inline float NextFraction(uint32_t& seed)
    {
        seed = seed * 196314165u + 907633515u;
        const float f = std::bit_cast<float>((seed & 0x7FFFFF) | 0x3F800000);
        return f - std::trunc(f);
    }

    // a * b + c and a * b - c in the console's order: the product is exact, then one rounding to double and one to float.
    inline float MulAdd(float a, float b, float c) { return float(double(a) * double(b) + double(c)); }
    inline float MulSub(float a, float b, float c) { return float(double(a) * double(b) - double(c)); }
    inline float LessMul(float a, float b, float c) { return float(-(double(a) * double(b) - double(c))); } // c without a * b; nothing left is -0
}
