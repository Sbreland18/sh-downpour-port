#include "walls.h"

#include "scalar_math.h"
#include "components.h"
#include "volumes.h"
#include "sequences.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>

namespace Native
{
    namespace
    {
        constexpr uint32_t kShots = 0x1000; // what a shot goes through does not count
        constexpr float kWider = 1.1f, kEdge = 0.001f;
        constexpr double kSkin = 0.1;

        const BrushTree::Node& NodeAt(const BrushTree& walls, int32_t at)
        {
            if (at < 0 || size_t(at) >= walls.nodes.size())
                throw ScriptError("walls whose planes do not belong together");
            return walls.nodes[size_t(at)];
        }
        bool Parts(const BrushTree::Node& node, bool shot) { return node.is_wall && !(shot && node.lets_shots_through); }
        bool After(const BrushTree::Node& node, bool front, bool outside, bool shot) { return front ? outside || Parts(node, shot) : outside && !Parts(node, shot); }

        // 8261A130
        struct ThinLine
        {
            const BrushTree& walls;
            bool shot = false;
            Vector place;
            int32_t node = 0;

            bool Goes(int32_t from, int32_t at, const Vector& end, Vector start, bool outside) // whether nothing is in its way
            {
                while (at != -1)
                {
                    const BrushTree::Node& n = NodeAt(walls, at);
                    const Vector& to = n.normal;
                    const float here = MulAdd(to.x, start.x, MulAdd(to.z, start.z, to.y * start.y)) - n.distance;
                    const float there = MulAdd(to.z, end.z, MulAdd(to.y, end.y, to.x * end.x)) - n.distance;
                    if (here > -kEdge && there > -kEdge)
                    {
                        outside = After(n, true, outside, shot), at = n.front;
                        continue;
                    }
                    if (here < kEdge && there < kEdge)
                    {
                        outside = After(n, false, outside, shot), at = n.back;
                        continue;
                    }
                    const float share = here / (there - here);
                    const Vector middle{ (start.x - end.x) * share + start.x, (start.y - end.y) * share + start.y, (start.z - end.z) * share + start.z };
                    const bool front = here > 0.0f;
                    if (!Goes(from, front ? n.front : n.back, middle, start, After(n, front, outside, shot)))
                        return false;
                    outside = After(n, !front, outside, shot);
                    start = middle, from = at, at = front ? n.back : n.front;
                }
                if (!outside)
                    place = start, node = from;
                return outside;
            }
        };

        // 82618FF0 and 826190F8: a box, and the planes of a convex part that it may be in
        struct PartBox
        {
            const BrushTree& walls;
            Vector extent;
            struct Side
            {
                Plane plane;
                uint32_t ways = 0; // by the signs of its normal: 1 and 2 along x, 4 and 8 along y, 16 and 32 along z
                int32_t node = -1;
            };
            std::vector<Side> sides{};
            Vector low{}, high{};

            void Find(const BrushTree::Node& node)
            {
                constexpr uint32_t kOther = 0x40000000;
                constexpr size_t kMost = 64;
                sides.clear();
                size_t at = size_t(node.hull);
                const auto next = [&] { return at < walls.hulls.size() ? walls.hulls[at] : throw ScriptError("a part of the walls without an end"); };
                for (; next() != 0xFFFFFFFF && sides.size() < kMost; at++)
                {
                    const int32_t which = int32_t(next() & ~kOther);
                    const BrushTree::Node& of = NodeAt(walls, which);
                    Side& side = sides.emplace_back(Side{ { of.normal, of.distance }, 0, which });
                    if (next() & kOther)
                        side.plane = { { -of.normal.x, -of.normal.y, -of.normal.z }, -of.distance };
                    const auto way = [](float x) { return x < 0.0f ? 1u : x > 0.0f ? 2u : 0u; };
                    side.ways = way(side.plane.normal.x) | way(side.plane.normal.y) << 2 | way(side.plane.normal.z) << 4;
                }
                for (float* const x : { &low.x, &low.y, &low.z, &high.x, &high.y, &high.z })
                    at++, *x = std::bit_cast<float>(next());
            }

            // 8262A258: a place where two planes meet, and the way along their edge
            static void Meet(const Plane& a, const Plane& b, Vector& place, Vector& along)
            {
                const Vector &n = a.normal, &o = b.normal;
                along = { MulSub(o.z, n.y, o.y * n.z), MulSub(o.x, n.z, n.x * o.z), MulSub(n.x, o.y, o.x * n.y) };
                const float squared = MulAdd(along.z, along.z, MulAdd(along.x, along.x, along.y * along.y));
                if (squared < kEdge * kEdge)
                {
                    place = along = {};
                    return;
                }
                const float per = 1.0f / squared;
                const Vector& d = along;
                place.x = (MulSub(d.z, o.y, o.z * d.y) * a.distance + MulSub(n.z, d.y, n.y * d.z) * b.distance) * per;
                place.y = (MulSub(o.z, d.x, d.z * o.x) * a.distance + MulSub(d.z, n.x, n.z * d.x) * b.distance) * per;
                place.z = (MulSub(o.x, d.y, d.x * o.y) * a.distance + MulSub(n.y, d.x, d.y * n.x) * b.distance) * per;
                along.Normalize();
            }

            // All planes that bound where the middle of the box may be: the part's own, those of the box around it, and for each of its edges one
            // along an axis. `clip` says whether to go on.
            bool EachPlane(bool line, const std::function<bool(const Plane&, int32_t)>& clip) const
            {
                for (const Side& side : sides)
                    if (!clip(side.plane, side.node))
                        return false;
                const auto further = [](float x) { return float(double(x) + kSkin); };
                const auto less = [](float x) { return float(kSkin - double(x)); };
                const auto nearer = [](float x) { return float(double(x) - kSkin); }; // so it is in the original
                for (const Plane& p : { Plane{ { 0, 0, -1 }, less(low.z) }, Plane{ { 0, 0, 1 }, further(high.z) }, Plane{ { -1, 0, 0 }, less(low.x) }, Plane{ { 1, 0, 0 }, nearer(high.x) },
                                        Plane{ { 0, -1, 0 }, less(low.y) }, Plane{ { 0, 1, 0 }, nearer(high.y) } })
                    if (!clip(p, -1))
                        return false;
                for (size_t i = 0; i < sides.size(); i++)
                    for (size_t j = 0; j < i; j++)
                    {
                        const Vector &a = sides[i].plane.normal, &b = sides[j].plane.normal;
                        const uint32_t ways = sides[i].ways | sides[j].ways;
                        for (int axis = 0; axis < 3; axis++)
                        {
                            if ((ways >> axis * 2 & 3) != 3)
                                continue;
                            const float alike = axis == 0 ? MulAdd(b.z, a.z, b.y * a.y) : axis == 1 ? MulAdd(b.z, a.z, b.x * a.x) : line ? MulAdd(b.y, a.y, b.x * a.x) : MulAdd(b.x, a.x, b.y * a.y);
                            if (!(alike > kEdge))
                                continue;
                            Vector p, d;
                            Meet(sides[i].plane, sides[j].plane, p, d);
                            const float squared = axis == 0 ? MulAdd(d.z, d.z, d.y * d.y) : axis == 1 ? MulAdd(d.z, d.z, d.x * d.x) : line ? MulAdd(d.y, d.y, d.x * d.x) : MulAdd(d.x, d.x, d.y * d.y);
                            const float per = float(1.0 / std::sqrt(double(squared)));
                            const float x = d.x * 0.0f, y = d.y * 0.0f, z = d.z * 0.0f; // the sign of a 0 is as the original's cross product has it
                            Vector n = axis == 0 ? Vector{ MulSub(d.z, 0.0f, y), x - d.z, d.y - x } : axis == 1 ? Vector{ d.z - y, MulSub(d.x, 0.0f, z), y - d.x } : Vector{ z - d.y, d.x - z, MulSub(d.y, 0.0f, x) };
                            n = { n.x * per, n.y * per, n.z * per };
                            const float out = axis == 0 ? MulAdd(a.y, n.y, MulAdd(n.x, a.x, a.z * n.z)) : axis == 1 ? MulAdd(n.x, a.x, a.z * n.z) : MulAdd(n.x, a.x, a.y * n.y);
                            if (out < 0.0f)
                                n = { -n.x, -n.y, -n.z };
                            const float away = axis == 0 ? line ? MulAdd(p.z, n.z, p.y * n.y) : MulAdd(p.y, n.y, p.z * n.z) : axis == 1 ? MulAdd(p.x, n.x, p.z * n.z)
                                               : line ? MulAdd(n.x, p.x, n.y * p.y) : MulAdd(n.x, p.x, p.y * n.y);
                            if (!clip({ n, away }, -1))
                                return false;
                        }
                    }
                return true;
            }

            float Around(const Vector& n, float wider) const { return std::fabs(n.y * (extent.y * wider)) + std::fabs(extent.x * wider * n.x) + std::fabs(extent.z * wider * n.z); }
        };

        // 8261A7D0 and 8261A698
        struct WideLine
        {
            PartBox box;
            Vector start, end;
            std::optional<LineHit> found{};
            float best = 2.0f; // the time of the nearest yet

            void Meets(const BrushTree::Node& part)
            {
                box.Find(part);
                float enters = -1.0f, leaves = best;
                Vector normal;
                const bool all = box.EachPlane(true, [&](const Plane& p, int32_t) {
                    const Vector& n = p.normal;
                    const float around = std::fabs(box.extent.y * n.y) + std::fabs(n.x * box.extent.x) + std::fabs(box.extent.z * n.z);
                    const float here = MulAdd(n.x, start.x, MulAdd(start.y, n.y, start.z * n.z)) - p.distance, there = MulAdd(n.x, end.x, MulAdd(end.y, n.y, end.z * n.z)) - p.distance;
                    float left = here - around;
                    if (here > there && !(left < -around) && left < 0.0f)
                        left = 0.0f;
                    const float way = here - there, time = left / way;
                    constexpr float kAlong = 0x1.4f8b58p-17f; // 0.00001
                    if (way < -kAlong)
                    {
                        if (time < leaves)
                            leaves = time;
                    }
                    else if (way > kAlong)
                    {
                        if (time > enters)
                            enters = time, normal = n;
                    }
                    else if (here > around && there > around)
                        return false;
                    return enters < leaves;
                });
                if (!all || !(enters > -1.0f) || !(enters < leaves) || !(leaves > 0.0f))
                    return;
                found.emplace();
                found->time = best = enters, found->normal = normal;
            }

            void Goes(int32_t from, int32_t at, bool outside)
            {
                while (at != -1)
                {
                    const BrushTree::Node& n = NodeAt(box.walls, at);
                    const Vector& to = n.normal;
                    const float around = box.Around(to, kWider);
                    const float here = MulAdd(to.z, start.z, MulAdd(to.x, start.x, to.y * start.y)) - n.distance, there = MulAdd(end.x, to.x, MulAdd(to.y, end.y, to.z * end.z)) - n.distance;
                    const bool to_front = !(here < -around) || !(there < -around), to_back = !(here > around) || !(there > around);
                    const bool front = !(here < there); // where it comes from first
                    if (front ? to_front : to_back)
                        Goes(at, front ? n.front : n.back, After(n, front, outside, false));
                    if (!(front ? to_back : to_front))
                        return;
                    from = at, outside = After(n, !front, outside, false), at = front ? n.back : n.front;
                }
                if (const BrushTree::Node& part = NodeAt(box.walls, from); !outside && part.hull != -1)
                    Meets(part);
            }
        };

        // 82619480 and 82619340
        struct Overlap
        {
            PartBox box;
            Vector centre;
            LineHit hit{};
            float best = 100000.0f;

            bool Meets(const BrushTree::Node& part)
            {
                box.Find(part);
                return box.EachPlane(false, [&](const Plane& p, int32_t node) {
                    const Vector& n = p.normal;
                    const float around = std::fabs(box.extent.y * n.y) + std::fabs(box.extent.z * n.z) + std::fabs(n.x * box.extent.x);
                    const float away = MulAdd(centre.z, n.z, MulAdd(centre.y, n.y, n.x * centre.x)) - p.distance;
                    if (away > 0.0f && away < best)
                    {
                        if (!(away < around))
                            return false;
                        constexpr float kOut = 1.02f;
                        best = away;
                        const float by = around - away;
                        hit.location = { n.x * kOut * by + centre.x, centre.y + n.y * kOut * by, centre.z + n.z * kOut * by };
                        hit.normal = n, hit.item = node, hit.time = 0.0f;
                    }
                    return away < around;
                });
            }

            bool In(int32_t from, int32_t at, bool outside)
            {
                bool in = false;
                while (at != -1)
                {
                    const BrushTree::Node& n = NodeAt(box.walls, at);
                    const Vector& to = n.normal;
                    const float around = box.Around(to, kWider), away = MulAdd(centre.x, to.x, MulAdd(to.y, centre.y, to.z * centre.z)) - n.distance;
                    if (away > -around)
                        in = In(at, n.front, After(n, true, outside, false)) || in;
                    if (away > around)
                        return in;
                    from = at, outside = After(n, false, outside, false), at = n.back;
                }
                const BrushTree::Node& part = NodeAt(box.walls, from);
                return (!outside && part.hull != -1 && Meets(part)) || in;
            }
        };

        // 8261B320: the piece of the surface around a place, among all in one plane with a node
        int32_t PieceAt(const BrushTree& walls, int32_t at, const Vector& place)
        {
            for (; at != -1; at = walls.nodes[size_t(at)].next)
            {
                const BrushTree::Node& node = NodeAt(walls, at);
                if (node.count == 0)
                    continue;
                const auto corner = [&](uint32_t i) -> const Vector& { return walls.corners.at(size_t(node.first) + i); };
                const Vector& n = walls.surfaces.at(size_t(node.surface)).normal;
                const Vector* last = &corner(node.count - 1);
                float side = 0.0f;
                bool inside = true;
                for (uint32_t i = 0; i < node.count && inside; i++)
                {
                    const Vector& c = corner(i);
                    const Vector by{ c.x - last->x, c.y - last->y, c.z - last->z };
                    const Vector out{ MulSub(n.y, by.z, n.z * by.y), MulSub(n.z, by.x, by.z * n.x), MulSub(by.y, n.x, n.y * by.x) };
                    // ... the plane through this edge, upright on the surface
                    const float now = MulAdd(place.x, out.x, MulAdd(place.y, out.y, place.z * out.z)) - MulAdd(c.x, out.x, MulAdd(c.z, out.z, c.y * out.y));
                    if ((now < 0.0f && side > 0.0f) || (now > 0.0f && side < 0.0f))
                        inside = false;
                    else
                        side = now, last = &c;
                }
                if (inside)
                    return at;
            }
            return -1;
        }

        template <typename F> void EachWalls(const EngineState& state, const F& use)
        {
            for (size_t i = 0; i < state.levels.size(); i++)
                if (const Level& level = state.levels[i]; level.has_walls)
                {
                    const auto walls = state.walls.find(level.model);
                    if (walls == state.walls.end())
                        throw NotWritten("walls whose file was not read");
                    if (!use(walls->second, int32_t(i)))
                        return;
                }
        }
    }

    std::optional<LineHit> LineThroughWalls(const BrushTree& walls, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags)
    {
        if (walls.nodes.empty())
            return walls.outside_is_free ? std::nullopt : std::optional(LineHit{}); // lwz r3,988(r30)
        const float x = end.x - start.x, y = end.y - start.y, z = end.z - start.z;
        const auto within = [](float t) { return t < 0.0f ? 0.0f : t < 1.0f ? t : 1.0f; };
        if (!(extent.x == 0.0f && extent.y == 0.0f && extent.z == 0.0f))
        {
            WideLine line{ { walls, extent }, start, end };
            line.Goes(0, 0, walls.outside_is_free);
            if (!line.found)
                return {};
            LineHit hit = *line.found;
            if ((flags & kTraceExactTime) == 0)
            {
                const float far = float(std::sqrt(MulAdd(z, z, MulAdd(x, x, y * y)))), per = 1.0f / far;
                hit.time -= per * 0.1f > 0.1f ? per * 0.1f : per > 0.1f ? 0.1f : per;
            }
            hit.time = within(hit.time);
            hit.location = { x * hit.time + start.x, y * hit.time + start.y, z * hit.time + start.z };
            return hit.time == 1.0f ? std::nullopt : std::optional(hit);
        }
        ThinLine line{ walls, (flags & kShots) != 0, {}, 0 };
        if (line.Goes(0, 0, end, start, walls.outside_is_free))
            return {};
        LineHit hit;
        const Vector& at = line.place;
        const float squared = MulAdd(x, x, MulAdd(z, z, y * y));
        const float time = MulAdd(at.x - start.x, x, MulAdd(at.z - start.z, z, (at.y - start.y) * y)) / squared;
        hit.time = within(time - 0.5f / float(std::sqrt(squared)));
        hit.location = { hit.time * x + start.x, hit.time * y + start.y, hit.time * z + start.z };
        hit.item = line.node, hit.normal = NodeAt(walls, line.node).normal;
        if ((flags & kTraceMaterial) != 0)
        {
            hit.item = PieceAt(walls, hit.item, hit.location);
            hit.material = hit.item == -1 ? nullptr : walls.surfaces.at(size_t(walls.nodes[size_t(hit.item)].surface)).material;
        }
        if (MulAdd(-x, hit.normal.x, MulAdd(-y, hit.normal.y, -z * hit.normal.z)) < 0.0f)
            hit.normal = { -hit.normal.x, -hit.normal.y, -hit.normal.z };
        return hit;
    }

    std::optional<LineHit> BoxInWalls(const BrushTree& walls, const Vector& centre, const Vector& extent)
    {
        if (walls.nodes.empty())
            return walls.outside_is_free ? std::nullopt : std::optional(LineHit{});
        if (!(extent.x == 0.0f && extent.y == 0.0f && extent.z == 0.0f))
        {
            Overlap overlap{ { walls, extent }, centre };
            overlap.hit.location = centre, overlap.hit.time = 0.0f;
            return overlap.In(0, 0, walls.outside_is_free) ? std::optional(overlap.hit) : std::nullopt;
        }
        int32_t last = -1;
        if (!IsInBrush(walls, Matrix::FromRotationAndOrigin({}, {}), centre, &last))
            return {};
        LineHit hit;
        hit.location = centre, hit.time = 0.0f, hit.item = last;
        return hit;
    }

    std::optional<LineHit> LineThroughLevels(ScriptMachine&, const EngineState& state, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags)
    {
        std::optional<LineHit> first;
        EachWalls(state, [&](const BrushTree& walls, int32_t level) {
            if (auto hit = LineThroughWalls(walls, start, end, extent, flags); hit && hit->time < (first ? first->time : 1.0f))
                first = hit, first->level = level, first->actor = Steps::WorldInfo(state);
            return true;
        });
        return first;
    }

    std::optional<LineHit> BoxInLevels(ScriptMachine&, const EngineState& state, const Vector& centre, const Vector& extent)
    {
        std::optional<LineHit> found;
        EachWalls(state, [&](const BrushTree& walls, int32_t level) {
            if (found = BoxInWalls(walls, centre, extent); found)
                found->level = level, found->actor = Steps::WorldInfo(state);
            return !found;
        });
        return found;
    }

    std::vector<uint32_t> WallTriangles(const BrushTree& walls, std::vector<Vector>& points)
    {
        points = walls.corners;
        std::vector<uint32_t> r;
        const auto add = [&](const auto& again, int32_t at) -> void {
            while (at != -1)
            {
                const BrushTree::Node& node = NodeAt(walls, at);
                for (int32_t k = at; k != -1; k = walls.nodes[size_t(k)].next)
                    if (const BrushTree::Node& one = NodeAt(walls, k); one.count != 0 && !walls.surfaces.at(size_t(one.surface)).not_solid)
                        for (uint32_t i = 2; i < one.count; i++)
                            r.insert(r.end(), { one.first, one.first + i - 1, one.first + i });
                again(again, node.back);
                at = node.front;
            }
        };
        if (!walls.nodes.empty())
            add(add, 0);
        return r;
    }
}
