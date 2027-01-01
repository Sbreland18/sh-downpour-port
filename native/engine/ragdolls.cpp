#include "ragdolls.h"

#include "bone_meshes.h"
#include "components.h"
#include "poses.h"
#include "solid_joints.h"

#include <initializer_list>
#include <optional>
#include <ranges>

namespace Native
{
    namespace
    {
        constexpr uint8_t kFalling = 2, kSolid = 10;

        bool Is(ScriptMachine& m, ScriptObject& o, const KnownWord& cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }
        ScriptObject* ObjectAt(const ScriptArray& list, int32_t i) { return i >= 0 && i < list.count ? reinterpret_cast<ScriptObject**>(list.data)[i] : nullptr; }
        ScriptObject* CharacterMesh(ScriptMachine& m, ScriptObject* mesh) { return mesh && Is(m, *mesh, u"SHGame.SHAnimSkelMeshComponent") ? mesh : nullptr; }

        // 82BAD348: the game leads all of its bodies
        bool AllLed(ScriptMachine& m, EngineState& state, ScriptObject* bones)
        {
            if (bones)
                for (const ScriptArray& list = Field<ScriptArray>(m, *bones, u"Bodies"); int32_t i : std::views::iota(0, list.count))
                    if (const SolidWorld::Id id = BodyOf(m, state, ObjectAt(list, i)); id && state.solid->world.IsFree(id))
                        return false;
            return true;
        }
        // The channel of the bodies of a character's mesh, and which others they meet
        void SetChannels(ScriptMachine& m, EngineState& state, ScriptObject& mesh, uint8_t is, std::initializer_list<const char16_t*> meets)
        {
            Field<uint8_t>(m, mesh, u"RBChannel") = is;
            const Members channels = Inside(m, mesh, u"RBCollideWithChannels");
            for (const auto& v : channels.Type().variables)
                *reinterpret_cast<bool*>(channels.Data() + v.offset) = false;
            for (const char16_t* one : meets)
                channels.Get<bool>(one) = true;
            RenewBodyKind(m, state, mesh);
        }
        void AsDoll(ScriptMachine& m, EngineState& state, ScriptObject& mesh) // function 740, 82BAFB88
        {
            SetChannels(m, state, mesh, 16, { u"Default", u"BlockingVolume", u"DeadPawn" });
            Field<bool>(m, mesh, u"bSyncActorLocationToRootRigidBody") = false;
            LoosenDoll(m, state, mesh);
            Field<bool>(m, mesh, u"bPhysicsAssetFixed") = AllLed(m, state, Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"));
        }
        void AsPerson(ScriptMachine& m, EngineState& state, ScriptObject& mesh) // function 744, 82BAFC28
        {
            SetChannels(m, state, mesh, 2, { u"Pawn" });
            Field<bool>(m, mesh, u"bPhysicsAssetFixed") = AllLed(m, state, Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"));
        }

        // The hips as the animation has them, in the world as it was when somebody fell down
        std::optional<Matrix> HipsInAnimation(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptName hips)
        {
            const int32_t bone = BoneNamed(state, Field<ScriptObject*>(m, mesh, u"SkeletalMesh"), hips);
            if (bone == -1)
                return {};
            return BoneInAnimation(m, state, mesh, bone) * Field<Matrix>(m, mesh, u"InitialLocalToWorld");
        }
    }

    ScriptObject* BodyOfBone(ScriptMachine& m, ScriptObject& mesh, ScriptName bone)
    {
        ScriptObject *const bones = Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"), *const asset = Field<ScriptObject*>(m, mesh, u"PhysicsAsset");
        if (!bones || !asset)
            return nullptr;
        const ScriptArray &bodies = Field<ScriptArray>(m, *bones, u"Bodies"), &setups = Field<ScriptArray>(m, *asset, u"BodySetup");
        if (bodies.count == setups.count)
            for (int32_t i = setups.count; i-- > 0;) // 8277A408
                if (ScriptObject* const one = ObjectAt(setups, i); one && Field<ScriptName>(m, *one, u"BoneName") == bone)
                    return ObjectAt(bodies, i);
        return nullptr;
    }

    void LeadFixed(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        if (ScriptObject* const bones = Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"))
            for (int32_t i = 0; i < Field<ScriptArray>(m, *bones, u"Bodies").count; i++)
                if (ScriptObject* const one = ObjectAt(Field<ScriptArray>(m, *bones, u"Bodies"), i); one && !Field<bool>(m, *one, u"bForceUnfixed"))
                    if (const SolidWorld::Id id = BodyOf(m, state, one); id && state.solid->world.IsFree(id))
                        state.solid->world.SetFree(id, false);
    }

    void LoosenDoll(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        if (!Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"))
            return;
        if (ScriptObject* const hips = BodyOfBone(m, mesh, m.NameFrom(u"Hips")))
            SpringBody(m, state, *hips, false, false, {});
        Field<bool>(m, mesh, u"bUpdateKinematicBonesFromAnimation") = Field<bool>(m, mesh, u"bUpdateJointsFromAnimation") = false;
        DriveJoints(m, state, mesh, false);
    }

    void SteerDoll(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool root)
    {
        Field<bool>(m, mesh, u"bUpdateKinematicBonesFromAnimation") = Field<bool>(m, mesh, u"bUpdateJointsFromAnimation") = true;
        if (!Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"))
            return;
        DriveJoints(m, state, mesh, true);
        const ScriptName name = m.NameFrom(u"Hips");
        ScriptObject* const hips = root ? BodyOfBone(m, mesh, name) : nullptr;
        if (!hips || BoneNamed(state, Field<ScriptObject*>(m, mesh, u"SkeletalMesh"), name) == -1)
            return;
        Field<Matrix>(m, mesh, u"InitialLocalToWorld") = Field<Matrix>(m, mesh, u"LocalToWorld");
        const Matrix place = *HipsInAnimation(m, state, mesh, name);
        Field<Matrix>(m, mesh, u"PreviousAnimBoneTransformation") = place;
        Field<bool>(m, *hips, u"bUseKinActorForBoneSpring") = true;
        SpringBody(m, state, *hips, true, true, place);
        constexpr float kSpring = 100.0f, kDamping = 10.0f;
        SetSpring(m, state, *hips, kSpring, kDamping, kSpring, kDamping);
        LeadSpring(m, state, *hips, place);
        Field<Matrix>(m, mesh, u"PreviousBoneSpringTarget") = place;
    }

    void FollowAnimation(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        const ScriptName name = m.NameFrom(u"Hips");
        ScriptObject* const hips = Field<bool>(m, mesh, u"bUpdateJointsFromAnimation") ? BodyOfBone(m, mesh, name) : nullptr;
        const std::optional<Matrix> now = hips ? HipsInAnimation(m, state, mesh, name) : std::nullopt;
        if (!now)
            return;
        Matrix &before = Field<Matrix>(m, mesh, u"PreviousAnimBoneTransformation"), &target = Field<Matrix>(m, mesh, u"PreviousBoneSpringTarget");
        target = *now * before.Inverse() * target;
        LeadSpring(m, state, *hips, target);
        before = *now;
    }

    bool FallAsDoll(ScriptMachine& m, EngineState& state, ScriptObject& pawn)
    {
        ScriptObject* const mesh = Field<ScriptObject*>(m, pawn, u"Mesh");
        ScriptObject*& meets = Field<ScriptObject*>(m, pawn, u"CollisionComponent");
        uint8_t& physics = Field<uint8_t>(m, pawn, u"Physics");
        if (Field<bool>(m, pawn, u"bDeleteMe") || !mesh || !Field<ScriptObject*>(m, *mesh, u"PhysicsAsset"))
            return false;
        if (physics != kSolid || mesh != meets)
        {
            if (Field<ScriptObject*>(m, *mesh, u"Owner") != &pawn)
                return false;
            if (physics == kSolid)
                SetPhysics(m, state, pawn, kFalling);
            Field<ScriptObject*>(m, pawn, u"PreRagdollCollisionComponent") = meets;
            meets = mesh;
            Field<float>(m, *mesh, u"PhysicsWeight") = 1.0f;
            GiveBoneBodies(m, state, *mesh, true);
            Vector velocity;
            if (ScriptObject* const base = Field<ScriptObject*>(m, pawn, u"Base"); base && !Field<bool>(m, *base, u"bStatic"))
            {
                velocity = Field<Vector>(m, *base, u"Velocity");
                const Vector &w = Field<Vector>(m, *base, u"AngularVelocity"), &from = Field<Vector>(m, *base, u"Location"), &at = Field<Vector>(m, pawn, u"Location");
                const Vector way{ at.x - from.x, at.y - from.y, at.z - from.z };
                velocity.x += MulSub(w.y, way.z, w.z * way.y), velocity.y += MulSub(w.z, way.x, w.x * way.z), velocity.z += MulSub(w.x, way.y, w.y * way.x);
            }
            SetPhysics(m, state, pawn, kSolid);
            if (Field<ScriptObject*>(m, *mesh, u"PhysicsAssetInstance"))
                HoldBones(m, state, *mesh, false);
            WakeBodies(m, state, *mesh);
            if (velocity.x != 0.0f || velocity.y != 0.0f || velocity.z != 0.0f)
                SetSpeed(m, state, *mesh, velocity, true);
        }
        if (Is(m, pawn, u"SHGame.SHPawn"))
            if (ScriptObject* const character = CharacterMesh(m, mesh))
                AsDoll(m, state, *character);
        return true;
    }

    bool EndDoll(ScriptMachine& m, EngineState& state, ScriptObject& pawn)
    {
        ScriptObject* const mesh = Field<ScriptObject*>(m, pawn, u"Mesh");
        ScriptObject *&meets = Field<ScriptObject*>(m, pawn, u"CollisionComponent"), *&before = Field<ScriptObject*>(m, pawn, u"PreRagdollCollisionComponent");
        if (Field<bool>(m, pawn, u"bDeleteMe") || !mesh || !Field<ScriptObject*>(m, *mesh, u"PhysicsAsset") || meets != mesh || Field<ScriptObject*>(m, *mesh, u"Owner") != &pawn)
            return false;
        const bool still_there = before && Field<bool>(m, *before, u"bAttached") && Field<ScriptObject*>(m, *before, u"Owner") == &pawn;
        meets = still_there ? before : Field<ScriptObject*>(m, pawn, u"CylinderComponent");
        before = nullptr;
        Field<float>(m, *mesh, u"PhysicsWeight") = 0.0f;
        const bool falls = Field<uint8_t>(m, pawn, u"Physics") == kSolid;
        if (!Is(m, pawn, u"SHGame.SHPawn"))
        {
            if (Field<bool>(m, *mesh, u"bHasPhysicsAssetInstance"))
                GiveBoneBodies(m, state, *mesh, false);
            Field<bool>(m, *mesh, u"bHasPhysicsAssetInstance") = false;
            if (falls)
                SetPhysics(m, state, pawn, kFalling);
            return true;
        }
        LeadFixed(m, state, *mesh);
        if (falls)
        {
            for (const char16_t* flag : { u"bCollideActors", u"bCollideWorld", u"bBlockActors" })
                Field<bool>(m, pawn, flag) = true;
            SetPhysics(m, state, pawn, kFalling);
        }
        if (ScriptObject* const character = CharacterMesh(m, Field<ScriptObject*>(m, pawn, u"Mesh")))
            AsPerson(m, state, *character);
        return true;
    }

    bool StartDoll(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool animated, bool root)
    {
        ScriptObject* const owner = Field<ScriptObject*>(m, mesh, u"Owner");
        if (!owner || !Is(m, *owner, u"Engine.Pawn"))
            return false;
        if (Field<uint8_t>(m, *owner, u"Physics") != kSolid)
            FallAsDoll(m, state, *owner);
        else if (float& weight = Field<float>(m, mesh, u"PhysicsWeight"); weight < 1.0f)
            LeadBones(m, state, mesh, true, true), weight = 1.0f;
        if (animated)
            SteerDoll(m, state, mesh, root);
        else
            LoosenDoll(m, state, mesh);
        return true;
    }

    void RegisterRagdolls(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.Pawn.InitRagdoll", [&state](NativeCall& call) { call.Return(FallAsDoll(call.machine, state, *call.self)); }); // 82597EA8
        machine.Register(u"Engine.Pawn.TermRagdoll", [&state](NativeCall& call) { call.Return(EndDoll(call.machine, state, *call.self)); });    // 82597EF0
        machine.Register(u"SHGame.SHAnimSkelMeshComponent.StartRagdoll", [&state](NativeCall& call) { call.Return(StartDoll(call.machine, state, *call.self, call.Get<bool>(0), call.Get<bool>(1))); }); // 82B400D8
        machine.Register(u"Engine.PhysicsAssetInstance.SetAngularDriveScale", [&state](NativeCall& call) { ScaleJoints(call.machine, state, *call.self, call.Get<float>(0), call.Get<float>(1), call.Get<float>(2)); }); // 8255B938
        machine.Register(u"Engine.RB_BodyInstance.EnableBoneSpring", [&state](NativeCall& call) { SpringBody(call.machine, state, *call.self, call.Get<bool>(0), call.Get<bool>(1), call.Get<Matrix>(2)); }); // 8255D4A8
        machine.Register(u"Engine.RB_BodyInstance.SetBoneSpringParams", [&state](NativeCall& call) { // 8255D5D8
            SetSpring(call.machine, state, *call.self, call.Get<float>(0), call.Get<float>(1), call.Get<float>(2), call.Get<float>(3));
        });
        machine.Register(u"Engine.RB_BodyInstance.SetBoneSpringTarget", [&state](NativeCall& call) { LeadSpring(call.machine, state, *call.self, call.Get<Matrix>(0)); }); // 8255D6F0
    }
}
