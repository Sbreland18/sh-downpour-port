#include "triangles.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace Native::Flash
{
    namespace
    {
        // A straight line of an outline, from its upper end to its lower one
        struct Side
        {
            double x0, y0, x1, y1;
            int32_t way; // 1 if the outline goes down here, -1 if it goes up
            double At(double y) const { return y <= y0 ? x0 : y >= y1 ? x1 : x0 + (x1 - x0) * (y - y0) / (y1 - y0); }
        };

        void AddSide(std::vector<Side>& sides, Point a, Point b)
        {
            if (a.y < b.y)
                sides.push_back({ a.x, a.y, b.x, b.y, 1 });
            else if (a.y > b.y)
                sides.push_back({ b.x, b.y, a.x, a.y, -1 });
        }

        // The straight lines that stand for an edge
        template <typename Take>
        void Straighten(const Edge& edge, float fine, const Take& take)
        {
            if (!edge.curved)
                return take(edge.from, edge.to);
            const float away = std::hypot(edge.from.x - 2 * edge.by.x + edge.to.x, edge.from.y - 2 * edge.by.y + edge.to.y) / 4;
            const int32_t parts = std::clamp(int32_t(std::ceil(std::sqrt(away / std::max(fine, 1e-6f)))), 1, 64);
            Point last = edge.from;
            for (int32_t i = 1; i <= parts; i++)
            {
                const float t = float(i) / float(parts), u = 1 - t;
                const Point next = i == parts ? edge.to : Point{ u * u * edge.from.x + 2 * u * t * edge.by.x + t * t * edge.to.x, u * u * edge.from.y + 2 * u * t * edge.by.y + t * t * edge.to.y };
                take(last, next), last = next;
            }
        }

        // Goes down from corner to corner. Between two of them the sides lie beside each other, and every part that is inside is a piece with a level top and
        // bottom; pieces between the same two sides are joined. `every_second`: inside is where a line from far away has crossed an odd number of sides,
        // otherwise where they don't cancel each other
        Mesh Sweep(std::vector<Side>& sides, bool every_second)
        {
            Mesh mesh;
            std::sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) { return a.y0 < b.y0; });
            std::vector<double> levels;
            for (const Side& one : sides)
                levels.push_back(one.y0), levels.push_back(one.y1);
            std::sort(levels.begin(), levels.end()), levels.erase(std::unique(levels.begin(), levels.end()), levels.end());

            std::map<std::pair<uint32_t, uint32_t>, std::pair<double, double>> open; // by the two sides: from where to where
            const auto finish = [&](const std::pair<uint32_t, uint32_t>& between, double top, double bottom) {
                const Side &l = sides[between.first], &r = sides[between.second];
                const Point corners[] = { { float(l.At(top)), float(top) }, { float(r.At(top)), float(top) }, { float(r.At(bottom)), float(bottom) }, { float(l.At(bottom)), float(bottom) } };
                const uint32_t from = uint32_t(mesh.points.size());
                const bool flat_top = corners[0] == corners[1], flat_bottom = corners[2] == corners[3];
                if (flat_top && flat_bottom)
                    return;
                mesh.points.insert(mesh.points.end(), std::begin(corners), std::end(corners));
                if (!flat_top)
                    mesh.triangles.insert(mesh.triangles.end(), { from, from + 1, from + 2 });
                if (!flat_bottom)
                    mesh.triangles.insert(mesh.triangles.end(), { from, from + 2, from + 3 });
            };

            std::vector<uint32_t> here;
            size_t next = 0;
            std::vector<std::pair<double, double>> bands;
            for (size_t i = 0; i + 1 < levels.size(); i++)
            {
                std::erase_if(here, [&](uint32_t one) { return sides[one].y1 <= levels[i]; });
                while (next < sides.size() && sides[next].y0 <= levels[i])
                    here.push_back(uint32_t(next++));
                bands.assign(1, { levels[i], levels[i + 1] });
                for (int32_t turns = 0; !bands.empty(); turns++)
                {
                    const auto [top, bottom] = bands.back();
                    bands.pop_back();
                    const double middle = (top + bottom) / 2;
                    std::sort(here.begin(), here.end(), [&](uint32_t a, uint32_t b) {
                        const double x = sides[a].At(middle), y = sides[b].At(middle);
                        return x != y ? x < y : a < b;
                    });
                    // Two that cross in between: first what is above that place, then what is below it
                    bool crossed = false;
                    for (size_t k = 0; k + 1 < here.size() && !crossed && turns < 4096; k++)
                    {
                        const Side &a = sides[here[k]], &b = sides[here[k + 1]];
                        const double above = b.At(top) - a.At(top), below = b.At(bottom) - a.At(bottom);
                        if (std::min(above, below) >= -1e-3 || std::max(above, below) <= 0)
                            continue;
                        const double at = top + (bottom - top) * above / (above - below);
                        if (at > top + 1e-6 * (std::fabs(top) + 1) && at < bottom - 1e-6 * (std::fabs(bottom) + 1))
                            crossed = true, bands.push_back({ at, bottom }), bands.push_back({ top, at });
                    }
                    if (crossed)
                        continue;
                    std::map<std::pair<uint32_t, uint32_t>, std::pair<double, double>> now;
                    int32_t inside = 0;
                    uint32_t left = 0;
                    for (const uint32_t one : here)
                    {
                        const int32_t before = inside;
                        inside = every_second ? inside ^ 1 : inside + sides[one].way;
                        if (!before)
                            left = one;
                        else if (!inside)
                        {
                            const auto was = open.find({ left, one });
                            now[{ left, one }] = { was != open.end() ? was->second.first : top, bottom };
                            if (was != open.end())
                                open.erase(was);
                        }
                    }
                    for (const auto& [between, reach] : open)
                        finish(between, reach.first, reach.second);
                    open = std::move(now);
                }
            }
            for (const auto& [between, reach] : open)
                finish(between, reach.first, reach.second);
            return mesh;
        }

        // One piece of a line: always the same way around, so that pieces over each other never cancel
        void AddPiece(std::vector<Side>& sides, std::vector<Point> corners)
        {
            double area = 0;
            for (size_t i = 0; i < corners.size(); i++)
            {
                const Point &a = corners[i], &b = corners[(i + 1) % corners.size()];
                area += double(a.x) * b.y - double(b.x) * a.y;
            }
            if (area < 0)
                std::reverse(corners.begin(), corners.end());
            for (size_t i = 0; i < corners.size(); i++)
                AddSide(sides, corners[i], corners[(i + 1) % corners.size()]);
        }
        void AddRound(std::vector<Side>& sides, Point middle, float wide, float fine)
        {
            const int32_t parts = std::clamp(int32_t(std::ceil(std::numbers::pi / std::acos(std::max(1.0 - double(fine) / wide, 0.5)))), 6, 48);
            std::vector<Point> corners;
            for (int32_t i = 0; i < parts; i++)
                corners.push_back({ middle.x + wide * float(std::cos(2 * std::numbers::pi * i / parts)), middle.y + wide * float(std::sin(2 * std::numbers::pi * i / parts)) });
            AddPiece(sides, std::move(corners));
        }
        void AddWay(std::vector<Side>& sides, const std::vector<Point>& way, const Line& look, float wide, float fine)
        {
            if (way.empty())
                return;
            const bool closed = way.size() > 2 && way.front() == way.back();
            if (way.size() == 1) // a dot
                return look.start == 0 ? AddRound(sides, way[0], wide, fine) : void();
            const auto along = [](Point a, Point b) {
                const float far_by = std::hypot(b.x - a.x, b.y - a.y);
                return Point{ (b.x - a.x) / far_by, (b.y - a.y) / far_by };
            };
            const size_t count = way.size() - 1;
            for (size_t i = 0; i < count; i++)
            {
                Point a = way[i], b = way[i + 1];
                const Point d = along(a, b);
                if (!closed && i == 0 && look.start == 2)
                    a = { a.x - d.x * wide, a.y - d.y * wide };
                if (!closed && i + 1 == count && look.end == 2)
                    b = { b.x + d.x * wide, b.y + d.y * wide };
                const Point n{ -d.y * wide, d.x * wide };
                AddPiece(sides, { { a.x + n.x, a.y + n.y }, { b.x + n.x, b.y + n.y }, { b.x - n.x, b.y - n.y }, { a.x - n.x, a.y - n.y } });
            }
            if (!closed && look.start == 0)
                AddRound(sides, way.front(), wide, fine);
            if (!closed && look.end == 0)
                AddRound(sides, way.back(), wide, fine);
            for (size_t i = closed ? 0 : 1; i < count; i++) // where two parts meet
            {
                const Point at = way[i], before = along(way[i ? i - 1 : count - 1], at), after = along(at, way[i + 1]);
                const float turn = before.x * after.y - before.y * after.x, same = before.x * after.x + before.y * after.y;
                if (std::fabs(turn) < 1e-4f && same > 0)
                    continue;
                if (look.join == 0)
                {
                    AddRound(sides, at, wide, fine);
                    continue;
                }
                const float side = turn > 0 ? -wide : wide; // the outer one
                const Point a{ at.x - before.y * side, at.y + before.x * side }, b{ at.x - after.y * side, at.y + after.x * side };
                const float half = std::sqrt(std::max((1 + same) / 2, 0.0f)); // the cosine of half the angle that it turns by
                if (look.join == 2 && half > 1e-3f && 1 / half <= look.miter)
                {
                    const Point m{ (a.x + b.x) / 2 - at.x, (a.y + b.y) / 2 - at.y };
                    const float by = 1 / (half * half);
                    AddPiece(sides, { at, a, { at.x + m.x * by, at.y + m.y * by }, b });
                }
                else
                    AddPiece(sides, { at, a, b });
            }
        }

        // Of a shape with a few corners, what is on one side of a line
        std::vector<Point> Half(const std::vector<Point>& corners, float at, bool across, bool beyond)
        {
            std::vector<Point> out;
            const auto value = [&](const Point& p) { return (across ? p.x : p.y) - at; };
            const auto in = [&](const Point& p) { return beyond ? value(p) >= 0 : value(p) <= 0; };
            for (size_t i = 0; i < corners.size(); i++)
            {
                const Point &a = corners[i], &b = corners[(i + 1) % corners.size()];
                if (in(a))
                    out.push_back(a);
                if ((value(a) < 0 && value(b) > 0) || (value(a) > 0 && value(b) < 0))
                {
                    const float t = value(a) / (value(a) - value(b));
                    out.push_back(across ? Point{ at, a.y + (b.y - a.y) * t } : Point{ a.x + (b.x - a.x) * t, at });
                }
            }
            return out;
        }
        void AddFan(Mesh& mesh, const std::vector<Point>& corners)
        {
            if (corners.size() < 3)
                return;
            const uint32_t from = uint32_t(mesh.points.size());
            mesh.points.insert(mesh.points.end(), corners.begin(), corners.end());
            for (uint32_t i = 2; i < corners.size(); i++)
                mesh.triangles.insert(mesh.triangles.end(), { from, from + i - 1, from + i });
        }
    }

    Mesh FillOf(const Outline& outline, int32_t style, float fine, size_t first, size_t last)
    {
        std::vector<Side> sides;
        for (size_t i = first; i < std::min(last, outline.edges.size()); i++)
            if (const Edge& edge = outline.edges[i]; (edge.left == style) != (edge.right == style)) // with it on both sides it is no border
                Straighten(edge, fine, [&](Point a, Point b) { AddSide(sides, a, b); });
        return Sweep(sides, true);
    }

    Mesh LineOf(const Outline& outline, int32_t style, float fine, float least, size_t first, size_t last)
    {
        std::vector<Side> sides;
        const Line& look = outline.lines.at(size_t(style) - 1);
        const float wide = std::max(float(look.width), least) / 2;
        std::vector<Point> way;
        for (size_t i = first; i < std::min(last, outline.edges.size()); i++)
        {
            const Edge& edge = outline.edges[i];
            if (edge.line != style)
                continue;
            if (!way.empty() && !(way.back() == edge.from))
                AddWay(sides, way, look, wide, fine), way.clear();
            if (way.empty())
                way.push_back(edge.from);
            Straighten(edge, fine, [&](Point, Point b) {
                if (!(b == way.back()))
                    way.push_back(b);
            });
        }
        AddWay(sides, way, look, wide, fine);
        return Sweep(sides, false);
    }

    void Cut(Mesh& mesh, float at, bool across)
    {
        Mesh out;
        for (size_t i = 0; i + 2 < mesh.triangles.size(); i += 3)
        {
            const std::vector<Point> corners{ mesh.points[mesh.triangles[i]], mesh.points[mesh.triangles[i + 1]], mesh.points[mesh.triangles[i + 2]] };
            const auto beyond = [&](const Point& p) { return (across ? p.x : p.y) - at; };
            const auto [least, most] = std::minmax({ beyond(corners[0]), beyond(corners[1]), beyond(corners[2]) });
            if (least >= 0 || most <= 0)
                AddFan(out, corners);
            else
                AddFan(out, Half(corners, at, across, false)), AddFan(out, Half(corners, at, across, true));
        }
        mesh = std::move(out);
    }

    void Keep(Mesh& mesh, const Box& box)
    {
        if (std::all_of(mesh.points.begin(), mesh.points.end(), [&](const Point& p) { return p.x >= box.left && p.x <= box.right && p.y >= box.top && p.y <= box.bottom; }))
            return;
        Mesh out;
        for (size_t i = 0; i + 2 < mesh.triangles.size(); i += 3)
        {
            std::vector<Point> corners{ mesh.points[mesh.triangles[i]], mesh.points[mesh.triangles[i + 1]], mesh.points[mesh.triangles[i + 2]] };
            corners = Half(Half(corners, box.left, true, true), box.right, true, false);
            AddFan(out, Half(Half(corners, box.top, false, true), box.bottom, false, false));
        }
        mesh = std::move(out);
    }

    double AreaOf(const Mesh& mesh)
    {
        double all = 0;
        for (size_t i = 0; i + 2 < mesh.triangles.size(); i += 3)
        {
            const Point &a = mesh.points[mesh.triangles[i]], &b = mesh.points[mesh.triangles[i + 1]], &c = mesh.points[mesh.triangles[i + 2]];
            all += std::fabs((double(b.x) - a.x) * (double(c.y) - a.y) - (double(c.x) - a.x) * (double(b.y) - a.y)) / 2;
        }
        return all;
    }
}
