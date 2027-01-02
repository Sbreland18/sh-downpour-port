#include "world_checks.h"
#include "bone_meshes.h"
#include "light_environments.h"

#include "components.h"
#include "fragments.h"
#include "mesh_checks.h"
#include "poses.h"
#include "scalar_math.h"
#include "sorting.h"
#include "thinking.h"
#include "walls.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Native
{
    Box BoundsOf(ScriptMachine& m, ScriptObject& component)
    {
        const Members bounds(m, *component.type->by_name.at({ m.World().Names().Index(u"Bounds"), 0 })->structure,
                             component.data + component.type->by_name.at({ m.World().Names().Index(u"Bounds"), 0 })->offset);
        return { bounds.Get<Vector>(u"Origin"), bounds.Get<Vector>(u"BoxExtent") };
    }

    namespace
    {
        constexpr float kSmall = 0x1.5798eep-27f, kSmallest = 0x1.5798ecp-27f; // about 1e-8
        constexpr uint8_t kInterpolating = 7, kRigidBody = 10;                 // kinds of physics

        bool Is(ScriptMachine& m, ScriptObject& o, const KnownWord& cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }
        bool IsZero(const Vector& v) { return v.x == 0.0f && v.y == 0.0f && v.z == 0.0f; }
        float Limited(float t) { return t < 0.0f ? 0.0f : t < 1.0f ? t : 1.0f; }

        // 824A8A40, 824A8A98, 824A8AD0, 824A8B40, 824A8C00, 82C19FA8, 82B31240, 82B48D30
        bool IgnoresOther(ScriptMachine& m, EngineState& state, ScriptObject& a, ScriptObject& other)
        {
            if (Is(m, a, u"Engine.BlockingVolume") && !Is(m, a, u"GameFramework.GameCameraBlockingVolume"))
                return Is(m, other, u"Engine.Projectile");
            const auto is = [&](const char16_t* cls) {
                const DefinitionId id = m.Program().Find(cls);
                return id && m.Program().IsA(m.Use(&a)->type->id, id);
            };
            if (is(u"GameFramework.GameCameraBlockingVolume")) // 829485A8
                return !Is(m, other, u"GameFramework.GamePlayerCamera");
            if (is(u"Engine.KActorFromStatic")) // 824A8C78
                return Is(m, other, u"Engine.Pawn");
            if (is(u"Engine.KAsset")) // 8277E4E0
                return (!Field<bool>(m, a, u"bBlockPawns") && Is(m, other, u"Engine.Pawn")) || (Field<bool>(m, a, u"bIgnoreEncroachers") && Pushes(m, other));
            if (is(u"SHGame.SHPawnMinerBase") && Is(m, other, u"SHGame.SHPawn")) // 82C27A18: nobody is in the way of a miner who jumps
            {
                constexpr int32_t kGoesOn = 2;
                const ScriptArray& all = Field<ScriptArray>(m, a, u"m_ActiveActions");
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* one = reinterpret_cast<ScriptObject**>(all.data)[i]; one && Is(m, *one, u"SHGame.MinerActionJump") && Field<int32_t>(m, *one, u"m_Status") == kGoesOn)
                        return true;
            }
            if (is(u"SHGame.PushableObject"))
                return Field<ScriptObject*>(m, a, u"m_Manipulator") == &other;
            if (is(u"SHGame.SHPlayerCamera"))
                if (ScriptObject* player = Field<ScriptObject*>(m, a, u"PCOwner"); !player || Field<ScriptObject*>(m, *player, u"Pawn") == &other)
                {
                    if (!player)
                        throw ScriptError("a player's camera without a player");
                    return true;
                }
            if (is(u"SHGame.SHPawn"))
            {
                const auto thinks = [&](ScriptObject& pawn) {
                    ScriptObject* controller = Field<ScriptObject*>(m, pawn, u"Controller");
                    return controller && Is(m, *controller, u"SHGame.SHAIController");
                };
                if (Is(m, other, u"SHGame.SHPawn") && thinks(a) && thinks(other) && IsEnemyOf(m, state, a, other)) // function 1416
                    return true;
                if (ScriptObject* mesh = Field<ScriptObject*>(m, a, u"Mesh"); mesh && Is(m, *mesh, u"OurGameAnim.AnimSkelMeshComponent")) // 82A98710
                {
                    if (Field<bool>(m, *mesh, u"bTerminated") && Is(m, other, u"Engine.Pawn"))
                        return true;
                    const ScriptArray &actors = Field<ScriptArray>(m, *mesh, u"IgnoreBlockingActors"), &classes = Field<ScriptArray>(m, *mesh, u"IgnoreBlockingClasses");
                    for (int32_t i = 0; i < actors.count; i++)
                        if (reinterpret_cast<ScriptObject**>(actors.data)[i] == &other)
                            return true;
                    for (int32_t i = 0; i < classes.count; i++)
                        if (ScriptObject* cls = reinterpret_cast<ScriptObject**>(classes.data)[i]; cls && m.Program().IsA(m.Use(&other)->type->id, cls->stored))
                            return true;
                }
            }
            const bool body = Field<uint8_t>(m, a, u"Physics") == kRigidBody, other_body = Field<uint8_t>(m, other, u"Physics") == kRigidBody;
            if (body && Is(m, a, u"Engine.Pawn") && Field<bool>(m, other, u"bIgnoreRigidBodyPawns"))
                return true;
            if (other_body && Is(m, a, u"Engine.PlayerController") && !Is(m, other, u"Engine.Pawn"))
                throw NotWritten("whether a player's camera ignores a solid body");
            if (Field<bool>(m, a, u"bIgnoreEncroachers") && Pushes(m, other))
                return true;
            return is(u"Engine.Projectile") && !Field<bool>(m, a, u"bBlockedByInstigator") && Field<ScriptObject*>(m, a, u"Instigator") == &other;
        }
    }

    bool Ignores(ScriptMachine& m, EngineState& state, ScriptObject& a, ScriptObject& other) { return IgnoresOther(m, state, a, other); }

    std::optional<LineHit> FirstBlocker(ScriptMachine& m, EngineState& state, const Vector& from, const Vector& to, const Vector& extent)
    {
        constexpr uint32_t kWhat = 8350;
        for (const LineHit& one : WorldHits(m, state, nullptr, from, to, extent, kWhat))
            if (!one.actor || (Field<bool>(m, *m.Use(one.actor), u"bBlockActors") && !Is(m, *one.actor, u"SHGame.SHPickup")))
                return one;
        return {};
    }

    bool Pushes(ScriptMachine& m, ScriptObject& a)
    {
        const uint8_t physics = Field<uint8_t>(m, a, u"Physics");
        return Field<bool>(m, a, u"bCollideActors") && (physics == kRigidBody || physics == kInterpolating || Field<bool>(m, a, u"bCollideAsEncroacher"));
    }

    bool Stops(ScriptMachine& m, EngineState& state, ScriptObject& a, ScriptObject& b, ScriptObject* component)
    {
        if (component && !Field<bool>(m, *component, u"BlockActors"))
            return false;
        const auto world = [&](ScriptObject& o) { return Is(m, o, u"Engine.Brush"); }; // function 716
        const auto blocks = [&](ScriptObject& o) { return Field<bool>(m, o, u"bBlockActors"); };
        const auto in_world = [&](ScriptObject& o) { return Field<bool>(m, o, u"bCollideWorld"); };
        if (!Field<bool>(m, b, u"bWorldGeometry"))
        {
            if (Ignores(m, state, b, a) || Ignores(m, state, a, b))
                return false;
            if (!world(b) && !Pushes(m, b))
                return world(a) || Pushes(m, a) ? in_world(b) && blocks(a) : blocks(b) && blocks(a);
        }
        return in_world(a) && blocks(b);
    }

    bool StandsOn(ScriptMachine& m, ScriptObject* actor, const ScriptObject* base)
    {
        for (; actor; actor = Field<ScriptObject*>(m, *actor, u"Base"))
            if (actor == base)
                return true;
        return false;
    }

    namespace
    {
        // Function 420 of an actor: whether a line with these flags looks at it at all.
        bool Looks(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& component, ScriptObject* source, uint32_t flags)
        {
            const auto of_kind = [&] {
                if ((flags & kTraceOnlyProjActor) != 0)
                    return Field<bool>(m, actor, u"bProjTarget") || (Field<bool>(m, actor, u"bBlockActors") && Field<bool>(m, component, u"BlockActors"));
                return (flags & kTraceBlocking) == 0 || (source && Stops(m, state, *source, actor, &component));
            };
            const auto fixed = [&](uint32_t kind) { return Field<bool>(m, actor, u"bWorldGeometry") ? (flags & kTraceLevelGeometry) != 0 : (flags & kind) != 0 && of_kind(); };
            if (Is(m, actor, u"Engine.Pawn")) // 8267DA10
                return ((flags & kTracePawns) != 0 || (Field<bool>(m, actor, u"bStationary") && (flags & kTraceOthers) != 0)) &&
                       ((flags & kTraceBlocking) == 0 || (source && Stops(m, state, *source, actor, &component)));
            if (Is(m, actor, u"Engine.InterpActor") || Is(m, actor, u"Engine.KActor") || Is(m, actor, u"Engine.KAsset")) // 824A93A8, 827742E8
                return (flags & kTraceMovers) != 0 && of_kind();
            if (Is(m, actor, u"Engine.Terrain")) // 8290E300
                return (flags & kTraceTerrain) != 0;
            if (Is(m, actor, u"GameFramework.GameCameraBlockingVolume")) // 82948610
                return (flags & kTraceLevelGeometry) != 0;
            if (Is(m, actor, u"Engine.Volume")) // 824A95A0, 824A9670, 824A9A28
                return (Is(m, actor, u"Engine.DynamicBlockingVolume") && (flags & kTraceLevelGeometry) != 0) || (Is(m, actor, u"Engine.PhysicsVolume") && (flags & kTracePhysicsVolumes) != 0) ||
                       fixed(kTraceVolumes);
            if (Is(m, actor, u"GameFramework.GameCrowdAgent") && source && !Field<ScriptObject*>(m, *source, u"Instigator") && Is(m, *source, u"Engine.Weapon")) // 8294A060
                return false;
            return fixed(kTraceOthers); // 824A92D8
        }

        // Whether an actor belongs to another, or the other way round.
        bool Belong(ScriptMachine& m, ScriptObject* a, ScriptObject* b)
        {
            for (ScriptObject* o = a; o; o = Field<ScriptObject*>(m, *o, u"Owner"))
                if (o == b)
                    return true;
            for (ScriptObject* o = b; o; o = Field<ScriptObject*>(m, *o, u"Owner"))
                if (o == a)
                    return true;
            return false;
        }

        // Where a component is: the last row of its matrix.
        Vector Origin(ScriptMachine& m, ScriptObject& component)
        {
            const Members matrix(m, *component.type->by_name.at({ m.World().Names().Index(u"LocalToWorld"), 0 })->structure, reinterpret_cast<std::byte*>(&Field<Matrix>(m, component, u"LocalToWorld")));
            const Members w(m, *component.type->by_name.at({ m.World().Names().Index(u"LocalToWorld"), 0 })->structure->by_name.at({ m.World().Names().Index(u"WPlane"), 0 })->structure,
                            reinterpret_cast<std::byte*>(&matrix.Get<std::array<float, 4>>(u"WPlane")));
            return { w.Get<float>(u"X"), w.Get<float>(u"Y"), w.Get<float>(u"Z") };
        }

        // 8244D650
        bool CylinderLine(ScriptMachine& m, ScriptObject& component, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags, LineHit& hit)
        {
            ScriptObject* owner = Field<ScriptObject*>(m, component, u"Owner");
            if (!owner)
                return false;
            hit.normal = { 0.0f, 0.0f, 1.0f }; // the original leaves the normal behind even if the line then misses
            const Vector c = Origin(m, component);
            const float radius = extent.x + Field<float>(m, component, u"CollisionRadius"), radius_y = extent.y + Field<float>(m, component, u"CollisionRadius");
            const float height = extent.z + Field<float>(m, component, u"CollisionHeight"), top = c.z + height, bottom = c.z - height;
            const auto beside = [](float a, float b, float low, float high) { return (a > high && b > high) || (a < low && b < low); };
            if (beside(start.x, end.x, c.x - radius, c.x + radius) || beside(start.y, end.y, c.y - radius_y, c.y + radius_y) || beside(start.z, end.z, bottom, top))
                return false;

            const auto found = [&] {
                hit.actor = owner;
                hit.component = &component;
                return true;
            };

            // The time inside of the two ends.
            float in = 0.0f, out = 1.0f;
            const Vector way{ end.x - start.x, end.y - start.y, end.z - start.z };
            const auto when = [&](float z) { return (z - start.z) / way.z; };
            if (start.z > top && end.z < top)
            {
                if (const float t = when(top); t > 0.0f)
                    in = t;
            }
            else if (start.z < top && end.z > top)
            {
                if (const float t = when(top); 1.0f - t >= 0.0f)
                    out = t;
            }
            if (start.z < bottom && end.z > bottom)
            {
                if (const float t = when(bottom); t > in)
                {
                    hit.normal = { 0.0f, 0.0f, -1.0f };
                    in = t;
                }
            }
            else if (start.z > bottom && end.z < bottom)
            {
                if (const float t = when(bottom); out - t >= 0.0f)
                    out = t;
            }
            if (in >= out)
                return false;

            // The round side: a t^2 + b t + c0 = 0.
            const float x = start.x - c.x, y = start.y - c.y;
            const float a = MulAdd(way.y, way.y, way.x * way.x), b = MulAdd(way.y, y, way.x * x) * 2.0f;
            const float c0 = -MulSub(radius, radius, MulAdd(y, y, x * x));
            const float root = MulSub(b, b, c0 * a * 4.0f);
            if (c0 < 1.0f && start.z > bottom && start.z < top) // it starts inside
            {
                const float z = start.z - c.z;
                if (MulAdd(way.y, y, MulAdd(way.x, x, way.z * 0.0f * z)) >= -0x1.99999ap-4f) // and leaves
                    return false;
                hit.time = 0.0f;
                hit.location = start;
                const float flat = z * 0.0f, squared = MulAdd(y, y, MulAdd(x, x, flat * flat));
                hit.normal = { x, y, flat };
                if (squared < kSmall)
                    hit.normal = {};
                else if (squared != 1.0f)
                {
                    const auto scale = float(1.0 / std::sqrt(double(squared)));
                    hit.normal = { scale * x, y * scale, flat * scale };
                }
                return found();
            }
            if (root < 0.0f)
                return false;
            if (a < kSmallest) // along the axis
            {
                if (c0 > 0.0f)
                    return false;
            }
            else
            {
                const float r = std::sqrt(root), scale = float(0.5 / double(a));
                const float leave = (r - b) * scale, enter = -((r + b) * scale);
                const float last = out - leave >= 0.0f ? leave : out;
                if (enter > in)
                {
                    in = enter;
                    hit.normal = { start.x + way.x * in - c.x, start.y + way.y * in - c.y, 0.0f };
                    hit.normal.Normalize(kSmall);
                }
                if (in >= last)
                    return false;
            }
            hit.time = Limited((flags & kTraceExactTime) != 0 ? in : in - 0x1.0624dep-10f); // 0.001
            hit.location = { start.x + way.x * hit.time, start.y + way.y * hit.time, start.z + way.z * hit.time };
            return found();
        }

        // 8244D390, 8244D200: whether a box and an upright cylinder share a place.
        bool CylinderOverlaps(ScriptMachine& m, ScriptObject& component, const Vector& centre, const Vector& extent, LineHit* hit)
        {
            ScriptObject* owner = Field<ScriptObject*>(m, component, u"Owner");
            if (!owner)
                return false;
            const Vector c = Origin(m, component);
            const float z = c.z - centre.z, height = extent.z + Field<float>(m, component, u"CollisionHeight"), radius = Field<float>(m, component, u"CollisionRadius");
            if (z * z >= height * height)
                return false;
            const auto beyond = [](float at, float low, float high) { return at < low ? at - low : at > high ? at - high : 0.0f; };
            const float x = beyond(c.x, centre.x - extent.x, extent.x + centre.x), y = beyond(c.y, centre.y - extent.y, extent.y + centre.y);
            const bool in_x = !(c.x < centre.x - extent.x) && !(c.x > extent.x + centre.x), in_y = !(c.y < centre.y - extent.y) && !(c.y > extent.y + centre.y);
            float depth = 0x1.ff933cp127f;
            Vector out;
            if (in_x && in_y) // the axis is in the box: the nearest side
            {
                const auto side = [&](float far, const Vector& way) {
                    if (far < depth)
                    {
                        depth = far;
                        out = way;
                    }
                };
                side(extent.x + centre.x - c.x, { 1.0f, 0.0f, 0.0f });
                side(c.x - (centre.x - extent.x), { -1.0f, 0.0f, 0.0f });
                side(extent.y + centre.y - c.y, { 0.0f, 1.0f, 0.0f });
                side(c.y - (centre.y - extent.y), { 0.0f, -1.0f, 0.0f });
                depth += radius;
            }
            else
            {
                const float far = std::sqrt(MulAdd(y, y, x * x)), scale = 1.0f / far;
                if (far > radius)
                    return false;
                depth = radius - far;
                out = { scale * x, scale * y, 0.0f };
            }
            if (!hit)
                return true;
            hit->actor = owner;
            hit->component = &component;
            const Vector from{ centre.x - c.x, centre.y - c.y, centre.z - c.z };
            const float squared = MulAdd(from.x, from.x, MulAdd(from.z, from.z, from.y * from.y));
            float up = from.z;
            if (squared != 1.0f)
                up = squared < kSmall ? 0.0f : float(1.0 / std::sqrt(double(squared))) * from.z;
            if (up < -0.5f)
            {
                hit->normal = { 0.0f, 0.0f, -1.0f };
                hit->location = { centre.x, centre.y, centre.z + (-from.z - height) };
            }
            else if (up > 0.5f)
            {
                hit->normal = { 0.0f, 0.0f, 1.0f };
                hit->location = { centre.x, centre.y, centre.z - (from.z - height) };
            }
            else
            {
                hit->normal = out;
                hit->location = { centre.x - out.x * depth, centre.y - out.y * depth, centre.z - out.z * depth };
            }
            return true;
        }

        // 8244A048: a component's scale, and its matrix without it
        Vector TakeOwnScale(ScriptMachine& m, ScriptObject& component, Matrix& world)
        {
            const float all = Field<float>(m, component, u"Scale");
            const Vector each = Field<Vector>(m, component, u"Scale3D");
            Vector scale{ each.x * all, each.y * all, each.z * all };
            if (ScriptObject* owner = Field<ScriptObject*>(m, component, u"Owner"); owner && !Field<bool>(m, component, u"AbsoluteScale"))
            {
                const float draw = Field<float>(m, *owner, u"DrawScale");
                const Vector draw3 = Field<Vector>(m, *owner, u"DrawScale3D");
                scale = { scale.x * (draw3.x * draw), scale.y * (draw3.y * draw), scale.z * (draw3.z * draw) };
            }
            constexpr float kNone = 0x1.a36e2ep-14f; // 0.0001
            world = {};
            if (std::fabs(scale.x) < kNone && std::fabs(scale.y) < kNone && std::fabs(scale.z) < kNone)
            {
                for (size_t i = 0; i < 4; i++)
                    world.m[i][i] = 1.0f;
                return scale;
            }
            world = Field<Matrix>(m, component, u"LocalToWorld");
            const float by[3] = { 1.0f / scale.x, 1.0f / scale.y, 1.0f / scale.z };
            for (size_t row = 0; row < 3; row++)
                for (size_t i = 0; i < 3; i++)
                    world.m[row][i] *= by[row];
            return scale;
        }

        // 8251A020
        bool BrushLine(ScriptMachine& m, ScriptObject& component, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags, LineHit& hit)
        {
            if ((flags & kTraceComplex) != 0 && !Field<bool>(m, component, u"bBlockComplexCollisionTrace"))
                return false;
            Matrix world;
            const Vector scale = TakeOwnScale(m, component, world);
            ShapeHit met;
            if (!BodiesOnLine(m, Inside(m, component, u"BrushAggGeom"), world, scale, start, end, extent, (flags & kTraceStopAtAnyHit) != 0, met))
                return false;
            const Vector way{ end.x - start.x, end.y - start.y, end.z - start.z };
            const float a_little = 1.0f / std::sqrt(MulAdd(way.x, way.x, MulAdd(way.y, way.y, way.z * way.z)));
            hit = {};
            hit.time = Limited((flags & kTraceExactTime) != 0 ? met.time : met.time - (a_little * 0.1f > 0.1f ? a_little * 0.1f : a_little > 0.1f ? 0.1f : a_little));
            hit.normal = met.normal;
            hit.inside = met.inside;
            hit.location = { way.x * hit.time + start.x, way.y * hit.time + start.y, way.z * hit.time + start.z };
            hit.actor = Field<ScriptObject*>(m, component, u"Owner");
            hit.component = &component;
            hit.phys_material = Field<ScriptObject*>(m, component, u"PhysMaterialOverride");
            return true;
        }

        // 8251A1D0
        bool BrushOverlaps(ScriptMachine& m, ScriptObject& component, const Vector& centre, const Vector& extent, uint32_t flags, LineHit* hit)
        {
            if ((flags & kTraceComplex) != 0)
                return false;
            Matrix world;
            const Vector scale = TakeOwnScale(m, component, world);
            LineHit met;
            if (!BodiesInBox(m, Inside(m, component, u"BrushAggGeom"), world, scale, centre, extent, met.location, met.normal))
                return false;
            met.component = &component;
            met.actor = Field<ScriptObject*>(m, component, u"Owner");
            met.phys_material = Field<ScriptObject*>(m, component, u"PhysMaterialOverride");
            if (hit)
                *hit = met;
            return true;
        }

        // 82745870: the material of one of a mesh's parts
        ScriptObject* MaterialOf(ScriptMachine& m, const MeshShape& shape, ScriptObject& component, int32_t number)
        {
            const ScriptArray own = Field<ScriptArray>(m, component, u"Materials");
            if (number < own.count)
                if (ScriptObject* material = reinterpret_cast<ScriptObject**>(own.data)[number])
                    return material;
            for (const MeshPart& part : shape.parts)
                if (part.number == number)
                    return part.material;
            return nullptr;
        }

        const MeshShape* MeshOf(ScriptMachine& m, const EngineState& state, ScriptObject& component)
        {
            const ScriptObject* mesh = Field<ScriptObject*>(m, component, u"StaticMesh");
            if (!mesh)
                return nullptr;
            const auto it = state.meshes.find(mesh);
            if (it == state.meshes.end())
                throw NotWritten("the shape of a mesh");
            return &it->second;
        }

        // 82755AA0: a texture may tell what a triangle is made of from place to place
        void RefuseMask(ScriptMachine& m, ScriptObject* material)
        {
            for (ScriptObject* o = material; o; o = Is(m, *o, u"Engine.MaterialInstance") ? Field<ScriptObject*>(m, *o, u"Parent") : nullptr)
                if (Field<ScriptObject*>(m, *o, u"PhysMaterialMask"))
                    throw NotWritten("a texture that tells what a mesh is made of");
        }

        // 82747218; 825B9660 for a mesh that can shatter
        bool MeshLine(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags, LineHit& hit)
        {
            const MeshShape* shape = MeshOf(m, state, component);
            if (!shape)
                return false;
            ScriptObject* owner = Field<ScriptObject*>(m, component, u"Owner");
            const bool any = (flags & kTraceStopAtAnyHit) != 0, exact = (flags & kTraceExactTime) != 0;
            const Vector way{ end.x - start.x, end.y - start.y, end.z - start.z };
            const float length = std::sqrt(MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)));
            Matrix world = Field<Matrix>(m, component, u"LocalToWorld");
            hit.time = 1.0f;
            ShapeHit met;
            const bool simple = (IsZero(extent) ? shape->simple_for_lines : shape->simple_for_boxes) && owner && (flags & (kTraceShadowCast | kTraceComplex)) == 0;
            if (simple)
            {
                if (!shape->has_simple)
                    return false;
                if (!shape->bodies)
                    throw NotWritten("simple bodies that are not loaded");
                const Vector scale = TakeScale(world);
                if (!(std::fabs(scale.z * scale.y * scale.x) > 0x1.a36e2eb1c432dp-14) || !BodiesOnLine(m, Inside(m, *shape->bodies, u"AggGeom"), world, scale, start, end, extent, any, met)) // 0.0001
                    return false;
                const float a_little = 1.0f / length;
                const float time = Limited(exact ? met.time : met.time - (a_little * 0.1f > 0.1f ? a_little * 0.1f : a_little > 0.1f ? 0.1f : a_little));
                if (!(time < hit.time))
                    return true;
                hit = {};
                hit.time = time;
                hit.normal = met.normal;
                hit.phys_material = Field<ScriptObject*>(m, *shape->bodies, u"PhysMaterial");
                hit.inside = met.inside;
            }
            else
            {
                if (shape->nodes.empty() || !TrianglesOnLine(*shape, world, Field<float>(m, component, u"LocalToWorldDeterminant"), start, end, extent, any, met, PiecesThere(m, component)))
                    return false;
                if (met.time < hit.time)
                {
                    hit = {};
                    hit.time = met.time;
                    hit.normal = met.normal;
                    const int32_t pieces = std::max(int32_t(shape->pieces.size()), 1);
                    hit.item = met.material % pieces;
                    hit.material = MaterialOf(m, *shape, component, met.material / pieces);
                    RefuseMask(m, hit.material);
                }
                const float a_tenth = 0.1f / length, four = 4.0f / length;
                hit.time = Limited(exact ? hit.time : hit.time - (a_tenth > 0.1f ? a_tenth : four > 0.1f ? 0.1f : four));
            }
            hit.location = { way.x * hit.time + start.x, way.y * hit.time + start.y, way.z * hit.time + start.z };
            hit.actor = owner;
            hit.component = &component;
            return true;
        }

        // 82747B48, 825B9BE0
        bool MeshOverlaps(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& centre, const Vector& extent, uint32_t flags, LineHit* hit)
        {
            const MeshShape* shape = MeshOf(m, state, component);
            if (!shape)
                return false;
            Matrix world = Field<Matrix>(m, component, u"LocalToWorld");
            LineHit met;
            if ((IsZero(extent) ? shape->simple_for_lines : shape->simple_for_boxes) && (flags & kTraceComplex) == 0)
            {
                if (!shape->has_simple)
                    return false;
                if (!shape->bodies)
                    throw NotWritten("simple bodies that are not loaded");
                const Vector scale = TakeScale(world);
                if (!BodiesInBox(m, Inside(m, *shape->bodies, u"AggGeom"), world, scale, centre, extent, met.location, met.normal))
                    return false;
                met.phys_material = Field<ScriptObject*>(m, *shape->bodies, u"PhysMaterial");
            }
            else
            {
                int32_t material = 0;
                if (shape->nodes.empty() || !TrianglesInBox(*shape, world, Field<float>(m, component, u"LocalToWorldDeterminant"), centre, extent, met.location, met.normal, material, PiecesThere(m, component)))
                    return false;
                met.time = std::numeric_limits<float>::max(); // left from the search
                const int32_t pieces = std::max(int32_t(shape->pieces.size()), 1);
                met.item = material % pieces;
                met.material = MaterialOf(m, *shape, component, material / pieces);
                RefuseMask(m, met.material);
            }
            met.actor = Field<ScriptObject*>(m, component, u"Owner");
            met.component = &component;
            if (hit)
                *hit = met;
            return true;
        }

        // The kinds of components that something can run into.
        const GroundPart& GroundOf(const EngineState& state, const ScriptObject& component)
        {
            const auto part = state.ground_parts.find(&component);
            if (part == state.ground_parts.end())
                throw NotWritten("ground that is not loaded");
            return part->second;
        }

        // 82917E30. Ground without a tree of boxes is met by nothing while the game is played.
        bool GroundLine(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags, LineHit& hit)
        {
            const GroundPart& part = GroundOf(state, component);
            if (part.nodes.empty() && IsZero(extent) && !state.playing)
                throw NotWritten("ground without its tree of boxes in the editor");
            ShapeHit met;
            if (!GroundOnLine(part, start, end, extent, (flags & kTraceStopAtAnyHit) != 0, met))
                return false;
            const Vector way{ end.x - start.x, end.y - start.y, end.z - start.z };
            const float length = std::sqrt(MulAdd(way.y, way.y, MulAdd(way.x, way.x, way.z * way.z)));
            const float a_tenth = 0.1f / length, four = 4.0f / length;
            hit = {};
            hit.time = Limited((flags & kTraceExactTime) != 0 ? met.time : met.time - (a_tenth > 0.1f ? a_tenth : four > 0.1f ? 0.1f : four));
            hit.normal = met.normal;
            hit.location = { way.x * hit.time + start.x, way.y * hit.time + start.y, way.z * hit.time + start.z };
            hit.actor = Field<ScriptObject*>(m, component, u"Owner");
            hit.component = &component;
            if ((flags & kTraceMaterial) != 0)
            {
                const Matrix own = Field<Matrix>(m, component, u"LocalToWorld").Inverse();
                const auto along = [&](size_t k) { return MulAdd(own.m[1][k], hit.location.y, MulAdd(own.m[0][k], hit.location.x, own.m[2][k] * hit.location.z)) + own.m[3][k]; };
                if (const Ground::Layer* layer = LayerAt(part, { along(0), along(1), along(2) }); layer && layer->material)
                    if (ScriptObject* material = Field<ScriptObject*>(m, *layer->material, u"Material"))
                    {
                        hit.material = material;
                        hit.phys_material = Is(m, *material, u"Engine.Material") ? Field<ScriptObject*>(m, *material, u"PhysMaterial") : nullptr; // 8241A528
                    }
            }
            return true;
        }

        bool GroundOverlaps(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& centre, const Vector& extent, LineHit* hit)
        {
            LineHit met;
            if (!GroundInBox(GroundOf(state, component), centre, extent, met.location, met.normal))
                return false;
            met.time = std::numeric_limits<float>::max(); // left from the search
            met.actor = Field<ScriptObject*>(m, component, u"Owner");
            met.component = &component;
            if (hit)
                *hit = met;
            return true;
        }

        // What a mesh with bones is hung with: a few bodies on some of its bones (an Engine.PhysicsAsset). `check` answers whether that is enough.
        template <typename Check>
        void EachBody(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Check& check)
        {
            ScriptObject *asset = Field<ScriptObject*>(m, component, u"PhysicsAsset"), *mesh = Field<ScriptObject*>(m, component, u"SkeletalMesh");
            if (!asset || !mesh)
                return;
            const ScriptArray& bodies = Field<ScriptArray>(m, *asset, u"BodySetup");
            for (int32_t i = 0; i < bodies.count; i++)
            {
                ScriptObject& body = *reinterpret_cast<ScriptObject**>(bodies.data)[i];
                const ScriptName name = Field<ScriptName>(m, body, u"BoneName");
                const int32_t bone = BoneNamed(state, mesh, name);
                if (bone < 0)
                    continue;
                Matrix world = BoneInWorld(m, component, bone);
                const auto& a = world.m;
                const float x = MulSub(a[2][2], a[0][1], a[2][1] * a[0][2]), y = MulSub(a[2][2], a[1][1], a[2][1] * a[1][2]), z = MulSub(a[0][1], a[1][2], a[0][2] * a[1][1]);
                if (!(std::fabs(MulAdd(z, a[2][0], MulSub(y, a[0][0], x * a[1][0]))) > 0x1.a36e2eb1c432dp-14)) // 0.0001
                    continue;
                world.NormalizeAxes();
                if (check(i, body, name, world))
                    return;
            }
        }

        Vector ScaleOf(ScriptMachine& m, ScriptObject& component)
        {
            const float all = Field<float>(m, component, u"Scale");
            const Vector each = Field<Vector>(m, component, u"Scale3D");
            Vector scale{ each.x * all, each.y * all, each.z * all };
            if (ScriptObject* owner = Field<ScriptObject*>(m, component, u"Owner"))
            {
                const float draw = Field<float>(m, *owner, u"DrawScale");
                const Vector draw3 = Field<Vector>(m, *owner, u"DrawScale3D");
                scale = { draw3.x * draw * scale.x, draw3.y * draw * scale.y, draw3.z * draw * scale.z };
            }
            return scale;
        }

        void RefuseCloth(ScriptMachine& m, ScriptObject& component)
        {
            ScriptObject* const mesh = Field<uint32_t>(m, component, u"ClothSim") ? Field<ScriptObject*>(m, component, u"SkeletalMesh") : nullptr;
            if ((mesh && Field<bool>(m, *mesh, u"bEnableClothLineChecks")) || Field<uint32_t>(m, component, u"SoftBodySim"))
                throw NotWritten("cloth in the way");
        }

        // 8277C378: what one of the solid bodies of a mesh is made of
        ScriptObject* MadeOfBody(ScriptMachine& m, const EngineState& state, ScriptObject& instance, int32_t number)
        {
            ScriptObject& body = *reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, instance, u"Bodies").data)[number];
            ScriptObject* of = Field<ScriptObject*>(m, body, u"OwnerComponent");
            if (ScriptObject* own = Field<ScriptObject*>(m, body, u"PhysMaterialOverride"))
                return own;
            if (of)
                if (ScriptObject* own = Field<ScriptObject*>(m, *of, u"PhysMaterialOverride"))
                    return own;
            if (ScriptObject* asset = of ? Field<ScriptObject*>(m, *of, u"PhysicsAsset") : nullptr)
                if (ScriptObject* own = Field<ScriptObject*>(m, *reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, *asset, u"BodySetup").data)[Field<int32_t>(m, body, u"BodyIndex")], u"PhysMaterial"))
                    return own;
            return Field<ScriptObject*>(m, *state.engine, u"DefaultPhysMaterial");
        }

        // 8272C2E0, 827795E8
        bool BonesLine(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags, LineHit& hit)
        {
            ScriptObject* mesh = Field<ScriptObject*>(m, component, u"SkeletalMesh");
            if (!mesh)
                return false;
            if (Field<bool>(m, component, u"bEnableLineCheckWithBounds"))
                throw NotWritten("a line through the bounds of a mesh with bones");
            const bool thin = IsZero(extent);
            if (!Field<bool>(m, *mesh, thin ? u"bUseSimpleLineCollision" : u"bUseSimpleBoxCollision") ||
                ((flags & kTraceComplex) != 0 && Field<ScriptArray>(m, *mesh, u"PerPolyCollisionBones").count > 0))
                throw NotWritten("a line through the triangles of a mesh with bones");
            RefuseCloth(m, component);
            const Vector scale = ScaleOf(m, component);
            constexpr float kSame = 0x1.a36e2ep-14f; // 0.0001
            if (!(std::fabs(scale.x - scale.y) < kSame) || !(std::fabs(scale.y - scale.z) < kSame))
                return false;
            LineHit first;
            EachBody(m, state, component, [&](int32_t i, ScriptObject& body, const ScriptName& bone, const Matrix& world) {
                ShapeHit met;
                if (!Field<bool>(m, body, thin ? u"bBlockZeroExtent" : u"bBlockNonZeroExtent") ||
                    !BodiesOnLine(m, Inside(m, body, u"AggGeom"), world, scale, start, end, extent, false, met) || !(met.time < first.time))
                    return false;
                first = {};
                first.location = met.place;
                first.normal = met.normal;
                first.time = met.time;
                first.inside = met.inside;
                first.item = i;
                first.bone = bone;
                if (ScriptObject* instance = Field<ScriptObject*>(m, component, u"PhysicsAssetInstance"))
                    first.phys_material = MadeOfBody(m, state, *instance, i);
                else if (first.phys_material = Field<ScriptObject*>(m, component, u"PhysMaterialOverride"); !first.phys_material)
                    first.phys_material = Field<ScriptObject*>(m, body, u"PhysMaterial");
                return false;
            });
            if (!(first.time < 1.0f))
                return false;
            hit = first;
            hit.component = &component;
            hit.actor = Field<ScriptObject*>(m, component, u"Owner");
            if (thin)
                return true;
            const Vector way{ end.x - start.x, end.y - start.y, end.z - start.z };
            if ((flags & kTraceExactTime) == 0)
            {
                const float length = std::sqrt(MulAdd(way.y, way.y, MulAdd(way.x, way.x, way.z * way.z)));
                const float a_tenth = 0.1f / length, four = 4.0f / length;
                hit.time = Limited(hit.time - (a_tenth > 0.1f ? a_tenth : four > 0.1f ? 0.1f : four));
            }
            hit.location = { way.x * hit.time + start.x, way.y * hit.time + start.y, way.z * hit.time + start.z };
            return true;
        }

        // 8272CEF0, 82779D98
        bool BonesOverlap(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& centre, const Vector& extent, LineHit* hit)
        {
            const Vector scale = ScaleOf(m, component);
            LineHit met;
            EachBody(m, state, component, [&](int32_t i, ScriptObject& body, const ScriptName& bone, const Matrix& world) {
                if (!Field<bool>(m, body, u"bBlockNonZeroExtent") || !BodiesInBox(m, Inside(m, body, u"AggGeom"), world, scale, centre, extent, met.location, met.normal))
                    return false;
                met.time = 0.0f;
                met.item = i;
                met.bone = bone;
                met.phys_material = Field<ScriptObject*>(m, body, u"PhysMaterial");
                met.component = &component;
                met.actor = Field<ScriptObject*>(m, component, u"Owner");
                return true;
            });
            if (!met.component)
            {
                RefuseCloth(m, component);
                return false;
            }
            if (hit)
                *hit = met;
            return true;
        }

        enum class Shape
        {
            Nothing,
            Cylinder,
            Mesh,
            Brush,
            Ground,
            Bones,
            Water,
            Other,
        };
        Shape ShapeOf(ScriptMachine& m, ScriptObject& component)
        {
            if (Is(m, component, u"Engine.CylinderComponent"))
                return Shape::Cylinder;
            if (Is(m, component, u"Engine.BrushComponent"))
                return Shape::Brush;
            if (Is(m, component, u"Engine.TerrainComponent"))
                return Shape::Ground;
            if (Is(m, component, u"Engine.SkeletalMeshComponent"))
                return Shape::Bones;
            if (Is(m, component, u"Engine.FluidSurfaceComponent"))
                return Shape::Water;
            for (const char16_t* own : { u"Engine.FracturedSkinnedMeshComponent", u"Engine.InstancedStaticMeshComponent",
                                         u"Engine.ModelComponent", u"Engine.LandscapeHeightfieldCollisionComponent", u"Engine.ApexStaticDestructibleComponent" })
                if (Is(m, component, own))
                    return Shape::Other;
            return Is(m, component, u"Engine.StaticMeshComponent") ? Shape::Mesh : Shape::Nothing;
        }

        std::string KindName(ScriptMachine& m, ScriptObject& component)
        {
            const std::u16string name = m.Program().Name(m.Use(&component)->type->id);
            return std::string(name.begin(), name.end());
        }

        // Function 340 of a material: 82409068, 82415B10
        ScriptObject* MadeOf(ScriptMachine& m, ScriptObject* material)
        {
            for (size_t i = 0; material; i++)
            {
                if (i == 100) // it is its own parent
                    throw NotWritten("a material in a ring");
                if (ScriptObject* own = Field<ScriptObject*>(m, *material, u"PhysMaterial"))
                    return own;
                material = Is(m, *material, u"Engine.MaterialInstance") ? Field<ScriptObject*>(m, *material, u"Parent") : nullptr;
            }
            return nullptr;
        }

        // The surface of water, a flat piece: where it is, and what bounds it.
        struct Plane
        {
            Vector normal;
            float at = 0;
        };
        struct WaterSurface
        {
            Matrix from_world;
            Vector half;
            Plane top;
            std::array<Plane, 4> sides;
        };
        WaterSurface SurfaceOf(ScriptMachine& m, ScriptObject& water) // 828F07C0, 828EEFA0
        {
            constexpr float kLeast = 0x1.5798eep-27f; // 1e-8
            const Matrix& at = Field<Matrix>(m, water, u"LocalToWorld");
            WaterSurface r{ at.Inverse(), { Field<float>(m, water, u"FluidWidth") * 0.5f, Field<float>(m, water, u"FluidHeight") * 0.5f, 10.0f }, {}, {} };
            const auto corner = [&](float x, float y) {
                const auto along = [&](size_t k) { return MulAdd(at.m[1][k], y, MulAdd(at.m[2][k], 0.0f, at.m[3][k])) + at.m[0][k] * x; };
                const auto other = [&](size_t k) { return (MulAdd(at.m[0][k], x, at.m[2][k] * 0.0f) + at.m[3][k]) + at.m[1][k] * y; };
                return Vector{ along(0), other(1), other(2) };
            };
            const std::array<Vector, 4> corners{ corner(-r.half.x, -r.half.y), corner(r.half.x, -r.half.y), corner(r.half.x, r.half.y), corner(-r.half.x, r.half.y) };
            const auto between = [](const Vector& to, const Vector& from) { return Vector{ to.x - from.x, to.y - from.y, to.z - from.z }; };
            {
                const Vector b = between(corners[1], corners[0]), c = between(corners[2], corners[0]); // 82343B80
                Vector n{ MulSub(b.y, c.z, b.z * c.y), MulSub(b.z, c.x, b.x * c.z), MulSub(b.x, c.y, b.y * c.x) };
                if (const float squared = MulAdd(n.x, n.x, MulAdd(n.z, n.z, n.y * n.y)); squared < kLeast)
                    n = {};
                else if (squared != 1.0f)
                {
                    const float by = float(1.0 / std::sqrt(double(squared)));
                    n = { by * n.x, by * n.y, by * n.z };
                }
                r.top = { n, MulAdd(n.x, corners[0].x, MulAdd(n.y, corners[0].y, n.z * corners[0].z)) };
            }
            for (size_t i = 0; i < 4; i++)
            {
                const Vector &n = r.top.normal, &on = corners[i], way = between(corners[(i + 1) % 4], on);
                const Vector out{ MulSub(n.z, way.y, n.y * way.z), MulSub(n.x, way.z, n.z * way.x), MulSub(n.y, way.x, n.x * way.y) };
                const float by = float(1.0 / std::sqrt(double(MulAdd(out.x, out.x, MulAdd(out.z, out.z, out.y * out.y)))));
                const Vector side{ out.x * by, out.y * by, out.z * by };
                r.sides[i] = { side, i < 2 ? MulAdd(side.y, on.y, MulAdd(side.x, on.x, side.z * on.z)) : MulAdd(side.x, on.x, MulAdd(side.z, on.z, side.y * on.y)) };
            }
            return r;
        }
        void HitWater(ScriptMachine& m, const EngineState& state, ScriptObject& water, LineHit& hit)
        {
            hit.actor = Field<ScriptObject*>(m, water, u"Owner");
            hit.component = &water;
            hit.phys_material = Field<ScriptObject*>(m, water, u"PhysMaterialOverride");
            if (hit.phys_material)
                return;
            ScriptObject* material = Field<ScriptObject*>(m, water, u"FluidMaterial");
            if (!material && state.engine)
                material = Field<ScriptObject*>(m, *state.engine, u"DefaultMaterial");
            hit.phys_material = MadeOf(m, material);
        }
        // 8234FBF0: around a box, in the water's own space
        struct Corners
        {
            Vector low, high;
        };
        Corners InWater(const Matrix& at, const Vector& low, const Vector& high)
        {
            Vector least, most;
            for (size_t i = 0; i < 8; i++)
            {
                const Vector p{ i & 4 ? high.x : low.x, i & 2 ? high.y : low.y, i & 1 ? high.z : low.z };
                const auto along = [&](size_t k) { return ((p.x * at.m[0][k] + p.y * at.m[1][k]) + p.z * at.m[2][k]) + at.m[3][k]; };
                const Vector c{ along(0), along(1), along(2) };
                least = i ? Vector{ std::fmin(least.x, c.x), std::fmin(least.y, c.y), std::fmin(least.z, c.z) } : c;
                most = i ? Vector{ std::fmax(most.x, c.x), std::fmax(most.y, c.y), std::fmax(most.z, c.z) } : c;
            }
            return { least, most };
        }

        // 828F2070, 828EE900
        bool WaterLine(ScriptMachine& m, const EngineState& state, ScriptObject& water, const Vector& start, const Vector& end, const Vector& extent, LineHit& hit)
        {
            const WaterSurface surface = SurfaceOf(m, water);
            const Vector way{ end.x - start.x, end.y - start.y, end.z - start.z }, &n = surface.top.normal;
            float time;
            if (extent.x == 0.0f && extent.y == 0.0f && extent.z == 0.0f)
            {
                const float along = MulAdd(n.x, way.x, MulAdd(way.z, n.z, way.y * n.y));
                if (std::fabs(double(along)) < 0.0001)
                    return false;
                const Vector to{ n.x * surface.top.at - start.x, n.y * surface.top.at - start.y, n.z * surface.top.at - start.z };
                time = MulAdd(n.x, to.x, MulAdd(n.z, to.z, n.y * to.y)) / along;
                if (time < 0.0f || time > 1.0f)
                    return false;
                hit.location = { start.x + way.x * time, start.y + way.y * time, start.z + way.z * time };
                for (const Plane& side : surface.sides)
                    if (MulAdd(hit.location.x, side.normal.x, MulAdd(side.normal.z, hit.location.z, side.normal.y * hit.location.y)) - side.at > 0.0f)
                        return false;
            }
            else
            {
                const Matrix& in = surface.from_world;
                const auto inside = [&](const Vector& p) {
                    const auto along = [&](size_t k) { return MulAdd(p.x, in.m[0][k], MulAdd(p.y, in.m[1][k], p.z * in.m[2][k])) + in.m[3][k]; };
                    return Vector{ along(0), along(1), along(2) };
                };
                const Corners moving = InWater(in, { -extent.x, -extent.y, -extent.z }, extent);
                const Vector size{ (moving.high.x - moving.low.x) * 0.5f, (moving.high.y - moving.low.y) * 0.5f, (moving.high.z - moving.low.z) * 0.5f };
                ShapeHit met;
                if (!LineThroughBox({ surface.half.x + size.x, surface.half.y + size.y, surface.half.z + size.z }, inside(start), inside(end), met))
                    return false;
                time = met.time;
                hit.location = { start.x + way.x * time, start.y + way.y * time, start.z + way.z * time };
            }
            hit.time = time;
            hit.normal = n;
            HitWater(m, state, water, hit);
            return true;
        }
        // 828F2110, 828EED88
        bool WaterOverlaps(ScriptMachine& m, const EngineState& state, ScriptObject& water, const Vector& centre, const Vector& extent, LineHit* hit)
        {
            const WaterSurface surface = SurfaceOf(m, water);
            const Corners in = InWater(surface.from_world, { centre.x - extent.x, centre.y - extent.y, centre.z - extent.z }, { centre.x + extent.x, centre.y + extent.y, centre.z + extent.z });
            const Vector &low = in.low, &high = in.high, &half = surface.half; // 82403400
            if (low.x > half.x || -half.x > high.x || low.y > half.y || -half.y > high.y || low.z > half.z || -half.z > high.z)
                return false;
            if (!hit)
                return true;
            const Vector& n = surface.top.normal;
            const float below = 20.0f - (MulAdd(n.x, centre.x, MulAdd(n.y, centre.y, n.z * centre.z)) - surface.top.at), out = below >= 0.0f ? below : 0.0f;
            hit->normal = n;
            hit->location = { centre.x + out * n.x, centre.y + out * n.y, centre.z + out * n.z };
            HitWater(m, state, water, *hit);
            return true;
        }

        // Function 328 of a material, 82408AA8, 82415510: the one that it was made from
        ScriptObject* MasterOf(ScriptMachine& m, const EngineState& state, ScriptObject* material)
        {
            for (size_t i = 0; material && Is(m, *material, u"Engine.MaterialInstance"); i++)
                material = i < 100 ? Field<ScriptObject*>(m, *material, u"Parent") : nullptr;
            return material ? material : state.engine ? Field<ScriptObject*>(m, *state.engine, u"DefaultMaterial") : nullptr;
        }

        // 827AA320
        ScriptObject* PhysMaterial(ScriptMachine& m, const EngineState& state, const LineHit& hit)
        {
            if (hit.component)
                if (ScriptObject* own = Field<ScriptObject*>(m, *hit.component, u"PhysMaterialOverride"))
                    return own;
            if (hit.phys_material)
                return hit.phys_material;
            if (hit.material)
                return MadeOf(m, hit.material);
            if (hit.component && Is(m, *hit.component, u"Engine.MeshComponent"))
            {
                if (Is(m, *hit.component, u"Engine.SkeletalMeshComponent")) // functions 512 and 632: 82709600, 82709620
                {
                    for (int32_t i = 0; i < MaterialCount(m, *hit.component); i++)
                        if (ScriptObject* material = Native::MaterialOf(m, *hit.component, i))
                            if (ScriptObject* made_of = MadeOf(m, material))
                                return made_of;
                }
                else if (!Is(m, *hit.component, u"Engine.StaticMeshComponent")) // 82745830 and 82745858 for all kinds of these
                    throw NotWritten("what a special mesh is made of");
                else if (const MeshShape* shape = MeshOf(m, state, *hit.component))
                    for (int32_t i = 0; i < int32_t(shape->parts.size()); i++)
                        if (ScriptObject* material = MaterialOf(m, *shape, *hit.component, i))
                            if (ScriptObject* made_of = MadeOf(m, material))
                                return made_of;
            }
            return state.engine ? Field<ScriptObject*>(m, *state.engine, u"DefaultPhysMaterial") : nullptr;
        }

        void TellHit(NativeCall& call, const EngineState& state, const LineHit& hit, size_t location, size_t normal, size_t info)
        {
            ScriptMachine& m = call.machine;
            call.Get<Vector>(location) = hit.location;
            call.Get<Vector>(normal) = hit.normal;
            if (!call.Given(info))
                return;
            const Members out(m, *call.function.parameters[info]->structure, call.Place(info));
            out.Get<ScriptObject*>(u"PhysMaterial") = PhysMaterial(m, state, hit);
            out.Get<ScriptObject*>(u"Material") = hit.material ? MasterOf(m, state, hit.material) : nullptr;
            out.Get<int32_t>(u"Item") = hit.item;
            out.Get<int32_t>(u"LevelIndex") = hit.level;
            out.Get<ScriptName>(u"BoneName") = hit.bone;
            out.Get<ScriptObject*>(u"HitComponent") = hit.component;
        }
    }

    bool ActorLine(ScriptMachine& m, const EngineState& state, ScriptObject& actor, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags, LineHit& hit)
    {
        const ScriptArray& components = Field<ScriptArray>(m, actor, u"Components");
        if (Is(m, actor, u"Engine.Terrain")) // 829190D0: all of them, and all of its ground; the last that it meets counts
        {
            bool met = false;
            const auto look = [&](ScriptObject* c) {
                if (c && ComponentLine(m, state, *c, start, end, extent, flags, hit))
                    met = true;
            };
            for (int32_t i = 0; i < components.count; i++)
                if (ScriptObject* const c = m.Use(reinterpret_cast<ScriptObject**>(components.data)[i]); c && Is(m, *c, u"Engine.PrimitiveComponent"))
                    look(c);
            const ScriptArray& ground = Field<ScriptArray>(m, actor, u"TerrainComponents");
            for (int32_t i = 0; i < ground.count; i++)
                look(m.Use(reinterpret_cast<ScriptObject**>(ground.data)[i]));
            return met;
        }
        for (int32_t i = 0; i < components.count; i++)
            if (ScriptObject* const c = reinterpret_cast<ScriptObject**>(components.data)[i]; c && Is(m, *m.Use(c), u"Engine.PrimitiveComponent") && Field<bool>(m, *c, u"CollideActors"))
                if (ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, *c, u"Owner")); (!owner || Field<bool>(m, *owner, u"bCollideActors")) && ComponentLine(m, state, *c, start, end, extent, flags, hit))
                    return true;
        return false;
    }

    ScriptObject* MaterialOfMesh(ScriptMachine& m, const EngineState& state, ScriptObject& component, int32_t part)
    {
        const MeshShape* const shape = MeshOf(m, state, component);
        return shape ? m.Use(MaterialOf(m, *shape, component, part)) : nullptr;
    }

    bool ComponentLine(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags, LineHit& hit)
    {
        switch (ShapeOf(m, component))
        {
        case Shape::Cylinder:
            if ((flags & kTraceMapCylinders) == 0 && Is(m, component, u"SHGame.MapCylinderComponent")) // 82C6F640
                return false;
            return CylinderLine(m, component, start, end, extent, flags, hit);
        case Shape::Brush: return BrushLine(m, component, start, end, extent, flags, hit);
        case Shape::Mesh: return MeshLine(m, state, component, start, end, extent, flags, hit);
        case Shape::Ground: return GroundLine(m, state, component, start, end, extent, flags, hit);
        case Shape::Bones:
            if (const DefinitionId id = m.Program().Find(u"SHGame.SmashableSkelMeshComponent"); id && m.Program().IsA(m.Use(&component)->type->id, id)) // 82BA4CB0
                throw NotWritten("a line through something that can be smashed");
            return BonesLine(m, state, component, start, end, extent, flags, hit);
        case Shape::Water: return WaterLine(m, state, component, start, end, extent, hit);
        case Shape::Other: throw NotWritten("a line through a special component: " + KindName(m, component));
        default: return false; // 82A84CA8
        }
    }

    bool ComponentOverlaps(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& centre, const Vector& extent, uint32_t flags, LineHit* hit)
    {
        switch (ShapeOf(m, component))
        {
        case Shape::Cylinder: return CylinderOverlaps(m, component, centre, extent, hit);
        case Shape::Brush: return BrushOverlaps(m, component, centre, extent, flags, hit);
        case Shape::Mesh: return MeshOverlaps(m, state, component, centre, extent, flags, hit);
        case Shape::Ground: return GroundOverlaps(m, state, component, centre, extent, hit);
        case Shape::Bones: return BonesOverlap(m, state, component, centre, extent, hit);
        case Shape::Water: return WaterOverlaps(m, state, component, centre, extent, hit);
        case Shape::Other: throw NotWritten("a place in a special component: " + KindName(m, component));
        default: return false;
        }
    }

    namespace
    {
        // The first half of 825FB420: a level's own walls. What lies behind them is not looked at: `end` comes nearer, and `share` is how much is left.
        std::optional<LineHit> MeetsLevel(ScriptMachine& m, const EngineState& state, const Vector& start, Vector& end, const Vector& extent, uint32_t flags, float& share)
        {
            auto hit = (flags & kTraceLevel) != 0 ? LineThroughLevels(m, state, start, end, extent, flags) : std::nullopt;
            if (!hit)
                return {};
            const float x = hit->location.x - start.x, y = hit->location.y - start.y, z = hit->location.z - start.z;
            const float far = float(std::sqrt(MulAdd(x, x, MulAdd(z, z, y * y))));
            constexpr float kFurther = 5.0f, kSome = 0.0001f;
            const float part = (far + kFurther) * hit->time / (far + kSome);
            share = 1.0f - part >= 0.0f ? part : 1.0f;
            end = { (end.x - start.x) * share + start.x, (end.y - start.y) * share + start.y, (end.z - start.z) * share + start.z };
            return hit;
        }
        bool LooksBehind(const std::optional<LineHit>& wall, float share, uint32_t flags) { return share > 1.0e-8 && !(wall && (flags & kTraceStopAtAnyHit) != 0); }

        // Whether a line meets something that counts: 82677FF8, 826786D8
        std::optional<LineHit> Meets(ScriptMachine& m, EngineState& state, ScriptObject* source, ScriptObject& c, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags, ScriptObject* light = nullptr)
        {
            ScriptObject* owner = Field<ScriptObject*>(m, c, u"Owner");
            const auto counts = [&] {
                if (light)
                    return Field<bool>(m, c, u"CastShadow") && Field<bool>(m, c, u"bUsePrecomputedShadows") && LightReaches(m, state, *light, c);
                return Field<bool>(m, c, IsZero(extent) ? u"BlockZeroExtent" : u"BlockNonZeroExtent") && Field<bool>(m, c, u"CollideActors") && Field<bool>(m, *owner, u"bCollideActors");
            };
            if (!owner || !counts() ||
                Belong(m, source, owner) || !Looks(m, state, *owner, c, source, flags))
                return {};
            LineHit hit;
            return ComponentLine(m, state, c, start, end, extent, flags, hit) ? std::optional(hit) : std::nullopt;
        }
    }

    bool Sees(ScriptMachine& m, EngineState& state, ScriptObject& who, const Vector& from, ScriptObject* what, const Vector& place, uint32_t flags)
    {
        for (const LineHit& hit : WorldHits(m, state, &who, from, place, {}, flags))
        {
            if (hit.actor == what)
                return true;
            if (hit.actor && Field<bool>(m, *hit.actor, u"bBlockActors"))
                return false;
        }
        return true;
    }

    // 825FB420, 825FB958
    LineHit WorldLine(ScriptMachine& m, EngineState& state, ScriptObject* source, const Vector& start, const Vector& to, const Vector& extent, uint32_t flags, ScriptObject* light)
    {
        if ((flags & kTraceShadowCast) != 0 && (!light || !IsZero(extent)))
            throw NotWritten("a line for shadows");
        Vector end = to;
        float share = 1.0f;
        const std::optional<LineHit> wall = MeetsLevel(m, state, start, end, extent, flags, share);
        std::optional<LineHit> first;
        const bool any = (flags & kTraceStopAtAnyHit) != 0;
        if (!LooksBehind(wall, share, flags))
            first = wall;
        else if (IsZero(extent))
            state.tree.AlongLine(start, end, [&](ScriptObject& c) -> CollisionTree::Answer {
                const auto hit = Meets(m, state, source, c, start, end, extent, flags, light);
                if (!hit)
                    return {};
                if (!first || hit->time < first->time)
                    first = hit;
                return { hit->time, any };
            });
        else
            state.tree.AlongLine(start, end, extent, [&](ScriptObject& c) {
                const auto hit = Meets(m, state, source, c, start, end, extent, flags);
                if (hit && (!first || hit->time <= first->time)) // of two at the same time the original takes the later one
                    first = hit;
                return hit && any;
            });
        if (wall && first)
            first = LooksBehind(wall, share, flags) && (first->time *= share) < wall->time ? first : wall;
        else if (wall)
            first = wall;
        if (first && !light)
            first->phys_material = PhysMaterial(m, state, *first);
        return first.value_or(LineHit{});
    }

    std::optional<LineHit> FirstInWay(ScriptMachine& m, EngineState& state, ScriptObject& person, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags)
    {
        for (const LineHit& one : WorldHits(m, state, &person, start, end, extent, flags))
            if (!one.actor || Stops(m, state, person, *one.actor, one.component))
                return one;
        return {};
    }

    std::vector<LineHit> WorldHits(ScriptMachine& m, EngineState& state, ScriptObject* source, const Vector& start, const Vector& to, const Vector& extent, uint32_t flags)
    {
        constexpr uint32_t kAnyObject = 0x209B;
        if ((flags & (kTraceShadowCast | kTraceStopAtAnyHit)) != 0)
            throw NotWritten("all that is along a special line");
        Vector end = to;
        float share = 1.0f;
        const std::optional<LineHit> wall = MeetsLevel(m, state, start, end, extent, flags, share);
        std::vector<LineHit> hits;
        if ((flags & kAnyObject) == 0 || !LooksBehind(wall, share, flags))
            return wall ? std::vector{ *wall } : hits;
        const auto test = [&](ScriptObject& c) {
            if (const auto hit = Meets(m, state, source, c, start, end, extent, flags))
                hits.push_back(*hit);
        };
        if (IsZero(extent))
            state.tree.AlongLine(start, end, [&](ScriptObject& c) -> CollisionTree::Answer {
                test(c);
                return {};
            });
        else
            state.tree.AlongLine(start, end, extent, [&](ScriptObject& c) {
                test(c);
                return false;
            });
        std::reverse(hits.begin(), hits.end()); // the original puts each in front
        if (wall)
        {
            for (LineHit& hit : hits)
                hit.time = share * hit.time;
            hits.insert(hits.begin(), *wall);
        }
        constexpr size_t kMost = 64;
        if (hits.size() > kMost)
            hits.resize(kMost);
        SortAsOriginal(hits, 0, std::ptrdiff_t(hits.size()) - 1, [](const LineHit& a, const LineHit& b) { // 826058B0
            return a.time < b.time ? -1 : a.time > b.time ? 1 : int(b.inside) - int(a.inside);
        });
        return hits;
    }

    // Also 8267AA90, 82678DF8. The original also asks the solid bodies for the newer kind of ground (829044E8), which the game does not have.
    std::vector<LineHit> WorldPlaces(ScriptMachine& m, EngineState& state, const Vector& centre, const Vector& extent, uint32_t flags)
    {
        std::vector<LineHit> hits;
        const std::optional<LineHit> wall = (flags & kTraceLevel) != 0 ? BoxInLevels(m, state, centre, extent) : std::nullopt;
        if (wall && (flags & kTraceStopAtAnyHit) != 0)
            return { *wall };
        const char16_t* blocks = IsZero(extent) ? u"BlockZeroExtent" : u"BlockNonZeroExtent";
        state.tree.Within({ centre.x - extent.x, centre.y - extent.y, centre.z - extent.z }, { centre.x + extent.x, centre.y + extent.y, centre.z + extent.z }, [&](ScriptObject& c) {
            ScriptObject* owner = Field<ScriptObject*>(m, c, u"Owner");
            if (!owner || !Field<bool>(m, c, blocks) || !Field<bool>(m, c, u"CollideActors") || !Field<bool>(m, *owner, u"bCollideActors") || !Looks(m, state, *owner, c, nullptr, flags))
                return false;
            LineHit hit;
            if (!ComponentOverlaps(m, state, c, centre, extent, flags, &hit))
                return false;
            hits.push_back(hit);
            return (flags & kTraceStopAtAnyHit) != 0;
        });
        if (wall)
            hits.push_back(*wall);
        std::reverse(hits.begin(), hits.end()); // the original puts each in front
        return hits;
    }

    std::vector<ScriptObject*> ComponentsIn(EngineState& state, const Box& box)
    {
        std::vector<ScriptObject*> found;
        state.tree.Within(box.Low(), box.High(), [&](ScriptObject& c) {
            found.push_back(&c);
            return false;
        });
        return found;
    }

    std::vector<ScriptObject*> ComponentsAround(ScriptMachine& m, EngineState& state, const Vector& centre, float radius)
    {
        std::vector<ScriptObject*> found;
        const float squared = radius * radius;
        state.tree.Within({ centre.x - radius, centre.y - radius, centre.z - radius }, { centre.x + radius, centre.y + radius, centre.z + radius }, [&](ScriptObject& c) {
            const Box box = BoundsOf(m, c);
            const Vector low = box.Low(), high{ box.centre.x + box.extent.x, box.centre.y + box.extent.y, box.centre.z + box.extent.z };
            const auto off = [](float at, float from, float to) { return at > to ? at - to : from > at ? at - from : 0.0f; };
            const float x = off(centre.x, low.x, high.x), y = off(centre.y, low.y, high.y), z = off(centre.z, low.z, high.z);
            if (squared >= (x * x + y * y) + z * z)
                found.push_back(&c);
            return false;
        });
        return found;
    }

    std::vector<ScriptObject*> ActorsAround(ScriptMachine& m, EngineState& state, const Vector& centre, float radius)
    {
        std::vector<ScriptObject*> found;
        for (ScriptObject* const c : ComponentsAround(m, state, centre, radius))
            if (ScriptObject* const owner = Field<ScriptObject*>(m, *c, u"Owner"); owner && !std::ranges::count(found, owner))
                found.push_back(owner);
        std::reverse(found.begin(), found.end()); // the original puts each in front
        return found;
    }

    std::vector<ScriptObject*> ActorsNear(ScriptMachine& m, EngineState& state, const Vector& centre, float radius)
    {
        std::vector<ScriptObject*> found;
        state.tree.Within({ centre.x - radius, centre.y - radius, centre.z - radius }, { centre.x + radius, centre.y + radius, centre.z + radius }, [&](ScriptObject& c) {
            ScriptObject* const owner = Field<ScriptObject*>(m, c, u"Owner");
            if (!owner || std::ranges::count(found, owner))
                return false;
            const Vector at = BoundsOf(m, c).centre;
            const float x = at.x - centre.x, y = at.y - centre.y, z = at.z - centre.z;
            if (MulAdd(z, z, MulAdd(y, y, x * x)) < radius * radius)
                found.push_back(owner);
            return false;
        });
        std::ranges::reverse(found); // the original puts each in front
        return found;
    }

    LineHit WorldPlace(ScriptMachine& m, EngineState& state, const Vector& centre, const Vector& extent, uint32_t flags)
    {
        const std::vector<LineHit> hits = WorldPlaces(m, state, centre, extent, flags);
        return hits.empty() ? LineHit{} : hits.front();
    }

    namespace
    {
        // A box somewhere else, by its corners as the original does it: 823D2888, 823D4B88
        Box Shifted(const Box& box, const Vector& by, bool back)
        {
            Vector low = box.Low(), high{ box.extent.x + box.centre.x, box.extent.y + box.centre.y, box.extent.z + box.centre.z };
            const auto shift = [&](float& a, float b) { a = back ? a - b : a + b; };
            shift(low.x, by.x), shift(low.y, by.y), shift(low.z, by.z);
            shift(high.x, by.x), shift(high.y, by.y), shift(high.z, by.z);
            const Vector half{ (high.x - low.x) * 0.5f, (high.y - low.y) * 0.5f, (high.z - low.z) * 0.5f };
            return { { half.x + low.x, half.y + low.y, half.z + low.z }, half };
        }
        float Volume(const Box& box)
        {
            const Vector low = box.Low(), high = box.High();
            return ((high.z - low.z) * (high.y - low.y)) * (high.x - low.x);
        }

        // 824A6DE0: two upright cylinders
        bool CylindersMeet(ScriptMachine& m, ScriptObject& a, ScriptObject& b, const Vector& shift, LineHit& hit)
        {
            const Vector p = Origin(m, a), q = Origin(m, b);
            const auto sum = [&](const char16_t* size) { return Field<float>(m, a, size) + Field<float>(m, b, size); };
            const float height = sum(u"CollisionHeight"), z = p.z + shift.z - q.z;
            if (!(z * z < height * height))
                return false;
            const float radius = sum(u"CollisionRadius"), x = shift.x + p.x - q.x, y = p.y + shift.y - q.y;
            if (!(MulAdd(y, y, x * x) < radius * radius))
                return false;
            hit.component = &b;
            return true;
        }
    }

    bool ActorsOverlap(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& other, LineHit& hit, ScriptObject* theirs, ScriptObject* own, const Vector& shift)
    {
        const auto collides = [&](ScriptObject& o) { return Field<bool>(m, o, u"bCollideActors"); };
        if (&actor == &other || (Is(m, actor, u"Engine.Brush") && Is(m, other, u"Engine.Brush")))
            return false;
        if (!state.levels.empty() && !state.levels[0].actors.empty() && &other == state.levels[0].actors[0])
            return false;
        if ((Pushes(m, actor) && Pushes(m, other)) || StandsOn(m, &actor, &other) || StandsOn(m, &other, &actor) || !collides(actor) || !collides(other))
            return false;
        const auto touchable = [&](ScriptObject& c) { return Field<bool>(m, c, u"CollideActors") && Field<bool>(m, c, u"BlockNonZeroExtent"); };
        const auto complex = [&](ScriptObject& a) { return Field<bool>(m, a, u"bCollideComplex") ? uint32_t(kTraceComplex) : 0; };
        const auto main_of = [&](ScriptObject& a) { return Field<ScriptObject*>(m, a, u"CollisionComponent"); };
        // Primitive components of an actor until one does
        const auto any = [&](ScriptObject& a, const auto& act) {
            const ScriptArray list = Field<ScriptArray>(m, a, u"Components");
            for (int32_t i = 0; i < list.count; i++)
                if (ScriptObject* c = reinterpret_cast<ScriptObject**>(list.data)[i]; c && Is(m, *c, u"Engine.PrimitiveComponent") && touchable(*c) && act(*c))
                    return true;
            return false;
        };

        // One of the two gives its shapes, the other is a box.
        const auto volume = [&](ScriptObject& a) { return Is(m, a, u"Engine.Volume"); };                               // function 752
        const auto water = [&](ScriptObject& a) { return Is(m, a, u"Engine.FluidSurfaceActor"); };                     // function 728
        const bool of_volume = volume(actor) || volume(other);
        ScriptObject* shape = volume(actor)   ? &actor
                              : volume(other) ? &other
                              : water(actor)  ? &actor
                              : water(other)  ? &other
                              : Pushes(m, actor) ? &actor
                              : Pushes(m, other) ? &other
                                                 : nullptr;
        if (shape)
        {
            ScriptObject& mover = shape == &actor ? other : actor;
            ScriptObject* main = main_of(mover);
            if (!main)
                return false;
            const Box box = Shifted(BoundsOf(m, *main), shift, &mover != &actor);
            const uint32_t flags = of_volume ? 0 : complex(mover);
            const auto at = [&](ScriptObject& c) {
                if (!ComponentOverlaps(m, state, c, box.centre, box.extent, flags, &hit))
                    return false;
                hit.component = &c;
                return true;
            };
            if (theirs && shape == &other)
                return touchable(*theirs) && at(*theirs);
            return any(*shape, at);
        }

        const auto pair = [&](ScriptObject& mine, ScriptObject& its) { // the smaller of the two is the box
            const Box a = BoundsOf(m, mine), b = BoundsOf(m, its);
            const bool small = Volume(b) < Volume(a);
            const Box box = small ? Shifted(b, shift, true) : Shifted(a, shift, false);
            if (!ComponentOverlaps(m, state, small ? mine : its, box.centre, box.extent, complex(small ? other : actor), &hit))
                return false;
            hit.component = &its;
            hit.own = &mine;
            return true;
        };
        if (theirs && own && Field<bool>(m, *theirs, u"CollideActors") && Field<bool>(m, *own, u"CollideActors"))
            return pair(*own, *theirs);
        const auto round = [&](ScriptObject* c) { return c && Is(m, *c, u"Engine.CylinderComponent"); };
        ScriptObject *main = main_of(actor), *other_main = main_of(other);
        if (round(main) && round(other_main) && CylindersMeet(m, *main, *other_main, shift, hit))
            return true;
        return any(actor, [&](ScriptObject& mine) {
            return Field<bool>(m, mine, u"bAttached") && any(other, [&](ScriptObject& its) {
                       if (!Field<bool>(m, its, u"bAttached"))
                           return false;
                       if (round(&mine) && round(&its))
                           return !(&mine == main && &its == other_main) && CylindersMeet(m, mine, its, shift, hit);
                       return pair(mine, its);
                   });
        });
    }

    // Also 82678A80
    std::vector<LineHit> WorldOverlaps(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& at, uint32_t flags)
    {
        std::vector<LineHit> hits;
        const Vector from = Field<Vector>(m, actor, u"Location"), shift{ at.x - from.x, at.y - from.y, at.z - from.z };
        const ScriptObject* main = Field<ScriptObject*>(m, actor, u"CollisionComponent");
        const bool in_film = Field<uint8_t>(m, actor, u"Physics") == kInterpolating;
        const ScriptArray components = Field<ScriptArray>(m, actor, u"Components");
        for (int32_t i = 0; i < components.count; i++)
        {
            ScriptObject* c = reinterpret_cast<ScriptObject**>(components.data)[i];
            if (!c || !Is(m, *c, u"Engine.PrimitiveComponent") || !Field<bool>(m, *c, u"bAttached") || (c != main && !Field<bool>(m, *c, u"AlwaysCheckCollision")) || !Field<bool>(m, *c, u"CollideActors"))
                continue;
            const Box box = BoundsOf(m, *c);
            const Vector low = box.Low(), high{ box.extent.x + box.centre.x, box.extent.y + box.centre.y, box.extent.z + box.centre.z };
            std::vector<ScriptObject*> met; // each once
            state.tree.Within({ low.x + shift.x, low.y + shift.y, low.z + shift.z }, { high.x + shift.x, high.y + shift.y, high.z + shift.z }, [&](ScriptObject& other) {
                ScriptObject* owner = Field<ScriptObject*>(m, other, u"Owner");
                if (!owner || std::find(met.begin(), met.end(), owner) != met.end() || !Field<bool>(m, other, u"CollideActors") || !Field<bool>(m, *owner, u"bCollideActors") || StandsOn(m, owner, &actor) ||
                    !Looks(m, state, *owner, other, &actor, flags) || (in_film && Field<bool>(m, *owner, u"bWorldGeometry")))
                    return false;
                LineHit hit;
                if (!ActorsOverlap(m, state, actor, *owner, hit, &other, c, shift))
                    return false;
                hit.actor = owner;
                hits.push_back(hit);
                met.push_back(owner);
                return false;
            });
        }
        std::reverse(hits.begin(), hits.end()); // the original puts each in front
        return hits;
    }

    void ActorBox(ScriptMachine& m, ScriptObject& actor, Vector& low, Vector& high)
    {
        low = high = {};
        bool any = false;
        const ScriptArray components = Field<ScriptArray>(m, actor, u"Components");
        for (int32_t i = 0; i < components.count; i++)
            if (ScriptObject* c = reinterpret_cast<ScriptObject**>(components.data)[i]; c && Is(m, *c, u"Engine.PrimitiveComponent") && Field<bool>(m, *c, u"bAttached") && Field<bool>(m, *c, u"CollideActors"))
            {
                const Box box = BoundsOf(m, *c);
                const Vector l = box.Low(), h = box.High();
                const auto least = [](float a, float b) { return a - b >= 0.0f ? b : a; };
                const auto most = [](float a, float b) { return a - b >= 0.0f ? a : b; };
                low = any ? Vector{ least(low.x, l.x), least(low.y, l.y), least(low.z, l.z) } : l;
                high = any ? Vector{ most(high.x, h.x), most(high.y, h.y), most(high.z, h.z) } : h;
                any = true;
            }
    }

    void BoundingCylinder(ScriptMachine& m, ScriptObject& actor, float& radius, float& height)
    {
        const auto from = [&](ScriptObject& cylinder) {
            radius = Field<float>(m, cylinder, u"CollisionRadius");
            height = Field<float>(m, cylinder, u"CollisionHeight");
        };
        if (Is(m, actor, u"Engine.NavigationPoint")) // 826732D8
        {
            if (ScriptObject* own = Field<ScriptObject*>(m, actor, u"CylinderComponent"))
                return from(*own);
        }
        else if (Is(m, actor, u"Engine.Pawn")) // 82682CE8: while its body is something else
        {
            ScriptObject* own = Field<ScriptObject*>(m, actor, u"CylinderComponent");
            if (own && own != Field<ScriptObject*>(m, actor, u"CollisionComponent"))
                for (ScriptObject* o = &actor; o && o->type; o = Field<ScriptObject*>(m, *o, u"Outer"))
                    if (o->is_template)
                        return from(*own);
        }
        Vector low, high;
        ActorBox(m, actor, low, high);
        const float x = (high.x - low.x) * 0.5f, y = (high.y - low.y) * 0.5f;
        height = (high.z - low.z) * 0.5f;
        radius = std::sqrt(MulAdd(y, y, x * x));
    }

    Vector ActorExtent(ScriptMachine& m, ScriptObject& actor)
    {
        float radius = 0, height = 0;
        if (ScriptObject* c = Field<ScriptObject*>(m, actor, u"CollisionComponent"); c && Is(m, *c, u"Engine.CylinderComponent"))
        {
            radius = Field<float>(m, *c, u"CollisionRadius");
            height = Field<float>(m, *c, u"CollisionHeight");
        }
        else
            BoundingCylinder(m, actor, radius, height);
        return { radius, radius, height };
    }

    void RegisterWorldChecks(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.FracturedStaticMeshComponent.GetFracturedMeshPhysMaterial", [&state](NativeCall& call) { // 825696C8, 825BB330
            LineHit hit;
            hit.component = call.self;
            call.Return(PhysMaterial(call.machine, state, hit));
        });
        machine.Register(u"Engine.Actor.Trace", [&state](NativeCall& call) { // 826BF740
            ScriptMachine& m = call.machine;
            ScriptObject& self = *call.self;
            const Vector end = call.Get<Vector>(2), start = call.Get(3, Field<Vector>(m, self, u"Location"));
            const int32_t extra = call.Get(7, int32_t(0));
            uint32_t flags = 0x2086;
            if (call.Get(4, Field<bool>(m, self, u"bCollideActors")))
                flags = (extra & 8) != 0 ? 0x20DF : 0x20BF;
            if (call.Given(6))
                flags |= kTraceMaterial;
            if ((extra & 2) != 0)
                flags |= kTracePhysicsVolumes;
            if ((extra & 1) != 0)
                flags |= kTraceComplex;
            if ((extra & 4) != 0)
                flags &= ~uint32_t(kTraceMovers);
            if (Field<bool>(m, self, u"bMoveIgnoresDestruction"))
                flags |= kTraceIgnoreDestruction;
            ScriptObject* source = &self;
            if (Is(m, self, u"Engine.Controller")) // function 736
                if (ScriptObject* pawn = Field<ScriptObject*>(m, self, u"Pawn"))
                    source = pawn;
            const LineHit hit = WorldLine(m, state, source, start, end, call.Get(5, Vector{}), flags);
            TellHit(call, state, hit, 0, 1, 6);
            call.Return(hit.actor);
        });
        machine.Register(u"Engine.Actor.FastTrace", [&state](NativeCall& call) { // 826C02B8
            ScriptMachine& m = call.machine;
            const Vector start = call.Get(1, Field<Vector>(m, *call.self, u"Location"));
            const uint32_t flags = 0x2286 | (call.Get(3, false) ? uint32_t(kTraceComplex) : 0);
            call.Return(WorldLine(m, state, call.self, start, call.Get<Vector>(0), call.Get(2, Vector{}), flags).actor == nullptr);
        });
        machine.Register(u"Engine.Actor.TraceComponent", [&state](NativeCall& call) { // 826BFC98
            ScriptMachine& m = call.machine;
            ScriptObject* component = call.Get<ScriptObject*>(2);
            const Vector start = call.Get(4, Field<Vector>(m, *call.self, u"Location"));
            if (!component || !Field<bool>(m, *component, u"bAttached"))
                return call.Return(false);
            LineHit hit;
            const bool met = ComponentLine(m, state, *component, start, call.Get<Vector>(3), call.Get(5, Vector{}), 0x20DF | (call.Get(7, false) ? uint32_t(kTraceComplex) : 0), hit);
            TellHit(call, state, hit, 0, 1, 6);
            call.Return(met);
        });
        machine.Register(u"Engine.Actor.PointCheckComponent", [&state](NativeCall& call) { // 826C0150
            ScriptMachine& m = call.machine;
            ScriptObject* component = call.Get<ScriptObject*>(0);
            call.Return(component && Field<bool>(m, *component, u"bAttached") && ComponentOverlaps(m, state, *component, call.Get<Vector>(1), call.Get<Vector>(2), 0));
        });
        for (const char16_t* name : { u"Engine.Actor.GetBoundingCylinder", u"Engine.Pawn.GetBoundingCylinder" }) // 825ADBC8
            machine.Register(name, [](NativeCall& call) { BoundingCylinder(call.machine, *call.self, call.Get<float>(0), call.Get<float>(1)); });
    }
}
