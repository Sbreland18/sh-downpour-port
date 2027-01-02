#include "solid_bodies.h"

#include "bone_meshes.h"
#include "cloths.h"
#include "components.h"
#include "fragments.h"
#include "poses.h"
#include "scalar_math.h"
#include "solid_joints.h"
#include "world_checks.h"
#include "walls.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace Native
{
    SolidBodies& BodiesOf(EngineState& state)
    {
        if (!state.solid)
            state.solid = std::make_shared<SolidBodies>();
        return *state.solid;
    }
    uint32_t KindOfChannel(uint8_t channel)
    {
        const uint32_t by = (31u - channel) & 63;
        return by < 32 ? 1u << by : 0;
    }
    uint32_t KindsOfChannels(const Members& channels)
    {
        uint32_t r = 0;
        for (size_t i = 0; i < channels.Type().variables.size() && i < 32; i++)
            if (*reinterpret_cast<const bool*>(channels.Data() + channels.Type().variables[i].offset))
                r |= 1u << (31 - i);
        return r;
    }

    namespace
    {
        constexpr float kNothing = 0x1.a36e2ep-14f;
        constexpr float kHardlyAnything = 0x1.0p-20f; // the original has 1e-8, which is finer than a place in Jolt
        constexpr uint8_t kRigidBody = 10;
        constexpr uint64_t kTransactional = 0x400000000; // li r6,1 / rldicr r6,r6,34,63

        bool Is(ScriptMachine& m, ScriptObject& o, const KnownWord& cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }
        ScriptObject* ObjectAt(const ScriptArray& list, int32_t i) { return i >= 0 && i < list.count ? reinterpret_cast<ScriptObject**>(list.data)[i] : nullptr; }
        ScriptObject* OwnerOf(ScriptMachine& m, ScriptObject& c) { return Field<ScriptObject*>(m, c, u"Owner"); }
        int32_t& Handle(ScriptMachine& m, ScriptObject& instance) { return Inside(m, instance, u"BodyData").Get<int32_t>(u"Dummy"); }

        // 8278C0F8
        bool Broken(const Matrix& a)
        {
            for (const auto& row : a.m)
                for (const float v : row)
                    if (!std::isfinite(v))
                        return true;
            return false;
        }
        float SizeOf(const Matrix& a)
        {
            const auto& m = a.m;
            return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
        }
        // 82770318: close enough not to be moved
        bool Same(const Matrix& a, const Matrix& b, float near_enough)
        {
            for (size_t i = 0; i < 4; i++)
                for (size_t k = 0; k < 3; k++)
                    if (!(std::fabs(a.m[i][k] - b.m[i][k]) <= (i == 3 ? near_enough * 50.0f : near_enough)))
                        return false;
            return true;
        }

        // 827706D0. Six bits of the shift count, as the original's processor has it: some numbers that are no channel are a kind all the same.
        uint32_t KindOf(uint8_t channel) { return KindOfChannel(channel); }
        uint32_t MeetsOf(ScriptMachine& m, ScriptObject& c) { return KindsOfChannels(Inside(m, c, u"RBCollideWithChannels")); }
        SolidBodies& BodiesIn(EngineState& state) { return BodiesOf(state); }

        // 82781890: from an Object.KAggregateGeom
        SolidShape ShapeOf(const Members& geometry, const Vector& scale)
        {
            SolidShape r;
            const auto each_of = [&](const char16_t* list, const auto& use) {
                for (int32_t i = 0; i < geometry.Get<ScriptArray>(list).count; i++)
                    use(geometry.InList(list, i));
            };
            if (std::fabs(scale.x - scale.y) < kNothing && std::fabs(scale.y - scale.z) < kNothing)
            {
                const auto place = [&](const Members& part) {
                    Matrix at = part.Get<Matrix>(u"TM");
                    for (size_t k = 0; k < 3; k++)
                        at.m[3][k] *= scale.x;
                    return at;
                };
                each_of(u"SphereElems", [&](const Members& ball) {
                    const Matrix at = place(ball);
                    if (!ball.Get<bool>(u"bNoRBCollision"))
                        r.balls.push_back({ { at.m[3][0], at.m[3][1], at.m[3][2] }, ball.Get<float>(u"Radius") * scale.x });
                });
                each_of(u"BoxElems", [&](const Members& box) {
                    if (!box.Get<bool>(u"bNoRBCollision"))
                        r.blocks.push_back({ place(box), { box.Get<float>(u"X") * scale.x * 0.5f, box.Get<float>(u"Y") * scale.x * 0.5f, box.Get<float>(u"Z") * scale.x * 0.5f } });
                });
                each_of(u"SphylElems", [&](const Members& capsule) {
                    if (!capsule.Get<bool>(u"bNoRBCollision"))
                        r.capsules.push_back({ place(capsule), capsule.Get<float>(u"Radius") * scale.x, capsule.Get<float>(u"Length") * scale.x });
                });
            }
            each_of(u"ConvexElems", [&](const Members& hull) { // 827815D0
                const ScriptArray& points = hull.Get<ScriptArray>(u"VertexData");
                SolidShape::Hull made;
                for (int32_t i = 0; i < points.count; i++)
                {
                    const Vector& p = reinterpret_cast<const Vector*>(points.data)[i];
                    made.push_back({ p.x * scale.x, p.y * scale.y, p.z * scale.z });
                }
                r.hulls.push_back(std::move(made));
            });
            return r;
        }

        // What it is made of besides its shape
        void SetMatter(ScriptMachine& m, SolidBody& body, ScriptObject* matter)
        {
            if (!matter)
                throw NotWritten("a solid body of no material");
            body.friction = Field<float>(m, *matter, u"Friction"), body.bounce = Field<float>(m, *matter, u"Restitution");
            body.density = Field<float>(m, *matter, u"Density");
            body.linear_damping = Field<float>(m, *matter, u"LinearDamping"), body.angular_damping = Field<float>(m, *matter, u"AngularDamping");
        }
        ScriptObject* UsualMatter(ScriptMachine& m, const EngineState& state) { return state.engine ? Field<ScriptObject*>(m, *state.engine, u"DefaultPhysMaterial") : nullptr; }

        // lwz r31,-24068(r11): new ones are made in the world itself
        ScriptObject* WorldOf(const EngineState& state)
        {
            return state.world ? state.world : state.transient;
        }
        // 827A5AA0 and 827A5BF8: one that was done with, or a new one, like another or as its class has it. Of a body three numbers stay as they are:
        // li r5,84 / addi r4,r3,60 / addi r3,r31,60 / bl 0x82fe97a0
        ScriptObject& NewInstance(ScriptMachine& m, const EngineState& state, std::vector<ScriptObject*>& spare, const char16_t* cls, ScriptObject* like)
        {
            const DefinitionId id = m.Program().Find(cls);
            if (spare.empty() && !like)
                return *m.MakeObject(id, WorldOf(state), {}, nullptr);
            ScriptObject* made = spare.empty() ? m.MakeObject(id, WorldOf(state), {}, nullptr) : m.Use(spare.back());
            if (!spare.empty())
                spare.pop_back();
            const ScriptObject& from = like ? *m.Use(like) : *m.DefaultObject(m.World().Refer(id.package, id.object));
            for (const ObjectVariable& v : made->type->variables)
                if (const auto path = m.Program().Path(v.id); !path.ends_with(u".ContactReportForceThreshold") && !path.ends_with(u".InstanceMassScale") && !path.ends_with(u".InstanceDampingScale"))
                    std::copy_n(from.data + v.offset, size_t(v.count) * v.element_size, made->data + v.offset);
            return *made;
        }
        ScriptObject& NewBody(ScriptMachine& m, EngineState& state, ScriptObject* like = nullptr) { return NewInstance(m, state, state.spare_bodies, u"Engine.RB_BodyInstance", like); }
        // 827A5B88
        void GiveBack(ScriptMachine& m, EngineState& state, ScriptObject& body)
        {
            Field<ScriptObject*>(m, body, u"OwnerComponent") = nullptr;
            Handle(m, body) = Inside(m, body, u"BoneSpring").Get<int32_t>(u"Dummy") = Inside(m, body, u"BoneSpringKinActor").Get<int32_t>(u"Dummy") = 0;
            state.spare_bodies.push_back(&body);
        }

        void Keep(ScriptMachine& m, EngineState& state, ScriptObject& instance, const SolidBody& body)
        {
            SolidBodies& all = BodiesIn(state);
            const auto id = all.world.Add(body);
            if (!id)
                return;
            all.of[&instance] = *id;
            Handle(m, instance) = int32_t(*id);
            Field<int32_t>(m, instance, u"SceneIndex") = state.solid_scene;
        }
        // 8277B330
        void Drop(ScriptMachine& m, EngineState& state, ScriptObject& instance)
        {
            if (const SolidWorld::Id id = BodyOf(m, state, &instance))
            {
                BodiesIn(state).world.Remove(id);
                BodiesIn(state).of.erase(&instance);
                BodiesIn(state).springs.erase(&instance); // it ended with its body
            }
            Handle(m, instance) = 0;
        }

        bool IsNothing(const Vector& v) { return std::fabs(v.x) < kNothing && std::fabs(v.y) < kNothing && std::fabs(v.z) < kNothing; }

        struct Family
        {
            uint32_t of = 0, member = 0;
        };
        // 8277AC98: a body from its Engine.RB_BodySetup, if there is anything of it
        std::optional<SolidBody> FromSetup(ScriptMachine& m, const EngineState& state, ScriptObject& instance, ScriptObject& setup, const Matrix& place, const Vector& scale, bool led, ScriptObject& c, Family family)
        {
            if (IsNothing(scale) || Broken(place))
                return {};
            ScriptObject* owner = OwnerOf(m, c);
            SolidBody body;
            body.shape = ShapeOf(Inside(m, setup, u"AggGeom"), scale);
            if (body.shape.Empty())
                return {};
            const bool flies = owner && Is(m, *owner, u"Engine.FracturedStaticMeshPart"); // function 616 of an actor
            if (flies)
            {
                const Box block = BlockOfPieces(m, state, *owner);
                body.shape = {};
                body.shape.blocks.push_back({ Matrix::FromRotationAndOrigin({}, block.centre), block.extent });
            }
            body.place = place;
            SetMatter(m, body, MatterOf(m, state, instance));
            body.is = KindOf(Field<uint8_t>(m, c, u"RBChannel")), body.meets = MeetsOf(m, c);
            body.solid = flies || (!Field<bool>(m, setup, u"bNoCollision") && Field<bool>(m, c, u"BlockRigidBody"));
            body.ghost = !Field<bool>(m, instance, u"bEnableCollisionResponse") || Field<bool>(m, instance, u"bPushBody");
            body.family = family.of, body.member = family.member;
            if (owner && (Field<bool>(m, *owner, u"bStatic") || !Field<bool>(m, *owner, u"bMovable")))
                return body; // for ever where it is
            body.kind = Field<bool>(m, setup, u"bFixed") || led ? SolidBody::Kind::Led : SolidBody::Kind::Free;
            body.fast = Field<bool>(m, setup, u"bEnableContinuousCollisionDetection");
            body.mass_scale = Field<float>(m, setup, u"MassScale") * Field<float>(m, instance, u"InstanceMassScale");
            body.mass_centre = Field<Vector>(m, setup, u"COMNudge");
            body.awake = false;
            if (owner)
            {
                body.velocity = Field<Vector>(m, *owner, u"Velocity");
                const Vector& v = body.velocity;
                body.awake = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z) > kNothing;
            }
            return body;
        }
        void Begin(ScriptMachine& m, EngineState& state, ScriptObject& instance, ScriptObject& setup, const Matrix& place, const Vector& scale, bool led, ScriptObject& c, Family family = {})
        {
            Field<ScriptObject*>(m, instance, u"OwnerComponent") = &c;
            if (BodyOf(m, state, &instance))
                return;
            const std::optional<SolidBody> body = FromSetup(m, state, instance, setup, place, scale, led, c, family);
            if (!body)
                return;
            if (body->kind != SolidBody::Kind::Still && OwnerOf(m, c))
                Field<Vector>(m, instance, u"Velocity") = Field<Vector>(m, instance, u"PreviousVelocity") = body->velocity;
            Keep(m, state, instance, *body);
        }

        const MeshShape& ShapeOfMesh(const EngineState& state, ScriptObject* mesh)
        {
            const auto shape = state.meshes.find(mesh);
            if (shape == state.meshes.end())
                throw NotWritten("the triangles of a mesh");
            return shape->second;
        }
        // Function 400: what an Engine.PrimitiveComponent's one body is made of
        ScriptObject* SetupOf(ScriptMachine& m, const EngineState& state, ScriptObject& c)
        {
            if (Is(m, c, u"Engine.StaticMeshComponent")) // 82798B08
            {
                ScriptObject* mesh = Field<ScriptObject*>(m, c, u"StaticMesh");
                return mesh ? ShapeOfMesh(state, mesh).bodies : nullptr;
            }
            if (Is(m, c, u"Engine.SkeletalMeshComponent")) // 82795D18: that of the first bone that has one
            {
                ScriptObject *mesh = Field<ScriptObject*>(m, c, u"SkeletalMesh"), *asset = Field<ScriptObject*>(m, c, u"PhysicsAsset");
                if (!mesh || !asset)
                    return nullptr;
                const auto skeleton = state.skeletons.find(mesh);
                if (skeleton == state.skeletons.end())
                    throw NotWritten("the bones of a mesh");
                const ScriptArray& all = Field<ScriptArray>(m, *asset, u"BodySetup");
                for (const ScriptName bone : skeleton->second.bones)
                    for (int32_t i = 0; i < all.count; i++)
                        if (ScriptObject* one = ObjectAt(all, i); one && Field<ScriptName>(m, *one, u"BoneName") == bone)
                            return one;
            }
            return nullptr;
        }

        // 8278FE28
        void MakePlain(ScriptMachine& m, EngineState& state, ScriptObject& c, bool led)
        {
            ScriptObject* setup = SetupOf(m, state, c);
            if (!setup)
                return;
            Vector scale;
            const Matrix place = WithoutScale(m, c, scale);
            ScriptObject& instance = NewBody(m, state);
            Field<ScriptObject*>(m, c, u"BodyInstance") = &instance;
            Begin(m, state, instance, *setup, place, scale, led, c);
        }

        // The body of a mesh, a brush or the ground, which is never free
        void MakeLasting(ScriptMachine& m, EngineState& state, ScriptObject& c, const std::optional<SolidBody>& body)
        {
            if (!body)
                return;
            ScriptObject& instance = NewBody(m, state);
            Field<ScriptObject*>(m, c, u"BodyInstance") = &instance;
            Field<ScriptObject*>(m, instance, u"OwnerComponent") = &c;
            Keep(m, state, instance, *body);
        }

        // 82798C38: the triangles of a mesh
        std::optional<SolidBody> FromMesh(ScriptMachine& m, const EngineState& state, ScriptObject& c)
        {
            ScriptObject* mesh = Field<ScriptObject*>(m, c, u"StaticMesh");
            const MeshShape& shape = ShapeOfMesh(state, mesh);
            if (shape.triangles.empty()) // 827A5740
                return {};
            Vector scale;
            SolidBody body;
            body.place = WithoutScale(m, c, scale);
            const bool mirrored = scale.x * scale.y * scale.z < 0.0f;
            for (const Vector& p : shape.points)
                body.shape.triangles.points.push_back({ p.x * scale.x, p.y * scale.y, p.z * scale.z });
            for (const MeshTriangle& t : shape.triangles)
                for (const size_t i : mirrored ? std::array<size_t, 3>{ 0, 1, 2 } : std::array<size_t, 3>{ 0, 2, 1 })
                    body.shape.triangles.corners.push_back(t.corners[i]);
            body.is = KindOf(Field<uint8_t>(m, c, u"RBChannel")), body.meets = MeetsOf(m, c), body.solid = Field<bool>(m, c, u"BlockRigidBody");
            ScriptObject* matter = Field<ScriptObject*>(m, c, u"PhysMaterialOverride");
            if (!matter && shape.bodies)
                matter = Field<ScriptObject*>(m, *shape.bodies, u"PhysMaterial");
            SetMatter(m, body, matter ? matter : UsualMatter(m, state));
            return body;
        }
        void MakeMesh(ScriptMachine& m, EngineState& state, ScriptObject& c, bool led)
        {
            ScriptObject *mesh = Field<ScriptObject*>(m, c, u"StaticMesh"), *owner = OwnerOf(m, c);
            if (!mesh || Field<ScriptObject*>(m, c, u"BodyInstance") || (owner && Field<bool>(m, *owner, u"bStatic") && !Field<bool>(m, c, u"BlockRigidBody")))
                return;
            if (ShapeOfMesh(state, mesh).simple_for_solids)
                MakePlain(m, state, c, led);
            else if (led) // triangles cannot fall
                MakeLasting(m, state, c, FromMesh(m, state, c));
        }

        // 82799430
        bool IsWater(ScriptMachine& m, ScriptObject* owner) { return owner && Is(m, *owner, u"Engine.PhysicsVolume") && Field<bool>(m, *owner, u"bWaterVolume"); }
        std::optional<SolidBody> FromBrush(ScriptMachine& m, const EngineState& state, ScriptObject& c)
        {
            ScriptObject* owner = OwnerOf(m, c);
            const bool blocks = Field<bool>(m, c, u"BlockRigidBody"), drains = Field<bool>(m, c, u"bFluidDrain");
            Vector scale;
            WithoutScale(m, c, scale);
            SolidBody body;
            body.shape = ShapeOf(Inside(m, c, u"BrushAggGeom"), scale);
            if (body.shape.Empty())
                return {};
            body.place = Field<Matrix>(m, c, u"LocalToWorld");
            body.place.NormalizeAxes();
            constexpr uint8_t kFluidDrain = 12;
            body.is = KindOf(drains && !blocks ? kFluidDrain : Field<uint8_t>(m, c, u"RBChannel")), body.meets = MeetsOf(m, c);
            body.solid = blocks || drains || IsWater(m, owner);
            body.kind = owner && Field<bool>(m, *owner, u"bStatic") ? SolidBody::Kind::Still : SolidBody::Kind::Led;
            ScriptObject* matter = Field<ScriptObject*>(m, c, u"PhysMaterialOverride");
            SetMatter(m, body, matter ? matter : UsualMatter(m, state));
            return body;
        }
        void MakeBrush(ScriptMachine& m, EngineState& state, ScriptObject& c)
        {
            ScriptObject* owner = OwnerOf(m, c);
            if (!Field<ScriptObject*>(m, c, u"Brush") || Field<ScriptObject*>(m, c, u"BodyInstance") ||
                (owner && Field<bool>(m, *owner, u"bStatic") && !Field<bool>(m, c, u"BlockRigidBody") && !IsWater(m, owner)))
                return;
            MakeLasting(m, state, c, FromBrush(m, state, c));
        }

        std::vector<uint32_t> GroundTriangles(const GroundPart& part)
        {
            const Ground& g = *part.ground;
            const auto mark = [&](int32_t x, int32_t y) { return g.places[size_t(std::clamp(y, 0, g.height - 1)) * size_t(g.width) + size_t(std::clamp(x, 0, g.width - 1))]; };
            const int32_t row = part.width + 1, rows = int32_t(part.points.size()) / row;
            std::vector<uint32_t> r;
            for (int32_t y = 0; y + 1 < rows; y++)
                for (int32_t x = 0; x < part.width; x++)
                {
                    const int32_t at_x = part.x + x, at_y = part.y + y;
                    if (mark(at_x - at_x % g.detail, at_y - at_y % g.detail) & 1)
                        continue;
                    const uint32_t a = uint32_t(y * row + x), b = a + 1, d = a + uint32_t(row), e = d + 1;
                    if (mark(at_x, at_y) & 2)
                        r.insert(r.end(), { a, b, d, b, e, d });
                    else
                        r.insert(r.end(), { a, b, e, a, e, d });
                }
            return r;
        }
        // 82799AB0. The original has the heights of the ground instead of triangles.
        std::optional<SolidBody> FromGround(ScriptMachine& m, const EngineState& state, ScriptObject& c)
        {
            const auto found = state.ground_parts.find(&c);
            if (found == state.ground_parts.end())
                throw NotWritten("the heights of a piece of ground");
            const GroundPart& part = found->second;
            if (part.nodes.empty())
                return {};
            SolidBody body;
            // PhysX has its heights along Y: the second axis is the ground's third, and the third is its second the other way.
            Matrix at = Field<Matrix>(m, c, u"LocalToWorld");
            at.NormalizeAxes();
            body.place = at;
            for (size_t k = 0; k < 3; k++)
                body.place.m[1][k] = at.m[2][k], body.place.m[2][k] = -at.m[1][k];
            for (const Vector& p : part.points) // these are in the world
            {
                const float away[] = { p.x - at.m[3][0], p.y - at.m[3][1], p.z - at.m[3][2] };
                const auto along = [&](size_t i) { return away[0] * body.place.m[i][0] + away[1] * body.place.m[i][1] + away[2] * body.place.m[i][2]; };
                body.shape.triangles.points.push_back({ along(0), along(1), along(2) });
            }
            body.shape.triangles.corners = GroundTriangles(part);
            body.is = KindOf(0);
            SetMatter(m, body, UsualMatter(m, state));
            return body;
        }
        void MakeGround(ScriptMachine& m, EngineState& state, ScriptObject& c)
        {
            if (Field<bool>(m, c, u"BlockRigidBody") && !Field<ScriptObject*>(m, c, u"BodyInstance"))
                MakeLasting(m, state, c, FromGround(m, state, c));
        }

        // 827914A8: whether some of a mesh's bones follow their bodies with all their weight
        void FindFullWeight(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
        {
            bool& any = Field<bool>(m, mesh, u"bEnableFullAnimWeightBodies");
            ScriptObject *asset = Field<ScriptObject*>(m, mesh, u"PhysicsAsset"), *instance = Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance");
            if (any || !asset || !instance)
                return;
            const ScriptArray &setups = Field<ScriptArray>(m, *asset, u"BodySetup"), &bodies = Field<ScriptArray>(m, *instance, u"Bodies");
            for (int32_t i = 0; i < setups.count && !any; i++)
                if (ScriptObject* body = ObjectAt(bodies, i); body && BodyOf(m, state, body))
                    any = Field<bool>(m, *ObjectAt(setups, i), u"bAlwaysFullAnimWeight") || Field<bool>(m, *body, u"bInstanceAlwaysFullAnimWeight");
        }

        // 82791548 and 8277C830
        void MakeBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool led)
        {
            ScriptObject* asset = Field<ScriptObject*>(m, mesh, u"PhysicsAsset");
            if (!asset || Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"))
                return;
            ScriptObject* like = Field<ScriptObject*>(m, *asset, u"DefaultInstance");
            if (!like)
                throw NotWritten("the bodies of a mesh without a pattern");
            ScriptObject& made = *m.MakeObject(m.Program().Find(u"Engine.PhysicsAssetInstance"), WorldOf(state), {}, nullptr, kTransactional);
            Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance") = &made;
            for (const char16_t* name : { u"LinearSpringScale", u"LinearDampingScale", u"LinearForceLimitScale", u"AngularSpringScale", u"AngularDampingScale", u"AngularForceLimitScale" })
                Field<float>(m, made, name) = Field<float>(m, *like, name);
            Field<bool>(m, made, u"bInitBodies") = Field<bool>(m, *like, u"bInitBodies");
            const auto copy = [&](const char16_t* list, std::vector<ScriptObject*>& spare, const char16_t* cls) {
                const int32_t count = Field<ScriptArray>(m, *like, list).count;
                ResizeArray(ElementOf(m, made, list), Field<ScriptArray>(m, made, list), count);
                for (int32_t i = 0; i < count; i++)
                {
                    ScriptObject& one = NewInstance(m, state, spare, cls, ObjectAt(Field<ScriptArray>(m, *like, list), i));
                    reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, made, list).data)[i] = &one;
                }
                return count;
            };
            const int32_t bodies = copy(u"Bodies", state.spare_bodies, u"Engine.RB_BodyInstance"), joints = copy(u"Constraints", state.spare_joints, u"Engine.RB_ConstraintInstance");

            // 8277C830
            ScriptObject* owner = OwnerOf(m, mesh);
            Field<ScriptObject*>(m, made, u"Owner") = owner;
            ScriptObject* bones_of = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
            const auto finish = [&] { FindFullWeight(m, state, mesh); };
            if (!bones_of)
                return finish();
            const float all = Field<float>(m, mesh, u"Scale");
            const Vector& each = Field<Vector>(m, mesh, u"Scale3D");
            Vector scale{ each.x * all, each.y * all, each.z * all };
            if (owner)
            {
                const float by = Field<float>(m, *owner, u"DrawScale");
                const Vector& further = Field<Vector>(m, *owner, u"DrawScale3D");
                scale = { by * further.x * scale.x, by * further.y * scale.y, by * further.z * scale.z };
            }
            const ScriptArray &setups = Field<ScriptArray>(m, *asset, u"BodySetup"), &joint_setups = Field<ScriptArray>(m, *asset, u"ConstraintSetup");
            if (!(std::fabs(scale.x - scale.y) < kNothing) || !(std::fabs(scale.y - scale.z) < kNothing) || bodies != setups.count || joints != joint_setups.count)
                return finish();
            const auto skeleton = state.skeletons.find(bones_of);
            if (skeleton == state.skeletons.end())
                throw NotWritten("the bones of a mesh");
            int32_t& root = Field<int32_t>(m, made, u"RootBodyIndex");
            root = -1;
            for (size_t bone = 0; bone < skeleton->second.bones.size() && root < 0; bone++)
                for (int32_t i = 0; i < setups.count && root < 0; i++)
                    if (Field<ScriptName>(m, *ObjectAt(setups, i), u"BoneName") == skeleton->second.bones[bone])
                        root = i;
            if (root < 0)
                return finish();
            SolidBodies& solid = BodiesIn(state);
            const uint32_t family = solid.families[&made] = ++solid.last_family;
            const auto bone_of = [&](ScriptName name) { return BoneNamed(state, bones_of, name); };
            for (int32_t i = 0; i < bodies; i++)
            {
                ScriptObject &one = *ObjectAt(Field<ScriptArray>(m, made, u"Bodies"), i), &setup = *ObjectAt(setups, i);
                Field<int32_t>(m, one, u"BodyIndex") = i;
                const int32_t bone = bone_of(Field<ScriptName>(m, setup, u"BoneName"));
                if (bone < 0)
                    continue;
                Matrix place = BoneInWorld(m, mesh, bone);
                place.NormalizeAxes();
                if (Field<bool>(m, made, u"bInitBodies"))
                {
                    Begin(m, state, one, setup, place, scale, led, mesh, { family, uint32_t(i) });
                }
                if (const bool linear = Field<bool>(m, one, u"bEnableBoneSpringLinear"), angular = Field<bool>(m, one, u"bEnableBoneSpringAngular"); linear || angular)
                    SpringBody(m, state, one, linear, angular, place);
            }
            for (int32_t i = 0; i < joints; i++)
            {
                ScriptObject &one = *ObjectAt(Field<ScriptArray>(m, made, u"Constraints"), i), &setup = *ObjectAt(joint_setups, i);
                Field<int32_t>(m, one, u"ConstraintIndex") = i;
                const ScriptName first = Field<ScriptName>(m, setup, u"ConstraintBone1"), second = Field<ScriptName>(m, setup, u"ConstraintBone2");
                if ((first == ScriptName{} || bone_of(first) >= 0) && (second == ScriptName{} || bone_of(second) >= 0))
                {
                    Field<ScriptObject*>(m, one, u"Owner") = owner; // 8279C680
                    Field<ScriptObject*>(m, one, u"OwnerComponent") = &mesh;
                    Field<int32_t>(m, one, u"SceneIndex") = state.solid_scene;
                    Inside(m, one, u"ConstraintData").Get<int32_t>(u"Dummy") = 1;
                }
            }
            if (bodies > 1)
            {
                const auto apart = state.apart.find(asset);
                if (apart == state.apart.end())
                    throw NotWritten("which bodies of a mesh ignore each other");
                for (const auto& [a, b] : apart->second)
                    solid.world.Ignore(family, uint32_t(a), uint32_t(b));
            }
            JoinBones(m, state, mesh);
            finish();
        }

        // 827734A0, 82C16B50: nothing is pushed by it alone, it only finds what it touches (bPushBody).
        SolidBody PushBody(ScriptMachine& m, ScriptObject& pawn, ScriptObject& main)
        {
            SolidBody body;
            body.kind = SolidBody::Kind::Led, body.ghost = true, body.awake = false;
            body.is = KindOf(1), body.meets = Is(m, pawn, u"SHGame.SHPawn") ? 0x86040000 : 0x86000000;
            const Vector extent = ActorExtent(m, pawn);
            Matrix middle;
            middle.m[0][0] = middle.m[1][1] = middle.m[2][2] = middle.m[3][3] = 1.0f;
            if (Is(m, pawn, u"SHGame.SHPawn")) // 82C16B50
            {
                constexpr float kLower = 12.5f;
                body.place = Field<Matrix>(m, main, u"LocalToWorld");
                middle.m[3][2] = kLower;
                body.shape.blocks.push_back({ middle, { extent.x * 0.75f, extent.y * 0.95f, MulSub(extent.z, 0.95f, kLower) } });
            }
            else // upright, and above what it can step on
            {
                const Matrix& at = Field<Matrix>(m, main, u"LocalToWorld");
                body.place = Matrix::FromRotationAndOrigin({}, { at.m[3][0], at.m[3][1], at.m[3][2] });
                const float lower = (Field<float>(m, pawn, u"MaxStepHeight") + 5.0f) * 0.5f, more = Field<float>(m, pawn, u"RBPushRadius");
                middle.m[3][2] = lower;
                body.shape.blocks.push_back({ middle, { more + extent.x, more + extent.y, extent.z - lower } });
            }
            const Vector& half = body.shape.blocks[0].extent; // of density 1, as it is
            body.mass = 8.0f * half.x * half.y * half.z / (50.0f * 50.0f * 50.0f);
            return body;
        }

        // A body that something else made (`adopt`): what its component would make now
        std::optional<SolidBody> Again(ScriptMachine& m, EngineState& state, ScriptObject& instance)
        {
            ScriptObject* c = Field<ScriptObject*>(m, instance, u"OwnerComponent");
            ScriptObject* owner = c ? OwnerOf(m, *c) : nullptr;
            if (!owner)
                return {};
            if (Field<bool>(m, instance, u"bPushBody"))
            {
                ScriptObject* main = Field<ScriptObject*>(m, *owner, u"CollisionComponent");
                return main ? std::optional(PushBody(m, *owner, *main)) : std::nullopt;
            }
            const bool led = Field<uint8_t>(m, *owner, u"Physics") != kRigidBody;
            Vector scale;
            const Matrix place = WithoutScale(m, *c, scale);
            if (Is(m, *c, u"Engine.BrushComponent"))
                return FromBrush(m, state, *c);
            if (Is(m, *c, u"Engine.TerrainComponent"))
                return FromGround(m, state, *c);
            if (Is(m, *c, u"Engine.StaticMeshComponent") && !ShapeOfMesh(state, Field<ScriptObject*>(m, *c, u"StaticMesh")).simple_for_solids)
                return FromMesh(m, state, *c);
            if (Field<ScriptObject*>(m, *c, u"BodyInstance") == &instance)
            {
                ScriptObject* setup = SetupOf(m, state, *c);
                return setup ? FromSetup(m, state, instance, *setup, place, scale, led, *c, {}) : std::nullopt;
            }
            ScriptObject *asset = Field<ScriptObject*>(m, *c, u"PhysicsAsset"), *all = Field<ScriptObject*>(m, *c, u"PhysicsAssetInstance"), *mesh = Field<ScriptObject*>(m, *c, u"SkeletalMesh");
            const int32_t i = Field<int32_t>(m, instance, u"BodyIndex");
            if (!asset || !all || !mesh || ObjectAt(Field<ScriptArray>(m, *all, u"Bodies"), i) != &instance)
                return {};
            SolidBodies& solid = BodiesIn(state);
            uint32_t& family = solid.families[all];
            if (!family)
            {
                family = ++solid.last_family;
                if (const auto apart = state.apart.find(asset); apart != state.apart.end())
                    for (const auto& [a, b] : apart->second)
                        solid.world.Ignore(family, uint32_t(a), uint32_t(b));
            }
            ScriptObject& setup = *ObjectAt(Field<ScriptArray>(m, *asset, u"BodySetup"), i);
            const int32_t bone = BoneNamed(state, mesh, Field<ScriptName>(m, setup, u"BoneName"));
            if (bone < 0)
                return {};
            Matrix at = BoneInWorld(m, *c, bone);
            at.NormalizeAxes();
            return FromSetup(m, state, instance, setup, at, scale, Field<bool>(m, *c, u"bSkelCompFixed"), *c, { family, uint32_t(i) });
        }

        // 8277CEA8
        void EndBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
        {
            ScriptObject*& instance = Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance");
            if (!instance)
                return;
            const ScriptArray &joints = Field<ScriptArray>(m, *instance, u"Constraints"), &bodies = Field<ScriptArray>(m, *instance, u"Bodies");
            for (int32_t i = 0; i < joints.count; i++)
            {
                if (ScriptObject* one = ObjectAt(joints, i))
                {
                    if (int32_t& joint = Inside(m, *one, u"ConstraintData").Get<int32_t>(u"Dummy"))
                        Field<bool>(m, *one, u"bTerminated") = true, joint = 0;
                    if (const SolidWorld::Id id = JointOf(state, *one))
                        state.solid->world.Part(id);
                    if (state.solid)
                        state.solid->joints.erase(one);
                    Field<ScriptObject*>(m, *one, u"Owner") = Field<ScriptObject*>(m, *one, u"OwnerComponent") = nullptr;
                    Inside(m, *one, u"DummyKinActor").Get<int32_t>(u"Dummy") = 0;
                    state.spare_joints.push_back(one);
                }
                reinterpret_cast<ScriptObject**>(joints.data)[i] = nullptr;
            }
            for (int32_t i = 0; i < bodies.count; i++)
            {
                if (ScriptObject* one = ObjectAt(bodies, i))
                    Drop(m, state, *one), GiveBack(m, state, *one);
                reinterpret_cast<ScriptObject**>(bodies.data)[i] = nullptr;
            }
            if (state.solid)
                if (const auto family = state.solid->families.find(instance); family != state.solid->families.end())
                {
                    state.solid->world.Forget(family->second);
                    state.solid->families.erase(family);
                }
            instance = nullptr;
        }

        // 8277B4F0
        void Hold(ScriptMachine& m, EngineState& state, ScriptObject& instance, bool led)
        {
            if (led && Field<bool>(m, instance, u"bForceUnfixed"))
                return;
            const SolidWorld::Id id = BodyOf(m, state, &instance);
            if (id && !BodiesIn(state).world.IsStill(id))
                BodiesIn(state).world.SetFree(id, !led);
        }

        template <typename F> void EachBody(ScriptMachine& m, ScriptObject& mesh, const F& use)
        {
            ScriptObject *instance = Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"), *asset = Field<ScriptObject*>(m, mesh, u"PhysicsAsset");
            if (!instance || !asset)
                return;
            const ScriptArray &bodies = Field<ScriptArray>(m, *instance, u"Bodies"), &setups = Field<ScriptArray>(m, *asset, u"BodySetup");
            for (int32_t i = 0; i < bodies.count; i++)
                if (ScriptObject *one = ObjectAt(bodies, i), *setup = ObjectAt(setups, i); one && setup)
                    use(*one, *setup);
        }
        bool SingleBody(ScriptMachine& m, ScriptObject& c) { return !Is(m, c, u"Engine.SkeletalMeshComponent") || Field<int32_t>(m, c, u"bUseSingleBodyPhysics"); }

        void Lead(SolidWorld& world, SolidWorld::Id id, const Matrix& place, bool at_once, float near_enough)
        {
            if (!(SizeOf(place) > near_enough) || Same(place, world.PlaceOf(id), near_enough))
                return;
            if (!at_once && !world.IsFree(id))
                world.Lead(id, place);
            else
                world.Put(id, place);
        }
    }

    Matrix WithoutScale(ScriptMachine& m, ScriptObject& c, Vector& scale)
    {
        const Vector& each = Field<Vector>(m, c, u"Scale3D");
        const float all = Field<float>(m, c, u"Scale");
        scale = { each.x * all, all * each.y, each.z * all };
        if (ScriptObject* owner = OwnerOf(m, c); owner && !Field<bool>(m, c, u"AbsoluteScale"))
        {
            const Vector& further = Field<Vector>(m, *owner, u"DrawScale3D");
            const float by = Field<float>(m, *owner, u"DrawScale");
            scale = { scale.x * (further.x * by), scale.y * (further.y * by), scale.z * (further.z * by) };
        }
        Matrix world;
        if (IsNothing(scale))
        {
            world.m[0][0] = world.m[1][1] = world.m[2][2] = world.m[3][3] = 1.0f;
            return world;
        }
        world = Field<Matrix>(m, c, u"LocalToWorld");
        const float back[] = { 1.0f / scale.x, 1.0f / scale.y, 1.0f / scale.z };
        for (size_t i = 0; i < 3; i++)
            for (size_t k = 0; k < 3; k++)
                world.m[i][k] *= back[i];
        return world;
    }

    SolidWorld::Id BodyOf(ScriptMachine& m, EngineState& state, ScriptObject* instance)
    {
        if (!instance || !Handle(m, *instance))
            return 0;
        SolidBodies& all = BodiesIn(state);
        if (const auto at = all.of.find(instance); at != all.of.end())
            return at->second;
        if (all.adopt)
            if (std::optional<SolidBody> again = Again(m, state, *instance))
            {
                all.adopt(*instance, *again);
                if (const auto id = all.world.Add(*again))
                    return all.of[instance] = *id;
            }
        throw NotWritten("a solid body from before");
    }

    ScriptObject* FirstBody(ScriptMachine& m, ScriptObject& c)
    {
        const auto there = [&](ScriptObject* one) { return one && Handle(m, *one) ? one : nullptr; };
        if (!Is(m, c, u"Engine.SkeletalMeshComponent"))
            return there(m.Use(Field<ScriptObject*>(m, c, u"BodyInstance")));
        if (Field<int32_t>(m, c, u"bUseSingleBodyPhysics"))
            return there(m.Use(Field<ScriptObject*>(m, c, u"BodyInstance")));
        ScriptObject* const all = m.Use(Field<ScriptObject*>(m, c, u"PhysicsAssetInstance"));
        const int32_t root = all ? Field<int32_t>(m, *all, u"RootBodyIndex") : -1;
        return root >= 0 && root < Field<ScriptArray>(m, *all, u"Bodies").count ? there(m.Use(ObjectAt(Field<ScriptArray>(m, *all, u"Bodies"), root))) : nullptr;
    }

    // Function 636
    static void BeginBones(ScriptMachine& m, EngineState& state, ScriptObject& c, bool led)
    {
        MakeBones(m, state, c, led);
        if (!Is(m, c, u"SHGame.SHAnimSkelMeshComponent")) // 82BB0728, 82BAD348
            return;
        bool led_all = true;
        EachBody(m, c, [&](ScriptObject& one, ScriptObject&) {
            if (const SolidWorld::Id id = BodyOf(m, state, &one))
                led_all = led_all && !BodiesIn(state).world.IsFree(id);
        });
        Field<bool>(m, c, u"bPhysicsAssetFixed") = led_all;
    }

    ScriptObject* MatterOf(ScriptMachine& m, const EngineState& state, ScriptObject& instance)
    {
        ScriptObject* of = Field<ScriptObject*>(m, instance, u"OwnerComponent");
        if (ScriptObject* own = Field<ScriptObject*>(m, instance, u"PhysMaterialOverride"))
            return own;
        if (of)
        {
            if (ScriptObject* own = Is(m, *of, u"Engine.PrimitiveComponent") ? Field<ScriptObject*>(m, *of, u"PhysMaterialOverride") : nullptr)
                return own;
            ScriptObject* setup = nullptr;
            if (Is(m, *of, u"Engine.StaticMeshComponent"))
            {
                if (ScriptObject* mesh = Field<ScriptObject*>(m, *of, u"StaticMesh"))
                    setup = ShapeOfMesh(state, mesh).bodies;
            }
            else if (ScriptObject* asset = Is(m, *of, u"Engine.SkeletalMeshComponent") ? Field<ScriptObject*>(m, *of, u"PhysicsAsset") : nullptr)
                setup = ObjectAt(Field<ScriptArray>(m, *asset, u"BodySetup"), Field<int32_t>(m, instance, u"BodyIndex"));
            if (ScriptObject* own = setup ? Field<ScriptObject*>(m, *setup, u"PhysMaterial") : nullptr)
                return own;
        }
        return UsualMatter(m, state);
    }

    void MakeBody(ScriptMachine& m, EngineState& state, ScriptObject& c, bool led)
    {
        if (!state.bodies || !Is(m, c, u"Engine.PrimitiveComponent") || Field<bool>(m, c, u"bDisableAllRigidBody"))
            return;
        if (Is(m, c, u"Engine.StaticMeshComponent"))
            return Is(m, c, u"Engine.InstancedStaticMeshComponent") ? void() : MakeMesh(m, state, c, led);
        if (Is(m, c, u"Engine.BrushComponent"))
            return MakeBrush(m, state, c);
        if (Is(m, c, u"Engine.TerrainComponent"))
            return MakeGround(m, state, c);
        if (Is(m, c, u"Engine.PhysXDestructibleComponent") || Is(m, c, u"Engine.LandscapeHeightfieldCollisionComponent"))
            throw NotWritten("the solid bodies of a special component");
        if (!Is(m, c, u"Engine.SkeletalMeshComponent"))
            return; // 8278FE28: what others are made of (function 400) is not known

        // 82795DB0
        Field<bool>(m, c, u"bSkelCompFixed") = led;
        if (Field<int32_t>(m, c, u"bUseSingleBodyPhysics"))
        {
            if (!Field<ScriptObject*>(m, c, u"BodyInstance"))
                MakePlain(m, state, c, led);
        }
        else if (Field<bool>(m, c, u"bHasPhysicsAssetInstance") && Field<ScriptObject*>(m, c, u"SkeletalMesh"))
        {
            BeginBones(m, state, c, led);
        }
        if (Field<bool>(m, c, u"bEnableClothSimulation"))
            BeginCloth(m, state, c);
        const ScriptArray& parts = Field<ScriptArray>(m, c, u"Attachments");
        for (int32_t i = 0; i < parts.count; i++)
            if (ScriptObject* part = InList(m, c, u"Attachments", parts, i).Get<ScriptObject*>(u"Component"); part && Field<bool>(m, *part, u"bAttached"))
                MakeBody(m, state, *part, led);
    }

    void EndBody(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        if (!Is(m, c, u"Engine.PrimitiveComponent") || Is(m, c, u"Engine.ApexComponentBase"))
            return;
        if (ScriptObject*& instance = Field<ScriptObject*>(m, c, u"BodyInstance"))
        {
            Drop(m, state, *instance);
            GiveBack(m, state, *instance);
            instance = nullptr;
        }
        if (!Is(m, c, u"Engine.SkeletalMeshComponent")) // 82795FF8
            return;
        EndBones(m, state, c);
        EndCloth(m, state, c);
        const ScriptArray& parts = Field<ScriptArray>(m, c, u"Attachments");
        for (int32_t i = 0; i < parts.count; i++)
            if (ScriptObject* part = InList(m, c, u"Attachments", parts, i).Get<ScriptObject*>(u"Component"))
                EndBody(m, state, *part);
    }

    void MakeWalls(ScriptMachine& m, EngineState& state, const Level& level)
    {
        if (!level.has_walls || !state.bodies || BodiesIn(state).walls.contains(level.model))
            return;
        const auto walls = state.walls.find(level.model);
        if (walls == state.walls.end())
            throw NotWritten("walls whose file was not read");
        SolidBody body;
        body.place = Matrix::FromRotationAndOrigin({}, {});
        body.shape.triangles.corners = WallTriangles(walls->second, body.shape.triangles.points);
        if (body.shape.Empty())
            return;
        body.is = KindOf(0);
        SetMatter(m, body, UsualMatter(m, state));
        if (const auto id = BodiesIn(state).world.Add(body))
            BodiesIn(state).walls[level.model] = *id;
    }
    void EndWalls(EngineState& state, const Level& level)
    {
        if (!state.solid || !level.has_walls)
            return;
        if (const auto at = state.solid->walls.find(level.model); at != state.solid->walls.end())
        {
            state.solid->world.Remove(at->second);
            state.solid->walls.erase(at);
        }
    }

    void MakeBodies(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        if (Is(m, actor, u"Engine.Terrain")) // 827732E0
        {
            const ScriptArray& parts = Field<ScriptArray>(m, actor, u"TerrainComponents");
            for (int32_t i = 0; state.bodies && i < parts.count; i++)
                if (ScriptObject* c = ObjectAt(parts, i); c && Field<bool>(m, *c, u"bAttached"))
                    MakeBody(m, state, *c, true);
            if (state.bodies)
                RefuseThingsOnGround(m, actor);
            return;
        }
        const bool person = Is(m, actor, u"SHGame.SHPawn");
        ScriptObject* mesh = person ? Field<ScriptObject*>(m, actor, u"Mesh") : nullptr;
        if (mesh) // 82C16608
        {
            Field<uint8_t>(m, *mesh, u"RBChannel") = 2; // a pawn
            RenewBodyKind(m, state, *mesh);
        }
        else if (Is(m, actor, u"SHGame.SHPoliceCarBase")) // 82C3E940
        {
            ScriptObject* const car = m.Use(Field<ScriptObject*>(m, actor, u"SkeletalMeshComponent"));
            Field<uint8_t>(m, car ? *car : throw ScriptError("a police car without a mesh"), u"RBChannel") = 0;
            RenewBodyKind(m, state, *car);
        }
        if (state.bodies && !Field<bool>(m, actor, u"bDeleteMe"))
        {
            const bool only_main = Field<uint8_t>(m, actor, u"Physics") == kRigidBody;
            const ScriptArray& all = Field<ScriptArray>(m, actor, u"Components");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* c = ObjectAt(all, i); c && Field<bool>(m, *c, u"bAttached") && (!only_main || c == Field<ScriptObject*>(m, actor, u"CollisionComponent")))
                    MakeBody(m, state, *c, !only_main);
        }
        if (Is(m, actor, u"Engine.Pawn"))
            MakePushBody(m, state, actor, Field<bool>(m, actor, u"bPushesRigidBodies"));
        if (mesh && Field<uint8_t>(m, actor, u"Physics") != kRigidBody)
            EachBody(m, *mesh, [&](ScriptObject& one, ScriptObject& setup) {
                if (!Field<bool>(m, setup, u"bAlwaysFullAnimWeight"))
                    return;
                if (const SolidWorld::Id id = BodyOf(m, state, &one); id && !BodiesIn(state).world.IsStill(id)) // 8277B5C8
                    BodiesIn(state).world.SetFree(id, true);
            });
    }

    void EndBodies(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        const ScriptArray& all = Field<ScriptArray>(m, actor, Is(m, actor, u"Engine.Terrain") ? u"TerrainComponents" : u"Components"); // 82773438
        for (int32_t i = 0; i < all.count; i++)
            if (ScriptObject* c = ObjectAt(all, i))
                EndBody(m, state, *c);
        if (Is(m, actor, u"Engine.Pawn"))
            MakePushBody(m, state, actor, false);
    }

    void MakePushBody(ScriptMachine& m, EngineState& state, ScriptObject& pawn, bool one)
    {
        Field<bool>(m, pawn, u"bPushesRigidBodies") = one;
        ScriptObject*& instance = Field<ScriptObject*>(m, pawn, u"PhysicsPushBody");
        if (!one)
        {
            if (instance)
                Drop(m, state, *instance);
            instance = nullptr;
            return;
        }
        ScriptObject* main = Field<ScriptObject*>(m, pawn, u"CollisionComponent");
        if (instance || !main || !Field<bool>(m, *main, u"bAttached") || !state.bodies)
            return;
        const SolidBody body = PushBody(m, pawn, *main);
        ScriptObject& made = NewBody(m, state);
        Keep(m, state, made, body);
        Field<bool>(m, made, u"bEnableCollisionResponse") = false;
        Field<bool>(m, made, u"bPushBody") = true;
        Field<ScriptObject*>(m, made, u"OwnerComponent") = Field<ScriptObject*>(m, pawn, u"Mesh");
        instance = &made;
    }

    void LeadPushBody(ScriptMachine& m, EngineState& state, ScriptObject& pawn)
    {
        ScriptObject *main = Field<ScriptObject*>(m, pawn, u"CollisionComponent"), *instance = Field<ScriptObject*>(m, pawn, u"PhysicsPushBody");
        if (!main || !instance || !Field<bool>(m, *main, u"bAttached"))
            return;
        const SolidWorld::Id id = BodyOf(m, state, instance);
        if (!id)
            return;
        Matrix place = Field<Matrix>(m, *main, u"LocalToWorld");
        if (!Is(m, pawn, u"SHGame.SHPawn")) // upright
            place = Matrix::FromRotationAndOrigin({}, { place.m[3][0], place.m[3][1], place.m[3][2] });
        if (!Broken(place) && !(SizeOf(place) < kNothing))
            BodiesIn(state).world.Lead(id, place);
    }

    void HoldBody(ScriptMachine& m, EngineState& state, ScriptObject& c, bool led)
    {
        if (SingleBody(m, c))
        {
            if (ScriptObject* instance = Field<ScriptObject*>(m, c, u"BodyInstance")) // 8278FED0
                Hold(m, state, *instance, led);
            if (Is(m, c, u"Engine.SkeletalMeshComponent"))
                Field<bool>(m, c, u"bSkelCompFixed") = led;
            return;
        }
        if (!led)
            JoinBones(m, state, c);
        Field<bool>(m, c, u"bSkelCompFixed") = led; // 82795F38
        EachBody(m, c, [&](ScriptObject& one, ScriptObject& setup) { Hold(m, state, one, led || Field<bool>(m, setup, u"bFixed")); });
    }

    void HoldBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool led)
    {
        if (!led)
            JoinBones(m, state, mesh);
        EachBody(m, mesh, [&](ScriptObject& one, ScriptObject&) { Hold(m, state, one, led); });
    }

    void GiveBoneBodies(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool has)
    {
        bool& now = Field<bool>(m, mesh, u"bHasPhysicsAssetInstance");
        if (has && !now)
        {
            PoseMesh(m, state, mesh, 0.0f);
            BeginBones(m, state, mesh, Field<bool>(m, mesh, u"bSkelCompFixed"));
        }
        else if (!has && now)
            EndBones(m, state, mesh);
        now = has;
    }

    void HoldBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        if (ScriptObject* const instance = m.Use(Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance")))
        {
            const ScriptArray& bodies = Field<ScriptArray>(m, *instance, u"Bodies");
            for (int32_t i = 0; i < bodies.count; i++)
                {
                ScriptObject* const one = m.Use(ObjectAt(bodies, i));
                if (!one)
                    throw ScriptError("a mesh without one of its bodies");
                Hold(m, state, *one, true);
            }
        }
    }

    void HurryBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool fast)
    {
        EachBody(m, mesh, [&](ScriptObject& one, ScriptObject&) {
            if (const SolidWorld::Id id = BodyOf(m, state, &one); id && !BodiesIn(state).world.IsStill(id))
                BodiesIn(state).world.SetFast(id, fast);
        });
    }

    void EaseBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptName bone)
    {
        ScriptObject* const look = m.Use(Field<ScriptObject*>(m, mesh, u"SkeletalMesh"));
        if (!look)
            return;
        const Skeleton& skeleton = SkeletonOf(state, look);
        const auto place = [&](ScriptName name) { return int32_t(std::ranges::find(skeleton.bones, name) - skeleton.bones.begin()); };
        const int32_t count = int32_t(skeleton.bones.size()), first = place(bone);
        if (first == count)
            return;
        EachBody(m, mesh, [&](ScriptObject& one, ScriptObject& setup) {
            int32_t at = place(Field<ScriptName>(m, setup, u"BoneName"));
            if (at == count)
                return;
            while (at > first) // 8273A580: whoever carries a bone comes before it
                at = skeleton.parents.at(size_t(at));
            if (at != first)
                return;
            if (const SolidWorld::Id id = BodyOf(m, state, &one); id && !BodiesIn(state).world.IsGhost(id))
                BodiesIn(state).world.SetGhost(id, true);
            Field<bool>(m, one, u"bEnableCollisionResponse") = false;
        });
    }

    void DampBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, float linear, float angular)
    {
        EachBody(m, mesh, [&](ScriptObject& one, ScriptObject&) {
            if (const SolidWorld::Id id = BodyOf(m, state, &one); id && !BodiesIn(state).world.IsStill(id))
                BodiesIn(state).world.SetDamping(id, linear, angular);
        });
    }

    void PushBodyAt(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& push, const Vector& place, ScriptName bone, bool speed)
    {
        ScriptObject* body = Field<ScriptObject*>(m, c, u"BodyInstance"); // function 524, 8278FF38
        if (ScriptObject* const bones = Is(m, c, u"Engine.SkeletalMeshComponent") ? Field<ScriptObject*>(m, c, u"PhysicsAssetInstance") : nullptr)
        {
            int32_t at = Field<int32_t>(m, *bones, u"RootBodyIndex");
            if (!(bone == ScriptName{}))
            {
                ScriptObject* const asset = Field<ScriptObject*>(m, c, u"PhysicsAsset"); // 8277A408
                if (!asset)
                    throw ScriptError("the body of a bone without an asset that has it");
                const ScriptArray& setups = Field<ScriptArray>(m, *asset, u"BodySetup");
                for (at = setups.count - 1; at >= 0; at--)
                    if (ScriptObject* const one = ObjectAt(setups, at); one && Field<ScriptName>(m, *one, u"BoneName") == bone)
                        break;
            }
            body = ObjectAt(Field<ScriptArray>(m, *bones, u"Bodies"), at);
        }
        const bool centre = place.x == 0.0f && place.y == 0.0f && place.z == 0.0f;
        const SolidWorld::Id id = body ? BodyOf(m, state, body) : 0;
        if (id && BodiesIn(state).world.IsFree(id))
        {
            SolidWorld& world = BodiesIn(state).world;
            if (speed && !centre)
                throw NotWritten("another speed for one place of a body");
            const float by = speed ? world.MassOf(id) : 1.0f;
            world.Push(id, { push.x * by, push.y * by, push.z * by }, centre ? std::nullopt : std::optional(place));
            world.Wake(id);
        }
        if (Is(m, c, u"Engine.SkeletalMeshComponent") && !centre)
        {
            PushCloth(m, state, c, push, place, speed);
            if (Field<bool>(m, c, u"bEnableSoftBodySimulation"))
                throw NotWritten("a push on a soft body");
        }
    }
    void PushBody(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& push) { PushBodyAt(m, state, c, push, {}, {}, false); }

    namespace
    {
        template <typename F> void EachFreeBody(ScriptMachine& m, EngineState& state, ScriptObject& c, const F& use)
        {
            const auto one = [&](ScriptObject* instance) {
                if (const SolidWorld::Id id = instance ? BodyOf(m, state, instance) : 0; id && BodiesIn(state).world.IsFree(id))
                    use(id);
            };
            if (SingleBody(m, c))
                one(Field<ScriptObject*>(m, c, u"BodyInstance"));
            else
                EachBody(m, c, [&](ScriptObject& instance, ScriptObject&) { one(&instance); });
        }
    }

    void PushBodies(ScriptMachine& m, EngineState& state, ScriptObject& c, const std::function<std::optional<BodyForce>(const Vector& place, const Vector& speed)>& force)
    {
        if (Is(m, c, u"Engine.SkeletalMeshComponent") && HasCloth(m, c) && Field<bool>(m, c, u"bEnableClothSimulation") && !Field<bool>(m, c, u"bClothFrozen") && Field<float>(m, c, u"ClothForceScale") > 0.0f)
            throw NotWritten("forces on cloth"); // 8278D880
        EachFreeBody(m, state, c, [&](SolidWorld::Id id) { // 8278D6A0
            SolidWorld& world = BodiesIn(state).world;
            const Vector at = world.CentreOf(id), speed = world.VelocityOf(id);
            if (const std::optional<BodyForce> r = force(at, { speed.x * 0.02f, speed.y * 0.02f, speed.z * 0.02f }))
                world.PushOn(id, r->push, at), world.TurnOn(id, r->turn);
        });
    }

    bool HasFreeBody(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        ScriptObject* const instance = Field<ScriptObject*>(m, c, u"BodyInstance");
        const SolidWorld::Id id = instance ? BodyOf(m, state, instance) : 0;
        return id && BodiesIn(state).world.IsFree(id);
    }

    void PushBodiesFrom(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& from, float radius, float strength, bool weaker, bool speed)
    {
        EachFreeBody(m, state, c, [&](SolidWorld::Id id) {
            SolidWorld& world = BodiesIn(state).world;
            const Vector at = world.CentreOf(id);
            Vector to{ at.x - from.x, at.y - from.y, at.z - from.z };
            const float far = std::sqrt(MulAdd(to.x, to.x, MulAdd(to.z, to.z, to.y * to.y)));
            if (far > radius)
                return;
            to.Normalize(0x1.5798eep-27f); // 1e-8
            const float by = (weaker ? (1.0f - far / radius) * strength : strength) * (speed ? world.MassOf(id) : 1.0f);
            world.Push(id, { to.x * by, to.y * by, to.z * by });
            world.Wake(id);
        });
    }

    void WakeBodies(ScriptMachine& m, EngineState& state, ScriptObject& c, bool awake)
    {
        const auto wake = [&](ScriptObject& instance) {
            if (const SolidWorld::Id id = BodyOf(m, state, &instance))
                BodiesIn(state).world.Wake(id, awake);
        };
        if (Is(m, c, u"Engine.SkeletalMeshComponent") && Field<ScriptObject*>(m, c, u"PhysicsAssetInstance"))
            EachBody(m, c, [&](ScriptObject& one, ScriptObject&) { wake(one); });
        else if (ScriptObject* instance = Field<ScriptObject*>(m, c, u"BodyInstance"))
            wake(*instance);
    }

    bool IsAwake(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        const auto awake = [&](ScriptObject& instance) {
            const SolidWorld::Id id = BodyOf(m, state, &instance);
            return id && BodiesIn(state).world.IsAwake(id);
        };
        if (!SingleBody(m, c))
        {
            bool any = false;
            EachBody(m, c, [&](ScriptObject& one, ScriptObject&) { any = any || awake(one); });
            return any;
        }
        ScriptObject* const instance = Field<ScriptObject*>(m, c, u"BodyInstance");
        return instance && awake(*instance);
    }

    void SetBlockBodies(ScriptMachine& m, EngineState& state, ScriptObject& c, bool block)
    {
        const auto set = [&](ScriptObject& instance, bool solid) {
            if (const SolidWorld::Id id = BodyOf(m, state, &instance))
                BodiesIn(state).world.SetSolid(id, solid);
        };
        if (Is(m, c, u"Engine.SkeletalMeshComponent")) // 82790890
        {
            const bool apart = Field<bool>(m, c, u"bNotUpdatingKinematicDueToDistance");
            EachBody(m, c, [&](ScriptObject& one, ScriptObject& setup) { set(one, block && !apart && !Field<bool>(m, setup, u"bNoCollision")); });
        }
        else if (ScriptObject* instance = Field<ScriptObject*>(m, c, u"BodyInstance")) // 8278DE88
        {
            ScriptObject* setup = SetupOf(m, state, c);
            set(*instance, block && !(setup && Field<bool>(m, *setup, u"bNoCollision")));
        }
        Field<bool>(m, c, u"BlockRigidBody") = block;
    }

    void RenewBodyKind(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        const auto set = [&](ScriptObject& instance) {
            if (const SolidWorld::Id id = BodyOf(m, state, &instance))
                BodiesIn(state).world.SetKind(id, KindOf(Field<uint8_t>(m, c, u"RBChannel")), MeetsOf(m, c));
        };
        if (ScriptObject* instance = Field<ScriptObject*>(m, c, u"BodyInstance"))
            set(*instance);
        if (Is(m, c, u"Engine.SkeletalMeshComponent"))
            EachBody(m, c, [&](ScriptObject& one, ScriptObject&) { set(one); });
    }

    void LeadBody(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        if (!SingleBody(m, c)) // 827917C8
            return;
        const SolidWorld::Id id = BodyOf(m, state, Field<ScriptObject*>(m, c, u"BodyInstance"));
        if (!id)
            return;
        SolidWorld& world = BodiesIn(state).world;
        if (world.IsStill(id) || world.IsFree(id))
            return;
        Vector scale;
        const Matrix place = WithoutScale(m, c, scale);
        if (!IsNothing(scale))
            Lead(world, id, place, false, kNothing);
    }

    void LeadBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool all, bool at_once)
    {
        if (Broken(Field<Matrix>(m, mesh, u"LocalToWorld")))
            return;
        ScriptObject* bones_of = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
        if (!bones_of)
            return;
        EachBody(m, mesh, [&](ScriptObject& one, ScriptObject& setup) {
            const SolidWorld::Id id = BodyOf(m, state, &one);
            if (!id || BodiesIn(state).world.IsStill(id))
                return;
            const int32_t bone = BoneNamed(state, bones_of, Field<ScriptName>(m, setup, u"BoneName"));
            if (bone < 0)
                return;
            SolidWorld& world = BodiesIn(state).world;
            const ScriptArray& places = Field<ScriptArray>(m, mesh, u"SpaceBases"); // its own, also if another mesh moves its bones
            if (bone >= places.count)
                return;
            const Members atom = InList(m, mesh, u"SpaceBases", places, bone);
            Matrix place = ToMatrix(atom.Get<Quaternion>(u"Rotation"), atom.Get<Vector>(u"Translation"), atom.Get<float>(u"Scale")) * Field<Matrix>(m, mesh, u"LocalToWorld");
            place.NormalizeAxes();
            if (!world.IsFree(id) || all)
                Lead(world, id, place, at_once, kHardlyAnything);
            if (world.IsFree(id) && (Field<bool>(m, one, u"bEnableBoneSpringLinear") || Field<bool>(m, one, u"bEnableBoneSpringAngular")))
                LeadSpring(m, state, one, place);
        });
    }

    void BlendBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        if (!Field<ScriptObject*>(m, mesh, u"SkeletalMesh") || !Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"))
            return;
        const float weight = Field<float>(m, mesh, u"PhysicsWeight");
        const bool some_wholly = Field<bool>(m, mesh, u"bEnableFullAnimWeightBodies");
        if (!(weight > 0x1.4f8b58p-17f) && !(some_wholly && !Field<bool>(m, mesh, u"bNotUpdatingKinematicDueToDistance")))
            return;
        if (Field<bool>(m, mesh, u"bSkipAllUpdateWhenPhysicsAsleep") && Field<int32_t>(m, mesh, u"FramesPhysicsAsleep") > 5 && !IsAwake(m, state, mesh))
            if (ScriptObject* const owner = OwnerOf(m, mesh); owner && Field<uint8_t>(m, *owner, u"Physics") == kRigidBody)
                return;

        // 827771E0
        Vector scale;
        WithoutScale(m, mesh, scale);
        if (!(std::fabs(scale.x - scale.y) < kNothing) || !(std::fabs(scale.y - scale.z) < kNothing) || !Field<ScriptObject*>(m, mesh, u"PhysicsAsset"))
            return;
        const Skeleton& skeleton = SkeletonOf(state, Field<ScriptObject*>(m, mesh, u"SkeletalMesh"));
        std::vector<std::optional<PlacedBone>> known(skeleton.bones.size());
        EachBody(m, mesh, [&](ScriptObject& one, ScriptObject& setup) {
            const SolidWorld::Id id = BodyOf(m, state, &one);
            const auto bone = std::ranges::find(skeleton.bones, Field<ScriptName>(m, setup, u"BoneName"));
            if (!id || bone == skeleton.bones.end())
                return;
            const Matrix at = BodiesIn(state).world.PlaceOf(id);
            const bool wholly = some_wholly && (Field<bool>(m, setup, u"bAlwaysFullAnimWeight") || Field<bool>(m, one, u"bInstanceAlwaysFullAnimWeight"));
            known[size_t(bone - skeleton.bones.begin())] = PlacedBone{ ToQuaternion(at, true), { at.m[3][0], at.m[3][1], at.m[3][2] }, wholly ? 1.0f : weight };
        });
        ComposeWithPlaces(m, state, mesh, scale.x, [&](uint8_t bone) { return known.at(bone); });
    }

    void CarryBodies(ScriptMachine& m, EngineState& state, ScriptObject& mesh, const Vector& by, const Rotator& turn)
    {
        const bool turned = ((turn.pitch | turn.yaw | turn.roll) & 0xFFFF) != 0;
        if (!turned && by.x == 0.0f && by.y == 0.0f && by.z == 0.0f)
            return;
        Matrix way, around;
        if (turned)
        {
            ScriptObject* const owner = OwnerOf(m, mesh);
            if (!owner)
                throw ScriptError("bodies are carried along with nobody");
            const Vector& to = Field<Vector>(m, *owner, u"Location"); // it is there already
            const Rotator& now = Field<Rotator>(m, *owner, u"Rotation");
            const Matrix before = Matrix::FromRotationAndOrigin({ now.pitch - turn.pitch, now.yaw - turn.yaw, now.roll - turn.roll }, { to.x - by.x, to.y - by.y, to.z - by.z });
            way = before.Inverse() * Matrix::FromRotationAndOrigin(now, to), around = Matrix::FromRotationAndOrigin(turn, {});
        }
        const auto turned_too = [&](const Vector& v) {
            const auto& a = around.m;
            return Vector{ v.x * a[0][0] + v.y * a[1][0] + v.z * a[2][0], v.x * a[0][1] + v.y * a[1][1] + v.z * a[2][1], v.x * a[0][2] + v.y * a[1][2] + v.z * a[2][2] };
        };
        EachBody(m, mesh, [&](ScriptObject& one, ScriptObject&) {
            const SolidWorld::Id id = BodyOf(m, state, &one);
            SolidWorld& world = BodiesIn(state).world;
            if (!id || world.IsStill(id) || !world.IsFree(id)) // 8277B5C8
                return;
            Matrix place = world.PlaceOf(id);
            if (turned)
            {
                const Vector velocity = world.VelocityOf(id), spin = world.SpinOf(id);
                world.Put(id, place * way), world.SetVelocity(id, turned_too(velocity), turned_too(spin));
                return;
            }
            place.m[3][0] += by.x, place.m[3][1] += by.y, place.m[3][2] += by.z;
            world.Put(id, place);
        });
    }

    namespace
    {
        // The free ones of a component. `use` gets the instance that is said to have the body.
        template <typename F> void EachFree(ScriptMachine& m, EngineState& state, ScriptObject& c, const F& use)
        {
            const auto one = [&](ScriptObject& instance) {
                if (const SolidWorld::Id id = BodyOf(m, state, &instance); id && BodiesIn(state).world.IsFree(id))
                    use(BodiesIn(state).world, id);
            };
            if (!SingleBody(m, c))
                EachBody(m, c, [&](ScriptObject& instance, ScriptObject&) { one(instance); });
            else if (ScriptObject* const instance = Field<ScriptObject*>(m, c, u"BodyInstance"))
                one(*instance);
        }
    }

    // Function 432: 82790D20, 8278E510
    void SetSpin(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& spin, bool further)
    {
        if (SingleBody(m, c))
            return EachFree(m, state, c, [&](SolidWorld& world, SolidWorld::Id id) { world.SetVelocity(id, world.VelocityOf(id), further ? spin + world.SpinOf(id) : spin); });
        ScriptObject* const made = Field<ScriptObject*>(m, c, u"PhysicsAssetInstance");
        if (!made)
            return;
        const int32_t root = Field<int32_t>(m, *made, u"RootBodyIndex");
        const ScriptArray& bodies = Field<ScriptArray>(m, *made, u"Bodies");
        const SolidWorld::Id first = root >= 0 && root < bodies.count ? BodyOf(m, state, ObjectAt(bodies, root)) : 0;
        if (!first)
            return;
        const Matrix place = BodiesIn(state).world.PlaceOf(first);
        EachFree(m, state, c, [&](SolidWorld& world, SolidWorld::Id id) { // all of them around the first
            const Vector at = world.CentreOf(id), off{ at.x - place.m[3][0], at.y - place.m[3][1], at.z - place.m[3][2] };
            const Vector around{ MulSub(off.z, spin.y, off.y * spin.z), MulSub(off.x, spin.z, off.z * spin.x), MulSub(off.y, spin.x, off.x * spin.y) };
            world.SetVelocity(id, further ? around + world.VelocityOf(id) : around, further ? spin + world.SpinOf(id) : spin);
        });
    }

    void SetSpeed(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& velocity, bool further)
    {
        EachFree(m, state, c, [&](SolidWorld& world, SolidWorld::Id id) { world.SetVelocity(id, further ? velocity + world.VelocityOf(id) : velocity, world.SpinOf(id)); });
    }

    void RegisterSolidBodies(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.PrimitiveComponent.SetRBLinearVelocity", [&state](NativeCall& call) { SetSpeed(call.machine, state, *call.self, call.Get<Vector>(0), call.Get<bool>(1)); }); // 8278E448
        machine.Register(u"Engine.PrimitiveComponent.SetRBAngularVelocity", [&state](NativeCall& call) { SetSpin(call.machine, state, *call.self, call.Get<Vector>(0), call.Get<bool>(1)); }); // 8278E5E0
        machine.Register(u"Engine.PrimitiveComponent.AddImpulse", [&state](NativeCall& call) { // 8278EDB8
            PushBodyAt(call.machine, state, *call.self, call.Get<Vector>(0), call.Get(1, Vector{}), call.Get(2, ScriptName{}), call.Get(3, false));
        });
        machine.Register(u"Engine.PrimitiveComponent.SetNotifyRigidBodyCollision", [](NativeCall& call) { Field<bool>(call.machine, *call.self, u"bNotifyRigidBodyCollision") = call.Get<bool>(0); }); // 8278E050
        machine.Register(u"Engine.PrimitiveComponent.RigidBodyIsAwake", [&state](NativeCall& call) { // 8278EBB8
            if (!(call.Get<ScriptName>(0) == ScriptName{}) && !SingleBody(call.machine, *call.self))
                throw NotWritten("whether one bone moves");
            call.Return(IsAwake(call.machine, state, *call.self));
        });
        machine.Register(u"Engine.SkeletalMeshComponent.SetHasPhysicsAssetInstance", [&state](NativeCall& call) { GiveBoneBodies(call.machine, state, *call.self, call.Get<bool>(0)); }); // 82796160
        machine.Register(u"Engine.PhysicsAssetInstance.SetAllBodiesFixed", [&state](NativeCall& call) { // 8255BB00
            ScriptMachine& m = call.machine;
            const bool led = call.Get<bool>(0);
            const ScriptArray& bodies = Field<ScriptArray>(m, *call.self, u"Bodies");
            ScriptObject *const first = bodies.count ? ObjectAt(bodies, 0) : nullptr, *const mesh = first ? Field<ScriptObject*>(m, *first, u"OwnerComponent") : nullptr;
            if (!led && mesh)
                JoinBones(m, state, *mesh);
            for (int32_t i = 0; i < bodies.count; i++)
                if (ScriptObject* const one = ObjectAt(bodies, i))
                    Hold(m, state, *one, led);
        });
        machine.Register(u"Engine.PhysicsAssetInstance.SetFullAnimWeightBonesFixed", [&state](NativeCall& call) { // 8255CC30: those that only the animation moves
            ScriptMachine& m = call.machine;
            const bool led = call.Get<bool>(0);
            ScriptObject* const mesh = m.Use(call.Get<ScriptObject*>(1));
            ScriptObject *const asset = mesh ? m.Use(Field<ScriptObject*>(m, *mesh, u"PhysicsAsset")) : nullptr, *const all = mesh ? m.Use(Field<ScriptObject*>(m, *mesh, u"PhysicsAssetInstance")) : nullptr;
            if (!asset || !all)
                return;
            const ScriptArray &setups = Field<ScriptArray>(m, *asset, u"BodySetup"), &bodies = Field<ScriptArray>(m, *all, u"Bodies");
            for (int32_t i = 0; i < setups.count; i++)
                if (ScriptObject* const setup = m.Use(ObjectAt(setups, i)); !setup)
                    throw ScriptError("a mesh with bodies of which one is not described");
                else if (Field<bool>(m, *setup, u"bAlwaysFullAnimWeight"))
                    Hold(m, state, i < bodies.count && ObjectAt(bodies, i) ? *ObjectAt(bodies, i) : throw ScriptError("a mesh without a body that it should have"), led);
        });
        machine.Register(u"Engine.SkeletalMeshComponent.UpdateRBBonesFromSpaceBases", [&state](NativeCall& call) { LeadBones(call.machine, state, *call.self, call.Get<bool>(0), call.Get<bool>(1)); }); // 82778950
    }
}
