#include "thrown_shadow.h"

#include "aims.h"
#include "components.h"
#include "scalar_math.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cfloat>
#include <cmath>
#include <vector>

namespace Native::Scene
{
    namespace
    {
        constexpr float kNearest = 0.1f; // of the lamp's view

        Vector OfLengthOne(const Vector& v, float square)
        {
            if (square == 1)
                return v;
            if (square < 1e-8f)
                return {};
            const float by = float(1 / std::sqrt(double(square)));
            return { v.x * by, v.y * by, v.z * by };
        }

        float Least(float a, float b) { return a - b >= 0 ? b : a; }
        float Most(float a, float b) { return a - b >= 0 ? a : b; }

        struct Corners // of a box, and its edges
        {
            std::array<Vector, 8> points;
            static constexpr uint8_t kEdges[12][2] = { { 0, 1 }, { 1, 3 }, { 3, 2 }, { 2, 0 }, { 4, 5 }, { 5, 7 }, { 7, 6 }, { 6, 4 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };

            Corners(const Vector& low, const Vector& high) // 828574B0
            {
                for (size_t i = 0; i < 8; i++)
                    points[i] = { i & 4 ? low.x : high.x, i & 2 ? low.y : high.y, i & 1 ? low.z : high.z };
            }
        };

        struct Depths
        {
            float least = FLT_MAX, most = -FLT_MAX;
        };

        // 8234FBF0, of which only how deep the corners are matters
        Depths DepthsOf(const Vector& low, const Vector& high, const Matrix& to)
        {
            Depths all;
            for (const float x : { low.x, high.x })
                for (const float y : { low.y, high.y })
                    for (const float z : { low.z, high.z })
                    {
                        const float at = ((x * to.m[0][2] + y * to.m[1][2]) + z * to.m[2][2]) + to.m[3][2];
                        all.least = std::fmin(all.least, at), all.most = std::fmax(all.most, at);
                    }
            return all;
        }

        // 82857858: the narrowest rectangle around all of it, looking along `way`: one of its sides lies along an edge of the thing. It fills -1 to 1
        std::optional<Matrix> Fit(const Vector& way, const std::array<Vector, 8>& points, float& ratio)
        {
            float best = FLT_MAX, move_x = 0, move_y = 0;
            bool any = false;
            Vector right, up;
            for (const auto& edge : Corners::kEdges)
            {
                const Vector &a = points[edge[0]], &b = points[edge[1]], d{ b.x - a.x, b.y - a.y, b.z - a.z };
                const float along = MulAdd(d.x, way.x, MulAdd(d.y, way.y, d.z * way.z));
                const Vector flat{ d.x - way.x * along, d.y - way.y * along, d.z - way.z * along };
                const Vector u = OfLengthOne(flat, MulAdd(flat.y, flat.y, MulAdd(flat.x, flat.x, flat.z * flat.z)));
                const Vector side{ MulSub(u.z, way.y, u.y * way.z), MulSub(u.x, way.z, u.z * way.x), MulSub(u.y, way.x, u.x * way.y) };
                const Vector v = OfLengthOne(side, MulAdd(side.y, side.y, MulAdd(side.x, side.x, side.z * side.z)));
                float low_u = FLT_MAX, high_u = -FLT_MAX, low_v = FLT_MAX, high_v = -FLT_MAX;
                for (const Vector& p : points)
                {
                    const float on_u = MulAdd(p.x, u.x, MulAdd(p.z, u.z, p.y * u.y)), on_v = MulAdd(p.x, v.x, MulAdd(p.z, v.z, p.y * v.y));
                    low_u = Least(low_u, on_u), high_u = Most(high_u, on_u), low_v = Least(low_v, on_v), high_v = Most(high_v, on_v);
                }
                const float width = high_u - low_u, height = high_v - low_v, area = height * width;
                if (!(area < best - 0.05f) || area <= 1e-5f)
                    continue;
                any = true, best = area;
                const float by_width = 1 / width, by_height = 1 / height;
                const auto wide = [](const Vector& of, float by) { return Vector{ of.x * 2 * by, of.y * 2 * by, of.z * 2 * by }; };
                right = wide(u, by_width), up = wide(v, by_height);
                move_x = (high_u + low_u) * 0.5f, move_y = (high_v + low_v) * 0.5f;
                if (height > width) // the longer side goes along x
                {
                    const Vector was = right;
                    right = { -up.x, -up.y, -up.z }, up = was, ratio = by_width * height;
                    const float x = move_x;
                    move_x = -move_y, move_y = x;
                }
                else
                    ratio = by_height * width;
            }
            if (!any || best <= 1e-5f)
                return {};
            Matrix turn, move;
            turn.m = { { { right.x, up.x, way.x, 0 }, { right.y, up.y, way.y, 0 }, { right.z, up.z, way.z, 0 }, { 0, 0, 0, 1 } } };
            move.m = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { move_x, move_y, 0, 1 } } };
            return turn * move;
        }

        // Sizes shrink with the distance, and z goes from 0 to 1 between two of them.
        Matrix Between(float nearest, float farthest)
        {
            Matrix lens;
            const float by = farthest / (farthest - nearest);
            lens.m = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, by, 1 }, { 0, 0, -(farthest * nearest / (farthest - nearest)), 0 } } };
            return lens;
        }

        uint32_t PowerBelow(uint32_t dots) { return std::bit_ceil(dots) / 2; } // the largest power of two that is less
    }

    std::optional<ShadowSpace> SpaceOfShadow(const ShadowLamp& lamp, const ShadowBounds& of)
    {
        Vector away{ of.middle.x - lamp.place.x, of.middle.y - lamp.place.y, of.middle.z - lamp.place.z };
        const float square = MulAdd(away.z, away.z, MulAdd(away.y, away.y, away.x * away.x)), at_least = lamp.farther * of.radius;
        float distance = std::sqrt(square), slope = 0;
        ShadowSpace space;
        space.from = lamp.place;
        if (distance > of.radius)
            slope = Least(float(1 / std::sqrt(double((distance - of.radius) * (distance + of.radius)))) * of.radius, 1);
        if (distance <= at_least)
        {
            const Vector way = OfLengthOne(away, square);
            away = { way.x * of.radius * lamp.farther, way.y * of.radius * lamp.farther, way.z * of.radius * lamp.farther };
            space.from = { of.middle.x - away.x, of.middle.y - away.y, of.middle.z - away.z };
            distance = at_least, slope = 1;
        }
        const float by = 1 / distance, steeper = 1 / slope;
        Matrix wider;
        wider.m = { { { 1, 0, 0, 0 }, { 0, steeper, 0, 0 }, { 0, 0, steeper, 0 }, { 0, 0, 0, 1 } } };
        const Matrix seen = TurnBack(ToRotator({ away.x * by, away.y * by, away.z * by })) * wider;

        const Vector middle{ of.middle.x - space.from.x, of.middle.y - space.from.y, of.middle.z - space.from.z };
        const Vector low{ middle.x - of.half.x, middle.y - of.half.y, middle.z - of.half.z }, high{ middle.x + of.half.x, middle.y + of.half.y, middle.z + of.half.z };
        std::array<Vector, 8> on_screen;
        const Corners box(low, high);
        for (size_t i = 0; i < 8; i++)
        {
            const Vector& p = box.points[i];
            const Vector there{ MulAdd(p.y, seen.m[1][0], MulAdd(p.z, seen.m[2][0], p.x * seen.m[0][0])) + seen.m[3][0], MulAdd(p.x, seen.m[0][1], MulAdd(p.y, seen.m[1][1], p.z * seen.m[2][1])) + seen.m[3][1],
                                MulAdd(p.x, seen.m[0][2], MulAdd(p.y, seen.m[1][2], p.z * seen.m[2][2])) + seen.m[3][2] };
            const float shrinks = there.x < 1e-5f ? 0 : 1 / there.x;
            on_screen[i] = there.x < 1e-5f ? Vector{ FLT_MAX, FLT_MAX, FLT_MAX } : Vector{ shrinks * there.x, shrinks * there.y, shrinks * there.z };
        }
        const std::optional<Matrix> fit = Fit({ 1, 0, 0 }, on_screen, space.ratio);
        if (!fit)
            return {};
        const Matrix all = seen * *fit;
        const Depths depths = DepthsOf(low, high, all);
        const float nearest = Most(kNearest, depths.least);
        space.thrower = all * Between(nearest, depths.most);
        space.receiver = all * Between(nearest, lamp.reach);
        space.depth = DepthsOf(low, high, space.thrower).most;
        return space;
    }

    ShadowSize SizeOfShadow(const ShadowSpace& space, float radius, float scale, float distance, int32_t least, int32_t most, int32_t fades)
    {
        constexpr uint32_t kLeast = 32, kMost = 1024, kFades = 64, kInside = kShadowPicture - 2 * kShadowEdge;
        const uint32_t smallest = least > 0 ? uint32_t(least) : kLeast, largest = most > 0 ? uint32_t(most) : kMost, full = fades > 0 ? uint32_t(fades) : kFades;
        const uint32_t wanted = uint32_t(std::max(scale * radius / Most(distance, 1) * 1.27323997f, 0.0f)); // 4 / pi
        const uint32_t from = std::min(smallest, kInside), to = std::min(largest - 2 * kShadowEdge, kInside);
        const uint32_t dots = wanted < from ? from : std::min(wanted, to);
        ShadowSize size;
        size.width = PowerBelow(dots), size.height = PowerBelow(uint32_t(float(dots) / space.ratio));
        const float strength = wanted > full ? 1 : wanted > smallest ? (float(wanted - smallest) - 1) / (float(full - smallest) - 1) : 0; // 828573D0
        size.shown = strength > 1.0f / 256;
        return size;
    }

    float ShadowBias(const ShadowSize& size) { return 0.012f * 512 / float(std::max(size.width, size.height)); }

    Matrix FromDots(const Matrix& lens)
    {
        Matrix to;
        to.m = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, lens.m[2][2], 1 }, { 0, 0, lens.m[3][2], 0 } } };
        return to;
    }

    Matrix FromScreenToShadow(const ShadowSpace& space, const ShadowSize& size, const Matrix& lens, const Matrix& back, const Vector& eye)
    {
        constexpr float kDot = 1 / float(kShadowPicture);
        const float half_width = float(size.width) * kDot * 0.5f, half_height = float(size.height) * kDot * 0.5f, start = float(kShadowEdge) + 0.5f;
        Matrix move, place;
        move.m = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { eye.x - space.from.x, eye.y - space.from.y, eye.z - space.from.z, 1 } } };
        place.m = { { { half_width, 0, 0, 0 }, { 0, -half_height, 0, 0 }, { 0, 0, 1 / space.depth, 0 }, { MulAdd(start, kDot, half_width), MulAdd(start, kDot, half_height), 0, 1 } } };
        return FromDots(lens) * (back * move * space.thrower * place);
    }
}
