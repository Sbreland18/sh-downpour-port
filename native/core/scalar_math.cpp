#include "scalar_math.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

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

    // sub_82FE4AC8
    double Log(double x)
    {
        if (x == 1.0)
            return 0.0;
        if (std::isnan(x) || x < 0.0)
            return kNaN;
        if (x == kInfinity)
            return x;
        if (x == 0.0)
            return -kInfinity;
        int exponent;
        const double f = std::frexp(x, &exponent); // from 0.5 up to 1
        double z;
        if (f > 0x1.6a09e667f3bcdp-1)
            z = ((f - 0.5) - 0.5) / ((f + 1.0) * 0.5);
        else
        {
            exponent--;
            z = (f - 0.5) / (((f - 0.5) + 1.0) * 0.5);
        }
        const double w = z * z;
        const double p = ((-(w * 0x1.94415b356bd29p-1 - 0x1.0624a2016afedp+4)) * w - 0x1.007ff12b3b59ap+6) * w;
        const double q = ((w - 0x1.1d5804b67ce0fp+5) * w + 0x1.38083fa15267ep+8) * w - 0x1.80bfe9c0d9077p+9;
        const double n = exponent;
        return n * 0x1.63p-1 + ((p / q + 1.0) * z - n * 0x1.bd0105c610ca8p-13);
    }

    namespace
    {
        // asin(y) - y, over y, as a quotient of polynomials in z = y * y; then y is added.
        double ArcSine(double y, double z)
        {
            double p = -0x1.64bbdb5e61e65p-1 * z + 0x1.44e1764ec3927p+3;
            p = p * z + -0x1.3d82ca9a6da9fp+5;
            p = p * z + 0x1.c9aa7360ad48ap+5;
            p = (p * z + -0x1.b5e55a83a0a62p+4) * z;
            double q = -0x1.7d2e86ef9861fp+4 + z;
            q = q * z + 0x1.2de7c96591c70p+7;
            q = q * z + -0x1.7ddcefc56a848p+8;
            q = q * z + 0x1.a124f101eb843p+8;
            q = q * z + -0x1.486c03e2b87ccp+7;
            return p * y / q + y;
        }
    }

    // sub_82FE6670
    double Tan(double x)
    {
        if (x == 0.0)
            return x;
        const double turns = std::nearbyint(x * 0x1.45f306dc9c883p-1); // fctid: to the nearest, in pairs to the even one
        const double r = x - turns * 0x1.921fb54400000p+0 - turns * 0x1.0b4611a600000p-34, z = r * r;
        const double p = (((0x1.c0e82a63baadfp-9 - z * 0x1.2bab72ea2c724p-16) * z - 0x1.112b5e54d0900p-3) * z + 1.0) * r;
        const double q = (((z * 0x1.0b774f07678e9p-21 - 0x1.46f6499094841p-12) * z + 0x1.a479ea17e2159p-6) * z - 0x1.ddeb047fbd9d5p-2) * z + 1.0;
        if (!(std::fabs(x) < 0x1.1c5831add62e4p+28))
            return kNaN;
        return int64_t(turns) & 1 ? q / -p : p / q;
    }

    // sub_82FE65A0
    double Asin(double x)
    {
        const double size = std::fabs(x);
        if (x == 0.0)
            return x;
        double r;
        if (size > 0.5)
        {
            const double z = (1.0 - size) * 0.5;
            r = ArcSine(-(std::sqrt(z) * 2.0), z) + kHalfPi;
        }
        else
            r = ArcSine(size, size * size);
        return x >= 0.0 ? r : -r;
    }

    // sub_82FE64A8, by way of sub_82FE6668
    double Acos(double x)
    {
        const double size = std::fabs(x);
        if (size > 0.5)
        {
            const double z = (1.0 - size) * 0.5;
            const double r = ArcSine(-(std::sqrt(z) * 2.0), z);
            return x >= 0.0 ? 0.0 - r : 2.0 * kHalfPi + r;
        }
        const double r = ArcSine(size, size * size);
        return x >= 0.0 ? kHalfPi - r : kHalfPi + r;
    }

    // sub_82FE5960
    double Atan2(double y, double x)
    {
        constexpr double kPi = 2.0 * kHalfPi;
        double r;
        if (x == 0.0)
        {
            if (y == 0.0)
                return !std::signbit(x) ? y : std::signbit(y) ? -kPi : kPi;
            r = kHalfPi;
        }
        else
        {
            static constexpr double kSteps[] = { 0.0, 0x1.0c152382d7366p-1, kHalfPi, 0x1.0c152382d7366p+0 }; // thirds of pi/2
            constexpr double kRoot3 = 0x1.bb67ae8584caap+0;
            double small = std::fabs(y), large = std::fabs(x);
            int step = 0;
            if (small > large)
            {
                std::swap(small, large);
                step = 2;
            }
            double t = small / large;
            if (t > 0x1.126145e9ecd56p-2)
            {
                step++;
                t = (kRoot3 * t - 1.0) / (kRoot3 + t);
            }
            const double w = t * t;
            double p = -0x1.acd7ad9b187bdp-1 * w + -0x1.0fd3f5c8d6a63p+3;
            p = p * w + -0x1.4817fb9e2bccbp+4;
            p = (p * w + -0x1.b60a651061ce2p+3) * w;
            double q = 0x1.e0c49e14ac710p+3 + w;
            q = q * w + 0x1.dca0a320da3d7p+5;
            q = q * w + 0x1.58a12040b6da5p+6;
            q = q * w + 0x1.4887cbcc495a9p+5;
            r = p * t / q + t;
            if (step > 1)
                r = -r;
            r = kSteps[step] + r;
        }
        if (!(x >= 0.0))
            r = kPi - r;
        return std::signbit(y) ? -r : r;
    }

    int32_t WholeNumber(float value)
    {
        if (!(value > -2147483648.0f)) // also NaN
            return INT32_MIN;
        return value >= 2147483648.0f ? INT32_MAX : int32_t(value);
    }
}
