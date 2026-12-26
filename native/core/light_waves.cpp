#include "light_waves.h"

#include "scalar_math.h"

#include <cmath>
#include <cstddef>

namespace Native
{
    namespace
    {
        constexpr float kPi = 3.1415927f, kThree = 0.95492965f; // the latter 3 / pi
        float AtLeastNothing(float v) { return v >= 0.0f ? v : 0.0f; }
        Waves Half(float side)
        {
            Waves w;
            w.of[0] = 1.0f / std::sqrt(kPi);
            w.of[2] = std::sqrt(kThree) * side;
            return w;
        }
    }

    Waves Waves::operator+(const Waves& o) const
    {
        Waves w;
        for (size_t i = 0; i < of.size(); i++)
            w.of[i] = of[i] + o.of[i];
        return w;
    }
    Waves Waves::operator-(const Waves& o) const
    {
        Waves w;
        for (size_t i = 0; i < of.size(); i++)
            w.of[i] = of[i] - o.of[i];
        return w;
    }
    Waves Waves::operator*(float by) const
    {
        Waves w;
        for (size_t i = 0; i < of.size(); i++)
            w.of[i] = of[i] * by;
        return w;
    }
    float Waves::Dot(const Waves& o) const
    {
        const auto four = [&](size_t i) { return (of[i] * o.of[i] + of[i + 1] * o.of[i + 1]) + (of[i + 2] * o.of[i + 2] + of[i + 3] * o.of[i + 3]); };
        return (four(0) + four(4)) + of[8] * o.of[8];
    }

    void ColourWaves::Add(const Waves& shape, const Colour& strength)
    {
        r = r + shape * strength.r;
        g = g + shape * strength.g;
        b = b + shape * strength.b;
    }
    void ColourWaves::Take(const Waves& shape, const Colour& strength)
    {
        r = r - shape * strength.r;
        g = g - shape * strength.g;
        b = b - shape * strength.b;
    }

    Waves WavesTowards(const Vector& v)
    {
        Waves w;
        w.of = { 0.2820947766304016f, 0.48860251903533936f, 0.48860248923301697f, 0.48860251903533936f, 0.18209141492843628f, 0.36418282985687256f, 0.6307831406593323f, 0.36418282985687256f, 0.18209141492843628f };
        constexpr float kSmall = 1.0e-4f;
        if (std::fabs(v.x) > kSmall || std::fabs(v.y) > kSmall)
        {
            const float around = float(Atan2(v.y, v.x));
            for (int m = 1; m <= 2; m++)
            {
                const float a = float(m) * around * 65536.0f;
                constexpr double kTurn = 0x1.45f306dc9c883p-3; // of a radian
                const float sine = SinOfAngle(int32_t(float(double(a) * kTurn))), cosine = SinOfAngle(16384 - int32_t(float(double(a) * -kTurn)));
                for (int l = m; l <= 2; l++)
                    w.of[size_t(l * (l + 1) - m)] *= sine, w.of[size_t(l * (l + 1) + m)] *= cosine;
            }
        }
        const float t = LessMul(v.z, v.z, 1.0f), side = std::fabs(t) > kSmall ? std::sqrt(t) : 0.0f;
        const float one = -side, two = (side * v.z) * -3.0f, three = MulSub(v.z, v.z, 1.0f) * -3.0f;
        const float by[] = { one, v.z, one, three, two, MulSub((v.z * v.z) * 3.0f, 0.5f, 0.5f), two, three };
        for (size_t i = 1; i < w.of.size(); i++)
            w.of[i] *= by[i - 1];
        return w;
    }
    Waves WavesAllAround()
    {
        Waves w;
        w.of[0] = 1.0f / (std::sqrt(kPi) * 2.0f);
        return w;
    }
    Waves WavesFromAbove() { return Half(0.5f); }
    Waves WavesFromBelow() { return Half(-0.5f); }

    Colour PartOf(const ColourWaves& light, const Waves& shape)
    {
        const float by = 1.0f / shape.Dot(shape);
        return { AtLeastNothing(light.r.Dot(shape) * by), AtLeastNothing(light.g.Dot(shape) * by), AtLeastNothing(light.b.Dot(shape) * by), by };
    }

    bool TakeStrongest(ColourWaves& light, Vector& direction, Colour& colour, float scale)
    {
        const auto grey = [&](size_t i) { return (light.r.of[i] * 0.3f + light.g.of[i] * 0.59f) + light.b.of[i] * 0.11f; }; // 823EE888
        direction = { -grey(3), -grey(1), grey(2) };
        const float length = MulAdd(direction.z, direction.z, MulAdd(direction.x, direction.x, direction.y * direction.y));
        if (length < 9.999999439624929e-11f)
            return false;
        direction.Normalize();
        const Waves shape = WavesTowards(direction);
        colour = PartOf(light, shape) * scale;
        light.Take(shape, colour);
        return true;
    }

    void TakeHalves(ColourWaves& light, Colour& colour, bool below, bool above)
    {
        Waves shape;
        if (below)
            shape = shape + WavesFromBelow();
        if (above)
            shape = shape + WavesFromAbove();
        const Colour part = PartOf(light, shape);
        if (!(part.r > 0.0f || part.g > 0.0f || part.b > 0.0f))
            return;
        colour = colour + part;
        light.Take(shape, part);
    }

    float Distance(const ColourWaves& a, const ColourWaves& b)
    {
        const auto one = [](const Waves& x, const Waves& y) {
            const Waves d = x - y;
            return d.Dot(d);
        };
        const float red = one(a.r, b.r), green = one(a.g, b.g), blue = one(a.b, b.b);
        return (green + blue) + red;
    }
}
