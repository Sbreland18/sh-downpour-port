#include "vector_math.h"

#include "scalar_math.h"

#include <cmath>
#include <functional>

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

        // Part of sub_82350350, from the angle in radians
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

    // sub_82343618. Estimates of the reciprocal are refined twice, as in the original.
    Matrix Matrix::Inverse() const
    {
        const auto& a = m;
        const auto less = [](float from, float x, float y) { return -(x * y - from); }; // -0 if nothing is left
        const auto minor = [&](size_t i, size_t j, size_t c) { return less(a[i][c] * a[j][c + 1], a[j][c], a[i][c + 1]); };
        const float p01 = minor(0, 1, 2), p02 = minor(0, 2, 2), p03 = minor(0, 3, 2), p12 = minor(1, 2, 2), p13 = minor(1, 3, 2), p23 = minor(2, 3, 2);
        const float q01 = minor(0, 1, 0), q02 = minor(0, 2, 0), q03 = minor(0, 3, 0), q12 = minor(1, 2, 0), q13 = minor(1, 3, 0), q23 = minor(2, 3, 0);
        Matrix r;
        r.m[0] = { a[3][1] * p12 + less(a[1][1] * p23, a[2][1], p13), less(a[2][1] * p03, a[3][1], p02) - a[0][1] * p23,
                   a[3][1] * p01 + less(a[0][1] * p13, a[1][1], p03), less(a[1][1] * p02, a[2][1], p01) - a[0][1] * p12 };
        r.m[1] = { less(a[2][0] * p13, a[3][0], p12) - a[1][0] * p23, a[3][0] * p02 + less(a[0][0] * p23, a[2][0], p03),
                   less(a[1][0] * p03, a[3][0], p01) - a[0][0] * p13, a[2][0] * p01 + less(a[0][0] * p12, a[1][0], p02) };
        r.m[2] = { a[3][3] * q12 + less(a[1][3] * q23, a[2][3], q13), less(a[2][3] * q03, a[3][3], q02) - a[0][3] * q23,
                   a[3][3] * q01 + less(a[0][3] * q13, a[1][3], q03), less(a[1][3] * q02, a[2][3], q01) - a[0][3] * q12 };
        r.m[3] = { less(a[2][2] * q13, a[3][2], q12) - a[1][2] * q23, a[3][2] * q02 + less(a[0][2] * q23, a[2][2], q03),
                   less(a[1][2] * q03, a[3][2], q01) - a[0][2] * q13, a[2][2] * q01 + less(a[0][2] * q12, a[1][2], q02) };
        const float determinant = (r.m[0][3] * a[3][0] + r.m[0][2] * a[2][0]) + (r.m[0][1] * a[1][0] + r.m[0][0] * a[0][0]);
        const float first = 1.0f / determinant;
        const auto closer = [&](float e) { return e * (1.0f - determinant * e) + e; };
        float by = closer(closer(first));
        if (std::isnan(by))
            by = first;
        for (auto& row : r.m)
            for (float& x : row)
                x *= by;
        return r;
    }

    // sub_823A5AC8
    void Matrix::NormalizeAxes()
    {
        for (size_t i = 0; i < 3; i++)
            if (const float square = MulAdd(m[i][1], m[i][1], MulAdd(m[i][2], m[i][2], m[i][0] * m[i][0])); square > 0x1.5798eep-27f)
                for (const auto by = float(1.0 / std::sqrt(double(square))); float& x : { std::ref(m[i][0]), std::ref(m[i][1]), std::ref(m[i][2]) })
                    x *= by;
    }

    Rotator ToRotator(const Vector& v)
    {
        const auto angle = [](float radians) { return int32_t(Floor(double(float(double(radians * 65535.0f) * 0x1.45f306dc9c883p-3) + 0.5f))); };
        const int32_t yaw = angle(float(Atan2(v.y, v.x)));
        return { angle(float(Atan2(v.z, std::sqrt(MulAdd(v.y, v.y, v.x * v.x))))), yaw, 0 };
    }

    // sub_82350350, and sub_825D87B8 with numbers near 0 left out
    Rotator Matrix::ToRotator(float least) const
    {
        const auto near = [&](float x) { return std::fabs(x) < least ? 0.0f : x; };
        Rotator r;
        r.yaw = Units(Atan2(near(m[0][1]), near(m[0][0])));
        r.pitch = Units(Atan2(near(m[0][2]), near(std::sqrt(MulAdd(m[0][1], m[0][1], m[0][0] * m[0][0])))));
        const auto side = FromRotationAndOrigin(r, {}).m[1]; // of the rotation without roll
        const auto along = [&](const std::array<float, 4>& axis) { return MulAdd(side[0], axis[0], MulAdd(side[2], axis[2], side[1] * axis[1])); };
        r.roll = Units(Atan2(near(along(m[2])), near(along(m[1]))));
        return r;
    }

    // sub_82343478
    Matrix ToMatrix(const Quaternion& q, const Vector& place, float scale)
    {
        const float x2 = q.x * 2.0f * scale, y2 = q.y * 2.0f * scale, z2 = q.z * 2.0f * scale;
        const float xx = q.x * x2, xy = q.x * y2, xz = q.x * z2, yy = q.y * y2, yz = q.y * z2, zz = q.z * z2;
        const float wx = q.w * x2, wy = q.w * y2, wz = q.w * z2;
        Matrix m;
        m.m[0] = { scale - (zz + yy), wz + xy, xz - wy, 0.0f };
        m.m[1] = { xy - wz, scale - (zz + xx), wx + yz, 0.0f };
        m.m[2] = { wy + xz, yz - wx, scale - (yy + xx), 0.0f };
        m.m[3] = { place.x, place.y, place.z, 1.0f };
        return m;
    }

    // UObject::execQuatFromRotator, 82339210
    Quaternion ToQuaternion(const Matrix& a, bool other_order)
    {
        const auto& m = a.m;
        bool nothing = true;
        for (int i = 0; i < 9; i++)
            nothing = nothing && std::fabs(m[size_t(i) / 3][size_t(i) % 3]) < 0x1.a36e2ep-14f;
        if (nothing)
            return { 0, 0, 0, 1 };
        const float trace = other_order ? (m[0][0] + m[2][2]) + m[1][1] : (m[2][2] + m[1][1]) + m[0][0];
        std::array<float, 4> q{};
        if (trace > 0.0f)
        {
            const float inverse = float(1.0 / std::sqrt(double(trace + 1.0f)));
            const float s = inverse * 0.5f;
            q = { (m[1][2] - m[2][1]) * s, (m[2][0] - m[0][2]) * s, (m[0][1] - m[1][0]) * s, (1.0f / inverse) * 0.5f };
        }
        else
        {
            size_t i = m[1][1] > m[0][0] ? 1 : 0;
            if (m[2][2] > m[i][i])
                i = 2;
            const size_t j = (i + 1) % 3, k = (j + 1) % 3;
            const float inverse = float(1.0 / std::sqrt(double(((m[i][i] - m[j][j]) - m[k][k]) + 1.0f)));
            const float s = inverse * 0.5f;
            q[i] = (1.0f / inverse) * 0.5f;
            q[3] = (m[j][k] - m[k][j]) * s;
            q[j] = (m[i][j] + m[j][i]) * s;
            q[k] = (m[i][k] + m[k][i]) * s;
        }
        return { q[0], q[1], q[2], q[3] };
    }

    // sub_82355C50
    Vector ToAxis(const Quaternion& q, float& angle)
    {
        const float w = q.w < -1.0f ? -1.0f : q.w < 1.0f ? q.w : 1.0f;
        angle = float(Acos(w)) * 2.0f;
        const float square = float(1.0 - double(q.w) * double(q.w)), length = std::sqrt(square >= 0.0f ? square : 0.0f);
        if (length < 0x1.a36e2ep-14f)
            return { 1.0f, 0.0f, 0.0f };
        const float by = 1.0f / length;
        return { by * q.x, q.y * by, q.z * by };
    }
}
