#include "solid_joints.h"

#include "bone_meshes.h"
#include "poses.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    namespace
    {
        constexpr float kNothing = 0x1.a36e2ep-14f, kUnits = 50.0f; // of a metre, in which the setups are
        constexpr double kRadians = 0x1.1df46a2529d39p-6;

        ScriptObject* ObjectAt(const ScriptArray& list, int32_t i) { return i >= 0 && i < list.count ? reinterpret_cast<ScriptObject**>(list.data)[i] : nullptr; }
        int32_t& Dummy(ScriptMachine& m, ScriptObject& instance, const char16_t* name) { return Inside(m, instance, name).Get<int32_t>(u"Dummy"); }
        Vector Cross(const Vector& a, const Vector& b) { return { MulSub(a.y, b.z, a.z * b.y), MulSub(a.z, b.x, a.x * b.z), MulSub(a.x, b.y, a.y * b.x) }; }

        // 8279C188: how one of the two sees the joint, without its place
        Matrix Axes(ScriptMachine& m, ScriptObject& setup, bool second)
        {
            const Vector &x = Field<Vector>(m, setup, second ? u"PriAxis2" : +u"PriAxis1"), &y = Field<Vector>(m, setup, second ? u"SecAxis2" : +u"SecAxis1"), z = Cross(x, y);
            Matrix r;
            r.m[0][0] = x.x, r.m[0][1] = x.y, r.m[0][2] = x.z;
            r.m[1][0] = y.x, r.m[1][1] = y.y, r.m[1][2] = y.z;
            r.m[2][0] = z.x, r.m[2][1] = z.y, r.m[2][2] = z.z;
            r.m[3][3] = 1.0f;
            return r;
        }

        SolidJoint FromSetup(ScriptMachine& m, ScriptObject& setup, float scale)
        {
            const auto flag = [&](const char16_t* name) { return Field<bool>(m, setup, name); };
            for (const char16_t* name : { u"bLinearLimitSoft", u"bLinearBreakable", u"bSwingLimitSoft", u"bAngularBreakable", u"bIsPulley" })
                if (flag(name))
                    throw NotWritten("a joint that is soft, breaks or goes over pulleys");
            const auto end = [&](const char16_t* place, const char16_t* along, const char16_t* side) {
                const Vector at = Field<Vector>(m, setup, place);
                const float by = scale * kUnits;
                return SolidJoint::End{ { at.x * by, at.y * by, at.z * by }, Field<Vector>(m, setup, along), Field<Vector>(m, setup, side) };
            };
            SolidJoint r;
            r.first = end(u"Pos1", u"PriAxis1", u"SecAxis1"), r.second = end(u"Pos2", u"PriAxis2", u"SecAxis2");
            if (flag(u"bIsFixed"))
            {
                r.way_along = r.way_side = r.way_other = r.twist = r.swing_side = r.swing_other = 0.0f;
                return r;
            }
            // Small angles are none
            constexpr float kLeast = 5.0f;
            const auto angle = [&](const char16_t* name) {
                const float degrees = Field<float>(m, setup, name);
                return degrees < kLeast ? 0.0f : float(degrees * kRadians);
            };
            if (flag(u"bTwistLimited")) // a soft end (a spring of TwistLimitStiffness behind the angle) is a hard one here: Jolt has soft ends for ways only, and a body that hangs just swings a little less far
                r.twist = angle(u"TwistLimitAngle");
            if (flag(u"bSwingLimited")) // the first is around the third axis
                r.swing_other = angle(u"Swing1LimitAngle"), r.swing_side = angle(u"Swing2LimitAngle");
            // One length for all three ways, the longest
            float most = 0.0f;
            std::optional<float>* const ways[] = { &r.way_along, &r.way_side, &r.way_other };
            const char16_t* const names[] = { u"LinearXSetup", u"LinearYSetup", u"LinearZSetup" };
            for (size_t i = 0; i < 3; i++)
                if (const Members way = Inside(m, setup, names[i]); way.Get<uint8_t>(u"bLimited"))
                {
                    const float size = way.Get<float>(u"LimitSize");
                    *ways[i] = double(size) < 0.1 ? 0.0f : 1.0f;
                    most = std::max(most, size);
                }
            for (std::optional<float>* const way : ways)
                if (*way && **way > 0.0f)
                    *way = most;
            return r;
        }

        ScriptObject* BonesOf(ScriptMachine& m, ScriptObject& joint)
        {
            ScriptObject* const mesh = Field<ScriptObject*>(m, joint, u"OwnerComponent");
            return mesh ? Field<ScriptObject*>(m, *mesh, u"PhysicsAssetInstance") : nullptr;
        }
        // 8279D8B0, 8279DC28 and the end of 8279C680
        void Drive(ScriptMachine& m, EngineState& state, ScriptObject& joint)
        {
            const SolidWorld::Id id = JointOf(state, joint);
            if (!id)
                return;
            const auto flag = [&](const char16_t* name) { return Field<bool>(m, joint, name); };
            for (const char16_t* name : { u"bLinearXPositionDrive", u"bLinearXVelocityDrive", u"bLinearYPositionDrive", u"bLinearYVelocityDrive", u"bLinearZPositionDrive", u"bLinearZVelocityDrive",
                     u"bSwingVelocityDrive", u"bTwistVelocityDrive" })
                if (flag(name))
                    throw NotWritten("a joint that moves by itself");
            ScriptObject* const bones = BonesOf(m, joint);
            const auto scaled = [&](const char16_t* name, const char16_t* by) { return bones ? Field<float>(m, joint, name) * Field<float>(m, *bones, by) : Field<float>(m, joint, name); };
            SolidDrive drive;
            drive.twist = flag(u"bTwistPositionDrive"), drive.swing = flag(u"bSwingPositionDrive");
            drive.spring = scaled(u"AngularDriveSpring", u"AngularSpringScale"), drive.damping = scaled(u"AngularDriveDamping", u"AngularDampingScale");
            drive.most = scaled(u"AngularDriveForceLimit", u"AngularForceLimitScale");
            state.solid->world.SetDrive(id, drive);
            state.solid->world.SetGoal(id, Field<Quaternion>(m, joint, u"AngularPositionTarget"));
        }

        SolidWorld::Id SpringOf(EngineState& state, const ScriptObject& instance)
        {
            const auto at = state.solid ? state.solid->springs.find(&instance) : decltype(state.solid->springs.end()){};
            if (!state.solid || at == state.solid->springs.end())
                return 0;
            return state.solid->world.AreJoined(at->second) ? at->second : 0;
        }
        void SetSpringDrive(ScriptMachine& m, EngineState& state, ScriptObject& instance)
        {
            const SolidWorld::Id id = SpringOf(state, instance);
            if (!id)
                return;
            SolidDrive drive;
            drive.twist = drive.swing = Field<bool>(m, instance, u"bEnableBoneSpringAngular"), drive.way = Field<bool>(m, instance, u"bEnableBoneSpringLinear");
            drive.spring = Field<float>(m, instance, u"BoneAngularSpring"), drive.damping = Field<float>(m, instance, u"BoneAngularDamping");
            drive.way_spring = Field<float>(m, instance, u"BoneLinearSpring"), drive.way_damping = Field<float>(m, instance, u"BoneLinearDamping");
            state.solid->world.SetDrive(id, drive);
        }
    }

    SolidWorld::Id JointOf(EngineState& state, const ScriptObject& instance)
    {
        if (!state.solid)
            return 0;
        const auto at = state.solid->joints.find(&instance);
        return at != state.solid->joints.end() && state.solid->world.AreJoined(at->second) ? at->second : 0;
    }

    void JoinBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        ScriptObject *const asset = Field<ScriptObject*>(m, mesh, u"PhysicsAsset"), *const bones = Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance");
        if (!asset || !bones)
            return;
        const ScriptArray &joints = Field<ScriptArray>(m, *bones, u"Constraints"), &setups = Field<ScriptArray>(m, *asset, u"ConstraintSetup");
        const ScriptArray &bodies = Field<ScriptArray>(m, *bones, u"Bodies"), &body_setups = Field<ScriptArray>(m, *asset, u"BodySetup");
        float scale = Field<float>(m, mesh, u"Scale") * Field<Vector>(m, mesh, u"Scale3D").x;
        if (ScriptObject* const owner = Field<ScriptObject*>(m, mesh, u"Owner"))
            scale = Field<float>(m, *owner, u"DrawScale") * Field<Vector>(m, *owner, u"DrawScale3D").x * scale;
        const auto body_of = [&](ScriptName bone) { // functions 524 of a mesh and 8277A408
            if (bone == ScriptName{})
                return Field<int32_t>(m, *bones, u"RootBodyIndex");
            for (int32_t i = 0; i < body_setups.count; i++)
                if (Field<ScriptName>(m, *ObjectAt(body_setups, i), u"BoneName") == bone)
                    return i;
            return -1;
        };
        for (int32_t i = 0; i < joints.count; i++)
        {
            ScriptObject *const one = ObjectAt(joints, i), *const setup = ObjectAt(setups, i);
            if (!one || !setup || !Dummy(m, *one, u"ConstraintData") || JointOf(state, *one))
                continue;
            const int32_t a = body_of(Field<ScriptName>(m, *setup, u"ConstraintBone1")), b = body_of(Field<ScriptName>(m, *setup, u"ConstraintBone2"));
            const SolidWorld::Id first = BodyOf(m, state, ObjectAt(bodies, a)), second = BodyOf(m, state, ObjectAt(bodies, b));
            if ((!first && !second) || first == second)
                continue;
            state.solid->joints[one] = state.solid->world.Join(first, second, FromSetup(m, *setup, scale));
            if (first && second) // what is joined does not push each other apart
                if (const auto family = state.solid->families.find(bones); family != state.solid->families.end())
                    state.solid->world.Ignore(family->second, uint32_t(a), uint32_t(b));
            Drive(m, state, *one);
        }
    }

    void DriveJoints(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool on)
    {
        ScriptObject* const bones = Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance");
        if (!bones)
            return;
        const ScriptArray& joints = Field<ScriptArray>(m, *bones, u"Constraints");
        for (int32_t i = 0; i < joints.count; i++)
            if (ScriptObject* const one = ObjectAt(joints, i))
            {
                Field<bool>(m, *one, u"bSwingPositionDrive") = Field<bool>(m, *one, u"bTwistPositionDrive") = on;
                Drive(m, state, *one);
            }
    }

    void ScaleJoints(ScriptMachine& m, EngineState& state, ScriptObject& bones, float spring, float damping, float most)
    {
        Field<float>(m, bones, u"AngularSpringScale") = spring, Field<float>(m, bones, u"AngularDampingScale") = damping, Field<float>(m, bones, u"AngularForceLimitScale") = most;
        const ScriptArray& joints = Field<ScriptArray>(m, bones, u"Constraints");
        for (int32_t i = 0; i < joints.count; i++)
            if (ScriptObject* const one = ObjectAt(joints, i))
                Drive(m, state, *one);
    }

    void LeadJoints(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        ScriptObject *const asset = Field<ScriptObject*>(m, mesh, u"PhysicsAsset"), *const bones = Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"), *const shape = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
        if (!asset || !bones || !shape)
            return;
        const Skeleton& skeleton = SkeletonOf(state, shape);
        const ScriptArray &joints = Field<ScriptArray>(m, *bones, u"Constraints"), &setups = Field<ScriptArray>(m, *asset, u"ConstraintSetup"), &atoms = Field<ScriptArray>(m, mesh, u"LocalAtoms");
        const auto place = [&](int32_t bone) {
            if (bone >= atoms.count)
                throw ScriptError("a mesh without places for all of its bones");
            const Members atom = InList(m, mesh, u"LocalAtoms", atoms, bone);
            return std::pair(ToMatrix(atom.Get<Quaternion>(u"Rotation"), atom.Get<Vector>(u"Translation"), atom.Get<float>(u"Scale")), atom.Get<float>(u"Scale"));
        };
        for (int32_t i = 0; i < joints.count; i++)
        {
            ScriptObject *const one = ObjectAt(joints, i), *const setup = ObjectAt(setups, i);
            if (!one || !setup)
                throw ScriptError("a joint without its setup");
            const int32_t bone = BoneNamed(state, shape, Field<ScriptName>(m, *setup, u"ConstraintBone1"));
            if (bone <= 0 || !(Field<bool>(m, *one, u"bSwingPositionDrive") || Field<bool>(m, *one, u"bTwistPositionDrive")))
                continue;
            const ScriptName holder = Field<ScriptName>(m, *setup, u"ConstraintBone2");
            Matrix way = place(bone).first;
            int32_t by = skeleton.parents.at(size_t(bone));
            bool found = skeleton.bones.at(size_t(by)) == holder;
            while (!found)
            {
                const auto [next, size] = place(by);
                if (size < 0.0001f || !(by = skeleton.parents.at(size_t(by)))) // 0 has been looked at only as the next one
                    break;
                way = way * next;
                found = skeleton.bones.at(size_t(by)) == holder;
            }
            if (!found)
                continue;
            way.m[3][0] = way.m[3][1] = way.m[3][2] = 0.0f;
            const Quaternion goal = ToQuaternion(Axes(m, *setup, false) * way * Axes(m, *setup, true).Inverse());
            Field<Quaternion>(m, *one, u"AngularPositionTarget") = goal; // 8279DB70
            if (const SolidWorld::Id id = JointOf(state, *one))
                state.solid->world.SetGoal(id, goal);
        }
    }

    void LeadSpring(ScriptMachine& m, EngineState& state, ScriptObject& instance, const Matrix& place)
    {
        const SolidWorld::Id id = SpringOf(state, instance);
        if (!id)
            return;
        const auto& a = place.m;
        const float size = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
        if (Dummy(m, instance, u"BoneSpringKinActor") && size < kNothing)
            return SpringBody(m, state, instance, false, false, place);
        if (Field<bool>(m, instance, u"bDisableOnOverextension") || Field<bool>(m, instance, u"bTeleportOnOverextension"))
            throw NotWritten("a spring that is stretched too far");
        Matrix turn = place;
        turn.NormalizeAxes();
        state.solid->world.SetGoal(id, ToQuaternion(turn), { a[3][0], a[3][1], a[3][2] });
    }

    void SetSpring(ScriptMachine& m, EngineState& state, ScriptObject& instance, float linear, float linear_damping, float angular, float angular_damping)
    {
        Field<float>(m, instance, u"BoneLinearSpring") = linear, Field<float>(m, instance, u"BoneLinearDamping") = linear_damping;
        Field<float>(m, instance, u"BoneAngularSpring") = angular, Field<float>(m, instance, u"BoneAngularDamping") = angular_damping;
        SetSpringDrive(m, state, instance);
    }

    void SpringBody(ScriptMachine& m, EngineState& state, ScriptObject& instance, bool linear, bool angular, const Matrix& place)
    {
        int32_t &spring = Dummy(m, instance, u"BoneSpring"), &holder = Dummy(m, instance, u"BoneSpringKinActor");
        const SolidWorld::Id body = BodyOf(m, state, &instance);
        bool begins = false;
        if (!linear && !angular)
        {
            if (const SolidWorld::Id id = SpringOf(state, instance))
                state.solid->world.Part(id);
            if (state.solid)
                state.solid->springs.erase(&instance);
            spring = holder = 0;
        }
        else if (body && !SpringOf(state, instance))
        {
            const bool led = Field<bool>(m, instance, u"bUseKinActorForBoneSpring");
            if (!led && Field<bool>(m, instance, u"bMakeSpringToBaseCollisionComponent"))
                throw NotWritten("a spring to what somebody stands on");
            // Everything is free but for the spring; the original holds the other end with a body that the game leads, if it is told to
            state.solid->springs[&instance] = state.solid->world.Join(body, 0, { { {}, { 1, 0, 0 }, { 0, 1, 0 } }, { {}, { 1, 0, 0 }, { 0, 1, 0 } }, {}, {}, {}, {}, {}, {} });
            spring = 1;
            holder = led;
            begins = true;
        }
        Field<bool>(m, instance, u"bEnableBoneSpringLinear") = linear, Field<bool>(m, instance, u"bEnableBoneSpringAngular") = angular;
        SetSpringDrive(m, state, instance);
        if (begins)
            LeadSpring(m, state, instance, place);
    }
}
