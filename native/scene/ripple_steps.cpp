#include "ripple_steps.h"

#include "fields.h"
#include "scalar_math.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <utility>

namespace Native::Scene
{
    namespace
    {
        constexpr int32_t kMostSteps = 16; // at once

        // 828F66A8: the oldest picture becomes the next one, where the ripples are wanted now, in whole points
        void Next(RipplesSoFar& so_far, const Water& water)
        {
            so_far.now = (so_far.now + 1) % 3;
            const float step = water.ripples_size / float(water.ripple_points);
            for (size_t i = 0; i < 2; i++)
                so_far.at[size_t(so_far.now)][i] = water.ripples_near[i] - float(std::fmod(double(water.ripples_near[i]), double(step)));
        }
    }

    std::vector<RippleStep> StepRipples(const RippleSettings& settings, Water& water, RipplesSoFar& so_far, float seconds)
    {
        std::vector<RippleStep> steps;
        const float size = water.ripples_size, points = float(water.ripple_points), rate = settings.rate;
        const float each = 1.0f / rate, all = so_far.left_over + seconds;
        int32_t count = WholeNumber(all / each);
        so_far.left_over = LessMul(float(count), each, all);
        count = std::min(count, kMostSteps);
        const float transfer = float(double(settings.transfer * size) / (double(points * rate) * std::numbers::pi));
        if (!water.ripples_begun) // 828F8988, each time that somebody says where they are
        {
            for (int i = 0; i < 3; i++)
                Next(so_far, water);
            water.ripples_at = so_far.at[size_t(so_far.now)];
        }
        const std::vector<Water::Push>& pushes = water.pushes[size_t(water.turn)];
        water.ripples_begun = true;

        const auto push = [&](const Water::Push& one, int32_t into) { // 828F7250
            RippleStep step;
            step.kind = RippleStep::Push, step.points = uint32_t(water.ripple_points), step.into = step.from = into;
            const std::array<float, 2>& at = so_far.at[size_t(into)];
            const float by = 1.0f / size;
            step.place = { ((one.place.x - at[0]) + size * 0.5f) * by, ((one.place.y - at[1]) + size * 0.5f) * by };
            step.radius = one.radius / size, step.strength = one.strength / one.radius * transfer;
            for (size_t i = 0; i < 2; i++)
            {
                const float low = (step.place[i] - step.radius) * points, high = (step.radius + step.place[i]) * points;
                if (low >= points || high <= 0.0f)
                    return;
                const float from = low - 1.0f >= 0.0f ? low : 1.0f, to = high - (points - 1.0f) >= 0.0f ? points - 1.0f : high;
                step.within[i] = from, step.within[i + 2] = to - from;
                if (!(step.within[i + 2] > 0.0f))
                    return;
            }
            steps.push_back(step);
        };
        if (count <= 0) // no time for them to spread
        {
            for (const Water::Push& one : pushes)
            {
                if (count == 0 && one.once)
                    push(one, so_far.now);
            }
            return steps;
        }
        Next(so_far, water);
        for (const Water::Push& one : pushes)
        {
            if (one.once)
                push(one, (so_far.now + 2) % 3);
        }
        const float keeps = LessMul(settings.damping, 0x1.111112p-5f, 1.0f); // a thirtieth
        for (int32_t i = 0; i < count; i++)
        {
            if (i > 0)
                Next(so_far, water);
            for (const Water::Push& one : pushes)
            {
                if (!one.once)
                    push(one, (so_far.now + 2) % 3);
            }
            RippleStep& step = steps.emplace_back(); // 828F7EA0, 828F7A18
            step.kind = RippleStep::Spread, step.points = uint32_t(water.ripple_points);
            step.into = so_far.now, step.from = (so_far.now + 2) % 3, step.older = (so_far.now + 1) % 3;
            step.keeps = std::clamp(keeps, 0.0f, 1.0f), step.speed = settings.speed;
            for (size_t k = 0; k < 2; k++)
            {
                const auto moved = [&](int32_t picture) { return (so_far.at[size_t(picture)][k] - so_far.at[size_t(step.into)][k]) * (1.0f / size); };
                step.moved[k] = moved(step.from), step.moved_older[k] = moved(step.older);
            }
            step.within = { 1, 1, points - 2.0f, points - 2.0f };
        }
        RippleStep& last = steps.emplace_back(); // 828F8560, 828F8340
        last.kind = RippleStep::Steepness, last.points = uint32_t(water.ripple_points), last.from = so_far.now;
        water.ripples_at = so_far.at[size_t(so_far.now)];
        last.scale = settings.scale, last.within = { 1, 1, points - 2.0f, points - 2.0f };
        return steps;
    }

    void WaitingRipples::Move(ScriptMachine& m, ScriptObject& component, Water& water)
    {
        const auto number = [&](const char16_t* name) { return Field<float>(m, component, name); };
        const RippleSettings settings{ number(u"DetailUpdateRate"), number(u"DetailDamping"), number(u"DetailTravelSpeed"), number(u"DetailTransfer"), number(u"DetailHeightScale") };
        Surface& surface = m_surfaces[&component];
        std::ranges::copy(StepRipples(settings, water, surface.so_far, water.seconds), std::back_inserter(surface.steps));
    }

    std::vector<RippleStep> WaitingRipples::Take(const ScriptObject& component)
    {
        const auto it = m_surfaces.find(&component);
        return it == m_surfaces.end() ? std::vector<RippleStep>() : std::exchange(it->second.steps, {});
    }
}
