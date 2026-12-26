#include "ik_skeletons.h"

#include "poses.h"
#include "sequences.h"

#include <algorithm>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr double kTiny = 0x1.5798ee2308c3ap-27;

        std::vector<ScriptObject*> All(ScriptMachine& m, ScriptObject& o, const char16_t* list) // as they are now
        {
            const ScriptArray& a = Field<ScriptArray>(m, o, list);
            auto* const first = reinterpret_cast<ScriptObject* const*>(a.data);
            return { first, first + a.count };
        }
        ScriptObject*& Parent(ScriptMachine& m, ScriptObject& bone) { return Field<ScriptObject*>(m, bone, u"Parent"); }

        // 82AA60A8: where a bone is; it is worked out from its parent when its last corner says 0.
        Matrix& PlaceOf(ScriptMachine& m, ScriptObject& bone)
        {
            Matrix& place = Field<Matrix>(m, bone, u"WorldMatrix");
            if (place.m[3][3] < kTiny)
            {
                const Matrix& frame = Field<Matrix>(m, bone, u"FrameMatrix");
                place = Parent(m, bone) ? frame * PlaceOf(m, *Parent(m, bone)) : frame;
            }
            return place;
        }
        void Forget(ScriptMachine& m, ScriptObject& bone) // 82AA6338: that of all below it
        {
            for (ScriptObject* child : All(m, bone, u"Children"))
                if (float& known = Field<Matrix>(m, *child, u"WorldMatrix").m[3][3]; !(known < kTiny))
                    known = 0.0f, Forget(m, *child);
        }
        void PlaceInParent(ScriptMachine& m, ScriptObject& bone)
        {
            ScriptObject* const parent = Parent(m, bone);
            const Matrix& place = Field<Matrix>(m, bone, u"WorldMatrix");
            Field<Matrix>(m, bone, u"FrameMatrix") = parent ? place * PlaceOf(m, *parent).Inverse() : place; // 82AA61F8
        }

        void StartBone(ScriptMachine& m, const EngineState& state, ScriptObject& skeleton, ScriptObject& bone, ScriptObject& mesh) // 82AA63B8
        {
            int32_t& index = Field<int32_t>(m, bone, u"MeshBoneIdx");
            Matrix& place = Field<Matrix>(m, bone, u"WorldMatrix");
            index = -1;
            place = {};
            for (size_t i = 0; i < 4; i++)
                place.m[i][i] = 1.0f;
            PlaceInParent(m, bone);
            Parent(m, bone) = nullptr;
            ResizeArray(ElementOf(m, bone, u"Children"), Field<ScriptArray>(m, bone, u"Children"), 0);

            ScriptObject* const model = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
            const ScriptName name = Field<ScriptName>(m, bone, u"MeshBoneName");
            if (name == ScriptName{} || (index = BoneNamed(state, model, name)) == -1)
                return;
            const Skeleton& bones = SkeletonOf(state, model);
            // The nearest bone above it that is in this skeleton too
            const std::vector<ScriptObject*> others = All(m, skeleton, u"Bones");
            for (int32_t above = index == 0 ? 0 : bones.parents[size_t(index)]; above != 0 && !Parent(m, bone); above = bones.parents[size_t(above)])
                for (ScriptObject* other : others)
                    if (Field<int32_t>(m, *other, u"MeshBoneIdx") == above)
                    {
                        const std::vector<ScriptObject*> children = All(m, *other, u"Children"); // 82AA5F88
                        if (std::find(children.begin(), children.end(), &bone) == children.end())
                            Append(m, *other, u"Children", &bone);
                        Parent(m, bone) = other;
                        break;
                    }

            const Matrix& own = Field<Matrix>(m, bone, u"TransformToMeshBone");
            const ScriptArray& pose = Field<ScriptArray>(m, mesh, u"SpaceBases");
            if (index < pose.count)
            {
                const BoneAtom& at = reinterpret_cast<const BoneAtom*>(pose.data)[index];
                place = own * (ToMatrix(at.turn, at.place, at.scale) * Field<Matrix>(m, mesh, u"LocalToWorld"));
                PlaceInParent(m, bone);
            }
            else // as the mesh rests
            {
                const BoneAtom& rest = bones.rest[size_t(index)];
                Field<Matrix>(m, bone, u"FrameMatrix") = own * Matrix::FromRotationAndOrigin(ToMatrix(rest.turn).ToRotator(), rest.place);
                place.m[3][3] = 0.0f;
                Forget(m, bone);
            }
        }

        ScriptObject* BoneOf(ScriptMachine& m, ScriptObject& skeleton, ScriptName name) // 82AA8138
        {
            if (name != ScriptName{})
                for (ScriptObject* bone : All(m, skeleton, u"Bones"))
                    if (Field<ScriptName>(m, *bone, u"MeshBoneName") == name)
                        return bone;
            return nullptr;
        }

        void StartTask(ScriptMachine& m, ScriptObject& skeleton, ScriptObject& task) // its function 284
        {
            Field<ScriptObject*>(m, task, u"Skeleton") = &skeleton;
            if (Is(m, task, u"OurGameAnim.IKTaskRotation")) // 82AAD948
                throw NotWritten("a skeleton with a task that turns a bone");
            if (!Is(m, task, u"OurGameAnim.IKTaskPosition"))
                return;
            ScriptObject*& bone = Field<ScriptObject*>(m, task, u"Bone"); // 82AAD0E8
            bone = BoneOf(m, skeleton, Field<ScriptName>(m, task, u"BoneName"));
            if (!bone)
            {
                Field<bool>(m, task, u"bEnabled") = false;
                return;
            }
            const Matrix& place = PlaceOf(m, *bone);
            const Vector& at = Field<Vector>(m, task, u"RelativeLocation");
            const auto along = [&](size_t k) { return MulAdd(place.m[2][k], at.z, MulAdd(place.m[0][k], at.x, place.m[1][k] * at.y)) + place.m[3][k]; };
            // For x the products are added in another order.
            Field<Vector>(m, task, u"GoalLocation") = { MulAdd(place.m[0][0], at.x, MulAdd(place.m[1][0], at.y, place.m[2][0] * at.z)) + place.m[3][0], along(1), along(2) };
        }

        bool Moves(ScriptMachine& m, ScriptObject& task, const ScriptObject* bone) // function 292: whether a turn of the bone moves what the task is about
        {
            if (Is(m, task, u"OurGameAnim.IKTaskBalance"))
                return true;
            if (!Is(m, task, u"OurGameAnim.IKTaskPosition"))
                return false;
            for (ScriptObject* o = Field<ScriptObject*>(m, task, u"Bone"); o; o = Parent(m, *o)) // 82AAD2C8
                if (o == bone)
                    return true;
            return false;
        }
    }

    void StartSkeleton(ScriptMachine& m, const EngineState& state, ScriptObject& skeleton, ScriptObject& mesh)
    {
        if (!Field<ScriptObject*>(m, mesh, u"SkeletalMesh"))
            return;
        const std::vector<ScriptObject*> bones = All(m, skeleton, u"Bones"), tasks = All(m, skeleton, u"Tasks");
        for (ScriptObject* bone : bones)
        {
            Field<ScriptObject*>(m, *bone, u"Skeleton") = &skeleton;
            StartBone(m, state, skeleton, *bone, mesh);
        }
        for (size_t i = 0; i < tasks.size(); i++)
            if (tasks[i])
            {
                Field<int32_t>(m, *tasks[i], u"Index") = int32_t(i);
                Field<int32_t>(m, *tasks[i], u"IdMask") = i < 32 ? int32_t(1u << i) : 0;
                StartTask(m, skeleton, *tasks[i]);
            }
        for (ScriptObject* bone : bones)
        {
            int32_t& mask = Field<int32_t>(m, *bone, u"TaskMask"); // 82AA6A90
            mask = 0;
            for (ScriptObject* task : tasks)
                if (task && Moves(m, *task, bone))
                    mask |= Field<int32_t>(m, *task, u"IdMask");
            if (Field<ScriptArray>(m, *bone, u"Limits").count) // 82AA6B40
                throw NotWritten("a skeleton with limits for its bones");
        }
        // 82AA9880. Its workspace, which scripts cannot see, is made when it is needed.
        if (ScriptObject* solver = Field<ScriptObject*>(m, skeleton, u"Solver"); solver && Is(m, *solver, u"OurGameAnim.IKSolverAnal") && !Field<bool>(m, *solver, u"bInitialized"))
        {
            Field<bool>(m, *solver, u"bInitialized") = true;
            Field<int32_t>(m, *solver, u"LDof") = Field<int32_t>(m, *solver, u"RDof") = 0;
            Field<float>(m, *solver, u"VecF") = 0.0f;
        }
    }
}
