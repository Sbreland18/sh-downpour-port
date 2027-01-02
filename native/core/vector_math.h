#pragma once
// The engine's vectors, rotations and matrices.

#include <array>
#include <cstdint>

namespace Native
{
    struct Vector
    {
        float x = 0, y = 0, z = 0;
        bool operator==(const Vector&) const = default;
        Vector operator+(const Vector& b) const { return { x + b.x, y + b.y, z + b.z }; }

        // Makes the length 1. False, and unchanged, when the squared length is not above `tolerance`.
        bool Normalize(float tolerance = 1.0e-8f);
    };

    // Angles in the engine's units: 65,536 to a full turn.
    struct Rotator
    {
        int32_t pitch = 0, yaw = 0, roll = 0;
        bool operator==(const Rotator&) const = default;
    };

    // Rows are the X, Y and Z axes and the origin.
    struct Matrix
    {
        std::array<std::array<float, 4>, 4> m{};

        static Matrix FromRotationAndOrigin(const Rotator& rotation, const Vector& origin);
        Matrix Transposed() const;
        Matrix Inverse() const;
        void NormalizeAxes(); // makes the axes' lengths 1, except for those that are nearly 0
        // Of its axes. Numbers closer to 0 than `least` count as 0.
        Rotator ToRotator(float least = 0) const;
    };
    Matrix operator*(const Matrix& a, const Matrix& b);
    Rotator ToRotator(const Vector& v); // the angles that turn forwards to where a vector points. 8234EF90

    struct Quaternion
    {
        float x = 0, y = 0, z = 0, w = 0;
    };
    Matrix ToMatrix(const Quaternion& q, const Vector& place = {}, float scale = 1.0f);
    Quaternion ToQuaternion(const Matrix& a, bool other_order = false); // in some places the original adds the diagonal up in another order
    // The axis of a turn, and its angle in radians.
    Vector ToAxis(const Quaternion& q, float& angle);

    // Sine and cosine of an angle in engine units, from a table of 16,384 steps (the angle's low two bits are ignored).
    float SinOfAngle(int32_t angle);
    float CosOfAngle(int32_t angle);
}
