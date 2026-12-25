// The collision tree against a plain look at every box.
#include "collision_tree.h"
#include "objects.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <random>
#include <set>

using Native::Box, Native::CollisionTree, Native::ScriptObject, Native::Vector;

namespace
{
    int g_failures = 0;

    void Expect(bool good, const char* what)
    {
        if (!good && ++g_failures <= 20)
            std::printf("FAIL: %s\n", what);
    }

    // When a line comes to a box, in double precision; none if it passes.
    std::optional<double> Meets(const Box& box, const Vector& start, const Vector& end, double wider)
    {
        double in = 0.0, out = 1.0;
        const double from[] = { start.x, start.y, start.z }, to[] = { end.x, end.y, end.z }, centre[] = { box.centre.x, box.centre.y, box.centre.z }, half[] = { box.extent.x, box.extent.y, box.extent.z };
        for (int a = 0; a < 3; a++)
        {
            const double way = to[a] - from[a], low = centre[a] - half[a] - wider, high = centre[a] + half[a] + wider;
            if (way == 0.0)
            {
                if (from[a] < low || from[a] > high)
                    return {};
                continue;
            }
            const double first = (low - from[a]) / way, last = (high - from[a]) / way;
            in = std::max(in, std::min(first, last));
            out = std::min(out, std::max(first, last));
        }
        return in <= out ? std::optional(in) : std::nullopt;
    }
}

int main()
{
    std::mt19937 random(7);
    const auto number = [&](float most) { return std::uniform_real_distribution<float>(-most, most)(random); };
    const auto place = [&](float most) { return Vector{ number(most), number(most), number(most) }; };

    CollisionTree tree;
    std::vector<ScriptObject> objects(3000);
    std::vector<Box> boxes(objects.size());
    const auto put = [&](size_t i) {
        const float size = i % 50 == 0 ? 30000.0f : i % 5 == 0 ? 800.0f : 60.0f;
        boxes[i] = { place(i % 7 == 0 ? 200000.0f : 6000.0f), { std::fabs(number(size)), std::fabs(number(size)), std::fabs(number(size)) } };
        Expect(tree.Add(objects[i], boxes[i], i % 3 == 0), "a box in the world");
    };
    for (size_t i = 0; i < objects.size(); i++)
        put(i);
    ScriptObject outside;
    Expect(!tree.Add(outside, { { 400000.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f } }, false) && !tree.Has(outside), "a box outside of the world");
    // Some leave, some move.
    std::set<const ScriptObject*> gone;
    for (size_t i = 0; i < objects.size(); i += 4)
        if (i % 8 == 0)
            tree.Remove(objects[i]), gone.insert(&objects[i]);
        else
            put(i);
    Expect(tree.Size() == objects.size() - gone.size(), "how many there are");

    const auto index = [&](const ScriptObject& o) { return size_t(&o - objects.data()); };
    size_t met = 0;
    for (int round = 0; round < 4000; round++)
    {
        const float reach = round % 2 ? 6000.0f : 100000.0f;
        const Vector start = place(reach);
        Vector end = place(reach);
        if (round % 5 == 0)
            end.x = start.x;
        if (round % 10 == 0)
            end.y = start.y;

        // All that a line passes. Ones that it only just touches may go either way.
        std::set<size_t> found;
        tree.AlongLine(start, end, [&](ScriptObject& o) -> CollisionTree::Answer {
            Expect(found.insert(index(o)).second, "a line asks once");
            return {};
        });
        const float thick = 40.0f;
        std::set<size_t> wide;
        tree.AlongLine(start, end, { thick, thick, thick }, [&](ScriptObject& o) {
            Expect(wide.insert(index(o)).second, "a thick line asks once");
            return false;
        });
        const Vector high{ start.x + 900.0f, start.y + 500.0f, start.z + 700.0f };
        std::set<size_t> near_place;
        tree.Within(start, high, [&](ScriptObject& o) {
            Expect(near_place.insert(index(o)).second, "a place asks once");
            return false;
        });
        std::optional<double> nearest;
        for (size_t i = 0; i < objects.size(); i++)
        {
            const bool there = !gone.contains(&objects[i]);
            const auto sure = Meets(boxes[i], start, end, -0.5), maybe = Meets(boxes[i], start, end, 0.5);
            Expect(!there || !sure || found.contains(i), "a line finds what is in its way");
            Expect((there && maybe) || !found.contains(i), "a line finds nothing else");
            Expect(!there || !Meets(boxes[i], start, end, thick - 0.5) || wide.contains(i), "a thick line finds what is in its way");
            Expect((there && Meets(boxes[i], start, end, thick + 0.5)) || !wide.contains(i), "a thick line finds nothing else");
            const Vector l = boxes[i].Low(), h = boxes[i].High();
            const bool shares = l.x <= high.x && h.x >= start.x && l.y <= high.y && h.y >= start.y && l.z <= high.z && h.z >= start.z;
            Expect((there && shares) == near_place.contains(i), "a place finds what is there");
            if (there && maybe)
                nearest = std::min(nearest.value_or(2.0), *maybe);
            met += found.contains(i);
        }

        // The nearest one, though what lies behind it is left out.
        std::optional<float> first;
        tree.AlongLine(start, end, [&](ScriptObject& o) -> CollisionTree::Answer {
            const auto at = Meets(boxes[index(o)], start, end, 0.5);
            if (!at)
                return {};
            first = std::min(first.value_or(2.0f), float(*at));
            return { float(*at) };
        });
        Expect(first.has_value() == nearest.has_value() || (nearest && !first && !found.size()), "a line that meets something");
        if (first && nearest)
            Expect(std::fabs(*first - *nearest) < 1e-4, "the nearest thing");
    }
    Expect(met > 1000, "enough to find");
    std::printf("%zu met, %d failure(s)\n", met, g_failures);
    return g_failures ? 1 : 0;
}
