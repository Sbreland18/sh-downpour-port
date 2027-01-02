#include "drawn_copies.h"

#include "level_steps.h"
#include "scalar_math.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Native::Scene
{
    namespace
    {
        Vector OfLengthOne(const Vector& v) // 82343A08
        {
            Vector r = v;
            r.Normalize();
            return r;
        }
        Vector Times(const Vector& v, float by) { return { v.x * by, v.y * by, v.z * by }; }
    }

    std::vector<Copy> ReadCopies(ScriptMachine& m, ScriptObject& c, const Vector& middle, float radius, const Vector& eye, const std::function<bool(const Vector&, float)>& sees)
    {
        const float farthest = Field<float>(m, c, u"MaxDrawRadius"), shrinks = Field<float>(m, c, u"MinTransitionRadius");
        const float way = farthest - shrinks, each = 1 / (way >= 0 ? way : 0.0f);
        const Vector& large = Field<Vector>(m, c, u"MaxScale");
        const float yz = large.y - large.z >= 0 ? large.y : large.z, largest = large.x - yz >= 0 ? large.x : yz;
        const float reach = (std::sqrt(MulAdd(middle.z, middle.z, MulAdd(middle.x, middle.x, middle.y * middle.y))) + radius) * largest;
        if (Field<float>(m, c, u"SwayScale") != 0)
            throw NotWritten("copies of a mesh that sway in the wind"); // no level has any
        std::vector<Copy> seen;
        const ScriptArray& all = Field<ScriptArray>(m, c, u"LitInstances");
        for (int32_t i = 0; i < all.count; i++)
        {
            const Members one = InList(m, c, u"LitInstances", all, i);
            const Vector &at = one.Get<Vector>(u"Location"), &scale = one.Get<Vector>(u"Scale");
            const Vector from{ at.x - eye.x, at.y - eye.y, at.z - eye.z };
            const float away = MulAdd(from.y, from.y, MulAdd(from.x, from.x, from.z * from.z)) * one.Get<float>(u"DistanceFactorSquared");
            if (!(away < farthest * farthest) || !sees(at, reach))
                continue;
            Copy& copy = seen.emplace_back();
            copy.at = from, copy.own = one.Get<Vector>(u"CustomShaderParameter");
            if (one.Get<bool>(u"bUseInstancedMeshAsBillboard"))
            {
                const Vector x = OfLengthOne({ from.x, from.y, one.Get<bool>(u"bUseZRotationOnly") ? 0.0f : from.z }), y = OfLengthOne({ -x.y, x.x, 0 });
                const Vector z = OfLengthOne({ y.z * x.y - y.y * x.z, y.x * x.z - y.z * x.x, y.y * x.x - x.y * y.x });
                copy.x = Times(x, scale.x), copy.y = Times(y, scale.y), copy.z = Times(z, scale.z);
            }
            else
            {
                const float by = away < shrinks * shrinks ? 1.0f : LessMul(std::sqrt(away) - shrinks, each, 1.0f);
                copy.x = Times(one.Get<Vector>(u"XAxis"), by), copy.y = Times(one.Get<Vector>(u"YAxis"), by), copy.z = Times(one.Get<Vector>(u"ZAxis"), by);
            }
        }
        if (seen.size() <= 1)
            seen.clear();
        return seen;
    }

    DrawnCopies CornersOfCopies(const DrawnLevel& mesh, const std::vector<Copy>& copies, size_t from)
    {
        DrawnCopies drawn;
        const size_t most = mesh.corners ? 65536 / mesh.corners : 0;
        drawn.next = most ? std::min(copies.size(), from + most) : copies.size();
        const auto wide = [](const std::vector<std::array<uint8_t, 4>>& of, size_t i) { return i < of.size() ? Color{ float(of[i][0]), float(of[i][1]), float(of[i][2]), float(of[i][3]) } : Color{}; };
        for (size_t k = from; most && k < drawn.next; k++)
        {
            const size_t first = drawn.corners.size();
            for (size_t i = 0; i < mesh.corners; i++)
            {
                CopyCorner& corner = drawn.corners.emplace_back();
                corner.place = mesh.places[i], corner.along = wide(mesh.along, i), corner.away = wide(mesh.away, i);
                for (size_t set = 0; mesh.picture_sets && set < corner.on_picture.size(); set++)
                    corner.on_picture[set] = mesh.picture_places[i * mesh.picture_sets + std::min<size_t>(set, mesh.picture_sets - 1)];
                const Copy& copy = copies[k];
                corner.at = copy.at, corner.x = copy.x, corner.y = copy.y, corner.z = copy.z, corner.own = copy.own;
            }
            for (const uint16_t corner : mesh.order)
                drawn.order.push_back(uint16_t(first + corner));
        }
        return drawn;
    }
}
