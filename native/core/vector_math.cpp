#include "vector_math.h"

#include "scalar_math.h"

#include <cmath>

namespace Native
{
    namespace
    {
        constexpr int kSineSteps = 16384;
        constexpr int32_t kQuarterTurn = 16384;

        const std::array<float, kSineSteps>& SineTable()
        {
            static const std::array<float, kSineSteps> table = []
            {
                std::array<float, kSineSteps> t{};
                for (int i = 0; i < kSineSteps; i++)
                    t[size_t(i)] = float(Sin(float(float(i) * 2.0f * 0x1.921fb54442d18p-13))); // pi / 16384
                return t;
            }();
            return table;
        }

        // a * b + c in the console's order: the product is exact, then one rounding to double and one to float.
        float MulAdd(float a, float b, float c)
        {
            return float(double(a) * double(b) + double(c));
        }

        float MulSub(float a, float b, float c)
        {
            return float(double(a) * double(b) - double(c));
        }
    }

    float SinOfAngle(int32_t angle)
    {
        return SineTable()[(uint32_t(angle) >> 2) % kSineSteps];
    }

    float CosOfAngle(int32_t angle)
    {
        return SinOfAngle(int32_t(uint32_t(angle) + uint32_t(kQuarterTurn)));
    }

    bool Vector::Normalize(float tolerance)
    {
        const float squared = MulAdd(z, z, MulAdd(x, x, y * y));
        if (!(squared > tolerance))
            return false;
        const auto scale = float(1.0 / std::sqrt(double(squared)));
        x *= scale;
        y *= scale;
        z *= scale;
        return true;
    }

    Matrix Matrix::FromRotationAndOrigin(const Rotator& rotation, const Vector& origin)
    {
        const float sp = SinOfAngle(rotation.pitch), cp = CosOfAngle(rotation.pitch);
        const float sy = SinOfAngle(rotation.yaw), cy = CosOfAngle(rotation.yaw);
        const float sr = SinOfAngle(rotation.roll), cr = CosOfAngle(rotation.roll);

        Matrix r;
        r.m[0] = { cy * cp, cp * sy, sp, 0.0f };
        r.m[1] = { MulSub(cy * sp, sr, cr * sy), MulAdd(sy * sp, sr, cy * cr), -(cp * sr), 0.0f };
        r.m[2] = { -MulAdd(cy * cr, sp, sy * sr), MulSub(cy, sr, cr * sy * sp), cp * cr, 0.0f };
        r.m[3] = { origin.x, origin.y, origin.z, 1.0f };
        return r;
    }
}
