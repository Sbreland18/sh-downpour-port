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

        // sub_82350350, from the angle in radians
        int32_t Units(double radians)
        {
            const float turned = float(double(float(radians) * 32768.0f) * 0x1.45f306dc9c883p-2);
            return WholeNumber(float(Floor(double(turned + 0.5f))));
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

    Matrix Matrix::Transposed() const
    {
        Matrix r;
        for (size_t i = 0; i < 4; i++)
            for (size_t k = 0; k < 4; k++)
                r.m[i][k] = m[k][i];
        return r;
    }

    Matrix operator*(const Matrix& a, const Matrix& b)
    {
        Matrix r;
        for (size_t i = 0; i < 4; i++)
            for (size_t k = 0; k < 4; k++) // vmsum4fp128's order
                r.m[i][k] = (a.m[i][0] * b.m[0][k] + a.m[i][1] * b.m[1][k]) + (a.m[i][2] * b.m[2][k] + a.m[i][3] * b.m[3][k]);
        return r;
    }

    Rotator Matrix::ToRotator() const
    {
        Rotator r;
        r.yaw = Units(Atan2(m[0][1], m[0][0]));
        r.pitch = Units(Atan2(m[0][2], std::sqrt(MulAdd(m[0][1], m[0][1], m[0][0] * m[0][0]))));
        const auto side = FromRotationAndOrigin(r, {}).m[1]; // of the rotation without roll
        const auto along = [&](const std::array<float, 4>& axis) { return MulAdd(side[0], axis[0], MulAdd(side[2], axis[2], side[1] * axis[1])); };
        r.roll = Units(Atan2(along(m[2]), along(m[1])));
        return r;
    }
}
