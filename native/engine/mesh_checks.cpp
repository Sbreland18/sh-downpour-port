#include "mesh_checks.h"

#include "scalar_math.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    namespace
    {
        constexpr float kSmall = 0x1.5798eep-27f;             // about 1e-8
        constexpr double kSmallExact = 0x1.5798ee2308c3ap-27; // the same as a double
        constexpr double kShort = 0x1.a36e2eb1c432dp-14;      // 0.0001
        constexpr float kFar = 0x1.ff933cp+127f;

        // Sums of three products, by the order in which the original adds them. The last digits depend on it.
        enum class Order
        {
            XYZ,
            XZY,
            YXZ,
            YZX,
            ZXY,
            ZYX,
        };
        float Dot(Order order, const Vector& a, const Vector& b)
        {
            switch (order)
            {
            case Order::XYZ: return MulAdd(a.z, b.z, MulAdd(a.y, b.y, a.x * b.x));
            case Order::XZY: return MulAdd(a.y, b.y, MulAdd(a.z, b.z, a.x * b.x));
            case Order::YXZ: return MulAdd(a.z, b.z, MulAdd(a.x, b.x, a.y * b.y));
            case Order::YZX: return MulAdd(a.x, b.x, MulAdd(a.z, b.z, a.y * b.y));
            case Order::ZXY: return MulAdd(a.y, b.y, MulAdd(a.x, b.x, a.z * b.z));
            default: return MulAdd(a.x, b.x, MulAdd(a.y, b.y, a.z * b.z));
            }
        }

        Vector Cross(const Vector& a, const Vector& b) { return { MulSub(a.y, b.z, a.z * b.y), MulSub(a.z, b.x, a.x * b.z), MulSub(a.x, b.y, a.y * b.x) }; }
        Vector operator-(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        Vector operator-(const Vector& a) { return { -a.x, -a.y, -a.z }; }
        Vector operator*(const Vector& a, float b) { return { a.x * b, a.y * b, a.z * b }; }
        bool IsZero(const Vector& v) { return v.x == 0.0f && v.y == 0.0f && v.z == 0.0f; }
        float Least(float a, float b) { return a - b >= 0.0f ? b : a; }
        float Most(float a, float b) { return a - b >= 0.0f ? a : b; }

        Vector Unit(const Vector& v, float squared)
        {
            if (squared == 1.0f)
                return v;
            return squared < kSmall ? Vector{} : v * float(1.0 / std::sqrt(double(squared)));
        }
        Vector Unit(Order order, const Vector& v) { return Unit(v, Dot(order, v, v)); }

        Vector Row(const Matrix& m, size_t i) { return { m.m[i][0], m.m[i][1], m.m[i][2] }; }
        Vector Column(const Matrix& m, size_t k) { return { m.m[0][k], m.m[1][k], m.m[2][k] }; }
        // A direction and a place through a matrix
        Vector Turn(const Matrix& m, const Vector& v, Order x, Order y, Order z)
        {
            return { MulAdd(m.m[3][0], 0.0f, Dot(x, Column(m, 0), v)), MulAdd(m.m[3][1], 0.0f, Dot(y, Column(m, 1), v)), MulAdd(m.m[3][2], 0.0f, Dot(z, Column(m, 2), v)) };
        }
        Vector Put(const Matrix& m, const Vector& v, Order x, Order y, Order z)
        {
            return { Dot(x, Column(m, 0), v) + m.m[3][0], Dot(y, Column(m, 1), v) + m.m[3][1], Dot(z, Column(m, 2), v) + m.m[3][2] };
        }

        // 8234FBF0: the box around a turned box
        Box Around(const Matrix& m, const Vector& low, const Vector& high)
        {
            Vector least, most;
            bool any = false;
            for (const float x : { low.x, high.x })
                for (const float y : { low.y, high.y })
                    for (const float z : { low.z, high.z })
                    {
                        const auto along = [&](size_t k) { return ((x * m.m[0][k] + y * m.m[1][k]) + z * m.m[2][k]) + m.m[3][k]; };
                        const Vector c{ along(0), along(1), along(2) };
                        least = any ? Vector{ std::fmin(least.x, c.x), std::fmin(least.y, c.y), std::fmin(least.z, c.z) } : c;
                        most = any ? Vector{ std::fmax(most.x, c.x), std::fmax(most.y, c.y), std::fmax(most.z, c.z) } : c;
                        any = true;
                    }
            return { least, most }; // corners here, not centre and size
        }

        // Which way a point is out of something it has just touched.
        struct Touched
        {
            bool any = false;
            Vector normal{};
        };

        // The time during which a moving box and a shape share a place, one axis after the other.
        struct Meeting
        {
            float enter = -kFar, leave = kFar;
            Vector enter_normal, leave_normal;
            Touched touched;

            // The box's centre goes from `start` to `end` along `axis`; the shape, wider by the box, is from `low` to `high`.
            // 825209C8, 82784FA8, 82782B60. False: they never meet.
            bool Along(const Vector& axis, float start, float end, float low, float high, float near_by, bool first_touch_only)
            {
                const float way = end - start;
                if (std::fabs(way) < near_by)
                {
                    if (!first_touch_only || !touched.any)
                    {
                        if (start < low && start > low - near_by)
                            touched = { true, -axis };
                        if (start > high && start < high + near_by)
                            touched = { true, axis };
                    }
                    if (std::fabs(way) < kSmallExact)
                        return !(start < low) && !(start > high);
                }
                const float per = 1.0f / way;
                const bool up = way > 0.0f;
                const float in = ((up ? low : high) - start) * per, out = ((up ? high : low) - start) * per;
                const Vector against = up ? -axis : axis;
                if (in > enter)
                    enter = in, enter_normal = against;
                if (out < leave)
                    leave = out, leave_normal = -against;
                return !(leave < enter) && !(leave < 0.0f);
            }

            // Whether the start only touches: the way into the shape is then the one that was touched.
            bool OnlyTouches(float time) const { return touched.any && (!(enter > time) || touched.normal == enter_normal || touched.normal == -enter_normal); }
        };

        // Of a box that is not in its shape any more after a short way: it is on its way out.
        bool OnWayOut(const Meeting& meeting, float along) { return meeting.leave < -meeting.enter && along > 0.0f; }

        // --- Triangles ---

        using Corners = std::array<Vector, 3>;

        struct TriangleSearch
        {
            const Vector start, end, way, per; // in the mesh's own space
            const Vector extent;               // the box, in the world's
            Vector reach{};                    // half of the box around it in the mesh's
            std::array<Vector, 3> axes{};      // the world's in the mesh's
            bool any = false;

            float time = 0x1.fffffep+127f; // of the nearest
            float depth = 100000.0f;
            Vector normal{};
            uint16_t material = 0;

            // 825CA6B8. The time is for sorting only.
            bool LineMeets(const Box& corners, float& when) const
            {
                when = 0.0f;
                bool inside = true;
                Vector t;
                const auto one = [&](float at, float along, float over, float low, float high, float& to) {
                    if (at < low)
                    {
                        if (!(along > 0.0f))
                            return false;
                        to = (low - at) * over;
                    }
                    else if (at > high)
                    {
                        if (!(along < 0.0f))
                            return false;
                        to = (high - at) * over;
                    }
                    else
                        return true;
                    inside = false;
                    return true;
                };
                const Vector &low = corners.centre, &high = corners.extent;
                if (!one(start.x, way.x, per.x, low.x, high.x, t.x) || !one(start.y, way.y, per.y, low.y, high.y, t.y) || !one(start.z, way.z, per.z, low.z, high.z, t.z))
                    return false;
                if (inside)
                    return true;
                when = Most(Most(t.x, t.y), t.z);
                if (when < 0.0f || when > 1.0f)
                    return false;
                const auto between = [](float p, float a, float b) { return p > a - 0.1f && p < b + 0.1f; };
                return between(start.x + way.x * when, low.x, high.x) && between(start.y + way.y * when, low.y, high.y) && between(start.z + way.z * when, low.z, high.z);
            }

            template<class Node>
            Box Wider(const Node& node) const { return { node.low - reach, node.high + reach }; }

            // 82754AD8; 82916030 for the ground
            bool LineThrough(const Corners& v, uint16_t of, Order order = Order::YZX)
            {
                const Vector n = Unit(Order::YZX, Cross(v[1] - v[2], v[0] - v[2]));
                const float plane = Dot(Order::YZX, v[0], n), before = Dot(order, start, n) - plane, after = Dot(Order::YZX, end, n) - plane;
                if (before == after || (before < -0.001f && after < -0.001f) || (before > 0.001f && after > 0.001f))
                    return false;
                const float when = -(before / (after - before));
                if (when < 0.0f || !(when < time))
                    return false;
                const Vector p = start + way * when;
                for (size_t i = 0; i < 3; i++)
                {
                    const Vector side = Cross(n, v[(i + 1) % 3] - v[i]);
                    if (!(Dot(Order::YZX, side, p) - Dot(Order::YZX, side, v[i]) < 0.001f))
                        return false;
                }
                time = when;
                normal = n;
                material = of;
                return true;
            }

            // 82520DA8, 82520C40
            bool BoxThrough(const Corners& v, uint16_t of)
            {
                const std::array<Vector, 3> edges{ Unit(Order::ZXY, v[1] - v[0]), Unit(Order::YZX, v[2] - v[1]), Unit(Order::YZX, v[0] - v[2]) };
                Meeting meeting;
                const auto along = [&](const Vector& a, const Vector& b) {
                    const Vector axis = Cross(b, a);
                    if (Dot(Order::YZX, axis, axis) < kSmallExact)
                        return true;
                    const auto part = [&](size_t i) { return std::fabs(Dot(Order::YZX, axes[i], axis)); };
                    const float size = MulAdd(part(0), extent.x, MulAdd(part(2), extent.z, part(1) * extent.y));
                    const float a0 = Dot(Order::ZYX, v[0], axis), a1 = Dot(Order::ZYX, v[1], axis), a2 = Dot(Order::ZYX, v[2], axis);
                    return meeting.Along(axis, Dot(Order::YZX, start, axis), Dot(Order::YZX, end, axis), Least(a0, Least(a1, a2)) - size, Most(a0, Most(a1, a2)) + size, 0.0001f, true);
                };
                if (!along(axes[0], axes[1]) || !along(axes[1], axes[2]) || !along(axes[2], axes[0]) || !along(edges[1], edges[0]))
                    return false;
                for (const Vector& axis : axes)
                    for (const Vector& edge : edges)
                        if (!along(edge, axis))
                            return false;
                float when = 1.0f;
                Vector n;
                if (meeting.OnlyTouches(when))
                {
                    when = 0.0f;
                    n = Unit(Order::ZXY, meeting.touched.normal - Unit(Order::ZXY, end - start) * 0.05f);
                }
                else if (meeting.enter > when)
                    return false;
                else if (!(meeting.enter < 0.0f))
                {
                    when = meeting.enter;
                    n = meeting.enter_normal;
                }
                else // it starts inside
                {
                    const Vector ahead = Unit(Order::ZXY, end - start);
                    if (OnWayOut(meeting, Dot(Order::ZXY, meeting.leave_normal, ahead)))
                        return false;
                    when = 0.0f;
                    n = -ahead;
                }
                if (!(when < time))
                    return false;
                time = when;
                normal = n;
                material = of;
                return true;
            }

            // 825CC348, 825CBCE8, 825CBC30, 825CBAB0
            bool BoxTouches(const Corners& v, uint16_t of)
            {
                const std::array<Vector, 3> edges{ v[1] - v[0], v[2] - v[1], v[0] - v[2] };
                float best = depth;
                Vector way_out;
                const auto along = [&](const Vector& axis) {
                    const auto part = [&](size_t i) { return std::fabs(Dot(Order::ZYX, axes[i], axis)); };
                    const float size = MulAdd(part(0), extent.x, MulAdd(part(2), extent.z, part(1) * extent.y));
                    const float a0 = Dot(Order::ZYX, v[0], axis), a1 = Dot(Order::ZYX, v[1], axis), a2 = Dot(Order::ZYX, v[2], axis), at = Dot(Order::ZYX, start, axis);
                    const float low = Least(a0, Least(a1, a2)) - size, high = Most(a0, Most(a1, a2)) + size;
                    return Shorter(axis, Dot(Order::YXZ, axis, axis), at, low, high, best, way_out);
                };
                if (!along(Cross(axes[0], axes[1])) || !along(Cross(axes[1], axes[2])) || !along(Cross(axes[2], axes[0])) || !along(Cross(edges[1], edges[0])))
                    return false;
                for (const Vector& axis : axes)
                    for (const Vector& edge : edges)
                        if (!along(Cross(edge, axis)))
                            return false;
                if (!(best < depth))
                    return false;
                depth = best;
                normal = way_out;
                material = of;
                return true;
            }

            // Takes the way out along `axis` if it is the shortest so far. False: outside.
            static bool Shorter(const Vector& axis, float squared, float at, float low, float high, float& best, Vector& way_out)
            {
                if (at < low || at > high)
                    return false;
                const auto per = float(1.0 / std::sqrt(double(squared)));
                const float limit = best / per, down = at - low, up = high - at;
                if (down < limit)
                    best = down * per, way_out = -axis * per;
                if (up < limit)
                    best = up * per, way_out = axis * per;
                return true;
            }

            // 82667C68
            template<class Node>
            bool Has(const Node& node) const
            {
                const Box b = Wider(node);
                const auto between = [](float p, float low, float high) { return !(p < low) && !(p > high); };
                return between(start.x, b.centre.x, b.extent.x) && between(start.y, b.centre.y, b.extent.y) && between(start.z, b.centre.z, b.extent.z);
            }
        };

        struct MeshSearch : TriangleSearch
        {
            const MeshShape& mesh;
            std::span<const uint8_t> seen{};
            bool IsThere(const MeshTriangle& t) const
            {
                const size_t piece = mesh.pieces.empty() ? 0 : t.material % mesh.pieces.size();
                return mesh.pieces.empty() || (piece < seen.size() && seen[piece]);
            }
            Corners Of(const MeshTriangle& t) const { return { mesh.points[t.corners[0]], mesh.points[t.corners[1]], mesh.points[t.corners[2]] }; }

            // 82750488, 82750688
            bool Follow(const MeshNode& node, bool thin)
            {
                bool found = false;
                if (node.leaf)
                {
                    for (uint32_t i = node.second; i < uint32_t(node.second) + node.first && !(found && any); i++)
                    {
                        const MeshTriangle& t = mesh.triangles[i];
                        if (IsThere(t))
                            found |= thin ? LineThrough(Of(t), t.material) : BoxThrough(Of(t), t.material);
                    }
                    return found;
                }
                struct Child
                {
                    const MeshNode* node;
                    float time;
                };
                std::array<Child, 2> children{};
                size_t count = 0;
                for (const uint16_t i : { node.first, node.second })
                    if (float when; LineMeets(thin ? Box{ mesh.nodes[i].low, mesh.nodes[i].high } : Wider(mesh.nodes[i]), when))
                        children[count++] = { &mesh.nodes[i], when };
                if (count == 2 && children[1].time < children[0].time)
                    std::swap(children[0], children[1]);
                if (count > 0 && time > children[0].time)
                    found = Follow(*children[0].node, thin);
                if (count == 2 && (!found || (time > children[1].time && !any)))
                    found |= Follow(*children[1].node, thin);
                return found;
            }

            // 82750AC0
            bool Visit(const MeshNode& node)
            {
                bool found = false;
                if (node.leaf)
                {
                    for (uint32_t i = node.second; i < uint32_t(node.second) + node.first; i++)
                        if (IsThere(mesh.triangles[i]))
                            found |= BoxTouches(Of(mesh.triangles[i]), mesh.triangles[i].material);
                }
                else
                    for (const MeshNode* child : { &mesh.nodes[node.first], &mesh.nodes[node.second] })
                        if (Has(*child))
                            found |= Visit(*child);
                return found;
            }
        };

        // The two triangles of each square are in a tree of boxes.
        struct GroundSearch : TriangleSearch
        {
            const GroundPart& part;

            // 82915DA0, 829164C0, 82916938. `test` for each triangle; the first that is found ends it if `one_will_do`.
            template<class Test>
            bool Squares(const GroundNode& node, bool one_will_do, const Test& test) const
            {
                const Ground& g = *part.ground;
                const auto about = [&](int32_t x, int32_t y) { return g.places[size_t(std::clamp(y, 0, g.height - 1)) * size_t(g.width) + size_t(std::clamp(x, 0, g.width - 1))]; };
                bool found = false;
                for (int32_t y = node.parts[1]; y < node.parts[1] + node.parts[3]; y++)
                    for (int32_t x = node.parts[0]; x < node.parts[0] + node.parts[2]; x++)
                    {
                        const int32_t at_x = part.x + x, at_y = part.y + y;
                        if ((about(at_x - at_x % g.detail, at_y - at_y % g.detail) & 1) != 0)
                            continue;
                        const auto corner = [&](int32_t right, int32_t down) -> const Vector& { return part.points[size_t(y + down) * size_t(part.width + 1) + size_t(x + right)]; };
                        const bool other_way = (about(at_x, at_y) & 2) != 0;
                        found |= test(Corners{ corner(0, 0), corner(0, 1), other_way ? corner(1, 0) : corner(1, 1) });
                        if (found && one_will_do)
                            return true;
                        found |= test(other_way ? Corners{ corner(1, 0), corner(0, 1), corner(1, 1) } : Corners{ corner(0, 0), corner(1, 1), corner(1, 0) });
                        if (found && one_will_do)
                            return true;
                    }
                return found;
            }

            // 82915C80, 82916330: the smaller boxes from the side that the line comes from
            bool Follow(const GroundNode& node, bool thin)
            {
                if (node.leaf)
                    return Squares(node, any, [&](const Corners& v) { return thin ? LineThrough(v, 0, Order::ZXY) : BoxThrough(v, 0); });
                using Way = std::array<size_t, 4>;
                const Way order = way.x > 0.0f ? (way.y > 0.0f ? Way{ 0, 1, 2, 3 } : Way{ 2, 0, 3, 1 }) : (way.y > 0.0f ? Way{ 1, 3, 0, 2 } : Way{ 3, 2, 1, 0 });
                bool found = false;
                float best = kFar;
                for (const size_t i : order)
                {
                    if (node.parts[i] == GroundNode::kNone)
                        continue;
                    const GroundNode& child = part.nodes[node.parts[i]];
                    if (float when; LineMeets(thin ? Box{ child.low, child.high } : Wider(child), when) && when < best && Follow(child, thin))
                    {
                        found = true;
                        best = Least(best, time);
                    }
                    if (found && any)
                        return true;
                }
                return found;
            }

            // 82916830
            bool Visit(const GroundNode& node)
            {
                if (node.leaf)
                    return Squares(node, false, [&](const Corners& v) { return BoxTouches(v, 0); });
                bool found = false;
                for (const uint16_t i : node.parts)
                    if (i != GroundNode::kNone && Has(part.nodes[i]))
                        found |= Visit(part.nodes[i]);
                return found;
            }
        };

        Vector Over(const Vector& way)
        {
            const auto over = [](float x) { return x == 0.0f ? 0.0f : 1.0f / x; };
            return { over(way.x), over(way.y), over(way.z) };
        }

        // 82916DE0, 829171F8
        GroundSearch SearchIn(const GroundPart& part, const Vector& start, const Vector& end, const Vector& extent, bool any)
        {
            const Vector way = end - start;
            return { { start, end, way, Over(way), extent, extent, { Vector{ 1, 0, 0 }, Vector{ 0, 1, 0 }, Vector{ 0, 0, 1 } }, any }, part };
        }

        // 8274FDD8, 8274FFF0
        MeshSearch SearchIn(const MeshShape& mesh, const Matrix& world, const Vector& start, const Vector& end, const Vector& extent, bool thin, bool any)
        {
            const Matrix own = world.Inverse();
            const Vector from = Put(own, start, Order::YZX, Order::YZX, Order::YZX), to = Put(own, end, Order::YZX, Order::YZX, Order::YZX), way = to - from;
            MeshSearch s{ { from, to, way, Over(way), extent }, mesh };
            s.any = any;
            if (!thin)
            {
                const Box around = Around(own, -extent, extent);
                s.reach = { (around.extent.x - around.centre.x) * 0.5f, (around.extent.y - around.centre.y) * 0.5f, (around.extent.z - around.centre.z) * 0.5f };
                s.axes = { Turn(own, { 1, 0, 0 }, Order::ZYX, Order::ZYX, Order::ZYX), Turn(own, { 0, 1, 0 }, Order::YZX, Order::YZX, Order::YZX), Turn(own, { 0, 0, 1 }, Order::YZX, Order::YZX, Order::YZX) };
            }
            return s;
        }

        // A mesh's normal in the world
        Vector WorldNormal(const Matrix& world, float determinant, const Vector& n, Order x, Order length)
        {
            const Vector turned = Turn(NormalMatrix(world), n, x, Order::YZX, Order::YZX);
            const float squared = Dot(length, turned, turned);
            const Vector r = squared > kSmall ? turned * float(1.0 / std::sqrt(double(squared))) : Vector{};
            return determinant < 0.0f ? -r : r;
        }

        // 829170B0: goes through a matrix that changes nothing but the sign of a zero
        Vector GroundNormal(const Vector& n)
        {
            Matrix same;
            for (size_t i = 0; i < 4; i++)
                same.m[i][i] = 1.0f;
            return WorldNormal(same, 1.0f, n, Order::YXZ, Order::YZX);
        }

        // --- Bodies ---

        // The numbers of a list in a structure of the scripts
        template<class T>
        std::vector<T> Numbers(const Members& of, const char16_t* list)
        {
            const auto& a = of.Get<ScriptArray>(list);
            const auto* first = reinterpret_cast<const T*>(a.data);
            return { first, first + a.count };
        }
        template<class Use>
        void EachOf(ScriptMachine& m, const Members& bodies, const char16_t* list, const Use& use)
        {
            const ObjectVariable& v = *bodies.Type().by_name.at({ m.World().Names().Index(list), 0 });
            const auto& a = *reinterpret_cast<const ScriptArray*>(bodies.Data() + v.offset);
            for (int32_t i = 0; i < a.count; i++)
                if (!use(Members(m, *v.element->structure, a.data + size_t(i) * v.element->element_size)))
                    return;
        }

        // The determinant as the checks on bodies count it
        bool IsMirrored(const Matrix& s)
        {
            const auto& m = s.m;
            const float a = MulSub(m[2][2], m[0][1], m[2][1] * m[0][2]), b = MulSub(m[2][2], m[1][1], m[2][1] * m[1][2]), c = MulSub(m[0][1], m[1][2], m[0][2] * m[1][1]);
            return MulAdd(c, m[2][0], MulSub(b, m[0][0], a * m[1][0])) < 0.0f;
        }

        bool Uniform(const Vector& scale) { return std::fabs(scale.x - scale.y) < 0.0001f && std::fabs(scale.y - scale.z) < 0.0001f; }

        Matrix Sized(const Matrix& world, const Vector& scale)
        {
            Matrix sizes;
            sizes.m[0][0] = scale.x, sizes.m[1][1] = scale.y, sizes.m[2][2] = scale.z, sizes.m[3][3] = 1.0f;
            return sizes * world;
        }

        // Where one of the bodies is
        Matrix PlaceOf(const Members& body, const Vector& scale, const Matrix& world)
        {
            Matrix at = body.Get<Matrix>(u"TM");
            at.m[3][0] *= scale.x, at.m[3][1] *= scale.y, at.m[3][2] *= scale.z;
            return at * world;
        }

        // 827853B0, a line through a hull
        bool HullOnLine(const Members& hull, const Vector& start, const Vector& end, ShapeHit& hit)
        {
            const Vector way = end - start;
            float enter = -kFar, leave = kFar;
            Vector normal{};
            for (const auto& [x, y, z, w] : Numbers<std::array<float, 4>>(hull, u"FacePlaneData"))
            {
                const Vector n{ x, y, z };
                const float along = Dot(Order::YXZ, way, n), before = Dot(Order::YZX, n, start) - w;
                if (std::fabs(along) < kSmallExact)
                {
                    if (before > 0.0f)
                        return false;
                    continue;
                }
                const float t = -(before / along);
                if (along > 0.0f)
                    leave = Least(leave, t);
                else if (t > enter)
                    enter = t, normal = n;
                if (enter > leave || leave < 0.0f)
                    return false;
            }
            if (enter > hit.time)
                return false;
            if (!(enter < 0.0f))
                hit.time = enter, hit.normal = normal;
            else
            {
                hit.time = 0.0f;
                hit.normal = -Unit(Order::YXZ, way);
                if (Dot(Order::YXZ, hit.normal, hit.normal) < kSmallExact)
                    hit.normal = { 0.0f, 0.0f, 1.0f };
            }
            return true;
        }

        // The end of 82783490 and 827853B0, where the box has a width. False: no hit.
        enum class Found
        {
            Nothing,
            Touched,
            Entered,
            Inside,
        };
        Found Meets(const Meeting& meeting, const Vector& way, bool skip_touched, ShapeHit& hit)
        {
            if (!skip_touched && meeting.OnlyTouches(hit.time))
            {
                hit.time = 0.0f;
                hit.normal = Unit(Order::YZX, Unit(Order::YZX, meeting.touched.normal) - Unit(Order::YZX, way) * 0.05f);
                return Found::Touched;
            }
            if (meeting.enter > hit.time)
                return Found::Nothing;
            if (!(meeting.enter < 0.0f))
            {
                hit.time = meeting.enter;
                hit.normal = meeting.enter_normal;
                return Found::Entered;
            }
            const Vector ahead = Unit(Order::YZX, way);
            if (OnWayOut(meeting, Dot(Order::YZX, Unit(Order::YZX, meeting.leave_normal), ahead)))
            {
                hit.time = 1.0f;
                return Found::Nothing;
            }
            hit.time = 0.0f;
            hit.normal = -ahead;
            hit.inside = true;
            return Found::Inside;
        }

        // The axes along which a box and a hull can be apart: the box's sides, the hull's, and across the edges of both
        template<class Test>
        bool HullAxes(const Members& hull, const std::array<Vector, 3>& box, const Test& test)
        {
            if (!test(Cross(box[0], box[1])) || !test(Cross(box[1], box[2])) || !test(Cross(box[2], box[0])))
                return false;
            for (const Vector& side : Numbers<Vector>(hull, u"FaceNormalDirections"))
                if (!test(side))
                    return false;
            for (const Vector& edge : Numbers<Vector>(hull, u"EdgeDirections"))
                for (const Vector& axis : box)
                    if (!test(Cross(edge, axis)))
                        return false;
            return true;
        }

        // 827853B0, 82785270, 82784FA8
        bool HullOnWay(const Members& hull, const Matrix& own, const Vector& start, const Vector& end, const Vector& extent, bool skip_touched, ShapeHit& hit)
        {
            if (hull.Get<ScriptArray>(u"FaceTriData").count == 0 || hull.Get<ScriptArray>(u"FacePlaneData").count == 0)
                return false;
            if (IsZero(extent))
                return HullOnLine(hull, start, end, hit);
            const std::array<Vector, 3> box{ Row(own, 0), Row(own, 1), Row(own, 2) };
            const auto points = Numbers<std::array<float, 4>>(hull, u"PermutedVertexData"); // four x, four y, four z
            Meeting meeting;
            const bool met = HullAxes(hull, box, [&](const Vector& axis) {
                if (Dot(Order::YXZ, axis, axis) < kShort)
                    return true;
                float low = 0x1.fffffep+127f, high = -0x1.fffffep+127f;
                for (size_t i = 0; i + 2 < points.size(); i += 3)
                    for (size_t k = 0; k < 4; k++)
                    {
                        const float at = (points[i][k] * axis.x + points[i + 1][k] * axis.y) + points[i + 2][k] * axis.z;
                        low = std::fmin(low, at);
                        high = std::fmax(high, at);
                    }
                const auto part = [&](size_t i) { return std::fabs(Dot(Order::ZYX, box[i], axis)); };
                const float size = MulAdd(part(0), extent.x, MulAdd(part(1), extent.y, part(2) * extent.z));
                return meeting.Along(axis, Dot(Order::ZYX, start, axis), Dot(Order::ZYX, end, axis), low - size, high + size, 0.01f, false);
            });
            return met && Meets(meeting, end - start, skip_touched, hit) != Found::Nothing;
        }

        // A place in the space of a body that is turned but not sized
        Vector Inside(const Matrix& at, const Vector& p)
        {
            const Vector from{ p.x - at.m[3][0], p.y - at.m[3][1], p.z - at.m[3][2] };
            return { Dot(Order::YXZ, Row(at, 0), from), Dot(Order::YXZ, Row(at, 1), from), Dot(Order::YXZ, Row(at, 2), from) };
        }

        // 82350D58
        bool ThroughBox(const Vector& half, const Vector& start, const Vector& end, ShapeHit& hit)
        {
            const Vector way = end - start;
            bool inside = true;
            const auto one = [&](float at, float along, float size, float& time, float& side) {
                side = 1.0f;
                time = 0.0f;
                if (at < -size)
                {
                    if (!(along > 0.0f))
                        return false;
                    side = -1.0f;
                    time = (-size - at) / along;
                }
                else if (at > size)
                {
                    if (!(along < 0.0f))
                        return false;
                    time = (size - at) / along;
                }
                else
                    return true;
                inside = false;
                return true;
            };
            Vector t, side;
            if (!one(start.x, way.x, half.x, t.x, side.x) || !one(start.y, way.y, half.y, t.y, side.y) || !one(start.z, way.z, half.z, t.z, side.z))
                return false;
            if (inside)
            {
                hit.time = 0.0f;
                hit.normal = { 0.0f, 0.0f, 1.0f };
                hit.place = start;
                return true;
            }
            float when = t.z;
            Vector n{ 0.0f, 0.0f, side.z };
            if (t.y > t.z)
                when = t.y, n = { 0.0f, side.y, 0.0f };
            if (t.x > when)
                when = t.x, n = { side.x, 0.0f, 0.0f };
            if (when < 0.0f || when > 1.0f)
                return false;
            const auto between = [](float p, float size) { return p > -size - 0.1f && p < size + 0.1f; };
            if (!between(start.x + way.x * when, half.x) || !between(start.y + way.y * when, half.y) || !between(start.z + way.z * when, half.z))
                return false;
            hit.time = when;
            hit.place = start + way * when;
            hit.normal = n;
            return true;
        }

        // 82783490, 82782F10, 82782B60
        bool BoxOnWay(const Vector& sizes, float scale, const Matrix& at, const Vector& start, const Vector& end, const Vector& extent, bool skip_touched, ShapeHit& hit)
        {
            const float half_scale = scale * 0.5f;
            const Vector half{ sizes.x * half_scale, sizes.y * half_scale, sizes.z * half_scale };
            const Vector from = Inside(at, start), to = Inside(at, end);
            if (IsZero(extent))
            {
                if (!ThroughBox(half, from, to, hit))
                    return false;
                hit.normal = Turn(at, hit.normal, Order::ZYX, Order::XZY, Order::XZY);
                hit.place = Put(at, hit.place, Order::YXZ, Order::XZY, Order::XZY);
                return true;
            }
            const std::array<Vector, 3> moving{ Row(at.Transposed(), 0), Row(at.Transposed(), 1), Row(at.Transposed(), 2) }, own{ Vector{ 1, 0, 0 }, Vector{ 0, 1, 0 }, Vector{ 0, 0, 1 } };
            Meeting meeting;
            const auto along = [&](const Vector& axis) {
                // 8278B5F0: the box itself
                const float ends_x = Dot(Order::YZX, { half.x, 0.0f, 0.0f }, axis), ends_y = Dot(Order::ZXY, { 0.0f, half.y, 0.0f }, axis), ends_z = Dot(Order::YXZ, { 0.0f, 0.0f, half.z }, axis);
                float low = 0.0f, high = 0.0f;
                bool any = false;
                for (const float x : { -1.0f, 1.0f })
                    for (const float y : { -1.0f, 1.0f })
                        for (const float z : { -1.0f, 1.0f })
                        {
                            const float corner = (y * ends_y + z * ends_z) + x * ends_x;
                            low = any && !(corner < low) ? low : corner;
                            high = any && !(corner > high) ? high : corner;
                            any = true;
                        }
                const auto part = [&](size_t i) { return std::fabs(Dot(Order::ZYX, moving[i], axis)); };
                const float size = MulAdd(part(0), extent.x, MulAdd(part(2), extent.z, part(1) * extent.y));
                return meeting.Along(axis, Dot(Order::ZYX, from, axis), Dot(Order::ZYX, to, axis), low - size, high + size, 0.01f, false);
            };
            for (const auto& axes : { moving, own })
                for (const Vector& axis : axes)
                    if (!along(axis))
                        return false;
            for (const Vector& a : moving)
                for (const Vector& b : own)
                    if (const Vector axis = Cross(a, b); !(Dot(Order::YXZ, axis, axis) < 0x1.4f8b58p-17f) && !along(axis)) // 0.00001
                        return false;
            if (meeting.enter > meeting.leave)
                return false;
            switch (Meets(meeting, to - from, skip_touched, hit))
            {
            case Found::Nothing: return false;
            case Found::Touched: return true; // the original leaves this normal in the box's own space
            case Found::Entered: hit.normal = Turn(at, hit.normal, Order::ZYX, Order::ZYX, Order::ZYX); break;
            case Found::Inside: hit.normal = Turn(at, hit.normal, Order::ZXY, Order::YXZ, Order::YXZ); break;
            }
            hit.normal.Normalize(kSmall);
            return true;
        }

        // 82782770: `ahead` is the way's direction, of length 1
        bool LineThroughBall(const Vector& centre, float radius, const Vector& start, const Vector& ahead, float length, ShapeHit& hit, Vector& place)
        {
            const float r2 = radius * radius;
            const Vector to = centre - start;
            const float apart = Dot(Order::XZY, to, to);
            if (apart < r2)
            {
                hit.time = 0.0f;
                place = start;
                hit.normal = -Unit(to, apart);
                return true;
            }
            if (length < kShort)
                return false;
            const float along = Dot(Order::XZY, ahead, to);
            if (along < 0.0f)
                return false;
            const float beside = LessMul(along, along, apart);
            if (beside > r2)
                return false;
            const float when = along - std::sqrt(r2 - beside);
            if (when > length)
                return false;
            place = start + ahead * when;
            hit.normal = Unit(Order::YZX, place - centre);
            hit.time = (1.0f / length) * when;
            return true;
        }

        float LengthOf(const Vector& v) { return std::sqrt(Dot(Order::YZX, v, v)); }

        // 827829E8
        bool BallOnWay(const Members& ball, float scale, const Matrix& at, const Vector& start, const Vector& end, const Vector& extent, ShapeHit& hit)
        {
            const float radius = ball.Get<float>(u"Radius");
            if (!IsZero(extent)) // a box that is a little smaller stands for it
            {
                const float size = radius * 2.0f * 0.8f;
                return BoxOnWay({ size, size, size }, scale, at, start, end, extent, false, hit);
            }
            const Vector way = end - start;
            const float length = LengthOf(way);
            return LineThroughBall({ at.m[3][0], at.m[3][1], at.m[3][2] }, radius * scale, start, length > kShort ? way * (1.0f / length) : way, length, hit, hit.place);
        }

        // 827846F8
        bool CapsuleOnWay(const Members& capsule, float scale, const Matrix& at, const Vector& start, const Vector& end, const Vector& extent, ShapeHit& hit)
        {
            const float radius = capsule.Get<float>(u"Radius"), tall = capsule.Get<float>(u"Length");
            if (!IsZero(extent))
            {
                const float size = radius * 2.0f * 0.8f;
                return BoxOnWay({ size, size, tall + size }, scale, at, start, end, extent, false, hit);
            }
            const Vector from = Inside(at, start), to = Inside(at, end);
            const float half = tall * scale * 0.5f, r = radius * scale;
            const bool top = from.z >= half || to.z >= half, bottom = from.z < -half || to.z < -half;
            const bool middle = from.z >= half ? to.z < half : from.z >= -half || to.z >= -half;
            Vector ahead = to - from;
            const float length = LengthOf(ahead), per = 1.0f / length;
            if (length > kShort)
                ahead = ahead * per;
            ShapeHit own;
            Vector place;
            const auto turned = [&] {
                hit.time = own.time;
                hit.normal = Turn(at, own.normal, Order::ZXY, Order::XYZ, Order::XYZ);
                hit.place = Put(at, place, Order::YXZ, Order::XYZ, Order::XYZ);
                return true;
            };
            if (top && LineThroughBall({ 0.0f, 0.0f, half }, r, from, ahead, length, own, place) && !(place.z < half))
                return turned();
            if (bottom && LineThroughBall({ 0.0f, 0.0f, -half }, r, from, ahead, length, own, place) && !(place.z > -half))
                return turned();
            if (!middle)
                return false;
            const float apart = MulAdd(from.y, from.y, from.x * from.x), r2 = r * r;
            if (!(apart > r2) && !(from.z > half) && !(from.z < -half)) // it starts inside; the original leaves this normal in the capsule's own space
            {
                hit.time = 0.0f;
                hit.normal = -ahead;
                hit.place = start;
                return true;
            }
            const float a = MulAdd(ahead.y, ahead.y, ahead.x * ahead.x), b = MulAdd(ahead.y, from.y, ahead.x * from.x) * 2.0f;
            const float root = MulSub(b, b, (apart - r2) * a * 4.0f);
            if (root < 0.0f || !(std::fabs(a) > kSmallExact))
                return false;
            const float when = (-b - std::sqrt(root)) / (a * 2.0f), z = MulAdd(ahead.z, when, from.z);
            if (!(when > 0.0f) || !(when < length) || z > half || z < -half)
                return false;
            own.normal = { MulAdd(when, ahead.x, from.x), MulAdd(when, ahead.y, from.y), 0.0f };
            place = { own.normal.x, own.normal.y, z };
            own.normal.Normalize(kSmall);
            own.time = when * per;
            return turned();
        }

        // 827840D0, 82783E98
        bool BoxTouches(const Vector& sizes, float scale, const Matrix& at, const Vector& centre, const Vector& extent, float& depth, Vector& normal)
        {
            const float half_scale = scale * 0.5f;
            const Vector half{ sizes.x * half_scale, sizes.y * half_scale, sizes.z * half_scale }, middle = Row(at, 3);
            const std::array<Vector, 3> own{ Row(at, 0), Row(at, 1), Row(at, 2) }, world{ Vector{ 1, 0, 0 }, Vector{ 0, 1, 0 }, Vector{ 0, 0, 1 } };
            float best = kFar;
            Vector way_out;
            const auto along = [&](const Vector& axis) {
                const float squared = MulAdd(axis.y, axis.y, axis.z * axis.z) + axis.x * axis.x;
                if (squared < kShort)
                    return true;
                const float outer = MulAdd(std::fabs(axis.x), extent.x, MulAdd(std::fabs(axis.y), extent.y, std::fabs(axis.z) * extent.z));
                const auto part = [&](size_t i) { return std::fabs(Dot(Order::ZYX, own[i], axis)); };
                const float size = MulAdd(part(0), half.x, MulAdd(part(1), half.y, part(2) * half.z)), mid = Dot(Order::ZYX, middle, axis);
                return TriangleSearch::Shorter(axis, squared, Dot(Order::ZYX, centre, axis), (mid - size) - outer, (size + mid) + outer, best, way_out);
            };
            for (const auto& axes : { own, world })
                for (const Vector& axis : axes)
                    if (!along(axis))
                        return false;
            for (const Vector& b : world)
                for (const Vector& a : own)
                    if (!along(Cross(a, b)))
                        return false;
            depth = best;
            normal = way_out;
            return true;
        }

        // 82786268, 82786168, 82785EF0
        bool HullTouches(const Members& hull, const Matrix& own, const Vector& centre, const Vector& extent, float& depth, Vector& normal)
        {
            const std::array<Vector, 3> box{ Row(own, 0), Row(own, 1), Row(own, 2) };
            const auto points = Numbers<Vector>(hull, u"VertexData");
            float best = kFar;
            Vector way_out;
            const bool touches = HullAxes(hull, box, [&](const Vector& axis) {
                if (Dot(Order::YXZ, axis, axis) < kShort)
                    return true;
                float low = kFar, high = -kFar;
                for (const Vector& p : points)
                {
                    const float at = Dot(Order::ZYX, p, axis);
                    low = Least(at, low);
                    high = Most(at, high);
                }
                const auto part = [&](size_t i) { return std::fabs(Dot(Order::ZYX, box[i], axis)); };
                const float size = MulAdd(part(0), extent.x, MulAdd(part(1), extent.y, part(2) * extent.z));
                return TriangleSearch::Shorter(axis, Dot(Order::ZYX, axis, axis), Dot(Order::ZYX, centre, axis), low - size, high + size, best, way_out);
            });
            if (!touches)
                return false;
            depth = best;
            normal = way_out;
            return true;
        }

        // 82403400: whether a hull's own box and another, given by its corners, share a place
        bool Reaches(const Members& hull, const Vector& low, const Vector& high)
        {
            const Members box = hull.Inside(u"ElemBox");
            const Vector &a = box.Get<Vector>(u"Min"), &b = box.Get<Vector>(u"Max");
            return !(a.x > high.x || low.x > b.x || a.y > high.y || low.y > b.y || a.z > high.z || low.z > b.z);
        }
    }

    Matrix NormalMatrix(const Matrix& of)
    {
        const auto& m = of.m;
        Matrix r;
        r.m[0] = { MulSub(m[1][1], m[2][2], m[1][2] * m[2][1]), MulSub(m[2][0], m[1][2], m[1][0] * m[2][2]), MulSub(m[1][0], m[2][1], m[2][0] * m[1][1]), 0.0f };
        r.m[1] = { MulSub(m[0][2], m[2][1], m[0][1] * m[2][2]), MulSub(m[0][0], m[2][2], m[0][2] * m[2][0]), MulSub(m[0][1], m[2][0], m[0][0] * m[2][1]), 0.0f };
        r.m[2] = { MulSub(m[0][1], m[1][2], m[0][2] * m[1][1]), MulSub(m[0][2], m[1][0], m[0][0] * m[1][2]), MulSub(m[0][0], m[1][1], m[0][1] * m[1][0]), 0.0f };
        r.m[3] = { 0.0f, 0.0f, 0.0f, 1.0f };
        return r;
    }

    Vector TakeScale(Matrix& m)
    {
        std::array<float, 3> length{};
        for (size_t i = 0; i < 3; i++)
        {
            auto& row = m.m[i];
            const float squared = MulAdd(row[2], row[2], MulAdd(row[0], row[0], row[1] * row[1]));
            if (!(squared > kSmall))
                continue;
            length[i] = std::sqrt(squared);
            const float per = 1.0f / length[i];
            for (size_t k = 0; k < 3; k++)
                row[k] *= per;
        }
        return { length[0], length[1], length[2] };
    }

    bool TrianglesOnLine(const MeshShape& mesh, const Matrix& world, float determinant, const Vector& start, const Vector& end, const Vector& extent, bool any, ShapeHit& hit, std::span<const uint8_t> seen)
    {
        const bool thin = IsZero(extent);
        MeshSearch s = SearchIn(mesh, world, start, end, extent, thin, any);
        s.seen = seen;
        const MeshNode& root = mesh.nodes.front();
        float when = 0.0f;
        if (!s.LineMeets(thin ? Box{ root.low, root.high } : s.Wider(root), when) || !s.Follow(root, thin))
            return false;
        hit.time = s.time;
        hit.normal = WorldNormal(world, determinant, s.normal, thin ? Order::XYZ : Order::ZXY, thin ? Order::ZXY : Order::YZX);
        hit.material = s.material;
        return true;
    }

    bool TrianglesInBox(const MeshShape& mesh, const Matrix& world, float determinant, const Vector& centre, const Vector& extent, Vector& place, Vector& normal, int32_t& material, std::span<const uint8_t> seen)
    {
        MeshSearch s = SearchIn(mesh, world, centre, centre, extent, false, false);
        s.seen = seen;
        const MeshNode& root = mesh.nodes.front();
        if (!s.Has(root) || !s.Visit(root))
            return false;
        place = Put(world, s.start + s.normal * s.depth, Order::YZX, Order::ZXY, Order::ZXY);
        normal = WorldNormal(world, determinant, s.normal, Order::ZXY, Order::ZXY);
        normal.Normalize(kSmall);
        material = s.material;
        return true;
    }

    // The part of 82917E30 for a tree of boxes
    bool GroundOnLine(const GroundPart& part, const Vector& start, const Vector& end, const Vector& extent, bool any, ShapeHit& hit)
    {
        if (part.nodes.empty())
            return false;
        const bool thin = IsZero(extent);
        GroundSearch s = SearchIn(part, start, end, extent, any);
        const GroundNode& root = part.nodes.front();
        float when = 0.0f;
        if (!s.LineMeets(thin ? Box{ root.low, root.high } : s.Wider(root), when) || !s.Follow(root, thin))
            return false;
        hit.time = s.time;
        hit.normal = GroundNormal(s.normal);
        return true;
    }

    // 82917480
    bool GroundInBox(const GroundPart& part, const Vector& centre, const Vector& extent, Vector& place, Vector& normal)
    {
        if (part.nodes.empty())
            return false;
        GroundSearch s = SearchIn(part, centre, centre, extent, false);
        const GroundNode& root = part.nodes.front();
        if (!s.Has(root) || !s.Visit(root))
            return false;
        place = centre + s.normal * s.depth;
        normal = GroundNormal(s.normal);
        return true;
    }

    const Ground::Layer* LayerAt(const GroundPart& part, const Vector& place)
    {
        const Ground& g = *part.ground;
        const size_t x = size_t(std::clamp(WholeNumber(place.x + 0.5f) + part.x, 0, g.width - 1)), y = size_t(std::clamp(WholeNumber(place.y + 0.5f) + part.y, 0, g.height - 1));
        const Ground::Layer* most = nullptr;
        uint8_t weight = 0;
        for (const Ground::Layer& layer : g.layers)
            if (const uint8_t own = layer.weights[y * size_t(layer.width) + x]; own > weight)
            {
                weight = own;
                most = &layer;
            }
        return most;
    }

    bool BodiesOnLine(ScriptMachine& m, const Members& bodies, const Matrix& world, const Vector& scale, const Vector& start, const Vector& end, const Vector& extent, bool any, ShapeHit& hit)
    {
        hit.time = 1.0f;
        const bool skip_touched = bodies.Get<bool>(u"bSkipCloseAndParallelChecks");
        const Matrix sized = Sized(world, scale), own = sized.Inverse();
        const auto inside = [&](const Vector& v) { return Put(own, v, Order::YZX, Order::ZXY, Order::ZXY); };
        const Vector from = inside(start), to = inside(end);
        const bool thin = IsZero(extent);
        Vector low, high;
        if (!thin)
        {
            const Box around = Around(own, -extent, extent);
            const auto reach = [](float a, float b) { return (b - a) * 0.5f + 0.1f; };
            const Vector r{ reach(around.centre.x, around.extent.x), reach(around.centre.y, around.extent.y), reach(around.centre.z, around.extent.z) };
            low = { Least(from.x, to.x) - r.x, Least(from.y, to.y) - r.y, Least(from.z, to.z) - r.z };
            high = { r.x + Most(from.x, to.x), r.y + Most(from.y, to.y), r.z + Most(from.z, to.z) };
        }
        EachOf(m, bodies, u"ConvexElems", [&](const Members& hull) {
            if (!thin && !Reaches(hull, low, high))
                return true;
            ShapeHit one;
            if (thin)
                one.time = hit.time;
            HullOnWay(hull, own, from, to, extent, skip_touched, one);
            if (!(one.time < hit.time))
                return true;
            hit = one;
            return !any;
        });
        if (hit.time < 1.0f)
        {
            const Vector n = Turn(NormalMatrix(sized), hit.normal, Order::YZX, Order::YZX, Order::YZX);
            hit.normal = Unit(Order::YXZ, IsMirrored(sized) ? -n : n);
            hit.place = start + (end - start) * hit.time;
            if (any)
                return true;
        }
        if (Uniform(scale))
        {
            bool done = false;
            const auto each = [&](const char16_t* list, const auto& check) {
                if (!done)
                    EachOf(m, bodies, list, [&](const Members& body) {
                        ShapeHit one;
                        check(body, PlaceOf(body, scale, world), one);
                        if (!(one.time < hit.time))
                            return true;
                        hit = one;
                        done = any;
                        return !any;
                    });
            };
            each(u"SphereElems", [&](const Members& ball, const Matrix& at, ShapeHit& one) { BallOnWay(ball, scale.x, at, start, end, extent, one); });
            each(u"BoxElems", [&](const Members& box, const Matrix& at, ShapeHit& one) {
                BoxOnWay({ box.Get<float>(u"X"), box.Get<float>(u"Y"), box.Get<float>(u"Z") }, scale.x, at, start, end, extent, skip_touched, one);
                if (!thin)
                    one.place = start + (end - start) * one.time;
            });
            each(u"SphylElems", [&](const Members& capsule, const Matrix& at, ShapeHit& one) { CapsuleOnWay(capsule, scale.x, at, start, end, extent, one); });
        }
        return hit.time < 1.0f;
    }

    bool BodiesInBox(ScriptMachine& m, const Members& bodies, const Matrix& world, const Vector& scale, const Vector& centre, const Vector& extent, Vector& place, Vector& normal)
    {
        bool found = false; // of several, the original keeps the last
        float depth = kFar;
        if (Uniform(scale))
            EachOf(m, bodies, u"BoxElems", [&](const Members& box) {
                if (BoxTouches({ box.Get<float>(u"X"), box.Get<float>(u"Y"), box.Get<float>(u"Z") }, scale.x, PlaceOf(box, scale, world), centre, extent, depth, normal))
                {
                    found = true;
                    place = centre + normal * depth;
                }
                return true;
            });
        const Matrix sized = Sized(world, scale), own = sized.Inverse();
        const Vector at = Put(own, centre, Order::ZXY, Order::ZXY, Order::ZXY);
        const Box around = Around(own, centre - extent, extent + centre);
        const bool mirrored = IsMirrored(sized);
        EachOf(m, bodies, u"ConvexElems", [&](const Members& hull) {
            Vector n;
            if (!Reaches(hull, around.centre, around.extent) || !HullTouches(hull, own, at, extent, depth, n))
                return true;
            found = true;
            place = Put(sized, n * depth + at, Order::YXZ, Order::ZXY, Order::ZXY);
            const Vector turned = Turn(NormalMatrix(sized), n, Order::ZXY, Order::ZXY, Order::ZXY);
            normal = Unit(Order::YXZ, mirrored ? -turned : turned);
            return true;
        });
        return found;
    }

    bool LineToBall(const Vector& centre, float radius, const Vector& start, const Vector& end, ShapeHit& hit)
    {
        const Vector way = end - start;
        const float length = LengthOf(way);
        return LineThroughBall(centre, radius, start, length > kShort ? way * (1.0f / length) : way, length, hit, hit.place);
    }

    bool LineThroughBox(const Vector& half, const Vector& start, const Vector& end, ShapeHit& hit) { return ThroughBox(half, start, end, hit); }
}
