#include "animation_poses.h"

#include "aims.h"
#include "animation_keys.h"
#include "poses.h"
#include "scalar_math.h"
#include "sequences.h"
#include "vector_math.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <set>

namespace Native
{
    namespace
    {
        using Bones = std::vector<uint8_t>;
        constexpr float kSome = 0x1.4f8b58p-17f; // 0.00001: a weight below it does not count

        bool Is(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }
        ScriptObject& MeshOf(ScriptMachine& m, ScriptObject& node)
        {
            ScriptObject* c = Field<ScriptObject*>(m, node, u"SkelComponent");
            if (!c)
                throw ScriptError("a node of an animation tree that belongs to no mesh");
            return *c;
        }
        const Skeleton& SkeletonFor(ScriptMachine& m, const EngineState& state, ScriptObject& node)
        {
            return SkeletonOf(state, Field<ScriptObject*>(m, MeshOf(m, node), u"SkeletalMesh"));
        }

        // The kinds of nodes with a way of their own to do something, the special ones first: (kind, known here).
        struct Kind
        {
            const char16_t* cls;
            bool known;
        };
        constexpr Kind kPoses[] = { // function 356
            { u"OurGameAnim.CustomAnimTree", true }, { u"Engine.AnimTree", true }, { u"OurGameAnim.AnimNodeCustomSequence", true }, { u"Engine.AnimNodeSequenceBlendBase", false },
            { u"Engine.AnimNodeSequence", true }, { u"Engine.AnimNode_MultiBlendPerBone", false }, { u"Engine.AnimNodeAimOffset", false }, { u"Engine.AnimNodeAdditiveBlending", true },
            { u"Engine.AnimNodeBlendPerBone", true }, { u"Engine.AnimNodeBlendMultiBone", false }, { u"Engine.AnimNodeMirror", false }, { u"Engine.AnimNodeSlot", false },
            { u"OurGameAnim.AnimNodeBlendByAngularVelocity", true }, { u"OurGameAnim.AnimNodeBlendByDirection", true }, { u"OurGameAnim.AnimNodeBlendByVelocity", true },
            { u"OurGameAnim.AnimNodeBlendTurn", true }, { u"OurGameAnim.AnimNodeIK", false }, { u"OurGameAnim.AnimNodeProcessTurn", true }, { u"OurGameAnim.AnimNodeUV", true },
            { u"OurGameAnim.AnimNodeUVMulti", true }, { u"OurGameAnim.AnimStageNode", true }, { u"OurGameAnim.AnimSubTreeNode", true }, { u"OurGameAnim.CombatNode", false },
            { u"SHGame.AnimNodeDirAlign", false }, { u"SHGame.AnimNodeStrafeByDirection", true }, { u"Engine.AnimNodeBlendBase", true }, { u"Engine.AnimNode", true },
        };

        // Quaternions as the console's vector unit works on them: every product and sum rounded.
        float Dot(const Quaternion& a, const Quaternion& b) { return (a.x * b.x + a.y * b.y) + (a.z * b.z + a.w * b.w); }
        Quaternion Same(const Quaternion& q) // of length 1, from an estimate that is made better once
        {
            const float squares = Dot(q, q);
            if (!(squares >= 0x1.5798eep-27f))
                return { 0, 0, 0, 1 };
            float by = 1.0f / std::sqrt(squares);
            by = by * (0.5f - squares * 0.5f * (by * by)) + by;
            return { q.x * by, q.y * by, q.z * by, q.w * by };
        }
        BoneAtom Part(const BoneAtom& a, float w)
        {
            return { { a.turn.x * w, a.turn.y * w, a.turn.z * w, a.turn.w * w }, { a.place.x * w, a.place.y * w, a.place.z * w }, a.scale * w };
        }
        // Adds a part of another; a turn and its opposite are the same, so the nearer one is taken.
        void AddPart(BoneAtom& to, const BoneAtom& a)
        {
            const Quaternion& q = a.turn;
            const Quaternion add = Dot(to.turn, q) >= 0.0f ? q : Quaternion{ 0.0f - q.x, 0.0f - q.y, 0.0f - q.z, 0.0f - q.w };
            to.turn = { to.turn.x + add.x, to.turn.y + add.y, to.turn.z + add.z, to.turn.w + add.w };
            to.place = { to.place.x + a.place.x, to.place.y + a.place.y, to.place.z + a.place.z };
            to.scale += a.scale;
        }
        // From one towards another.
        void Towards(BoneAtom& a, const BoneAtom& b, float part)
        {
            const float left = 1.0f - part, sign = Dot(a.turn, b.turn) >= 0.0f ? 1.0f : -1.0f;
            a.place = { part * (b.place.x - a.place.x) + a.place.x, part * (b.place.y - a.place.y) + a.place.y, part * (b.place.z - a.place.z) + a.place.z };
            a.scale = part * (b.scale - a.scale) + a.scale;
            const auto one = [&](float x, float y) { return (sign < 0.0f ? 0.0f - x : x) * left + y * part; };
            a.turn = Same({ one(a.turn.x, b.turn.x), one(a.turn.y, b.turn.y), one(a.turn.z, b.turn.z), one(a.turn.w, b.turn.w) });
        }

        void Rest(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose) // 824E9640
        {
            const Skeleton& skeleton = SkeletonFor(m, state, node);
            for (const uint8_t bone : needed)
                pose.bones.at(bone) = skeleton.rest.at(bone);
        }
        void Rests(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose) // 824E97C0
        {
            pose.root = {}, pose.moves_root = false;
            Rest(m, state, node, needed, pose);
        }

        // ---- What a node remembers of its last pose ----

        // 824E98B8: whether more than one of its parents wants it.
        bool IsShared(ScriptMachine& m, ScriptObject& node)
        {
            const ScriptArray& parents = Field<ScriptArray>(m, node, u"ParentNodes");
            std::set<ScriptObject*> seen;
            int32_t wanted = 0;
            for (int32_t i = 0; parents.count > 1 && i < parents.count && wanted < 2; i++)
            {
                ScriptObject* parent = reinterpret_cast<ScriptObject**>(parents.data)[i];
                if (!seen.insert(parent).second || !Field<bool>(m, *parent, u"bRelevant"))
                    continue;
                const ScriptArray& children = Field<ScriptArray>(m, *parent, u"Children");
                for (int32_t k = 0; k < children.count; k++)
                    if (const Members child = InList(m, *parent, u"Children", children, k); child.Get<ScriptObject*>(u"Anim") == &node)
                    {
                        wanted += child.Get<float>(u"Weight") * Field<float>(m, *parent, u"NodeTotalWeight") > kSome;
                        break;
                    }
            }
            return wanted >= 2;
        }

        // Function 452 of a sequence, 824E8148: how fast it plays.
        float RateOf(ScriptMachine& m, ScriptObject& node)
        {
            ScriptObject& mesh = MeshOf(m, node);
            float rate = Field<float>(m, mesh, u"GlobalAnimRateScale") * Field<float>(m, node, u"Rate");
            if (ScriptObject* sequence = Field<ScriptObject*>(m, node, u"AnimSeq"))
                rate = Field<float>(m, *sequence, u"RateScale") * rate;
            const ScriptName group = Field<ScriptName>(m, node, u"SynchGroupName");
            ScriptObject* tree = Field<ScriptObject*>(m, mesh, u"Animations");
            if ((group.index || group.number) && tree && Is(m, *tree, u"Engine.AnimTree"))
            {
                const ScriptArray& groups = Field<ScriptArray>(m, *tree, u"AnimGroups");
                for (int32_t i = 0; i < groups.count; i++)
                    if (const Members one = InList(m, *tree, u"AnimGroups", groups, i); one.Get<ScriptName>(u"GroupName") == group)
                        return one.Get<float>(u"RateScale") * rate;
            }
            return rate;
        }

        // Function 364: whether its pose is worth remembering.
        bool Remembers(ScriptMachine& m, ScriptObject& node)
        {
            if (!Is(m, node, u"Engine.AnimNodeSequence"))
                return IsShared(m, node);
            // 824E41D8: one that stands still does, too.
            if (!Field<bool>(m, node, u"bPlaying") || !(double(RateOf(m, node)) > 0.0001))
                return true;
            if (Field<bool>(m, MeshOf(m, node), u"bPauseAnims") && !Field<bool>(m, node, u"bTickDuringPausedAnims"))
                return true;
            if (ScriptObject* sequence = Field<ScriptObject*>(m, node, u"AnimSeq"); sequence && Field<int32_t>(m, *sequence, u"NumFrames") < 2)
                return true;
            return IsShared(m, node);
        }

        // Function 360: the pose that it made before, if that is still right.
        bool Remembered(ScriptMachine& m, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            const bool sequence = Is(m, node, u"Engine.AnimNodeSequence"), custom = Is(m, node, u"OurGameAnim.AnimNodeCustomSequence"); // 824E9800, 824E40F0, 82A8EE50
            const bool now = Field<int32_t>(m, node, u"NodeCachedAtomsTag") == Field<int32_t>(m, MeshOf(m, node), u"CachedAtomsTag");
            const ScriptArray& kept = Field<ScriptArray>(m, node, u"CachedBoneAtoms");
            if ((!custom && Field<bool>(m, node, u"bDisableCaching")) || (!sequence && !now) || size_t(std::max(kept.count, 0)) != pose.bones.size() ||
                Field<uint8_t>(m, node, u"CachedNumDesiredBones") != needed.size())
                return false;
            if (kept.count)
                std::memcpy(pose.bones.data(), kept.data, pose.bones.size() * sizeof(BoneAtom));
            if (Field<ScriptArray>(m, node, u"CachedCurveKeys").count)
                throw NotWritten("animations that move more than bones");
            pose.root = {}, pose.moves_root = false;
            // A sequence that stands still moves nothing on.
            if (now || (custom && Field<bool>(m, node, u"bAbsoluteRootMotion")))
                pose.root = Field<BoneAtom>(m, node, u"CachedRootMotionDelta"), pose.moves_root = Field<int32_t>(m, node, u"bCachedHasRootMotion");
            return true;
        }

        void Remember(ScriptMachine& m, ScriptObject& node, const Bones& needed, const Pose& pose) // 824E99C8
        {
            if (Field<bool>(m, node, u"bDisableCaching"))
                return;
            const bool keep = Remembers(m, node);
            ScriptArray& kept = Field<ScriptArray>(m, node, u"CachedBoneAtoms");
            ResizeArray(ElementOf(m, node, u"CachedBoneAtoms"), kept, keep ? int32_t(pose.bones.size()) : 0);
            ResizeArray(ElementOf(m, node, u"CachedCurveKeys"), Field<ScriptArray>(m, node, u"CachedCurveKeys"), 0);
            if (keep && kept.count)
                std::memcpy(kept.data, pose.bones.data(), pose.bones.size() * sizeof(BoneAtom));
            if (keep)
                Field<BoneAtom>(m, node, u"CachedRootMotionDelta") = pose.root, Field<int32_t>(m, node, u"bCachedHasRootMotion") = pose.moves_root;
            Field<uint8_t>(m, node, u"CachedNumDesiredBones") = keep ? uint8_t(needed.size()) : uint8_t(0);
            Field<int32_t>(m, node, u"NodeCachedAtomsTag") = Field<int32_t>(m, MeshOf(m, node), u"CachedAtomsTag");
        }

        // ---- One sequence ----

        // One option for each axis.
        std::array<uint8_t, 3> Three(ScriptMachine& m, ScriptObject& node, const char16_t* name)
        {
            const ObjectVariable& v = *m.Use(&node)->type->by_name.at({ m.World().Names().Index(name), 0 });
            std::array<uint8_t, 3> r;
            for (uint32_t i = 0; i < 3; i++)
                r[i] = std::to_integer<uint8_t>(node.data[v.offset + i * v.element_size]);
            return r;
        }

        // 82A9FA58: whether the branch of an animation tree that the node is in adds to others.
        bool IsInAddedBranch(ScriptMachine& m, ScriptObject& node)
        {
            for (ScriptObject* one = &node;;)
            {
                const ScriptArray& parents = Field<ScriptArray>(m, *one, u"ParentNodes");
                ScriptObject* parent = parents.count ? reinterpret_cast<ScriptObject**>(parents.data)[0] : nullptr;
                if (!parent)
                    return false;
                if (Is(m, *parent, u"OurGameAnim.AnimSubTreeNode"))
                {
                    const ScriptArray &children = Field<ScriptArray>(m, *parent, u"Children"), &branches = Field<ScriptArray>(m, *parent, u"SubTreeInfos");
                    for (int32_t i = 0; i < children.count; i++)
                        if (InList(m, *parent, u"Children", children, i).Get<ScriptObject*>(u"Anim") == one)
                            return i < branches.count && InList(m, *parent, u"SubTreeInfos", branches, i).Get<bool>(u"bAdditiveBlend");
                }
                one = parent;
            }
        }

        // 824E5480, and 82A91030 for the title's own kind, which can also play backwards: what of the root's way moves the actor
        // (options of 2: that is `pose.root`) or is dropped (1), axis by axis in the axes of the mesh, and what stays of `atom`.
        struct RootOptions
        {
            std::array<uint8_t, 3> place{}, turn{}; // x, y, z; roll, pitch, yaw
        };
        using Order = std::array<size_t, 3>; // of the axes in a sum, for the last bit
        Vector Through(const Matrix& a, const Vector& v, const Order& x, const Order& y, const Order& z)
        {
            const std::array<float, 3> of{ v.x, v.y, v.z };
            const auto along = [&](size_t c, const Order& o) {
                return MulAdd(a.m[3][c], 0.0f, MulAdd(a.m[o[2]][c], of[o[2]], MulAdd(a.m[o[1]][c], of[o[1]], a.m[o[0]][c] * of[o[0]])));
            };
            return { along(0, x), along(1, y), along(2, z) };
        }
        Quaternion Unit(const Quaternion& q, const std::array<size_t, 4>& order)
        {
            const std::array<float, 4> of{ q.x, q.y, q.z, q.w };
            float squares = of[order[0]] * of[order[0]];
            for (size_t i = 1; i < 4; i++)
                squares = MulAdd(of[order[i]], of[order[i]], squares);
            if (!(squares > 0x1.5798eep-27f))
                return { 0, 0, 0, 1 };
            const float by = float(1.0 / std::sqrt(double(squares)));
            return { q.x * by, q.y * by, q.z * by, q.w * by };
        }
        Quaternion Back(const Quaternion& q) { return { -q.x, -q.y, -q.z, q.w }; }
        template <typename Keep>
        Quaternion Masked(const Quaternion& q, const std::array<uint8_t, 3>& options, Keep keep) // only its roll, pitch and yaw that `keep` wants
        {
            Rotator r = ToMatrix(q).ToRotator();
            r.roll = keep(options[0]) ? r.roll : 0, r.pitch = keep(options[1]) ? r.pitch : 0, r.yaw = keep(options[2]) ? r.yaw : 0;
            return ToQuaternion(Matrix::FromRotationAndOrigin(r, {}));
        }
        void MoveRoot(ScriptMachine& m, const EngineState& state, ScriptObject& node, ScriptObject& sequence, const AnimationKeys& keys, int32_t track, const RootOptions& options, BoneAtom& atom, Pose& pose)
        {
            const bool own_kind = Is(m, node, u"OurGameAnim.AnimNodeCustomSequence");
            const auto extracts = [](uint8_t o) { return o == 2; };
            const auto count = [](const std::array<uint8_t, 3>& of, const auto& what) { return std::count_if(of.begin(), of.end(), what); };
            ScriptObject& mesh = MeshOf(m, node);
            const Matrix axes = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *Field<ScriptObject*>(m, mesh, u"SkeletalMesh"), u"RotOrigin"), {});
            const BoneAtom first = keys.At(track, 0.0f, false);
            constexpr Order yxz{ 1, 0, 2 }, yzx{ 1, 2, 0 }, zxy{ 2, 0, 1 }, zyx{ 2, 1, 0 };
            const auto places = count(options.place, extracts), turns = count(options.turn, extracts);

            const auto step = [&] {
                BoneAtom& way = pose.root;
                pose.moves_root = true;
                const float current = Field<float>(m, node, u"CurrentTime"), rate = Field<float>(m, node, u"Rate"), length = Field<float>(m, sequence, u"SequenceLength");
                if (own_kind && Field<bool>(m, node, u"bAbsoluteRootMotion"))
                {
                    way = keys.At(track, current, false);
                    return;
                }
                float before = Field<float>(m, node, u"PreviousTime"), now = current;
                const bool loops = Field<bool>(m, node, u"bLooping");
                if (before == now)
                {
                    // It has not gone on yet: a step of this tick.
                    if (!Field<bool>(m, node, u"bPlaying"))
                        pose.moves_root = false;
                    else
                    {
                        const float by = Field<float>(m, *Steps::WorldInfo(state), u"DeltaSeconds") * Field<float>(m, mesh, u"GlobalAnimRateScale") * rate * Field<float>(m, sequence, u"RateScale");
                        if (before > by)
                            before -= by;
                        else if (now = by + now; now > length)
                            now = loops ? float(std::fmod(double(now), double(length))) : length;
                    }
                    if (before == now)
                    {
                        way = {};
                        return;
                    }
                }
                const BoneAtom was = before == current ? atom : keys.At(track, before, false), is = now == current ? atom : keys.At(track, now, false);
                const bool backwards = own_kind && !(rate > 0.0f);
                const bool again = loops && (!own_kind ? before > now : (rate > 0.0f && now < before) || (rate < 0.0f && now > before)); // past its end
                const BoneAtom end = again ? keys.At(track, length, false) : BoneAtom{};

                way.place = {}, way.scale = 0.0f;
                if (places)
                {
                    const auto from = [](const Vector& a, const Vector& b) { return Vector{ a.x - b.x, a.y - b.y, a.z - b.z }; };
                    if (!again)
                        way.place = from(is.place, was.place);
                    else
                    {
                        const Vector a = backwards ? from(first.place, was.place) : from(end.place, was.place), b = backwards ? from(is.place, end.place) : from(is.place, first.place);
                        way.place = { a.x + b.x, a.y + b.y, a.z + b.z };
                    }
                    if (places < 3)
                    {
                        Vector v = Through(axes, way.place, zyx, zyx, zyx);
                        v = { extracts(options.place[0]) ? v.x : 0.0f, extracts(options.place[1]) ? v.y : 0.0f, extracts(options.place[2]) ? v.z : 0.0f };
                        way.place = own_kind ? Through(axes.Inverse(), v, zxy, zxy, yzx) : Through(axes.Inverse(), v, yzx, yzx, yzx);
                    }
                }
                way.turn = { 0, 0, 0, 1 };
                if (!turns)
                    return;
                const Quaternion mesh_turn = ToQuaternion(axes);
                Quaternion turn;
                if (!again)
                    turn = Turned(is.turn, Back(was.turn));
                else if (backwards)
                    turn = Turned(Turned(first.turn, Back(was.turn)), Turned(is.turn, Back(end.turn)));
                else
                    turn = Turned(Turned(end.turn, Back(was.turn)), Turned(is.turn, Back(first.turn)));
                way.turn = Same(turn);
                const auto part = [&](const Quaternion& q) { // of a turn in the axes of the mesh
                    const Quaternion in_mesh = Unit(Turned(Turned(mesh_turn, q), Back(mesh_turn)), { 2, 3, 1, 0 });
                    return Turned(Turned(Back(mesh_turn), Masked(in_mesh, options.turn, extracts)), mesh_turn);
                };
                if (turns < 3)
                    way.turn = Same(part(way.turn));
                if (way.place.x == 0.0f && way.place.y == 0.0f && way.place.z == 0.0f)
                    return;
                // The actor has turned by then, so its way is seen from there.
                Quaternion turned = Unit(Turned(Turned(atom.turn, Back(first.turn)), Back(way.turn)), { 2, 3, 1, 0 });
                if (turns < 3)
                    turned = Unit(part(turned), { 1, 0, 2, 3 });
                const Matrix seen = ToMatrix(turned).Inverse();
                way.place = own_kind ? Through(seen, way.place, zyx, zyx, zyx) : Through(seen, way.place, yxz, zyx, zyx);
            };
            if (places || turns)
                step();

            // What stays is as in the first frame.
            const auto taken = [](uint8_t o) { return o != 0; };
            if (count(options.turn, taken) == 3)
                atom.turn = first.turn;
            else if (count(options.turn, taken))
            {
                const Quaternion mesh_turn = ToQuaternion(axes), start = Turned(mesh_turn, first.turn);
                const Quaternion since = Unit(Turned(Turned(mesh_turn, atom.turn), Back(start)), { 2, 3, 1, 0 });
                const Quaternion left = Turned(Masked(since, options.turn, [](uint8_t o) { return o == 0; }), start);
                atom.turn = Same(Turned(Back(mesh_turn), own_kind ? Unit(left, { 1, 2, 0, 3 }) : Unit(left, { 2, 3, 1, 0 })));
            }
            if (count(options.place, taken) == 3)
                atom.place = first.place;
            else if (count(options.place, taken))
            {
                const Vector a = Through(axes, atom.place, yxz, yxz, yxz), b = Through(axes, first.place, yxz, yxz, yxz);
                const Vector left{ taken(options.place[0]) ? b.x : a.x, taken(options.place[1]) ? b.y : a.y, taken(options.place[2]) ? b.z : a.z };
                atom.place = own_kind ? Through(axes.Inverse(), left, yzx, yzx, yzx) : Through(axes.Inverse(), left, zxy, yzx, yzx);
            }
        }

        // 824E4D40, and 82A90798 for the title's own kind: the needed bones at the node's moment.
        void OfSequence(ScriptMachine& m, const EngineState& state, ScriptObject& node, ScriptObject* sequence, int32_t linkup, const Bones& needed, Pose& pose)
        {
            pose.root = {}, pose.moves_root = false;
            if (!sequence || linkup == -1)
            {
                if (!Is(m, node, u"OurGameAnim.AnimNodeCustomSequence") || !(Field<bool>(m, node, u"bAdditiveSequence") || IsInAddedBranch(m, node)))
                    return Rest(m, state, node, needed, pose);
                for (const uint8_t bone : needed)
                    pose.bones.at(bone) = {};
                return;
            }
            const Skeleton& skeleton = SkeletonFor(m, state, node);
            ScriptObject& set = *Field<ScriptObject*>(m, *sequence, u"Outer");
            const ScriptArray& linkups = Field<ScriptArray>(m, set, u"LinkupCache");
            if (linkup < 0 || linkup >= linkups.count)
                throw ScriptError("a set of animations that does not know its mesh");
            const Members link = InList(m, set, u"LinkupCache", linkups, linkup);
            const ScriptArray &tracks = link.Get<ScriptArray>(u"BoneToTrackTable"), &own_places = link.Get<ScriptArray>(u"BoneUseAnimTranslation"), &mesh_places = link.Get<ScriptArray>(u"ForceUseMeshTranslation");
            const auto flag = [](const ScriptArray& a, uint8_t bone) { return bone < a.count && std::to_integer<uint8_t>(a.data[bone]) != 0; };
            if (Field<bool>(m, MeshOf(m, node), u"bUseRawData") || Field<ScriptArray>(m, *sequence, u"CurveData").count > 0)
                throw NotWritten("animations that move more than bones, or are not compressed");
            const AnimationKeys keys(m, *sequence);
            const bool added = Field<bool>(m, *sequence, u"bIsAdditive"), only_turns = Field<bool>(m, set, u"bAnimRotationOnly");
            const bool loops = Field<bool>(m, node, u"bLooping") && !Field<bool>(m, *sequence, u"bNoLoopingInterpolation");
            const float now = Field<float>(m, node, u"CurrentTime");
            const std::array<uint8_t, 3> place_options = Three(m, node, u"RootBoneOption"), turn_options = Three(m, node, u"RootRotationOption");
            const std::array<uint8_t, 3> none{};
            const bool moves = place_options != none || turn_options != none;
            for (size_t i = 0; i < needed.size() && i < 256; i++)
            {
                const uint8_t bone = needed[i];
                BoneAtom& atom = pose.bones.at(bone);
                if (bone >= tracks.count)
                    throw ScriptError("a bone that a set of animations does not know");
                const int32_t track = reinterpret_cast<const int32_t*>(tracks.data)[bone];
                if (track == -1)
                    atom = added ? BoneAtom{} : skeleton.rest.at(bone);
                else if (bone)
                {
                    // Turns are stored the other way round, but for the root's.
                    atom = { keys.Turn(track, now, loops), {}, 1.0f };
                    atom.turn.w = -atom.turn.w;
                    atom.place = !added && ((only_turns && !flag(own_places, bone)) || flag(mesh_places, bone)) ? skeleton.rest.at(bone).place : keys.Place(track, now, loops);
                }
                else
                {
                    atom = keys.At(track, now, loops && !moves);
                    if (moves)
                        MoveRoot(m, state, node, *sequence, keys, track, { place_options, turn_options }, atom, pose);
                    if (Field<bool>(m, node, u"bZeroRootRotation"))
                        atom.turn = { 0, 0, 0, 1 };
                    if (Field<bool>(m, node, u"bZeroRootTranslation"))
                        atom.place = {};
                }
            }
        }

        // 82A901C0: the title's own kind can play several, one after another, and fade one out.
        void OfCustomSequence(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            ScriptObject* const sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
            const int32_t linkup = Field<int32_t>(m, node, u"AnimLinkupIndex");
            float &now = Field<float>(m, node, u"CurrentTime"), &before = Field<float>(m, node, u"PreviousTime");
            const ScriptArray& queue = Field<ScriptArray>(m, node, u"CustomSequenceQueue");
            const bool queued = Field<bool>(m, node, u"bUseBlendingQueue") && queue.count && !Field<bool>(m, node, u"bLooping");
            if (!Remembered(m, node, needed, pose))
            {
                for (int32_t i = 0; queued && i < queue.count; i++)
                {
                    const Members one = InList(m, node, u"CustomSequenceQueue", queue, i);
                    before = one.Get<float>(u"PreviousTime"), now = one.Get<float>(u"CurrentTime");
                    Field<bool>(m, node, u"bPlaying") = one.Get<bool>(u"bPlaying");
                    if (i == 0)
                    {
                        OfSequence(m, state, node, sequence, linkup, needed, pose);
                        continue;
                    }
                    const float whole = one.Get<float>(u"BlendTime"), part = whole > 0x1.5798eep-27f ? 1.0f - one.Get<float>(u"BlendTime2Go") / whole : 1.0f;
                    Pose next(pose.bones.size());
                    OfSequence(m, state, node, sequence, linkup, needed, next);
                    for (const uint8_t bone : needed)
                        Towards(pose.bones[bone], next.bones[bone], part);
                    Towards(pose.root, next.root, part);
                    pose.moves_root = next.moves_root;
                }
                if (!queued)
                    OfSequence(m, state, node, sequence, linkup, needed, pose);

                // The one before it, at the same part of its length.
                ScriptObject* old = Field<ScriptObject*>(m, node, u"OldAnimSeq");
                if (const int32_t old_linkup = Field<int32_t>(m, node, u"OldAnimLinkupIndex"); old && old_linkup != -1)
                {
                    const float is = now, was = before, length = sequence ? Field<float>(m, *sequence, u"SequenceLength") : 0.0f, old_length = Field<float>(m, *old, u"SequenceLength");
                    before = old_length * (length > 0x1.5798eep-27f ? was / length : 0.0f);
                    now = old_length * (length > 0x1.5798eep-27f ? is / length : 1.0f);
                    Pose other(pose.bones.size());
                    OfSequence(m, state, node, old, old_linkup, needed, other);
                    now = is, before = was;
                    pose.moves_root = other.moves_root;
                    const float part = Field<float>(m, node, u"SwitchAnimBlendTime2Go") / Field<float>(m, node, u"SwitchAnimBlendTime");
                    for (const uint8_t bone : needed)
                        Towards(pose.bones[bone], other.bones[bone], part);
                }
                Remember(m, node, needed, pose);
            }
            if (bool& keeps = Field<bool>(m, node, u"bKeepPreviousTime"))
            {
                before = now;
                if (queued)
                {
                    const Members last = InList(m, node, u"CustomSequenceQueue", queue, queue.count - 1);
                    last.Get<float>(u"PreviousTime") = last.Get<float>(u"CurrentTime");
                }
                keeps = false;
            }
        }

        // ---- Several nodes at once ----

        // Engine.AnimationUtils' AlphaBlendType: how a weight goes from 0 to 1.
        float Eased(float w, uint8_t type)
        {
            const auto power = [&](double by) { // 82353370
                const auto raised = [&](float x) { return float(Exp(double(float(Log(double(x * 2.0f)))) * by)); };
                return w < 0.5f ? raised(w) * 0.5f : LessMul(raised(1.0f - w), 0.5f, 1.0f);
            };
            float r = w;
            if (type == 1)
            {
                const float squared = w * w, cubed = squared * w;
                r = MulAdd(cubed, -2.0f, squared * 3.0f);
            }
            else if (type == 2)
                r = (float(Sin(double(float(double(w) * 3.141592653589793 - 1.57079632679)))) + 1.0f) * 0.5f;
            else if (type >= 3 && type <= 6)
                r = power(type - 1);
            else
                return w;
            return r >= 0.0f ? (r < 1.0f ? r : 1.0f) : 0.0f;
        }

        // A part of one that is put on top of another.
        void PutOnTop(BoneAtom& to, const BoneAtom& a, float weight)
        {
            const float left = 1.0f - weight;
            const Quaternion turn = Same({ 0.0f * left + a.turn.x * weight, 0.0f * left + a.turn.y * weight, 0.0f * left + a.turn.z * weight, (a.turn.w >= 0.0f ? 1.0f : -1.0f) * left + a.turn.w * weight });
            to.turn = Turned(turn, to.turn);
            to.place = { to.place.x + a.place.x * weight, to.place.y + a.place.y * weight, to.place.z + a.place.z * weight };
            to.scale = to.scale * (weight * (a.scale - 1.0f) + 1.0f);
        }

        // A child's pose, or that of the mesh at rest.
        void OfChild(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Members& child, const Bones& needed, Pose& pose)
        {
            ScriptObject* one = child.Get<ScriptObject*>(u"Anim");
            if (!one)
                return Rests(m, state, node, needed, pose);
            if (child.Get<bool>(u"bMirrorSkeleton"))
                throw NotWritten("an animation in a mirror");
            PoseOf(m, state, *one, needed, pose);
        }

        // 824F8970: the second child on top of the first.
        void OfAdditiveBlending(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            if (Remembered(m, node, needed, pose))
                return;
            const ScriptArray& children = Field<ScriptArray>(m, node, u"Children");
            const Members under = InList(m, node, u"Children", children, 0), top = InList(m, node, u"Children", children, 1);
            ScriptObject* one = top.Get<ScriptObject*>(u"Anim");
            const bool empty = one && Is(m, *one, u"Engine.AnimNodeSequence") && !Field<ScriptObject*>(m, *one, u"AnimSeq");
            const bool unseen = Field<bool>(m, node, u"bPassThroughWhenNotRendered") && !Field<bool>(m, MeshOf(m, node), u"bRecentlyRendered");
            if (top.Get<float>(u"Weight") < kSome || !one || empty || unseen)
                return OfChild(m, state, node, under, needed, pose);
            OfChild(m, state, node, under, needed, pose);
            Pose added(pose.bones.size());
            OfChild(m, state, node, top, needed, added);
            const float weight = Eased(Field<float>(m, node, u"Child2Weight"), Field<uint8_t>(m, node, u"BlendType"));
            for (const uint8_t bone : needed)
            {
                BoneAtom& to = pose.bones.at(bone);
                const BoneAtom& a = added.bones.at(bone);
                if (weight < 0x1.fffebp-1f)
                    PutOnTop(to, a, weight);
                else
                {
                    if (a.turn.w * a.turn.w < 1.0f)
                        to.turn = Turned(a.turn, to.turn);
                    to.place = to.place + a.place, to.scale = to.scale * a.scale;
                }
            }
            Remember(m, node, needed, pose);
        }

        // 824EE468: the second child for a part of the body.
        void OfBlendPerBone(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            if (Remembered(m, node, needed, pose))
                return;
            const ScriptArray &children = Field<ScriptArray>(m, node, u"Children"), &weights = Field<ScriptArray>(m, node, u"Child2PerBoneWeight"), &from_parents = Field<ScriptArray>(m, node, u"LocalToCompReqBones");
            const auto of = [&](int32_t i) { return InList(m, node, u"Children", children, i).Get<ScriptObject*>(u"Anim"); };
            const float whole = InList(m, node, u"Children", children, 1).Get<float>(u"Weight");
            if (!(whole > kSome))
                return of(0) ? PoseOf(m, state, *of(0), needed, pose) : Rests(m, state, node, needed, pose);
            const Skeleton& skeleton = SkeletonFor(m, state, node);
            const size_t count = pose.bones.size();
            Pose a(count), b(count);
            for (int32_t i = 0; i < 2; i++)
                if (of(i))
                    PoseOf(m, state, *of(i), needed, i ? b : a);
                else
                    Rest(m, state, node, needed, i ? b : a);
            // Where the parts meet, turns are mixed as they are seen from the mesh, not from the bone that carries them.
            Pose seen_a(count), seen_b(count), seen(count);
            std::vector<bool> known(count);
            const bool local = Field<bool>(m, node, u"bForceLocalSpaceBlend");
            int32_t next = 0;
            for (const uint8_t bone : needed)
            {
                if (bone >= weights.count)
                    throw ScriptError("a bone without a weight");
                const float weight = reinterpret_cast<const float*>(weights.data)[bone] * whole;
                const BoneAtom &one = a.bones.at(bone), &two = b.bones.at(bone);
                BoneAtom& to = pose.bones.at(bone);
                to = one;
                if (local || next >= from_parents.count || std::to_integer<uint8_t>(from_parents.data[next]) != bone)
                    Towards(to, two, weight);
                else
                {
                    next++;
                    seen_a.bones[bone] = one, seen_b.bones[bone] = two;
                    const int32_t parent = skeleton.parents.at(bone);
                    if (bone)
                    {
                        if (!known.at(size_t(parent)))
                            throw ScriptError("a bone whose parent has no pose");
                        seen_a.bones[bone] = Carried(seen_a.bones[size_t(parent)], one), seen_b.bones[bone] = Carried(seen_b.bones[size_t(parent)], two);
                    }
                    known[bone] = true;
                    Quaternion& turn = seen.bones[bone].turn;
                    if (!(weight > kSome))
                        turn = seen_a.bones[bone].turn;
                    else if (!(weight < 0x1.fffebp-1f))
                        turn = seen_b.bones[bone].turn;
                    else
                    {
                        BoneAtom mixed = Part(seen_a.bones[bone], 1.0f - weight);
                        AddPart(mixed, Part(seen_b.bones[bone], weight));
                        turn = Same(mixed.turn);
                    }
                    to.place = { weight * (two.place.x - one.place.x) + one.place.x, weight * (two.place.y - one.place.y) + one.place.y, weight * (two.place.z - one.place.z) + one.place.z };
                    to.scale = weight * (two.scale - one.scale) + one.scale;
                    to.turn = Turned(Back(bone ? seen.bones[size_t(parent)].turn : Quaternion{ 0, 0, 0, 1 }), turn);
                }
                if (bone)
                    continue;
                pose.moves_root = a.moves_root || b.moves_root;
                if (a.moves_root)
                {
                    pose.root = a.root;
                    if (b.moves_root)
                        Towards(pose.root, b.root, weight);
                }
                else if (b.moves_root)
                    pose.root = b.root;
            }
            Remember(m, node, needed, pose);
        }

        // Part of a turn, at an even speed. 82351088
        Quaternion PartOfTurn(const Quaternion& to, float part)
        {
            const Quaternion from{ 0.0f, 0.0f, 0.0f, 1.0f };
            const float dot = MulAdd(from.w, to.w, MulAdd(from.y, to.y, MulAdd(from.x, to.x, from.z * to.z)));
            const float along = dot >= 0.0f ? dot : -dot;
            float a = 1.0f - part, b = part;
            if (along < 0x1.fff2e4p-1f)
            {
                const float angle = float(Acos(double(along)));
                const float by = 1.0f / float(Sin(double(angle)));
                a = float(Sin(double((1.0f - part) * angle))) * by, b = float(Sin(double(angle * part))) * by;
            }
            if (!(dot >= 0.0f))
                b = -b;
            return { MulAdd(from.x, a, to.x * b), MulAdd(from.y, a, b * to.y), MulAdd(from.z, a, b * to.z), MulAdd(to.w, b, a * from.w) };
        }

        // Whether one of the branches of a tree has a say about a bone. 82AA0EA8
        bool IsInBranch(ScriptMachine& m, const Skeleton& skeleton, ScriptObject& tree, const Members& branch, int32_t bone)
        {
            const ScriptArray& listed = branch.Get<ScriptArray>(u"BonesToBlend");
            if (listed.count > 0)
            {
                const ObjectVariable& element = *ElementOf(m, tree, u"SubTreeInfos").structure->by_name.at({ m.World().Names().Index(u"BonesToBlend"), 0 })->element;
                const uint32_t at = element.structure->by_name.at({ m.World().Names().Index(u"BoneIndex"), 0 })->offset;
                for (int32_t i = listed.count; i-- > 0;)
                    if (*reinterpret_cast<const int32_t*>(listed.data + size_t(i) * element.element_size + at) == bone)
                        return true;
                return false;
            }
            const int32_t start = branch.Get<int32_t>(u"StartBoneIndex");
            if (start == -1)
                return true;
            bool under = false;
            if (bone >= start)
                for (; bone && !(under = bone == start);)
                    bone = skeleton.parents.at(size_t(bone));
            return under != branch.Get<bool>(u"bIgnoreChildBones");
        }

        // What one branch of a tree adds to the pose. 82AA0C98
        void AddBranch(ScriptMachine& m, const EngineState& state, ScriptObject& tree, int32_t branch, float weight, const Bones& needed, Pose& pose)
        {
            const ScriptArray &children = Field<ScriptArray>(m, tree, u"Children"), &infos = Field<ScriptArray>(m, tree, u"SubTreeInfos");
            if (branch < 0 || branch >= children.count)
                return;
            const Members info = InList(m, tree, u"SubTreeInfos", infos, branch);
            const Skeleton& skeleton = SkeletonFor(m, state, tree);
            const bool on_top = info.Get<bool>(u"bAdditiveBlend"), mixes_root = info.Get<bool>(u"bBlendRootMotion"), all = !(weight < 0x1.fff2e48e8a71ep-1);
            Pose one(pose.bones.size());
            one.root = {};
            if (ScriptObject* anim = InList(m, tree, u"Children", children, branch).Get<ScriptObject*>(u"Anim"))
                PoseOf(m, state, *anim, needed, one);
            else if (on_top)
                for (const uint8_t bone : needed)
                    one.bones.at(bone) = {};
            else
                Rest(m, state, tree, needed, one);

            const auto put_on_top = [](BoneAtom& to, const BoneAtom& a) { to.turn = Turned(a.turn, to.turn), to.place = to.place + a.place; }; // which leaves its size
            const auto part_on_top = [&](BoneAtom& to, const BoneAtom& a) {
                to.turn = Turned(PartOfTurn(a.turn, weight), to.turn);
                to.place = { to.place.x + a.place.x * weight, to.place.y + a.place.y * weight, to.place.z + a.place.z * weight };
            };
            for (const uint8_t bone : needed)
            {
                if (!IsInBranch(m, skeleton, tree, info, bone))
                    continue;
                BoneAtom& to = pose.bones.at(bone);
                const BoneAtom& a = one.bones.at(bone);
                const bool full = all || (!bone && !mixes_root);
                if (on_top)
                    full ? put_on_top(to, a) : part_on_top(to, a);
                else if (full)
                    to = a;
                else
                    Towards(to, a, weight);
            }
            if (!one.moves_root)
                return;
            const bool part = !all && mixes_root;
            if (!on_top)
            {
                if (part)
                {
                    if (!pose.moves_root)
                        pose.root = {};
                    Towards(pose.root, one.root, weight);
                }
                else
                    pose.root = one.root;
            }
            else if (pose.moves_root)
                part ? part_on_top(pose.root, one.root) : put_on_top(pose.root, one.root);
            else if (part)
                pose.root = { PartOfTurn(one.root.turn, weight), { one.root.place.x * weight, one.root.place.y * weight, one.root.place.z * weight }, pose.root.scale };
            else
                pose.root = one.root;
            pose.moves_root = true;
        }

        // The stages that are being asked, with what they have so far: a branch may ask its stage for that.
        struct Asked
        {
            const ScriptObject* stage;
            const Pose* pose;
        };
        thread_local std::vector<Asked> t_asked;

        // 82A9B198: the branches of the trees that are on the stage, one after another.
        void OfStage(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            for (const Asked& asked : t_asked)
                if (asked.stage == &node)
                {
                    if (asked.pose != &pose)
                        pose = *asked.pose;
                    return;
                }
            const ScriptArray& parents = Field<ScriptArray>(m, node, u"ParentNodes");
            ScriptObject* parent = parents.count ? *reinterpret_cast<ScriptObject* const*>(parents.data) : nullptr;
            if (!parent)
                return;
            float& whole = Field<float>(m, node, u"m_Weight");
            const bool first_stage = Is(m, *parent, u"OurGameAnim.CustomAnimTree");
            if (first_stage)
                whole = 1.0f;
            else if (whole < kSome)
                return;
            bool any = !first_stage; // there is something below
            {
                struct Entry
                {
                    Entry(const ScriptObject& node, const Pose& pose) { t_asked.push_back({ &node, &pose }); }
                    ~Entry() { t_asked.pop_back(); }
                } entry(node, pose);
                const ScriptArray &active = Field<ScriptArray>(m, node, u"ActiveChild"), &children = Field<ScriptArray>(m, node, u"Children");
                for (int32_t i = 0; i < active.count; i++)
                {
                    const Members one = InList(m, node, u"ActiveChild", active, i);
                    const int32_t index = one.Get<int32_t>(u"Index");
                    if (index < 0 || index >= children.count)
                        continue;
                    ScriptObject* tree = InList(m, node, u"Children", children, index).Get<ScriptObject*>(u"Anim");
                    if (!tree || !Is(m, *tree, u"OurGameAnim.AnimSubTreeNode"))
                        continue;
                    float weight = 1.0f;
                    if (any)
                    {
                        weight = one.Get<float>(u"BlendWeight");
                        if (weight > 0.0f && weight < 1.0f)
                            weight = Eased(weight, one.Get<uint8_t>(u"BlendType"));
                    }
                    weight = whole * weight;
                    if (!(weight > kSome))
                        continue;
                    AddBranch(m, state, *tree, one.Get<int32_t>(u"LinkIndex"), weight, needed, pose);
                    any = true;
                }
            }
            if (!any)
                Rests(m, state, node, needed, pose);
            ScriptObject* now = Field<ScriptObject*>(m, node, u"m_TransitionState");
            if (!now)
                now = Field<ScriptObject*>(m, node, u"m_ActiveState");
            if (now)
                for (const char16_t* cls : { u"SHGame.AnimStateActionPoint", u"SHGame.AnimStateAttack", u"SHGame.AnimStatePickUp", u"SHGame.AnimStateTrajectory" }) // function 312
                    if (Is(m, *now, cls))
                        throw NotWritten("what the state of a stage does to the pose");

            const ScriptArray& kept = Field<ScriptArray>(m, node, u"BonesToStore");
            for (int32_t i = 0; i < kept.count; i++)
            {
                const Members one = InList(m, node, u"BonesToStore", kept, i);
                const ScriptName name = one.Get<ScriptName>(u"BoneName");
                ScriptObject* mesh = Field<ScriptObject*>(m, MeshOf(m, node), u"SkeletalMesh");
                int32_t bone = name == ScriptName{} || !mesh ? -1 : BoneNamed(state, mesh, name);
                if (bone == -1)
                    continue;
                const Skeleton& skeleton = SkeletonFor(m, state, node);
                Matrix at; // 82AB2098
                for (size_t k = 0; k < 4; k++)
                    at.m[k][k] = 1.0f;
                for (;; bone = skeleton.parents.at(size_t(bone)))
                {
                    const BoneAtom& a = pose.bones.at(size_t(bone));
                    at = at * ToMatrix(a.turn, a.place, a.scale);
                    if (!bone)
                        break;
                }
                one.Get<BoneAtom>(u"BoneAtom") = { ToQuaternion(at), { at.m[3][0], at.m[3][1], at.m[3][2] }, 1.0f };
            }
        }

        // 82AA53F8: one stage after another, then what is left of the pose before the last sudden change.
        void OfCustomTree(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            const auto stage = [&](ScriptObject& of, bool last) -> ScriptObject* {
                const ScriptArray& children = Field<ScriptArray>(m, of, u"Children");
                ScriptObject* next = children.count ? InList(m, of, u"Children", children, last ? children.count - 1 : 0).Get<ScriptObject*>(u"Anim") : nullptr;
                return next && Is(m, *next, u"OurGameAnim.AnimStageNode") ? next : nullptr;
            };
            ScriptObject* one = stage(node, false);
            if (!one)
                Rests(m, state, node, needed, pose);
            for (; one; one = stage(*one, true))
                OfStage(m, state, *one, needed, pose);

            ScriptArray& before = Field<ScriptArray>(m, node, u"GlobalBlendAtoms");
            if (before.count <= 0)
                return;
            float& left = Field<float>(m, node, u"GlobalTime2Blend");
            const float seconds = Field<float>(m, *Steps::WorldInfo(state), u"DeltaSeconds");
            if (!(left > seconds))
                return ResizeArray(ElementOf(m, node, u"GlobalBlendAtoms"), before, 0);
            left = left - seconds;
            const float part = left / Field<float>(m, node, u"GlobalBlendTime");
            for (const uint8_t bone : needed)
            {
                if (bone >= before.count)
                    throw ScriptError("a bone without a pose to come from");
                Towards(pose.bones.at(bone), reinterpret_cast<const BoneAtom*>(before.data)[bone], part);
            }
        }

        // 824EA5A8
        void OfChildren(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            if (Remembered(m, node, needed, pose))
                return;
            const ScriptArray& children = Field<ScriptArray>(m, node, u"Children");
            const auto child = [&](int32_t i) { return InList(m, node, u"Children", children, i); };
            if (!children.count)
                return Rests(m, state, node, needed, pose);
            const auto of = [&](int32_t i, Pose& to) { // function 436, 824EB478
                if (child(i).Get<bool>(u"bMirrorSkeleton"))
                    throw NotWritten("an animation in a mirror");
                PoseOf(m, state, *child(i).Get<ScriptObject*>(u"Anim"), needed, to);
            };
            const uint8_t blend = Field<uint8_t>(m, node, u"BlendType");
            int32_t mixed = 0, last = -1, last_added = -1;
            for (int32_t i = 0; i < children.count; i++)
                if (child(i).Get<float>(u"Weight") > kSome)
                {
                    if (child(i).Get<bool>(u"bIsAdditive"))
                        last_added = i;
                    else
                        last = i, mixed++;
                }
            if (mixed == 1)
            {
                if (child(last).Get<ScriptObject*>(u"Anim"))
                    of(last, pose);
                else
                    Rests(m, state, node, needed, pose);
            }
            else
            {
                float sum = 0.0f;
                for (int32_t i = 0; i < children.count; i++)
                {
                    float& weight = child(i).Get<float>(u"BlendWeight");
                    weight = 0.0f;
                    if (const float w = child(i).Get<float>(u"Weight"); !child(i).Get<bool>(u"bIsAdditive") && w > kSome)
                        weight = Eased(w, blend), sum = weight + sum;
                }
                if (blend && sum > kSome && std::fabs(sum - 1.0f) > kSome)
                    for (int32_t i = 0; i < children.count; i++)
                        if (float& weight = child(i).Get<float>(u"BlendWeight"); !child(i).Get<bool>(u"bIsAdditive") && weight > kSome)
                            weight = weight * (1.0f / sum);

                pose.moves_root = false;
                bool first = true;
                float moving = 0.0f; // the weights of those that move the root
                Pose one(pose.bones.size());
                for (int32_t i = 0; i <= last; i++)
                {
                    const Members c = child(i);
                    const float weight = c.Get<float>(u"BlendWeight");
                    if (c.Get<bool>(u"bIsAdditive") || !(weight > kSome))
                        continue;
                    if (c.Get<ScriptObject*>(u"Anim"))
                    {
                        one.root = c.Get<BoneAtom>(u"RootMotion"); // which stays when nothing moves the root
                        of(i, one);
                        if (one.moves_root)
                            pose.moves_root = true, moving = moving + weight;
                    }
                    else
                        Rests(m, state, node, needed, one);
                    c.Get<BoneAtom>(u"RootMotion") = one.root, c.Get<int32_t>(u"bHasRootMotion") = one.moves_root;
                    for (const uint8_t bone : needed)
                        if (first)
                            pose.bones.at(bone) = Part(one.bones.at(bone), weight);
                        else
                            AddPart(pose.bones[bone], Part(one.bones.at(bone), weight));
                    first = false;
                }
                for (const uint8_t bone : needed)
                    pose.bones[bone].turn = Same(pose.bones[bone].turn);
                if (pose.moves_root)
                {
                    float by = 1.0f / moving;
                    for (int k = 0; k < 2; k++)
                        by = by * (1.0f - moving * by) + by;
                    first = true;
                    for (int32_t i = 0; i <= last; i++)
                        if (const Members c = child(i); !c.Get<bool>(u"bIsAdditive") && c.Get<float>(u"BlendWeight") > kSome && c.Get<int32_t>(u"bHasRootMotion"))
                        {
                            const BoneAtom part = Part(c.Get<BoneAtom>(u"RootMotion"), c.Get<float>(u"BlendWeight") * by);
                            if (first)
                                pose.root = part;
                            else
                                AddPart(pose.root, part);
                            first = false;
                        }
                    pose.root.turn = Same(pose.root.turn);
                }
            }

            // Those that are put on top of the others.
            for (int32_t i = 0; i <= last_added; i++)
            {
                const Members c = child(i);
                if (!c.Get<bool>(u"bIsAdditive"))
                    continue;
                float& weight = c.Get<float>(u"BlendWeight");
                weight = 0.0f;
                if (const float w = c.Get<float>(u"Weight"); w > kSome)
                    weight = Eased(w, blend);
                if (!(weight > kSome) || !c.Get<ScriptObject*>(u"Anim"))
                    continue;
                Pose one(pose.bones.size());
                one.root = c.Get<BoneAtom>(u"RootMotion");
                of(i, one);
                c.Get<BoneAtom>(u"RootMotion") = one.root, c.Get<int32_t>(u"bHasRootMotion") = one.moves_root;
                for (const uint8_t bone : needed)
                    PutOnTop(pose.bones.at(bone), one.bones.at(bone), weight);
                if (one.moves_root)
                {
                    if (!pose.moves_root)
                        pose.root = {}, pose.moves_root = true;
                    const BoneAtom part = Part(one.root, weight);
                    pose.root.place = { pose.root.place.x + part.place.x, pose.root.place.y + part.place.y, pose.root.place.z + part.place.z };
                    pose.root.scale = pose.root.scale * part.scale;
                    if (part.turn.w * part.turn.w < 1.0f)
                        pose.root.turn = Turned(part.turn, pose.root.turn);
                }
            }
            Remember(m, node, needed, pose);
        }

        // 82A8B908: one of two, to the left and to the right.
        void OfAngularVelocity(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            const float speed = Field<float>(m, node, u"BlendValue");
            ScriptObject* one = nullptr;
            if (std::fabs(speed) > 0x1.5798eep-27f)
                one = InList(m, node, u"Children", Field<ScriptArray>(m, node, u"Children"), speed > 0.0f ? 1 : 0).Get<ScriptObject*>(u"Anim");
            if (one)
                PoseOf(m, state, *one, needed, pose);
            for (const uint8_t bone : needed)
                if (one)
                    Towards(pose.bones.at(bone), {}, 1.0f - std::fabs(speed));
                else
                    pose.bones.at(bone) = {};
        }

        // 82A8BFE0: mixed, and only a part of that.
        void OfDirection(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            OfChildren(m, state, node, needed, pose);
            const float part = Field<float>(m, node, u"Scale");
            if (!Field<bool>(m, node, u"bUseScale") || !(part < 0x1.fff2e48e8a71ep-1))
                return;
            for (const uint8_t bone : needed)
            {
                BoneAtom& to = pose.bones[bone];
                if (part > 0x1.a36e2eb1c432dp-14)
                    to.turn = PartOfTurn(to.turn, part), to.place = { to.place.x * part, to.place.y * part, to.place.z * part };
                else
                    to = {};
            }
        }

        // What a node that turns its actor has turned so far, as a whole and as much of it as the node counted: the hip makes up for the difference.
        void Lag(ScriptMachine& m, ScriptObject& node, bool goes_on, const Quaternion& by, Quaternion& hip)
        {
            Quaternion &whole = Field<Quaternion>(m, node, u"AccRootRotation"), &counted = Field<Quaternion>(m, node, u"AccBlendedRootRotation");
            const float weight = Field<float>(m, node, u"NodeTotalWeight");
            if (goes_on)
                whole = Turned(whole, by), counted = Turned(counted, PartOfTurn(by, weight));
            hip = Turned(hip, PartOfTurn(Turned(counted, Back(whole)), 1.0f - weight));
        }

        // 82A8E0F0: animations that turn on the spot, by 90 and by 180 degrees to both sides.
        void OfTurn(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            const bool asked = Field<int32_t>(m, node, u"NodeCachedAtomsTag") == Field<int32_t>(m, MeshOf(m, node), u"CachedAtomsTag");
            OfChildren(m, state, node, needed, pose);
            if (!Field<bool>(m, node, u"bProcessTurnNodeExists"))
            {
                if (pose.moves_root && Field<float>(m, node, u"NodeTotalWeight") < 1.0f)
                    Lag(m, node, !asked, pose.root.turn, pose.bones.at(0).turn);
                return;
            }
            // Another node takes the turn from the hip. Turns by half a turn go to the side that they are meant for.
            const ScriptArray& children = Field<ScriptArray>(m, node, u"Children");
            float whole = 0.0f;
            Rotator sum;
            for (int32_t i = 0; i < children.count; i++)
            {
                const Members child = InList(m, node, u"Children", children, i);
                const float weight = child.Get<float>(u"Weight");
                ScriptObject* one = child.Get<ScriptObject*>(u"Anim");
                if (!(weight > kSome) || !one || !Is(m, *one, u"Engine.AnimNodeSequence"))
                    continue;
                ScriptObject* sequence = Field<ScriptObject*>(m, *one, u"AnimSeq");
                if (!sequence)
                    continue;
                Rotator hip = ToMatrix(AnimationKeys(m, *sequence).At(0, Field<float>(m, *one, u"CurrentTime"), false).turn).ToRotator();
                const float degrees = float(hip.yaw) * 0x1.68p-8f;
                if (i == 2 && degrees > 160.0f)
                    hip.yaw = -32768;
                else if (i == 4 && degrees < -160.0f)
                    hip.yaw = 32768;
                whole = weight + whole;
                sum.roll += int32_t(float(hip.roll) * weight), sum.pitch += int32_t(float(hip.pitch) * weight), sum.yaw += int32_t(float(hip.yaw) * weight);
            }
            if (!(whole > kSome))
                return;
            const float by = 1.0f / whole;
            const auto one = [&](int32_t angle) { return int32_t(int16_t(int32_t(float(angle) * by))); }; // within half a turn of 0
            pose.bones.at(0).turn = ToQuaternion(Matrix::FromRotationAndOrigin({ one(sum.pitch), one(sum.yaw), one(sum.roll) }, {}));
        }

        // 82A933E0: what turns the hip turns the actor instead.
        void OfProcessTurn(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            const bool asked = Field<int32_t>(m, node, u"NodeCachedAtomsTag") == Field<int32_t>(m, MeshOf(m, node), u"CachedAtomsTag");
            OfChildren(m, state, node, needed, pose);
            BoneAtom &hip = pose.bones.at(0), &way = Field<BoneAtom>(m, node, u"RootMotionDeltaCached"), &kept = Field<BoneAtom>(m, node, u"RootAtomCached");
            pose.moves_root = true;
            if (asked)
            {
                pose.root = way, hip = kept;
                return;
            }
            BoneAtom& before = Field<BoneAtom>(m, node, u"PreviousRootAtom");
            pose.root.place = {};
            const int32_t yaw = ToMatrix(Turned(hip.turn, Back(before.turn))).ToRotator().yaw;
            pose.root.turn = Same(ToQuaternion(Matrix::FromRotationAndOrigin({ 0, yaw, 0 }, {})));
            before = hip;
            hip = SkeletonFor(m, state, node).rest.at(0), hip.scale = 1.0f;
            if (Field<float>(m, node, u"NodeTotalWeight") < 1.0f)
                Lag(m, node, true, pose.root.turn, hip.turn);
            way = pose.root, kept = hip;
            Field<int32_t>(m, node, u"NodeCachedAtomsTag") = Field<int32_t>(m, MeshOf(m, node), u"CachedAtomsTag");
        }

        // ---- Animations that point somewhere ----

        // How the stage that a node is on turns the actor at this moment, or null. 82A9A420
        const Quaternion* TurnedByStage(ScriptMachine& m, ScriptObject& node)
        {
            for (ScriptObject* n = &node; n;)
            {
                if (Is(m, *n, u"OurGameAnim.AnimStageNode"))
                {
                    for (const Asked& asked : t_asked)
                        if (asked.stage == n)
                            return asked.pose->moves_root ? &asked.pose->root.turn : nullptr;
                    return nullptr;
                }
                const ScriptArray& parents = Field<ScriptArray>(m, *n, u"ParentNodes");
                n = parents.count ? reinterpret_cast<ScriptObject* const*>(parents.data)[0] : nullptr;
            }
            return nullptr;
        }

        // A bone in an animation, or at rest if the animation does not have it.
        class Stored
        {
        public:
            Stored(ScriptMachine& m, const EngineState& state, ScriptObject& node, ScriptObject* sequence, int32_t linkup, float part)
                : m_keys(m, sequence ? *sequence : throw ScriptError("a node that points somewhere without an animation")), m_time(Field<float>(m, *sequence, u"SequenceLength") * part),
                  m_added(Field<bool>(m, *sequence, u"bIsAdditive")), m_rest(SkeletonFor(m, state, node).rest)
            {
                ScriptObject& set = *Field<ScriptObject*>(m, *sequence, u"Outer");
                const ScriptArray& linkups = Field<ScriptArray>(m, set, u"LinkupCache");
                if (linkup < 0 || linkup >= linkups.count)
                    throw ScriptError("a set of animations that does not know its mesh");
                if (Field<bool>(m, MeshOf(m, node), u"bUseRawData"))
                    throw NotWritten("animations that are not compressed");
                m_tracks = &InList(m, set, u"LinkupCache", linkups, linkup).Get<ScriptArray>(u"BoneToTrackTable");
            }
            int32_t Track(uint8_t bone) const
            {
                if (bone >= m_tracks->count)
                    throw ScriptError("a bone that a set of animations does not know");
                return reinterpret_cast<const int32_t*>(m_tracks->data)[bone];
            }
            BoneAtom Key(uint8_t bone, int32_t track) const
            {
                BoneAtom atom = m_keys.At(track, m_time, false);
                if (bone) // turns are stored the other way round, but for the root's
                    atom.turn.w = -atom.turn.w;
                return atom;
            }
            BoneAtom At(uint8_t bone) const { return Track(bone) != -1 ? Key(bone, Track(bone)) : m_added ? BoneAtom{} : Resting(bone); }
            BoneAtom Resting(uint8_t bone) const { return { m_rest.at(bone).turn, m_rest.at(bone).place, 1.0f }; }

        private:
            AnimationKeys m_keys;
            float m_time;
            bool m_added;
            const std::vector<BoneAtom>& m_rest;
            const ScriptArray* m_tracks;
        };

        // The last pose, for as long as it points to the same place.
        void Keep(ScriptMachine& m, ScriptObject& node, const Pose& pose)
        {
            ScriptArray& kept = Field<ScriptArray>(m, node, u"CachedBoneAtoms");
            ResizeArray(ElementOf(m, node, u"CachedBoneAtoms"), kept, int32_t(pose.bones.size()));
            std::memcpy(kept.data, pose.bones.data(), pose.bones.size() * sizeof(BoneAtom));
            Field<bool>(m, node, u"bCached") = true;
        }
        void Kept(ScriptMachine& m, ScriptObject& node, Pose& pose)
        {
            const ScriptArray& kept = Field<ScriptArray>(m, node, u"CachedBoneAtoms");
            const BoneAtom* first = reinterpret_cast<const BoneAtom*>(kept.data);
            pose.bones.assign(first, first + std::max(kept.count, 0));
        }

        // 82A93B28: nine animations in a square, from the left to the right and from up to down.
        void OfSquare(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            float &u = Field<float>(m, node, u"U"), &v = Field<float>(m, node, u"V");
            const float before_u = u, before_v = v;
            if (Is(m, node, u"SHGame.AnimNodeLook"))
                FollowLook(m, state, node, Field<float>(m, node, u"DeltaTime"), TurnedByStage(m, node));
            bool& cached = Field<bool>(m, node, u"bCached");
            constexpr double kStill = 0x1.a36e2eb1c432dp-14;
            const bool keeps = Field<bool>(m, node, u"bEnableCaching"), valid = Field<bool>(m, node, u"m_Valid");
            cached = keeps && cached && std::fabs(u - before_u) < kStill && std::fabs(v - before_v) < kStill;
            if (valid && !cached)
            {
                // The middle one and its three neighbours on the side that it points to.
                u = u < 0.0f ? (u < -1.0f ? -1.0f : u) : u > 1.0f ? 1.0f : u;
                v = v < 0.0f ? (v < -1.0f ? -1.0f : v) : v > 1.0f ? 1.0f : v;
                const int32_t across = u < 0.0f ? -3 : 3, down = v < 0.0f ? 1 : -1;
                const float part_u = u < 0.0f ? -u : u, part_v = v < 0.0f ? -v : v;
                const std::array<int32_t, 4> which{ 4, 4 + across, 4 + down, 4 + across + down };
                const auto mix = [&](const std::array<BoneAtom, 4>& four) {
                    BoneAtom to = four[0], other = four[2];
                    Towards(to, four[1], part_u), Towards(other, four[3], part_u), Towards(to, other, part_v);
                    return to;
                };
                if (Field<bool>(m, node, u"bPosesOnly"))
                {
                    const ScriptArray& all = Field<ScriptArray>(m, node, u"m_BoneAtoms");
                    const size_t count = SkeletonFor(m, state, node).rest.size();
                    if (size_t(std::max(all.count, 0)) < count * 9)
                        throw ScriptError("a square of poses with some missing");
                    for (const uint8_t bone : needed)
                    {
                        std::array<BoneAtom, 4> four;
                        for (size_t i = 0; i < 4; i++)
                            four[i] = reinterpret_cast<const BoneAtom*>(all.data)[size_t(which[i]) * count + bone];
                        pose.bones.at(bone) = mix(four);
                    }
                }
                else
                {
                    const ObjectVariable& all = *m.Use(&node)->type->by_name.at({ m.World().Names().Index(u"m_AnimSequences"), 0 });
                    const float part = Field<float>(m, node, u"m_Time") / Field<float>(m, node, u"m_MaxAnimSeqTime");
                    const bool added = Field<bool>(m, node, u"bAdditiveBlend");
                    const int32_t linkup = Field<int32_t>(m, node, u"m_AnimLinkupIndex");
                    std::vector<Stored> four;
                    for (const int32_t i : which)
                        four.emplace_back(m, state, node, *reinterpret_cast<ScriptObject**>(node.data + all.offset + size_t(i) * all.element_size), linkup, part);
                    for (const uint8_t bone : needed)
                    {
                        BoneAtom& to = pose.bones.at(bone);
                        const int32_t track = four[0].Track(bone);
                        if (track == -1)
                        {
                            to = added ? BoneAtom{} : four[0].Resting(bone);
                            continue;
                        }
                        const BoneAtom middle = four[0].Key(bone, track);
                        to = mix({ middle, four[1].Key(bone, track), four[2].Key(bone, track), four[3].Key(bone, track) });
                        if (added)
                            to = { Turned(to.turn, Back(middle.turn)), { to.place.x - middle.place.x, to.place.y - middle.place.y, to.place.z - middle.place.z }, 1.0f };
                    }
                }
                if (keeps)
                    Keep(m, node, pose);
            }
            else if (cached)
                Kept(m, node, pose);
            else
                for (const uint8_t bone : needed)
                    pose.bones.at(bone) = {};
            pose.root = {}, pose.moves_root = false;
        }

        // 82A95A70: any number of animations from the left to the right, each with one for up and one for down.
        void OfAim(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            const Aim aim = FollowAim(m, state, node, Field<float>(m, node, u"DeltaTime"), TurnedByStage(m, node));
            const bool added = Field<bool>(m, node, u"bAdditive");
            if (!Field<bool>(m, node, u"bValid"))
            {
                if (!added)
                    return Rest(m, state, node, needed, pose);
                for (const uint8_t bone : needed)
                    pose.bones.at(bone) = {};
                return;
            }
            if (Field<bool>(m, node, u"bCached"))
                return Kept(m, node, pose);
            const float length = Field<float>(m, node, u"MaxAnimSeqLength"), part = double(length) > 0x1.5798ee2308c3ap-27 ? Field<float>(m, node, u"Time") / length : 0.0f;
            const ScriptArray &all = Field<ScriptArray>(m, node, u"Animations"), &sorted = Field<ScriptArray>(m, node, u"SortedAnimations");
            const auto entry = [&](int32_t i) { return InList(m, node, u"Animations", all, reinterpret_cast<const int32_t*>(sorted.data)[i]); };

            // 82A96180
            const auto show = [&](const Members& e, Pose& to) {
                const bool up = aim.pitch > 0.0f;
                const float end = e.Get<float>(up ? u"PitchUp" : u"PitchDown");
                float weight = (up ? double(end) > 0x1.5798ee2308c3ap-27 : double(end) < -0x1.5798ee2308c3ap-27) ? aim.pitch / end : 0.0f;
                weight = weight < 0.0f ? 0.0f : weight < 1.0f ? weight : 1.0f;
                const Stored middle(m, state, node, e.Get<ScriptObject*>(u"AnimSeqCenter"), e.Get<int32_t>(u"AnimLinkupIndexCenter"), part);
                const Stored other(m, state, node, e.Get<ScriptObject*>(up ? u"AnimSeqUp" : u"AnimSeqDown"), e.Get<int32_t>(up ? u"AnimLinkupIndexUp" : u"AnimLinkupIndexDown"), part);
                for (const uint8_t bone : needed)
                {
                    BoneAtom& atom = to.bones.at(bone);
                    atom = weight > 0.0f && !(weight < 1.0f) ? other.At(bone) : middle.At(bone);
                    if (weight > 0.0f && weight < 1.0f)
                        Towards(atom, other.At(bone), weight);
                }
            };
            if (sorted.count <= 0)
                throw ScriptError("a node that points somewhere without animations");
            int32_t next = 0;
            while (next < sorted.count && !(entry(next).Get<float>(u"Yaw") > aim.yaw))
                next++;
            const int32_t before = std::max(next - 1, 0);
            next = std::min(next, sorted.count - 1);
            const float from = entry(before).Get<float>(u"Yaw"), gap = entry(next).Get<float>(u"Yaw") - from;
            const float weight = double(gap) > 0x1.5798ee2308c3ap-27 ? (aim.yaw - from) / gap : 0.0f;
            show(entry(weight >= 1.0f ? next : before), pose);
            if (weight > 0.0f && weight < 1.0f)
            {
                Pose other(pose.bones.size());
                show(entry(next), other);
                for (const uint8_t bone : needed)
                    Towards(pose.bones[bone], other.bones[bone], weight);
            }
            ScriptObject* const reference = Field<ScriptObject*>(m, node, u"ReferenceAnimSeq");
            const int32_t linkup = Field<int32_t>(m, node, u"ReferenceAnimLinkupIndex");
            if (added && reference && linkup != -1)
            {
                const Stored stored(m, state, node, reference, linkup, part);
                for (const uint8_t bone : needed)
                {
                    const BoneAtom is = stored.Track(bone) != -1 ? stored.Key(bone, stored.Track(bone)) : stored.Resting(bone);
                    BoneAtom& to = pose.bones[bone];
                    to.turn = Turned(to.turn, Back(is.turn)), to.place = { to.place.x - is.place.x, to.place.y - is.place.y, to.place.z - is.place.z };
                }
            }
            if (Field<bool>(m, node, u"bEnableCaching"))
                Keep(m, node, pose);
        }

        // 82C71020: walking to one of the four sides, with an animation on top that leads it to where the person really goes.
        void OfSide(ScriptMachine& m, const EngineState& state, ScriptObject& node, int32_t side, const Bones& needed, Pose& pose)
        {
            const ScriptArray& children = Field<ScriptArray>(m, node, u"Children");
            const Members under = InList(m, node, u"Children", children, side), top = InList(m, node, u"Children", children, side + 4);
            OfChild(m, state, node, under, needed, pose);
            Pose lead(pose.bones.size());
            lead.root = top.Get<BoneAtom>(u"RootMotion"), lead.moves_root = top.Get<int32_t>(u"bHasRootMotion") != 0;
            OfChild(m, state, node, top, needed, lead);
            top.Get<BoneAtom>(u"RootMotion") = lead.root, top.Get<int32_t>(u"bHasRootMotion") = lead.moves_root;
            for (const uint8_t bone : needed)
            {
                BoneAtom& to = pose.bones.at(bone);
                const BoneAtom& a = lead.bones.at(bone);
                if (a.turn.w * a.turn.w < 1.0f)
                    to.turn = Turned(a.turn, to.turn);
                to.place = to.place + a.place, to.scale = a.scale * to.scale;
            }
            if (lead.root.turn.w * lead.root.turn.w < 0x1.fffebp-1f)
                pose.bones.at(0).turn = Turned(lead.root.turn, pose.bones[0].turn), pose.root.place = Turned(lead.root.turn, pose.root.place);

            Quaternion& off = Field<Quaternion>(m, node, u"MoveErrorFeedback");
            if (Field<int32_t>(m, node, u"CurrentStrafeZone") != side)
                off = { 0.0f, 0.0f, 0.0f, 1.0f };
            else if (Field<bool>(m, node, u"HasMove"))
            {
                Vector is = pose.root.place, wanted = Field<Vector>(m, node, u"RawMoveDirection");
                is.Normalize(0x1.5798eep-27f), wanted.Normalize(0x1.5798eep-27f);
                const float angle = float(Acos(double(MulAdd(is.x, wanted.x, MulAdd(is.z, wanted.z, is.y * wanted.y)))));
                Vector axis{ MulSub(is.z, wanted.y, wanted.z * is.y), MulSub(wanted.z, is.x, is.z * wanted.x), MulSub(is.y, wanted.x, wanted.y * is.x) };
                axis.Normalize(0x1.5798eep-27f);
                const float by = Field<float>(m, node, u"FeedbackScale") * angle, most = 0x1.921cacp+0f;
                const double half = double(-(by - most >= 0.0f ? most : by) * 0.5f);
                const float s = float(Sin(half));
                off = { axis.x * s, axis.y * s, axis.z * s, float(Cos(half)) };
            }
        }

        // 82C71620
        void OfStrafe(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
        {
            if (Remembered(m, node, needed, pose))
                return;
            const ScriptArray& children = Field<ScriptArray>(m, node, u"Children");
            const auto child = [&](int32_t i) { return InList(m, node, u"Children", children, i); };
            pose.moves_root = true;
            std::vector<int32_t> sides;
            for (int32_t i = 0; i < 4; i++)
                if (child(i).Get<float>(u"Weight") > kSome)
                    sides.push_back(i);
            if (sides.size() == 1)
                OfSide(m, state, node, sides[0], needed, pose);
            else
            {
                for (size_t i = 0; i < sides.size(); i++)
                {
                    const Members c = child(sides[i]);
                    Pose one(pose.bones.size());
                    one.root = c.Get<BoneAtom>(u"RootMotion"), one.moves_root = c.Get<int32_t>(u"bHasRootMotion") != 0;
                    OfSide(m, state, node, sides[i], needed, one);
                    c.Get<BoneAtom>(u"RootMotion") = one.root, c.Get<int32_t>(u"bHasRootMotion") = one.moves_root;
                    const float weight = c.Get<float>(u"Weight");
                    for (const uint8_t bone : needed)
                        if (i)
                            AddPart(pose.bones.at(bone), Part(one.bones.at(bone), weight));
                        else
                            pose.bones.at(bone) = Part(one.bones.at(bone), weight);
                    if (i)
                        AddPart(pose.root, Part(one.root, weight));
                    else
                        pose.root = Part(one.root, weight);
                }
                for (const uint8_t bone : needed)
                    pose.bones[bone].turn = Same(pose.bones[bone].turn);
                pose.root.turn = Same(pose.root.turn);
            }
            Remember(m, node, needed, pose);
        }
    }

    std::vector<BoneAtom> BeginningsOf(ScriptMachine& m, const EngineState& state, ScriptObject& node, ScriptObject* const* nine, int32_t linkup, bool added) // in 82A95100
    {
        const size_t bones = SkeletonFor(m, state, node).bones.size();
        std::vector<BoneAtom> all;
        for (size_t i = 0; i < 9; i++)
        {
            const Stored stored(m, state, node, nine[i], linkup, 0.0f);
            for (size_t bone = 0; bone < bones; bone++)
            {
                const int32_t track = stored.Track(uint8_t(bone));
                all.push_back(track == -1 ? BoneAtom{} : stored.Key(uint8_t(bone), track));
            }
        }
        if (added)
        {
            const std::vector<BoneAtom> middle(all.begin() + ptrdiff_t(4 * bones), all.begin() + ptrdiff_t(5 * bones));
            for (size_t i = 0; i < all.size(); i++)
            {
                const BoneAtom &from = middle[i % bones], to = all[i];
                all[i] = i / bones == 4 ? BoneAtom{} : BoneAtom{ Turned(to.turn, Back(from.turn)), { to.place.x - from.place.x, to.place.y - from.place.y, to.place.z - from.place.z }, 1.0f };
            }
        }
        return all;
    }

    void PoseOf(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Bones& needed, Pose& pose)
    {
        for (const Kind& kind : kPoses)
            if (Is(m, node, kind.cls))
            {
                const std::u16string cls = kind.cls;
                if (!kind.known)
                    throw NotWritten("the pose of an " + std::string(cls.begin() + ptrdiff_t(cls.find(u'.') + 1), cls.end()));
                if (cls == u"OurGameAnim.AnimNodeCustomSequence")
                    return OfCustomSequence(m, state, node, needed, pose);
                if (cls == u"Engine.AnimNodeSequence") // 824E4CA8
                {
                    if (Remembered(m, node, needed, pose))
                        return;
                    OfSequence(m, state, node, Field<ScriptObject*>(m, node, u"AnimSeq"), Field<int32_t>(m, node, u"AnimLinkupIndex"), needed, pose);
                    return Remember(m, node, needed, pose);
                }
                if (cls == u"Engine.AnimNodeAdditiveBlending")
                    return OfAdditiveBlending(m, state, node, needed, pose);
                if (cls == u"Engine.AnimNodeBlendPerBone")
                    return OfBlendPerBone(m, state, node, needed, pose);
                if (cls == u"OurGameAnim.AnimNodeBlendByAngularVelocity")
                    return OfAngularVelocity(m, state, node, needed, pose);
                if (cls == u"OurGameAnim.AnimNodeBlendByDirection")
                    return OfDirection(m, state, node, needed, pose);
                if (cls == u"OurGameAnim.AnimNodeBlendTurn")
                    return OfTurn(m, state, node, needed, pose);
                if (cls == u"OurGameAnim.AnimNodeProcessTurn")
                    return OfProcessTurn(m, state, node, needed, pose);
                if (cls == u"SHGame.AnimNodeStrafeByDirection")
                    return OfStrafe(m, state, node, needed, pose);
                if (cls == u"OurGameAnim.AnimNodeUV")
                    return OfSquare(m, state, node, needed, pose);
                if (cls == u"OurGameAnim.AnimNodeUVMulti")
                    return OfAim(m, state, node, needed, pose);
                if (cls == u"OurGameAnim.CustomAnimTree")
                    return OfCustomTree(m, state, node, needed, pose);
                if (cls == u"OurGameAnim.AnimStageNode")
                    return OfStage(m, state, node, needed, pose);
                if (cls == u"OurGameAnim.AnimSubTreeNode") // 82AA0C78: its branches are asked one by one
                    return Rest(m, state, node, needed, pose);
                if (cls == u"Engine.AnimNode")
                    return Rests(m, state, node, needed, pose);
                if (cls == u"Engine.AnimTree" && Field<bool>(m, node, u"bUseSavedPose")) // 824F11D8
                {
                    const ScriptArray& saved = Field<ScriptArray>(m, node, u"SavedPose");
                    const BoneAtom* first = reinterpret_cast<const BoneAtom*>(saved.data);
                    pose.bones.assign(first, first + std::max(saved.count, 0));
                    pose.root = {}, pose.moves_root = false;
                    return;
                }
                return OfChildren(m, state, node, needed, pose);
            }
        throw ScriptError("a node of an animation tree that is none");
    }
}
