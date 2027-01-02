#include "solid_world.h"

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/SoftBody/SoftBodyContactListener.h>
#include <Jolt/Physics/SoftBody/SoftBodyCreationSettings.h>
#include <Jolt/Physics/SoftBody/SoftBodyMotionProperties.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace Native
{
    namespace
    {
        constexpr JPH::uint kPaceSteps = 100; // of a joint that is driven at a speed; usually 10
        constexpr float kMetres = 0x1.47ae14p-6f, kUnits = 50.0f; // of one unit, and units in a metre
        constexpr uint32_t kMostBodies = 16384, kMostPairs = 65536, kMostContacts = 16384;
        constexpr size_t kWorkingMemory = 32 * 1024 * 1024;
        constexpr float kUsualStep = 1.0f / 60.0f, kLeastStretch = 0.01f, kLeastMass = 1.0e-6f; // of cloths

        // Jolt's own tables, once for the whole program
        struct Library
        {
            Library()
            {
                JPH::RegisterDefaultAllocator();
                JPH::Factory::sInstance = new JPH::Factory;
                JPH::RegisterTypes();
            }
            ~Library()
            {
                JPH::UnregisterTypes();
                delete JPH::Factory::sInstance;
                JPH::Factory::sInstance = nullptr;
            }
        };

        JPH::Vec3 In(const Vector& v) { return { v.x * kMetres, v.y * kMetres, v.z * kMetres }; }
        Vector Out(JPH::Vec3Arg v) { return { v.GetX() * kUnits, v.GetY() * kUnits, v.GetZ() * kUnits }; }
        JPH::Quat TurnOf(const Matrix& a)
        {
            const Quaternion q = ToQuaternion(a);
            return JPH::Quat(q.x, q.y, q.z, q.w).Normalized();
        }
        Vector OriginOf(const Matrix& a) { return { a.m[3][0], a.m[3][1], a.m[3][2] }; }

        // Bodies of a kind meet those that they want to meet, or that want to meet them
        class Kinds final : public JPH::ObjectLayerPairFilter, public JPH::BroadPhaseLayerInterface, public JPH::ObjectVsBroadPhaseLayerFilter
        {
        public:
            JPH::ObjectLayer Find(uint32_t is, uint32_t meets, bool still)
            {
                const Kind kind{ is, meets, still };
                const auto at = std::find(m_all.begin(), m_all.end(), kind);
                if (at != m_all.end())
                    return JPH::ObjectLayer(at - m_all.begin());
                if (m_all.size() >= JPH::cObjectLayerInvalid)
                    throw std::runtime_error("too many kinds of solid bodies");
                m_all.push_back(kind);
                return JPH::ObjectLayer(m_all.size() - 1);
            }
            bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override
            {
                const Kind &x = m_all[a], &y = m_all[b];
                return !(x.still && y.still) && ((x.is & y.meets) || (y.is & x.meets));
            }
            JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
            JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override { return JPH::BroadPhaseLayer(m_all[layer].still ? 0 : 1); }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
            const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override { return layer == JPH::BroadPhaseLayer(0) ? "still" : "moving"; }
#endif
            bool ShouldCollide(JPH::ObjectLayer a, JPH::BroadPhaseLayer b) const override { return !m_all[a].still || b == JPH::BroadPhaseLayer(1); }

        private:
            struct Kind
            {
                uint32_t is, meets;
                bool still;
                bool operator==(const Kind&) const = default;
            };
            std::vector<Kind> m_all;
        };

        class Families final : public JPH::GroupFilter
        {
        public:
            bool CanCollide(const JPH::CollisionGroup& a, const JPH::CollisionGroup& b) const override
            {
                return a.GetGroupID() != b.GetGroupID() || !ignoring.contains(Pair(a.GetGroupID(), a.GetSubGroupID(), b.GetSubGroupID()));
            }
            static std::tuple<uint32_t, uint32_t, uint32_t> Pair(uint32_t family, uint32_t a, uint32_t b) { return { family, std::min(a, b), std::max(a, b) }; }
            std::set<std::tuple<uint32_t, uint32_t, uint32_t>> ignoring;
        };

        // How round Jolt may make the edges of a shape whose smallest half size is this
        float Edges(float least) { return std::min(JPH::cDefaultConvexRadius, least * 0.25f); }

        JPH::ShapeRefC Made(const JPH::ShapeSettings& settings)
        {
            const JPH::ShapeSettings::ShapeResult result = settings.Create();
            return result.IsValid() ? result.Get() : JPH::ShapeRefC();
        }

        JPH::ShapeRefC MakeShape(const SolidBody& body)
        {
            struct Part
            {
                JPH::Vec3 place;
                JPH::Quat turn;
                JPH::ShapeRefC shape;
            };
            std::vector<Part> parts;
            const float density = std::max(body.density, 0x1.0p-20f);
            const auto add = [&](const Matrix* place, JPH::Vec3Arg at, JPH::ConvexShapeSettings& settings) {
                settings.SetDensity(density);
                settings.SetEmbedded();
                if (JPH::ShapeRefC shape = Made(settings))
                    parts.push_back({ at, place ? TurnOf(*place) : JPH::Quat::sIdentity(), shape });
            };
            for (const SolidShape::Ball& ball : body.shape.balls)
                if (ball.radius > 0.0f)
                {
                    JPH::SphereShapeSettings settings(ball.radius * kMetres);
                    add(nullptr, In(ball.centre), settings);
                }
            for (const SolidShape::Block& block : body.shape.blocks)
                if (const float least = std::min({ block.extent.x, block.extent.y, block.extent.z }) * kMetres; least > 0.0f)
                {
                    JPH::BoxShapeSettings settings(In(block.extent), Edges(least));
                    add(&block.place, In(OriginOf(block.place)), settings);
                }
            for (const SolidShape::Capsule& capsule : body.shape.capsules)
                if (capsule.radius > 0.0f)
                {
                    if (!(capsule.length > 0.0f))
                    {
                        JPH::SphereShapeSettings settings(capsule.radius * kMetres);
                        add(nullptr, In(OriginOf(capsule.place)), settings);
                        continue;
                    }
                    JPH::CapsuleShapeSettings settings(capsule.length * kMetres * 0.5f, capsule.radius * kMetres);
                    add(&capsule.place, In(OriginOf(capsule.place)), settings);
                    if (!parts.empty()) // Jolt's go along Y
                        parts.back().turn = parts.back().turn * JPH::Quat::sRotation(JPH::Vec3::sAxisX(), 0.5f * JPH::JPH_PI);
                }
            for (const SolidShape::Hull& hull : body.shape.hulls)
            {
                JPH::Array<JPH::Vec3> points;
                points.reserve(hull.size());
                for (const Vector& p : hull)
                    points.push_back(In(p));
                JPH::ConvexHullShapeSettings settings(points, JPH::cDefaultConvexRadius);
                add(nullptr, JPH::Vec3::sZero(), settings);
            }
            if (!body.shape.triangles.corners.empty())
            {
                JPH::VertexList points;
                points.reserve(body.shape.triangles.points.size());
                for (const Vector& p : body.shape.triangles.points)
                {
                    const JPH::Vec3 at = In(p);
                    points.push_back({ at.GetX(), at.GetY(), at.GetZ() });
                }
                JPH::IndexedTriangleList triangles;
                const std::vector<uint32_t>& corners = body.shape.triangles.corners;
                for (size_t i = 0; i + 2 < corners.size(); i += 3)
                {
                    if (corners[i] >= points.size() || corners[i + 1] >= points.size() || corners[i + 2] >= points.size())
                        throw std::runtime_error("a solid body with a triangle whose corners it does not have");
                    triangles.push_back({ corners[i], corners[i + 1], corners[i + 2], 0 });
                }
                JPH::MeshShapeSettings settings(std::move(points), std::move(triangles));
                settings.SetEmbedded();
                if (JPH::ShapeRefC shape = Made(settings))
                    parts.push_back({ JPH::Vec3::sZero(), JPH::Quat::sIdentity(), shape });
            }

            JPH::ShapeRefC shape;
            if (parts.empty())
                return shape;
            if (parts.size() == 1)
            {
                shape = parts[0].shape;
                if (parts[0].place != JPH::Vec3::sZero() || parts[0].turn != JPH::Quat::sIdentity())
                    shape = new JPH::RotatedTranslatedShape(parts[0].place, parts[0].turn, shape);
            }
            else
            {
                JPH::StaticCompoundShapeSettings settings;
                settings.SetEmbedded();
                for (const Part& part : parts)
                    settings.AddShape(part.place, part.turn, part.shape);
                shape = Made(settings);
            }
            if (shape && body.kind != SolidBody::Kind::Still && body.mass_centre != Vector{})
                shape = new JPH::OffsetCenterOfMassShape(shape, In(body.mass_centre));
            return shape;
        }
    }

    struct SolidWorld::Inside
    {
        // Notes who touches whom. Everything runs in one thread (JobSystemSingleThreaded).
        struct Listener final : JPH::ContactListener
        {
            std::vector<SolidContact> found;
            std::set<std::pair<uint32_t, uint32_t>> ignoring; // the smaller first
            float step = 0.0f; // seconds

            JPH::ValidateResult OnContactValidate(const JPH::Body& a, const JPH::Body& b, JPH::RVec3Arg, const JPH::CollideShapeResult&) override
            {
                const bool meet = ignoring.empty() || !ignoring.contains(std::minmax(uint32_t(a.GetUserData()), uint32_t(b.GetUserData())));
                return meet ? JPH::ValidateResult::AcceptAllContactsForThisBodyPair : JPH::ValidateResult::RejectAllContactsForThisBodyPair;
            }

            void OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& where, JPH::ContactSettings&) override { Note(a, b, where); }
            void OnContactPersisted(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& where, JPH::ContactSettings&) override { Note(a, b, where); }
            void Note(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& where)
            {
                SolidContact one{ uint32_t(a.GetUserData()), uint32_t(b.GetUserData()), {}, Out(where.mWorldSpaceNormal * -kMetres), where.mPenetrationDepth * kUnits };
                bool meets = false;
                for (JPH::uint i = 0; i < where.mRelativeContactPointsOn1.size(); i++)
                {
                    const JPH::RVec3 place = 0.5f * (where.GetWorldSpaceContactPointOn1(i) + where.GetWorldSpaceContactPointOn2(i));
                    // Jolt also tells of those that are only near each other: they count if they meet before the step is over
                    meets = meets || where.mPenetrationDepth + (a.GetPointVelocity(place) - b.GetPointVelocity(place)).Dot(where.mWorldSpaceNormal) * step > 0.0f;
                    one.places.push_back(Out(place));
                }
                if (!meets)
                    return;
                if (one.first > one.second)
                    std::swap(one.first, one.second), one.normal = { -one.normal.x, -one.normal.y, -one.normal.z };
                found.push_back(std::move(one));
            }
        };

        struct Body
        {
            JPH::BodyID id;
            uint32_t is = 0, meets = 0;
            bool still = false, solid = true;
            std::optional<Matrix> goal{};
            JPH::Vec3 led = JPH::Vec3::sZero(), turned = JPH::Vec3::sZero(); // how fast it was led in the last step, which it keeps once it is free
            JPH::ShapeRefC plain{}; // its shape without the block that was added
        };

        struct Cloth
        {
            SolidCloth made;
            JPH::BodyID id;
            std::map<size_t, Vector> held{};
            Vector acceleration{};
            bool stopped = false;
        };
        // A cloth pushes nothing
        struct ClothListener final : JPH::SoftBodyContactListener
        {
            JPH::SoftBodyValidateResult OnSoftBodyContactValidate(const JPH::Body&, const JPH::Body&, JPH::SoftBodyContactSettings& settings) override
            {
                settings.mInvMassScale2 = settings.mInvInertiaScale2 = 0.0f;
                return JPH::SoftBodyValidateResult::AcceptContact;
            }
        };

        static void Prepare() { static Library library; }

        JPH::TempAllocatorImpl memory{ kWorkingMemory };
        JPH::JobSystemSingleThreaded jobs{ JPH::cMaxPhysicsJobs };
        Kinds kinds;
        JPH::Ref<Families> families = new Families;
        JPH::PhysicsSystem system;
        Listener listener;
        ClothListener cloth_listener;
        std::unordered_map<Id, Body> bodies;
        std::map<Id, Cloth> cloths; // in order
        struct Joint
        {
            JPH::Ref<JPH::SixDOFConstraint> made;
            Id first = 0, second = 0;
        };
        std::map<Id, Joint> joints; // in order, so that the same things give the same result
        Id last = 0, last_cloth = 0;
        bool settled = true; // the tree of still bodies

        JPH::ObjectLayer Layer(const Body& body) { return kinds.Find(body.solid ? body.is : 0, body.solid ? body.meets : 0, body.still); }
        JPH::BodyInterface& Bodies() { return system.GetBodyInterfaceNoLock(); }
        Body& Find(Id id)
        {
            const auto at = bodies.find(id);
            if (at == bodies.end())
                throw std::runtime_error("a solid body that is not there");
            return at->second;
        }
        Cloth& FindCloth(Id id)
        {
            const auto at = cloths.find(id);
            if (at == cloths.end())
                throw std::runtime_error("a cloth that is not there");
            return at->second;
        }
        JPH::Body& BodyOf(const Cloth& cloth) { return *system.GetBodyLockInterfaceNoLock().TryGetBody(cloth.id); }
        static JPH::SoftBodyMotionProperties& MotionOf(JPH::Body& body) { return *static_cast<JPH::SoftBodyMotionProperties*>(body.GetMotionProperties()); }

        JPH::BodyID MakeCloth(const SolidCloth& cloth)
        {
            JPH::Ref<JPH::SoftBodySharedSettings> shared = new JPH::SoftBodySharedSettings;
            std::vector<float> mass(cloth.points.size());
            std::set<std::pair<uint32_t, uint32_t>> edges;
            for (size_t i = 0; i + 2 < cloth.corners.size(); i += 3)
            {
                const uint32_t a = cloth.corners[i], b = cloth.corners[i + 1], c = cloth.corners[i + 2];
                if (std::max({ a, b, c }) >= mass.size())
                    throw std::runtime_error("a cloth with a triangle whose corners it does not have");
                if (a == b || b == c || c == a)
                    continue;
                shared->AddFace({ a, b, c });
                const float area = (In(cloth.points[b]) - In(cloth.points[a])).Cross(In(cloth.points[c]) - In(cloth.points[a])).Length() * 0.5f;
                for (const uint32_t corner : { a, b, c })
                    mass[corner] += area * cloth.density / 3.0f;
                for (const auto& [x, y] : { std::pair(a, b), std::pair(b, c), std::pair(c, a) })
                    edges.insert(std::minmax(x, y));
            }
            for (size_t i = 0; i < mass.size(); i++)
            {
                JPH::Float3 at;
                In(cloth.points[i]).StoreFloat3(&at);
                shared->mVertices.push_back(JPH::SoftBodySharedSettings::Vertex(at, { 0, 0, 0 }, 1.0f / std::max(mass[i], kLeastMass)));
            }
            // PhysX moves both ends by a share of what is wrong. Jolt gives way by the time of a turn squared, so this makes it the same share.
            const float turn = kUsualStep / float(std::max(cloth.turns, 1)), stretch = std::clamp(cloth.stretch, kLeastStretch, 1.0f);
            for (const auto& [a, b] : edges)
                shared->mEdgeConstraints.push_back({ a, b, (shared->mVertices[a].mInvMass + shared->mVertices[b].mInvMass) * turn * turn * (1.0f - stretch) / stretch });
            shared->CalculateEdgeLengths();
            shared->Optimize();
            JPH::SoftBodyCreationSettings settings(shared, JPH::RVec3::sZero(), JPH::Quat::sIdentity(), kinds.Find(cloth.is, cloth.meets, false));
            settings.mNumIterations = JPH::uint32(std::max(cloth.turns, 1));
            settings.mLinearDamping = 0.0f, settings.mFriction = cloth.friction, settings.mVertexRadius = cloth.thickness * kMetres;
            settings.mAllowSleeping = false; // the game's own are held again in every frame, which wakes them
            settings.mFacesDoubleSided = true;
            const JPH::BodyID made = Bodies().CreateAndAddSoftBody(settings, JPH::EActivation::DontActivate);
            if (made.IsInvalid())
                throw std::runtime_error("too many solid bodies");
            settled = false;
            return made;
        }
    };

    SolidWorld::SolidWorld()
    {
        Inside::Prepare();
        m_inside = std::make_unique<Inside>();
        m_inside->system.Init(kMostBodies, 0, kMostPairs, kMostContacts, m_inside->kinds, m_inside->kinds, m_inside->kinds);
        m_inside->system.SetContactListener(&m_inside->listener);
        m_inside->system.SetSoftBodyContactListener(&m_inside->cloth_listener);
    }
    SolidWorld::~SolidWorld()
    {
        for (const auto& [id, joint] : m_inside->joints)
            m_inside->system.RemoveConstraint(joint.made);
        for (const auto& [id, body] : m_inside->bodies)
        {
            m_inside->Bodies().RemoveBody(body.id);
            m_inside->Bodies().DestroyBody(body.id);
        }
        for (const auto& [id, cloth] : m_inside->cloths)
            m_inside->Bodies().RemoveBody(cloth.id), m_inside->Bodies().DestroyBody(cloth.id);
    }

    // Of a convex body whose faces all move outwards by `skin`; exact for a box.
    static float ThickVolume(const JPH::ConvexHullShape& hull, float skin)
    {
        float area = 0.0f, edges = 0.0f;
        std::map<std::pair<JPH::uint, JPH::uint>, JPH::uint> sides; // the face to the left of each edge
        for (JPH::uint face = 0; face < hull.GetNumFaces(); face++)
        {
            std::vector<JPH::uint> corners(hull.GetNumVerticesInFace(face));
            hull.GetFaceVertices(face, JPH::uint(corners.size()), corners.data());
            JPH::Vec3 twice = JPH::Vec3::sZero();
            for (size_t i = 0; i < corners.size(); i++)
            {
                const JPH::uint a = corners[i], b = corners[(i + 1) % corners.size()];
                twice += (hull.GetPoint(a) - hull.GetPoint(corners[0])).Cross(hull.GetPoint(b) - hull.GetPoint(corners[0]));
                sides[{ a, b }] = face;
            }
            area += twice.Length() * 0.5f;
        }
        for (const auto& [edge, face] : sides)
            if (const auto other = sides.find({ edge.second, edge.first }); edge.first < edge.second && other != sides.end())
            {
                const JPH::Vec3 a = hull.GetPlanes()[face].GetNormal(), b = hull.GetPlanes()[other->second].GetNormal();
                edges += (hull.GetPoint(edge.first) - hull.GetPoint(edge.second)).Length() * a.Cross(b).Length() / std::max(1.0f + a.Dot(b), 0.05f);
            }
        return hull.GetVolume() + skin * (area + skin * (edges + skin * float(hull.GetNumPoints())));
    }

    // In cubic metres. The original's shapes count with a skin of 25 mm all around, which is a lot for a finger.
    static float VolumeOf(const SolidShape& shape)
    {
        constexpr float kSkin = 0.025f, kBall = 4.0f / 3.0f * JPH::JPH_PI;
        float r = 0.0f;
        for (const SolidShape::Ball& ball : shape.balls)
            r += kBall * std::pow(ball.radius * kMetres + kSkin, 3.0f);
        for (const SolidShape::Block& block : shape.blocks)
            r += 8.0f * (block.extent.x * kMetres + kSkin) * (block.extent.y * kMetres + kSkin) * (block.extent.z * kMetres + kSkin);
        for (const SolidShape::Capsule& capsule : shape.capsules)
        {
            const float wide = capsule.radius * kMetres + kSkin;
            r += JPH::JPH_PI * wide * wide * capsule.length * kMetres + kBall * wide * wide * wide;
        }
        for (const SolidShape::Hull& hull : shape.hulls)
        {
            JPH::Array<JPH::Vec3> points;
            for (const Vector& p : hull)
                points.push_back(In(p));
            JPH::ConvexHullShapeSettings settings(points, 0.0f);
            settings.SetEmbedded();
            if (const JPH::ShapeRefC made = Made(settings))
                r += ThickVolume(static_cast<const JPH::ConvexHullShape&>(*made), kSkin);
        }
        return r;
    }

    std::optional<SolidWorld::Id> SolidWorld::Add(const SolidBody& body)
    {
        const bool still = body.kind == SolidBody::Kind::Still, free = body.kind == SolidBody::Kind::Free;
        if (free && !body.shape.triangles.corners.empty())
            throw std::runtime_error("a mesh of triangles cannot move freely");
        const JPH::ShapeRefC shape = MakeShape(body);
        if (!shape)
            return {};
        JPH::BodyCreationSettings settings(shape, In(OriginOf(body.place)), TurnOf(body.place), still ? JPH::EMotionType::Static : free ? JPH::EMotionType::Dynamic : JPH::EMotionType::Kinematic,
            m_inside->Layer({ {}, body.is, body.meets, still, body.solid }));
        settings.mFriction = body.friction, settings.mRestitution = body.bounce;
        settings.mLinearDamping = body.linear_damping, settings.mAngularDamping = body.angular_damping;
        settings.mMaxLinearVelocity = 1.0e6f; // the original has no limit; Jolt would stop at 500 m/s
        settings.mIsSensor = body.ghost;
        settings.mMotionQuality = body.fast ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
        settings.mCollisionGroup = JPH::CollisionGroup(m_inside->families, body.family, body.member);
        settings.mUserData = m_inside->last + 1;
        if (free)
            settings.mLinearVelocity = In(body.velocity), settings.mAngularVelocity = { body.spin.x, body.spin.y, body.spin.z };
        if (!still)
        {
            const float whole = body.shape.triangles.corners.empty() ? VolumeOf(body.shape) * body.density : 1.0f;
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
            if (body.shape.triangles.corners.empty())
                settings.mMassPropertiesOverride = shape->GetMassProperties();
            else // it never moves freely, so this only has to be something
                settings.mMassPropertiesOverride.SetMassAndInertiaOfSolidBox(JPH::Vec3::sReplicate(1.0f), 1.0f);
            settings.mMassPropertiesOverride.ScaleToMass(body.mass > 0.0f ? body.mass : std::pow(whole, 0.75f) * std::clamp(body.mass_scale, 0x1.47ae14p-7f, 100.0f));
        }
        const JPH::BodyID made = m_inside->Bodies().CreateAndAddBody(settings, body.kind != SolidBody::Kind::Still && body.awake ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
        if (made.IsInvalid())
            throw std::runtime_error("too many solid bodies");
        m_inside->settled = false;
        Inside::Body& known = m_inside->bodies.emplace(++m_inside->last, Inside::Body{ made, body.is, body.meets, still, body.solid }).first->second;
        if (body.kind == SolidBody::Kind::Led)
            known.led = In(body.velocity), known.turned = { body.spin.x, body.spin.y, body.spin.z };
        return m_inside->last;
    }
    void SolidWorld::Remove(Id id)
    {
        const Inside::Body body = m_inside->Find(id);
        std::erase_if(m_inside->listener.ignoring, [&](const auto& pair) { return pair.first == id || pair.second == id; });
        std::erase_if(m_inside->joints, [&](const auto& one) {
            const bool ends = one.second.first == id || one.second.second == id;
            if (ends)
                m_inside->system.RemoveConstraint(one.second.made);
            return ends;
        });
        // What rests on it has to notice
        m_inside->Bodies().ActivateBodiesInAABox(m_inside->Bodies().GetTransformedShape(body.id).GetWorldSpaceBounds(), JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter());
        m_inside->Bodies().RemoveBody(body.id);
        m_inside->Bodies().DestroyBody(body.id);
        m_inside->bodies.erase(id);
    }
    bool SolidWorld::Has(Id id) const { return m_inside->bodies.contains(id); }
    size_t SolidWorld::Count() const { return m_inside->bodies.size(); }
    void SolidWorld::Ignore(uint32_t family, uint32_t a, uint32_t b, bool ignore)
    {
        if (ignore)
            m_inside->families->ignoring.insert(Families::Pair(family, a, b));
        else
            m_inside->families->ignoring.erase(Families::Pair(family, a, b));
    }
    void SolidWorld::IgnoreBodies(Id a, Id b, bool ignore)
    {
        m_inside->Find(a), m_inside->Find(b);
        if (ignore)
            m_inside->listener.ignoring.insert(std::minmax(a, b));
        else
            m_inside->listener.ignoring.erase(std::minmax(a, b));
    }
    void SolidWorld::Forget(uint32_t family)
    {
        std::erase_if(m_inside->families->ignoring, [&](const auto& pair) { return std::get<0>(pair) == family; });
    }
    void SolidWorld::SetKind(Id id, uint32_t is, uint32_t meets)
    {
        Inside::Body& body = m_inside->Find(id);
        body.is = is, body.meets = meets;
        m_inside->Bodies().SetObjectLayer(body.id, m_inside->Layer(body));
    }
    std::pair<uint32_t, uint32_t> SolidWorld::KindOf(Id id) const
    {
        const Inside::Body& body = m_inside->Find(id);
        return { body.is, body.meets };
    }
    void SolidWorld::SetSolid(Id id, bool solid)
    {
        Inside::Body& body = m_inside->Find(id);
        body.solid = solid;
        m_inside->Bodies().SetObjectLayer(body.id, m_inside->Layer(body));
    }
    bool SolidWorld::IsSolid(Id id) const { return m_inside->Find(id).solid; }

    Matrix SolidWorld::PlaceOf(Id id) const
    {
        JPH::RVec3 place;
        JPH::Quat turn;
        m_inside->Bodies().GetPositionAndRotation(m_inside->Find(id).id, place, turn);
        return ToMatrix({ turn.GetX(), turn.GetY(), turn.GetZ(), turn.GetW() }, Out(JPH::Vec3(place)));
    }
    void SolidWorld::Put(Id id, const Matrix& place)
    {
        const Inside::Body& body = m_inside->Find(id);
        m_inside->Find(id).goal.reset();
        m_inside->Bodies().SetPositionAndRotation(body.id, In(OriginOf(place)), TurnOf(place), IsFree(id) ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
    }
    void SolidWorld::Lead(Id id, const Matrix& place)
    {
        const Inside::Body& body = m_inside->Find(id);
        if (body.still || IsFree(id))
            throw std::runtime_error("a solid body that cannot be led");
        m_inside->Find(id).goal = place;
    }
    std::optional<Matrix> SolidWorld::GoalOf(Id id) const { return m_inside->Find(id).goal; }
    void SolidWorld::SetFree(Id id, bool free)
    {
        Inside::Body& body = m_inside->Find(id);
        if (body.still)
            throw std::runtime_error("a solid body that never moves cannot be set free");
        if (IsFree(id) == free)
            return;
        body.goal.reset();
        m_inside->Bodies().SetMotionType(body.id, free ? JPH::EMotionType::Dynamic : JPH::EMotionType::Kinematic, free ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
        if (free) // PhysX lets go of it with the speed it was led with
            m_inside->Bodies().SetLinearAndAngularVelocity(body.id, body.led, body.turned);
        else
        {
            m_inside->Bodies().GetLinearAndAngularVelocity(body.id, body.led, body.turned); // which it keeps until time passes
            m_inside->Bodies().SetLinearAndAngularVelocity(body.id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
        }
    }
    bool SolidWorld::IsFree(Id id) const { return m_inside->Bodies().GetMotionType(m_inside->Find(id).id) == JPH::EMotionType::Dynamic; }
    bool SolidWorld::IsStill(Id id) const { return m_inside->Find(id).still; }
    bool SolidWorld::IsAwake(Id id) const { return m_inside->Bodies().IsActive(m_inside->Find(id).id); }
    void SolidWorld::Wake(Id id, bool awake)
    {
        if (!IsFree(id))
            return;
        if (awake)
            m_inside->Bodies().ActivateBody(m_inside->Find(id).id);
        else
            m_inside->Bodies().DeactivateBody(m_inside->Find(id).id);
    }
    void SolidWorld::SetGhost(Id id, bool ghost) { m_inside->Bodies().SetIsSensor(m_inside->Find(id).id, ghost); }
    bool SolidWorld::IsGhost(Id id) const { return m_inside->Bodies().IsSensor(m_inside->Find(id).id); }
    void SolidWorld::SetFast(Id id, bool fast)
    {
        m_inside->Bodies().SetMotionQuality(m_inside->Find(id).id, fast ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete);
    }
    void SolidWorld::SetDamping(Id id, float linear, float angular)
    {
        const JPH::BodyLockWrite lock(m_inside->system.GetBodyLockInterfaceNoLock(), m_inside->Find(id).id);
        if (JPH::MotionProperties* const motion = lock.GetBody().GetMotionPropertiesUnchecked())
            motion->SetLinearDamping(linear), motion->SetAngularDamping(angular);
    }
    bool SolidWorld::IsFast(Id id) const { return m_inside->Bodies().GetMotionQuality(m_inside->Find(id).id) == JPH::EMotionQuality::LinearCast; }
    Vector SolidWorld::CentreOf(Id id) const { return Out(m_inside->Bodies().GetCenterOfMassPosition(m_inside->Find(id).id)); }
    float SolidWorld::MassOf(Id id) const
    {
        const JPH::BodyLockRead lock(m_inside->system.GetBodyLockInterfaceNoLock(), m_inside->Find(id).id);
        const JPH::Body& body = lock.GetBody();
        return body.IsStatic() ? 0.0f : 1.0f / body.GetMotionPropertiesUnchecked()->GetInverseMassUnchecked();
    }
    Vector SolidWorld::VelocityOf(Id id) const
    {
        const Inside::Body& body = m_inside->Find(id);
        return Out(body.still || IsFree(id) ? m_inside->Bodies().GetLinearVelocity(body.id) : body.led);
    }
    Vector SolidWorld::SpinOf(Id id) const
    {
        const Inside::Body& body = m_inside->Find(id);
        const JPH::Vec3 spin = body.still || IsFree(id) ? m_inside->Bodies().GetAngularVelocity(body.id) : body.turned;
        return { spin.GetX(), spin.GetY(), spin.GetZ() };
    }
    void SolidWorld::SetVelocity(Id id, const Vector& velocity, const Vector& spin)
    {
        if (IsFree(id))
            m_inside->Bodies().SetLinearAndAngularVelocity(m_inside->Find(id).id, In(velocity), { spin.x, spin.y, spin.z });
    }
    void SolidWorld::Push(Id id, const Vector& impulse, const std::optional<Vector>& place)
    {
        if (!IsFree(id))
            return;
        const JPH::BodyID body = m_inside->Find(id).id;
        if (place)
            m_inside->Bodies().AddImpulse(body, In(impulse), In(*place));
        else
            m_inside->Bodies().AddImpulse(body, In(impulse));
    }
    void SolidWorld::PushOn(Id id, const Vector& newtons, const Vector& place)
    {
        if (IsFree(id))
            m_inside->Bodies().AddForce(m_inside->Find(id).id, JPH::Vec3(newtons.x, newtons.y, newtons.z), In(place));
    }
    void SolidWorld::TurnOn(Id id, const Vector& newton_metres)
    {
        if (IsFree(id))
            m_inside->Bodies().AddTorque(m_inside->Find(id).id, JPH::Vec3(newton_metres.x, newton_metres.y, newton_metres.z));
    }
    std::pair<Vector, Vector> SolidWorld::ForcesOn(Id id) const
    {
        const JPH::Body* const body = IsFree(id) ? m_inside->system.GetBodyLockInterfaceNoLock().TryGetBody(m_inside->Find(id).id) : nullptr;
        if (!body)
            return {};
        const JPH::Vec3 force = body->GetAccumulatedForce(), turn = body->GetAccumulatedTorque();
        return { { force.GetX(), force.GetY(), force.GetZ() }, { turn.GetX(), turn.GetY(), turn.GetZ() } };
    }
    Vector SolidWorld::SpeedAt(Id id, const Vector& place) const
    {
        const Vector v = VelocityOf(id), spin = SpinOf(id), centre = CentreOf(id), to{ place.x - centre.x, place.y - centre.y, place.z - centre.z };
        return { v.x + spin.y * to.z - spin.z * to.y, v.y + spin.z * to.x - spin.x * to.z, v.z + spin.x * to.y - spin.y * to.x };
    }
    std::vector<SolidContact> SolidWorld::TakeContacts()
    {
        std::vector<SolidContact> found = std::exchange(m_inside->listener.found, {});
        std::ranges::stable_sort(found, {}, [](const SolidContact& one) { return std::pair(one.first, one.second); });
        return found;
    }

    SolidWorld::Id SolidWorld::Join(Id first, Id second, const SolidJoint& joint)
    {
        using Settings = JPH::SixDOFConstraintSettings;
        if (first == second)
            throw std::runtime_error("a solid body that is held by itself");
        Settings settings;
        settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
        settings.mSwingType = JPH::ESwingType::Cone;
        const JPH::BodyLockInterface& locks = m_inside->system.GetBodyLockInterfaceNoLock();
        const auto body_of = [&](Id id) -> JPH::Body& { return id ? *locks.TryGetBody(m_inside->Find(id).id) : JPH::Body::sFixedToWorld; };
        JPH::Body &holder = body_of(second), &held = body_of(first);
        const auto end = [](const JPH::Body& body, const SolidJoint::End& from, JPH::RVec3& place, JPH::Vec3& x, JPH::Vec3& y) {
            place = In(from.place) - body.GetShape()->GetCenterOfMass();
            x = JPH::Vec3(from.along.x, from.along.y, from.along.z).NormalizedOr(JPH::Vec3::sAxisX());
            const JPH::Vec3 side(from.side.x, from.side.y, from.side.z);
            y = (side - x * side.Dot(x)).NormalizedOr(x.GetNormalizedPerpendicular());
        };
        end(holder, joint.second, settings.mPosition1, settings.mAxisX1, settings.mAxisY1);
        end(held, joint.first, settings.mPosition2, settings.mAxisX2, settings.mAxisY2);
        const auto limit = [&](Settings::EAxis axis, const std::optional<float>& most, float in_all) {
            if (!most || *most >= in_all)
                settings.MakeFreeAxis(axis);
            else if (!(*most > 0.0f))
                settings.MakeFixedAxis(axis);
            else
                settings.SetLimitedAxis(axis, -*most, *most);
        };
        const auto metres = [](const std::optional<float>& units) { return units ? std::optional(*units * kMetres) : std::nullopt; };
        limit(Settings::EAxis::TranslationX, metres(joint.way_along), 1.0e6f);
        limit(Settings::EAxis::TranslationY, metres(joint.way_side), 1.0e6f);
        limit(Settings::EAxis::TranslationZ, metres(joint.way_other), 1.0e6f);
        limit(Settings::EAxis::RotationX, joint.twist, JPH::JPH_PI);
        limit(Settings::EAxis::RotationY, joint.swing_side, JPH::JPH_PI);
        limit(Settings::EAxis::RotationZ, joint.swing_other, JPH::JPH_PI);

        Inside::Joint made{ static_cast<JPH::SixDOFConstraint*>(settings.Create(holder, held)), first, second };
        m_inside->system.AddConstraint(made.made);
        m_inside->joints.emplace(++m_inside->last, std::move(made));
        return m_inside->last;
    }
    static auto& JointIn(auto& joints, SolidWorld::Id id)
    {
        const auto at = joints.find(id);
        if (at == joints.end())
            throw std::runtime_error("a joint that is not there");
        return at->second;
    }
    void SolidWorld::Part(Id joint)
    {
        m_inside->system.RemoveConstraint(JointIn(m_inside->joints, joint).made);
        m_inside->joints.erase(joint);
    }
    bool SolidWorld::AreJoined(Id joint) const { return m_inside->joints.contains(joint); }
    size_t SolidWorld::Joints() const { return m_inside->joints.size(); }
    void SolidWorld::SetDrive(Id joint, const SolidDrive& drive)
    {
        using Axis = JPH::SixDOFConstraint::EAxis;
        JPH::SixDOFConstraint& made = *JointIn(m_inside->joints, joint).made;
        for (const Axis axis : { Axis::RotationX, Axis::RotationY, Axis::RotationZ })
        {
            const bool on = axis == Axis::RotationX ? drive.twist : drive.swing;
            JPH::MotorSettings& motor = made.GetMotorSettings(axis);
            motor.mSpringSettings = JPH::SpringSettings(JPH::ESpringMode::StiffnessAndDamping, drive.spring, drive.damping);
            motor.SetTorqueLimit(drive.most > 0.0f ? drive.most : std::numeric_limits<float>::max());
            made.SetMotorState(axis, on && (drive.spring > 0.0f || drive.damping > 0.0f) ? JPH::EMotorState::Position : JPH::EMotorState::Off);
        }
        for (const Axis axis : { Axis::TranslationX, Axis::TranslationY, Axis::TranslationZ })
        {
            JPH::MotorSettings& motor = made.GetMotorSettings(axis);
            motor.mSpringSettings = JPH::SpringSettings(JPH::ESpringMode::StiffnessAndDamping, drive.way_spring, drive.way_damping);
            motor.SetForceLimit(std::numeric_limits<float>::max());
            made.SetMotorState(axis, drive.way && (drive.way_spring > 0.0f || drive.way_damping > 0.0f) ? JPH::EMotorState::Position : JPH::EMotorState::Off);
        }
    }
    void SolidWorld::SetGoal(Id joint, const Quaternion& turn, const Vector& way)
    {
        const JPH::Quat goal(turn.x, turn.y, turn.z, turn.w);
        const Inside::Joint& one = JointIn(m_inside->joints, joint);
        const JPH::Quat to = goal.LengthSq() > 0.0f ? goal.Normalized() : JPH::Quat::sIdentity();
        const JPH::Vec3 there = In(way);
        if (one.made->GetTargetPositionCS() == there && one.made->GetTargetOrientationCS() == to)
            return;
        one.made->SetTargetOrientationCS(to), one.made->SetTargetPositionCS(there);
        for (const Id id : { one.first, one.second }) // they have to notice
            if (id)
                Wake(id);
    }
    Quaternion SolidWorld::BendOf(Id joint) const
    {
        const JPH::Quat turn = JointIn(m_inside->joints, joint).made->GetRotationInConstraintSpace();
        return { turn.GetX(), turn.GetY(), turn.GetZ(), turn.GetW() };
    }
    void SolidWorld::SetPace(Id joint, const SolidPace& pace)
    {
        using Axis = JPH::SixDOFConstraint::EAxis;
        const Inside::Joint& one = JointIn(m_inside->joints, joint);
        JPH::SixDOFConstraint& made = *one.made;
        const auto drive = [&](Axis axis, const std::optional<float>& speed) {
            JPH::MotorSettings& motor = made.GetMotorSettings(axis);
            motor.SetForceLimit(pace.most), motor.SetTorqueLimit(pace.most);
            made.SetMotorState(axis, speed ? JPH::EMotorState::Velocity : JPH::EMotorState::Off);
        };
        drive(Axis::TranslationX, pace.along), drive(Axis::TranslationY, pace.side), drive(Axis::RotationZ, pace.turn);
        for (const Axis axis : { Axis::TranslationZ, Axis::RotationX, Axis::RotationY })
            drive(axis, {});
        made.SetTargetVelocityCS(In({ pace.along.value_or(0.0f), pace.side.value_or(0.0f), 0.0f }));
        made.SetTargetAngularVelocityCS({ 0.0f, 0.0f, pace.turn.value_or(0.0f) });
        // Something may be in the way far from the joint (of the block of who pushes, for one), which takes the solver longer to find a balance for.
        made.SetNumVelocityStepsOverride(kPaceSteps);
        for (const Id id : { one.first, one.second })
            if (id)
                Wake(id);
    }
    void SolidWorld::AddBlock(Id id, const SolidShape::Block& block)
    {
        Inside::Body& body = m_inside->Find(id);
        const float least = std::min({ block.extent.x, block.extent.y, block.extent.z }) * kMetres;
        if (body.plain)
            throw std::runtime_error("a solid body with one block too many");
        if (!(least > 0.0f))
            return;
        const JPH::ShapeRefC plain = m_inside->Bodies().GetShape(body.id);
        JPH::BoxShapeSettings box(In(block.extent), Edges(least));
        box.SetEmbedded();
        JPH::StaticCompoundShapeSettings both;
        both.SetEmbedded();
        both.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), plain);
        both.AddShape(In(OriginOf(block.place)), TurnOf(block.place), &box);
        JPH::ShapeRefC made = Made(both);
        if (!made)
            throw std::runtime_error("a block that cannot be added to a solid body");
        made = new JPH::OffsetCenterOfMassShape(made, plain->GetCenterOfMass() - made->GetCenterOfMass()); // it stays where it was
        m_inside->Bodies().SetShape(body.id, made, false, JPH::EActivation::DontActivate);
        body.plain = plain;
    }
    void SolidWorld::TakeBlock(Id id)
    {
        Inside::Body& body = m_inside->Find(id);
        if (body.plain)
            m_inside->Bodies().SetShape(body.id, body.plain, false, JPH::EActivation::DontActivate);
        body.plain = nullptr;
    }
    bool SolidWorld::HasBlock(Id id) const { return m_inside->Find(id).plain != nullptr; }
    std::optional<SolidWorld::Id> SolidWorld::AddCloth(const SolidCloth& cloth)
    {
        if (cloth.points.empty() || cloth.corners.size() < 3)
            return {};
        const JPH::BodyID made = m_inside->MakeCloth(cloth);
        m_inside->cloths.emplace(++m_inside->last_cloth, Inside::Cloth{ cloth, made });
        return m_inside->last_cloth;
    }
    void SolidWorld::RemoveCloth(Id id)
    {
        const JPH::BodyID body = m_inside->FindCloth(id).id;
        m_inside->Bodies().RemoveBody(body), m_inside->Bodies().DestroyBody(body);
        m_inside->cloths.erase(id);
    }
    size_t SolidWorld::Cloths() const { return m_inside->cloths.size(); }
    void SolidWorld::HoldCorner(Id id, size_t corner, const Vector& place)
    {
        Inside::Cloth& cloth = m_inside->FindCloth(id);
        if (corner >= cloth.made.points.size())
            throw std::runtime_error("a cloth is held by a corner that it does not have");
        cloth.held[corner] = place;
        Inside::MotionOf(m_inside->BodyOf(cloth)).GetVertex(JPH::uint(corner)).mInvMass = 0.0f;
        if (!cloth.stopped)
            m_inside->Bodies().ActivateBody(cloth.id);
    }
    void SolidWorld::PutCloth(Id id, const std::vector<Vector>& points)
    {
        Inside::Cloth& cloth = m_inside->FindCloth(id);
        if (points.size() != cloth.made.points.size())
            throw std::runtime_error("another number of corners than a cloth has");
        JPH::Body& body = m_inside->BodyOf(cloth);
        JPH::SoftBodyMotionProperties& motion = Inside::MotionOf(body);
        const JPH::RVec3 centre = body.GetCenterOfMassPosition();
        for (size_t i = 0; i < points.size(); i++)
        {
            JPH::SoftBodyVertex& v = motion.GetVertex(JPH::uint(i));
            v.mPosition = v.mPreviousPosition = JPH::Vec3(In(points[i]) - centre), v.mVelocity = JPH::Vec3::sZero();
        }
        if (!cloth.stopped) // Jolt measures a cloth anew only in a step
            m_inside->Bodies().ActivateBody(cloth.id);
    }
    void SolidWorld::StopCloth(Id id, bool stop)
    {
        Inside::Cloth& cloth = m_inside->FindCloth(id);
        cloth.stopped = stop;
        if (stop)
            m_inside->Bodies().DeactivateBody(cloth.id);
    }
    bool SolidWorld::ClothSleeps(Id id) const { return !m_inside->Bodies().IsActive(m_inside->FindCloth(id).id); }
    void SolidWorld::SleepCloth(Id id)
    {
        Inside::Cloth& cloth = m_inside->FindCloth(id);
        for (JPH::SoftBodyVertex& v : Inside::MotionOf(m_inside->BodyOf(cloth)).GetVertices())
            v.mVelocity = JPH::Vec3::sZero();
        m_inside->Bodies().DeactivateBody(cloth.id);
    }
    void SolidWorld::WakeCloth(Id id)
    {
        if (const Inside::Cloth& cloth = m_inside->FindCloth(id); !cloth.stopped)
            m_inside->Bodies().ActivateBody(cloth.id);
    }
    std::vector<Vector> SolidWorld::PointsOf(Id id) const
    {
        JPH::Body& body = m_inside->BodyOf(m_inside->FindCloth(id));
        std::vector<Vector> r;
        for (const JPH::SoftBodyVertex& v : Inside::MotionOf(body).GetVertices())
            r.push_back(Out(JPH::Vec3(body.GetCenterOfMassPosition() + v.mPosition)));
        return r;
    }
    std::vector<Vector> SolidWorld::SpeedsOf(Id id) const
    {
        std::vector<Vector> r;
        for (const JPH::SoftBodyVertex& v : Inside::MotionOf(m_inside->BodyOf(m_inside->FindCloth(id))).GetVertices())
            r.push_back(Out(v.mVelocity));
        return r;
    }
    void SolidWorld::SetSpeeds(Id id, const std::vector<Vector>& speeds)
    {
        auto& all = Inside::MotionOf(m_inside->BodyOf(m_inside->FindCloth(id))).GetVertices();
        if (speeds.size() != all.size())
            throw std::runtime_error("another number of corners than a cloth has");
        for (size_t i = 0; i < speeds.size(); i++)
            if (all[i].mInvMass > 0.0f)
                all[i].mVelocity = In(speeds[i]);
    }
    void SolidWorld::SpeedUp(Id id, const Vector& acceleration) { m_inside->FindCloth(id).acceleration = acceleration; }
    void SolidWorld::PushCorner(Id id, size_t corner, const Vector& impulse, bool speed)
    {
        Inside::Cloth& cloth = m_inside->FindCloth(id);
        auto& all = Inside::MotionOf(m_inside->BodyOf(cloth)).GetVertices();
        if (corner >= all.size())
            throw std::runtime_error("a push on a corner that a cloth does not have");
        all[corner].mVelocity += In(impulse) * (speed ? 1.0f : kUnits * all[corner].mInvMass);
        if (!cloth.stopped)
            m_inside->Bodies().ActivateBody(cloth.id);
    }

    void SolidWorld::SetGravity(const Vector& gravity) { m_inside->system.SetGravity(In(gravity)); }
    void SolidWorld::Step(float seconds, float longest, int32_t most)
    {
        if (!(seconds > 0.0f))
            return;
        if (!m_inside->settled)
        {
            m_inside->system.OptimizeBroadPhase();
            m_inside->settled = true;
        }
        const SolidSteps steps = StepsFor(seconds, longest, most);
        const float whole = steps.seconds * float(steps.count);
        for (auto& [id, body] : m_inside->bodies)
        {
            body.led = body.turned = JPH::Vec3::sZero();
            if (body.goal)
            {
                m_inside->Bodies().MoveKinematic(body.id, In(OriginOf(*body.goal)), TurnOf(*body.goal), whole);
                m_inside->Bodies().GetLinearAndAngularVelocity(body.id, body.led, body.turned);
            }
        }
        for (auto& [id, cloth] : m_inside->cloths)
        {
            if (cloth.stopped)
                continue;
            JPH::Body& sheet = m_inside->BodyOf(cloth);
            if (!sheet.IsActive()) // Jolt's own sleep until somebody wakes them
                for (const auto& [other, body] : m_inside->bodies)
                    if (!body.still && m_inside->Bodies().IsActive(body.id) && sheet.GetWorldSpaceBounds().Overlaps(m_inside->system.GetBodyLockInterfaceNoLock().TryGetBody(body.id)->GetWorldSpaceBounds()) &&
                        m_inside->kinds.ShouldCollide(sheet.GetObjectLayer(), m_inside->Layer(body)))
                    {
                        m_inside->Bodies().ActivateBody(cloth.id);
                        break;
                    }
            if (!sheet.IsActive())
                continue;
            auto& all = Inside::MotionOf(sheet).GetVertices();
            for (JPH::SoftBodyVertex& v : all)
                if (v.mInvMass > 0.0f)
                    v.mVelocity += In(cloth.acceleration) * whole;
            for (const auto& [corner, place] : cloth.held)
                all[corner].mVelocity = JPH::Vec3(In(place) - (sheet.GetCenterOfMassPosition() + all[corner].mPosition)) / whole;
        }
        m_inside->listener.found.clear(), m_inside->listener.step = steps.seconds;
        m_inside->system.Update(whole, steps.count, &m_inside->memory, &m_inside->jobs);
        for (auto& [id, body] : m_inside->bodies)
            if (body.goal) // it is there, and stops
            {
                m_inside->Bodies().SetPositionAndRotation(body.id, In(OriginOf(*body.goal)), TurnOf(*body.goal), JPH::EActivation::DontActivate);
                m_inside->Bodies().SetLinearAndAngularVelocity(body.id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
                body.goal.reset();
            }
        for (auto& [id, cloth] : m_inside->cloths)
            if (JPH::Body& sheet = m_inside->BodyOf(cloth); !cloth.stopped && sheet.IsActive())
                for (const auto& [corner, place] : cloth.held)
                {
                    JPH::SoftBodyVertex& v = Inside::MotionOf(sheet).GetVertex(JPH::uint(corner));
                    v.mPosition = JPH::Vec3(In(place) - sheet.GetCenterOfMassPosition()), v.mVelocity = JPH::Vec3::sZero();
                }
    }
}
