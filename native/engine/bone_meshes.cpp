#include "bone_meshes.h"

#include "animation_poses.h"
#include "cloths.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "animation_turns.h"
#include "animations.h"
#include "character_parts.h"
#include "character_states.h"
#include "components.h"
#include "face_meshes.h"
#include "light_environments.h"
#include "mesh_places.h"
#include "poses.h"
#include "ragdolls.h"
#include "root_motion.h"
#include "solid_joints.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "teleport.h"
#include "tree_copies.h"
#include "weapon_animations.h"
#include "world_checks.h"

#include <algorithm>
#include <cstring>

namespace Native
{
    namespace
    {
        bool Is(ScriptMachine& m, ScriptObject& o, const KnownWord& cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }
        ScriptObject* MeshOf(ScriptMachine& m, ScriptObject& c) { return m.Use(Field<ScriptObject*>(m, c, u"SkeletalMesh")); }
        void Resize(ScriptMachine& m, ScriptObject& o, const char16_t* list, size_t count) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), int32_t(count)); }

        // 82464488
        Matrix OfPart(const Members& part, bool given)
        {
            Vector scale = part.Get<Vector>(u"RelativeScale");
            if (!given && scale == Vector{})
                scale = { 1, 1, 1 };
            return ScaledPlace(scale, part.Get<Rotator>(u"RelativeRotation"), part.Get<Vector>(u"RelativeLocation"));
        }
        Matrix OfBone(ScriptMachine& m, ScriptObject& c, int32_t bone)
        {
            const Members atom = InList(m, c, u"SpaceBases", Field<ScriptArray>(m, c, u"SpaceBases"), bone);
            return ToMatrix(atom.Get<Quaternion>(u"Rotation"), atom.Get<Vector>(u"Translation"), atom.Get<float>(u"Scale"));
        }
        int32_t PartOf(ScriptMachine& m, ScriptObject& c, const ScriptObject& part)
        {
            const ScriptArray& parts = Field<ScriptArray>(m, c, u"Attachments");
            for (int32_t i = 0; i < parts.count; i++)
                if (InList(m, c, u"Attachments", parts, i).Get<ScriptObject*>(u"Component") == &part)
                    return i;
            return -1;
        }
        void Hangs(ScriptMachine& m, ScriptObject& part, ScriptObject* on)
        {
            if (Is(m, part, u"Engine.SkeletalMeshComponent"))
                Field<ScriptObject*>(m, part, u"AttachedToSkelComponent") = on;
        }
        void Show(ScriptMachine& m, ScriptObject& c) // 82709D28
        {
            if (Field<bool>(m, c, u"bOverrideAttachmentOwnerVisibility"))
                throw NotWritten("who sees what hangs on a mesh");
        }

        // 82709680. `part` is one of the script's AttachComponent
        void Hang(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject& part, ScriptName bone, const Vector& place, const Rotator& turn, const Vector& scale)
        {
            if (c.pending_kill)
                return;
            DetachFromAny(m, state, part);
            if (Field<ScriptObject*>(m, c, u"ParentAnimComponent"))
                return;
            ScriptArray& parts = Field<ScriptArray>(m, c, u"Attachments");
            ResizeArray(ElementOf(m, c, u"Attachments"), parts, parts.count + 1);
            const Members one = InList(m, c, u"Attachments", parts, parts.count - 1);
            one.Get<ScriptObject*>(u"Component") = &part;
            one.Get<ScriptName>(u"BoneName") = bone;
            one.Get<Vector>(u"RelativeLocation") = place;
            one.Get<Rotator>(u"RelativeRotation") = turn;
            one.Get<Vector>(u"RelativeScale") = scale;
            Hangs(m, part, &c);
            if (!Field<bool>(m, c, u"bAttached"))
                return;
            const int32_t at = MeshOf(m, c) ? BoneNamed(state, MeshOf(m, c), bone) : -1;
            if (at < 0 || at >= Field<ScriptArray>(m, c, u"SpaceBases").count)
                return;
            const Matrix to = OfPart(one, true) * OfBone(m, c, at) * Field<Matrix>(m, c, u"LocalToWorld");
            Show(m, c);
            AttachComponent(m, state, part, Field<ScriptObject*>(m, c, u"Owner"), to);
        }

        // 82708E08; whether it is another one than before
        bool ChooseDetail(ScriptMachine& m, const EngineState& state, ScriptObject& c)
        {
            const int32_t last = int32_t(SkeletonOf(state, MeshOf(m, c)).details.size()) - 1;
            const int32_t forced = Field<int32_t>(m, c, u"ForcedLodModel"), least = Field<int32_t>(m, c, u"MinLodModel");
            const bool drawn = Field<uint32_t>(m, c, u"MeshObject") != 0;
            const EngineState::Seen seen = drawn && state.seen ? state.seen(c) : EngineState::Seen{};
            int32_t& now = Field<int32_t>(m, c, u"PredictedLODLevel");
            now = forced > 0 ? std::min(forced - 1, last) : drawn ? seen.detail < 0 ? 0 : std::min(seen.detail, last) : last;
            if (least > 0 && least <= last)
                now = now < least ? least : std::min(now, last);
            int32_t& before = Field<int32_t>(m, c, u"OldPredictedLODLevel");
            const bool changed = before != now;
            if (changed)
                Field<int32_t>(m, c, u"bRequiredBonesUpToDate") = 0;
            before = now;
            if (drawn)
                Field<float>(m, c, u"MaxDistanceFactor") = seen.size, BlendCloth(m, c);
            return changed;
        }

        // Function 324 of a node: 824EA070, 824EA0D8. Those that count for something begin now, if they have not yet.
        void Begin(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject& node)
        {
            BeginNode(m, state, node);
            if (!Is(m, node, u"Engine.AnimNodeBlendBase"))
                return;
            const ScriptArray& children = Field<ScriptArray>(m, node, u"Children");
            for (int32_t i = 0; i < children.count; i++)
                if (const Members one = InList(m, node, u"Children", children, i); one.Get<float>(u"Weight") > 0x1.4f8b58p-17f)
                    if (ScriptObject* child = one.Get<ScriptObject*>(u"Anim"); child && Field<int32_t>(m, *child, u"SearchTag") != state.search)
                        Begin(m, state, c, *child);
        }
    }

    void PoseAtOnce(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        if (!Field<bool>(m, c, u"bAttached"))
            return;
        const float last = std::exchange(Field<float>(m, c, u"LastRenderTime"), Field<float>(m, *Steps::WorldInfo(state), u"TimeSeconds"));
        ChooseDetail(m, state, c);
        PoseMesh(m, state, c, 0.0f);
        if (Field<bool>(m, c, u"bAttached"))
            MoveComponent(m, state, c);
        Field<float>(m, c, u"LastRenderTime") = last;
    }

    void PrepareDetails(ScriptMachine& m, const EngineState& state, ScriptObject& c)
    {
        ScriptObject* mesh = MeshOf(m, c);
        if (!mesh)
            return;
        const auto& details = SkeletonOf(state, mesh).details;
        ScriptArray& infos = Field<ScriptArray>(m, c, u"LODInfo");
        const auto info = [&](size_t i) { return InList(m, c, u"LODInfo", infos, int32_t(i)); };
        if (size_t(infos.count) != details.size())
        {
            Resize(m, c, u"LODInfo", 0), Resize(m, c, u"LODInfo", details.size());
            for (size_t i = 0; i < details.size(); i++)
                info(i).Get<int32_t>(u"InstanceWeightIdx") = -1;
        }
        for (size_t i = 0; i < details.size(); i++)
            if (!details[i].of_weights.empty())
                info(i).Get<int32_t>(u"InstanceWeightIdx") = 0, info(i).Get<uint8_t>(u"InstanceWeightUsage") = details[i].whole_weights;
    }

    void MatchParentBones(ScriptMachine& m, const EngineState& state, ScriptObject& c)
    {
        Resize(m, c, u"ParentBoneMap", 0);
        ScriptObject *mesh = MeshOf(m, c), *parent = Field<ScriptObject*>(m, c, u"ParentAnimComponent");
        if (ScriptObject* above = mesh && parent ? MeshOf(m, *parent) : nullptr)
        {
            const auto& bones = SkeletonOf(state, mesh).bones;
            Resize(m, c, u"ParentBoneMap", bones.size());
            int32_t* map = reinterpret_cast<int32_t*>(Field<ScriptArray>(m, c, u"ParentBoneMap").data);
            for (size_t i = 0; i < bones.size(); i++)
                map[i] = above == mesh ? int32_t(i) : BoneNamed(state, above, bones[i]);
        }
    }

    void WakeMesh(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        WearFace(m, state, c);
        Field<uint32_t>(m, c, u"MeshObject") = IsDrawn(m, state, c); // the original keeps the renderer's copy here
        if (ScriptObject* own = Field<ScriptObject*>(m, c, u"AnimTreeTemplate"); own && !state.before_play && !Field<ScriptObject*>(m, c, u"Animations"))
            GiveTree(m, state, c, own);
        else
            StartTree(m, state, c, false);
        Field<int32_t>(m, c, u"bRequiredBonesUpToDate") = 0;
        Field<bool>(m, c, u"bUpdatedFixedClothVerts") = false;
        MatchParentBones(m, state, c);
        ChooseDetail(m, state, c);
        PoseMesh(m, state, c, 0.0f);
        if (Field<uint32_t>(m, c, u"MeshObject")) // 82716CE0
        {
            const bool own_weights = Field<ScriptArray>(m, c, u"InstanceVertexWeightBones").count > 0;
            const ScriptArray& infos = Field<ScriptArray>(m, c, u"LODInfo");
            for (int32_t i = 0; i < infos.count; i++)
                if (const Members one = InList(m, c, u"LODInfo", infos, i); own_weights || one.Get<bool>(u"bAlwaysUseInstanceWeights"))
                    one.Get<bool>(u"bNeedsInstanceWeightUpdate") = false;
        }
        Field<bool>(m, c, u"bForceMeshObjectUpdate") = true;
        MoveComponent(m, state, c);
        Field<bool>(m, c, u"bForceMeshObjectUpdate") = false;
        if (Is(m, c, u"SHGame.SHAnimSkelMeshComponent"))
            PlaceSockets(m, state, c);
    }

    void PlaceSockets(ScriptMachine& m, const EngineState& state, ScriptObject& c)
    {
        if (!state.playing || Field<bool>(m, c, u"SocketsDataInitialized"))
            return;
        ScriptObject* const mesh = MeshOf(m, c);
        if (!mesh)
            throw ScriptError("sockets of no mesh");
        Resize(m, c, u"SocketsData", size_t(Field<ScriptArray>(m, c, u"SocketsData").count + Field<ScriptArray>(m, *mesh, u"Sockets").count));
        Field<bool>(m, c, u"SocketsDataInitialized") = true;
    }

    namespace
    {
        std::vector<BoneAtom> Atoms(ScriptMachine& m, ScriptObject& o, const char16_t* name)
        {
            const ScriptArray& list = Field<ScriptArray>(m, o, name);
            std::vector<BoneAtom> all;
            for (int32_t i = 0; i < list.count; i++)
            {
                const Members one = InList(m, o, name, list, i);
                all.push_back({ one.Get<Quaternion>(u"Rotation"), one.Get<Vector>(u"Translation"), one.Get<float>(u"Scale") });
            }
            return all;
        }
        void PutAtom(ScriptMachine& m, ScriptObject& o, const char16_t* name, int32_t i, const BoneAtom& atom)
        {
            const ScriptArray& list = Field<ScriptArray>(m, o, name);
            if (i < 0 || i >= list.count)
                throw ScriptError("a bone that a mesh has no place for");
            const Members one = InList(m, o, name, list, i);
            one.Get<Quaternion>(u"Rotation") = atom.turn, one.Get<Vector>(u"Translation") = atom.place, one.Get<float>(u"Scale") = atom.scale;
        }
        // The place and turn of a mesh in its component
        Matrix OwnPlace(ScriptMachine& m, ScriptObject& c, ScriptObject& mesh)
        {
            const Matrix place = Matrix::FromRotationAndOrigin({}, Field<int32_t>(m, c, u"bForceRawOffset") ? Vector{} : Field<Vector>(m, mesh, u"Origin"));
            return place * Matrix::FromRotationAndOrigin(Field<Rotator>(m, mesh, u"RotOrigin"), {});
        }
        // The pose that a tree of animations keeps
        void KeepPose(ScriptMachine& m, const EngineState& state, ScriptObject& tree, ScriptObject* before, ScriptObject* mesh, bool keeps)
        {
            const std::vector<BoneAtom> old = Atoms(m, tree, u"SavedPose");
            const size_t bones = before ? SkeletonOf(state, before).bones.size() : 0;
            if (!keeps || !mesh || old.size() != bones)
            {
                Resize(m, tree, u"SavedPose", 0);
                Field<bool>(m, tree, u"bUseSavedPose") = false;
                return;
            }
            const Skeleton& skeleton = SkeletonOf(state, mesh);
            Resize(m, tree, u"SavedPose", skeleton.bones.size()); // all of them are set below
            for (size_t i = 0; i < skeleton.bones.size(); i++)
            {
                const int32_t was = before ? BoneNamed(state, before, skeleton.bones[i]) : -1;
                PutAtom(m, tree, u"SavedPose", int32_t(i), was >= 0 ? old.at(size_t(was)) : skeleton.rest.at(i));
            }
        }
    }

    void ChangeBoneMesh(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject* to, bool keeps)
    {
        ScriptObject* const before = MeshOf(m, c);
        if (to == before)
            return;
        std::vector<BoneAtom> pose;
        if (keeps && before)
            pose = Atoms(m, c, u"SpaceBases");
        TakeFaceOff(m, state, c);
        const Matrix was = before ? OwnPlace(m, c, *before) : Matrix::FromRotationAndOrigin({}, {});
        Field<bool>(m, c, u"bAnimTreeInitialised") = false;
        WhileOutOfWorld(m, state, c, [&] {
            Field<ScriptObject*>(m, c, u"SkeletalMesh") = to;
            Resize(m, c, u"SpaceBases", 0);
            if (ScriptObject* const root = Field<ScriptObject*>(m, c, u"Animations"); root && Is(m, *root, u"Engine.AnimTree")) // function 376
                KeepPose(m, state, *root, before, to, keeps);
            Matrix& place = Field<Matrix>(m, c, u"LocalToWorld");
            place = was.Inverse() * place;
            if (to)
                place = OwnPlace(m, c, *to) * place;
            MatchParentBones(m, state, c);
            Field<int32_t>(m, c, u"bRequiredBonesUpToDate") = 0;
        });
        if (!pose.empty() && Field<ScriptArray>(m, c, u"SpaceBases").count > 0)
        {
            const auto& bones = SkeletonOf(state, before).bones;
            for (size_t i = 0; i < bones.size(); i++)
                if (const int32_t now = BoneNamed(state, MeshOf(m, c), bones[i]); now >= 0)
                    PutAtom(m, c, u"SpaceBases", now, i < pose.size() ? pose[i] : throw ScriptError("a bone without its pose"));
        }
        // 82711758, the map of a face's shapes, is nothing that a script can see.
        PrepareDetails(m, state, c);
    }

    namespace
    {
        void TickAnyMesh(ScriptMachine& m, EngineState& state, ScriptObject& c, float seconds) // 82709100
        {
            ScriptObject *const owner = Field<ScriptObject*>(m, c, u"Owner"), &world = *Steps::WorldInfo(state);
            const auto is = [&](const char16_t* flag) { return Field<bool>(m, c, flag); };
            const auto has = [&](const char16_t* number) { return Field<int32_t>(m, c, number) != 0; };
            seconds = (owner ? Field<float>(m, *owner, u"CustomTimeDilation") : 1.0f) * seconds;
            const bool seen = Field<bool>(m, c, u"bRecentlyRendered") = Field<float>(m, c, u"LastRenderTime") > Field<float>(m, world, u"TimeSeconds") - 1.0f;
            const bool attached = is(u"bAttached");
            if (attached && Field<ScriptObject*>(m, c, u"Animations") && Field<bool>(m, world, u"bBegunPlay") && !is(u"bNoSkeletonUpdate"))
            {
                if (seen || is(u"bTickAnimNodesWhenNotRendered"))
                    TickTree(m, state, c, seconds);
                TickControls(m, c, seconds);
            }
            if (Field<uint32_t>(m, c, u"SoftBodySim"))
                throw NotWritten("soft bodies");
            TickCloth(m, state, c, seconds);
            ScriptObject* const solid = Field<ScriptObject*>(m, c, u"PhysicsAssetInstance");
            const bool leads = !has(u"bUseSingleBodyPhysics") && solid && is(u"bUpdateKinematicBonesFromAnimation") && !is(u"bNotUpdatingKinematicDueToDistance");
            Matrix parent;
            const bool moves = is(u"bNeedsUpdateTransform") && owner;
            if (moves)
            {
                ScriptObject* const on = Field<ScriptObject*>(m, c, u"AttachedToSkelComponent");
                parent = on ? PlaceOnMesh(m, state, *on, c) : ActorToWorld(m, *owner);
                PutInPlace(m, state, c);
            }
            const bool changed = ChooseDetail(m, state, c);
            constexpr uint8_t kSolid = 10;
            int32_t& asleep = Field<int32_t>(m, c, u"FramesPhysicsAsleep");
            asleep = owner && Field<uint8_t>(m, *owner, u"Physics") == kSolid && (Field<ScriptObject*>(m, c, u"BodyInstance") || solid) && !IsAwake(m, state, c) ? asleep + 1 : 0;
            if (Field<uint32_t>(m, c, u"MeshObject")) // 82716CE0
            {
                const ScriptArray& infos = Field<ScriptArray>(m, c, u"LODInfo");
                for (int32_t i = 0; i < infos.count; i++)
                    InList(m, c, u"LODInfo", infos, i).Get<bool>(u"bNeedsInstanceWeightUpdate") = false;
            }
            const bool rests = has(u"bForceRefpose") && has(u"bOldForceRefPose");
            if (changed || ((seen || is(u"bUpdateSkelWhenNotRendered")) && !rests))
            {
                if (!Field<ScriptObject*>(m, c, u"ParentAnimComponent") && !is(u"bNoSkeletonUpdate"))
                    PoseMesh(m, state, c, seconds, !has(u"bDisableFaceFxTick"));
                if (is(u"bForceUpdateAttachmentsInTick"))
                {
                    if (moves)
                        PlaceComponent(m, state, c, parent);
                    else if (is(u"bAttached"))
                        MoveComponent(m, state, c);
                    RenewParts(m, state, c);
                }
                else
                    MarkComponent(m, state, c, Change::Place);
            }
            Field<int32_t>(m, c, u"bOldForceRefPose") = Field<int32_t>(m, c, u"bForceRefpose");
            if (leads)
                LeadBones(m, state, c, false, false);
            HoldCloth(m, state, c);
        }

        void TickAnimatedMesh(ScriptMachine& m, EngineState& state, ScriptObject& c, float seconds, bool alone) // 82A97980, and 82A97BE0 for one that is not `alone`
        {
            if (alone)
                TickStates(m, state, c, seconds);
            if (Field<bool>(m, c, u"bStopAnimate") == alone)
                return;
            Inside(m, c, u"RootMotionDelta").Get<Vector>(u"Translation") = {};
            TickAnyMesh(m, state, c, seconds);
            StatesMove(m, state, c, seconds);
        }
    }

    void BeginNode(ScriptMachine& m, const EngineState& state, ScriptObject& node)
    {
        ScriptObject* const mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
        if (!mesh)
            throw ScriptError("a node without a mesh begins");
        if (int32_t& tag = Field<int32_t>(m, node, u"NodeInitTag"); tag != Field<int32_t>(m, *mesh, u"InitTag"))
        {
            tag = Field<int32_t>(m, *mesh, u"InitTag");
            BeginAnyNode(m, state, node);
        }
        Field<int32_t>(m, node, u"SearchTag") = state.search;
    }

    void BeginAnyNode(ScriptMachine& m, const EngineState& state, ScriptObject& node)
    {
        if (Is(m, node, u"Engine.AnimNodeAimOffset") || Is(m, node, u"Engine.AnimNodeSequenceBlendBase")) // 824F3338, 824E8570
            throw NotWritten("the beginning of a node with aiming or several animations");
        if (Is(m, node, u"Engine.AnimNodeSequence")) // 824E4550
            SetSequence(m, state, node, Field<ScriptName>(m, node, u"AnimSeqName"));
    }

    void TickMesh(ScriptMachine& m, EngineState& state, ScriptObject& c, float seconds)
    {
        if (!Is(m, c, u"OurGameAnim.AnimSkelMeshComponent"))
            return TickAnyMesh(m, state, c, seconds);
        if (!Is(m, c, u"SHGame.SHAnimSkelMeshComponent"))
            return TickAnimatedMesh(m, state, c, seconds, true);
        // 82BADBA8
        if (float& forced = Field<float>(m, c, u"ForcedDeltaTime"); forced > 0.0f)
            seconds = forced, forced = 0.0f;
        seconds = Field<float>(m, c, u"AnimRateScale") * seconds;
        ScriptObject* const owner = Field<ScriptObject*>(m, c, u"Owner");
        const bool body = owner && Is(m, *owner, u"Engine.Pawn") && Field<ScriptObject*>(m, *owner, u"Mesh") == &c;
        if (body)
        {
            SetStyle(m, state, c, Field<ScriptObject*>(m, c, u"WantedLocomotionStyle"));
            if (bool& waits = Field<bool>(m, c, u"bRequestedWeaponName"); waits)
            {
                const ScriptName wanted = Field<ScriptName>(m, c, u"RequestedWeaponName");
                SetWeapon(m, state, c, wanted, false);
                waits = waits && !(Field<ScriptName>(m, c, u"ActualWeaponName") == wanted);
            }
            UpdateAiming(m, state, c);
            UpdateLooking(m, state, c);
        }
        TickAnimatedMesh(m, state, c, seconds, true);
        if (body && Field<uint8_t>(m, *owner, u"Physics") == 10)
            FollowAnimation(m, state, c);
        for (int32_t i = 0; i < Field<ScriptArray>(m, c, u"MeshesToTick").count; i++)
            if (ScriptObject* one = reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, c, u"MeshesToTick").data)[i]; one && Field<ScriptObject*>(m, *one, u"Owner"))
                TickAnimatedMesh(m, state, *one, seconds, false);
        Field<bool>(m, c, u"bMeshTraslationUpdated") = false;
    }

    void PutMeshAway(ScriptMachine& m, EngineState& state, ScriptObject& c, bool returns)
    {
        const ScriptArray& parts = Field<ScriptArray>(m, c, u"Attachments");
        for (int32_t i = 0; i < parts.count; i++)
            if (ScriptObject* part = InList(m, c, u"Attachments", parts, i).Get<ScriptObject*>(u"Component"))
                DetachComponent(m, state, *part, returns);
        if (!returns)
            TakeFaceOff(m, state, c);
        Field<uint32_t>(m, c, u"MeshObject") = 0;
    }

    void BeforeMeshMoves(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        if (!Is(m, c, u"OurGameAnim.AnimSkelMeshComponent") || Field<bool>(m, c, u"bInUpdateTransform"))
            return;
        if (Is(m, c, u"SHGame.SHAnimSkelMeshComponent"))
        {
            ScriptObject* owner = Field<ScriptObject*>(m, c, u"Owner");
            if (owner && Is(m, *owner, u"Engine.Pawn") && Field<ScriptObject*>(m, *owner, u"Mesh") == &c && !Field<bool>(m, c, u"bMeshTraslationUpdated"))
            {
                constexpr uint8_t kSolid = 10, kOther = 8;
                if (const uint8_t physics = Field<uint8_t>(m, *owner, u"Physics"); Field<bool>(m, c, u"bTranslateMesh") && physics != kSolid && physics != kOther)
                    PlaceMeshOfPerson(m, state, c, Field<float>(m, *Steps::WorldInfo(state), u"DeltaSeconds"));
                Field<bool>(m, c, u"bMeshTraslationUpdated") = true;
            }
            for (int32_t i = 0; i < Field<ScriptArray>(m, c, u"MeshesToTick").count; i++)
                if (ScriptObject* one = reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, c, u"MeshesToTick").data)[i]; one && Field<ScriptObject*>(m, *one, u"Owner"))
                {
                    if (!Field<bool>(m, *one, u"bAttached"))
                        throw ScriptError("a mesh that is nowhere moves");
                    MoveComponent(m, state, *one);
                }
        }
        // 82A97CE8: the states of its stages, one after the other
        for (ScriptObject* stage = FirstStage(m, c); stage; stage = StageBelow(m, *stage))
        {
            ScriptObject* now = Field<ScriptObject*>(m, *stage, u"m_TransitionState");
            if (!now)
                now = Field<ScriptObject*>(m, *stage, u"m_ActiveState");
            if (now && Is(m, *now, u"SHGame.AnimStateSlide")) // 82BE4808
                Persons::PlaceBySlide(m, state, *now);
            if (now && Is(m, *now, u"SHGame.AnimStateActionPoint"))
                Persons::PlaceByActionPoint(m, state, *now);
            if (now && Is(m, *now, u"SHGame.AnimStateCloseCombat"))
                Persons::PlaceByCloseCombat(m, state, *now);
        }
    }

    namespace
    {
        // Where a socket is now, and how it got there since the last turn of the world
        void FollowSocket(ScriptMachine& m, const EngineState& state, ScriptObject& c, int32_t index, ScriptObject& moves)
        {
            ScriptObject* const mesh = m.Use(MeshOf(m, c));
            const ScriptArray* const sockets = mesh ? &Field<ScriptArray>(m, *mesh, u"Sockets") : nullptr;
            ScriptObject* const socket = sockets && index < sockets->count ? m.Use(reinterpret_cast<ScriptObject**>(sockets->data)[index]) : nullptr;
            if (!socket)
                throw ScriptError("a mesh that follows a socket which it does not have");
            const float by = 1.0f / Field<float>(m, *Steps::WorldInfo(state), u"DeltaSeconds");
            const Matrix now = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *socket, u"RelativeRotation"), Field<Vector>(m, *socket, u"RelativeLocation")) * BoneInWorld(m, c, Field<int32_t>(m, moves, u"BoneIndex"));
            Vector& place = Field<Vector>(m, moves, u"CurrPos");
            Quaternion& turn = Field<Quaternion>(m, moves, u"CurrRot");
            const Vector before = place;
            const Quaternion was{ -turn.x, -turn.y, -turn.z, turn.w };
            place = { now.m[3][0], now.m[3][1], now.m[3][2] }, turn = ToQuaternion(now);
            Field<Vector>(m, moves, u"CurrLinVel") = { (place.x - before.x) * by, (place.y - before.y) * by, (place.z - before.z) * by };
            const Quaternion turned{ turn.w * was.x + turn.x * was.w + turn.y * was.z - turn.z * was.y, turn.w * was.y - turn.x * was.z + turn.y * was.w + turn.z * was.x,
                turn.w * was.z + turn.x * was.y - turn.y * was.x + turn.z * was.w, turn.w * was.w - turn.x * was.x - turn.y * was.y - turn.z * was.z };
            float angle = 0.0f; // the original leaves out by how much it turned: this is only about what axis
            const Vector axis = ToAxis(turned, angle);
            Field<Vector>(m, moves, u"CurrAngVel") = { axis.x * by, axis.y * by, axis.z * by };
        }
    }

    void AfterMeshMoved(ScriptMachine& m, const EngineState& state, ScriptObject& c)
    {
        if (!state.playing || !Is(m, c, u"SHGame.SHAnimSkelMeshComponent") || Field<bool>(m, c, u"bInUpdateTransform"))
            return;
        const ScriptArray& followed = Field<ScriptArray>(m, c, u"SocketsData"); // 82BAEF58
        for (int32_t i = followed.count; i-- > 0;)
            if (ScriptObject* const moves = m.Use(reinterpret_cast<ScriptObject**>(followed.data)[i]))
                FollowSocket(m, state, c, i, *moves);
    }

    void CarryWithBones(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        const ScriptArray& parts = Field<ScriptArray>(m, c, u"Attachments");
        for (int32_t i = 0; i < parts.count; i++)
            if (ScriptObject* part = InList(m, c, u"Attachments", parts, i).Get<ScriptObject*>(u"Component"))
                MarkComponent(m, state, *part, Change::Place);
        ScriptObject* owner = Field<ScriptObject*>(m, c, u"Owner");
        if (!owner || state.before_play)
            return;
        for (int32_t i = 0; i < Field<ScriptArray>(m, *owner, u"Attached").count; i++)
        {
            ScriptObject* one = reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, *owner, u"Attached").data)[i];
            if (!one || Field<ScriptObject*>(m, *one, u"BaseSkelComponent") != &c || IsLeaving(m, *one) || !MeshOf(m, c))
                continue;
            const int32_t bone = BoneNamed(state, MeshOf(m, c), Field<ScriptName>(m, *one, u"BaseBoneName"));
            if (bone < 0)
                continue;
            Matrix on = BoneInWorld(m, c, bone);
            on.NormalizeAxes();
            const Matrix to = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *one, u"RelativeRotation"), Field<Vector>(m, *one, u"RelativeLocation")) * on;
            const Vector at = Field<Vector>(m, *one, u"Location");
            MoveActor(m, state, *one, { to.m[3][0] - at.x, to.m[3][1] - at.y, to.m[3][2] - at.z }, Field<bool>(m, *one, u"bIgnoreBaseRotation") ? Field<Rotator>(m, *one, u"Rotation") : to.ToRotator(), kMoveWithoutBase);
            owner = Field<ScriptObject*>(m, c, u"Owner");
            if (!owner || Field<bool>(m, *owner, u"bDeleteMe"))
                return;
            if (Field<bool>(m, c, u"bForceUpdateAttachmentsInTick"))
                throw NotWritten("what hangs on a mesh following it at once");
        }
    }

    void PoseMesh(ScriptMachine& m, EngineState& state, ScriptObject& c, float seconds, bool face_goes_on)
    {
        ScriptObject* mesh = MeshOf(m, c);
        if (!mesh)
            return;
        const Skeleton& skeleton = SkeletonOf(state, mesh);
        const size_t count = skeleton.bones.size();
        const bool seen = Field<float>(m, c, u"LastRenderTime") > Field<float>(m, *Steps::WorldInfo(state), u"TimeSeconds") - 1.0f;
        Field<bool>(m, c, u"bRecentlyRendered") = seen;

        const auto size = [&](const char16_t* list) { return size_t(Field<ScriptArray>(m, c, list).count); };
        const auto atoms = [&](const char16_t* list) { return reinterpret_cast<BoneAtom*>(Field<ScriptArray>(m, c, list).data); };
        int32_t& without_controls = Field<int32_t>(m, c, u"bIgnoreControllers");
        const int32_t before = without_controls;
        if (size(u"SpaceBases") != count)
        {
            Resize(m, c, u"SpaceBases", count);
            std::fill_n(atoms(u"SpaceBases"), count, BoneAtom{});
            without_controls = 1;
        }
        Resize(m, c, u"LocalAtoms", count);
        if (size(u"BoneVisibility") != count)
        {
            Resize(m, c, u"BoneVisibility", count);
            std::memset(Field<ScriptArray>(m, c, u"BoneVisibility").data, 1, count);
        }
        if (!count)
        {
            without_controls = before;
            return;
        }

        const float near_enough = Field<float>(m, c, u"MinDistFactorForKinematicUpdate");
        bool& apart = Field<bool>(m, c, u"bNotUpdatingKinematicDueToDistance");
        const bool was_apart = apart;
        apart = near_enough > 0.0f && (Field<float>(m, c, u"MaxDistanceFactor") < near_enough || (!seen && !Field<bool>(m, c, u"bUpdateSkelWhenNotRendered")));
        if (apart != was_apart)
            SetBlockBodies(m, state, c, Field<bool>(m, c, u"BlockRigidBody"));
        if (Field<ScriptObject*>(m, c, u"PhysicsAssetInstance") && Field<bool>(m, c, u"bUpdateJointsFromAnimation"))
            LeadJoints(m, state, c);
        if (Field<int32_t>(m, c, u"LowUpdateFrameRate") > 0)
            throw NotWritten("a mesh that moves its bones less often");
        if (int32_t& known = Field<int32_t>(m, c, u"bRequiredBonesUpToDate"); !known)
            ChooseBones(m, state, c, Field<int32_t>(m, c, u"PredictedLODLevel")), known = 1;
        if (Field<bool>(m, c, u"bSkipAllUpdateWhenPhysicsAsleep") && Field<int32_t>(m, c, u"FramesPhysicsAsleep") > 5)
            return;

        ScriptObject* tree = Field<ScriptObject*>(m, c, u"Animations");
        bool moves = false;
        BoneAtom way;
        if (tree && !Field<int32_t>(m, c, u"bForceRefpose"))
        {
            state.search++;
            Begin(m, state, c, *tree);
            Field<int32_t>(m, c, u"CachedAtomsTag")++;
            const ScriptArray& list = Field<ScriptArray>(m, c, u"RequiredBones");
            const uint8_t* first = reinterpret_cast<const uint8_t*>(list.data);
            const std::vector<uint8_t> needed(first, first + list.count);
            Pose pose(count);
            PoseOf(m, state, *tree, needed, pose);
            moves = pose.moves_root, way = pose.root;
            if (seen) // 827114A0; there are no curves yet
                Resize(m, c, u"ActiveCurveMorphs", 0);
            for (const uint8_t bone : needed)
                atoms(u"LocalAtoms")[bone] = pose.bones[bone];
        }
        else
            RestPose(m, state, c);
        MoveByRoot(m, state, c, way, moves, seconds);
        if (Field<bool>(m, c, u"bForceDiscardRootMotion"))
            atoms(u"LocalAtoms")[0] = {};
        const Vector &root = atoms(u"LocalAtoms")[0].place, &rest = skeleton.rest[0].place;
        Field<Vector>(m, c, u"RootBoneTranslation") = { root.x - rest.x, root.y - rest.y, root.z - rest.z };

        // Shapes of the mesh itself. 8270C210
        Resize(m, c, u"ActiveMorphs", 0);
        if (!seen)
            Resize(m, c, u"ActiveCurveMorphs", 0);
        else if (tree && Is(m, *tree, u"Engine.AnimTree"))
        {
            const ScriptArray& shapes = Field<ScriptArray>(m, *tree, u"RootMorphNodes");
            for (int32_t i = 0; i < shapes.count; i++)
                if (reinterpret_cast<ScriptObject**>(shapes.data)[i])
                    throw NotWritten("animations that change the shape of a mesh");
        }
        if (seen && size(u"ActiveCurveMorphs"))
            throw NotWritten("curves that change the shape of a mesh");
        if (Field<ScriptObject*>(m, *mesh, u"FaceFXAsset"))
            MoveFace(m, state, c, face_goes_on);
        ComposePose(m, state, c);
        if (was_apart && !apart)
            LeadBones(m, state, c, true, true);
        Field<bool>(m, c, u"bHasHadPhysicsBlendedIn") = false;
        without_controls = before;
    }

    Matrix PlaceOnMesh(ScriptMachine& m, const EngineState& state, ScriptObject& c, ScriptObject& part)
    {
        ScriptObject* above = Field<ScriptObject*>(m, c, u"AttachedToSkelComponent");
        const Matrix world = above ? PlaceOnMesh(m, state, *above, c) : Field<Matrix>(m, c, u"LocalToWorld");
        const int32_t i = PartOf(m, c, part);
        if (i >= 0 && MeshOf(m, c))
        {
            const Members one = InList(m, c, u"Attachments", Field<ScriptArray>(m, c, u"Attachments"), i);
            if (const int32_t bone = BoneNamed(state, MeshOf(m, c), one.Get<ScriptName>(u"BoneName")); bone >= 0)
                return OfPart(one, false) * OfBone(m, c, bone) * world;
        }
        return Field<Matrix>(m, part, u"LocalToWorld");
    }

    void RenewParts(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        const ScriptArray& parts = Field<ScriptArray>(m, c, u"Attachments");
        for (int32_t i = 0; i < parts.count; i++)
        {
            const Members one = InList(m, c, u"Attachments", parts, i);
            ScriptObject *part = one.Get<ScriptObject*>(u"Component"), *mesh = MeshOf(m, c);
            const int32_t bone = part && mesh ? BoneNamed(state, mesh, one.Get<ScriptName>(u"BoneName")) : -1;
            if (bone < 0 || bone >= Field<ScriptArray>(m, c, u"SpaceBases").count)
                continue;
            const Matrix to = OfPart(one, false) * OfBone(m, c, bone) * Field<Matrix>(m, c, u"LocalToWorld");
            Show(m, c);
            RenewComponent(m, state, *part, Field<ScriptObject*>(m, c, u"Owner"), to);
        }
    }

    bool TakeOffMesh(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject& part)
    {
        const int32_t i = PartOf(m, c, part);
        if (i < 0)
            return false;
        DetachComponent(m, state, part);
        RemoveFromArray(ElementOf(m, c, u"Attachments"), Field<ScriptArray>(m, c, u"Attachments"), i, 1);
        Hangs(m, part, nullptr);
        return true;
    }

    void BeginNode(ScriptMachine& m, EngineState& state, ScriptObject& component, ScriptObject& node) { Begin(m, state, component, node); }

    bool IsDrawn(ScriptMachine& m, const EngineState& state, ScriptObject& c)
    {
        constexpr uint8_t kDetail = 2; // what the console shows of everything: the most
        if (!state.playing)
            throw NotWritten("what an editor draws");
        ScriptObject* owner = Field<ScriptObject*>(m, c, u"Owner");
        const bool hidden = Field<bool>(m, c, u"HiddenGame") || (owner && Field<bool>(m, *owner, u"bHidden") && !Field<bool>(m, c, u"bIgnoreOwnerHidden"));
        return Field<uint8_t>(m, c, u"DetailMode") <= kDetail && (!hidden || Field<bool>(m, c, u"bCastHiddenShadow"));
    }

    void HangOnBone(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject& part, ScriptName bone, const Vector& place, const Rotator& turn, const Vector& scale)
    {
        Hang(m, state, c, part, bone, place, turn, scale);
    }

    void HideBone(ScriptMachine& m, EngineState& state, ScriptObject& c, int32_t bone)
    {
        if (bone < 0)
            return;
        ScriptArray &atoms = Field<ScriptArray>(m, c, u"LocalAtoms"), &seen = Field<ScriptArray>(m, c, u"BoneVisibility");
        if (bone >= atoms.count || bone >= seen.count)
            throw ScriptError("a bone to be hidden that a mesh has not");
        reinterpret_cast<BoneAtom*>(atoms.data)[bone].scale = 0.0f;
        reinterpret_cast<uint8_t*>(seen.data)[bone] = 0;
        EaseBones(m, state, c, SkeletonOf(state, m.Use(Field<ScriptObject*>(m, c, u"SkeletalMesh"))).bones.at(size_t(bone)));
    }

    void GiveOwnWeights(ScriptMachine& m, ScriptObject& c, const std::vector<std::array<ScriptName, 2>>& bones)
    {
        ScriptArray& now = Field<ScriptArray>(m, c, u"InstanceVertexWeightBones");
        const auto* const first = reinterpret_cast<const std::array<ScriptName, 2>*>(now.data);
        if (std::equal(first, first + now.count, bones.begin(), bones.end()))
            return;
        ResizeArray(ElementOf(m, c, u"InstanceVertexWeightBones"), now, int32_t(bones.size()));
        std::ranges::copy(bones, reinterpret_cast<std::array<ScriptName, 2>*>(now.data));
        const ScriptArray& details = Field<ScriptArray>(m, c, u"LODInfo");
        for (int32_t i = 0; i < details.count; i++)
            if (const Members one = InList(m, c, u"LODInfo", details, i); one.Get<uint8_t>(u"InstanceWeightUsage") == 0) // only some corners are exchanged
                one.Get<bool>(u"bNeedsInstanceWeightUpdate") = true;
    }

    void UseOwnWeights(ScriptMachine& m, ScriptObject& c)
    {
        const ScriptArray& details = Field<ScriptArray>(m, c, u"LODInfo");
        for (int32_t i = 0; i < details.count; i++)
        {
            const Members one = InList(m, c, u"LODInfo", details, i);
            if (one.Get<bool>(u"bAlwaysUseInstanceWeights"))
                continue;
            one.Get<bool>(u"bNeedsInstanceWeightUpdate") = true;
            if (one.Get<uint8_t>(u"InstanceWeightUsage") == 1) // all of them are
                Field<int32_t>(m, c, u"bRequiredBonesUpToDate") = 0;
            one.Get<bool>(u"bAlwaysUseInstanceWeights") = true;
        }
    }

    void HangOnSocket(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject& part, ScriptName socket)
    {
        ScriptObject* const mesh = MeshOf(m, c);
        if (!mesh)
            return;
        const ScriptArray& sockets = Field<ScriptArray>(m, *mesh, u"Sockets");
        for (int32_t i = 0; i < sockets.count; i++)
            if (ScriptObject* one = reinterpret_cast<ScriptObject**>(sockets.data)[i]; one && Field<ScriptName>(m, *one, u"SocketName") == socket)
                return Hang(m, state, c, part, Field<ScriptName>(m, *one, u"BoneName"), Field<Vector>(m, *one, u"RelativeLocation"), Field<Rotator>(m, *one, u"RelativeRotation"), Field<Vector>(m, *one, u"RelativeScale"));
    }

    // What each part of it is made of
    int32_t MaterialCount(ScriptMachine& m, ScriptObject& mesh)
    {
        ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, mesh, u"SkeletalMesh"));
        return shape ? Field<ScriptArray>(m, *shape, u"Materials").count : 0;
    }
    ScriptObject* MaterialOf(ScriptMachine& m, ScriptObject& mesh, int32_t i)
    {
        const ScriptArray& own = Field<ScriptArray>(m, mesh, u"Materials");
        if (ScriptObject* const one = i < own.count ? m.Use(Steps::At(own, i)) : nullptr)
            return one;
        ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, mesh, u"SkeletalMesh"));
        const ScriptArray* const usual = shape ? &Field<ScriptArray>(m, *shape, u"Materials") : nullptr;
        return usual && i < usual->count ? m.Use(Steps::At(*usual, i)) : nullptr;
    }

    void PaintMesh(ScriptMachine& m, EngineState& state, ScriptObject& mesh, int32_t i, ScriptObject* material)
    {
        ScriptArray& own = Field<ScriptArray>(m, mesh, u"Materials");
        if (i < own.count && Steps::At(own, i) == material)
            return;
        if (i >= own.count)
            InsertInArray(ElementOf(m, mesh, u"Materials"), own, own.count, i + 1 - own.count);
        reinterpret_cast<ScriptObject**>(own.data)[i] = material;
        MarkComponent(m, state, mesh, Change::Everything);
    }

    void RegisterBoneMeshes(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.MeshComponent.GetMaterial", [&state](NativeCall& call) { // 8244CA08, function 632
            ScriptMachine& m = call.machine;
            const int32_t i = call.Get<int32_t>(0);
            if (Is(m, *call.self, u"Engine.StaticMeshComponent"))
                call.Return(MaterialOfMesh(m, state, *call.self, i));
            else if (Is(m, *call.self, u"Engine.SkeletalMeshComponent"))
                call.Return(MaterialOf(m, *call.self, i));
            else
                throw NotWritten("what another kind of mesh is made of");
        });
        // What a material was made from in the end. 82426A48, function 328: 82408AA8, 82415510. Without a parent, or as its own, it is the engine's plain one
        machine.Register(u"Engine.MaterialInterface.GetMaterial", [&state](NativeCall& call) {
            ScriptMachine& m = call.machine;
            ScriptObject* one = call.self;
            if (!Is(m, *one, u"Engine.Material") && !Is(m, *one, u"Engine.MaterialInstance")) // the class that both are made from: 823D3600
            {
                m.Warn("a material that is none");
                return call.Return<ScriptObject*>(nullptr);
            }
            for (std::vector<const ScriptObject*> seen; one && Is(m, *one, u"Engine.MaterialInstance"); one = m.Use(Field<ScriptObject*>(m, *one, u"Parent")))
                if (std::ranges::find(seen, one) != seen.end())
                {
                    one = nullptr;
                    break;
                }
                else
                    seen.push_back(one);
            call.Return(one ? one : Field<ScriptObject*>(m, *state.engine, u"DefaultMaterial"));
        });
        machine.Register(u"Engine.MeshComponent.SetMaterial", [&state](NativeCall& call) { // 8244CA88
            if (const int32_t i = call.Get<int32_t>(0); i >= 0)
                PaintMesh(call.machine, state, *call.self, i, call.Get<ScriptObject*>(1));
        });
        machine.Register(u"Engine.SkeletalMeshComponent.MatchRefBone", [&state](NativeCall& call) { // 82710348
            ScriptMachine& m = call.machine;
            const ScriptName name = call.Get<ScriptName>(0);
            const ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, *call.self, u"SkeletalMesh"));
            call.Return(shape && name != ScriptName{} ? BoneNamed(state, shape, name) : -1);
        });
        machine.Register(u"SHGame.SHAnimSkelMeshComponent.OnTeleport", [&state](NativeCall& call) { // 82B401A8
            ScriptObject* const op = Steps::As(call.machine, call.Get<ScriptObject*>(0), u"SHGame.SeqAct_SHTeleport");
            MeshTeleported(call.machine, state, *call.self, call.Get<Vector>(1), op && Field<bool>(call.machine, *op, u"bStopActionPointAnimation"));
        });
        machine.Register(u"Engine.LightEnvironmentComponent.SetEnabled", [&state](NativeCall& call) { SwitchLight(call.machine, state, *call.self, call.Get<bool>(0)); }); // 8259BA80
        machine.Register(u"Engine.SceneCaptureComponent.SetEnabled", [&state](NativeCall& call) { // 825A5F48
            if (bool& on = Field<bool>(call.machine, *call.self, u"bEnabled"); on != call.Get<bool>(0))
                on = call.Get<bool>(0), MarkComponent(call.machine, state, *call.self, Change::Everything);
        });
        machine.Register(u"Engine.StaticMeshComponent.SetForceStaticDecals", [&state](NativeCall& call) { // 82745118, function 640: 827450C8
            if (bool& still = Field<bool>(call.machine, *call.self, u"bForceStaticDecals"); still != call.Get<bool>(0))
                WhileOutOfWorld(call.machine, state, *call.self, [&] { still = call.Get<bool>(0); });
        });
        machine.Register(u"Engine.SkeletalMeshComponent.GetBoneLocation", [&state](NativeCall& call) { // 82713D48, 82713E20
            ScriptMachine& m = call.machine;
            ScriptObject &c = *call.self, *const mesh = MeshOf(m, c);
            const ScriptName name = call.Get<ScriptName>(0);
            int32_t bone = mesh && name != ScriptName{} ? BoneNamed(state, mesh, name) : -1;
            Vector at;
            if (bone >= 0 && call.Get<int32_t>(1) != 1)
            {
                const Matrix place = BoneInWorld(m, c, bone);
                at = { place.m[3][0], place.m[3][1], place.m[3][2] };
            }
            else if (bone >= 0)
            {
                ScriptObject* from = &c;
                if (ScriptObject* const parent = Field<ScriptObject*>(m, c, u"ParentAnimComponent"))
                {
                    const ScriptArray& map = Field<ScriptArray>(m, c, u"ParentBoneMap");
                    bone = bone < map.count ? reinterpret_cast<const int32_t*>(map.data)[bone] : -1;
                    if (bone >= Field<ScriptArray>(m, *parent, u"SpaceBases").count)
                        bone = -1;
                    from = parent;
                }
                if (bone != -1)
                    at = InList(m, *from, u"SpaceBases", Field<ScriptArray>(m, *from, u"SpaceBases"), bone).Get<Vector>(u"Translation");
            }
            call.Return(at);
        });
        machine.Register(u"Engine.SkeletalMeshComponent.GetSocketWorldLocationAndRotation", [&state](NativeCall& call) { // 827127E8
            ScriptMachine& m = call.machine;
            const int32_t at = 1, turn = 2, space = 3;
            Matrix place;
            if (!SocketOnMesh(m, state, *call.self, m.World().Names().Text(call.Get<ScriptName>(0)).c_str(), place))
            {
                call.Get<Vector>(at) = {}, call.Get<Rotator>(turn) = {};
                return call.Return(false);
            }
            if (call.Get<int32_t>(space) == 1)
                place = place * Field<Matrix>(m, *call.self, u"LocalToWorld").Inverse();
            call.Get<Vector>(at) = { place.m[3][0], place.m[3][1], place.m[3][2] }, call.Get<Rotator>(turn) = place.ToRotator();
            call.Return(true);
        });
        machine.Register(u"Engine.SkeletalMeshComponent.GetBoneQuaternion", [&state](NativeCall& call) { // 82713B18, 82713BE8, 82710038
            ScriptMachine& m = call.machine;
            ScriptObject &c = *call.self, *const mesh = MeshOf(m, c);
            const ScriptName name = call.Get<ScriptName>(0);
            int32_t bone = mesh && name != ScriptName{} ? BoneNamed(state, mesh, name) : -1;
            if (bone == -1)
                return call.Return(Quaternion{ 0, 0, 0, 1 });
            ScriptObject* from = &c;
            bool carried = false;
            if (ScriptObject* const parent = m.Use(Field<ScriptObject*>(m, c, u"ParentAnimComponent")))
            {
                const ScriptArray& map = Field<ScriptArray>(m, c, u"ParentBoneMap");
                bone = bone < map.count ? reinterpret_cast<const int32_t*>(map.data)[bone] : -1;
                from = parent, carried = true;
            }
            const ScriptArray& bones = Field<ScriptArray>(m, *from, u"SpaceBases");
            const bool world = call.Get<int32_t>(1) != 1;
            if (!carried && !world && bone >= bones.count)
                throw ScriptError("the turn of a bone that has no place");
            Quaternion turn;
            if (bone != -1 && bone < bones.count)
            {
                turn = InList(m, *from, u"SpaceBases", bones, bone).Get<Quaternion>(u"Rotation");
                if (world)
                    turn = Turned(Field<BoneAtom>(m, c, u"LocalToWorldBoneAtom").turn, turn);
            }
            call.Return(OfLengthOne(turn));
        });
        machine.Register(u"Engine.SkeletalMeshComponent.GetSocketByName", [](NativeCall& call) { // 82712978
            ScriptMachine& m = call.machine;
            const ScriptName name = call.Get<ScriptName>(0);
            ScriptObject* const shape = name == ScriptName{} ? nullptr : m.Use(Field<ScriptObject*>(m, *call.self, u"SkeletalMesh"));
            call.Return(SocketNamed(m, shape, m.World().Names().Text(name).c_str()));
        });
        machine.Register(u"Engine.SkeletalMeshComponent.AttachComponent", [&state](NativeCall& call) { // 82712498
            if (ScriptObject* part = call.Get<ScriptObject*>(0))
                Hang(call.machine, state, *call.self, *part, call.Get<ScriptName>(1), call.Get(2, Vector{}), call.Get(3, Rotator{}), call.Get(4, Vector{ 1, 1, 1 }));
        });
        machine.Register(u"Engine.SkeletalMeshComponent.AttachComponentToSocket", [&state](NativeCall& call) { // 82712738, 82709BA0
            ScriptMachine& m = call.machine;
            if (ScriptObject* part = call.Get<ScriptObject*>(0))
                HangOnSocket(m, state, *call.self, *part, call.Get<ScriptName>(1));
        });
        machine.Register(u"Engine.SkeletalMeshComponent.DetachComponent", [&state](NativeCall& call) { // 827126A8
            if (ScriptObject* part = call.Get<ScriptObject*>(0))
                TakeOffMesh(call.machine, state, *call.self, *part);
        });
        machine.Register(u"Engine.SkeletalMeshComponent.SetSkeletalMesh", [&state](NativeCall& call) { // 82713878
            ScriptObject* const mesh = call.Get<ScriptObject*>(0);
            ChangeBoneMesh(call.machine, state, *call.self, mesh, call.Get(1, false));
        });
        machine.Register(u"Engine.SkeletalMeshComponent.UpdateParentBoneMap", [&state](NativeCall& call) { MatchParentBones(call.machine, state, *call.self); }); // 82715120
        machine.Register(u"Engine.SkeletalMeshComponent.SetParentAnimComponent", [&state](NativeCall& call) { // 82713A90
            Field<ScriptObject*>(call.machine, *call.self, u"ParentAnimComponent") = call.Get<ScriptObject*>(0);
            MatchParentBones(call.machine, state, *call.self);
        });
    }
}
