#include "cloths.h"

#include "light_environments.h"
#include "poses.h"
#include "solid_bodies.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Native
{
    namespace
    {
        constexpr float kMetres = 0x1.47ae14p-6f, kUnits = 50.0f; // 0.02
        constexpr float kSameScale = 0x1.a36e2ep-14f;             // 0.0001

        int32_t& Handle(ScriptMachine& m, ScriptObject& c) { return Inside(m, c, u"ClothSim").Get<int32_t>(u"Dummy"); }
        ScriptObject* MeshOf(ScriptMachine& m, ScriptObject& c) { return m.Use(Field<ScriptObject*>(m, c, u"SkeletalMesh")); }
        SolidWorld& WorldOf(const EngineState& state)
        {
            if (!state.solid)
                throw ScriptError("cloth without a world for it");
            return state.solid->world;
        }

        Vector Through(const Matrix& a, const Vector& v)
        {
            const auto part = [&](size_t i) { return MulAdd(v.x, a.m[0][i], MulAdd(v.z, a.m[2][i], v.y * a.m[1][i])) + a.m[3][i]; };
            return { part(0), part(1), part(2) };
        }
        Vector Times(const Vector& v, float by) { return { v.x * by, v.y * by, v.z * by }; }
        Vector Plus(const Vector& a, const Vector& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
        Vector Less(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        float Dot(const Vector& a, const Vector& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
        Vector Cross(const Vector& a, const Vector& b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }

        // The corner of the mesh that each of the cloth's is
        std::span<const int32_t> CornersOf(ScriptMachine& m, ScriptObject& mesh)
        {
            const ScriptArray& list = Field<ScriptArray>(m, mesh, u"ClothToGraphicsVertMap");
            return { reinterpret_cast<const int32_t*>(list.data), size_t(list.count) };
        }
        // Where edges are sewn together several of these are one corner of the cloth. Empty if there are none.
        std::span<const int32_t> SewnOf(ScriptMachine& m, ScriptObject& mesh)
        {
            const ScriptArray& list = Field<ScriptArray>(m, mesh, u"ClothWeldingMap");
            return { reinterpret_cast<const int32_t*>(list.data), size_t(list.count) };
        }
        size_t SewnAt(std::span<const int32_t> sewn, size_t corner, size_t count)
        {
            if (!sewn.empty() && corner >= sewn.size())
                throw ScriptError("a corner of a cloth that is not in it");
            const size_t at = sewn.empty() ? corner : size_t(sewn[corner]);
            return at < count ? at : throw ScriptError("a corner of a cloth that is not in it");
        }
        struct Shown // what the cloth itself has, and the mesh from it
        {
            const char16_t *places, *away, *order;
        };
        Shown NamesOf(bool sewn) { return sewn ? Shown{ u"ClothMeshWeldedPosData", u"ClothMeshWeldedNormalData", u"ClothMeshWeldedIndexData" } : Shown{ u"ClothMeshPosData", u"ClothMeshNormalData", u"ClothMeshIndexData" }; }

        const MeshCorner& CornerOf(const Skeleton& skeleton, int32_t i)
        {
            if (i < 0 || size_t(i) >= skeleton.corners.size())
                throw ScriptError("cloth with a corner that its mesh does not have");
            return skeleton.corners[size_t(i)];
        }

        std::vector<Vector> Placed(ScriptMachine& m, const EngineState& state, ScriptObject& c, ScriptObject& mesh) // in the world, as the mesh was built
        {
            const Skeleton& skeleton = SkeletonOf(state, &mesh);
            const Matrix& world = Field<Matrix>(m, c, u"LocalToWorld");
            const std::span<const int32_t> corners = CornersOf(m, mesh), sewn = SewnOf(m, mesh);
            std::vector<Vector> all(sewn.empty() ? corners.size() : size_t(std::max(Field<int32_t>(m, mesh, u"ClothWeldingDomain"), 0)));
            for (size_t i = 0; i < corners.size(); i++)
                all[SewnAt(sewn, i, all.size())] = Through(world, CornerOf(skeleton, corners[i]).place);
            return all;
        }

        // 827917E0: where the bones have a corner, in the mesh's own space
        Vector Carried(ScriptMachine& m, ScriptObject& c, const Skeleton& skeleton, const std::vector<BoneAtom>& back, int32_t number)
        {
            const MeshCorner& corner = CornerOf(skeleton, number);
            ScriptObject* const leads = Field<ScriptObject*>(m, c, u"ParentAnimComponent");
            const ScriptArray &atoms = Field<ScriptArray>(m, leads ? *leads : c, u"SpaceBases"), &map = Field<ScriptArray>(m, c, u"ParentBoneMap");
            Vector sum;
            for (size_t k = 0; k < corner.bones.size(); k++)
            {
                if (corner.weights[k] == 0)
                    continue;
                const int32_t bone = corner.bones[k];
                if (size_t(bone) >= back.size() || (leads && bone >= map.count))
                    throw ScriptError("cloth on a bone that its mesh does not have");
                const int32_t from = leads ? reinterpret_cast<const int32_t*>(map.data)[bone] & 255 : bone;
                if (from >= atoms.count)
                    throw ScriptError("cloth on a bone that is nowhere");
                const BoneAtom now = Native::Carried(reinterpret_cast<const BoneAtom*>(atoms.data)[from], back[size_t(bone)]);
                sum = Plus(sum, Times(Plus(Turned(now.turn, Times(corner.place, now.scale)), now.place), float(corner.weights[k]) * (1.0f / 255.0f)));
            }
            return sum;
        }
        std::vector<BoneAtom> BackFrom(const Skeleton& skeleton) // for each bone, from the mesh as it was built to what the bone sees
        {
            std::vector<BoneAtom> at, back;
            for (size_t i = 0; i < skeleton.rest.size(); i++)
            {
                const int32_t carrier = skeleton.parents[i];
                if (i > 0 && (carrier < 0 || size_t(carrier) >= i))
                    throw ScriptError("a bone before the one that carries it");
                at.push_back(i == 0 ? skeleton.rest[i] : Native::Carried(at[size_t(carrier)], skeleton.rest[i]));
                const Quaternion& q = at.back().turn;
                const Quaternion other{ -q.x, -q.y, -q.z, q.w };
                back.push_back({ other, Turned(other, Times(at.back().place, -1.0f)), 1.0f });
            }
            return back;
        }

        void Show(ScriptMachine& m, ScriptObject& c, const std::vector<Vector>& points)
        {
            const auto sized = [&](const char16_t* name) -> Vector* {
                ScriptArray& list = Field<ScriptArray>(m, c, name);
                if (size_t(list.count) != points.size())
                    throw ScriptError("another number of corners than a cloth has");
                return reinterpret_cast<Vector*>(list.data);
            };
            ScriptObject* const mesh = MeshOf(m, c);
            const Shown names = NamesOf(mesh && !SewnOf(m, *mesh).empty());
            Vector *const places = sized(names.places), *const away = sized(names.away);
            for (size_t i = 0; i < points.size(); i++)
                places[i] = Times(points[i], kMetres), away[i] = {};
            const ScriptArray& order = Field<ScriptArray>(m, c, names.order);
            const int32_t* const corners = reinterpret_cast<const int32_t*>(order.data);
            for (int32_t i = 0; i + 2 < order.count; i += 3)
            {
                const auto at = [&](int32_t k) { return size_t(corners[i + k]); };
                const Vector out = Cross(Less(places[at(1)], places[at(0)]), Less(places[at(2)], places[at(0)]));
                for (int32_t k = 0; k < 3; k++)
                    away[at(k)] = Plus(away[at(k)], out);
            }
            for (size_t i = 0; i < points.size(); i++)
                away[i].Normalize(1.0e-20f);
        }

        // 82793720: as the mesh was built, and at rest
        void Reset(ScriptMachine& m, EngineState& state, ScriptObject& c)
        {
            ScriptObject* const mesh = MeshOf(m, c);
            if (!mesh || !HasCloth(m, c) || Field<bool>(m, *mesh, u"bEnableClothTearing"))
                return;
            if (const std::vector<Vector> places = Placed(m, state, c, *mesh); size_t(Field<int32_t>(m, c, u"NumClothMeshVerts")) == places.size())
                WorldOf(state).PutCloth(SolidWorld::Id(Handle(m, c)), places);
        }

        Vector WithinPace(const Vector& v, const Vector& base, const Vector& range)
        {
            const auto one = [](float x, float least, float most) { return x < least ? least : x < most ? x : most; };
            return { one(v.x, base.x - range.x, base.x + range.x), one(v.y, base.y - range.y, base.y + range.y), one(v.z, base.z - range.z, base.z + range.z) };
        }

        void Blow(ScriptMachine& m, EngineState& state, ScriptObject& c, float seconds) // 82792E90
        {
            SolidWorld& world = WorldOf(state);
            const SolidWorld::Id id = SolidWorld::Id(Handle(m, c));
            if (Field<bool>(m, c, u"bClothFrozen") || world.ClothSleeps(id))
                return;
            ScriptObject* const owner = Field<ScriptObject*>(m, c, u"Owner");
            const Vector here = owner ? Field<Vector>(m, *owner, u"Location") : Vector{};
            Vector& last = Field<Vector>(m, c, u"LastClothLocation");
            if (last.x != 0.0f || last.y != 0.0f || last.z != 0.0f)
            {
                const float far = Field<float>(m, c, u"MinDistanceForClothReset");
                if (const Vector way = Less(last, here); MulAdd(way.y, way.y, MulAdd(way.x, way.x, way.z * way.z)) > far * far)
                    Reset(m, state, c);
            }
            last = here;
            Vector wind = Field<Vector>(m, c, u"ClothWind");
            const bool clamps = Field<bool>(m, c, u"bClothBaseVelClamp"), dampens = Field<bool>(m, c, u"bClothPositionalDampening"), follows = Field<bool>(m, c, u"bClothBaseVelInterp");
            if (wind.x == 0.0f && wind.y == 0.0f && wind.z == 0.0f && !clamps && !dampens)
                return;
            Vector base;
            for (ScriptObject* on = owner; on && !Field<bool>(m, *on, u"bStatic"); on = Field<ScriptObject*>(m, *on, u"Base"))
                base = Field<Vector>(m, *on, u"Velocity"); // the last one's that can move
            const Vector& range = Field<Vector>(m, c, u"ClothBaseVelClampRange");
            const Matrix turned = Matrix::FromRotationAndOrigin(owner ? Field<Rotator>(m, *owner, u"Rotation") : Rotator{}, {});
            // The place of what is damped is turned with the owner. Its middle is half of what the two differ by, and it reaches half of their sum from there.
            const Vector from = Through(turned, Field<Vector>(m, c, u"MinPosDampRange")), to = Through(turned, Field<Vector>(m, c, u"MaxPosDampRange"));
            const Vector middle = Plus(Times(Less(to, from), 0.5f), here), reach = Times(Plus(to, from), 0.5f);
            const Vector &least = Field<Vector>(m, c, u"MinPosDampScale"), &most = Field<Vector>(m, c, u"MaxPosDampScale");
            if (Field<bool>(m, c, u"bClothWindRelativeToOwner"))
                wind = Through(turned, wind);
            const std::vector<Vector> points = world.PointsOf(id);
            std::vector<Vector> speeds = world.SpeedsOf(id);
            const ScriptArray& normals = Field<ScriptArray>(m, c, u"ClothMeshNormalData");
            if (size_t(normals.count) < points.size()) // those of a sewn cloth are not known here, in the original neither
                throw ScriptError("another number of corners than a cloth has");
            for (size_t i = 0; i < points.size(); i++)
            {
                const Vector& away = reinterpret_cast<const Vector*>(normals.data)[i];
                Vector& v = speeds[i]; // in units; the original has metres
                v = Plus(v, Times(away, Dot(away, wind) * (0.01f * kUnits)));
                if (clamps)
                    v = WithinPace(v, base, range);
                else if (follows)
                    v = { (base.x - v.x) * (seconds * range.x) + v.x, (base.y - v.y) * (seconds * range.y) + v.y, (base.z - v.z) * (seconds * range.z) + v.z };
                if (!dampens)
                    continue;
                for (float Vector::*axis : { &Vector::x, &Vector::y, &Vector::z })
                {
                    const float off = points[i].*axis - middle.*axis;
                    if (reach.*axis == 0.0f || !((off > 0.0f && v.*axis > 0.0f) || (off < 0.0f && v.*axis < 0.0f)))
                        continue;
                    const float part = std::fabs(off) / reach.*axis;
                    v = Times(v, MulAdd(most.*axis - least.*axis, part < 0.0f ? 0.0f : part < 1.0f ? part : 1.0f, least.*axis));
                }
            }
            world.SetSpeeds(id, speeds);
        }

        // What the game's own cloths do without
        void RefuseOthers(ScriptMachine& m, ScriptObject& mesh)
        {
            for (const char16_t* const flag : { u"bEnableClothTearing", u"bClothMetal", u"bEnableClothPressure", u"bLimitClothToAnimMesh", u"bHardStretchLimit", u"bEnableClothOrthoBendConstraints", u"bEnableClothSelfCollision",
                                                u"bEnableClothTwoWayCollision", u"bEnableClothBendConstraints", u"bEnableClothDamping", u"bUseClothCOMDamping", u"bEnableValidBounds" })
                if (Field<bool>(m, mesh, flag))
                    throw NotWritten("cloth that is more than threads");
            if (Field<ScriptArray>(m, mesh, u"ClothSpecialBones").count > 0)
                throw NotWritten("cloth that carries bones");
        }
    }

    bool HasCloth(ScriptMachine& m, ScriptObject& c) { return Handle(m, c) != 0; }

    void BeginCloth(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        ScriptObject* const mesh = MeshOf(m, c);
        if (!mesh || !state.bodies || HasCloth(m, c))
            return;
        const Vector& each = Field<Vector>(m, c, u"Scale3D");
        Vector scale = Times(each, Field<float>(m, c, u"Scale"));
        if (ScriptObject* const owner = Field<ScriptObject*>(m, c, u"Owner"))
        {
            const Vector& further = Field<Vector>(m, *owner, u"DrawScale3D");
            const float by = Field<float>(m, *owner, u"DrawScale");
            scale = { further.x * by * scale.x, further.y * by * scale.y, further.z * by * scale.z };
        }
        if (!(std::fabs(scale.x - scale.y) < kSameScale) || !(std::fabs(scale.y - scale.z) < kSameScale))
            return;
        const std::span<const int32_t> corners = CornersOf(m, *mesh);
        if (corners.empty())
            return;
        RefuseOthers(m, *m.Use(mesh));
        const Skeleton& skeleton = SkeletonOf(state, mesh);

        const Matrix& world = Field<Matrix>(m, c, u"LocalToWorld");
        Field<Vector>(m, c, u"FrozenLocalToWorldPos") = { world.m[3][0], world.m[3][1], world.m[3][2] };
        Field<Rotator>(m, c, u"FrozenLocalToWorldRot") = world.ToRotator();
        Field<float>(m, c, u"ClothDynamicBlendWeight") = Field<float>(m, c, u"ClothBlendWeight");
        const std::span<const int32_t> sewn = SewnOf(m, *mesh);
        const auto sized = [&](const char16_t* name, int32_t count) -> ScriptArray& {
            ScriptArray& list = Field<ScriptArray>(m, c, name);
            ResizeArray(ElementOf(m, c, name), list, 0), ResizeArray(ElementOf(m, c, name), list, count);
            return list;
        };
        Vector* const places = reinterpret_cast<Vector*>(sized(u"ClothMeshPosData", int32_t(corners.size())).data);
        sized(u"ClothMeshNormalData", int32_t(corners.size()));
        SolidCloth cloth;
        cloth.points = Placed(m, state, c, *mesh);
        const auto copies = [&](const char16_t* name, const char16_t* from) {
            const ScriptArray& order = Field<ScriptArray>(m, *mesh, from);
            const ScriptArray& copy = sized(name, order.count);
            std::copy_n(reinterpret_cast<const int32_t*>(order.data), order.count, reinterpret_cast<int32_t*>(copy.data));
            return std::span(reinterpret_cast<const int32_t*>(copy.data), size_t(copy.count));
        };
        std::span<const int32_t> order = copies(u"ClothMeshIndexData", u"ClothIndexBuffer");
        if (!sewn.empty())
        {
            for (const char16_t* const name : { u"ClothMeshWeldedPosData", u"ClothMeshWeldedNormalData" })
                sized(name, int32_t(cloth.points.size()));
            order = copies(u"ClothMeshWeldedIndexData", u"ClothWeldedIndices");
        }
        for (const int32_t i : order)
            cloth.corners.push_back(i >= 0 && size_t(i) < cloth.points.size() ? uint32_t(i) : throw ScriptError("cloth with a triangle whose corners it does not have"));
        for (size_t i = 0; i < corners.size(); i++) // 8273A7D0
            places[i] = Times(CornerOf(skeleton, corners[i]).place, scale.x * kMetres);

        // 82797010
        const auto number = [&](const char16_t* name) { return Field<float>(m, *mesh, name); };
        cloth.density = number(u"ClothDensity"), cloth.thickness = number(u"ClothThickness"), cloth.friction = number(u"ClothFriction");
        cloth.stretch = std::min(std::max(number(u"ClothStretchStiffness"), 0.0f), 1.0f);
        cloth.turns = Field<int32_t>(m, *mesh, u"ClothIterations");
        cloth.is = KindOfChannel(Field<uint8_t>(m, c, u"ClothRBChannel"));
        cloth.meets = Field<bool>(m, c, u"bDisableClothCollision") ? 0 : KindsOfChannels(Inside(m, c, u"ClothRBCollideWithChannels"));
        if (Field<bool>(m, c, u"bDisableClothCollision"))
            cloth.is = 0;
        SolidBodies& bodies = BodiesOf(state);
        const auto id = bodies.world.AddCloth(cloth);
        if (!id)
            return;
        Handle(m, c) = int32_t(*id), bodies.cloths[*id] = &c;
        Field<int32_t>(m, c, u"NumClothMeshVerts") = int32_t(cloth.points.size()), Field<int32_t>(m, c, u"NumClothMeshIndices") = int32_t(order.size());
        Field<int32_t>(m, c, u"SceneIndex") = 1;
        bodies.world.SpeedUp(*id, Field<Vector>(m, c, u"ClothExternalForce")); // 827974E0
        if (Field<bool>(m, c, u"bClothFrozen"))
            bodies.world.StopCloth(*id, true);
        HoldCloth(m, state, c);
        if (!Field<bool>(m, c, u"bClothAwakeOnStartup"))
            bodies.world.SleepCloth(*id);
    }

    void EndCloth(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        int32_t& handle = Handle(m, c);
        if (handle == 0)
            return;
        WorldOf(state).RemoveCloth(SolidWorld::Id(handle));
        state.solid->cloths.erase(SolidWorld::Id(handle));
        handle = 0;
    }

    void HoldCloth(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        ScriptObject* const mesh = MeshOf(m, c);
        if (!HasCloth(m, c) || !mesh || Field<uint32_t>(m, c, u"MeshObject") == 0 || Field<int32_t>(m, c, u"PredictedLODLevel") > 0 || Field<bool>(m, c, u"bAttachClothVertsToBaseBody"))
            return;
        bool& held = Field<bool>(m, c, u"bUpdatedFixedClothVerts");
        if (held && Field<bool>(m, c, u"bIsClothOnStaticObject"))
            return;
        const Skeleton& skeleton = SkeletonOf(state, mesh);
        const std::vector<BoneAtom> back = BackFrom(skeleton);
        const std::span<const int32_t> corners = CornersOf(m, *mesh), sewn = SewnOf(m, *mesh);
        const Matrix& world = Field<Matrix>(m, c, u"LocalToWorld");
        for (size_t k = size_t(std::max(Field<int32_t>(m, *mesh, u"NumFreeClothVerts"), 0)); k < corners.size(); k++)
            WorldOf(state).HoldCorner(SolidWorld::Id(Handle(m, c)), SewnAt(sewn, k, size_t(Field<int32_t>(m, c, u"NumClothMeshVerts"))), Through(world, Carried(m, c, skeleton, back, corners[k])));
        held = true;
    }

    void FreezeCloth(ScriptMachine& m, EngineState& state, ScriptObject& c, bool freeze)
    {
        bool& frozen = Field<bool>(m, c, u"bClothFrozen");
        const Matrix& world = Field<Matrix>(m, c, u"LocalToWorld");
        const Vector here{ world.m[3][0], world.m[3][1], world.m[3][2] };
        Vector& place = Field<Vector>(m, c, u"FrozenLocalToWorldPos");
        Rotator& turn = Field<Rotator>(m, c, u"FrozenLocalToWorldRot");
        if (freeze && !frozen)
            place = here, turn = world.ToRotator();
        else if (!freeze && frozen && HasCloth(m, c))
            if (here.x != place.x || here.y != place.y || here.z != place.z || !(world.ToRotator() == turn))
                Reset(m, state, c);
        frozen = freeze;
        if (HasCloth(m, c))
            WorldOf(state).StopCloth(SolidWorld::Id(Handle(m, c)), freeze);
    }

    void TickCloth(ScriptMachine& m, EngineState& state, ScriptObject& c, float seconds)
    {
        if (!HasCloth(m, c))
            return;
        if (Field<bool>(m, c, u"bAutoFreezeClothWhenNotRendered"))
        {
            const bool seen = Field<bool>(m, c, u"bRecentlyRendered") && Field<float>(m, c, u"ClothDynamicBlendWeight") > 0.0f;
            if (Field<bool>(m, c, u"bClothFrozen") == seen)
                FreezeCloth(m, state, c, !seen);
        }
        if (!Field<bool>(m, c, u"bClothFrozen"))
            Blow(m, state, c, seconds);
    }

    void BlendCloth(ScriptMachine& m, ScriptObject& c)
    {
        if (!HasCloth(m, c))
            return;
        float& now = Field<float>(m, c, u"ClothDynamicBlendWeight");
        now = Field<float>(m, c, u"ClothBlendWeight");
        const float least = Field<float>(m, c, u"ClothBlendMinDistanceFactor"), most = Field<float>(m, c, u"ClothBlendMaxDistanceFactor"), size = Field<float>(m, c, u"MaxDistanceFactor");
        if (!(least >= 0.0f))
            return;
        if (size < least)
            now = 0.0f;
        else if (size < most)
            now *= (size - least) / (most - least);
    }

    void PushCloth(ScriptMachine& m, EngineState& state, ScriptObject& c, const Vector& push, const Vector& place, bool speed)
    {
        if (!HasCloth(m, c) || !Field<bool>(m, c, u"bEnableClothSimulation"))
            return;
        SolidWorld& world = WorldOf(state);
        const SolidWorld::Id id = SolidWorld::Id(Handle(m, c));
        Vector way = push;
        if (!way.Normalize())
            return;
        const Vector from = Less(place, Times(way, 10.0f));
        const std::vector<Vector> points = world.PointsOf(id);
        ScriptObject* const mesh = MeshOf(m, c);
        const ScriptArray& order = Field<ScriptArray>(m, c, NamesOf(mesh && !SewnOf(m, *mesh).empty()).order);
        float nearest = std::numeric_limits<float>::max();
        size_t met = points.size();
        for (int32_t i = 0; i + 2 < order.count; i += 3)
        {
            const int32_t* const corners = reinterpret_cast<const int32_t*>(order.data) + i;
            const auto at = [&](int k) -> const Vector& { return points.at(size_t(corners[k])); };
            const Vector one = Less(at(1), at(0)), two = Less(at(2), at(0)), side = Cross(way, two);
            const float whole = Dot(one, side);
            if (whole == 0.0f)
                continue;
            const Vector off = Less(from, at(0)), other = Cross(off, one);
            const float u = Dot(off, side) / whole, v = Dot(way, other) / whole, far = Dot(two, other) / whole;
            if (u < 0.0f || v < 0.0f || u + v > 1.0f || far < 0.0f || far >= nearest)
                continue;
            nearest = far;
            const float first = 1.0f - u - v;
            met = size_t(corners[first >= u && first >= v ? 0 : u >= v ? 1 : 2]);
        }
        if (met < points.size())
            world.PushCorner(id, met, Times(push, (speed ? 1.0f : kMetres) * Field<float>(m, c, u"ClothImpulseScale")), speed);
    }

    void MeasureCloth(ScriptMachine& m, const EngineState& state, ScriptObject& c, MeshBounds& bounds)
    {
        ScriptObject* const mesh = MeshOf(m, c);
        if (!HasCloth(m, c) || !mesh)
            return;
        constexpr float kFar = std::numeric_limits<float>::max();
        Vector low{ kFar, kFar, kFar }, high{ -kFar, -kFar, -kFar };
        for (const Vector& v : WorldOf(state).PointsOf(SolidWorld::Id(Handle(m, c))))
            for (float Vector::*axis : { &Vector::x, &Vector::y, &Vector::z })
                low.*axis = std::min(low.*axis, v.*axis), high.*axis = std::max(high.*axis, v.*axis);
        const float skin = Field<float>(m, *mesh, u"ClothThickness"); // 823D4B00
        MeshBounds own;
        own.box.extent = Plus(Times(Less(high, low), 0.5f), { skin, skin, skin });
        own.box.centre = Times(Plus(low, high), 0.5f);
        own.radius = std::sqrt(Dot(own.box.extent, own.box.extent));
        if (SkeletonOf(state, mesh).corners.size() == size_t(Field<int32_t>(m, *mesh, u"NumFreeClothVerts")))
            bounds = own;
        else
            Widen(bounds.box, bounds.radius, own.box, own.radius);
    }

    void ShowCloths(ScriptMachine& m, EngineState& state)
    {
        if (state.solid)
            for (const auto& [id, c] : state.solid->cloths)
                if (!Field<bool>(m, *c, u"bClothFrozen"))
                    Show(m, *c, state.solid->world.PointsOf(id));
    }

    void RegisterCloths(ScriptMachine& machine, EngineState& state)
    {
        const auto named = [](const char16_t* name) { return u"Engine.SkeletalMeshComponent." + std::u16string(name); };
        machine.Register(named(u"SetEnableClothSimulation"), [&state](NativeCall& call) { // 82711340
            ScriptMachine& m = call.machine;
            ScriptObject& c = *call.self;
            const bool on = call.Get<bool>(0);
            if (on && !HasCloth(m, c))
                BeginCloth(m, state, c);
            else if (!on)
                EndCloth(m, state, c);
            Field<bool>(m, c, u"bEnableClothSimulation") = on;
        });
        machine.Register(named(u"SetClothFrozen"), [&state](NativeCall& call) { FreezeCloth(call.machine, state, *call.self, call.Get<bool>(0)); }); // 827982F8
        machine.Register(named(u"SetClothExternalForce"), [&state](NativeCall& call) { // 82797580
            const Vector force = Field<Vector>(call.machine, *call.self, u"ClothExternalForce") = call.Get<Vector>(0);
            if (HasCloth(call.machine, *call.self))
                WorldOf(state).SpeedUp(SolidWorld::Id(Handle(call.machine, *call.self)), force);
        });
        machine.Register(named(u"ResetClothVertsToRefPose"), [&state](NativeCall& call) { Reset(call.machine, state, *call.self); }); // 82793CD8
        machine.Register(named(u"SetClothSleep"), [&state](NativeCall& call) { // 82795218
            if (!MeshOf(call.machine, *call.self) || !HasCloth(call.machine, *call.self))
                return;
            const SolidWorld::Id id = SolidWorld::Id(Handle(call.machine, *call.self));
            call.Get<bool>(0) ? WorldOf(state).SleepCloth(id) : WorldOf(state).WakeCloth(id);
        });
        machine.Register(named(u"SetClothPosition"), [&state](NativeCall& call) { // 827952F0: so far from where it is
            if (!MeshOf(call.machine, *call.self) || !HasCloth(call.machine, *call.self))
                return;
            const SolidWorld::Id id = SolidWorld::Id(Handle(call.machine, *call.self));
            SolidWorld& world = WorldOf(state);
            std::vector<Vector> points = world.PointsOf(id);
            const std::vector<Vector> speeds = world.SpeedsOf(id);
            for (Vector& v : points)
                v = Plus(v, call.Get<Vector>(0));
            world.PutCloth(id, points), world.SetSpeeds(id, speeds);
        });
        machine.Register(named(u"SetClothVelocity"), [&state](NativeCall& call) { // 82795370: so much faster
            if (!MeshOf(call.machine, *call.self) || !HasCloth(call.machine, *call.self))
                return;
            const SolidWorld::Id id = SolidWorld::Id(Handle(call.machine, *call.self));
            std::vector<Vector> speeds = WorldOf(state).SpeedsOf(id);
            for (Vector& v : speeds)
                v = Plus(v, call.Get<Vector>(0));
            WorldOf(state).SetSpeeds(id, speeds);
        });
        machine.Register(named(u"SetAttachClothVertsToBaseBody"), [](NativeCall& call) { // 827980E0, 82797938
            if (HasCloth(call.machine, *call.self))
                throw NotWritten("cloth that holds on to what its owner stands on");
            if (!call.Get<bool>(0))
                Field<bool>(call.machine, *call.self, u"bAttachClothVertsToBaseBody") = false;
        });

        // One number of a cloth. Without a cloth each says -1 and changes nothing, and no script of the game asks for them.
        const auto living = [](NativeCall& call) { return MeshOf(call.machine, *call.self) && HasCloth(call.machine, *call.self); };
        for (const char16_t* const what : { u"AttachmentResponseCoefficient", u"AttachmentTearFactor", u"BendingStiffness", u"CollisionResponseCoefficient", u"DampingCoefficient", u"Friction", u"Pressure", u"SleepLinearVelocity",
                                            u"StretchingStiffness", u"TearFactor", u"Thickness", u"SolverIterations", u"Flags" })
        {
            const bool whole = what == std::u16string_view(u"SolverIterations") || what == std::u16string_view(u"Flags");
            machine.Register(named(u"GetCloth") + what, [living, whole](NativeCall& call) {
                if (living(call))
                    throw NotWritten("what a cloth is like");
                whole ? call.Return(int32_t(-1)) : call.Return(-1.0f);
            });
            machine.Register(named(u"SetCloth") + what, [living](NativeCall& call) {
                if (living(call))
                    throw NotWritten("cloth that becomes another one");
            });
        }
        for (const char16_t* const what : { u"UpdateClothParams", u"AttachClothToCollidingShapes", u"EnableClothValidBounds", u"SetClothValidBounds" })
            machine.Register(named(what), [living](NativeCall& call) {
                if (living(call))
                    throw NotWritten("cloth that becomes another one");
            });
    }
}
