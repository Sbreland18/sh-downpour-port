#include "scalar_math.h"

#include <cmath>
#include <cstdint>
#include <limits>

namespace Native
{
    namespace
    {
        constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
        constexpr double kInfinity = std::numeric_limits<double>::infinity();

        // Pi in two parts: n * kPiHigh is exact for the n that occur.
        constexpr double kPiHigh = 0x1.921fb54400000p+1;
        constexpr double kPiLow = 0x1.0b4611a600000p-33;
        constexpr double kInversePi = 0x1.45f306dc9c883p-2;
        constexpr double kHalfPi = 0x1.921fb54442d18p+0;
        constexpr double kTrigLimit = 220000000.0;

        // c - a * b, with the sign of zero that the console's instruction gives.
        double Reduce(double a, double b, double c)
        {
            return -(a * b - c);
        }

        // sin(r) for |r| <= pi/2.
        double SinPolynomial(double r)
        {
            const double z = r * r;
            double p = 0x1.880ff6993df95p-49;
            p = p * z + -0x1.ae420dc08499cp-41;
            p = p * z + 0x1.6123c686ad430p-33;
            p = p * z + -0x1.ae6454b5dc0abp-26;
            p = p * z + 0x1.71de3a524f063p-19;
            p = p * z + -0x1.a01a01a013e1ap-13;
            p = p * z + 0x1.11111111110b0p-7;
            p = p * z + -0x1.5555555555555p-3;
            p = p * z + 1.0;
            return p * r;
        }

        bool IsOdd(double whole)
        {
            return (int64_t(whole) & 1) != 0;
        }
    }

    double Sin(double x)
    {
        const double size = std::fabs(x);
        if (x == 0.0)
            return x;
        if (!(size < kTrigLimit))
            return kNaN;
        const double half_turns = std::nearbyint(kInversePi * size);
        const double r = Reduce(kPiLow, half_turns, Reduce(kPiHigh, half_turns, size));
        double result = SinPolynomial(r);
        if (IsOdd(half_turns))
            result = -result;
        return x >= 0.0 ? result : -result;
    }

    double Cos(double x)
    {
        const double size = std::fabs(x);
        if (x == 0.0)
            return 1.0;
        const double shifted = kHalfPi + size;
        if (!(shifted < kTrigLimit))
            return kNaN;
        const double half_turns = std::nearbyint(kInversePi * shifted);
        const double n = half_turns - 0.5;
        const double r = Reduce(kPiLow, n, Reduce(kPiHigh, n, size));
        const double result = SinPolynomial(r);
        return IsOdd(half_turns) ? -result : result;
    }

    double Exp(double x)
    {
        if (std::isnan(x)) // the original writes the result's exponent bits itself, which turns NaN into this
            return -0x0.8p-1022;
        if (x >= 0x1.62e42fefa39f8p+9)
            return kInfinity;
        if (x <= -0x1.6232bdd7abcdap+9)
            return 0.0;
        // x = n ln 2 + g, with ln 2 in two parts; then e^g as a quotient of two polynomials in g squared.
        const double n = std::nearbyint(0x1.71547652b8ecbp+0 * x);
        const double g = Reduce(-0x1.bd0105c610ca8p-13, n, Reduce(0x1.63p-1, n, x));
        const double z = g * g;
        const double p = ((0x1.152a46f58dc1cp-16 * z + 0x1.c70e46fb3f6e0p-8) * z + 0.25) * g;
        const double q = (0x1.03f996fde3809p-11 * z + 0x1.c718e714251b3p-5) * z + 0.5;
        return std::ldexp(p / (q - p) + 0.5, int(n) + 1);
    }

    double Floor(double x)
    {
        return std::floor(x);
    }

    double Ceil(double x)
    {
        return x == 0.0 ? x : std::ceil(x) + 0.0;
    }
}
