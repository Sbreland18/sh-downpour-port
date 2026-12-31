#include "marks.h"

#include "bone_meshes.h"
#include "components.h"
#include "hand_attacks.h"
#include "aims.h"
#include "character_parts.h"
#include "level_steps.h"
#include "sequences.h"

#include "scalar_math.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Native
{
    using namespace Steps;
    namespace
    {
        // EDecalTransform: from what the place of a mark is reckoned while it has not been on anything
        constexpr uint8_t kWithOwner = 0, kFromOwner = 1;
        // EFilterMode: the actors in its list are left out, or are the only ones
        constexpr uint8_t kLeavesOut = 1, kOnlyThese = 2;

        bool& Flag(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Field<bool>(m, o, name); }
        float Chance(ScriptMachine& m, float low, float high) { return MulAdd(float(m.random.Next()) * (high - low), 0x1.0002p-15f, low); } // 82463C90
        Vector Times(const Vector& v, float by) { return { v.x * by, v.y * by, v.z * by }; }
        Vector Unit(const Vector& v) { return UnitVector(v, MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y))); }

        constexpr uint8_t kDetail = 2; // how much detail the system shows

        // 823AC820: a level's file can hold the very triangles of its marks, from when it was made
        void KnowsNoSurfaces(ScriptMachine& m, ScriptObject& mark)
        {
            if (Field<ScriptArray>(m, mark, u"StaticReceivers").count > 0)
                throw NotWritten("a mark that brings its triangles");
        }

        // Whether the renderer can put a mark on this component (function 340)
        bool CanBear(ScriptMachine& m, ScriptObject& c)
        {
            for (const char16_t* one : { u"Engine.StaticMeshComponent", u"Engine.SkeletalMeshComponent", u"Engine.TerrainComponent" })
                if (Is(m, c, one))
                    return true;
            return false;
        }

        // 823AD290
        void PutOn(ScriptMachine& m, EngineState& state, ScriptObject& mark, ScriptObject& c)
        {
            const bool moves = Flag(m, mark, u"bMovableDecal"), stays = Flag(m, mark, u"bStaticDecal");
            if (!(Flag(m, c, u"bAcceptsStaticDecals") && (stays || moves)) && !(Flag(m, c, u"bAcceptsDynamicDecals") && ((!state.before_play && !stays) || moves)))
                return;
            if (!CanBear(m, c) || !CanEnter(m, state, c) || !Flag(m, c, u"bAttached"))
                return;
            ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, c, u"Owner"));
            if (((owner && Flag(m, *owner, u"bHidden")) || Flag(m, c, u"HiddenGame")) && !Flag(m, mark, u"bProjectOnHidden"))
                return;
            auto& on = state.marks_on[&c];
            if (std::ranges::count(on, &mark))
                return;
            const uint8_t filter = Field<uint8_t>(m, mark, u"FilterMode");
            bool listed = false;
            const ScriptArray& actors = Field<ScriptArray>(m, mark, u"Filter");
            for (int32_t i = 0; owner && i < actors.count; i++)
                listed = listed || reinterpret_cast<ScriptObject**>(actors.data)[i] == owner;
            if ((filter == kLeavesOut && listed) || (filter == kOnlyThese && !listed))
                return;
            ScriptArray& all = Field<ScriptArray>(m, mark, u"DecalReceivers");
            InsertInArray(ElementOf(m, mark, u"DecalReceivers"), all, all.count, 1);
            InList(m, mark, u"DecalReceivers", all, all.count - 1).Get<ScriptObject*>(u"Component") = &c;
            on.push_back(&mark);
        }

        // 823ACC78: finds what it lies on. No level of the game has surfaces that belong to the level itself, which the original looks for as well.
        void PutOnSurfaces(ScriptMachine& m, EngineState& state, ScriptObject& mark)
        {
            if (!IsDrawn(m, state, mark)) // 823ABA20
                return;
            BeforeMarkEnters(m, mark);
            ScriptObject* const material = Field<ScriptObject*>(m, mark, u"DecalMaterial");
            if (!material || (state.engine && material == Field<ScriptObject*>(m, *state.engine, u"DefaultMaterial")))
                return;
            if (m.Use(material)->type->id == m.Program().Find(u"Engine.MaterialInterface"))
                throw ScriptError("a mark of a material that only says what materials have in common");
            const bool stays = Flag(m, mark, u"bStaticDecal");
            if (!stays)
                Field<int32_t>(m, mark, u"SortOrder") = ++state.marks_made;
            const bool on_things = Flag(m, mark, u"bProjectOnStaticMeshes") || Flag(m, mark, u"bProjectOnSkeletalMeshes") || Flag(m, mark, u"bProjectOnTerrain");
            if (ScriptObject* const hit = m.Use(Field<ScriptObject*>(m, mark, u"HitComponent")); hit && on_things)
            {
                if (Flag(m, *hit, u"bAttached") && Field<uint32_t>(m, *hit, u"Scene") == Field<uint32_t>(m, mark, u"Scene"))
                    PutOn(m, state, mark, *hit);
                return;
            }
            const ScriptArray& images = Field<ScriptArray>(m, mark, u"ReceiverImages");
            if (images.count > 0)
                throw NotWritten("a mark that knows beforehand on what it lies");
            Field<std::array<float, 7>>(m, mark, u"Bounds") = MeasureMark(m, mark);
            if (!on_things)
                return;
            const auto bounds = Field<std::array<float, 7>>(m, mark, u"Bounds");
            const auto level_of = [&](ScriptObject& c) {
                ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, c, u"Owner"));
                return owner ? Field<ScriptObject*>(m, *owner, u"Outer") : nullptr;
            };
            const ScriptObject* const within = stays ? level_of(mark) : nullptr; // one that is part of a level lies only on what is part of it too
            for (ScriptObject* const c : ComponentsAround(m, state, { bounds[0], bounds[1], bounds[2] }, bounds[6]))
                if (Flag(m, *c, u"bAttached") && Field<uint32_t>(m, *c, u"Scene") == Field<uint32_t>(m, mark, u"Scene") && (!within || !Field<ScriptObject*>(m, *c, u"Owner") || level_of(*c) == within))
                    PutOn(m, state, mark, *c);
        }

        // 823AD648
        void TakeOff(ScriptMachine& m, EngineState& state, ScriptObject& mark, const ScriptObject& c)
        {
            ScriptArray& all = Field<ScriptArray>(m, mark, u"DecalReceivers");
            for (int32_t i = all.count; i-- > 0;)
                if (InList(m, mark, u"DecalReceivers", all, i).Get<ScriptObject*>(u"Component") == &c)
                    RemoveFromArray(ElementOf(m, mark, u"DecalReceivers"), all, i, 1);
            if (const auto it = state.marks_on.find(&c); it != state.marks_on.end())
            {
                std::erase(it->second, &mark);
                if (it->second.empty())
                    state.marks_on.erase(it);
            }
        }

        // 82BA06D8: one that nobody needs, the oldest one if there are as many as there may be, or a new one
        ScriptObject& FreeMark(ScriptMachine& m, EngineState& state, ScriptObject& manager)
        {
            for (ScriptArray& resting = Field<ScriptArray>(m, manager, u"PoolDecals"); resting.count > 0;)
            {
                ScriptObject* const last = m.Use(reinterpret_cast<ScriptObject**>(resting.data)[resting.count - 1]);
                RemoveFromArray(ElementOf(m, manager, u"PoolDecals"), resting, resting.count - 1, 1);
                if (last && !IsLeaving(m, *last))
                    return *last;
            }
            ScriptArray& shown = Field<ScriptArray>(m, manager, u"ActiveDecals");
            if (const int32_t most = Field<int32_t>(m, manager, u"MaxActiveDecals"); most > 0 && shown.count >= most)
            {
                ScriptObject* const oldest = m.Use(InList(m, manager, u"ActiveDecals", shown, 0).Get<ScriptObject*>(u"Decal"));
                if (!oldest)
                    throw ScriptError("a mark that is not there");
                ResetMark(m, state, *oldest);
                RemoveFromArray(ElementOf(m, manager, u"ActiveDecals"), shown, 0, 1);
                return *oldest;
            }
            ScriptObject* const pattern = m.Use(Field<ScriptObject*>(m, manager, u"DecalTemplate"));
            if (!pattern)
                throw ScriptError("marks without a pattern for them");
            ScriptObject* const made = m.MakeObject(pattern->type->id, &manager, {}, nullptr);
            if (!made)
                throw ScriptError("a mark that cannot be made");
            return *made;
        }

        // 82BA07D0: the material of a mark, which is one of 16 parts of a picture
        ScriptObject* MaterialOfMark(ScriptMachine& m, EngineState& state, int32_t which, ScriptObject* whole)
        {
            ScriptObject* const made = m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), state.transient, {}, nullptr);
            if (!made)
                return nullptr;
            Field<ScriptObject*>(m, *made, u"Parent") = whole; // 82424E80
            SetMaterialNumber(m, *made, m.NameFrom(u"UOffset"), float(which % 4) * 0.25f);
            SetMaterialNumber(m, *made, m.NameFrom(u"VOffset"), float(which / 4) * 0.25f);
            return made;
        }
    }

    void BeforeMarkEnters(ScriptMachine& m, ScriptObject& mark)
    {
        ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, mark, u"Owner"));
        bool& inside_out = Flag(m, mark, u"bFlipBackfaceDirection") = false;
        if (owner && Flag(m, mark, u"bStaticDecal"))
        {
            const Vector& scale = Field<Vector>(m, *owner, u"DrawScale3D");
            inside_out = scale.z * scale.y * scale.x < 0.0f;
        }
        const Matrix turned = Matrix::FromRotationAndOrigin(Field<Rotator>(m, mark, u"Orientation"), {});
        const auto axis = [&](size_t i) { return Vector{ turned.m[i][0], turned.m[i][1], turned.m[i][2] }; };
        const Vector normal = Times(Unit(axis(0)), inside_out ? 1.0f : -1.0f);

        // Its own turn around that axis
        const float angle = float(double(Field<float>(m, mark, u"DecalRotation")) * (std::numbers::pi / 180.0));
        const float c = float(std::cos(double(angle))), s = float(std::sin(double(angle)));
        const Vector y = axis(1), z = axis(2);
        const auto both = [&](float a, float b) { return Vector{ y.x * a + z.x * b + 0.0f, y.y * a + z.y * b + 0.0f, y.z * a + z.z * b + 0.0f }; }; // never a negative zero
        const Vector side = Unit(both(c, s)), up = Unit(both(-s, c)), tangent{ -side.x, -side.y, -side.z };

        const Vector at = Field<Vector>(m, mark, u"Location");
        const auto along = [&](const Vector& way) { return MulAdd(way.z, at.z, MulAdd(way.x, at.x, way.y * at.y)); };
        const float across = along(tangent), high = along(up), deep = along(normal);
        const float width = Field<float>(m, mark, u"Width"), height = Field<float>(m, mark, u"Height");
        const std::array<std::array<float, 4>, 6> sides = { {
            { side.x, side.y, side.z, MulSub(width, 0.5f, across) },
            { tangent.x, tangent.y, tangent.z, MulAdd(width, 0.5f, across) },
            { -up.x, -up.y, -up.z, MulSub(height, 0.5f, high) },
            { up.x, up.y, up.z, MulAdd(height, 0.5f, high) },
            { normal.x, normal.y, normal.z, deep - Field<float>(m, mark, u"NearPlane") },
            { -normal.x, -normal.y, -normal.z, Field<float>(m, mark, u"FarPlane") - deep },
        } };
        ScriptArray& planes = Field<ScriptArray>(m, mark, u"Planes");
        const ObjectVariable& plane = ElementOf(m, mark, u"Planes");
        if (planes.count < int32_t(sides.size()))
            InsertInArray(plane, planes, planes.count, int32_t(sides.size()) - planes.count);
        else if (planes.count > int32_t(sides.size()))
            RemoveFromArray(plane, planes, int32_t(sides.size()), planes.count - int32_t(sides.size()));
        for (int32_t i = 0; i < planes.count; i++)
        {
            const Members one = InList(m, mark, u"Planes", planes, i);
            const auto& [a, b, d, w] = sides[size_t(i)];
            one.Get<float>(u"X") = a, one.Get<float>(u"Y") = b, one.Get<float>(u"Z") = d, one.Get<float>(u"W") = w;
        }
        Field<Vector>(m, mark, u"HitLocation") = at, Field<Vector>(m, mark, u"HitNormal") = normal;
        Field<Vector>(m, mark, u"HitTangent") = tangent, Field<Vector>(m, mark, u"HitBinormal") = up;
    }

    std::array<float, 7> MeasureMark(ScriptMachine& m, ScriptObject& mark) // 823AE0B8, 823D4C38
    {
        const Vector at = Field<Vector>(m, mark, u"Location"), normal = Field<Vector>(m, mark, u"HitNormal");
        const Vector up = Times(Field<Vector>(m, mark, u"HitBinormal"), Field<float>(m, mark, u"Height") * 0.5f), side = Times(Field<Vector>(m, mark, u"HitTangent"), Field<float>(m, mark, u"Width") * 0.5f);
        const Vector ends[] = { Times(normal, Field<float>(m, mark, u"NearPlane")), Times(normal, Field<float>(m, mark, u"FarPlane")) };
        const auto less = [](const Vector& a, const Vector& b) { return Vector{ a.x - b.x, a.y - b.y, a.z - b.z }; };
        std::vector<Vector> corners;
        for (const Vector& end : ends)
            for (const Vector& middle : { at + up, less(at, up) })
                for (const Vector& corner : { middle + side, less(middle, side) })
                    corners.push_back(less(corner, end));
        Vector low = corners.front(), high = low;
        for (const Vector& p : corners)
        {
            const auto least = [](float now, float b) { return now - b >= 0.0f ? b : now; };
            const auto most = [](float now, float b) { return now - b >= 0.0f ? now : b; };
            low = { least(low.x, p.x), least(low.y, p.y), least(low.z, p.z) };
            high = { most(high.x, p.x), most(high.y, p.y), most(high.z, p.z) };
        }
        const Vector extent = Times(less(high, low), 0.5f), centre = extent + low;
        const float radius = std::sqrt(MulAdd(extent.z, extent.z, MulAdd(extent.x, extent.x, extent.y * extent.y)));
        const auto larger = [](float v) { return (v + 1.0f) * 1.1f; };
        return { centre.x, centre.y, centre.z, larger(extent.x), larger(extent.y), larger(extent.z), larger(radius) };
    }

    void SetMarkParent(ScriptMachine& m, ScriptObject& mark, const Matrix& parent)
    {
        Field<Matrix>(m, mark, u"CachedParentToWorld") = parent;
        Vector& at = Field<Vector>(m, mark, u"Location");
        Rotator& turned = Field<Rotator>(m, mark, u"Orientation");
        Vector& own = Field<Vector>(m, mark, u"OriginalParentRelativeLocation");
        Vector& way = Field<Vector>(m, mark, u"OriginalParentRelativeOrientationVec");
        const uint8_t from = Field<uint8_t>(m, mark, u"DecalTransform");
        ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, mark, u"Owner"));
        if (!Flag(m, mark, u"bHasBeenAttached"))
        {
            if (from == kFromOwner || from == kWithOwner)
                own = Field<Vector>(m, mark, u"ParentRelativeLocation"), way = Persons::Ahead(Field<Rotator>(m, mark, u"ParentRelativeOrientation"));
            else
            {
                const auto a = parent.Inverse().m;
                const auto x = [&](size_t i) { return MulAdd(a[0][i], at.x, MulAdd(a[2][i], at.z, a[1][i] * at.y)) + a[3][i]; };
                const Vector ahead = Persons::Ahead(turned);
                const auto y = [&](size_t i) { return MulAdd(ahead.x, a[0][i], MulAdd(ahead.z, a[2][i], ahead.y * a[1][i])); };
                own = { x(0), x(1), x(2) };
                way = { y(0), y(1), y(2) };
                const float squared = MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y));
                way = squared > 0x1.5798eep-27f ? Times(way, float(1.0 / std::sqrt(double(squared)))) : Vector{};
            }
        }
        if (Is(m, mark, u"SHGame.SHDecalComponent") && Flag(m, mark, u"bKeepOriginalTransformation")) // 82BA0410
            return;
        if (from == kWithOwner)
        {
            if (!owner)
                throw ScriptError("a mark that goes with nobody");
            at = Field<Vector>(m, *owner, u"Location"), turned = Field<Rotator>(m, *owner, u"Rotation");
            return;
        }
        if (owner && Is(m, *owner, u"Engine.DecalManager"))
            return;
        const auto& a = parent.m;
        at = { MulAdd(own.y, a[1][0], MulAdd(own.z, a[2][0], a[0][0] * own.x)) + a[3][0], MulAdd(own.y, a[1][1], MulAdd(a[0][1], own.x, a[2][1] * own.z)) + a[3][1],
               MulAdd(own.z, a[2][2], MulAdd(a[1][2], own.y, own.x * a[0][2])) + a[3][2] };
        turned = ToRotator({ MulAdd(a[1][0], way.y, MulAdd(way.z, a[2][0], a[0][0] * way.x)), MulAdd(way.y, a[1][1], MulAdd(a[0][1], way.x, a[2][1] * way.z)),
                             MulAdd(a[2][2], way.z, MulAdd(a[1][2], way.y, way.x * a[0][2])) });
    }

    void AfterMarkEntered(ScriptMachine& m, EngineState& state, ScriptObject& mark)
    {
        if (Field<uint8_t>(m, mark, u"DetailMode") > kDetail || !state.playing)
            return;
        TakeOffSurfaces(m, state, mark);
        if (Flag(m, mark, u"bStaticDecal"))
        {
            if (!Flag(m, mark, u"bHasBeenAttached")) // it waits until its level begins to play
                return;
            KnowsNoSurfaces(m, mark);
        }
        PutOnSurfaces(m, state, mark);
        Flag(m, mark, u"bHasBeenAttached") = true;
    }

    void BeginMark(ScriptMachine& m, EngineState& state, ScriptObject& mark)
    {
        if (!Flag(m, mark, u"bStaticDecal") || !state.playing || Field<uint8_t>(m, mark, u"DetailMode") > kDetail)
            return;
        KnowsNoSurfaces(m, mark);
        PutOnSurfaces(m, state, mark);
        Flag(m, mark, u"bHasBeenAttached") = true;
    }

    void AfterMarkMoved(ScriptMachine& m, EngineState& state, ScriptObject& mark)
    {
        ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, mark, u"Owner"));
        if (!Flag(m, mark, u"bMovableDecal") || !owner || !Flag(m, *owner, u"bMovable"))
            return BeforeMarkEnters(m, mark);
        TakeOffSurfaces(m, state, mark);
        PutOnSurfaces(m, state, mark);
    }

    void TakeOffSurfaces(ScriptMachine& m, EngineState& state, ScriptObject& mark)
    {
        for (const ScriptArray& all = Field<ScriptArray>(m, mark, u"DecalReceivers"); all.count > 0;)
            TakeOff(m, state, mark, *InList(m, mark, u"DecalReceivers", all, 0).Get<ScriptObject*>(u"Component"));
    }

    void SurfaceLeaves(ScriptMachine& m, EngineState& state, ScriptObject& c, bool returns)
    {
        const auto it = state.marks_on.find(&c);
        if (it == state.marks_on.end())
            return;
        const std::vector<ScriptObject*> marks = it->second;
        for (ScriptObject* const mark : marks)
            TakeOff(m, state, *mark, c);
        if (!returns || !Flag(m, c, u"bAllowDecalAutomaticReAttach"))
            return;
        ScriptArray& later = Field<ScriptArray>(m, c, u"DecalsToReattach");
        ResizeArray(ElementOf(m, c, u"DecalsToReattach"), later, 0);
        InsertInArray(ElementOf(m, c, u"DecalsToReattach"), later, 0, int32_t(marks.size()));
        std::ranges::copy(marks, reinterpret_cast<ScriptObject**>(later.data));
    }

    void SurfaceReturns(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        ScriptArray& waiting = Field<ScriptArray>(m, c, u"DecalsToReattach");
        for (int32_t i = 0; i < waiting.count; i++)
            if (ScriptObject* const mark = m.Use(reinterpret_cast<ScriptObject**>(waiting.data)[i]))
                PutOn(m, state, *mark, c);
        ResizeArray(ElementOf(m, c, u"DecalsToReattach"), waiting, 0);
    }

    void ResetMark(ScriptMachine& m, EngineState& state, ScriptObject& mark)
    {
        for (ScriptObject* o = &mark; o; o = o->type ? m.Use(Field<ScriptObject*>(m, *o, u"Outer")) : nullptr)
            if (o->is_template)
                return;
        if (Field<ScriptArray>(m, mark, u"StaticReceivers").count > 0)
            throw NotWritten("a mark that is part of a level");
        Flag(m, mark, u"bHasBeenAttached") = false;
        DetachFromAny(m, state, mark);
        TakeOffSurfaces(m, state, mark);
        const ScriptObject* const pattern = m.Use(Field<ScriptObject*>(m, mark, u"ObjectArchetype"));
        if (!pattern || !Is(m, *const_cast<ScriptObject*>(pattern), u"Engine.DecalComponent"))
            throw ScriptError("a mark without a pattern");
        constexpr uint64_t kStays = 0x1000 | 0x200000 | 0x80000; // of the engine, not to be copied, or a part of its own
        const DefinitionId part = m.Program().Find(u"Engine.ActorComponent");
        for (const ObjectType* t = mark.type; t && m.Program().IsA(t->id, part); t = t->parent)
            for (const ObjectVariable& v : t->variables)
                if (!(v.flags & kStays) && m.Program().IsA(pattern->type->id, t->id))
                    CopyWhole(v, mark.data + v.offset, pattern->data + v.offset);
    }

    ScriptObject* MakeMark(ScriptMachine& m, EngineState& state, ScriptObject& manager, const Members& wanted)
    {
        ScriptObject* const material = m.Use(wanted.Get<ScriptObject*>(u"m_Material"));
        if (!material)
            return nullptr;
        ScriptObject& mark = FreeMark(m, state, manager);
        Field<Vector>(m, mark, u"Location") = wanted.Get<Vector>(u"m_Location"), Field<Rotator>(m, mark, u"Orientation") = wanted.Get<Rotator>(u"m_Orientation");
        Field<float>(m, mark, u"DecalRotation") = wanted.Get<float>(u"m_Rotation");
        Field<float>(m, mark, u"Width") = wanted.Get<float>(u"m_Width"), Field<float>(m, mark, u"Height") = wanted.Get<float>(u"m_Height");
        Field<float>(m, mark, u"FarPlane") = wanted.Get<float>(u"m_Thickness") * 0.5f, Field<float>(m, mark, u"NearPlane") = wanted.Get<float>(u"m_Thickness") * -0.5f;
        Flag(m, mark, u"bNoClip") = wanted.Get<bool>(u"m_NoClip"), Flag(m, mark, u"bProjectOnBSP") = wanted.Get<bool>(u"m_ProjectOnBSP");
        Flag(m, mark, u"bProjectOnTerrain") = wanted.Get<bool>(u"m_ProjectOnTerrain"), Flag(m, mark, u"bProjectOnStaticMeshes") = wanted.Get<bool>(u"m_ProjectOnStaticMeshes");
        Flag(m, mark, u"bProjectOnSkeletalMeshes") = wanted.Get<bool>(u"m_ProjectOnSkeletalMeshes"), Flag(m, mark, u"bProjectOnBackfaces") = wanted.Get<bool>(u"m_ProjectOnBackfaces");
        Field<float>(m, mark, u"BackfaceAngle") = wanted.Get<float>(u"m_BackfacesAngle");
        Field<ScriptObject*>(m, mark, u"HitComponent") = wanted.Get<ScriptObject*>(u"m_HitComponent"), Field<ScriptName>(m, mark, u"HitBone") = wanted.Get<ScriptName>(u"m_HitBone");
        Field<int32_t>(m, mark, u"HitNodeIndex") = wanted.Get<int32_t>(u"m_HitNodeIndex"), Field<int32_t>(m, mark, u"HitLevelIndex") = wanted.Get<int32_t>(u"m_HitLevelIndex");
        Field<int32_t>(m, mark, u"FracturedStaticMeshComponentIndex") = -1;
        Field<float>(m, mark, u"DepthBias") = Field<float>(m, manager, u"DecalDepthBias");
        Field<std::array<float, 2>>(m, mark, u"BlendRange") = wanted.Get<std::array<float, 2>>(u"m_BlendRange");
        Field<ScriptObject*>(m, mark, u"DecalMaterial") = material;
        MarkComponent(m, state, mark, Change::Everything);
        AttachToActor(m, state, manager, &mark);
        ScriptArray& shown = Field<ScriptArray>(m, manager, u"ActiveDecals");
        InsertInArray(ElementOf(m, manager, u"ActiveDecals"), shown, shown.count, 1);
        const Members last = InList(m, manager, u"ActiveDecals", shown, shown.count - 1);
        last.Get<ScriptObject*>(u"Decal") = &mark, last.Get<float>(u"LifetimeRemaining") = wanted.Get<float>(u"m_LifeSpan");
        return &mark;
    }

    void LeaveMark(ScriptMachine& m, EngineState& state, MarkKind kind, int32_t which, float least, float greatest, const LineHit& hit)
    {
        if (which < 0)
            return;
        const bool bullet = kind == MarkKind::Bullet;
        ScriptObject* const world = m.Use(WorldInfo(state));
        ScriptObject* const manager = world ? m.Use(Field<ScriptObject*>(m, *world, u"MyDecalManager")) : nullptr;
        if (!manager)
            throw ScriptError("a mark without anybody who keeps it");
        const char16_t* const list = bullet ? u"m_DecalMaterialsFire" : u"m_DecalMaterialsMelee";
        const auto materials = [&]() -> ScriptArray& { return Field<ScriptArray>(m, *manager, list); };
        if (which >= materials().count)
            return;
        if (!reinterpret_cast<ScriptObject**>(materials().data)[which])
        {
            ScriptObject* const made = MaterialOfMark(m, state, which, Field<ScriptObject*>(m, *manager, bullet ? u"m_DecalMaterialTemplateFire" : u"m_DecalMaterialTemplateMelee"));
            reinterpret_cast<ScriptObject**>(materials().data)[which] = made;
            if (!made)
                return;
        }

        constexpr float kSmallest = 5.0f, kBefore = 4.0f;
        const ScriptFunction* const makes = m.FindFunction(*manager, m.NameFrom(u"SpawnManagedDecal"));
        if (!makes || makes->parameters.empty() || !makes->parameters[0]->structure)
            throw ScriptError("somebody who keeps marks but cannot make them");
        const ObjectType& type = *makes->parameters[0]->structure; // SHDecalManager.DecalDesc
        std::vector<std::max_align_t> room((type.size + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
        std::byte* const data = reinterpret_cast<std::byte*>(room.data());
        ConstructValues(type, data);
        const Members wanted(m, type, data); // plain numbers and references: nothing to give back
        float size = Chance(m, least, greatest);
        size = kSmallest - size >= 0.0f ? kSmallest : size;
        const Vector& n = hit.normal;
        wanted.Get<ScriptObject*>(u"m_Material") = reinterpret_cast<ScriptObject**>(materials().data)[which];
        wanted.Get<float>(u"m_Rotation") = Chance(m, 0.0f, 360.0f);
        wanted.Get<Vector>(u"m_Location") = { hit.location.x - n.x * kBefore, hit.location.y - n.y * kBefore, hit.location.z - n.z * kBefore };
        wanted.Get<Rotator>(u"m_Orientation") = ToRotator({ -n.x, -n.y, -n.z });
        wanted.Get<float>(u"m_LifeSpan") = 120.0f, wanted.Get<float>(u"m_Thickness") = 15.0f;
        wanted.Get<float>(u"m_Width") = wanted.Get<float>(u"m_Height") = size;
        for (const char16_t* on : { u"m_ProjectOnBSP", u"m_ProjectOnTerrain", u"m_ProjectOnStaticMeshes", u"m_ProjectOnSkeletalMeshes" }) // 82B0DCB0
            wanted.Get<bool>(on) = true;
        wanted.Get<float>(u"m_BackfacesAngle") = 0.01f;
        wanted.Get<std::array<float, 2>>(u"m_BlendRange") = { 50.0f, 89.5f };
        wanted.Get<ScriptObject*>(u"m_HitComponent") = hit.component, wanted.Get<ScriptName>(u"m_HitBone") = hit.bone;
        wanted.Get<int32_t>(u"m_HitNodeIndex") = -1, wanted.Get<int32_t>(u"m_HitLevelIndex") = hit.level;
        MakeMark(m, state, *manager, wanted);
    }

    void TickMarks(ScriptMachine& m, EngineState& state, ScriptObject& manager, float seconds)
    {
        static_cast<void>(state);
        const auto shown = [&]() -> ScriptArray& { return Field<ScriptArray>(m, manager, u"ActiveDecals"); };
        for (int32_t i = 0; i < shown().count;)
        {
            const Members one = InList(m, manager, u"ActiveDecals", shown(), i);
            if (ScriptObject* const mark = m.Use(one.Get<ScriptObject*>(u"Decal")); mark && !mark->pending_kill)
            {
                if (Field<ScriptArray>(m, *mark, u"DecalReceivers").count > 0)
                    if (float& left = one.Get<float>(u"LifetimeRemaining"); (left -= seconds) > 0.0f)
                    {
                        i++;
                        continue;
                    }
                m.Event(manager, u"DecalFinished", mark); // 823AA968
            }
            if (i < shown().count)
                RemoveFromArray(ElementOf(m, manager, u"ActiveDecals"), shown(), i, 1);
        }
    }

    // 82BA0470. It does not go on to 825FC958, so its scripts hear no PreBeginPlay.
    //   addi r31,r3,524 / li r4,16 / bl 0x826291e8 / addi r30,r30,536 / li r4,16 / bl 0x826291e8, then the first 16 of both are nothing
    void PrepareMarks(ScriptMachine& m, ScriptObject& manager)
    {
        constexpr int32_t kKinds = 16; // of ground
        for (const char16_t* const name : { u"m_DecalMaterialsFire", u"m_DecalMaterialsMelee" })
        {
            ScriptArray& all = Field<ScriptArray>(m, manager, name);
            InsertInArray(ElementOf(m, manager, name), all, all.count, kKinds);
            std::fill_n(reinterpret_cast<ScriptObject**>(all.data), kKinds, nullptr);
        }
    }

    void RegisterMarks(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.DecalComponent.ResetToDefaults", [&state](NativeCall& call) { ResetMark(call.machine, state, *call.self); }); // 82567F08
        machine.Register(u"Engine.DecalComponent.SetDecalMaterial", [&state](NativeCall& call) { // 82567F18
            Field<ScriptObject*>(call.machine, *call.self, u"DecalMaterial") = call.Get<ScriptObject*>(0);
            MarkComponent(call.machine, state, *call.self, Change::Everything);
        });
        machine.Register(u"Engine.DecalComponent.GetDecalMaterial", [](NativeCall& call) { call.Return(Field<ScriptObject*>(call.machine, *call.self, u"DecalMaterial")); }); // 82567FA0
        machine.Register(u"SHGame.SHDecalManager.SpawnManagedDecal", [&state](NativeCall& call) { // 82B90C90
            call.Return(MakeMark(call.machine, state, *call.self, Members(call.machine, *call.function.parameters[0]->structure, call.Place(0))));
        });
        machine.Register(u"Engine.DecalManager.AreDynamicDecalsEnabled", [](NativeCall& call) { call.Return(true); });                                                    // 82567EE8: the console's setting
    }
}
