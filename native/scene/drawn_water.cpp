#include "drawn_water.h"

#include "fields.h"
#include "scalar_math.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace Native::Scene
{
    namespace
    {
        // The two triangles of each square, in a grid of `across` by `down` squares whose corners start at `first`
        void Squares(int32_t across, int32_t down, uint32_t first, std::vector<uint16_t>& order)
        {
            const uint32_t row = uint32_t(across) + 1;
            for (uint32_t y = 0; y < uint32_t(down); y++)
            {
                for (uint32_t x = 0; x < uint32_t(across); x++)
                {
                    const uint32_t at = first + y * row + x, below = at + row;
                    for (const uint32_t corner : { at + 1, at, below, at + 1, below, below + 1 })
                        order.push_back(uint16_t(corner));
                }
            }
        }
        // A 16-bit float, towards zero; what is too large becomes the largest there is (vpkd3d128)
        uint16_t ToHalf(float value)
        {
            const uint32_t bits = std::bit_cast<uint32_t>(value), sign = bits >> 16 & 0x8000, power = bits >> 23 & 0xFF, rest = bits >> 13 & 0x3FF;
            if (!(std::fabs(value) <= 65504.0f))
                return uint16_t(sign | 0x7FFF);
            if (power > 0x70)
                return uint16_t(sign | (((power - 0x70) << 10) + rest));
            return uint16_t(sign | (0x71 - power > 31 ? 0 : (0x400 + rest) >> (0x71 - power)));
        }
        float MinusSquare(float v) { return LessMul(v, v, 1.0f); }
    }

    void StripsOfWater(const Water& water, int32_t across, int32_t down, DrawnWater& drawn)
    {
        constexpr float kOver = 0.2f; // of a point: how far they reach into the part with waves
        const Water::Place& begin = water.begins[size_t(water.now)];
        const float width = float(water.all_points[0]), height = float(water.all_points[1]), columns = float(across), rows = float(down);
        const float left = float(begin[0]), top = float(begin[1]), right = float(begin[0] + water.points[0]), bottom = float(begin[1] + water.points[1]);
        // Each is fine where it meets the waves and coarse away from them
        const auto strip = [&](auto&& place) {
            const uint32_t first = uint32_t(drawn.corners.size());
            for (int32_t y = 0; y <= down; y++)
            {
                for (int32_t x = 0; x <= across; x++)
                    drawn.corners.push_back({ 0, place(float(x), float(y)), {} });
            }
            Squares(across, down, first, drawn.order);
        };
        const float into_left = (left + kOver) / width, into_right = (right - kOver) / width, into_top = (top + kOver) / height, into_bottom = (bottom - kOver) / height;
        strip([&](float x, float y) { return std::array{ MinusSquare(1.0f - x / columns) * into_left, y * (bottom / height / rows) }; });
        strip([&](float x, float y) {
            const float part = y / rows;
            return std::array{ x * (right / width / columns), MulAdd((1.0f - into_bottom) * part, part, into_bottom) };
        });
        strip([&](float x, float y) {
            const float part = x / columns;
            return std::array{ MulAdd((1.0f - into_right) * part, part, into_right), MulAdd(y, (1.0f - top / height) / rows, top / height) };
        });
        strip([&](float x, float y) { return std::array{ MulAdd(x, (1.0f - left / width) / columns, left / width), MinusSquare(1.0f - y / rows) * into_top }; });
    }

    void HeightsOfWater(const Water& water, DrawnWater& drawn)
    {
        drawn.across = uint32_t(water.points[0]) + 1, drawn.down = uint32_t(water.points[1]) + 1;
        drawn.heights.assign(size_t(drawn.across) * drawn.down, {});
        const std::vector<float>& all = water.heights[size_t(water.now)];
        const auto at = [&](int32_t x, int32_t y) { return all[size_t(y) * size_t(water.row) + size_t(x)]; };
        // The outer points stay as they are, level. Four at a time, as the original takes them
        for (int32_t y = 1; y < water.points[1]; y++)
        {
            for (int32_t x = 0; x < (water.points[0] + 2) / 4 * 4 && x < water.points[0]; x++)
            {
                const float here = at(x + 1, y), before = at(x, y);
                const float above = at(x + 1, y - 1), above_before = at(x, y - 1), below = at(x + 1, y + 1), below_before = at(x, y + 1);
                const float rises = above - below_before, falls = below - above_before;
                drawn.heights[size_t(y) * drawn.across + size_t(x)] = { ToHalf(here), ToHalf(falls + (rises + (here - before))), ToHalf((falls - rises) + (below - above)), 0 };
            }
        }
    }

    void DivideWater(ScriptMachine& m, ScriptObject& component, const Water& water, int32_t way, DrawnWater& drawn)
    {
        // Which corner a patch starts from and where the next one is, so that those far away come first, for eight directions
        static constexpr Color kFirst[8] = { { 0, -1, 0, 0 }, { -1, 0, 0, 0 }, { 1, 0, 0, 0 }, { 0, -1, 0, 0 }, { 0, 1, 0, 0 }, { 1, 0, 0, 0 }, { -1, 0, 0, 0 }, { 0, 1, 0, 0 } };
        static constexpr Color kSecond[8] = { { -1, 0, 1, 1 }, { 0, -1, 1, 1 }, { 0, -1, 0, 1 }, { 1, 0, 0, 1 }, { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 1, 1, 0 }, { -1, 0, 1, 0 } };
        const float scale = water.seen && water.waves ? Field<float>(m, component, u"FluidHeightScale") : 0.0f;
        drawn.grid = { water.size[0], water.size[1], Field<float>(m, component, u"LightingContrast") / water.step[0] * scale, 0 };

        const float finer = Field<float>(m, component, u"GPUTessellationFactor");
        static const float kFirstLevel = 1.0f / float(std::log(2.0));
        const auto by_two = [](float v) { return kFirstLevel * float(std::log(double(v))); };
        const float step = float(WholeNumber(float(std::floor(double(by_two(finer) / by_two(4.0f))))));
        const float each = float(std::exp(double(float(std::log(4.0))) * double(step - 1.0f)));
        drawn.pieces = finer / each;
        for (size_t i = 0; i < 2; i++)
            drawn.patches[i] = std::max(WholeNumber(float(std::ceil(double(float(water.points[i]) * each)))), 1);

        const float across = float(drawn.patches[0]), down = float(drawn.patches[1]);
        const Water::Place& begin = water.begins[size_t(water.now)];
        drawn.first = kFirst[way], drawn.second = kSecond[way], drawn.other_way = way % 2;
        drawn.on_heights = { float(water.points[0]) / float(water.all_points[0]), float(water.points[1]) / float(water.all_points[1]), float(begin[0]) / float(water.all_points[0]), float(begin[1]) / float(water.all_points[1]) };
        drawn.division = std::fabs(drawn.first[0]) < 0.1f ? Color{ scale, down, 1.0f / down, 1.0f / across } : Color{ scale, across, 1.0f / across, 1.0f / down };
        for (Color* const one : { &drawn.first, &drawn.second })
            (*one)[0] /= across, (*one)[1] /= down;
        drawn.spline = { 0.4f, 10, 0, 0 };
    }

    void PlaceFineRipples(const Water& water, DrawnWater& drawn)
    {
        const float half = water.ripples_size * 0.5f;
        drawn.fine_start = drawn.fine_size = { 0, 0, 0, 1 };
        for (size_t i = 0; i < 2; i++)
        {
            const float middle = (water.ripples ? water.ripples_at : water.ripples_near)[i], low = middle - half, high = middle + half;
            drawn.fine_size[i] = water.size[i] / (high - low);
            drawn.fine_start[i] = MulAdd(water.size[i], 0.5f, low) / water.size[i];
        }
    }

    DrawnWater WaterToDraw(ScriptMachine& m, ScriptObject& component, const Water& water, const Vector& ahead) // 828EB7A8, 828FAD28
    {
        DrawnWater drawn;
        const float coarse = 1.0f / Field<float>(m, component, u"GridSpacingLowRes");
        const int32_t across = std::max(WholeNumber(coarse * water.size[0]), 1), down = std::max(WholeNumber(coarse * water.size[1]), 1);
        const Matrix into = Field<Matrix>(m, component, u"LocalToWorld").Inverse();
        const auto along = [&](size_t k) { return ahead.x * into.m[0][k] + ahead.y * into.m[1][k] + ahead.z * into.m[2][k]; };
        const int32_t way = (int32_t(std::floor(std::atan2(along(1), along(0)) * 4.0f / std::numbers::pi_v<float>)) + 8) % 8;
        DivideWater(m, component, water, way, drawn);
        PlaceFineRipples(water, drawn);
        drawn.waves = water.seen;
        if (drawn.waves)
        {
            StripsOfWater(water, std::max(across / 2, 1), std::max(down / 2, 1), drawn);
            HeightsOfWater(water, drawn);
            return drawn;
        }
        const float wide = 1.0f / float(across), high = 1.0f / float(down); // 828FA488
        float y = 0;
        for (int32_t row = 0; row <= down; row++, y += high)
        {
            float x = 0;
            for (int32_t i = 0; i <= across; i++, x += wide)
                drawn.corners.push_back({ 0, { x, y }, {} });
        }
        Squares(across, down, 0, drawn.order);
        return drawn;
    }

    void FillWater(const CompiledShader& shader, Constants& values, const DrawnWater& water, bool with_waves)
    {
        const auto put = [&](const char* name, const Color& value) { values.Put(shader.FindForShape(name), &value, sizeof(value)); };
        put("GridSize", water.grid);
        if (!with_waves)
            return;
        put("TessellationParameters", water.division), put("TessellationFactors1", water.first), put("TessellationFactors2", water.second);
        put("TexcoordScaleBias", water.on_heights), put("SplineParameters", water.spline);
    }
}
