#include "drawn_marks.h"

#include "character_parts.h"
#include "components.h"
#include "mesh_checks.h"
#include "scalar_math.h"
#include "sequences.h"
#include "volumes.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace Native::Scene
{
    using Steps::Is;

    namespace
    {
        float Dot(const Vector& a, const Vector& b) { return MulAdd(a.x, b.x, MulAdd(a.y, b.y, a.z * b.z)); }

        // 825CA888: whether a box is at least partly on the inner side of all planes
        bool Within(const std::vector<Plane>& sides, const MeshNode& node)
        {
            const Vector half{ (node.high.x - node.low.x) * 0.5f, (node.high.y - node.low.y) * 0.5f, (node.high.z - node.low.z) * 0.5f };
            const Vector middle = node.low + half;
            for (const auto& [n, distance] : sides)
            {
                if (MulAdd(n.x, middle.x, MulAdd(n.z, middle.z, n.y * middle.y)) - distance > std::fabs(n.x * half.x) + std::fabs(n.y * half.y) + std::fabs(n.z * half.z))
                    return false;
            }
            return true;
        }

        // 82750D98: the leaves whose surroundings a mark touches
        void Leaves(const MeshShape& shape, const std::vector<Plane>& sides, size_t at, std::vector<const MeshNode*>& found, size_t deep = 0)
        {
            if (deep > shape.nodes.size())
                throw ScriptError("a mesh whose boxes hold themselves");
            const MeshNode& node = shape.nodes[at];
            if (!Within(sides, node))
                return;
            for (const uint16_t part : { node.first, node.second })
            {
                if (part >= shape.nodes.size())
                    continue;
                if (shape.nodes[part].leaf)
                    found.push_back(&shape.nodes[part]);
                else
                    Leaves(shape, sides, part, found, deep + 1);
            }
        }

        // 823B1448, 823B16C0: what of a shape with corners all around it is on the inner side of a plane
        bool CutBy(std::vector<MarkCorner>& all, const Plane& side)
        {
            const Vector& s = side.normal;
            const Vector n{ -s.x, -s.y, -s.z };
            const Vector on{ s.x * side.distance, s.y * side.distance, s.z * side.distance };
            const float w = MulAdd(n.x, on.x, MulAdd(n.y, on.y, n.z * on.z));
            std::vector<bool> out;
            bool some_in = false, some_out = false;
            for (const MarkCorner& c : all)
            {
                const float distance = MulAdd(n.x, c.place.x, MulAdd(c.place.y, n.y, c.place.z * n.z)) - w;
                out.push_back(distance < 0.0f);
                some_in |= distance > 0.25f, some_out |= distance < -0.25f;
            }
            if (!some_out)
                return true;
            if (!some_in)
                return false;
            std::vector<MarkCorner> left;
            for (size_t i = 0; i < all.size(); i++)
            {
                const size_t last = (i ? i : all.size()) - 1;
                const MarkCorner &from = all[last], &to = all[i];
                if (out[i] != out[last])
                {
                    const Vector d{ to.place.x - from.place.x, to.place.y - from.place.y, to.place.z - from.place.z };
                    const float before = MulAdd(from.place.x, n.x, MulAdd(from.place.z, n.z, from.place.y * n.y));
                    const float part = (w - before) / MulAdd(n.y, d.y, MulAdd(n.x, d.x, n.z * d.z));
                    MarkCorner& cut = left.emplace_back();
                    cut.place = { from.place.x + d.x * part, from.place.y + d.y * part, from.place.z + d.z * part };
                    cut.of = to.of;
                    for (size_t k = 0; k < 2; k++)
                        cut.place_of_light[k] = (to.place_of_light[k] - from.place_of_light[k]) * part + from.place_of_light[k];
                }
                if (!out[i])
                    left.push_back(to);
            }
            all = std::move(left);
            return !all.empty();
        }

        Vector OfLengthOne(const Vector& r, float squared)
        {
            if (!(squared > 1.0e-8f))
                return {};
            const float per = float(1.0 / std::sqrt(double(squared)));
            return { r.x * per, r.y * per, r.z * per };
        }

        // 823D2210, 823D22C8, 823D2380: what the shaders get of a direction
        Vector ForShaders(const Vector& r)
        {
            const float squared = MulAdd(r.z, r.z, MulAdd(r.x, r.x, r.y * r.y));
            return squared == 1.0f ? r : squared < 1.0e-8f ? Vector{} : OfLengthOne(r, squared);
        }

        // 823AEB34: a mark whose material takes no light has no use for the stored one
        bool TakesLight(ScriptMachine& m, ScriptObject& mark)
        {
            constexpr uint8_t kUnlit = 2; // MLM_Unlit
            ScriptObject* material = Field<ScriptObject*>(m, mark, u"DecalMaterial");
            for (size_t deep = 0; material && deep < 32; deep++)
            {
                ScriptObject* const one = m.Use(material);
                if (Is(m, *one, u"Engine.Material"))
                    return Field<uint8_t>(m, *one, u"LightingModel") != kUnlit;
                material = Is(m, *one, u"Engine.MaterialInstance") ? Field<ScriptObject*>(m, *one, u"Parent") : nullptr;
            }
            return true;
        }

        // 823AE5F0: from the world to a mark's picture
        Matrix Picture(ScriptMachine& m, ScriptObject& mark)
        {
            const Vector &tangent = Field<Vector>(m, mark, u"HitTangent"), &up = Field<Vector>(m, mark, u"HitBinormal"), &normal = Field<Vector>(m, mark, u"HitNormal");
            const float wide = Field<float>(m, mark, u"TileX") / Field<float>(m, mark, u"Width"), high = Field<float>(m, mark, u"TileY") / Field<float>(m, mark, u"Height");
            Matrix picture;
            picture.m = { { { tangent.x * wide, up.x * high, normal.x, 0 }, { tangent.y * wide, up.y * high, normal.y, 0 }, { tangent.z * wide, up.z * high, normal.z, 0 }, { 0, 0, 0, 1 } } };
            return picture;
        }

        // 823AF0C0: from the mark's range of angles
        std::array<float, 2> Slopes(const std::array<float, 2>& angles)
        {
            const auto cosine = [](float degrees) { return float(std::cos(double(float(double(degrees) * (std::numbers::pi / 180))))); };
            const float a = cosine(angles[0]), b = cosine(angles[1]);
            float low = std::min(a, b);
            const float high = std::max(a, b);
            if (high - low < 0.01)
                low = float(double(low) - 0.01);
            return { std::clamp(low, -1.0f, 1.0f), std::clamp(high, -1.0f, 1.0f) };
        }
    }

    DrawnMark CutMark(ScriptMachine& m, const EngineState& state, ScriptObject& mark, ScriptObject& surface, const DrawnLevel& level, int32_t light_set, StoredLight::Kind light)
    {
        const auto flag = [&](const char16_t* name) { return Field<bool>(m, mark, name); };
        const auto real = [&](const char16_t* name) { return Field<float>(m, mark, name); };
        const auto vector = [&](const char16_t* name) -> const Vector& { return Field<Vector>(m, mark, name); };
        DrawnMark made;
        const Matrix& world = Field<Matrix>(m, surface, u"LocalToWorld");
        const Matrix back = world.Inverse(), of_normals = NormalMatrix(back);
        const float determinant = Determinant(back);
        const bool mirrored = determinant < 0, inside_out = flag(u"bFlipBackfaceDirection");

        const Vector &tangent = vector(u"HitTangent"), &up = vector(u"HitBinormal"), &normal = vector(u"HitNormal");
        made.onto = world * Picture(m, mark);
        const Vector& at = vector(u"HitLocation");
        // 823AFAE0, which adds in another order for each of them
        const auto& w = back.m;
        made.place = { MulAdd(at.z, w[2][0], MulAdd(at.y, w[1][0], at.x * w[0][0])) + w[3][0], MulAdd(at.x, w[0][1], MulAdd(at.y, w[1][1], at.z * w[2][1])) + w[3][1],
                       MulAdd(at.x, w[0][2], MulAdd(at.z, w[2][2], at.y * w[1][2])) + w[3][2] };
        const Vector t0{ MulAdd(tangent.z, w[2][0], MulAdd(tangent.y, w[1][0], tangent.x * w[0][0])), MulAdd(tangent.x, w[0][1], MulAdd(tangent.y, w[1][1], tangent.z * w[2][1])),
                         MulAdd(tangent.x, w[0][2], MulAdd(tangent.z, w[2][2], tangent.y * w[1][2])) };
        const Vector t = OfLengthOne(t0, MulAdd(t0.y, t0.y, MulAdd(t0.x, t0.x, t0.z * t0.z)));
        const Vector b0{ MulAdd(up.z, w[2][0], MulAdd(up.y, w[1][0], up.x * w[0][0])), MulAdd(up.z, w[2][1], MulAdd(up.y, w[1][1], up.x * w[0][1])),
                         MulAdd(up.y, w[1][2], MulAdd(up.z, w[2][2], up.x * w[0][2])) };
        const Vector b = OfLengthOne(b0, MulAdd(b0.y, b0.y, MulAdd(b0.x, b0.x, b0.z * b0.z)));
        const float way = determinant * (inside_out ? -1.0f : 1.0f);
        const Vector away{ MulSub(b.z, t.y, b.y * t.z) * way, MulSub(b.x, t.z, t.x * b.z) * way, MulSub(t.x, b.y, b.x * t.y) * way };
        made.across = ForShaders(t), made.up = ForShaders(b), made.away = ForShaders(away);
        const auto deep = [&](size_t i) { return normal.x * back.m[0][i] + normal.y * back.m[1][i] + normal.z * back.m[2][i]; };
        made.far_side = real(u"FarPlane") * std::sqrt(deep(0) * deep(0) + deep(1) * deep(1) + deep(2) * deep(2));
        made.offset = { real(u"OffsetX"), real(u"OffsetY") };
        made.slopes = Slopes(Field<std::array<float, 2>>(m, mark, u"BlendRange"));

        const auto it = state.meshes.find(m.Use(Field<ScriptObject*>(m, surface, u"StaticMesh")));
        if (!flag(u"bProjectOnStaticMeshes") || it == state.meshes.end())
            return made;
        const MeshShape& shape = it->second;
        std::vector<Plane> sides;
        const ScriptArray& planes = Field<ScriptArray>(m, mark, u"Planes");
        for (int32_t i = 0; i < planes.count; i++)
        {
            const Members one = InList(m, mark, u"Planes", planes, i);
            sides.push_back(Placed({ { one.Get<float>(u"X"), one.Get<float>(u"Y"), one.Get<float>(u"Z") }, one.Get<float>(u"W") }, back, of_normals, mirrored));
        }
        std::vector<const MeshNode*> leaves;
        if (shape.nodes.size() > 1)
            Leaves(shape, sides, 0, leaves);
        else if (!shape.nodes.empty() && Within(sides, shape.nodes[0]))
            leaves.push_back(&shape.nodes[0]);

        if (!TakesLight(m, mark))
            light = StoredLight::None;
        // Light that is stored for whole corners can't be cut.
        const bool cuts = !flag(u"bNoClip") && flag(u"bStaticDecal") && !flag(u"bMovableDecal") && light != StoredLight::OnCorners;
        const Vector ahead = Persons::Ahead(Field<Rotator>(m, mark, u"Orientation")); // 823B0000
        const auto turned = [&](size_t i) { return MulAdd(ahead.x, back.m[0][i], MulAdd(ahead.z, back.m[2][i], ahead.y * back.m[1][i])); };
        const Vector seen{ turned(0), turned(1), turned(2) };
        const Vector looks = OfLengthOne(seen, MulAdd(seen.x, seen.x, MulAdd(seen.z, seen.z, seen.y * seen.y)));
        const float least = real(u"BackfaceAngle");
        const bool both_ways = flag(u"bProjectOnBackfaces");
        const size_t sets = level.picture_sets;
        for (const MeshNode* const leaf : leaves)
        {
            if (size_t(leaf->second) + leaf->first > shape.triangles.size())
                throw ScriptError("a mesh whose boxes hold more triangles than it has");
            for (size_t i = leaf->second; i < size_t(leaf->second) + leaf->first; i++)
            {
                const auto& corners = shape.triangles[i].corners;
                std::vector<MarkCorner> all;
                for (const uint16_t one : corners)
                {
                    if (one >= level.places.size() || (one + 1) * sets > level.picture_places.size())
                        throw ScriptError("a mesh whose triangles have corners that are not drawn");
                    MarkCorner& corner = all.emplace_back(MarkCorner{ level.places[one], one, {} });
                    if (light == StoredLight::Pictures && light_set >= 0 && size_t(light_set) < sets)
                        corner.place_of_light = level.picture_places[one * sets + size_t(light_set)];
                }
                const auto less = [](const Vector& x, const Vector& y) { return Vector{ x.x - y.x, x.y - y.y, x.z - y.z }; };
                const Vector p = less(all[1].place, all[0].place), q = less(all[2].place, all[0].place);
                const Vector away{ MulSub(p.y, q.z, q.y * p.z), MulSub(q.x, p.z, p.x * q.z), MulSub(p.x, q.y, q.x * p.y) };
                const float squared = MulAdd(away.y, away.y, MulAdd(away.x, away.x, away.z * away.z));
                if (!(squared > 0.0001f))
                    continue;
                const float per = float(1.0 / std::sqrt(double(squared)));
                const float towards = Dot(looks, { away.x * per, away.y * per, away.z * per });
                if (!((inside_out ? -towards : towards) > least) && !(both_ways && std::fabs(towards) > least))
                    continue;
                bool some = true;
                for (size_t side = 0; cuts && some && side < sides.size(); side++)
                    some = CutBy(all, sides[side]);
                if (!some)
                    continue;
                const size_t first = made.corners.size();
                if (first + all.size() > std::numeric_limits<uint16_t>::max())
                    throw ScriptError("a mark with too many corners");
                made.corners.insert(made.corners.end(), all.begin(), all.end());
                for (size_t k = 2; k < all.size(); k++)
                    made.order.push_back(uint16_t(first)), made.order.push_back(uint16_t(first + k - 1)), made.order.push_back(uint16_t(first + k));
            }
        }
        return made;
    }

    DrawnMark MarkOnGround(ScriptMachine& m, ScriptObject& mark, ScriptObject& ground)
    {
        DrawnMark made;
        if (!Field<bool>(m, mark, u"bProjectOnTerrain"))
            return made;
        made.onto = Picture(m, mark), made.place = Field<Vector>(m, mark, u"HitLocation");
        const Matrix back = Field<Matrix>(m, ground, u"LocalToWorld").Inverse();
        const auto seen = [&](const Vector& way) {
            const auto along = [&](size_t i) { return MulAdd(way.x, back.m[0][i], MulAdd(way.y, back.m[1][i], way.z * back.m[2][i])); };
            const Vector r{ along(0), along(1), along(2) };
            return OfLengthOne(r, MulAdd(r.x, r.x, MulAdd(r.z, r.z, r.y * r.y)));
        };
        made.across = seen(Field<Vector>(m, mark, u"HitTangent")), made.up = seen(Field<Vector>(m, mark, u"HitBinormal"));
        made.offset = { Field<float>(m, mark, u"OffsetX"), Field<float>(m, mark, u"OffsetY") };
        made.far_side = Field<float>(m, mark, u"FarPlane");
        return made;
    }
}
