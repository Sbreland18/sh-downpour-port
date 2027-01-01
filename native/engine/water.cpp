#include "water.h"

#include "engine.h"
#include "scalar_math.h"
#include "sequences.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr float kStill = 5.0f;    // the unrest below which the waves stop
        constexpr float kPatience = 10.0f; // seconds after which waves that nobody is near stop

        Water* WaterOf(EngineState& state, const ScriptObject& c)
        {
            const auto it = state.waters.find(&c);
            return it == state.waters.end() ? nullptr : it->second.get();
        }

        // From the world into the surface's own space. 828F07C0 keeps it whenever the component moves.
        Matrix IntoWater(ScriptMachine& m, ScriptObject& c) { return Field<Matrix>(m, c, u"LocalToWorld").Inverse(); }

        // The original adds up what a point is in another space in two orders.
        Vector DownFirst(const Vector& p, const Matrix& at)
        {
            const auto along = [&](size_t k) { return MulAdd(p.x, at.m[0][k], MulAdd(p.y, at.m[1][k], p.z * at.m[2][k])) + at.m[3][k]; };
            return { along(0), along(1), along(2) };
        }
        Vector SideFirst(const Vector& p, const Matrix& at)
        {
            const auto along = [&](size_t k) { return MulAdd(p.x, at.m[0][k], MulAdd(p.z, at.m[2][k], p.y * at.m[1][k])) + at.m[3][k]; };
            return { along(0), along(1), along(2) };
        }

        bool Moves(ScriptMachine& m, ScriptObject& c, const Water& w) // 828EFB18
        {
            return w.waves && !Field<bool>(m, c, u"bPause") && (w.unrest >= kStill || !w.pushes[size_t(w.turn)].empty());
        }

        struct Around
        {
            std::array<float, 2> low, high;
            // Whether something of that size around a place is partly in it
            bool Meets(const Vector& p, float r) const { return p.x - r > low[0] && p.x + r < high[0] && p.y - r > low[1] && p.y + r < high[1]; }
        };
        // The original asks whether all of a thing is in the part, although it wants to know whether any of it is.
        Around WavesOf(ScriptMachine& m, ScriptObject& c, const Water& w) // 828EF8A0
        {
            Around r{};
            const Water::Place& begin = w.begins[size_t(w.now)];
            const float spacing = Field<float>(m, c, u"GridSpacing");
            for (size_t i = 0; i < 2; i++)
            {
                if (w.waves && w.seen)
                {
                    r.low[i] = MulSub(float(begin[i]), w.step[i], w.size[i] * 0.5f);
                    r.high[i] = w.reach[i] + r.low[i];
                    continue;
                }
                const int32_t quads = std::min(Field<int32_t>(m, c, i ? u"SimulationQuadsY" : +u"SimulationQuadsX"), WholeNumber(1.0f / spacing * w.size[i]));
                r.low[i] = MulSub(float(begin[i]), spacing, w.size[i] * 0.5f);
                r.high[i] = MulAdd(spacing, float(quads), r.low[i]);
            }
            return r;
        }
        Around RipplesOf(const Water& w) // 828F88C0
        {
            Around r{};
            const float half = w.ripples_size * 0.5f;
            for (size_t i = 0; i < 2; i++)
            {
                const float at = (w.ripples ? w.ripples_at : w.ripples_near)[i];
                r.low[i] = at - half, r.high[i] = at + half;
            }
            return r;
        }

        void Work(ScriptMachine& m, ScriptObject& c, Water& w) // 828ECC98
        {
            if (Field<bool>(m, c, u"bPause") || !w.waves)
                return;
            const std::vector<Water::Push>& pushes = w.pushes[size_t(w.turn)];
            for (const Water::Push& push : pushes)
                if (push.once)
                    MoveWaves(w, push);
            const float each = 1.0f / w.rate, time = w.seconds + w.left_over;
            const int32_t steps = WholeNumber(time / each);
            w.left_over = LessMul(float(steps), each, time);
            const float damping = Field<float>(m, c, u"FluidDamping"), speed = Field<float>(m, c, u"FluidTravelSpeed");
            for (int32_t i = 0; i < steps; i++)
            {
                for (const Water::Push& push : pushes)
                    if (!push.once)
                        MoveWaves(w, push);
                SpreadWaves(w, damping, speed);
                w.now = 1 - w.now;
            }
        }

        void MoveOn(ScriptMachine& m, EngineState& state, ScriptObject& c, Water& w, float seconds) // 828EDE20
        {
            if (!w.begun && Moves(m, c, w))
                w.seconds = seconds, Work(m, c, w);
            w.begun = false;
            w.seen = Field<bool>(m, c, u"bShowFluidSimulation") && Moves(m, c, w);
            if (w.ripples && !Field<bool>(m, c, u"bPause"))
            {
                if (!state.ripple)
                    throw NotWritten("fine ripples of water, which the graphics card works out");
                state.ripple(c, w);
            }
            w.unrest = w.struck ? 100.0f : std::fabs(w.sums[0] + w.sums[1]);
            w.pushes[size_t(w.turn)].clear();
            w.turn = 1 - w.turn;
            w.seconds = seconds;
            if (Moves(m, c, w))
                w.begun = true, Work(m, c, w);
        }

        void Rest(ScriptMachine& m, EngineState& state, ScriptObject& c, float seconds) // 828F2568
        {
            const Water& w = *WaterOf(state, c);
            float& left = Field<float>(m, c, u"DeactivationTimer");
            if (!(Field<bool>(m, c, u"EnableSimulation") || Field<bool>(m, c, u"EnableDetail")) || !(w.waves || w.ripples) || !(Field<float>(m, c, u"ViewDistance") > Field<float>(m, c, u"DeactivationDistance")))
                left = kPatience;
            else if ((left -= seconds) < 0.0f)
                MakeWater(m, state, c, false);
        }
    }

    void MoveWaves(Water& w, const Water::Push& push)
    {
        if (!w.waves)
            return;
        const size_t other = size_t(1 - w.now);
        const float r = push.radius, squared = r * r, by = float(double(w.step[0]) * 0x1.45f306dc9c883p-2) * push.strength / (w.rate * squared); // 1 / pi
        std::array<float, 2> at{};
        Water::Place from{}, to{};
        for (size_t i = 0; i < 2; i++)
        {
            at[i] = MulSub(w.size[i], 0.5f, float(w.begins[other][i]) * w.step[i]) + (i ? push.place.y : push.place.x);
            to[i] = std::min(WholeNumber(float(Ceil((at[i] + r) / w.step[i]))), w.points[i]);
            from[i] = std::max(WholeNumber(float(Floor((at[i] - r) / w.step[i]))), 1);
        }
        float y = float(from[1]) * w.step[1];
        for (int32_t j = from[1]; j < to[1]; j++, y += w.step[1])
        {
            const float down = y - at[1], down_squared = down * down;
            float x = float(from[0]) * w.step[0];
            for (int32_t i = from[0]; i < to[0]; i++, x += w.step[0])
            {
                const float side = x - at[0], away = MulAdd(side, side, down_squared);
                if (!(away < squared))
                    continue;
                float& height = w.heights[other][size_t(j * w.row + i)];
                height = MulAdd(squared - away, by, height);
                w.struck = true;
            }
        }
    }

    void SpreadWaves(Water& w, float damping, float travel_speed)
    {
        const size_t now = size_t(w.now), other = 1 - now;
        const Water::Place begin = w.wanted, &before = w.begins[now], &last = w.begins[other];
        std::vector<float>& to = w.heights[now];
        const std::vector<float>& from = w.heights[other];
        // What all three grids have in common, as seen from the new one. The outer points stay at rest.
        Water::Place low{}, high{};
        for (size_t i = 0; i < 2; i++)
        {
            low[i] = std::max({ last[i], before[i], begin[i] }), high[i] = std::max(low[i], std::min({ last[i], before[i], begin[i] }) + w.points[i]);
            low[i] -= begin[i], high[i] -= begin[i];
            if (low[i] == high[i])
                low[i] = high[i] = 0;
        }
        float keeps = LessMul(damping, 0x1.111112p-5f, 1.0f); // 1 / 30
        keeps = !(keeps < 0.0f) ? !(keeps < 1.0f) ? 1.0f : keeps : 0.0f;
        w.sums[1] = w.sums[0], w.sums[0] = 0.0f;
        // The new heights overwrite those of the grid before the last one, whose points may be elsewhere: in the order in which none is lost.
        struct Way { int32_t first, end, by; };
        const auto way = [&](size_t i) {
            return begin[i] - before[i] >= 0 ? Way{ std::min(low[i] + 1, high[i]), high[i], 1 } : Way{ std::max(high[i] - 1, low[i]), low[i], -1 };
        };
        const Way rows = way(1), columns = way(0);
        const auto height = [&](const std::vector<float>& grid, const Water::Place& corner, int32_t x, int32_t y) {
            return grid[size_t((y + begin[1] - corner[1]) * w.row + x + begin[0] - corner[0])];
        };
        for (int32_t y = rows.first; y != rows.end; y += rows.by)
            for (int32_t x = columns.first; x != columns.end; x += columns.by)
            {
                const float four = height(from, last, x, y) * 4.0f;
                const float around = height(from, last, x, y - 1) + height(from, last, x, y + 1) + height(from, last, x - 1, y) + height(from, last, x + 1, y);
                const float next = MulSub(MulAdd(around - four, travel_speed, four), 0.5f, height(to, before, x, y)) * keeps;
                w.sums[0] = std::fabs(next) + w.sums[0];
                to[size_t(y * w.row + x)] = next;
            }
        w.begins[now] = begin;
        w.struck = false;
        const auto rest = [&](int32_t y, int32_t x, int32_t end) {
            for (; x < end; x++)
                to[size_t(y * w.row + x)] = 0.0f;
        };
        for (int32_t y = 1; y <= low[1]; y++)
            rest(y, 1, w.points[0] + 1);
        if (low[0] > 0 || high[0] < w.points[0])
            for (int32_t y = low[1] + 1; y < high[1]; y++)
                rest(y, 1, low[0] + 1), rest(y, high[0], w.points[0]);
        for (int32_t y = high[1]; y < w.points[1]; y++)
            rest(y, 1, w.points[0] + 1);
    }

    MeshBounds MeasureWater(ScriptMachine& m, ScriptObject& c)
    {
        const Matrix& at = Field<Matrix>(m, c, u"LocalToWorld");
        const float w = Field<float>(m, c, u"FluidWidth") * 0.5f, h = Field<float>(m, c, u"FluidHeight") * 0.5f;
        std::array<std::array<float, 3>, 8> corners{};
        for (size_t k = 0; k < 3; k++)
        {
            const float x = at.m[0][k], y = at.m[1][k], z = at.m[2][k], o = at.m[3][k];
            const float right = x * w, left = -w * x, up = y * h, down = -h * y, below = z * -10.0f, above = z * 10.0f;
            corners[0][k] = left + below + down + o;
            corners[1][k] = right + (below + o) + down;
            corners[2][k] = k ? up + right + (below + o) : up + (below + o) + right;
            corners[3][k] = k ? left + o + up + below : up + (below + o) + left;
            const float top = MulAdd(z, 10.0f, o);
            corners[4][k] = k ? above + left + down + o : top + down + left;
            corners[5][k] = k ? above + right + o + down : top + down + right;
            corners[6][k] = k ? above + right + o + up : top + up + right;
            corners[7][k] = k ? above + (left + o) + up : top + up + left;
        }
        std::array<float, 3> low = corners[0], high = corners[0], half{}, middle{};
        for (const auto& p : corners)
            for (size_t k = 0; k < 3; k++)
                low[k] = low[k] - p[k] >= 0.0f ? p[k] : low[k], high[k] = high[k] - p[k] >= 0.0f ? high[k] : p[k];
        for (size_t k = 0; k < 3; k++) // 823D4B88
            half[k] = (high[k] - low[k]) * 0.5f, middle[k] = low[k] + half[k];
        return { { { middle[0], middle[1], middle[2] }, { half[0], half[1], half[2] } }, std::sqrt(MulAdd(half[2], half[2], MulAdd(half[0], half[0], half[1] * half[1]))) };
    }

    void MakeWater(ScriptMachine& m, EngineState& state, ScriptObject& c, bool with_waves)
    {
        state.waters.erase(&c);
        for (const char16_t* const name : { u"bShowSimulationNormals", u"bShowSimulationPosition", u"bShowDetailNormals", u"bShowDetailPosition" })
            Field<bool>(m, c, name) = false;
        float &width = Field<float>(m, c, u"FluidWidth"), &height = Field<float>(m, c, u"FluidHeight"), &coarse = Field<float>(m, c, u"GridSpacingLowRes"), &fine = Field<float>(m, c, u"GridSpacing"), &rate = Field<float>(m, c, u"FluidUpdateRate");
        // How long its sides are in the world
        const Matrix& at = Field<Matrix>(m, c, u"LocalToWorld");
        const auto corner = [&](float x, float y) {
            const auto along = [&](size_t k) { return MulAdd(at.m[0][k], x, at.m[1][k] * y) + MulAdd(at.m[2][k], 0.0f, at.m[3][k]); };
            return Vector{ along(0), along(1), along(2) };
        };
        const Vector a = corner(width * -0.5f, height * -0.5f), b = corner(width * 0.5f, height * -0.5f), d = corner(width * -0.5f, height * 0.5f);
        const auto between = [&](const Vector& p) {
            const float x = a.x - p.x, y = a.y - p.y, z = a.z - p.z;
            return std::sqrt(MulAdd(y, y, MulAdd(x, x, z * z)));
        };
        float wide = between(b), high = between(d);
        constexpr float kLeast = 0x1.5798eep-27f; // 1e-8
        if (std::fabs(wide) < kLeast || std::fabs(high) < kLeast)
            wide = width, high = height;

        const auto at_least_one = [](float v) { return v - 1.0f >= 0.0f ? v : 1.0f; };
        coarse = at_least_one(coarse);
        const float each = 1.0f / coarse;
        const int32_t across = std::max(WholeNumber(each * wide), 1), along = std::max(WholeNumber(each * high), 1);
        if (int32_t(uint32_t(along + 1) * uint32_t(across + 1)) > 65000) // as many corners as triangles can name
        {
            const float x = float(across), y = float(along), product = x * y, sum = x + y;
            const float by = (std::sqrt(MulSub(sum, sum, product * -259996.0f)) - sum) / (product * 2.0f);
            const float one = wide / float(WholeNumber(x * by)), two = high / float(WholeNumber(y * by));
            coarse = one - two >= 0.0f ? one : two;
        }
        fine = at_least_one(fine), rate = at_least_one(rate);

        auto water = std::make_shared<Water>();
        Water& w = *water;
        w.rate = rate, w.step = { fine, fine };
        Water::Place all{ std::max(WholeNumber(wide / fine), 1), std::max(WholeNumber(high / fine), 1) };
        if (!Field<bool>(m, c, u"EnableSimulation") || !with_waves)
            all = { 5, 5 }, w.step = { wide * 0.2f, high * 0.2f };
        Water::Place quads{ Field<int32_t>(m, c, u"SimulationQuadsX"), Field<int32_t>(m, c, u"SimulationQuadsY") };
        const int32_t most = state.engine ? Field<int32_t>(m, *state.engine, u"MaxFluidNumVerts") : 1 << 20;
        if (const int32_t points = int32_t(uint32_t(quads[1] + 1) * uint32_t(quads[0] + 1)); points > most)
        {
            const float by = float(1.0 / std::sqrt(double(float(points) / float(most))));
            quads = { WholeNumber(float(quads[0]) * by), WholeNumber(float(quads[1]) * by) };
        }
        const auto rounded = [](int32_t n) { return ((n + 2) & ~3) + 1; };
        for (size_t i = 0; i < 2; i++)
        {
            w.all_points[i] = rounded(std::max(all[i], 5));
            w.points[i] = std::min(rounded(quads[i]), w.all_points[i]);
            w.size[i] = float(w.all_points[i]) * w.step[i], w.reach[i] = float(w.points[i]) * w.step[i];
            w.wanted[i] = (w.all_points[i] - w.points[i]) / 2;
        }
        width = w.size[0], height = w.size[1];
        // 828EB7A8
        w.begins = { w.wanted, w.wanted };
        w.row = (w.points[0] + 4) & ~3;
        w.waves = with_waves && Field<bool>(m, c, u"EnableSimulation"), w.ripples = with_waves && Field<bool>(m, c, u"EnableDetail");
        w.ripple_points = std::clamp(Field<int32_t>(m, c, u"DetailResolution"), 16, 2048), w.ripples_size = Field<float>(m, c, u"DetailSize");
        for (std::vector<float>& heights : w.heights)
            heights.assign(size_t(w.row) * size_t(w.points[1] + 1), 0.0f);
        ScriptArray& ends = Field<ScriptArray>(m, c, u"ClampMap");
        RemoveFromArray(ElementOf(m, c, u"ClampMap"), ends, 0, ends.count);
        state.waters.emplace(&c, std::move(water));

        Field<float>(m, c, u"TestRippleTime") = Field<float>(m, c, u"TestRippleFrequency");
        Field<float>(m, c, u"TestRippleAngle") = 0.0f;
        Field<float>(m, c, u"DeactivationTimer") = kPatience;
        Field<MeshBounds>(m, c, u"Bounds") = MeasureWater(m, c);
    }

    void PlaceWaves(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& place)
    {
        Field<Vector>(m, c, u"SimulationPosition") = place;
        Water* const w = WaterOf(state, c);
        if (!w)
            return;
        const Vector p = DownFirst(place, IntoWater(m, c));
        const std::array<float, 2> to{ p.x, p.y };
        const float spacing = Field<float>(m, c, u"GridSpacing");
        for (size_t i = 0; i < 2; i++) // 828EF6B8
        {
            const float step = w->waves ? w->step[i] : spacing;
            const int32_t all = w->waves ? w->all_points[i] : WholeNumber(1.0f / spacing * w->size[i]);
            const int32_t points = w->waves ? w->points[i] : std::min(Field<int32_t>(m, c, i ? u"SimulationQuadsY" : +u"SimulationQuadsX"), all);
            w->wanted[i] = std::min(std::max(WholeNumber(MulAdd(w->size[i], 0.5f, to[i]) / step) - points / 2, 0), all - points);
        }
        if (!w->seen)
            w->begins = { w->wanted, w->wanted };
    }

    void PlaceRipples(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& place)
    {
        Field<Vector>(m, c, u"DetailPosition") = place;
        Water* const w = WaterOf(state, c);
        if (!w)
            return;
        const Vector p = DownFirst(place, IntoWater(m, c));
        const std::array<float, 2> to{ p.x, p.y };
        const float own = Field<float>(m, c, u"DetailSize"), step = w->ripples_size / float(w->ripple_points);
        for (size_t i = 0; i < 2; i++) // 828EF5D0, 828F8988
        {
            const float room = w->size[i] - own, low = room * -0.5f, high = room * 0.5f;
            w->ripples_near[i] = to[i] < low ? low : to[i] < high ? to[i] : high;
            if (!w->ripples_begun)
                w->ripples_at[i] = w->ripples_near[i] - float(std::fmod(double(w->ripples_near[i]), double(step)));
        }
    }

    void StrikeWater(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& place, float strength, float radius, bool once)
    {
        Water* w = WaterOf(state, c);
        if (!w)
            return;
        ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, c, u"Owner"));
        if (!owner)
            throw ScriptError("water that belongs to nobody");
        const Vector on = DownFirst(place, IntoWater(m, c)), &each = Field<Vector>(m, *owner, u"DrawScale3D");
        const float r = radius / ((each.z + each.y + each.x) * Field<float>(m, *owner, u"DrawScale") * 0x1.555556p-2f); // a third
        if (!(Field<bool>(m, c, u"EnableSimulation") && WavesOf(m, c, *w).Meets(on, r)) && !(Field<bool>(m, c, u"EnableDetail") && RipplesOf(*w).Meets(on, r)))
            return;
        if (!w->waves && !w->ripples)
        {
            if (!(Field<float>(m, c, u"ViewDistance") < Field<float>(m, c, u"DeactivationDistance")))
                return;
            MakeWater(m, state, c, true);
            PlaceRipples(m, state, c, Vector(Field<Vector>(m, c, u"DetailPosition")));
            PlaceWaves(m, state, c, Vector(Field<Vector>(m, c, u"SimulationPosition")));
            w = WaterOf(state, c);
        }
        if (w->waves || w->ripples) // 828EDBA8
            w->pushes[size_t(1 - w->turn)].push_back({ on, strength * (once ? 40.0f : 0.5f), r, once });
    }

    void TickWater(ScriptMachine& m, EngineState& state, ScriptObject& c, float seconds)
    {
        ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, c, u"Owner"));
        if (!owner)
            throw ScriptError("water that belongs to nobody");
        float& away = Field<float>(m, c, u"ViewDistance");
        away = 0.0f;
        const Vector own = Field<Vector>(m, *owner, u"Location");
        Vector nearest = own;
        Water* w = WaterOf(state, c);
        if (w && state.engine)
        {
            away = 524288.0f;
            const Matrix into = IntoWater(m, c);
            const float width = Field<float>(m, c, u"FluidWidth"), height = Field<float>(m, c, u"FluidHeight");
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            for (int32_t i = 0; i < players.count; i++)
            {
                ScriptObject* const player = m.Use(At(players, i));
                if (!player)
                    continue;
                const Vector& eye = Field<Vector>(m, *player, u"LastViewLocation");
                const Vector p = SideFirst(eye, into);
                float x = LessMul(width, 0.5f, std::fabs(p.x)), y = LessMul(height, 0.5f, std::fabs(p.y));
                x = x >= 0.0f ? x : 0.0f, y = y >= 0.0f ? y : 0.0f;
                if (const float far = std::sqrt(MulAdd(y, y, x * x)); far < away)
                    away = far, nearest = eye;
            }
        }
        const auto wanted = [&](const char16_t* target) {
            ScriptObject* const actor = m.Use(Field<ScriptObject*>(m, c, target));
            return actor ? Vector(Field<Vector>(m, *actor, u"Location")) : nearest;
        };
        Field<Vector>(m, c, u"DetailPosition") = own;
        if (Field<bool>(m, c, u"EnableDetail"))
            PlaceRipples(m, state, c, wanted(u"TargetDetail"));
        if (Field<bool>(m, c, u"EnableSimulation"))
            PlaceWaves(m, state, c, wanted(u"TargetSimulation"));
        if (!w)
            return;
        Rest(m, state, c, seconds);
        w = WaterOf(state, c);
        if (Field<bool>(m, c, u"bTestRipple") && !Field<bool>(m, c, u"bPause"))
        {
            float &left = Field<float>(m, c, u"TestRippleTime"), &angle = Field<float>(m, c, u"TestRippleAngle");
            angle = MulAdd(Field<float>(m, c, u"TestRippleSpeed"), seconds, angle);
            left -= seconds;
            if (left < 0.0f)
            {
                const bool centred = Field<bool>(m, c, u"bTestRippleCenterOnDetail");
                const float room = centred ? Field<float>(m, c, u"DetailSize") : w->reach[0] - w->reach[1] >= 0.0f ? w->reach[1] : w->reach[0], r = room * 0x1.333334p-2f; // 0.3
                Vector on{ float(Sin(angle)) * r, float(Cos(angle)) * r, 0.0f };
                if (centred)
                {
                    const Vector middle = SideFirst(Field<Vector>(m, c, u"DetailPosition"), IntoWater(m, c));
                    on = { middle.x + on.x, middle.y + on.y, middle.z + on.z };
                }
                const float often = Field<float>(m, c, u"TestRippleFrequency");
                const bool once = !(std::fabs(often) < 0.01f);
                StrikeWater(m, state, c, SideFirst(on, Field<Matrix>(m, c, u"LocalToWorld")), Field<float>(m, c, once ? u"ForceImpact" : u"ForceContinuous"), Field<float>(m, c, u"TestRippleRadius"), once);
                left = often;
            }
        }
        MoveOn(m, state, c, *WaterOf(state, c), seconds);
    }

    void RegisterWater(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.FluidSurfaceComponent.ApplyForce", [&state](NativeCall& call) { // 8256C588
            StrikeWater(call.machine, state, *call.self, call.Get<Vector>(0), call.Get<float>(1), call.Get<float>(2), call.Get<bool>(3));
        });
        machine.Register(u"Engine.FluidSurfaceComponent.SetDetailPosition", [&state](NativeCall& call) { PlaceRipples(call.machine, state, *call.self, call.Get<Vector>(0)); });    // 8256C6C8
        machine.Register(u"Engine.FluidSurfaceComponent.SetSimulationPosition", [&state](NativeCall& call) { PlaceWaves(call.machine, state, *call.self, call.Get<Vector>(0)); }); // 8256C750
    }
}
