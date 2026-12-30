#include "volumes.h"

#include "components.h"
#include "mesh_checks.h"
#include "scalar_math.h"
#include "world_checks.h"

#include <cmath>

namespace Native
{
    namespace
    {
        // 823D2530: a plane of a brush, put in its place
        BrushTree::Node Placed(const BrushTree::Node& node, const Matrix& world, const Matrix& of_normals, bool mirrored)
        {
            const auto &w = world.m, &t = of_normals.m;
            const float x = node.normal.x, y = node.normal.y, z = node.normal.z, d = node.distance;
            const float tx = MulAdd(t[0][0], x, MulAdd(t[1][0], y, t[2][0] * z)) + 0.0f;
            const float ty = MulAdd(t[2][1], z, MulAdd(t[1][1], y, t[0][1] * x)) + 0.0f;
            const float tz = MulAdd(t[2][2], z, MulAdd(t[1][2], y, t[0][2] * x)) + 0.0f;
            const float squared = MulAdd(tx, tx, MulAdd(tz, tz, ty * ty));
            BrushTree::Node r = node;
            r.normal = {};
            if (squared > 1.0e-8f)
            {
                const float per = float(1.0 / std::sqrt(double(squared)));
                r.normal = { tx * per, ty * per, tz * per };
            }
            if (mirrored)
                r.normal = { -r.normal.x, -r.normal.y, -r.normal.z };
            const float px = x * d, py = y * d, pz = z * d; // a place on it
            const float ax = MulAdd(w[0][0], px, MulAdd(w[2][0], pz, w[1][0] * py)) + w[3][0];
            const float ay = MulAdd(w[0][1], px, MulAdd(w[2][1], pz, w[1][1] * py)) + w[3][1];
            const float az = MulAdd(w[0][2], px, MulAdd(w[2][2], pz, w[1][2] * py)) + w[3][2];
            r.distance = MulAdd(ax, r.normal.x, MulAdd(az, r.normal.z, ay * r.normal.y));
            return r;
        }
    }

    bool IsInBrush(const BrushTree& brush, const Matrix& world, const Vector& place)
    {
        bool outside = brush.outside_is_free;
        if (brush.nodes.empty())
            return !outside;
        const Matrix of_normals = NormalMatrix(world);
        const bool mirrored = Determinant(world) < 0.0f;
        for (int32_t at = 0; at != -1;)
        {
            if (at < 0 || size_t(at) >= brush.nodes.size())
                throw ScriptError("a brush whose planes do not belong together");
            const BrushTree::Node& node = brush.nodes[size_t(at)];
            const BrushTree::Node plane = Placed(node, world, of_normals, mirrored);
            const bool front = MulAdd(plane.normal.x, place.x, MulAdd(plane.normal.y, place.y, plane.normal.z * place.z)) - plane.distance > 0.0f;
            outside = front ? outside || node.is_wall : outside && !node.is_wall;
            at = front ? node.front : node.back;
        }
        return !outside;
    }

    bool IsInVolume(ScriptMachine& m, const EngineState& state, ScriptObject& volume, const Vector& place)
    {
        ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, volume, u"CollisionComponent"));
        if (!shape)
            return false;
        if (const ScriptObject* const brush = Field<ScriptObject*>(m, volume, u"Brush"))
        {
            const auto it = state.walls.find(brush);
            if (it == state.walls.end())
                throw NotWritten("the planes of a brush");
            return IsInBrush(it->second, ActorToWorld(m, volume), place);
        }
        if (m.Program().IsA(shape->type->id, m.Program().Find(u"Engine.BrushComponent")))
            return false;
        return ComponentOverlaps(m, state, *shape, place, {}, 0);
    }

    void RegisterVolumes(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.Volume.Encompasses", [&state](NativeCall& call) { // 826C67C8
            ScriptObject* const other = call.machine.Use(call.Get<ScriptObject*>(0));
            if (!other)
                throw ScriptError("whether nothing is in a volume");
            call.Return(IsInVolume(call.machine, state, *call.self, Field<Vector>(call.machine, *other, u"Location")));
        });
        machine.Register(u"Engine.Volume.EncompassesPoint", [&state](NativeCall& call) { call.Return(IsInVolume(call.machine, state, *call.self, call.Get<Vector>(0))); }); // 826C6848
    }
}
