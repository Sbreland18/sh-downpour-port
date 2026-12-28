#include "slides.h"

#include "aims.h"
#include "animation_stages.h"
#include "blow_hits.h"
#include "bone_meshes.h"
#include "character_parts.h"
#include "components.h"
#include "particles.h"
#include "poses.h"
#include "ragdolls.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sounds.h"
#include "world_checks.h"

#include <cmath>
#include <vector>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr uint8_t kFalling = 2, kSolid = 10;
        constexpr uint32_t kGround = 8351;
        constexpr double kNothing = 1e-8, kLittle = 0.0001;
        constexpr float kLean = 0x1.657184p-2f; // 20 degrees
        constexpr float kMetre = 50.0f;

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("something is missing of somebody who slides");
            return *one;
        }
        Vector Row(const Matrix& a, size_t i) { return { a.m[i][0], a.m[i][1], a.m[i][2] }; }
        ScriptObject*& One(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Field<ScriptObject*>(m, o, name); }
        float AlongYZX(const Vector& a, const Vector& b) { return MulAdd(a.x, b.x, MulAdd(a.z, b.z, a.y * b.y)); }
        Matrix WorldItself()
        {
            Matrix r;
            for (size_t i = 0; i < 4; i++)
                r.m[i][i] = 1.0f;
            return r;
        }

        void Unjoin(EngineState& state, const ScriptObject& slide, size_t which)
        {
            if (!state.solid)
                return;
            const auto known = state.solid->slides.find(&slide);
            if (known == state.solid->slides.end())
                return;
            if (SolidWorld::Id& joint = known->second[which])
            {
                if (state.solid->world.AreJoined(joint))
                    state.solid->world.Part(joint);
                joint = 0;
            }
        }

        // 82BE3858: an effect on the mesh, which does nothing yet
        ScriptObject* EffectAt(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject* system, const char16_t* socket)
        {
            if (!system)
                return nullptr;
            ScriptObject& made = Needed(m.MakeObject(m.Program().Find(u"Engine.ParticleSystemComponent"), &mesh, {}, nullptr));
            HangOnSocket(m, state, mesh, made, m.NameFrom(socket));
            Field<bool>(m, made, u"bAutoActivate") = false;
            Field<bool>(m, made, u"AbsoluteRotation") = true;
            SetEffectTemplate(m, state, made, system);
            SetEffectActive(m, state, made, false);
            return &made;
        }

        // Where a bone of a mesh is said to be
        struct Bones
        {
            const Skeleton& skeleton;
            BoneAtom *space, *local;
        };
        Bones BonesOf(ScriptMachine& m, const EngineState& state, ScriptObject& mesh)
        {
            const Skeleton& skeleton = SkeletonOf(state, One(m, mesh, u"SkeletalMesh"));
            const auto atoms = [&](const char16_t* name) {
                const ScriptArray& all = Field<ScriptArray>(m, mesh, name);
                if (size_t(all.count) != skeleton.bones.size() || ElementOf(m, mesh, name).element_size != sizeof(BoneAtom))
                    throw ScriptError("somebody who slides has not all of their bones");
                return reinterpret_cast<BoneAtom*>(all.data);
            };
            return { skeleton, atoms(u"SpaceBases"), atoms(u"LocalAtoms") };
        }
        void Blend(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
        {
            if (bool& has = Field<bool>(m, mesh, u"bHasHadPhysicsBlendedIn"); !has)
                BlendBones(m, state, mesh), has = true;
        }
        int32_t BodyNamed(ScriptMachine& m, ScriptObject& asset, ScriptName bone)
        {
            const ScriptArray& setups = Field<ScriptArray>(m, asset, u"BodySetup");
            for (int32_t i = setups.count; i-- > 0;)
                if (At(setups, i) && Field<ScriptName>(m, *At(setups, i), u"BoneName") == bone)
                    return i;
            return -1;
        }
        void ShiftBone(ScriptMachine& m, EngineState& state, ScriptObject& mesh, size_t bone, const Vector& in_world, const Vector& in_mesh) // 82BE6E80
        {
            const Bones all = BonesOf(m, state, mesh);
            BoneAtom& own = all.space[bone];
            own.place = own.place + in_mesh;
            const BoneAtom& by = all.space[size_t(all.skeleton.parents.at(bone))];
            const Quaternion back{ -by.turn.x, -by.turn.y, -by.turn.z, by.turn.w };
            const float shrink = by.scale != 0.0f ? 1.0f / by.scale : 0.0f;
            const Vector from = Turned(back, Vector{ by.place.x * shrink, by.place.y * shrink, by.place.z * shrink });
            all.local[bone] = Carried(BoneAtom{ back, { -from.x, -from.y, -from.z }, shrink }, own);
            const int32_t at = BodyNamed(m, Needed(One(m, mesh, u"PhysicsAsset")), all.skeleton.bones[bone]);
            const ScriptArray& bodies = Field<ScriptArray>(m, Needed(One(m, mesh, u"PhysicsAssetInstance")), u"Bodies");
            if (at < 0 || at >= bodies.count)
                return;
            if (const SolidWorld::Id body = BodyOf(m, state, At(bodies, at)))
            {
                Matrix place = state.solid->world.PlaceOf(body);
                place.m[3][0] += in_world.x, place.m[3][1] += in_world.y, place.m[3][2] += in_world.z;
                state.solid->world.Put(body, place);
            }
        }
    }

    Matrix SlopeAt(const Vector& n, const Vector& place)
    {
        Vector v{ n.z * 0.0f - n.y, n.x - n.z * 0.0f, MulSub(n.y, 0.0f, n.x * 0.0f) };
        const float square = MulAdd(v.y, v.y, MulAdd(v.z, v.z, v.x * v.x));
        if (square < 1e-8f)
            v = {};
        else if (square != 1.0f)
        {
            const float by = float(1.0 / std::sqrt(double(square)));
            v = { by * v.x, by * v.y, v.z * by };
        }
        const Vector w{ MulSub(n.z, v.y, n.y * v.z), MulSub(n.x, v.z, n.z * v.x), MulSub(n.y, v.x, n.x * v.y) };
        Matrix r = WorldItself();
        if (w.x == 0.0f && w.y == 0.0f && w.z == 0.0f)
            return r;
        size_t row = 0;
        for (const Vector& one : { w, v, n, place })
            r.m[row][0] = one.x, r.m[row][1] = one.y, r.m[row][2] = one.z, row++;
        return r;
    }

    SolidWorld::Id HipsOf(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        ScriptObject* const one = BodyOfBone(m, mesh, m.NameFrom(u"Hips"));
        return one ? BodyOf(m, state, one) : 0;
    }

    Matrix UprightOf(const Matrix& hips)
    {
        Matrix r = WorldItself();
        for (size_t i = 0; i < 3; i++)
            r.m[0][i] = -hips.m[0][i], r.m[2][i] = -hips.m[1][i], r.m[3][i] = hips.m[3][i];
        const Vector x = Row(r, 0), z = Row(r, 2);
        r.m[1][0] = MulSub(z.y, x.z, x.y * z.z), r.m[1][1] = MulSub(z.z, x.x, x.z * z.x), r.m[1][2] = MulSub(x.y, z.x, z.y * x.x);
        return r;
    }

    void KeepUpright(ScriptMachine& m, EngineState& state, ScriptObject& slide, const Matrix& hips, bool begins, bool close)
    {
        ScriptObject& mesh = Needed(Persons::WhoseIs(m, slide).mesh);
        const SolidWorld::Id body = HipsOf(m, state, mesh);
        if (!body)
            return;
        SolidWorld& world = state.solid->world;
        std::array<SolidWorld::Id, 3>& joints = state.solid->slides[&slide];
        const Matrix &slope = Field<Matrix>(m, slide, u"FloorMatrix"), upright = UprightOf(hips);
        const auto as_body = [&](const Vector& v) { // 82BE35F8
            const auto along = [&](size_t i) { return MulAdd(hips.m[i][0], v.x, MulAdd(hips.m[i][1], v.y, hips.m[i][2] * v.z)); };
            return Vector{ along(0), along(1), along(2) };
        };
        const auto join = [&](size_t which, size_t axis, size_t side, const auto& change) {
            if (joints[which] && world.AreJoined(joints[which]))
                world.Part(joints[which]);
            SolidJoint made;
            made.first = { {}, as_body(Row(upright, axis)), as_body(Row(upright, side)) };
            made.second = { Row(slope, 3), Row(slope, axis), Row(slope, side) };
            change(made);
            joints[which] = world.Join(body, 0, made);
        };
        // The original's limits are springs (500, damped by 0.01); here they are hard, for Jolt has no soft ones for the swing of a joint
        const auto leans = [](SolidJoint& one) { one.swing_side = one.swing_other = kLean; };
        if (begins || joints[0])
            join(0, 2, 1, leans);
        if (begins || joints[1])
            join(1, 0, 2, leans);
        if (begins || (close && joints[2]))
            join(2, 0, 2, [&](SolidJoint& one) {
                if (close)
                    one.way_side = kMetre;
            });
    }

    bool BeginSliding(ScriptMachine& m, EngineState& state, ScriptObject& slide)
    {
        const Persons::Whose who = Persons::WhoseIs(m, slide);
        ScriptObject* const mesh = who ? Persons::TitleMesh(m, who.mesh) : nullptr;
        if (!mesh)
            return false;
        ScriptObject& pawn = *who.person;
        Matrix& slope = Field<Matrix>(m, slide, u"FloorMatrix");
        slope = WorldItself();
        const Vector at = Field<Vector>(m, pawn, u"Location");
        if (const auto hit = FirstInWay(m, state, pawn, at, { at.x, at.y, at.z - 1000.0f }, {}, kGround))
            slope = SlopeAt(hit->normal, hit->location);

        // How fast each part of them is, but at least fast enough to slide
        struct Speed
        {
            ScriptName bone;
            Vector velocity, spin;
        };
        std::vector<Speed> before;
        const auto each_body = [&](const auto& use) {
            ScriptObject *const all = One(m, *mesh, u"PhysicsAssetInstance"), *const asset = One(m, *mesh, u"PhysicsAsset");
            if (!all || !asset)
                return;
            const ScriptArray &bodies = Field<ScriptArray>(m, *all, u"Bodies"), &setups = Field<ScriptArray>(m, *asset, u"BodySetup");
            for (int32_t i = 0; i < bodies.count && i < setups.count; i++)
                if (const SolidWorld::Id id = At(bodies, i) ? BodyOf(m, state, At(bodies, i)) : 0)
                    use(id, Field<ScriptName>(m, Needed(At(setups, i)), u"BoneName"));
        };
        const float least = Field<float>(m, slide, u"SlideStartVelocity");
        each_body([&](SolidWorld::Id id, ScriptName bone) {
            const SolidWorld& world = state.solid->world;
            const bool still = world.IsStill(id);
            Vector v = still ? Vector{} : world.VelocityOf(id);
            const Vector x = Row(slope, 0);
            if (const float along = MulAdd(x.x, v.x, x.z * v.z) + x.y * v.y; along < least)
                v = { MulAdd(x.x, least - along, v.x), MulAdd(x.y, least - along, v.y), MulAdd(x.z, least - along, v.z) };
            before.push_back({ bone, v, still ? Vector{} : world.SpinOf(id) });
        });

        ScriptObject* const asset = One(m, slide, u"PhysicsAsset");
        if (!asset)
            return false;
        One(m, slide, u"OrigPhysicsAsset") = One(m, *mesh, u"PhysicsAsset");
        Field<float>(m, *mesh, u"PhysicsWeight") = 0.0f;
        GiveBoneBodies(m, state, *mesh, false);
        One(m, *mesh, u"PhysicsAsset") = asset;
        GiveBoneBodies(m, state, *mesh, true);
        if (!StartDoll(m, state, *mesh, true, false))
            return false;
        for (const char16_t* flag : { u"bBlockActors", u"bCollideWorld", u"bCollideActors" })
            Field<bool>(m, pawn, flag) = true;
        if (const SolidWorld::Id hips = HipsOf(m, state, *mesh))
            KeepUpright(m, state, slide, state.solid->world.PlaceOf(hips), true, false);

        float& mass = Field<float>(m, slide, u"GlobalMass");
        mass = 0.0f;
        each_body([&](SolidWorld::Id id, ScriptName bone) {
            SolidWorld& world = state.solid->world;
            for (const Speed& one : before)
                if (one.bone == bone && !world.IsStill(id))
                    world.SetVelocity(id, one.velocity, one.spin);
            mass += world.MassOf(id);
        });
        Field<bool>(m, *mesh, u"bNotifyRigidBodyCollision") = true;
        One(m, slide, u"Slide_PSC") = EffectAt(m, state, *mesh, One(m, slide, u"SlideParticle"), u"Slide");
        One(m, slide, u"SlideLH_PSC") = EffectAt(m, state, *mesh, One(m, slide, u"SlideLHParticle"), u"SlideLH");
        One(m, slide, u"SlideRH_PSC") = EffectAt(m, state, *mesh, One(m, slide, u"SlideRHParticle"), u"SlideRH");
        Field<bool>(m, slide, u"bInRagdoll") = true;
        return true;
    }

    void EndSliding(ScriptMachine& m, EngineState& state, ScriptObject& slide, bool falls)
    {
        const Persons::Whose who = Persons::WhoseIs(m, slide);
        ScriptObject* const mesh = who ? Persons::TitleMesh(m, who.mesh) : nullptr;
        if (!Field<bool>(m, slide, u"bInRagdoll") || !mesh)
            return;
        ScriptObject& pawn = *who.person;
        if (Field<uint8_t>(m, pawn, u"Physics") == kSolid)
            EndDoll(m, state, pawn);
        SetPhysics(m, state, pawn, kFalling);
        for (size_t i = 0; i < 3; i++)
            Unjoin(state, slide, i);
        if (state.solid)
            state.solid->slides.erase(&slide);
        Field<float>(m, *mesh, u"PhysicsWeight") = 0.0f;
        GiveBoneBodies(m, state, *mesh, false);
        One(m, *mesh, u"PhysicsAsset") = One(m, slide, u"OrigPhysicsAsset");
        GiveBoneBodies(m, state, *mesh, true);
        LeadFixed(m, state, *mesh);
        Field<bool>(m, *mesh, u"bUpdateKinematicBonesFromAnimation") = true;
        One(m, slide, u"OrigPhysicsAsset") = nullptr;
        Field<bool>(m, *mesh, u"bNotifyRigidBodyCollision") = false;
        if (falls)
            StartDoll(m, state, *mesh, false, false);
        for (const char16_t* effect : { u"Slide_PSC", u"SlideRH_PSC", u"SlideLH_PSC" })
            if (ScriptObject*& one = One(m, slide, effect))
                TakeOffMesh(m, state, *mesh, *one), one = nullptr;
    }

    void StretchBack(ScriptMachine& m, EngineState& state, ScriptObject& slide)
    {
        ScriptObject* const mesh = Persons::WhoseIs(m, slide).mesh;
        if (!mesh || !One(m, *mesh, u"SkeletalMesh") || !One(m, *mesh, u"PhysicsAssetInstance") || !One(m, *mesh, u"PhysicsAsset"))
            throw ScriptError("somebody without solid bones slides");
        ScriptArray& lengths = Field<ScriptArray>(m, slide, u"BoneLengths");
        const int32_t bodies = Field<ScriptArray>(m, *One(m, *mesh, u"PhysicsAssetInstance"), u"Bodies").count;
        Blend(m, state, *mesh);
        const Bones all = BonesOf(m, state, *mesh);
        if (bool& set = Field<bool>(m, slide, u"bBoneLengthsSet"); !set) // 82BE6C10
        {
            const ScriptArray& setups = Field<ScriptArray>(m, *One(m, *mesh, u"PhysicsAsset"), u"BodySetup");
            ResizeArray(ElementOf(m, slide, u"BoneLengths"), lengths, bodies);
            for (int32_t i = 0; i < bodies; i++)
            {
                const int32_t bone = i < setups.count && At(setups, i) ? BoneNamed(state, One(m, *mesh, u"SkeletalMesh"), Field<ScriptName>(m, *At(setups, i), u"BoneName")) : -1;
                if (bone < 0)
                    throw ScriptError("a solid part of somebody who slides is none of their bones");
                const Vector &a = all.space[bone].place, &b = all.space[size_t(all.skeleton.parents.at(size_t(bone)))].place;
                const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
                reinterpret_cast<float*>(lengths.data)[i] = std::sqrt(MulAdd(x, x, MulAdd(z, z, y * y)));
            }
            set = true;
        }
        for (size_t bone = 0; bone < all.skeleton.bones.size(); bone++) // 82BE71C8
        {
            const int32_t body = BodyNamed(m, *One(m, *mesh, u"PhysicsAsset"), all.skeleton.bones[bone]);
            if (body < 0 || body >= bodies)
                continue;
            if (body >= lengths.count)
                throw ScriptError("somebody who slides has more solid parts than before");
            const Vector from = Row(BoneInWorld(m, *mesh, all.skeleton.parents.at(bone)), 3), to = Row(BoneInWorld(m, *mesh, int32_t(bone)), 3);
            const Vector way{ to.x - from.x, to.y - from.y, to.z - from.z };
            const float length = std::sqrt(MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y))), wanted = reinterpret_cast<float*>(lengths.data)[body];
            if (!(double(length) > kNothing) || !(length - wanted > 2.0f))
                continue;
            const float by = (wanted - length + 2.0f) / length;
            const Vector shift{ way.x * by, way.y * by, way.z * by };
            const Matrix back = Field<Matrix>(m, *mesh, u"LocalToWorld").Inverse();
            const auto turned = [&](size_t i) { return MulAdd(back.m[3][i], 0.0f, MulAdd(back.m[0][i], shift.x, MulAdd(back.m[2][i], shift.z, back.m[1][i] * shift.y))); };
            const Vector in_mesh{ turned(0), turned(1), turned(2) };
            ShiftBone(m, state, *mesh, bone, shift, in_mesh);
            for (size_t further = bone + 1; further < all.skeleton.bones.size(); further++)
            {
                size_t up = further;
                while (up && up != bone)
                    up = size_t(all.skeleton.parents.at(up));
                if (up == bone && bone)
                    ShiftBone(m, state, *mesh, further, shift, in_mesh);
            }
        }
    }

    // ---- What is heard ----

    bool IsPlaying(ScriptMachine& m, ScriptObject* sound) { return sound && Field<bool>(m, *sound, u"bWasPlaying") && !Field<bool>(m, *sound, u"bFinished"); }

    void HearInstead(ScriptMachine& m, EngineState& state, ScriptObject* plays, ScriptObject* stops)
    {
        if (plays && !IsPlaying(m, plays))
            StartSound(m, state, *plays);
        if (IsPlaying(m, stops))
            HaltSound(m, state, *stops);
    }

    void HearImpact(ScriptMachine& m, EngineState& state, ScriptObject& slide, ScriptObject* cue, const Vector& place)
    {
        const Persons::Whose who = Persons::WhoseIs(m, slide);
        const ScriptArray &playing = Field<ScriptArray>(m, slide, u"ImpactSoundsPlaying"), &spare = Field<ScriptArray>(m, slide, u"ImpactSoundsFree");
        if (!cue || float(playing.count) == Field<float>(m, slide, u"MaxImpactSounds") || !who || !IsHeard(m, state, *cue, place))
            return;
        ScriptObject* sound = nullptr;
        if (spare.count)
        {
            sound = At(spare, spare.count - 1);
            RemoveFromArray(ElementOf(m, slide, u"ImpactSoundsFree"), Field<ScriptArray>(m, slide, u"ImpactSoundsFree"), spare.count - 1, 1);
        }
        else
            sound = m.MakeObject(m.Program().Find(u"Engine.AudioComponent"), who.person, {}, nullptr);
        HaltSound(m, state, Needed(sound));
        One(m, *sound, u"SoundCue") = cue;
        Field<float>(m, *sound, u"AdjustVolumeTargetVolume") = 1.0f;
        Field<float>(m, *sound, u"AdjustVolumeStartTime") = Field<float>(m, *sound, u"AdjustVolumeStopTime") = Field<float>(m, *sound, u"PlaybackTime");
        Field<Vector>(m, *sound, u"Location") = place;
        AttachToActor(m, state, *who.person, sound);
        StartSound(m, state, *sound);
        Append(m, slide, u"ImpactSoundsPlaying", sound);
    }

    void ClearImpacts(ScriptMachine& m, EngineState& state, ScriptObject& slide)
    {
        const ScriptArray& playing = Field<ScriptArray>(m, slide, u"ImpactSoundsPlaying");
        for (int32_t i = 0; i < playing.count; i++)
        {
            ScriptObject* const known = At(playing, i);
            if (!known || !Field<bool>(m, *known, u"bFinished"))
                continue;
            ScriptObject& one = *known;
            if (ScriptObject* const owner = One(m, one, u"Owner"))
                DetachFrom(m, state, *owner, one);
            RemoveQuickly(m, slide, u"ImpactSoundsPlaying", one);
            Append(m, slide, u"ImpactSoundsFree", &one);
            i = 0; // and the one after the first is next, as in the original
        }
    }

    void HushImpacts(ScriptMachine& m, EngineState& state, ScriptObject& slide)
    {
        const ScriptArray& playing = Field<ScriptArray>(m, slide, u"ImpactSoundsPlaying");
        for (int32_t i = 0; i < playing.count; i++)
        {
            if (!At(playing, i))
                continue;
            ScriptObject& one = *At(playing, i);
            HaltSound(m, state, one);
            if (ScriptObject* const owner = One(m, one, u"Owner"))
                DetachFrom(m, state, *owner, one);
        }
        for (const char16_t* list : { u"ImpactSoundsPlaying", u"ImpactSoundsFree" })
            ResizeArray(ElementOf(m, slide, list), Field<ScriptArray>(m, slide, list), 0);
    }

    void LeaveSounds(ScriptMachine& m, EngineState& state, ScriptObject& slide)
    {
        ScriptObject* const person = Persons::WhoseIs(m, slide).person;
        if (!person)
            return;
        const auto leave = [&](ScriptObject*& one) {
            if (one)
                DetachFrom(m, state, *person, *one);
            one = nullptr;
        };
        for (const char16_t* name : { u"AudioComp_SlideOnWetSurface", u"AudioComp_SlideOnDrySurface", u"AudioComp_HitWetSurface" })
            leave(One(m, slide, name));
        One(m, slide, u"AudioComp_HitDrySurface") = nullptr; // the original takes the one before from its actor once more, so this one stays there
        leave(One(m, slide, u"AudioComp_Dying"));
        One(m, slide, u"WetSurfacePhysMaterial") = One(m, slide, u"DrySurfacePhysMaterial") = nullptr;
    }

    void SetSlideParameters(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        if (!HasImpulse(m, op, 0))
            return;
        for (ScriptObject* player = One(m, Needed(WorldInfo(state)), u"ControllerList"); player; player = One(m, *player, u"NextController"))
        {
            ScriptObject* const pawn = Is(m, *player, u"Engine.PlayerController") ? As(m, One(m, *player, u"Pawn"), u"SHGame.SHPawn") : nullptr;
            if (!pawn)
                continue;
            ScriptObject* const mesh = As(m, One(m, *pawn, u"Mesh"), u"OurGameAnim.AnimSkelMeshComponent");
            ScriptObject* const tree = mesh ? As(m, One(m, *mesh, u"Animations"), u"OurGameAnim.CustomAnimTree") : nullptr;
            for (ScriptObject* stage = tree ? FirstStage(m, *mesh) : nullptr; stage; stage = StageBelow(m, *stage))
            {
                ScriptObject* const now = StateNow(m, *stage);
                if (!now || !Is(m, *now, u"SHGame.AnimStateSlide"))
                    continue;
                LeaveSounds(m, state, *now); // 82BE6798
                for (const auto& [to, from] : { std::pair{ u"AudioComp_SlideOnWetSurface", u"SlideOnWetSurface" }, { u"AudioComp_SlideOnDrySurface", u"SlideOnDrySurface" }, { u"AudioComp_HitWetSurface", u"HitWetSurface" },
                         { u"AudioComp_HitDrySurface", u"HitDrySurface" }, { u"AudioComp_Dying", u"Dying" } })
                    if (ScriptObject* const sound = One(m, *now, to) = One(m, op, from))
                        AttachToActor(m, state, *pawn, sound);
                One(m, *now, u"WetSurfacePhysMaterial") = One(m, op, u"WetSurfacePhysicalMaterial");
                One(m, *now, u"DrySurfacePhysMaterial") = One(m, op, u"DrySurfacePhysicalMaterial");
                FireIf(m, op, 0);
                return;
            }
            return;
        }
    }

    // ---- What they run into ----

    void SlideMeets(ScriptMachine& m, EngineState& state, ScriptObject& slide, const SolidSide& mine, const SolidSide& other, std::span<const SolidTouch> touches)
    {
        ScriptObject* const mesh = As(m, mine.component, u"Engine.SkeletalMeshComponent");
        if (other.actor == mine.actor || !(Field<float>(m, slide, u"SlideDurationTime") > Field<float>(m, slide, u"DamageTestDelay")) || !mesh || !One(m, *mesh, u"PhysicsAsset"))
            return;
        const ScriptArray& setups = Field<ScriptArray>(m, *One(m, *mesh, u"PhysicsAsset"), u"BodySetup");
        if (mine.body < 0 || mine.body >= setups.count)
            return;
        const ScriptName bone = Field<ScriptName>(m, Needed(At(setups, mine.body)), u"BoneName");
        if (bone == ScriptName{})
            return;
        const ScriptArray &soft = Field<ScriptArray>(m, slide, u"IgnoredPhysicalMaterials"), &tough = Field<ScriptArray>(m, slide, u"IgnoredBones");
        const auto is_soft = [&](ScriptObject* one) {
            for (int32_t i = 0; i < soft.count; i++)
                if (At(soft, i) == one)
                    return true;
            return false;
        };
        bool ignored = false;
        for (int32_t i = 0; i < tough.count; i++)
            ignored |= reinterpret_cast<const ScriptName*>(tough.data)[i] == bone;
        const float limit = float(Cos(double(Field<float>(m, slide, u"IgnoreContactAngle")) * 0x1.1df46a2529d39p-6));
        const Matrix& slope = Field<Matrix>(m, slide, u"FloorMatrix");
        const Vector downhill = Row(slope, 0);

        ScriptObject* const all = One(m, *mesh, u"PhysicsAssetInstance");
        const ScriptArray* const bodies = all ? &Field<ScriptArray>(m, *all, u"Bodies") : nullptr;
        const int32_t root = all ? Field<int32_t>(m, *all, u"RootBodyIndex") : -1;
        const SolidWorld::Id first = root >= 0 && root < bodies->count && At(*bodies, root) ? BodyOf(m, state, At(*bodies, root)) : 0;
        const Vector v = first && !state.solid->world.IsStill(first) ? state.solid->world.VelocityOf(first) : Vector{};
        const float along = AlongYZX(downhill, v);

        const float slow = Field<float>(m, slide, u"MinimalImpactVelocity"), fast = Field<float>(m, slide, u"MaximalImpactVelocity");
        const int32_t little = Field<int32_t>(m, slide, u"MinimalImpactDamage"), much = Field<int32_t>(m, slide, u"MaximalImpactDamage");
        int32_t worst = 0;
        Vector place, push;
        for (const SolidTouch& one : touches)
        {
            const Vector& n = one.normal;
            if (MulAdd(n.x, one.speed[0].x, MulAdd(one.speed[0].z, n.z, one.speed[0].y * n.y)) > Field<float>(m, slide, u"GenSoundMinImpactVelocity"))
                if (ScriptObject* const known = KnownHere(m, state, one.matter[1]))
                {
                    constexpr uint8_t kBody = 3; // among the kinds of weapons
                    ScriptObject* cue = Inside(m, *known, u"m_Melee").Get<ScriptObject*>(u"m_Sound");
                    const ScriptArray& special = Field<ScriptArray>(m, *known, u"m_MeleeSpec");
                    for (int32_t i = 0; i < special.count; i++)
                        if (const Members kind = InList(m, *known, u"m_MeleeSpec", special, i); kind.Get<uint8_t>(u"m_ID") == kBody)
                        {
                            cue = kind.Get<ScriptObject*>(u"m_Sound");
                            break;
                        }
                    HearImpact(m, state, slide, cue, one.place);
                }
            if (!ignored)
                for (const auto& [flag, kind] : { std::pair{ u"bContactWithWetSurface", u"WetSurfacePhysMaterial" }, { u"bContactWithDrySurface", u"DrySurfacePhysMaterial" } })
                    if (ScriptObject* const matter = One(m, slide, kind); matter && (one.matter[0] == matter || one.matter[1] == matter))
                        Field<bool>(m, slide, flag) = true;
            if (!one.matter[0] || !one.matter[1] || is_soft(one.matter[0]) || is_soft(one.matter[1]) || one.matter[0] == one.matter[1] || !(std::fabs(n.z) < limit))
                continue;
            const float into = MulAdd(v.x, n.x, MulAdd(v.y, n.y, v.z * n.z)), hard = std::fabs(into);
            if (!(hard > slow) || !(fast > slow))
                continue;
            if (ignored) // only if it holds them up
            {
                const Vector rest{ v.x - n.x * into, v.y - n.y * into, v.z - n.z * into };
                const float part = double(along) > kLittle ? MulAdd(rest.x, downhill.x, MulAdd(rest.z, downhill.z, rest.y * downhill.y)) / along : 1.0f;
                if (part > 1.0f - Field<float>(m, slide, u"MaxSpeedReduction"))
                    continue;
            }
            const float reached = hard - fast >= 0.0f ? fast : hard;
            if (const int32_t damage = WholeNumber(MulAdd((reached - slow) / (fast - slow), float(much - little), float(little))); damage > worst)
                worst = damage, place = one.place, push = { n.x * into, n.y * into, n.z * into };
        }
        if (worst <= 0)
            return;
        ScriptObject* const hurt = As(m, mine.actor, u"SHGame.SHPawn");
        if (!hurt)
            return;
        ScriptObject& person = *hurt;
        Persons::HurtPerson(m, state, person, [&](const Members& news) {
            news.Get<ScriptObject*>(u"m_Instigator") = &person, news.Get<int32_t>(u"m_Damage") = worst;
            news.Get<ScriptObject*>(u"m_DamageType") = Persons::ClassObject(m, m.Program().Find(u"SHGame.SHDamageType_NoAnimReactionNoCamera"));
            news.Get<Vector>(u"m_Location") = place, news.Get<Vector>(u"m_Momentum") = push;
        });
        if (worst >= Field<int32_t>(m, person, u"Health"))
            HearInstead(m, state, One(m, slide, u"AudioComp_Dying"), nullptr);
    }
}
