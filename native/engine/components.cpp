#include "components.h"
#include "aims.h"
#include "map_marks.h"
#include "marks.h"
#include "light_environments.h"

#include "bone_meshes.h"
#include "cloths.h"
#include "fragments.h"
#include "graded_sounds.h"
#include "interface_films.h"
#include "level_steps.h"
#include "particles.h"
#include "poses.h"
#include "pushed_things.h"
#include "sequences.h"
#include "sounds.h"
#include "ultraviolet.h"
#include "value_lines.h"
#include "water.h"

#include "scalar_math.h"
#include "solid_bodies.h"

#include <algorithm>
#include <deque>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>

namespace Native
{
    namespace
    {
        constexpr float kSmall = 0x1.5798eep-27f;

        bool Is(ScriptMachine& m, ScriptObject& o, const KnownWord& cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }
        bool IsExactly(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Use(&o)->type->id == m.Program().Find(cls); }
        ScriptObject*& OwnerOf(ScriptMachine& m, ScriptObject& c) { return Field<ScriptObject*>(m, c, u"Owner"); }
        bool Gone(ScriptMachine& m, ScriptObject& actor) { return Field<bool>(m, actor, u"bDeleteMe") || actor.pending_kill || actor.is_template; }
        float Greatest(float a, float b) { return a - b >= 0.0f ? a : b; }

        // What a component does when it enters, moves and leaves.
        enum class Kind
        {
            Plain,    // is only known to its actor
            Fog,      // the renderer's matter too, but for its height
            Sound,    // plays, or only has a place
            Lights,   // the light around an actor
            Light,
            Picture,  // can be drawn, without a size of its own
            Cylinder, // only for collisions
            Brush,    // the shape of a volume
            Mark,     // on the map, which does not follow it
            Mesh,
            Bones,    // a mesh with bones
            Effect,   // of particles
            Decal,    // a mark on what others are made of
            Flare,    // of a lens that looks into a light
            Grades,   // sounds for each strength of something
            View,     // a camera of its own, which only takes how far everything is
            Copies,   // many of one mesh, each with its place
            Water,    // whose surface has waves
            Sprite,   // a flat picture that always turns to who looks
            Ground,   // a part of a terrain
            Walls,    // a part of a level's own walls
            Haze,     // fog that fills a shape
            Look,     // a camera of its own whose picture is shown somewhere in the level
            Smear,    // the picture is smeared away from it
            Ball,     // only seen in the editor
            Pyramid,  // what a camera sees, only shown in the editor
            Spline,   // a way through the level, from point to point
        };
        // Whether the engine does nothing with it itself: it neither measures it nor puts it where others can meet it.
        bool OnlyKnown(Kind kind) { return kind == Kind::Plain || kind == Kind::Lights || kind == Kind::Light || kind == Kind::Fog || kind == Kind::Sound || kind == Kind::Mark || kind == Kind::Grades || kind == Kind::View || kind == Kind::Haze || kind == Kind::Look || kind == Kind::Smear; }
        Kind KindOf(ScriptMachine& m, ScriptObject& c)
        {
            if (Is(m, c, u"Engine.CylinderComponent"))
                return Kind::Cylinder;
            if (IsExactly(m, c, u"Engine.BrushComponent"))
                return Kind::Brush;
            if (Is(m, c, u"SHGame.SHMapComponent"))
                return Kind::Mark;
            for (const char16_t* one : { u"Engine.StaticMeshComponent", u"OurGameFramework.BillboardMeshComponent", u"SHGame.SHFxLightningBoltComponent" })
                if (IsExactly(m, c, one))
                    return Kind::Mesh;
            if (IsExactly(m, c, u"Engine.FracturedStaticMeshComponent")) // 825B8F40, 825B92F8, 825B9068, 825B8DC0
                return Kind::Mesh;
            if (IsExactly(m, c, u"Engine.FracturedSkinnedMeshComponent")) // 825BB718, 825B6D68, 825BB3B8
                return Kind::Mesh;
            for (const char16_t* one : { u"Engine.LineBatchComponent", u"SHGame.SHFxSceneRainSurfaceComponent" })
                if (IsExactly(m, c, one))
                    return Kind::Picture;
            if (IsExactly(m, c, u"Engine.FoliageComponent"))
                return Kind::Copies;
            if (IsExactly(m, c, u"Engine.FluidSurfaceComponent"))
                return Kind::Water;
            if (IsExactly(m, c, u"Engine.ParticleSystemComponent"))
                return Kind::Effect;
            if (IsExactly(m, c, u"Engine.LensFlareComponent"))
                return Kind::Flare;
            if (Is(m, c, u"Engine.DecalComponent"))
                return Kind::Decal;
            if (IsExactly(m, c, u"Engine.SpriteComponent"))
                return Kind::Sprite;
            if (IsExactly(m, c, u"Engine.TerrainComponent"))
                return Kind::Ground;
            if (IsExactly(m, c, u"Engine.ModelComponent")) // 8261C2B0
                return Kind::Walls;
            if (IsExactly(m, c, u"Engine.DynamicLightEnvironmentComponent") || IsExactly(m, c, u"Engine.ParticleLightEnvironmentComponent"))
                return Kind::Lights;
            for (const char16_t* one : { u"Engine.PointLightComponent", u"Engine.SpotLightComponent", u"Engine.DominantSpotLightComponent", u"Engine.DominantPointLightComponent", u"Engine.DirectionalLightComponent", u"Engine.DominantDirectionalLightComponent", u"Engine.SkyLightComponent", u"Engine.SphericalHarmonicLightComponent" })
                if (IsExactly(m, c, one))
                    return Kind::Light;
            if (IsExactly(m, c, u"SHGame.SocketDataInstanceComponent") || IsExactly(m, c, u"SHGame.WetLensCameraComponent"))
                return Kind::Plain;
            if (IsExactly(m, c, u"Engine.RB_Handle")) // 8279A200, 8279A258, 8279A998
                return !Field<ScriptObject*>(m, c, u"GrabbedComponent") && !Field<bool>(m, c, u"bInterpolating") ? Kind::Plain : throw NotWritten("what holds a solid body");
            if (IsExactly(m, c, u"SHGame.SHGradedAudioComponent"))
                return Kind::Grades;
            if (IsExactly(m, c, u"Engine.SceneCaptureDepthComponent"))
                return Kind::View;
            if (IsExactly(m, c, u"Engine.SceneCapture2DComponent"))
                return Kind::Look;
            if (IsExactly(m, c, u"Engine.RadialBlurComponent"))
                return Kind::Smear;
            if (IsExactly(m, c, u"Engine.DrawSphereComponent") || IsExactly(m, c, u"Engine.RB_RadialImpulseComponent"))
                return Kind::Ball;
            if (IsExactly(m, c, u"Engine.DrawFrustumComponent"))
                return Kind::Pyramid;
            if (IsExactly(m, c, u"Engine.SplineComponent"))
                return Kind::Spline;
            if (IsExactly(m, c, u"SHGame.SHUVLightComponent")) // 82C4C3B8
                return Kind::Picture;
            for (const char16_t* one : { u"Engine.SceneCaptureReflectComponent", u"Engine.SceneCapturePortalComponent" }) // 826B2B08, 826B2CC0 and 826B2C50 tell only the renderer more
                if (IsExactly(m, c, one))
                    return Kind::Plain;
            if (Is(m, c, u"Engine.FogVolumeDensityComponent"))
                return Kind::Haze;
            if (IsExactly(m, c, u"Engine.HeightFogComponent"))
                return Kind::Fog;
            if (IsExactly(m, c, u"Engine.AudioComponent") || IsExactly(m, c, u"SHGame.SHAudioComponent")) // whose own work each frame is another
                return Kind::Sound;
            for (const char16_t* one : { u"Engine.SkeletalMeshComponent", u"OurGameAnim.AnimSkelMeshComponent", u"SHGame.SHAnimSkelMeshComponent", u"SHGame.PushableObjectSkelComp" })
                if (IsExactly(m, c, one))
                    return Kind::Bones;
            const std::u16string name = m.Program().Name(c.type->id);
            throw NotWritten("the component " + std::string(name.begin(), name.end()) + " entering, moving or leaving");
        }

        void Add(ScriptMachine& m, ScriptObject& to, const char16_t* list, ScriptObject& c)
        {
            ScriptArray& a = Field<ScriptArray>(m, to, list);
            InsertInArray(ElementOf(m, to, list), a, a.count, 1);
            reinterpret_cast<ScriptObject**>(a.data)[a.count - 1] = &c;
        }

        // 824ACC50: how many there were
        int32_t Remove(ScriptMachine& m, ScriptObject& from, const char16_t* list, const ScriptObject& c)
        {
            ScriptArray& a = Field<ScriptArray>(m, from, list);
            int32_t removed = 0;
            for (int32_t i = a.count; i-- > 0;)
                if (reinterpret_cast<ScriptObject**>(a.data)[i] == &c)
                    RemoveFromArray(ElementOf(m, from, list), a, i, 1), removed++;
            return removed;
        }

        // 82464488: size, then turn, then place
        Matrix Transform(const Vector& scale, const Rotator& rotation, const Vector& place)
        {
            Matrix r = Matrix::FromRotationAndOrigin(rotation, place);
            const float by[] = { scale.x, scale.y, scale.z };
            for (size_t row = 0; row < 3; row++)
                for (size_t c = 0; c < 3; c++)
                    r.m[row][c] *= by[row];
            return r;
        }

        // Whether another mesh that moves its bones gives its place too.
        bool FollowsParent(ScriptMachine& m, ScriptObject& c) { return Field<int32_t>(m, c, u"bTransformFromAnimParent") && Field<ScriptObject*>(m, c, u"ParentAnimComponent"); }

        // Function 492 (8244BF68): from the actor's place and its own to the world's.
        void Place(ScriptMachine& m, ScriptObject& c, Kind kind)
        {
            Matrix parent = Field<Matrix>(m, c, u"CachedParentToWorld");
            if (Field<bool>(m, c, u"AbsoluteTranslation"))
                parent.m[3][0] = parent.m[3][1] = parent.m[3][2] = 0.0f;
            if (Field<bool>(m, c, u"AbsoluteScale"))
                for (size_t r = 0; r < 3; r++)
                {
                    Vector axis{ parent.m[r][0], parent.m[r][1], parent.m[r][2] };
                    axis.Normalize(kSmall);
                    parent.m[r][0] = axis.x, parent.m[r][1] = axis.y, parent.m[r][2] = axis.z;
                }
            if (Field<bool>(m, c, u"AbsoluteRotation"))
                for (size_t r = 0; r < 3; r++)
                {
                    auto& row = parent.m[r];
                    const float length = std::sqrt(MulAdd(row[0], row[0], MulAdd(row[2], row[2], row[1] * row[1])));
                    row[0] = row[1] = row[2] = 0.0f;
                    row[r] = length;
                }
            const float scale = Field<float>(m, c, u"Scale");
            const Vector& each = Field<Vector>(m, c, u"Scale3D");
            Matrix& world = Field<Matrix>(m, c, u"LocalToWorld");
            Matrix own = Transform({ scale * each.x, each.y * scale, each.z * scale }, Field<Rotator>(m, c, u"Rotation"), Field<Vector>(m, c, u"Translation"));
            if (kind == Kind::Bones) // 8270A510, 82709F68: a mesh with bones has its own place and turn too
                if (ScriptObject* mesh = Field<ScriptObject*>(m, c, u"SkeletalMesh"); mesh && !Field<int32_t>(m, c, u"bForceRawOffset") && !FollowsParent(m, c))
                    own = (Matrix::FromRotationAndOrigin({}, Field<Vector>(m, *mesh, u"Origin")) * Matrix::FromRotationAndOrigin(Field<Rotator>(m, *mesh, u"RotOrigin"), {})) * own;
            world = own * parent;
            if (kind == Kind::Bones)
            {
                const auto length = [&](size_t i, size_t last, size_t first) { return MulAdd(world.m[i][last], world.m[i][last], MulAdd(world.m[i][2], world.m[i][2], world.m[i][first] * world.m[i][first])); };
                const Members atom = Inside(m, c, u"LocalToWorldBoneAtom");
                Matrix turn = world;
                turn.NormalizeAxes();
                atom.Get<Quaternion>(u"Rotation") = ToQuaternion(turn);
                atom.Get<Vector>(u"Translation") = { world.m[3][0], world.m[3][1], world.m[3][2] };
                atom.Get<float>(u"Scale") = std::sqrt(Greatest(length(0, 0, 1), Greatest(length(1, 1, 0), length(2, 0, 1))));
            }
            Field<float>(m, c, u"LocalToWorldDeterminant") = Determinant(world);
        }

        // 823EF390: a box and a ball around a thing that a matrix moves
        MeshBounds Moved(const MeshBounds& b, const Matrix& a)
        {
            const auto& m = a.m;
            const auto turned = [&](const Vector& v) {
                return Vector{ MulAdd(v.z, m[2][0], MulAdd(v.y, m[1][0], v.x * m[0][0])), MulAdd(v.x, m[0][1], MulAdd(v.z, m[2][1], v.y * m[1][1])), MulAdd(v.z, m[2][2], MulAdd(v.x, m[0][2], v.y * m[1][2])) };
            };
            MeshBounds r;
            const Vector o = turned(b.box.centre);
            r.box.centre = { o.x + m[3][0], o.y + m[3][1], o.z + m[3][2] };
            for (const float x : { -1.0f, 1.0f })
                for (const float y : { -1.0f, 1.0f })
                    for (const float z : { -1.0f, 1.0f })
                    {
                        const Vector& e = b.box.extent;
                        const Vector v{ e.x * x, e.y * y, e.z * z };
                        Vector corner = turned(v);
                        corner.z = MulAdd(v.z, m[2][2], MulAdd(v.y, m[1][2], v.x * m[0][2])); // in another order than for the centre
                        r.box.extent = { Greatest(corner.x, r.box.extent.x), Greatest(corner.y, r.box.extent.y), Greatest(corner.z, r.box.extent.z) };
                    }
            const auto length = [&](size_t i) { return MulAdd(m[i][0], m[i][0], MulAdd(m[i][2], m[i][2], m[i][1] * m[i][1])); };
            r.radius = std::sqrt(Greatest(length(0), Greatest(length(1), length(2)))) * b.radius;
            return r;
        }

        struct Corners
        {
            Vector low, high;
            bool any = false;
            void Add(const Vector& a, const Vector& b) // 823D46D8
            {
                const auto less = [](float x, float y) { return x - y >= 0.0f ? y : x; };
                low = any ? Vector{ less(low.x, a.x), less(low.y, a.y), less(low.z, a.z) } : a;
                high = any ? Vector{ Greatest(high.x, b.x), Greatest(high.y, b.y), Greatest(high.z, b.z) } : b;
                any = true;
            }
            MeshBounds Around() const // 823D4C38
            {
                MeshBounds r;
                r.box.extent = { (high.x - low.x) * 0.5f, (high.y - low.y) * 0.5f, (high.z - low.z) * 0.5f };
                r.box.centre = { r.box.extent.x + low.x, r.box.extent.y + low.y, r.box.extent.z + low.z };
                r.radius = std::sqrt(MulAdd(r.box.extent.z, r.box.extent.z, MulAdd(r.box.extent.x, r.box.extent.x, r.box.extent.y * r.box.extent.y)));
                return r;
            }
        };

        constexpr float kNothing = 0x1.a36e2ep-14f;

        // 8277E7F8: around a few bodies (an Object.KAggregateGeom) at `world`
        Corners BodiesAt(ScriptMachine& m, const Members& bodies, const Matrix& world, const Vector& scale)
        {
            const auto each_of = [&](const char16_t* list, const auto& use) {
                const ObjectVariable& v = *bodies.Type().by_name.at({ m.World().Names().Index(list), 0 });
                const auto& a = *reinterpret_cast<const ScriptArray*>(bodies.Data() + v.offset);
                for (int32_t i = 0; i < a.count; i++)
                    use(Members(m, *v.element->structure, a.data + size_t(i) * v.element->element_size));
            };
            Corners r;
            const auto add_box = [&](const Vector& a, const Vector& b, const Matrix& at) { // 8234FBF0
                for (const float x : { a.x, b.x })
                    for (const float y : { a.y, b.y })
                        for (const float z : { a.z, b.z })
                        {
                            const auto along = [&](size_t k) { return ((x * at.m[0][k] + y * at.m[1][k]) + z * at.m[2][k]) + at.m[3][k]; };
                            const Vector corner{ along(0), along(1), along(2) };
                            r.Add(corner, corner);
                        }
            };
            if (std::fabs(scale.x - scale.y) < kNothing && std::fabs(scale.y - scale.z) < kNothing)
            {
                const auto place = [&](const Members& body) {
                    Matrix at = body.Get<Matrix>(u"TM");
                    for (size_t k = 0; k < 3; k++)
                        at.m[3][k] *= scale.x;
                    return at * world;
                };
                each_of(u"SphereElems", [&](const Members& ball) { // 82782628
                    const Matrix at = place(ball);
                    const float radius = ball.Get<float>(u"Radius") * scale.x;
                    r.Add({ at.m[3][0] - radius, at.m[3][1] - radius, at.m[3][2] - radius }, { at.m[3][0] + radius, at.m[3][1] + radius, at.m[3][2] + radius });
                });
                each_of(u"BoxElems", [&](const Members& box) { // 827832A8
                    const Vector half{ box.Get<float>(u"X") * scale.x * 0.5f, box.Get<float>(u"Y") * scale.x * 0.5f, box.Get<float>(u"Z") * scale.x * 0.5f };
                    add_box({ -half.x, -half.y, -half.z }, half, place(box));
                });
                each_of(u"SphylElems", [&](const Members& capsule) { // 82784530
                    const Matrix at = place(capsule);
                    const float radius = capsule.Get<float>(u"Radius") * scale.x, half = capsule.Get<float>(u"Length") * scale.x * 0.5f;
                    const Vector reach{ std::fabs(at.m[2][0]) * half, std::fabs(at.m[2][1]) * half, std::fabs(at.m[2][2]) * half };
                    r.Add({ at.m[3][0] - reach.x - radius, at.m[3][1] - reach.y - radius, at.m[3][2] - reach.z - radius }, { at.m[3][0] + reach.x + radius, at.m[3][1] + reach.y + radius, at.m[3][2] + reach.z + radius });
                });
            }
            Matrix sizes;
            sizes.m[0][0] = scale.x, sizes.m[1][1] = scale.y, sizes.m[2][2] = scale.z, sizes.m[3][3] = 1.0f;
            const Matrix sized = sizes * world;
            each_of(u"ConvexElems", [&](const Members& hull) { // 82784E48
                const Members box = hull.Inside(u"ElemBox");
                if (box.Get<uint8_t>(u"IsValid"))
                    add_box(box.Get<Vector>(u"Min"), box.Get<Vector>(u"Max"), sized);
            });
            return r;
        }

        // Around the bodies that stand for a mesh when something runs into it
        Corners BodiesOf(ScriptMachine& m, const MeshShape& shape, ScriptObject& c)
        {
            if (!shape.bodies)
                throw NotWritten("the bodies of a mesh");
            Vector scale;
            const Matrix world = WithoutScale(m, c, scale);
            return BodiesAt(m, Inside(m, *shape.bodies, u"AggGeom"), world, scale);
        }

        // 827575A0: makes a box and ball large enough for more. The ball need not reach around it, as in the original.
        void Include(MeshBounds& now, const Corners& more)
        {
            if (!more.any)
                return;
            const MeshBounds other = more.Around();
            Corners both;
            for (const MeshBounds* b : { &std::as_const(now), &other })
                for (const float side : { -1.0f, 1.0f })
                {
                    const Vector corner{ b->box.centre.x + side * b->box.extent.x, b->box.centre.y + side * b->box.extent.y, b->box.centre.z + side * b->box.extent.z };
                    both.Add(corner, corner);
                }
            MeshBounds r = both.Around();
            const Vector &n = r.box.centre, &a = now.box.centre, &b = other.box.centre;
            const Vector to_a{ a.x - n.x, a.y - n.y, a.z - n.z }, to_b{ b.x - n.x, b.y - n.y, b.z - n.z };
            const float first = std::sqrt(MulAdd(to_a.y, to_a.y, MulAdd(to_a.x, to_a.x, to_a.z * to_a.z))) + now.radius;
            const float second = std::sqrt(MulAdd(to_b.z, to_b.z, MulAdd(to_b.y, to_b.y, to_b.x * to_b.x)));
            const float reach = Greatest(first, second);
            r.radius = r.radius - reach >= 0.0f ? reach : r.radius;
            now = r;
        }

        // 8270F928: where a bone is in the world. One that isn't there is at the world's own origin.
        Matrix BoneToWorld(ScriptMachine& m, ScriptObject& c, int32_t bone)
        {
            Matrix nowhere;
            nowhere.m[0][0] = nowhere.m[1][1] = nowhere.m[2][2] = nowhere.m[3][3] = 1.0f;
            ScriptObject* from = &c;
            if (ScriptObject* parent = Field<ScriptObject*>(m, c, u"ParentAnimComponent"))
            {
                const ScriptArray& map = Field<ScriptArray>(m, c, u"ParentBoneMap");
                if (uint32_t(bone) >= uint32_t(map.count))
                    return nowhere;
                bone = reinterpret_cast<const int32_t*>(map.data)[bone];
                from = parent;
            }
            const ScriptArray& all = Field<ScriptArray>(m, *from, u"SpaceBases");
            if (bone < 0 || bone >= all.count)
                return nowhere;
            const Members atom = InList(m, *from, u"SpaceBases", all, bone);
            return ToMatrix(atom.Get<Quaternion>(u"Rotation"), atom.Get<Vector>(u"Translation"), atom.Get<float>(u"Scale")) * Field<Matrix>(m, c, u"LocalToWorld");
        }

        // 8277A018: around the solid bodies that an Engine.PhysicsAsset gives a mesh's bones
        Corners BodiesOfBones(ScriptMachine& m, const EngineState& state, ScriptObject& asset, ScriptObject& c, const Vector& scale)
        {
            Corners r;
            const ScriptArray &bodies = Field<ScriptArray>(m, asset, u"BodySetup"), &chosen = Field<ScriptArray>(m, asset, u"BoundsBodies");
            const bool every = Field<bool>(m, c, u"bConsiderAllBodiesForBounds");
            for (int32_t i = 0; i < (every ? bodies.count : chosen.count); i++)
            {
                ScriptObject& body = *m.Use(reinterpret_cast<ScriptObject**>(bodies.data)[every ? i : reinterpret_cast<const int32_t*>(chosen.data)[i]]);
                const int32_t bone = BoneNamed(state, Field<ScriptObject*>(m, c, u"SkeletalMesh"), Field<ScriptName>(m, body, u"BoneName"));
                if (bone < 0)
                    continue;
                Matrix at = BoneToWorld(m, c, bone);
                const auto& a = at.m;
                const float size = MulAdd(MulSub(a[0][1], a[1][2], a[1][1] * a[0][2]), a[2][0], MulSub(MulSub(a[2][2], a[1][1], a[2][1] * a[1][2]), a[0][0], MulSub(a[2][2], a[0][1], a[2][1] * a[0][2]) * a[1][0]));
                if (!(std::fabs(size) > kNothing))
                    continue;
                at.NormalizeAxes();
                if (const Corners more = BodiesAt(m, Inside(m, body, u"AggGeom"), at, scale); more.any)
                    r.Add(more.low, more.high);
            }
            if (!r.any)
            {
                const Matrix& world = Field<Matrix>(m, c, u"LocalToWorld");
                const Vector here{ world.m[3][0], world.m[3][1], world.m[3][2] };
                r.Add(here, here);
            }
            return r;
        }

        // 82351358: between which values a curve goes from one of its points to the next
        void MeasureCurve(float from, float leaves, float begin, float to, float arrives, float end, bool bends, float& low, float& high)
        {
            low = from - to >= 0.0f ? to : from, high = from - to >= 0.0f ? from : to;
            if (!bends)
                return;
            const float least = low, most = high, time = end - begin;
            const float first = time * leaves, last = time * arrives, six = from * 6.0f, other = to * 6.0f;
            const float a = MulAdd(first + last, 3.0f, six) - other, b = other - (MulAdd(first, 4.0f, last * 2.0f) + six); // where it does not rise
            const float square = MulSub(b, b, a * first * 4.0f);
            if (square <= 0.0f)
                return;
            const float root = float(std::sqrt(double(square))), twice = a * 2.0f;
            const auto at = [&](float part, float lowest, float highest) {
                const float when = MulAdd(time, part, begin);
                if (when <= begin || when >= end)
                    return;
                const float two = part * part, three = two * part, thrice = two * 3.0f;
                const float value = MulAdd(three - two, last, MulAdd(MulAdd(three, -2.0f, thrice), to, MulAdd(LessMul(two, 2.0f, three) + part, first, (MulSub(three, 2.0f, thrice) + 1.0f) * from)));
                low = lowest - value >= 0.0f ? value : lowest, high = highest - value >= 0.0f ? highest : value;
            };
            at((root - b) / twice, least, most);
            at((-b - root) / twice, low, high);
        }
        // 82476920, 823515D8: the same for all of a way, if it has any points
        void MeasureWay(ScriptMachine& m, ScriptObject& c, Vector& low, Vector& high)
        {
            enum Mode : uint8_t { kLinear, kAuto, kConstant, kUser, kBreak, kAutoClamped }; // Core.Object.EInterpCurveMode
            const Members way = Inside(m, c, u"SplineInfo");
            const ScriptArray& points = way.Get<ScriptArray>(u"Points");
            const auto point = [&](int32_t i) { return way.InList(u"Points", i); };
            if (points.count > 0)
                low = high = point(0).Get<Vector>(u"OutVal");
            for (int32_t i = 1; i < points.count; i++)
            {
                const Members one = point(i - 1), next = point(i);
                const uint8_t mode = one.Get<uint8_t>(u"InterpMode");
                const bool bends = mode == kAuto || mode == kUser || mode == kBreak || mode == kAutoClamped;
                for (float Vector::*axis : { &Vector::x, &Vector::y, &Vector::z })
                {
                    float least = 0.0f, most = 0.0f;
                    MeasureCurve(one.Get<Vector>(u"OutVal").*axis, one.Get<Vector>(u"LeaveTangent").*axis, one.Get<float>(u"InVal"), next.Get<Vector>(u"OutVal").*axis, next.Get<Vector>(u"ArriveTangent").*axis, next.Get<float>(u"InVal"), bends, least, most);
                    low.*axis = low.*axis - least >= 0.0f ? least : low.*axis;
                    high.*axis = high.*axis - most >= 0.0f ? high.*axis : most;
                }
            }
        }

        // 8270F420; false if it stays as it is
        bool MeasureBones(ScriptMachine& m, const EngineState& state, ScriptObject& c, MeshBounds& now)
        {
            ScriptObject* owner = OwnerOf(m, c);
            if (!state.before_play && Field<int32_t>(m, c, u"FramesPhysicsAsleep") > 5 && owner && Field<uint8_t>(m, *owner, u"Physics") == 10)
                return false;
            ScriptObject* mesh = Field<ScriptObject*>(m, c, u"SkeletalMesh");
            if (!mesh)
                return true;
            const auto skeleton = state.skeletons.find(mesh);
            if (skeleton == state.skeletons.end())
                throw NotWritten("the bones of the mesh " + PlainText(mesh->path));
            const Vector& each = Field<Vector>(m, c, u"Scale3D");
            const float all = Field<float>(m, c, u"Scale");
            Vector scale{ each.x * all, each.y * all, each.z * all };
            if (owner)
            {
                const Vector& further = Field<Vector>(m, *owner, u"DrawScale3D");
                const float by = Field<float>(m, *owner, u"DrawScale");
                scale = { further.x * by * scale.x, further.y * by * scale.y, further.z * by * scale.z };
            }
            const int32_t posed = Field<ScriptArray>(m, c, u"SpaceBases").count;
            ScriptObject* asset = nullptr;
            if (std::fabs(scale.x - scale.y) < kNothing && std::fabs(scale.y - scale.z) < kNothing && size_t(posed) == skeleton->second.bones.size())
            {
                ScriptObject* parent = Field<ScriptObject*>(m, c, u"ParentAnimComponent");
                asset = Field<ScriptObject*>(m, *mesh, u"BoundsPreviewAsset");
                if (!asset)
                    asset = Field<ScriptObject*>(m, c, u"PhysicsAsset");
                if (!asset && parent)
                    asset = Field<ScriptObject*>(m, *parent, u"PhysicsAsset");
            }
            if (asset)
                now = BodiesOfBones(m, state, *asset, c, scale).Around();
            else
            {
                MeshBounds own = Field<MeshBounds>(m, *mesh, u"Bounds");
                const Vector& root = Field<Vector>(m, c, u"RootBoneTranslation");
                own.box.centre = { root.x + own.box.centre.x, root.y + own.box.centre.y, root.z + own.box.centre.z };
                now = Moved(own, Field<Matrix>(m, c, u"LocalToWorld"));
            }
            if (posed > 0 && skeleton->second.each_with_triangles)
                throw NotWritten("how large the triangles of a mesh's bones are");
            const float by = Field<float>(m, c, u"BoundsScale");
            for (float* v : { &now.box.extent.x, &now.box.extent.y, &now.box.extent.z, &now.radius })
                *v *= by;
            MeasureCloth(m, state, c, now);
            if (Inside(m, c, u"SoftBodySim").Get<int32_t>(u"Dummy"))
                throw NotWritten("how large a soft body is");
            return true;
        }

        // 825283B8
        MeshBounds Around(const std::vector<Vector>& points)
        {
            Corners all;
            for (const Vector& p : points)
                all.Add(p, p);
            MeshBounds r = all.any ? all.Around() : MeshBounds{};
            r.radius = 0.0f;
            for (const Vector& p : points)
            {
                const Vector away{ p.x - r.box.centre.x, p.y - r.box.centre.y, p.z - r.box.centre.z };
                r.radius = Greatest(r.radius, std::sqrt(MulAdd(away.x, away.x, MulAdd(away.z, away.z, away.y * away.y))));
            }
            return r;
        }

        MeshBounds AroundCopies(ScriptMachine& m, const EngineState& state, ScriptObject& c) // 828E0060
        {
            const ScriptArray& all = Field<ScriptArray>(m, c, u"LitInstances");
            Vector low, high;
            for (int32_t i = 0; i < all.count; i++)
            {
                const Vector at = InList(m, c, u"LitInstances", all, i).Get<Vector>(u"Location");
                if (!i)
                    low = high = at;
                for (float Vector::*axis : { &Vector::x, &Vector::y, &Vector::z })
                {
                    low.*axis = low.*axis - at.*axis >= 0.0f ? at.*axis : low.*axis;
                    high.*axis = high.*axis - at.*axis >= 0.0f ? high.*axis : at.*axis;
                }
            }
            if (const ScriptObject* const mesh = Field<ScriptObject*>(m, c, u"InstanceStaticMesh"))
            {
                const auto it = state.meshes.find(mesh);
                if (it == state.meshes.end())
                    throw NotWritten("the shape of a mesh");
                const float r = it->second.bounds.radius;
                low = { low.x - r, low.y - r, low.z - r }, high = { high.x + r, high.y + r, high.z + r };
            }
            MeshBounds now;
            for (float Vector::*axis : { &Vector::x, &Vector::y, &Vector::z }) // 823D4B88
            {
                const float half = (high.*axis - low.*axis) * 0.5f;
                now.box.extent.*axis = half, now.box.centre.*axis = low.*axis + half;
            }
            const Vector& e = now.box.extent;
            now.radius = std::sqrt(MulAdd(e.z, e.z, MulAdd(e.x, e.x, e.y * e.y)));
            return now;
        }

        // 829131D0: the lowest and highest place of each square of it, and how far its finer squares may be moved
        void MeasurePatches(ScriptMachine& m, const EngineState& state, ScriptObject& c)
        {
            ScriptObject* const actor = m.Use(Field<ScriptObject*>(m, c, u"Outer"));
            const auto it = state.grounds.find(actor);
            if (it == state.grounds.end())
                throw ScriptError("a part of the ground without the ground");
            const Ground& ground = it->second;
            const int32_t columns = Field<int32_t>(m, c, u"SectionSizeX"), rows = Field<int32_t>(m, c, u"SectionSizeY"), step = Field<int32_t>(m, *actor, u"MaxTesselationLevel");
            const int32_t left = Field<int32_t>(m, c, u"SectionBaseX"), top = Field<int32_t>(m, c, u"SectionBaseY");
            if (ground.width <= 0 || ground.height <= 0 || ground.heights.size() != size_t(ground.width) * size_t(ground.height))
                throw ScriptError("ground without its heights");
            const auto height = [&](int32_t x, int32_t y) { // 82911290, 82911478: outside of it that of its edge
                x = std::clamp(x, 0, ground.width - 1), y = std::clamp(y, 0, ground.height - 1);
                return (float(ground.heights[size_t(y) * size_t(ground.width) + size_t(x)]) - 32768.0f) * 0.0078125f;
            };
            ScriptArray& patches = Field<ScriptArray>(m, c, u"PatchBounds");
            ResizeArray(ElementOf(m, c, u"PatchBounds"), patches, 0);
            InsertInArray(ElementOf(m, c, u"PatchBounds"), patches, 0, rows * columns);
            for (int32_t i = 0; i < patches.count; i++)
            {
                const int32_t x = i % columns * step + left, y = i / columns * step + top;
                float low = 256.0f, high = -256.0f;
                for (int32_t k = 0; k <= step; k++)
                    for (int32_t j = 0; j <= step; j++)
                    {
                        const float z = height(x + j, y + k);
                        low = low - z >= 0.0f ? z : low, high = high - z >= 0.0f ? high : z;
                    }
                const Members patch = InList(m, c, u"PatchBounds", patches, i);
                patch.Get<float>(u"MinHeight") = low, patch.Get<float>(u"MaxHeight") = high;
                patch.Get<float>(u"MaxDisplacement") = float(std::max(step - 1, 0)); // as far as the last of its corners is from the first, less one
            }
        }

        MeshBounds AroundGround(ScriptMachine& m, const EngineState& state, ScriptObject& c) // 82912A08
        {
            const int32_t columns = Field<int32_t>(m, c, u"SectionSizeX"), rows = Field<int32_t>(m, c, u"SectionSizeY");
            const ScriptArray& patches = Field<ScriptArray>(m, c, u"PatchBounds");
            if (patches.count != rows * columns)
                MeasurePatches(m, state, c);
            ScriptObject* const ground = m.Use(Field<ScriptObject*>(m, c, u"Outer"));
            const int32_t step = Field<int32_t>(m, ground ? *ground : throw ScriptError("a part of the ground without the ground"), u"MaxTesselationLevel");
            Extremes all;
            for (int32_t y = 0; y < rows; y++)
                for (int32_t x = 0; x < columns; x++)
                {
                    const Members patch = InList(m, c, u"PatchBounds", patches, y * columns + x);
                    const float more = patch.Get<float>(u"MaxDisplacement");
                    Extremes one;
                    one.any = true;
                    one.low = { float(x * step) - more, float(y * step) - more, patch.Get<float>(u"MinHeight") };
                    one.high = { float(x * step + step) + more, float(y * step + step) + more, patch.Get<float>(u"MaxHeight") };
                    all.Add(one);
                }
            all = all.In(Field<Matrix>(m, c, u"LocalToWorld"));
            MeshBounds now;
            for (float Vector::*axis : { &Vector::x, &Vector::y, &Vector::z }) // 823D4B88
            {
                const float low = all.low.*axis - 1.0f, half = ((all.high.*axis + 1.0f) - low) * 0.5f;
                now.box.extent.*axis = half, now.box.centre.*axis = low + half;
            }
            const Vector& e = now.box.extent;
            now.radius = std::sqrt(MulAdd(e.z, e.z, MulAdd(e.x, e.x, e.y * e.y)));
            return now;
        }

        MeshBounds AroundWalls(ScriptMachine& m, const EngineState& state, ScriptObject& c) // 8261F730
        {
            const auto part = state.wall_parts.find(&c);
            if (part == state.wall_parts.end())
                throw ScriptError("walls that are in no package");
            m.Use(part->second.model);
            const auto model = state.walls.find(part->second.model);
            if (model == state.walls.end())
                return { { {}, { 262144.0f, 262144.0f, 262144.0f } }, std::sqrt(0x1.8p+37f) };
            Extremes all;
            for (const uint16_t n : part->second.nodes)
            {
                const BrushTree::Node& node = model->second.nodes.at(n);
                for (uint32_t i = 0; i < node.count; i++)
                    all.Add(model->second.corners.at(node.first + i));
            }
            all = all.In(Field<Matrix>(m, c, u"LocalToWorld"));
            MeshBounds now;
            for (float Vector::*axis : { &Vector::x, &Vector::y, &Vector::z }) // 823D4B88
            {
                const float half = (all.high.*axis - all.low.*axis) * 0.5f;
                now.box.extent.*axis = half, now.box.centre.*axis = all.low.*axis + half;
            }
            const Vector& e = now.box.extent;
            now.radius = std::sqrt(MulAdd(e.z, e.z, MulAdd(e.x, e.x, e.y * e.y)));
            return now;
        }

        // Function 360: how large it is.
        void Measure(ScriptMachine& m, const EngineState& state, ScriptObject& c, Kind kind)
        {
            MeshBounds now{ { {}, { 262144.0f, 262144.0f, 262144.0f } }, std::sqrt(0x1.8p+37f) }; // 8244A208: the whole world
            if (kind == Kind::Cylinder)                                                           // 8244D168
            {
                const Matrix& world = Field<Matrix>(m, c, u"LocalToWorld");
                const float r = Field<float>(m, c, u"CollisionRadius"), h = Field<float>(m, c, u"CollisionHeight");
                now = { { { world.m[3][0], world.m[3][1], world.m[3][2] }, { r, r, h } }, std::sqrt(MulAdd(r, r, MulAdd(h, h, r * r))) };
            }
            else if (kind == Kind::Brush) // 8251A288
            {
                const ScriptObject* model = Field<ScriptObject*>(m, c, u"Brush");
                if (const auto it = state.brushes.find(model); it != state.brushes.end())
                    now = Moved(Around(it->second), Field<Matrix>(m, c, u"LocalToWorld"));
            }
            else if (kind == Kind::Effect)
                now = MeasureEffect(m, state, c);
            else if (kind == Kind::Copies)
                now = AroundCopies(m, state, c);
            else if (kind == Kind::Ball) // 823DA670
            {
                const float r = Field<float>(m, c, Is(m, c, u"Engine.DrawSphereComponent") ? u"SphereRadius" : u"ImpulseRadius");
                now = Moved({ { {}, { r, r, r } }, r }, Field<Matrix>(m, c, u"LocalToWorld"));
            }
            else if (kind == Kind::Spline) // 82474340
            {
                const Matrix& world = Field<Matrix>(m, c, u"LocalToWorld");
                Vector low{ world.m[3][0], world.m[3][1], world.m[3][2] }, high = low;
                MeasureWay(m, c, low, high);
                for (float Vector::*axis : { &Vector::x, &Vector::y, &Vector::z }) // 823D4B88
                {
                    const float half = (high.*axis - low.*axis) * 0.5f;
                    now.box.extent.*axis = half, now.box.centre.*axis = low.*axis + half;
                }
                const Vector& e = now.box.extent;
                now.radius = std::sqrt(MulAdd(e.z, e.z, MulAdd(e.x, e.x, e.y * e.y)));
            }
            else if (kind == Kind::Pyramid) // 823DA238: whatever it looks at
            {
                const Matrix& world = Field<Matrix>(m, c, u"LocalToWorld");
                const float far = Field<float>(m, c, u"FrustumEndDist");
                const auto middle = [&](size_t i) { return MulAdd((world.m[2][i] + world.m[1][i]) + world.m[0][i], 0.0f, world.m[3][i]); };
                now = { { { middle(0), middle(1), middle(2) }, { far, far, far } }, far };
            }
            else if (kind == Kind::Water)
                now = MeasureWater(m, c);
            else if (kind == Kind::Ground)
                now = AroundGround(m, state, c);
            else if (kind == Kind::Walls)
                now = AroundWalls(m, state, c);
            else if (kind == Kind::Decal)
                now = std::bit_cast<MeshBounds>(MeasureMark(m, c));
            else if (kind == Kind::Sprite) // 82483E20
            {
                ScriptObject *const owner = m.Use(OwnerOf(m, c)), *const picture = m.Use(Field<ScriptObject*>(m, c, u"Sprite"));
                const float larger = picture ? float(std::max(Field<int32_t>(m, *picture, u"SizeX"), Field<int32_t>(m, *picture, u"SizeY"))) : 1.0f, size = larger * (owner ? Field<float>(m, *owner, u"DrawScale") : 1.0f);
                const Matrix& world = Field<Matrix>(m, c, u"LocalToWorld");
                now = { { { world.m[3][0], world.m[3][1], world.m[3][2] }, { size, size, size } }, std::sqrt(size * size * 3.0f) };
            }
            else if (kind == Kind::Flare) // 828E65D0
            {
                if (ScriptObject* const of = m.Use(Field<ScriptObject*>(m, c, u"Template")); of && Field<bool>(m, *of, u"bUseFixedRelativeBoundingBox"))
                {
                    const Members box = Inside(m, *of, u"FixedRelativeBoundingBox");
                    box.Get<uint8_t>(u"IsValid") = 1;
                    now = MeasureBox(box, Field<Matrix>(m, c, u"LocalToWorld"));
                }
            }
            else if (kind == Kind::Bones)
            {
                if (!MeasureBones(m, state, c, now))
                    return;
            }
            else if (const ScriptObject* mesh = kind == Kind::Mesh ? Field<ScriptObject*>(m, c, u"StaticMesh") : nullptr) // 82745F00
            {
                const auto it = state.meshes.find(mesh);
                if (it == state.meshes.end())
                    throw NotWritten("the shape of a mesh");
                if (const std::optional<MeshBounds> around = it->second.pieces.empty() ? std::nullopt : AroundPieces(m, state, c))
                {
                    Field<MeshBounds>(m, c, u"Bounds") = *around;
                    return;
                }
                now = Moved(it->second.bounds, Field<Matrix>(m, c, u"LocalToWorld"));
                if (it->second.has_simple)
                    Include(now, BodiesOf(m, it->second, c));
                const float by = Field<float>(m, c, u"BoundsScale");
                for (float* v : { &now.box.extent.x, &now.box.extent.y, &now.box.extent.z, &now.radius })
                    *v = (*v + 1.0f) * by;
            }
            static_assert(sizeof(MeshBounds) == 7 * sizeof(float));
            Field<MeshBounds>(m, c, u"Bounds") = now;
        }

        void PutInTree(ScriptMachine& m, EngineState& state, ScriptObject& c)
        {
            ScriptObject* owner = OwnerOf(m, c);
            if (!Field<bool>(m, c, u"CollideActors") || (owner && !Field<bool>(m, *owner, u"bCollideActors")))
                return;
            const bool moves = (!state.before_play && !state.level_enters && !(owner && Field<bool>(m, *owner, u"bStatic"))) || (owner && Field<bool>(m, *owner, u"bForceOctreeSNFilter"));
            std::vector<ScriptObject*> gathered;
            if (state.tree.Add(c, Field<MeshBounds>(m, c, u"Bounds").box, moves, &gathered))
            {
                Field<bool>(m, c, u"bWasSNFiltered") = moves;
                for (ScriptObject* o : gathered)
                    Field<bool>(m, *o, u"bWasSNFiltered") = true;
            }
            else if (owner)
                Field<bool>(m, *owner, u"bComponentOutsideWorld") = true;
        }

        bool Casts(ScriptMachine& m, ScriptObject& c) { return Field<bool>(m, c, u"CastShadow") && Field<bool>(m, c, u"bCastDynamicShadow"); }

        // Function 316: whether there is anything to put into the world.
        bool Valid(ScriptMachine& m, const EngineState& state, ScriptObject& c, Kind kind)
        {
            if (c.pending_kill)
                return false;
            if (kind == Kind::Bones) // 8270A8F8
                return Field<ScriptObject*>(m, c, u"SkeletalMesh") != nullptr;
            if (kind == Kind::Brush) // 82519FD8
            {
                const ScriptObject* model = Field<ScriptObject*>(m, c, u"Brush");
                return model && !model->pending_kill;
            }
            if (kind != Kind::Mesh) // 824ABB08
                return true;
            const ScriptObject* mesh = Field<ScriptObject*>(m, c, u"StaticMesh"); // 827460B8
            if (!mesh)
                return false;
            const auto it = state.meshes.find(mesh);
            if (it == state.meshes.end())
                throw NotWritten("the shape of a mesh");
            return it->second.can_be_drawn;
        }

        // 826B8900, 826B2B08: numbers that a camera can work with
        constexpr Matrix kLooks{ { std::array{ 0.0f, 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } } }; // a picture's right, up and depth

        void BoundView(ScriptMachine& m, ScriptObject& c)
        {
            float &nearest = Field<float>(m, c, u"NearPlane"), &farthest = Field<float>(m, c, u"FarPlane"), &angle = Field<float>(m, c, u"FieldOfView");
            nearest = nearest - 1.0f >= 0.0f ? nearest : 1.0f;
            if (farthest > 0.0f)
                farthest = farthest < nearest ? nearest : farthest < std::numeric_limits<float>::max() ? farthest : std::numeric_limits<float>::max();
            angle = angle < 1.0f ? 1.0f : angle < 179.0f ? angle : 179.0f;
            if (Field<bool>(m, c, u"bEnablePostProcess") && Field<ScriptObject*>(m, c, u"PostProcess"))
                throw NotWritten("a camera of its own with effects for its picture");
        }

        // Function 288 of such a camera, 826B8C68: it only follows when it takes its next picture
        void SetViewParent(ScriptMachine& m, const EngineState& state, ScriptObject& c, const Matrix& parent)
        {
            if (!Field<bool>(m, c, u"bForceUpdate") && Field<float>(m, *Steps::WorldInfo(state), u"RealTimeSeconds") - Field<float>(m, c, u"LastUpdateTime") < 1.0f / Field<float>(m, c, u"FrameRate"))
                return;
            if (!Field<bool>(m, c, u"bUpdateMatrices"))
                return;
            Matrix by = parent;
            if (Field<bool>(m, c, u"AbsoluteTranslation"))
                by.m[3][0] = by.m[3][1] = by.m[3][2] = 0.0f;
            if (Field<bool>(m, c, u"AbsoluteRotation"))
            {
                const auto length = [&](int column) {
                    return std::sqrt(MulAdd(by.m[2][column], by.m[2][column], MulAdd(by.m[0][column], by.m[0][column], by.m[1][column] * by.m[1][column])));
                };
                const float sizes[] = { length(0), length(1), length(2) };
                for (int row = 0; row < 3; row++)
                    for (int column = 0; column < 3; column++)
                        by.m[row][column] = row == column ? sizes[row] : 0.0f;
            }
            const Matrix place = Transform({ 1.0f, 1.0f, 1.0f }, ToRotator(Field<Vector>(m, c, u"Rotation")), Field<Vector>(m, c, u"Translation")); // "Rotation" is where it looks
            Field<Matrix>(m, c, u"ViewMatrix") = (place * by).Inverse() * kLooks;
        }

        // The renderer takes in such a camera when it enters and when it moves, which counts as a picture. Function 340, 826B92D0 and 826B9000
        void ShowView(ScriptMachine& m, const EngineState& state, ScriptObject& c)
        {
            if (!Field<uint32_t>(m, c, u"Scene") || !Field<bool>(m, c, u"bEnabled"))
                return;
            const float now = Field<float>(m, *Steps::WorldInfo(state), u"RealTimeSeconds");
            float& last = Field<float>(m, c, u"LastUpdateTime");
            if (!Field<bool>(m, c, u"bForceUpdate") && now - last < 1.0f / Field<float>(m, c, u"FrameRate"))
                return;
            Field<bool>(m, c, u"bForceUpdate") = false;
            last = now;
            if (!Field<bool>(m, c, u"bUpdateMatrices"))
                return;
            if (!Field<bool>(m, c, u"bUseOrthogonalProjection"))
                throw NotWritten("a camera of its own that sees things smaller when they are farther away");
            const float nearest = Field<float>(m, c, u"NearPlane"), deep = Field<float>(m, c, u"FarPlane") - nearest, size = float(Field<int32_t>(m, c, u"FrustumSize"));
            Matrix seen{};
            seen.m[0][0] = seen.m[1][1] = 1.0f / size;
            seen.m[2][2] = 1.0f / deep;
            seen.m[3][2] = -(seen.m[2][2] / deep * nearest); // divided once too often
            seen.m[3][3] = 1.0f;
            Field<Matrix>(m, c, u"ProjMatrix") = seen;
        }

        // How a camera whose picture is a texture sees, which the renderer wants to know. Function 340, 826B3480 and 826B3300
        void ShowLook(ScriptMachine& m, EngineState& state, ScriptObject& c)
        {
            constexpr float kLess = 0.999f;
            if (!Field<uint32_t>(m, c, u"Scene") || !Field<bool>(m, c, u"bEnabled") || !Field<bool>(m, c, u"bUpdateMatrices"))
                return;
            const std::array<float, 2> screen = FilmsOf(state).screen.value_or(std::array{ 1280.0f, 720.0f });
            ScriptObject* const picture = m.Use(Field<ScriptObject*>(m, c, u"TextureTarget"));
            const float wide = picture ? float(Field<int32_t>(m, *picture, u"SizeX")) : screen[0], high = picture ? float(Field<int32_t>(m, *picture, u"SizeY")) : screen[1];
            const float nearest = Field<float>(m, c, u"NearPlane"), farthest = Field<float>(m, c, u"FarPlane");
            const float slope = float(std::tan(double(Field<float>(m, c, u"FieldOfView") * 0.008726646192371845f))); // of half the angle
            Matrix seen{};
            seen.m[0][0] = 1.0f / slope;
            seen.m[1][1] = 1.0f / high / slope * wide;
            seen.m[2][2] = farthest > 0.0f ? farthest / (farthest - nearest) : kLess;      // 826BC060, 826A2E30: as far as anything goes
            seen.m[3][2] = farthest > 0.0f ? -(seen.m[2][2] * nearest) : nearest * -kLess;
            seen.m[2][3] = 1.0f;
            Field<Matrix>(m, c, u"ProjMatrix") = seen;
        }

        // Function 292: 8244A420, 82746120, 824ABB40
        // 823E3AF0, 823E3BE0, 823E3E18, 823E3F38: the meshes whose shape the fog has know it
        void FillShapes(ScriptMachine& m, ScriptObject& fog, ScriptObject* with)
        {
            ScriptObject* const owner = OwnerOf(m, fog);
            if (!owner || !Is(m, *owner, u"Engine.FogVolumeDensityInfo"))
                throw ScriptError("fog in a shape that belongs to something else");
            if (ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, *owner, u"AutomaticMeshComponent")))
                Field<ScriptObject*>(m, *mesh, u"FogVolumeComponent") = with;
            const ScriptArray& others = Field<ScriptArray>(m, fog, u"FogVolumeActors");
            for (int32_t i = 0; i < others.count; i++)
                if (ScriptObject* const other = m.Use(reinterpret_cast<ScriptObject**>(others.data)[i]))
                {
                    const ScriptArray& parts = Field<ScriptArray>(m, *other, u"Components");
                    for (int32_t k = 0; k < parts.count; k++)
                        if (ScriptObject* const part = m.Use(reinterpret_cast<ScriptObject**>(parts.data)[k]); part && Is(m, *part, u"Engine.PrimitiveComponent"))
                            Field<ScriptObject*>(m, *part, u"FogVolumeComponent") = with;
                }
        }

        // 823E3E18, 823E43F0, 823E4610: the shape is painted with the fog, unless its owner has none of its own
        void EnterHaze(ScriptMachine& m, EngineState& state, ScriptObject& fog)
        {
            if (Field<bool>(m, fog, u"bEnabled"))
            {
                ScriptObject* const owner = OwnerOf(m, fog);
                if (!owner || !Is(m, *owner, u"Engine.FogVolumeDensityInfo"))
                    throw ScriptError("fog in a shape that belongs to something else");
                if (ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, *owner, u"AutomaticMeshComponent")))
                {
                    ScriptObject* const material = m.Use(Field<ScriptObject*>(m, fog, u"FogMaterial"));
                    if (material && Is(m, *material, u"Engine.MaterialInstanceTimeVarying"))
                        throw NotWritten("fog of a material that changes over time"); // 824251D0
                    if (material && Is(m, *material, u"Engine.MaterialInstanceConstant"))
                    {
                        const Members colour = Inside(m, fog, u"SimpleLightColor");
                        SetMaterialColour(m, *material, m.NameFrom(u"EmissiveColor"), { colour.Get<float>(u"R"), colour.Get<float>(u"G"), colour.Get<float>(u"B"), colour.Get<float>(u"A") });
                    }
                    PaintMesh(m, state, *mesh, 0, material ? material : m.Use(Field<ScriptObject*>(m, fog, u"DefaultFogVolumeMaterial")));
                }
                FillShapes(m, fog, &fog);
            }
            for (const auto& [kind, preview, size] : { std::tuple{ u"Engine.FogVolumeSphericalDensityComponent", u"PreviewSphereRadius", u"SphereRadius" }, { u"Engine.FogVolumeConeDensityComponent", u"PreviewCone", u"ConeRadius" } })
                if (Is(m, fog, kind) && Field<ScriptObject*>(m, fog, preview))
                    throw NotWritten("the lines that show an editor how far fog goes");
        }

        // How the fog of a shape grows denser follows its owner. Function 288: 823E4200, 823E43B8, 823E4530
        void PlaceHaze(ScriptMachine& m, ScriptObject& fog, const Matrix& at)
        {
            const Vector place{ at.m[3][0], at.m[3][1], at.m[3][2] };
            const auto to = [&](size_t row) { // where one of the owner's axes looks
                const auto along = [&](size_t i) { return MulAdd(at.m[(row + 1) % 3][i] + at.m[(row + 2) % 3][i] + at.m[3][i], 0.0f, at.m[row][i]); };
                Vector axis{ along(0), along(1), along(2) };
                axis.Normalize(kSmall);
                return axis;
            };
            if (Is(m, fog, u"Engine.FogVolumeLinearHalfspaceDensityComponent"))
            {
                const Vector up = to(2);
                const Members plane = Inside(m, fog, u"HalfspacePlane");
                plane.Get<float>(u"X") = up.x, plane.Get<float>(u"Y") = up.y, plane.Get<float>(u"Z") = up.z, plane.Get<float>(u"W") = -place.z;
            }
            else if (Is(m, fog, u"Engine.FogVolumeSphericalDensityComponent"))
                Field<Vector>(m, fog, u"SphereCenter") = place;
            else if (Is(m, fog, u"Engine.FogVolumeConeDensityComponent"))
                Field<Vector>(m, fog, u"ConeVertex") = place, Field<Vector>(m, fog, u"ConeAxis") = to(0);
        }

        void Enter(ScriptMachine& m, EngineState& state, ScriptObject& c, Kind kind)
        {
            ScriptObject* owner = OwnerOf(m, c);
            if (kind == Kind::View || kind == Kind::Look) // 826B3128
                BoundView(m, c);
            if (owner && Is(m, c, u"Engine.FogVolumeSphericalDensityComponent")) // 823E43F0
            {
                const Vector& each = Field<Vector>(m, *owner, u"DrawScale3D");
                Field<float>(m, c, u"SphereRadius") = (each.z + each.y + each.x) * Field<float>(m, *owner, u"DrawScale") * 200.0f;
            }
            if (OnlyKnown(kind))
            {
                Field<bool>(m, c, u"bAttached") = true;
                if (owner)
                    Add(m, *owner, u"AllComponents", c);
                if (kind == Kind::Sound && Field<bool>(m, c, u"bAutoPlay")) // 8250B968
                    StartSound(m, state, c);
                if (kind == Kind::Mark) // 82ACDBB8
                    EnterMap(m, state, c);
                if (kind == Kind::Light)
                    EnterLight(m, state, c);
                if (kind == Kind::View)
                    ShowView(m, state, c);
                if (kind == Kind::Look)
                    ShowLook(m, state, c);
                if (kind == Kind::Lights)
                    EnterSurroundings(m, state, c);
                if (kind == Kind::Haze)
                    EnterHaze(m, state, c);
                return;
            }
            const bool shatters = kind == Kind::Mesh && Is(m, c, u"Engine.FracturedBaseComponent") && Field<ScriptObject*>(m, c, u"StaticMesh");
            if (shatters)
                PreparePieces(m, state, c);
            if (kind == Kind::Mesh)
            {
                if (Field<ScriptArray>(m, c, u"LODData").count > 0 && !Field<bool>(m, c, u"bUsePrecomputedShadows"))
                    throw NotWritten("a mesh that forgets its stored light");
                uint8_t& group = Field<uint8_t>(m, c, u"TickGroup");
                group = group < 2 ? !Field<bool>(m, c, u"BlockActors") : 2;
            }
            if (kind == Kind::Bones)
                PrepareDetails(m, state, c);
            const bool with_light = kind == Kind::Effect && BeforeEffectEnters(m, state, c); // 828A91E8
            if (kind == Kind::Decal)
                BeforeMarkEnters(m, c);
            if (kind == Kind::Flare) // 828E6598
                FillFlare(m, c, false);

            const Members channels = Inside(m, c, u"LightingChannels");
            const auto other_channels = [&] {
                bool any = false;
                for (const auto& [name, variable] : channels.Type().by_name)
                    any = any || (variable->type == VariableType::Bool && m.World().Names().Text(name.index) != u"bInitialized" && m.World().Names().Text(name.index) != u"Flashlight" && *reinterpret_cast<const bool*>(channels.Data() + variable->offset));
                return any;
            };
            if (!channels.Get<bool>(u"bInitialized") || (Field<bool>(m, c, u"bAcceptsLights") && !other_channels()))
            {
                const bool still = Field<bool>(m, c, u"bUsePrecomputedShadows");
                channels.Get<bool>(u"Static") = still;
                if (!Field<bool>(m, c, u"bDontForceEnableDynamicChannel"))
                    channels.Get<bool>(u"Dynamic") = !still;
                channels.Get<bool>(u"bInitialized") = true;
                channels.Get<bool>(u"CompositeDynamic") = false;
            }

            float& distance = Field<float>(m, c, u"CachedMaxDrawDistance");
            if (distance == 0.0f && Field<float>(m, c, u"MaxDrawDistance") > 0.0f)
                distance = Field<float>(m, c, u"MaxDrawDistance");
            Field<bool>(m, c, u"bAttached") = true;
            if (owner)
                Add(m, *owner, u"AllComponents", c);
            Place(m, c, kind);
            Measure(m, state, c, kind);
            PutInTree(m, state, c);
            if (ScriptObject* lights = Field<ScriptObject*>(m, c, u"LightEnvironment"))
                Add(m, *lights, u"AffectedComponents", c);

            // Its shadow belongs to that of what its actor stands on.
            if (!Field<bool>(m, c, u"bHasExplicitShadowParent") && owner && Field<bool>(m, *owner, u"bShadowParented") && Casts(m, c))
            {
                ScriptObject* base = Field<ScriptObject*>(m, *owner, u"Base");
                ScriptObject*& parent = Field<ScriptObject*>(m, c, u"ShadowParent");
                if (ScriptObject* bones = Field<ScriptObject*>(m, *owner, u"BaseSkelComponent"))
                    parent = bones;
                else if (base)
                {
                    parent = nullptr;
                    const ScriptArray& list = Field<ScriptArray>(m, *base, u"Components");
                    for (int32_t i = 0; i < list.count && !parent; i++)
                        if (ScriptObject* o = reinterpret_cast<ScriptObject**>(list.data)[i]; o && Is(m, *o, u"Engine.PrimitiveComponent") && Casts(m, *o))
                            parent = o;
                }
            }
            if (ScriptObject* const of = kind == Kind::Flare && IsDrawn(m, state, c) ? m.Use(Field<ScriptObject*>(m, c, u"Template")) : nullptr) // 828E70B0
            {
                Field<uint8_t>(m, c, u"DepthPriorityGroup") = Field<uint8_t>(m, *of, u"ReflectionsDPG");
                for (const char16_t* name : { u"OuterCone", u"InnerCone", u"ConeFudgeFactor", u"Radius" })
                    Field<float>(m, c, name) = Field<float>(m, *of, name);
                if (Field<bool>(m, c, u"bAutoActivate"))
                    Field<bool>(m, c, u"bIsActive") = true;
            }
            SurfaceReturns(m, state, c);
            if (kind == Kind::Ball && !Is(m, c, u"Engine.DrawSphereComponent")) // 8279A028
                if (ScriptObject* const shown = m.Use(Field<ScriptObject*>(m, c, u"PreviewSphere")))
                    Field<float>(m, *shown, u"SphereRadius") = Field<float>(m, c, u"ImpulseRadius");
            if (shatters)
                MeasureHeights(m, state, c);
            if (kind == Kind::Bones)
                WakeMesh(m, state, c);
            if (kind == Kind::Decal)
                AfterMarkEntered(m, state, c);
            if (kind == Kind::Effect)
            {
                DrawEffect(m, state, c);
                AfterEffectEntered(m, state, c, with_light);
            }
            if (kind == Kind::Water && !state.waters.contains(&c)) // 828EFD60
                MakeWater(m, state, c, false);
        }

        // Function 300: 8244A910, 824ABB88
        // `returns`: only while something about it changes.
        void Leave(ScriptMachine& m, EngineState& state, ScriptObject& c, Kind kind, bool returns)
        {
            if (kind == Kind::Effect)
                BeforeEffectLeaves(m, state, c);
            if (kind == Kind::Grades)
                LeaveWithGrades(m, state, c);
            if (kind == Kind::Mesh && Is(m, c, u"Engine.FracturedStaticMeshComponent") && Field<ScriptObject*>(m, c, u"StaticMesh") && Field<ScriptArray>(m, c, u"DecalList").count) // 825B9068
                throw NotWritten("marks on a mesh that can shatter");
            if (kind == Kind::Mark && !returns) // 82ACDC48
                LeaveMap(m, state, c);
            if (kind == Kind::Bones && !returns && Field<bool>(m, c, u"bNeedsToDeleteHitMask"))
                throw NotWritten("the marks of hits on a mesh");
            if (kind == Kind::Decal)
                TakeOffSurfaces(m, state, c);
            ScriptObject* owner = OwnerOf(m, c);
            if (!OnlyKnown(kind))
            {
                SurfaceLeaves(m, state, c, returns);
                if (owner && Field<bool>(m, *owner, u"bShadowParented") && !Field<bool>(m, c, u"bHasExplicitShadowParent"))
                    Field<ScriptObject*>(m, c, u"ShadowParent") = nullptr;
                state.tree.Remove(c);
                if (ScriptObject*& before = Field<ScriptObject*>(m, c, u"PreviousLightEnvironment"))
                {
                    RemoveQuickly(m, *before, u"AffectedComponents", c);
                    before = nullptr;
                }
                else if (ScriptObject* lights = Field<ScriptObject*>(m, c, u"LightEnvironment"))
                    RemoveQuickly(m, *lights, u"AffectedComponents", c);
            }
            if (kind == Kind::Sound && !returns && (!owner || Field<bool>(m, c, u"bStopWhenOwnerDestroyed"))) // 8250BA90
                RewindSound(m, state, c);
            Field<bool>(m, c, u"bAttached") = false;
            if (owner)
                Remove(m, *owner, u"AllComponents", c);
            if (kind == Kind::Bones)
                PutMeshAway(m, state, c, returns);
            if (kind == Kind::Light)
                LeaveLight(m, state, c);
            if (kind == Kind::Lights)
                LeaveSurroundings(m, state, c);
            if (kind == Kind::Haze)
                FillShapes(m, c, nullptr);
        }

        // 82707AC0
        void BeforeBones(ScriptMachine& m, EngineState& state, ScriptObject& c)
        {
            ScriptObject* world = Steps::WorldInfo(state);
            Field<bool>(m, c, u"bRecentlyRendered") = Field<float>(m, c, u"LastRenderTime") > Field<float>(m, *world, u"TimeSeconds") - 1.0f;
            if (FollowsParent(m, c))
                Field<Matrix>(m, c, u"CachedParentToWorld") = Field<Matrix>(m, *Field<ScriptObject*>(m, c, u"ParentAnimComponent"), u"LocalToWorld");
            // While what depends on the world's actors follows them, solid bodies move the bones
            if (bool& blended = Field<bool>(m, c, u"bHasHadPhysicsBlendedIn"); Field<ScriptObject*>(m, c, u"PhysicsAssetInstance") && !blended && state.ticking && state.ticked_late)
            {
                if (Field<bool>(m, c, u"bRecentlyRendered") || Field<bool>(m, c, u"bUpdateSkelWhenNotRendered"))
                    BlendBones(m, state, c);
                blended = true;
            }
        }

        // Functions 288 and 296 (824ABC68): it is somewhere else now.
        void Move(ScriptMachine& m, EngineState& state, ScriptObject& c, Kind kind)
        {
            if (kind == Kind::Haze) // 823E3F38
                FillShapes(m, c, Field<bool>(m, c, u"bEnabled") ? &c : nullptr);
            if (!Field<bool>(m, c, u"bAttached"))
                return;
            if (kind == Kind::Light)
                MoveLight(m, state, c);
            if (kind == Kind::View)
                ShowView(m, state, c);
            if (kind == Kind::Look) // 826B2CC0
                ShowLook(m, state, c);
            if (kind == Kind::Lights)
                MoveSurroundings(m, state, c);
            if (OnlyKnown(kind) || (kind == Kind::Effect && !Field<bool>(m, c, u"bIsActive"))) // 828A9580
                return;
            if (kind == Kind::Bones && Is(m, c, u"SHGame.PushableObjectSkelComp"))
                FollowPushedBody(m, state, c);
            if (kind == Kind::Bones)
                BeforeMeshMoves(m, state, c), BeforeBones(m, state, c);
            Place(m, c, kind);
            Measure(m, state, c, kind);
            ScriptObject* owner = OwnerOf(m, c);
            if (Field<bool>(m, c, u"CollideActors") && (!owner || Field<bool>(m, *owner, u"bCollideActors")))
            {
                state.tree.Remove(c);
                PutInTree(m, state, c);
            }
            LeadBody(m, state, c);
            if (kind == Kind::Effect)
                DrawEffect(m, state, c);
            if (kind == Kind::Mesh && Is(m, c, u"Engine.FracturedBaseComponent"))
                MovePieces(m, state, c);
            if (kind == Kind::Decal)
                AfterMarkMoved(m, state, c);
            if (kind != Kind::Bones)
                return;
            // While the actors tick, its bodies may still move the bones: what hangs on them follows later.
            ScriptObject* parent = Field<ScriptObject*>(m, c, u"ParentAnimComponent");
            const bool solid = Field<ScriptObject*>(m, c, u"PhysicsAssetInstance") || (parent && Field<ScriptObject*>(m, *parent, u"PhysicsAssetInstance"));
            const bool later = solid && state.ticking && !state.ticked_late;
            if (later)
                Field<bool>(m, c, u"bNeedsUpdateTransform") = true;
            if (!later || Field<bool>(m, c, u"bForceUpdateAttachmentsInTick"))
                CarryWithBones(m, state, c);
            AfterMeshMoved(m, state, c);
        }

        void SetParent(ScriptMachine& m, const EngineState& state, ScriptObject& c, Kind kind, const Matrix& parent) // function 288
        {
            if (kind == Kind::View)
                return SetViewParent(m, state, c, parent);
            if (kind == Kind::Look) // 826B31A0
            {
                if (Field<bool>(m, c, u"bUpdateMatrices"))
                    Field<Matrix>(m, c, u"ViewMatrix") = parent.Inverse() * kLooks;
                return;
            }
            if (kind == Kind::Smear) // 824658F8
            {
                Field<Matrix>(m, c, u"LocalToWorld") = parent;
                return;
            }
            if (kind == Kind::Haze)
                PlaceHaze(m, c, parent);
            else if (kind == Kind::Fog) // 823F2B78
                Field<float>(m, c, u"Height") = parent.m[3][2];
            else if (kind == Kind::Light)
                PlaceLight(m, c, parent);
            else if (kind == Kind::Decal)
                SetMarkParent(m, c, parent);
            else if (kind == Kind::Ground) // 82913460: each part has its own place
                Field<Matrix>(m, c, u"CachedParentToWorld") = Matrix::FromRotationAndOrigin({}, { float(Field<int32_t>(m, c, u"SectionBaseX")), float(Field<int32_t>(m, c, u"SectionBaseY")), 0.0f }) * parent;
            else if (kind == Kind::Sound) // 8250BEE8
                Field<Vector>(m, c, u"ComponentLocation") = { parent.m[3][0], parent.m[3][1], parent.m[3][2] };
            else if (!OnlyKnown(kind) && !(kind == Kind::Bones && FollowsParent(m, c))) // 82709DB0
                Field<Matrix>(m, c, u"CachedParentToWorld") = parent;
        }
        void MoveWithParent(ScriptMachine& m, EngineState& state, ScriptObject& c, Kind kind, const Matrix& parent)
        {
            SetParent(m, state, c, kind, parent);
            if (kind == Kind::Picture && Is(m, c, u"SHGame.SHUVLightComponent") && Field<bool>(m, c, u"bEnabled"))
                MoveUltraviolet(m, state, c);
        }

        // 823D3330, 823D3278: takes a component out while something about it changes.
        class OutOfWorld
        {
        public:
            OutOfWorld(ScriptMachine& m, EngineState& state, ScriptObject& c) : m_machine(m), m_state(state), m_component(c), m_kind(KindOf(m, c))
            {
                const bool attached = Field<bool>(m, c, u"bAttached");
                m_scene = Field<uint32_t>(m, c, u"Scene");
                m_active = m_scene && (attached || !Valid(m, state, c, m_kind));
                if (!m_active)
                    return;
                if (attached)
                    Leave(m, state, c, m_kind, true);
                m_owner = OwnerOf(m, c);
                OwnerOf(m, c) = nullptr;
                Field<uint32_t>(m, c, u"Scene") = 0;
            }
            void Return()
            {
                if (!m_active)
                    return;
                Field<uint32_t>(m_machine, m_component, u"Scene") = m_scene;
                OwnerOf(m_machine, m_component) = m_owner;
                if (Valid(m_machine, m_state, m_component, m_kind))
                    Enter(m_machine, m_state, m_component, m_kind);
            }

        private:
            ScriptMachine& m_machine;
            EngineState& m_state;
            ScriptObject& m_component;
            Kind m_kind;
            ScriptObject* m_owner = nullptr;
            uint32_t m_scene = 0;
            bool m_active = false;
        };

        // 824AC0A8
        void Renew(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject* owner, const Matrix& parent, bool alone = false)
        {
            if (!Field<bool>(m, c, u"bAttached"))
                AttachComponent(m, state, c, owner, parent);
            else if (Field<bool>(m, c, u"bNeedsReattach"))
            {
                DetachComponent(m, state, c, true);
                AttachComponent(m, state, c, owner, parent);
            }
            else if (Field<bool>(m, c, u"bNeedsUpdateTransform"))
            {
                const Kind kind = KindOf(m, c);
                Field<bool>(m, c, u"bNeedsUpdateTransform") = false;
                MoveWithParent(m, state, c, kind, parent);
                Move(m, state, c, kind);
            }
            if (!alone && Is(m, c, u"Engine.SkeletalMeshComponent")) // function 312
                RenewParts(m, state, c);
        }

        // 824ABF58: off the bones of a mesh, or of what hangs on it. Whether it is out of the world then.
        bool TakeOffBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& c)
        {
            TakeOffMesh(m, state, mesh, c);
            if (!Field<bool>(m, c, u"bAttached"))
                return true;
            for (int32_t i = 0; i < Field<ScriptArray>(m, mesh, u"Attachments").count; i++)
                if (ScriptObject* part = InList(m, mesh, u"Attachments", Field<ScriptArray>(m, mesh, u"Attachments"), i).Get<ScriptObject*>(u"Component"))
                    if (Is(m, *part, u"Engine.SkeletalMeshComponent") && TakeOffBones(m, state, *part, c))
                        return true;
            return false;
        }
    }

    void RenewAllOf(ScriptMachine& m, EngineState& state, const char16_t* kind)
    {
        const DefinitionId cls = m.Program().Find(kind);
        std::deque<OutOfWorld> out;
        for (const auto* const some : { &m.World().Objects(), &m.World().Made() })
            for (const ScriptObject& o : *some)
                if (o.type && !o.pending_kill && !m.World().IsClassDefault(o) && m.Program().IsA(o.type->id, cls))
                    out.emplace_back(m, state, const_cast<ScriptObject&>(o));
        for (OutOfWorld& one : out)
            one.Return();
    }

    void WhileOutOfWorld(ScriptMachine& m, EngineState& state, ScriptObject& component, const std::function<void()>& change)
    {
        OutOfWorld out(m, state, component);
        change();
        out.Return();
    }

    bool RemoveQuickly(ScriptMachine& m, ScriptObject& from, const char16_t* list, const ScriptObject& what)
    {
        ScriptArray& a = Field<ScriptArray>(m, from, list);
        ScriptObject** const all = reinterpret_cast<ScriptObject**>(a.data);
        const int32_t before = a.count;
        for (int32_t i = 0; i < a.count; i++)
            while (i < a.count && all[i] == &what)
                all[i] = all[--a.count];
        return a.count != before;
    }

    void SetLightEnvironment(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject* by)
    {
        ScriptObject*& now = Field<ScriptObject*>(m, mesh, u"LightEnvironment");
        if (now == by)
            return;
        const bool attached = Field<bool>(m, mesh, u"bAttached");
        if (attached)
            Field<ScriptObject*>(m, mesh, u"PreviousLightEnvironment") = now;
        now = by;
        if (attached)
            MarkComponent(m, state, mesh, Change::Everything);
    }
    // 823FC1C0
    void SwitchSurroundings(ScriptMachine& m, EngineState& state, ScriptObject& lights, bool on)
    {
        if (bool& now = Field<bool>(m, lights, u"bEnabled"); now == on)
            return;
        else
            now = on;
        const ScriptArray& all = Field<ScriptArray>(m, lights, u"AffectedComponents");
        for (int32_t i = 0; i < all.count; i++)
            if (ScriptObject* const one = m.Use(reinterpret_cast<ScriptObject**>(all.data)[i]); one && Field<bool>(m, *one, u"bAttached"))
                MarkComponent(m, state, *one, Change::Everything);
        if (Field<bool>(m, lights, u"bAttached"))
            MarkComponent(m, state, lights, Change::Everything);
    }

    // 824A9450: what stands on something has its shadow and the light around it. Not people, but what they drive (functions 744 and 748).
    void ShareShadow(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        const auto listed = [&](ScriptObject& of, const char16_t* list, int32_t i) -> ScriptObject* {
            const ScriptArray& all = Field<ScriptArray>(m, of, list);
            return i < all.count ? m.Use(reinterpret_cast<ScriptObject**>(all.data)[i]) : nullptr;
        };
        for (int32_t i = 0; i < Field<ScriptArray>(m, actor, u"Attached").count; i++)
        {
            ScriptObject* const other = listed(actor, u"Attached", i);
            if (!other || (Is(m, *other, u"Engine.Pawn") && !Is(m, *other, u"Engine.Vehicle")))
                continue;
            for (int32_t k = 0; k < Field<ScriptArray>(m, *other, u"Components").count; k++)
            {
                ScriptObject* const c = listed(*other, u"Components", k);
                if (!c || !Is(m, *c, u"Engine.MeshComponent")) // 823EC9E8
                    continue;
                ScriptObject *const mesh = m.Use(Field<ScriptObject*>(m, actor, u"StaticMeshComponent")), *const lights = m.Use(Field<ScriptObject*>(m, actor, u"LightEnvironment"));
                if (ScriptObject*& parent = Field<ScriptObject*>(m, *c, u"ShadowParent"); parent != mesh) // 8244BA60
                {
                    parent = mesh, Field<bool>(m, *c, u"bHasExplicitShadowParent") = mesh != nullptr;
                    if (Field<bool>(m, *c, u"bAttached"))
                        MarkComponent(m, state, *c, Change::Everything);
                }
                if (ScriptObject* const own = m.Use(Field<ScriptObject*>(m, *c, u"LightEnvironment")); own && own != lights)
                    SwitchSurroundings(m, state, *own, false);
                SetLightEnvironment(m, state, *c, lights);
                if (mesh) // 8244BC68
                {
                    const Members from = Inside(m, *mesh, u"LightingChannels"), to = Inside(m, *c, u"LightingChannels");
                    std::copy_n(from.Data(), from.Type().size, to.Data());
                    MarkComponent(m, state, *c, Change::Everything);
                }
            }
        }
    }

    void Hide(ScriptMachine& m, EngineState& state, ScriptObject& c, bool hidden)
    {
        if (bool& now = Field<bool>(m, c, u"HiddenGame"); now != hidden)
        {
            now = hidden;
            MarkComponent(m, state, c, Change::Everything);
        }
    }

    void FillFlare(ScriptMachine& m, ScriptObject& flare, bool again)
    {
        ScriptArray& all = Field<ScriptArray>(m, flare, u"Materials");
        const ObjectVariable& element = ElementOf(m, flare, u"Materials");
        if (again)
            RemoveFromArray(element, all, 0, all.count);
        ScriptObject* const of = m.Use(Field<ScriptObject*>(m, flare, u"Template"));
        if (!of || all.count > 0)
            return;
        const ScriptArray& others = Field<ScriptArray>(m, *of, u"Reflections");
        for (int32_t i = -1; i < others.count; i++) // -1: the light itself
        {
            InsertInArray(element, all, all.count, 1);
            const Members from = i < 0 ? Inside(m, *of, u"SourceElement") : InList(m, *of, u"Reflections", others, i);
            const ScriptArray& theirs = from.Get<ScriptArray>(u"LFMaterials");
            if (!from.Get<bool>(u"bIsEnabled") || theirs.count <= 0)
                continue;
            const Members to = InList(m, flare, u"Materials", all, all.count - 1);
            ScriptArray& own = to.Get<ScriptArray>(u"ElementMaterials");
            InsertInArray(to.ElementOf(u"ElementMaterials"), own, 0, theirs.count);
            std::copy_n(reinterpret_cast<ScriptObject**>(theirs.data), theirs.count, reinterpret_cast<ScriptObject**>(own.data));
        }
    }

    void AttachToActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject* c)
    {
        if (!c || Field<bool>(m, actor, u"bDeleteMe") || actor.pending_kill)
            return;
        AttachComponent(m, state, *c, &actor, ActorToWorld(m, actor));
        Add(m, actor, u"Components", *c);
    }

    void MeasureComponent(ScriptMachine& m, const EngineState& state, ScriptObject& c) { Measure(m, state, c, KindOf(m, c)); }
    void MoveComponent(ScriptMachine& m, EngineState& state, ScriptObject& c) { Move(m, state, c, KindOf(m, c)); }
    void PlaceComponent(ScriptMachine& m, EngineState& state, ScriptObject& c, const Matrix& parent)
    {
        Field<bool>(m, c, u"bNeedsUpdateTransform") = false;
        MoveWithParent(m, state, c, KindOf(m, c), parent);
        MoveComponent(m, state, c);
    }
    void RenewComponent(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject* owner, const Matrix& parent) { Renew(m, state, c, owner, parent); }
    Matrix ScaledPlace(const Vector& scale, const Rotator& rotation, const Vector& place) { return Transform(scale, rotation, place); }
    bool AroundBodies(ScriptMachine& m, const Members& bodies, const Matrix& world, const Vector& scale, Vector& low, Vector& high)
    {
        const Corners r = BodiesAt(m, bodies, world, scale);
        low = r.low, high = r.high;
        return r.any;
    }

    Matrix BoneInWorld(ScriptMachine& m, ScriptObject& mesh, int32_t bone) { return BoneToWorld(m, mesh, bone); }

    bool CanEnter(ScriptMachine& m, const EngineState& state, ScriptObject& component) { return Valid(m, state, component, KindOf(m, component)); }

    void PutInPlace(ScriptMachine& m, const EngineState& state, ScriptObject& c)
    {
        ScriptObject* const owner = OwnerOf(m, c);
        if (!owner)
            return;
        ScriptObject* on = Field<ScriptObject*>(m, c, u"AttachedToSkelComponent");
        SetParent(m, state, c, Kind::Bones, on ? PlaceOnMesh(m, state, *on, c) : ActorToWorld(m, *owner));
        Place(m, c, Kind::Bones);
    }

    float Determinant(const Matrix& a)
    {
        const auto& m = a.m;
        const auto pair = [&](size_t r, size_t s, size_t c, size_t d) { return MulSub(m[r][c], m[s][d], m[r][d] * m[s][c]); };
        const float x = pair(0, 3, 2, 3), y = pair(2, 3, 2, 3), z = pair(1, 3, 2, 3), u = pair(0, 2, 2, 3), v = pair(1, 2, 2, 3), w = pair(0, 1, 2, 3);
        const float a10 = MulAdd(u, m[3][1], MulSub(m[0][1], y, x * m[2][1]));
        const float a20 = MulAdd(w, m[3][1], MulSub(m[0][1], z, x * m[1][1]));
        const float a00 = MulAdd(m[3][1], v, MulSub(m[1][1], y, m[2][1] * z));
        const float a30 = MulAdd(w, m[2][1], MulSub(m[0][1], v, u * m[1][1]));
        return -MulSub(a30, m[3][0], MulAdd(a20, m[2][0], MulSub(a00, m[0][0], a10 * m[1][0])));
    }

    Matrix ActorToWorld(ScriptMachine& m, ScriptObject& actor)
    {
        const Rotator& turn = Field<Rotator>(m, actor, u"Rotation");
        const Vector &at = Field<Vector>(m, actor, u"Location"), &each = Field<Vector>(m, actor, u"DrawScale3D"), &pivot = Field<Vector>(m, actor, u"PrePivot");
        const float all = Field<float>(m, actor, u"DrawScale");
        const float sx = each.x * all, sy = each.y * all, sz = each.z * all;
        const float sp = SinOfAngle(turn.pitch), cp = CosOfAngle(turn.pitch), sw = SinOfAngle(turn.yaw), cw = CosOfAngle(turn.yaw), sr = SinOfAngle(turn.roll), cr = CosOfAngle(turn.roll);
        Matrix r;
        r.m[0] = { sx * cw * cp, sx * cp * sw, sx * sp, 0.0f };
        r.m[1] = { MulSub(cw * sp, sr, cr * sw) * sy, MulAdd(sw * sp, sr, cw * cr) * sy, -(sy * cp * sr), 0.0f };
        r.m[2] = { -(MulAdd(cw * cr, sp, sw * sr) * sz), MulSub(cw, sr, cr * sw * sp) * sz, sz * cp * cr, 0.0f };
        const float x = sx * pivot.x, y = sy * pivot.y, z = sz * pivot.z;
        const float side = MulAdd(y, cr, z * sr);
        const auto less = [](float a, float b, float c) { return -MulSub(a, b, c); }; // c - a * b
        r.m[3] = { MulAdd(side, sw, less(y * cw * sp, sr, MulAdd(z * cw * cr, sp, less(x * cw, cp, at.x)))),
                   at.y - MulAdd(y * sw * sp, sr, less(z * cr * sw, sp, MulAdd(x * cp, sw, side * cw))), at.z - less(y * cp, sr, MulAdd(z * cp, cr, x * sp)), 1.0f };
        return r;
    }

    Matrix TurnBack(const Rotator& turn)
    {
        const float sp = SinOfAngle(turn.pitch), cp = CosOfAngle(turn.pitch), sw = SinOfAngle(turn.yaw), cw = CosOfAngle(turn.yaw), sr = SinOfAngle(turn.roll), cr = CosOfAngle(turn.roll);
        Matrix yaw, pitch, roll;
        yaw.m = { { { cw, -sw, 0.0f, 0.0f }, { sw, cw, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } } };
        pitch.m = { { { cp, 0.0f, -sp, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f }, { sp, 0.0f, cp, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } } };
        roll.m = { { { 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, cr, sr, 0.0f }, { 0.0f, -sr, cr, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } } };
        return yaw * pitch * roll;
    }

    Matrix WorldToActor(ScriptMachine& m, ScriptObject& actor)
    {
        const Rotator& turn = Field<Rotator>(m, actor, u"Rotation");
        const Vector &at = Field<Vector>(m, actor, u"Location"), &each = Field<Vector>(m, actor, u"DrawScale3D"), &pivot = Field<Vector>(m, actor, u"PrePivot");
        const float all = 1.0f / Field<float>(m, actor, u"DrawScale");
        Matrix from, scale, to;
        from.m = { { { 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, { -at.x, -at.y, -at.z, 1.0f } } };
        scale.m = { { { all * (1.0f / each.x), 0.0f, 0.0f, 0.0f }, { 0.0f, (1.0f / each.y) * all, 0.0f, 0.0f }, { 0.0f, 0.0f, (1.0f / each.z) * all, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } } };
        to.m = { { { 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f }, { pivot.x, pivot.y, pivot.z, 1.0f } } };
        return from * TurnBack(turn) * scale * to;
    }

    ScriptObject* SocketNamed(ScriptMachine& m, ScriptObject* mesh, const char16_t* name)
    {
        if (!mesh)
            return nullptr;
        const ScriptName wanted = m.NameFrom(name);
        const ScriptArray& sockets = Field<ScriptArray>(m, *mesh, u"Sockets");
        for (int32_t i = 0; i < sockets.count; i++)
            if (ScriptObject* socket = reinterpret_cast<ScriptObject**>(sockets.data)[i]; socket && Field<ScriptName>(m, *socket, u"SocketName") == wanted)
                return socket;
        return nullptr;
    }
    bool SocketOnMesh(ScriptMachine& m, const EngineState& state, ScriptObject& component, const char16_t* name, Matrix& at)
    {
        ScriptObject* const mesh = Field<ScriptObject*>(m, component, u"SkeletalMesh");
        ScriptObject* const socket = SocketNamed(m, mesh, name);
        const int32_t bone = socket ? BoneNamed(state, mesh, Field<ScriptName>(m, *socket, u"BoneName")) : -1;
        if (bone < 0)
            return false;
        at = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *socket, u"RelativeRotation"), Field<Vector>(m, *socket, u"RelativeLocation")) * BoneInWorld(m, component, bone);
        return true;
    }

    void AttachComponent(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject* owner, const Matrix& parent)
    {
        const Kind kind = KindOf(m, c);
        DetachFromAny(m, state, c);
        Field<uint32_t>(m, c, u"Scene") = state.scene;
        OwnerOf(m, c) = owner;
        Field<bool>(m, c, u"bNeedsReattach") = Field<bool>(m, c, u"bNeedsUpdateTransform") = false;
        MoveWithParent(m, state, c, kind, parent);
        if (Valid(m, state, c, kind))
            Enter(m, state, c, kind);
    }

    void DetachComponent(ScriptMachine& m, EngineState& state, ScriptObject& c, bool returns)
    {
        if (Field<bool>(m, c, u"bAttached"))
            Leave(m, state, c, KindOf(m, c), returns);
        Field<uint32_t>(m, c, u"Scene") = 0;
        OwnerOf(m, c) = nullptr;
    }

    void DetachFrom(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& c, bool returns)
    {
        if (Remove(m, actor, u"Components", c) > 0)
            DetachComponent(m, state, c, returns);
    }

    // 824ABFF0
    void DetachFromAny(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        if (!Field<bool>(m, c, u"bAttached"))
            return;
        ScriptObject* owner = OwnerOf(m, c);
        if (!owner)
            return DetachComponent(m, state, c);
        DetachFrom(m, state, *owner, c);
        if (!Field<bool>(m, c, u"bAttached"))
            return;
        if (!(owner = OwnerOf(m, c)))
            throw ScriptError("a component in the world without its actor");
        const ScriptArray& all = Field<ScriptArray>(m, *owner, u"AllComponents");
        for (int32_t i = 0; i < all.count; i++)
            if (ScriptObject* o = reinterpret_cast<ScriptObject**>(all.data)[i]; o && Is(m, *o, u"Engine.SkeletalMeshComponent") && TakeOffBones(m, state, *o, c))
                return;
    }

    namespace
    {
        // 8260DBA8: lights that share an actor have their own places
        void RenewLights(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            const ScriptArray& list = Field<ScriptArray>(m, actor, u"Components");
            for (int32_t i = 0; i < list.count; i++)
            {
                ScriptObject* const c = reinterpret_cast<ScriptObject**>(list.data)[i];
                if (!c)
                    continue;
                if (Is(m, *c, u"Engine.PointLightComponent"))
                {
                    Renew(m, state, *c, &actor, Matrix(Field<Matrix>(m, *c, u"CachedParentToWorld")));
                    continue;
                }
                Matrix turned = Field<Matrix>(m, *c, u"LightToWorld"); // a light shines along its z
                std::swap(turned.m[0], turned.m[2]);
                Renew(m, state, *c, &actor, turned);
            }
        }

        // 826731C0: whether a place on the map has to be found somewhere else afterwards
        bool MovesOnMap(ScriptMachine& m, ScriptObject& actor, bool only_colliding)
        {
            ScriptObject* const c = Is(m, actor, u"Engine.NavigationPoint") ? m.Use(Field<ScriptObject*>(m, actor, u"CylinderComponent")) : nullptr;
            return c && (Field<bool>(m, *c, u"bNeedsReattach") || Field<bool>(m, *c, u"bNeedsUpdateTransform")) && (!only_colliding || c == Field<ScriptObject*>(m, actor, u"CollisionComponent"));
        }

        void PlaceOnMap(ScriptMachine& m, ScriptObject& actor) // 8267C5B0
        {
            const ScriptObject& c = *Field<ScriptObject*>(m, actor, u"CylinderComponent");
            const float wide = Field<float>(m, const_cast<ScriptObject&>(c), u"CollisionRadius"), high = Field<float>(m, const_cast<ScriptObject&>(c), u"CollisionHeight");
            const Vector at = Field<Vector>(m, actor, u"Location");
            const Members known = Inside(m, actor, u"NavOctreeObject"), box = known.Inside(u"BoundingBox");
            const Vector low{ at.x - wide, at.y - wide, at.z - high }, top{ at.x + wide, at.y + wide, at.z + high };
            box.Get<Vector>(u"Min") = low, box.Get<Vector>(u"Max") = top, box.Get<uint8_t>(u"IsValid") = 1;
            known.Get<Vector>(u"BoxCenter") = { (top.x + low.x) * 0.5f, (top.y + low.y) * 0.5f, (top.z + low.z) * 0.5f };
        }

        // Into the world's list of such volumes, in which the most important ones are first
        void Queue(ScriptMachine& m, EngineState& state, ScriptObject& volume, const char16_t* first)
        {
            ScriptObject* before = nullptr;
            ScriptObject* now = Field<ScriptObject*>(m, *Steps::WorldInfo(state), first);
            for (; now; before = now, now = Field<ScriptObject*>(m, *now, u"NextLowerPriorityVolume"))
            {
                if (now == &volume)
                    return;
                if (Field<float>(m, volume, u"Priority") > Field<float>(m, *now, u"Priority"))
                    break;
            }
            (before ? Field<ScriptObject*>(m, *before, u"NextLowerPriorityVolume") : Field<ScriptObject*>(m, *Steps::WorldInfo(state), first)) = &volume;
            Field<ScriptObject*>(m, volume, u"NextLowerPriorityVolume") = now;
        }
    }

    void LeaveQueue(ScriptMachine& m, EngineState& state, ScriptObject& volume, const char16_t* first)
    {
        if (!Steps::WorldInfo(state)) // the whole world goes
            return;
        for (ScriptObject** at = &Field<ScriptObject*>(m, *Steps::WorldInfo(state), first); *at; at = &Field<ScriptObject*>(m, *m.Use(*at), u"NextLowerPriorityVolume"))
            if (*at == &volume)
            {
                *at = Field<ScriptObject*>(m, volume, u"NextLowerPriorityVolume");
                break;
            }
        Field<ScriptObject*>(m, volume, u"NextLowerPriorityVolume") = nullptr;
    }

    // 824AB420, 82746F38, 8251D210
    void UpdateActorComponents(ScriptMachine& m, EngineState& state, ScriptObject& actor, bool only_colliding)
    {
        for (const char16_t* own : { u"Engine.PortalVolume", u"Engine.EnvironmentVolume", u"Engine.Landscape", u"Engine.SplineLoftActor", u"Engine.Pylon" })
            if (Is(m, actor, own)) // their function 792 does more
                throw NotWritten("renewing the components of a special actor");
        if (Is(m, actor, u"Engine.StaticLightCollectionActor"))
            return RenewLights(m, state, actor);
        const bool moves_on_map = MovesOnMap(m, actor, only_colliding);
        const Matrix place = ActorToWorld(m, actor);
        const bool collection = Is(m, actor, u"Engine.StaticMeshCollectionActor"); // whose meshes have their own places
        const ScriptArray& list = Field<ScriptArray>(m, actor, u"Components");
        if (only_colliding)
        {
            for (int32_t i = 0; i < list.count; i++)
                if (ScriptObject* c = reinterpret_cast<ScriptObject**>(list.data)[i]; c && Is(m, *c, u"Engine.PrimitiveComponent") && Field<bool>(m, *c, u"bAttached"))
                    if (c == Field<ScriptObject*>(m, actor, u"CollisionComponent") || Field<bool>(m, *c, u"AlwaysCheckCollision"))
                        Renew(m, state, *c, &actor, place, true);
        }
        for (int32_t i = 0; !only_colliding && i < list.count; i++)
            if (ScriptObject* c = reinterpret_cast<ScriptObject**>(list.data)[i])
                Renew(m, state, *c, &actor, collection && Is(m, *c, u"Engine.StaticMeshComponent") ? Matrix(Field<Matrix>(m, *c, u"CachedParentToWorld")) : place);
        if (Is(m, actor, u"Engine.CameraActor")) // 8251D210: the lines that show its view in an editor
            if (ScriptObject* lines = Field<ScriptObject*>(m, actor, u"DrawFrustum"))
            {
                Field<float>(m, *lines, u"FrustumAngle") = Field<float>(m, actor, u"FOVAngle");
                Field<float>(m, *lines, u"FrustumStartDist") = 10.0f;
                Field<float>(m, *lines, u"FrustumEndDist") = 1000.0f;
                Field<float>(m, *lines, u"FrustumAspectRatio") = Field<float>(m, actor, u"AspectRatio");
            }
        if (moves_on_map)
            PlaceOnMap(m, actor);
        if (Is(m, actor, u"Engine.ReverbVolume")) // 82468CF8
            Queue(m, state, actor, u"HighestPriorityReverbVolume");
        else if (Is(m, actor, u"Engine.PostProcessVolume")) // 826A04B8
            Queue(m, state, actor, u"HighestPriorityPostProcessVolume");
        else if (Is(m, actor, u"Engine.AmbientSound")) // 8250D7A8
        {
            if (ScriptObject* const sound = Field<bool>(m, actor, u"bAutoPlay") ? m.Use(Field<ScriptObject*>(m, actor, u"AudioComponent")) : nullptr; sound && !Field<bool>(m, *sound, u"bWasPlaying"))
                StartSound(m, state, *sound), Field<bool>(m, actor, u"bIsPlaying") = true;
        }
        else if (Is(m, actor, u"Engine.Terrain")) // 8290EEC8
        {
            const ScriptArray& parts = Field<ScriptArray>(m, actor, u"TerrainComponents");
            for (int32_t i = 0; i < parts.count; i++)
                if (ScriptObject* c = reinterpret_cast<ScriptObject**>(parts.data)[i])
                    Renew(m, state, *c, &actor, place);
            RefuseThingsOnGround(m, actor); // 8290E5B0
        }
    }

    void RefuseThingsOnGround(ScriptMachine& m, ScriptObject& ground)
    {
        const ScriptArray& layers = Field<ScriptArray>(m, ground, u"DecoLayers");
        for (int32_t i = 0; i < layers.count; i++)
        {
            const Members layer = InList(m, ground, u"DecoLayers", layers, i);
            for (int32_t k = 0; k < layer.Get<ScriptArray>(u"Decorations").count; k++)
                if (layer.InList(u"Decorations", k).Get<ScriptArray>(u"Instances").count > 0)
                    throw NotWritten("what stands on terrain");
        }
    }

    void MarkComponent(ScriptMachine& m, EngineState& state, ScriptObject& c, Change change)
    {
        Field<bool>(m, c, change == Change::Place ? u"bNeedsUpdateTransform" : u"bNeedsReattach") = true;
        ScriptObject* owner = OwnerOf(m, c);
        if (owner)
        {
            if ((Field<bool>(m, *owner, u"bStatic") || Field<bool>(m, *owner, u"bTickIsDisabled")) && !Gone(m, *owner))
                UpdateActorComponents(m, state, *owner);
        }
        else if (change == Change::Everything)
            OutOfWorld(m, state, c).Return();
        else if (Field<bool>(m, c, u"bAttached"))
            Move(m, state, c, KindOf(m, c));
    }

    bool ChangeStaticMesh(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject* to, bool even_the_same)
    {
        ScriptObject*& mesh = Field<ScriptObject*>(m, c, u"StaticMesh");
        ScriptObject* owner = OwnerOf(m, c);
        if ((to == mesh && !even_the_same) || (owner && Field<bool>(m, *owner, u"bStatic")))
            return false;
        const bool shatters = Is(m, c, u"Engine.FracturedBaseComponent"); // 825B8A68
        if (shatters && (to == mesh || (to && !CanShatter(state, *to))))
            return false;
        EndBody(m, state, c);
        OutOfWorld out(m, state, c);
        mesh = to;
        out.Return();
        constexpr uint8_t kRigidBody = 10;
        if (Field<bool>(m, c, u"bAttached"))
            MakeBody(m, state, c, (owner = OwnerOf(m, c)) && Field<uint8_t>(m, *owner, u"Physics") != kRigidBody);
        if (shatters && to)
            ShowFirstPieces(m, state, c);
        else if (shatters)
            ResizeArray(ElementOf(m, c, u"VisibleFragments"), Field<ScriptArray>(m, c, u"VisibleFragments"), 0);
        return true;
    }

    Box BoxMoved(const Box& box, const Matrix& at) { return Moved({ box, 0.0f }, at).box; }

    void MarkActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, Change change)
    {
        const ScriptArray& list = Field<ScriptArray>(m, actor, u"AllComponents");
        const std::vector<ScriptObject*> all(reinterpret_cast<ScriptObject**>(list.data), reinterpret_cast<ScriptObject**>(list.data) + list.count);
        const bool still = Field<bool>(m, actor, u"bStatic");
        for (ScriptObject* c : all)
            if (c)
                still ? DetachComponent(m, state, *c) : MarkComponent(m, state, *c, change);
        if (still && !Gone(m, actor))
            UpdateActorComponents(m, state, actor);
    }

    void RegisterAttaching(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.Actor.AttachComponent", [&state](NativeCall& call) { AttachToActor(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); }); // 825AD568
        machine.Register(u"Engine.Actor.DetachComponent", [&state](NativeCall& call) { // 825AD5F0
            ScriptObject* c = call.Get<ScriptObject*>(0);
            if (c && Remove(call.machine, *call.self, u"Components", *c) > 0)
                DetachComponent(call.machine, state, *c);
        });
        machine.Register(u"Engine.Actor.ReattachComponent", [&state](NativeCall& call) { // 825AD688, 826C8B30
            ScriptObject* c = call.Get<ScriptObject*>(0);
            if (!c)
                return;
            DetachFrom(call.machine, state, *call.self, *c, true);
            AttachToActor(call.machine, state, *call.self, c);
        });
        machine.Register(u"Engine.ActorComponent.DetachFromAny", [&state](NativeCall& call) { DetachFromAny(call.machine, state, *call.self); }); // 82595088
        machine.Register(u"Engine.ActorComponent.ForceUpdate", [&state](NativeCall& call) {                                                     // 824ABD28
            ScriptMachine& m = call.machine;
            ScriptObject& c = *call.self;
            ScriptObject* owner = OwnerOf(m, c);
            if (!Field<bool>(m, c, u"bAttached") || !owner)
                return;
            const ScriptArray& list = Field<ScriptArray>(m, *owner, u"Components");
            bool there = false;
            for (int32_t i = 0; i < list.count; i++)
                there = there || reinterpret_cast<ScriptObject**>(list.data)[i] == &c;
            if (!there)
                return;
            MarkComponent(m, state, c, call.Get<bool>(0) ? Change::Place : Change::Everything);
            if (!(owner = OwnerOf(m, c)))
                throw ScriptError("a component that lost its actor");
            Renew(m, state, c, owner, ActorToWorld(m, *owner));
        });
        machine.Register(u"Engine.PrimitiveComponent.SetScale3D", [&state](NativeCall& call) { // 8244C4C0
            Vector& scale = Field<Vector>(call.machine, *call.self, u"Scale3D");
            if (const Vector to = call.Get<Vector>(0); !(to == scale))
            {
                scale = to;
                MarkComponent(call.machine, state, *call.self, Change::Place);
            }
        });
        machine.Register(u"Engine.PrimitiveComponent.SetAbsolute", [&state](NativeCall& call) { // 8244C598
            size_t i = 0;
            for (const char16_t* which : { u"AbsoluteTranslation", u"AbsoluteRotation", u"AbsoluteScale" })
            {
                bool& flag = Field<bool>(call.machine, *call.self, which);
                flag = call.Get(i++, bool(flag));
            }
            MarkComponent(call.machine, state, *call.self, Change::Place);
        });
        machine.Register(u"Engine.StaticMeshComponent.SetStaticMesh", [&state](NativeCall& call) { // 82744FF8
            call.Return(ChangeStaticMesh(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get(1, false)));
        });
        machine.Register(u"Engine.PrimitiveComponent.SetBlockRigidBody", [&state](NativeCall& call) { // 8278DF38
            SetBlockBodies(call.machine, state, *call.self, call.Get<bool>(0));
        });
        machine.Register(u"Engine.PrimitiveComponent.SetRBChannel", [&state](NativeCall& call) { // 82790578
            Field<uint8_t>(call.machine, *call.self, u"RBChannel") = call.Get<uint8_t>(0);
            RenewBodyKind(call.machine, state, *call.self);
        });
        machine.Register(u"Engine.PrimitiveComponent.SetRBCollidesWithChannel", [&state](NativeCall& call) { // 82790410
            const Members channels = Inside(call.machine, *call.self, u"RBCollideWithChannels");
            // slw with 31 - i: what is left of the number are its last six bits.
            if (const int i = 31 - ((31 - call.Get<uint8_t>(0)) & 63); i >= 0 && size_t(i) < channels.Type().variables.size())
                *reinterpret_cast<bool*>(channels.Data() + channels.Type().variables[size_t(i)].offset) = call.Get<bool>(1);
            RenewBodyKind(call.machine, state, *call.self);
        });
        machine.Register(u"Engine.InterpActor.SetShadowParentOnAllAttachedComponents", [&state](NativeCall& call) { ShareShadow(call.machine, state, *call.self); }); // 825AB088
        machine.Register(u"Engine.PrimitiveComponent.SetLightEnvironment", [&state](NativeCall& call) { SetLightEnvironment(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); }); // 8244BAA0
        machine.Register(u"Engine.PrimitiveComponent.SetActorCollision", [&state](NativeCall& call) { // 8244B470
            ScriptMachine& m = call.machine;
            ScriptObject& c = *call.self;
            const bool collide = call.Get<bool>(0), always = call.Get<bool>(2);
            Field<bool>(m, c, u"AlwaysCheckCollision") = always;
            if (bool& now = Field<bool>(m, c, u"CollideActors"); now != collide)
            {
                now = collide;
                MarkComponent(m, state, c, Change::Everything);
                if (ScriptObject* const owner = OwnerOf(m, c); owner && collide && always)
                    FindTouching(m, state, *owner);
            }
            Field<bool>(m, c, u"BlockActors") = call.Get<bool>(1); // only now: whatever enters the world anew above still has the one from before
        });
        machine.Register(u"Engine.PrimitiveComponent.SetTraceBlocking", [](NativeCall& call) { // 8244B3B0
            Field<bool>(call.machine, *call.self, u"BlockZeroExtent") = call.Get<bool>(0);
            Field<bool>(call.machine, *call.self, u"BlockNonZeroExtent") = call.Get<bool>(1);
        });
    }
}
