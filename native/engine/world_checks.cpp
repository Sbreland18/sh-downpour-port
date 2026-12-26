#include "world_checks.h"

#include "mesh_checks.h"
#include "scalar_math.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Native
{
    namespace
    {
        constexpr float kSmall = 0x1.5798eep-27f, kSmallest = 0x1.5798ecp-27f; // about 1e-8
        constexpr uint8_t kInterpolating = 7, kRigidBody = 10;                 // kinds of physics

        bool Is(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }
        bool IsZero(const Vector& v) { return v.x == 0.0f && v.y == 0.0f && v.z == 0.0f; }
        float Limited(float t) { return t < 0.0f ? 0.0f : t < 1.0f ? t : 1.0f; }

        // An actor that pushes others out of its way.
        bool Pushes(ScriptMachine& m, ScriptObject& a)
        {
            const uint8_t physics = Field<uint8_t>(m, a, u"Physics");
            return Field<bool>(m, a, u"bCollideActors") && (physics == kRigidBody || physics == kInterpolating || Field<bool>(m, a, u"bCollideAsEncroacher"));
        }

        // Function 368 of an actor: 824A8A40, 824A8A98, 824A8AD0, 824A8B40
        bool Ignores(ScriptMachine& m, ScriptObject& a, ScriptObject& other)
        {
            if (Is(m, a, u"Engine.BlockingVolume") && !Is(m, a, u"GameFramework.GameCameraBlockingVolume"))
                return Is(m, other, u"Engine.Projectile");
            for (const char16_t* own : { u"Engine.Projectile", u"Engine.KActorFromStatic", u"Engine.KAsset", u"GameFramework.GameCameraBlockingVolume", u"SHGame.PushableObject", u"SHGame.SHPlayerCamera", u"SHGame.SHPawn" })
                if (const DefinitionId id = m.Program().Find(own); id && m.Program().IsA(a.type->id, id))
                    throw NotWritten("whether a special actor blocks another");
            const bool body = Field<uint8_t>(m, a, u"Physics") == kRigidBody, other_body = Field<uint8_t>(m, other, u"Physics") == kRigidBody;
            if (body && Is(m, a, u"Engine.Pawn") && Field<bool>(m, other, u"bIgnoreRigidBodyPawns"))
                return true;
            if (other_body && Is(m, a, u"Engine.PlayerController") && !Is(m, other, u"Engine.Pawn"))
                throw NotWritten("whether a player's camera ignores a solid body");
            return Field<bool>(m, a, u"bIgnoreEncroachers") && Pushes(m, other);
        }

        // 824A88A8: whether `b`, met at `component`, stops `a`.
        bool Stops(ScriptMachine& m, ScriptObject& a, ScriptObject& b, ScriptObject* component)
        {
            if (component && !Field<bool>(m, *component, u"BlockActors"))
                return false;
            const auto world = [&](ScriptObject& o) { return Is(m, o, u"Engine.Brush"); }; // function 716
            const auto blocks = [&](ScriptObject& o) { return Field<bool>(m, o, u"bBlockActors"); };
            const auto in_world = [&](ScriptObject& o) { return Field<bool>(m, o, u"bCollideWorld"); };
            if (!Field<bool>(m, b, u"bWorldGeometry"))
            {
                if (Ignores(m, b, a) || Ignores(m, a, b))
                    return false;
                if (!world(b) && !Pushes(m, b))
                    return world(a) || Pushes(m, a) ? in_world(b) && blocks(a) : blocks(b) && blocks(a);
            }
            return in_world(a) && blocks(b);
        }

        // Function 420 of an actor: whether a line with these flags looks at it at all.
        bool Looks(ScriptMachine& m, ScriptObject& actor, ScriptObject& component, ScriptObject* source, uint32_t flags)
        {
            const auto of_kind = [&] {
                if ((flags & kTraceOnlyProjActor) != 0)
                    return Field<bool>(m, actor, u"bProjTarget") || (Field<bool>(m, actor, u"bBlockActors") && Field<bool>(m, component, u"BlockActors"));
                return (flags & kTraceBlocking) == 0 || (source && Stops(m, *source, actor, &component));
            };
            const auto fixed = [&](uint32_t kind) { return Field<bool>(m, actor, u"bWorldGeometry") ? (flags & kTraceLevelGeometry) != 0 : (flags & kind) != 0 && of_kind(); };
            if (Is(m, actor, u"Engine.Pawn")) // 8267DA10
                return ((flags & kTracePawns) != 0 || (Field<bool>(m, actor, u"bStationary") && (flags & kTraceOthers) != 0)) &&
                       ((flags & kTraceBlocking) == 0 || (source && Stops(m, *source, actor, &component)));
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
        bool CylinderOverlaps(ScriptMachine& m, ScriptObject& component, const Vector& centre, const Vector& extent)
        {
            if (!Field<ScriptObject*>(m, component, u"Owner"))
                return false;
            const Vector c = Origin(m, component);
            const float z = c.z - centre.z, height = extent.z + Field<float>(m, component, u"CollisionHeight"), radius = Field<float>(m, component, u"CollisionRadius");
            if (z * z >= height * height)
                return false;
            const auto beyond = [](float at, float low, float high) { return at < low ? at - low : at > high ? at - high : 0.0f; };
            const float x = beyond(c.x, centre.x - extent.x, extent.x + centre.x), y = beyond(c.y, centre.y - extent.y, extent.y + centre.y);
            return !(std::sqrt(MulAdd(y, y, x * x)) > radius);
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

        // 82747218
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
                if (shape->nodes.empty() || !TrianglesOnLine(*shape, world, Field<float>(m, component, u"LocalToWorldDeterminant"), start, end, extent, any, met))
                    return false;
                if (met.time < hit.time)
                {
                    hit = {};
                    hit.time = met.time;
                    hit.normal = met.normal;
                    hit.item = 0;
                    hit.material = MaterialOf(m, *shape, component, met.material);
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

        // 82747B48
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
                if (shape->nodes.empty() || !TrianglesInBox(*shape, world, Field<float>(m, component, u"LocalToWorldDeterminant"), centre, extent, met.location, met.normal, material))
                    return false;
                met.time = std::numeric_limits<float>::max(); // left from the search
                met.item = 0;
                met.material = MaterialOf(m, *shape, component, material);
                RefuseMask(m, met.material);
            }
            met.actor = Field<ScriptObject*>(m, component, u"Owner");
            met.component = &component;
            if (hit)
                *hit = met;
            return true;
        }

        // The kinds of components that something can run into.
        enum class Shape
        {
            Nothing,
            Cylinder,
            Mesh,
            Other,
        };
        Shape ShapeOf(ScriptMachine& m, ScriptObject& component)
        {
            if (Is(m, component, u"Engine.CylinderComponent"))
                return Shape::Cylinder;
            for (const char16_t* own : { u"Engine.FracturedStaticMeshComponent", u"Engine.InstancedStaticMeshComponent", u"Engine.SkeletalMeshComponent", u"Engine.BrushComponent", u"Engine.FluidSurfaceComponent",
                                         u"Engine.TerrainComponent", u"Engine.ModelComponent", u"Engine.LandscapeHeightfieldCollisionComponent", u"Engine.ApexStaticDestructibleComponent" })
                if (Is(m, component, own))
                    return Shape::Other;
            return Is(m, component, u"Engine.StaticMeshComponent") ? Shape::Mesh : Shape::Nothing;
        }

        Box BoundsOf(ScriptMachine& m, ScriptObject& component)
        {
            const Members bounds(m, *component.type->by_name.at({ m.World().Names().Index(u"Bounds"), 0 })->structure,
                                 component.data + component.type->by_name.at({ m.World().Names().Index(u"Bounds"), 0 })->offset);
            return { bounds.Get<Vector>(u"Origin"), bounds.Get<Vector>(u"BoxExtent") };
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
                if (ShapeOf(m, *hit.component) != Shape::Mesh)
                    throw NotWritten("what a special mesh is made of");
                if (const MeshShape* shape = MeshOf(m, state, *hit.component))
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

    bool ComponentLine(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags, LineHit& hit)
    {
        switch (ShapeOf(m, component))
        {
        case Shape::Cylinder:
            if ((flags & kTraceMapCylinders) == 0 && Is(m, component, u"SHGame.MapCylinderComponent")) // 82C6F640
                return false;
            return CylinderLine(m, component, start, end, extent, flags, hit);
        case Shape::Mesh: return MeshLine(m, state, component, start, end, extent, flags, hit);
        case Shape::Other: throw NotWritten("a line through a special component");
        default: return false; // 82A84CA8
        }
    }

    bool ComponentOverlaps(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& centre, const Vector& extent, uint32_t flags, LineHit* hit)
    {
        switch (ShapeOf(m, component))
        {
        case Shape::Cylinder:
            if (hit)
                throw NotWritten("the way out of a cylinder");
            return CylinderOverlaps(m, component, centre, extent);
        case Shape::Mesh: return MeshOverlaps(m, state, component, centre, extent, flags, hit);
        case Shape::Other: throw NotWritten("a place in a special component");
        default: return false;
        }
    }

    // 825FB420, 825FB958, 82677FF8, 826786D8
    LineHit WorldLine(ScriptMachine& m, EngineState& state, ScriptObject* source, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags)
    {
        if ((flags & kTraceShadowCast) != 0)
            throw NotWritten("a line for shadows");
        if ((flags & kTraceLevel) != 0)
            for (const Level& level : state.levels)
                if (level.has_walls)
                    throw NotWritten("a line through a level's walls");
        const bool thin = IsZero(extent);
        std::optional<LineHit> first;
        const auto test = [&](ScriptObject& c) -> std::optional<LineHit> {
            ScriptObject* owner = Field<ScriptObject*>(m, c, u"Owner");
            if (!owner || !Field<bool>(m, c, thin ? u"BlockZeroExtent" : u"BlockNonZeroExtent") || !Field<bool>(m, c, u"CollideActors") || !Field<bool>(m, *owner, u"bCollideActors") || Belong(m, source, owner) ||
                !Looks(m, *owner, c, source, flags))
                return {};
            LineHit hit;
            return ComponentLine(m, state, c, start, end, extent, flags, hit) ? std::optional(hit) : std::nullopt;
        };
        const bool any = (flags & kTraceStopAtAnyHit) != 0;
        if (thin)
            state.tree.AlongLine(start, end, [&](ScriptObject& c) -> CollisionTree::Answer {
                const auto hit = test(c);
                if (!hit)
                    return {};
                if (!first || hit->time < first->time)
                    first = hit;
                return { hit->time, any };
            });
        else
            state.tree.AlongLine(start, end, extent, [&](ScriptObject& c) {
                const auto hit = test(c);
                if (hit && (!first || hit->time <= first->time)) // of two at the same time the original takes the later one
                    first = hit;
                return hit && any;
            });
        if (first)
            first->phys_material = PhysMaterial(m, state, *first);
        return first.value_or(LineHit{});
    }

    // 8267AD68, 82678A80: what the actor's components would touch.
    void RefuseTouching(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        constexpr uint32_t kFlags = 0x209F;
        const ScriptObject* main = Field<ScriptObject*>(m, actor, u"CollisionComponent");
        const ScriptArray components = Field<ScriptArray>(m, actor, u"Components");
        for (int32_t i = 0; i < components.count; i++)
        {
            ScriptObject* c = reinterpret_cast<ScriptObject**>(components.data)[i];
            if (!c || !Is(m, *c, u"Engine.PrimitiveComponent") || !Field<bool>(m, *c, u"bAttached") || (c != main && !Field<bool>(m, *c, u"AlwaysCheckCollision")) || !Field<bool>(m, *c, u"CollideActors"))
                continue;
            const Box box = BoundsOf(m, *c);
            state.tree.Within(box.Low(), box.High(), [&](ScriptObject& other) {
                ScriptObject* owner = Field<ScriptObject*>(m, other, u"Owner");
                if (!owner || !Field<bool>(m, other, u"CollideActors") || !Field<bool>(m, *owner, u"bCollideActors"))
                    return false;
                for (ScriptObject* o = owner; o; o = Field<ScriptObject*>(m, *o, u"Base"))
                    if (o == &actor)
                        return false;
                if (Looks(m, *owner, other, &actor, kFlags))
                    throw NotWritten("whether two actors touch");
                return false;
            });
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
        // 824A6B10: the box around everything
        Vector low, high;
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
