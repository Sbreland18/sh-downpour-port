#include "animation_trees.h"

#include "aims.h"
#include "animation_nodes.h"
#include "animation_poses.h"
#include "animation_stages.h"
#include "animations.h"
#include "components.h"
#include "ik_skeletons.h"
#include "player_camera.h"
#include "poses.h"

#include <algorithm>
#include <array>
#include <functional>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr double kTiny = 0x1.5798ee2308c3ap-27;

        bool Branches(ScriptMachine& m, ScriptObject* node) { return node && Is(m, *node, u"Engine.AnimNodeBlendBase"); }

        void Resize(ScriptMachine& m, ScriptObject& o, const char16_t* list, int32_t count) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), count); }
        std::vector<ScriptObject*> Nodes(ScriptMachine& m, ScriptObject& o, const char16_t* list) // as they are now
        {
            const ScriptArray& a = Field<ScriptArray>(m, o, list);
            auto* const first = reinterpret_cast<ScriptObject* const*>(a.data);
            return { first, first + a.count };
        }
        void AppendOnce(ScriptMachine& m, ScriptObject& o, const char16_t* list, ScriptObject* what) // 82581108
        {
            const ScriptArray& a = Field<ScriptArray>(m, o, list);
            const auto* first = reinterpret_cast<ScriptObject* const*>(a.data);
            if (std::find(first, first + a.count, what) == first + a.count)
                Append(m, o, list, what);
        }

        float LengthOf(ScriptMachine& m, ScriptObject& sequence) { return Field<float>(m, sequence, u"SequenceLength"); }

        ScriptObject* FirstParent(ScriptMachine& m, ScriptObject& node)
        {
            const ScriptArray& parents = Field<ScriptArray>(m, node, u"ParentNodes");
            return parents.count ? At(parents, 0) : nullptr;
        }

        // 824EA198, 824EA1D8: who has each node as a child
        void FindParents(ScriptMachine& m, const EngineState& state, ScriptObject& node)
        {
            Field<int32_t>(m, node, u"SearchTag") = state.search;
            Resize(m, node, u"ParentNodes", 0);
            if (!Branches(m, &node))
                return;
            const Children children(m, node);
            for (int32_t i = 0; i < children.Count(); i++)
                if (ScriptObject* child = children.Node(i))
                {
                    if (Field<int32_t>(m, *child, u"SearchTag") != state.search)
                        FindParents(m, state, *child);
                    AppendOnce(m, *child, u"ParentNodes", &node);
                }
        }

        // 824EA288: the nodes in the order in which they work, each after all of its parents
        void ListNodes(ScriptMachine& m, ScriptObject& mesh, ScriptObject& node)
        {
            if (!Branches(m, &node))
                return;
            const int32_t tag = Field<int32_t>(m, mesh, u"TickTag");
            const Children children(m, node);
            for (int32_t i = 0; i < children.Count(); i++)
            {
                ScriptObject* const child = children.Node(i);
                if (!child || Field<int32_t>(m, *child, u"NodeTickTag") == tag)
                    continue;
                Field<ScriptObject*>(m, *child, u"SkelComponent") = &mesh;
                const std::vector<ScriptObject*> parents = Nodes(m, *child, u"ParentNodes");
                if (!std::all_of(parents.begin(), parents.end(), [&](ScriptObject* p) { return Field<int32_t>(m, *p, u"NodeTickTag") == tag; }))
                    continue;
                Field<int32_t>(m, *child, u"TickArrayIndex") = Field<ScriptArray>(m, mesh, u"AnimTickArray").count;
                Append(m, mesh, u"AnimTickArray", child);
                Field<int32_t>(m, *child, u"NodeTickTag") = tag;
                ListNodes(m, mesh, *child);
            }
        }

        // 824E44D8: it forgets its sequence but not the name, so that the sequence is found anew when it is needed
        void StartSequence(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node)
        {
            StartAnyNode(m, mesh, node);
            const ScriptName name = Field<ScriptName>(m, node, u"AnimSeqName");
            SetSequence(m, state, node, {});
            Field<ScriptName>(m, node, u"AnimSeqName") = name;
            EndCameraFilm(m, state, node);
        }
        void StartCustomSequence(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node) // 82A8ECE0
        {
            StartSequence(m, state, mesh, node);
            float& end = Field<float>(m, node, u"AnimEndPct");
            end = end < 0.0f ? 0.0f : end < 1.0f ? end : 1.0f;
            Resize(m, node, u"CustomSequenceQueue", 0);
            if (Field<bool>(m, node, u"bTickWhenZeroWeight"))
                AppendOnce(m, mesh, u"AnimAlwaysTickArray", &node);
        }

        // 824ED260: how much the children count together that are not added to the others
        float WeightOf(ScriptMachine& m, ScriptObject& node)
        {
            const Children children(m, node);
            float sum = 0.0f;
            for (int32_t i = 0; i < children.Count(); i++)
                if (!children[i].Get<bool>(u"bIsAdditive"))
                    sum = children.Weight(i) + sum;
            return sum;
        }

        // Function 464 of a list, 824EF7B0: goes to another child within `seconds`.
        void Choose(ScriptMachine& m, EngineState& state, ScriptObject& node, int32_t to, float seconds)
        {
            const Children children(m, node);
            if (to < 0 || to >= children.Count())
                to = 0;
            int32_t& active = Field<int32_t>(m, node, u"ActiveChildIndex");
            if (seconds > 0.0f)
            {
                active = active < 0 ? 0 : std::min(active, children.Count() - 1);
                ScriptObject* const mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
                if ((Field<bool>(m, node, u"bForceChildFullWeightWhenBecomingRelevant") && Field<bool>(m, node, u"bJustBecameRelevant"))
                    || (Field<bool>(m, node, u"bSkipBlendWhenNotRendered") && mesh && !Field<bool>(m, *mesh, u"bRecentlyRendered")))
                    seconds = 0.0f;
                else
                    seconds = (1.0f - (children.Node(active) == children.Node(to) ? children.Weight(active) : children.Weight(to))) * seconds;
            }
            const ScriptArray& wanted = Field<ScriptArray>(m, node, u"TargetWeight");
            for (int32_t i = 0; i < children.Count(); i++)
            {
                if (i >= wanted.count)
                    throw ScriptError("a list of animations that has not been started");
                const float weight = i == to ? 1.0f : 0.0f;
                reinterpret_cast<float*>(wanted.data)[i] = weight;
                if (seconds == 0.0f)
                    children.Weight(i) = weight;
            }
            Field<float>(m, node, u"BlendTimeToGo") = seconds, active = to;
            if (Field<bool>(m, node, u"bPlayActiveChild"))
                if (ScriptObject* child = children.Node(to); child && Is(m, *child, u"Engine.AnimNodeSequence"))
                    PlayAnimation(m, state, *child, Field<bool>(m, *child, u"bLooping"), Field<float>(m, *child, u"Rate"), 0.0f); // 824E7C60
        }
        void StartList(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node) // 824EF280
        {
            StartAnyNode(m, mesh, node);
            const int32_t count = Field<ScriptArray>(m, node, u"Children").count;
            if (Field<ScriptArray>(m, node, u"TargetWeight").count != count)
            {
                Resize(m, node, u"TargetWeight", 0), Resize(m, node, u"TargetWeight", count);
                if (count > 0)
                    *reinterpret_cast<float*>(Field<ScriptArray>(m, node, u"TargetWeight").data) = 1.0f;
            }
            if (!(WeightOf(m, node) > kUnseen))
                Choose(m, state, node, Field<int32_t>(m, node, u"ActiveChildIndex"), 0.0f);
        }

        // 824E9FC0: whether `node` is at or below `above`
        bool IsBelow(ScriptMachine& m, const EngineState& state, ScriptObject& node, ScriptObject& above)
        {
            if (&node == &above)
                return true;
            for (ScriptObject* parent : Nodes(m, node, u"ParentNodes"))
                if (int32_t& seen = Field<int32_t>(m, *parent, u"SearchTag"); seen != state.search)
                {
                    seen = state.search;
                    if (IsBelow(m, state, *parent, above))
                        return true;
                }
            return false;
        }
        // 824F66B0: the child to play next: the same again, or any other by its chance
        int32_t PickNext(ScriptMachine& m, ScriptObject& node)
        {
            Field<bool>(m, node, u"bPickedPendingChildIndex") = true;
            const Children children(m, node);
            const ScriptArray& infos = Field<ScriptArray>(m, node, u"RandomInfo");
            const auto info = [&](int32_t i) { return InList(m, node, u"RandomInfo", infos, i); };
            const int32_t active = Field<int32_t>(m, node, u"ActiveChildIndex");
            if (!children.Count())
                return -1;
            if (Field<ScriptObject*>(m, node, u"PlayingSeqNode") && active >= 0 && active < infos.count)
                if (uint8_t& left = info(active).Get<uint8_t>(u"LoopCount"))
                {
                    left--;
                    return active;
                }
            std::vector<int32_t> others;
            float sum = 0.0f;
            for (int32_t i = 0; i < std::min(children.Count(), infos.count); i++)
                if (const float chance = info(i).Get<float>(u"Chance"); i != active && chance > 0.0f && children.Node(i))
                    others.push_back(i), sum = chance + sum;
            if (others.empty())
                return active;
            const float by = 1.0f / sum;
            float at = float(m.random.Next()) * 0x1.0002p-15f;
            size_t k = 0;
            for (; k + 1 < others.size(); k++)
            {
                const float part = info(others[k]).Get<float>(u"Chance") * by;
                if (!(at > part))
                    break;
                at -= part;
            }
            const Members next = info(others[k]);
            const uint8_t least = next.Get<uint8_t>(u"LoopCountMin"), most = next.Get<uint8_t>(u"LoopCountMax");
            next.Get<uint8_t>(u"LoopCount") = most > least ? uint8_t(m.random.Next() % (most - least + 1) + least) : least;
            return others[k];
        }
        void PlayNext(ScriptMachine& m, EngineState& state, ScriptObject& node, float seconds, float late) // 824F69C0
        {
            const Children children(m, node);
            const ScriptArray& infos = Field<ScriptArray>(m, node, u"RandomInfo");
            int32_t& next = Field<int32_t>(m, node, u"PendingChildIndex");
            const auto good = [&] { return next >= 0 && next < children.Count() && next < infos.count && children.Node(next); };
            if (!good())
                next = PickNext(m, node);
            if (!good())
                return;
            Field<bool>(m, node, u"bPickedPendingChildIndex") = false;
            const int32_t& active = Field<int32_t>(m, node, u"ActiveChildIndex");
            if (active != next)
                Choose(m, state, node, next, seconds);
            ScriptObject* const plays = Field<ScriptObject*>(m, node, u"PlayingSeqNode") = As(m, children.Node(active), u"Engine.AnimNodeSequence");
            if (plays)
            {
                const Members info = InList(m, node, u"RandomInfo", infos, active);
                if (InGroup(m, *plays) && Field<bool>(m, *plays, u"bLooping")) // it goes on where the others of its group are
                {
                    Field<bool>(m, *plays, u"bPlaying") = true;
                    ScriptObject* const mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
                    ScriptObject* const tree = mesh ? As(m, Field<ScriptObject*>(m, *mesh, u"Animations"), u"Engine.AnimTree") : nullptr;
                    if (const int32_t group = tree ? GroupNamed(m, *tree, Field<ScriptName>(m, *plays, u"SynchGroupName")) : -1; group != -1)
                        info.Get<float>(u"LastPosition") = PositionAt(m, *plays, InList(m, *tree, u"AnimGroups", Field<ScriptArray>(m, *tree, u"AnimGroups"), group).Get<float>(u"SynchPctPosition"));
                    return;
                }
                if (info.Get<bool>(u"bStillFrame"))
                {
                    if (Field<bool>(m, *plays, u"bPlaying"))
                        StopAnimation(m, state, *plays);
                }
                else
                {
                    const auto range = info.Get<std::array<float, 2>>(u"PlayRateRange");
                    const float rate = MulAdd(range[1] - range[0], float(m.random.Next()) * 0x1.0002p-15f, range[0]);
                    PlayAnimation(m, state, *plays, false, double(rate) < 0x1.a36e2eb1c432dp-14 ? 1.0f : rate, 0.0f);
                    if (late > 0.0f)
                        SetSequencePosition(m, state, *plays, RateOf(m, *plays) * late, true);
                }
            }
            next = PickNext(m, node);
        }
        // 82A8D580: any child by its chance, but not `last` again if the node says so. `plays`: its animations begin.
        void ChooseAny(ScriptMachine& m, EngineState& state, ScriptObject& node, int32_t last_one, bool plays)
        {
            const float roll = float(m.random.Next()) * 0x1.0002p-15f;
            const Children children(m, node);
            ScriptArray& infos = Field<ScriptArray>(m, node, u"RandomInfo");
            const int32_t known = infos.count;
            if (known != children.Count())
                Resize(m, node, u"RandomInfo", children.Count());
            const auto info = [&](int32_t i) { return InList(m, node, u"RandomInfo", infos, i); };
            for (int32_t i = known; i < infos.count; i++) // a new child counts once and takes a quarter of a second
                info(i).Get<float>(u"Chance") = 1.0f, info(i).Get<float>(u"BlendTime") = 0.25f;
            float sums[2] = {}, last = 0.0f;
            for (int32_t i = 0; i < infos.count; i++)
                if (i == infos.count - 1 && i % 2 == 0)
                    last = info(i).Get<float>(u"Chance");
                else
                    sums[i % 2] = info(i).Get<float>(u"Chance") + sums[i % 2];
            const float all = sums[0] + sums[1] + last;
            int32_t next = infos.count - 1;
            if (!(all > kTiny))
                throw ScriptError("a choice between animations none of which is ever chosen");
            float sum = 0.0f;
            for (int32_t i = 0; i < infos.count; i++)
                if (sum = MulAdd(info(i).Get<float>(u"Chance"), 1.0f / all, sum); !(roll > sum))
                {
                    next = i;
                    break;
                }
            if (Field<bool>(m, node, u"bNeverPlaySameLinkTwice") && next == last_one)
                next = (next + 1) % children.Count();
            Choose(m, state, node, next, info(next).Get<float>(u"BlendTime"));
            if (plays && next < children.Count() && children.Node(next)) // 82A9EF20
                for (ScriptObject* one : NodesBelow(m, children.Node(next)))
                    if (Is(m, *one, u"Engine.AnimNodeSequence"))
                        PlayAnimation(m, state, *one, Field<bool>(m, *one, u"bLooping"), Field<float>(m, *one, u"Rate"), 0.0f);
        }
        void StartBlendRandom(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node) // 82A8D320
        {
            StartList(m, state, mesh, node);
            ChooseAny(m, state, node, -1, false);
        }
        void StartRandom(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node) // 824F63B8
        {
            StartList(m, state, mesh, node);
            const Children children(m, node);
            Resize(m, node, u"RandomInfo", children.Count());
            const int32_t active = Field<int32_t>(m, node, u"ActiveChildIndex");
            ScriptObject* const plays = Field<ScriptObject*>(m, node, u"PlayingSeqNode");
            if (active >= 0 && active < children.Count() && children.Node(active) && plays)
            {
                state.search++;
                if (IsBelow(m, state, *plays, *children.Node(active))
                    && (Field<bool>(m, *plays, u"bPlaying") || InList(m, node, u"RandomInfo", Field<ScriptArray>(m, node, u"RandomInfo"), active).Get<bool>(u"bStillFrame")))
                    return;
            }
            PlayNext(m, state, node, 0.0f, 0.0f);
        }

        // 82A8AEA0: the first child counts alone
        void StartChoice(ScriptMachine& m, ScriptObject& mesh, ScriptObject& node)
        {
            StartAnyNode(m, mesh, node);
            Field<int32_t>(m, node, u"ActiveChild") = 0, Field<float>(m, node, u"TimeToBlend") = 0.0f;
            const Children children(m, node);
            for (int32_t i = 0; i < children.Count(); i++)
                children.Weight(i) = i ? 0.0f : 1.0f;
            ScriptArray& times = Field<ScriptArray>(m, node, u"BlendTimes");
            if (const int32_t before = times.count; before < children.Count())
            {
                const float last = before ? reinterpret_cast<const float*>(times.data)[before - 1] : 0.25f;
                Resize(m, node, u"BlendTimes", children.Count());
                std::fill(reinterpret_cast<float*>(times.data) + before, reinterpret_cast<float*>(times.data) + times.count, last);
            }
            if (Field<bool>(m, node, u"bTickWhenZeroWeight"))
                AppendOnce(m, mesh, u"AnimAlwaysTickArray", &node);
        }
        void GoTo(ScriptMachine& m, ScriptObject& node, int32_t to) // 82A8B1B0
        {
            const Children children(m, node);
            int32_t& active = Field<int32_t>(m, node, u"ActiveChild");
            bool& forced = Field<bool>(m, node, u"bUseForcedBlendTime");
            if (to != active && to >= 0 && to < children.Count() && children.Node(to))
            {
                active = to;
                const ScriptArray& times = Field<ScriptArray>(m, node, u"BlendTimes");
                float& left = Field<float>(m, node, u"TimeToBlend");
                left = forced ? Field<float>(m, node, u"ForcedBlendTime") : to < times.count ? reinterpret_cast<const float*>(times.data)[to] : 0.25f;
                if (double(left) < kTiny)
                {
                    for (int32_t i = 0; i < children.Count(); i++)
                        children.Weight(i) = i == active ? 1.0f : 0.0f;
                    left = 0.0f;
                }
            }
            forced = false;
        }
        void StartHealthy(ScriptMachine& m, EngineState&, ScriptObject& mesh, ScriptObject& node) // 82BEFA58: with the second child
        {
            StartChoice(m, mesh, node);
            Field<int32_t>(m, node, u"ActiveChild") = 1;
            const Children children(m, node);
            children.Weight(0) = 0.0f, children.Weight(1) = 1.0f;
        }
        void StartStyle(ScriptMachine& m, EngineState&, ScriptObject& mesh, ScriptObject& node) // 82BF0560
        {
            if (!Field<ScriptArray>(m, node, u"Children").count)
                throw NotWritten("a node for the ways to walk that has none");
            StartChoice(m, mesh, node);
            // 82BF0770: the child with the name of the mesh's way to walk
            ScriptObject* const style = Is(m, mesh, u"SHGame.SHAnimSkelMeshComponent") ? Field<ScriptObject*>(m, mesh, u"LocomotionStyle") : nullptr;
            if (!Is(m, mesh, u"SHGame.SHAnimSkelMeshComponent"))
                return;
            Field<ScriptObject*>(m, node, u"LocomotionStyle") = style;
            if (!style)
                return;
            const ScriptName name = Field<ScriptName>(m, *m.DefaultObject(style), u"StyleName");
            const Children children(m, node);
            for (int32_t i = 0; i < children.Count(); i++)
                if (children[i].Get<ScriptName>(u"Name") == name)
                    GoTo(m, node, i);
        }
        void StartStrafe(ScriptMachine& m, ScriptObject& mesh, ScriptObject& node) // 82C70390
        {
            const Children children(m, node);
            for (int32_t i = 0; i < 8; i++)
                children[i].Get<bool>(u"bIsAdditive") = i >= 4;
            const ObjectVariable& weights = *node.type->by_name.at({ m.World().Names().Index(u"DesiredWeights"), 0 });
            std::fill_n(reinterpret_cast<float*>(node.data + weights.offset), 4, 0.0f);
            Field<int32_t>(m, node, u"CurrentStrafeZone") = -1;
            for (const char16_t* way : { u"MoveSmooth", u"RawMoveDirection", u"MoveDirection" })
                Field<Vector>(m, node, way) = {};
            for (const char16_t* turn : { u"MoveErrorFeedback", u"MoveErrorFeedbackSmoothed" })
                Field<Quaternion>(m, node, turn) = { 0, 0, 0, 1 };
            StartChoice(m, mesh, node);
        }

        // 82A9FA58: the branch of the body that a node is in, looking through the first parents
        ScriptObject* BranchOf(ScriptMachine& m, ScriptObject& node, int32_t& index)
        {
            ScriptObject* below = &node;
            while (ScriptObject* above = FirstParent(m, *below))
            {
                if (Is(m, *above, u"OurGameAnim.AnimSubTreeNode"))
                {
                    const Children children(m, *above);
                    for (index = 0; index < children.Count(); index++)
                        if (children.Node(index) == below)
                            return above;
                }
                below = above;
            }
            return nullptr;
        }
        void KeepRootMotion(ScriptMachine& m, ScriptObject& node) // turning nodes use it up themselves
        {
            int32_t index = 0;
            if (ScriptObject* branches = BranchOf(m, node, index))
            {
                const ScriptArray& infos = Field<ScriptArray>(m, *branches, u"SubTreeInfos");
                if (index >= infos.count)
                    throw ScriptError("a branch of the body without its description");
                InList(m, *branches, u"SubTreeInfos", infos, index).Get<bool>(u"bBlendRootMotion") = false;
            }
        }

        void PlaceBranches(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node);
        void StartBranches(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node) // 82A9E250
        {
            const Children children(m, node);
            ScriptArray& infos = Field<ScriptArray>(m, node, u"SubTreeInfos");
            if (infos.count < children.Count())
                Resize(m, node, u"SubTreeInfos", children.Count());
            for (int32_t i = children.Count(); i-- > 0;)
                TakeOffStage(m, node, i); // first none of the branches leads back to a stage
            StartAnyNode(m, mesh, node);
            for (int32_t i = children.Count(); i-- > 0;)
                if (InList(m, node, u"SubTreeInfos", infos, i).Get<bool>(u"bConnectFreeInputs"))
                    PutOnStage(m, node, i); // then those that want it do
            Field<int32_t>(m, node, u"ActiveChildIndex") = -1;
            PlaceBranches(m, state, mesh, node);
        }
        void PlaceBranches(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node) // 82A9E398: where the bones are in this mesh
        {
            const ScriptArray& infos = Field<ScriptArray>(m, node, u"SubTreeInfos");
            ScriptObject* const model = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
            const auto place = [&](ScriptName name) { return name == ScriptName{} || !model ? -1 : BoneNamed(state, model, name); };
            for (int32_t i = 0; i < infos.count; i++)
            {
                const Members info = InList(m, node, u"SubTreeInfos", infos, i);
                info.Get<int32_t>(u"StartBoneIndex") = place(info.Get<ScriptName>(u"StartBoneName"));
                const ScriptArray& bones = info.Get<ScriptArray>(u"BonesToBlend");
                const ObjectVariable& element = *info.Type().by_name.at({ m.World().Names().Index(u"BonesToBlend"), 0 })->element;
                for (int32_t k = 0; k < bones.count; k++)
                {
                    const Members bone(m, *element.structure, bones.data + size_t(k) * element.element_size);
                    bone.Get<int32_t>(u"BoneIndex") = place(bone.Get<ScriptName>(u"BoneName"));
                }
            }
        }

        // 824EE048: how much the second child counts for each bone, as the nearest bone with a branch of its own says
        void WeighBones(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node)
        {
            ScriptObject* const model = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
            if (!model)
                return;
            const Skeleton& skeleton = SkeletonOf(state, model);
            const int32_t count = int32_t(skeleton.bones.size());
            const ScriptArray& names = Field<ScriptArray>(m, node, u"BranchStartBoneName");
            std::vector<int32_t> starts;
            for (int32_t i = 0; i < names.count; i++)
                starts.push_back(BoneNamed(state, model, reinterpret_cast<const ScriptName*>(names.data)[i]));
            Resize(m, node, u"Child2PerBoneWeight", 0), Resize(m, node, u"Child2PerBoneWeight", count);
            float* const weights = reinterpret_cast<float*>(Field<ScriptArray>(m, node, u"Child2PerBoneWeight").data);
            std::vector<uint8_t> apart; // bones that count differently from those that carry them
            for (int32_t i = 0; i < count; i++)
                if (std::find(starts.begin(), starts.end(), i) != starts.end())
                    weights[i] = 1.0f;
                else if (i > 0)
                    weights[i] = weights[size_t(skeleton.parents.at(size_t(i)))];
            for (int32_t i = 0; i < count; i++)
                if (weights[i] != weights[size_t(skeleton.parents.at(size_t(i)))])
                    apart.push_back(uint8_t(i));
            WithCarriers(apart, skeleton);
            Resize(m, node, u"LocalToCompReqBones", int32_t(apart.size()));
            std::copy(apart.begin(), apart.end(), reinterpret_cast<uint8_t*>(Field<ScriptArray>(m, node, u"LocalToCompReqBones").data));
        }

        // ---- Nodes that point somewhere ----

        ScriptObject* Named(ScriptMachine& m, ScriptObject& mesh, ScriptName name) { return SequenceNamed(m, Field<ScriptArray>(m, mesh, u"AnimSets"), name); } // 82711420
        float Longer(float a, float b) { return a - b >= 0.0f ? a : b; }
        bool Adds(ScriptMachine& m, ScriptObject& sequence) { return Field<bool>(m, sequence, u"bIsAdditive"); }

        // What an animation says about how far a person can look with it; its last word counts for `last`. 82BF3078, 82BF3E08
        ScriptObject* LimitsOf(ScriptMachine& m, ScriptObject* sequence, bool last)
        {
            ScriptObject* found = nullptr;
            if (sequence)
            {
                const ScriptArray& notifies = Field<ScriptArray>(m, *sequence, u"Notifies");
                for (int32_t i = 0; i < notifies.count && (last || !found); i++)
                    if (ScriptObject* one = As(m, InList(m, *sequence, u"Notifies", notifies, i).Get<ScriptObject*>(u"Notify"), u"SHGame.AnimNotifyLookInfo"))
                        found = one;
            }
            return found;
        }

        // 82A95100: the nine animations of a square, or none of them is good
        void PrepareSquare(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node)
        {
            bool &valid = Field<bool>(m, node, u"m_Valid"), &keeps = Field<bool>(m, node, u"bEnableCaching");
            valid = keeps = Field<bool>(m, node, u"bCached") = false;
            ScriptObject* const model = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
            if (!model)
                return;
            const ObjectVariable& list = *node.type->by_name.at({ m.World().Names().Index(u"m_AnimSequences"), 0 });
            const auto sequence = [&](uint32_t i) -> ScriptObject*& { return *reinterpret_cast<ScriptObject**>(node.data + list.offset + i * list.element_size); };
            for (uint32_t i = 0; i < 9; i++)
                sequence(i) = nullptr;
            uint32_t next = 0;
            for (const char16_t* name : { u"AnimNameLU", u"AnimNameLC", u"AnimNameLD", u"AnimNameCU", u"AnimNameCC", u"AnimNameCD", u"AnimNameRU", u"AnimNameRC", u"AnimNameRD" })
                if (!(sequence(next++) = Named(m, mesh, Field<ScriptName>(m, node, name))))
                    return;
            for (uint32_t i = 1; i < 9; i++)
                if (Field<ScriptObject*>(m, *sequence(i), u"Outer") != Field<ScriptObject*>(m, *sequence(0), u"Outer"))
                    return;
            const int32_t link = Field<int32_t>(m, node, u"m_AnimLinkupIndex") = LinkOf(m, state, *sequence(0), *model);
            Field<float>(m, node, u"m_Time") = 0.0f;
            float& longest = Field<float>(m, node, u"m_MaxAnimSeqTime");
            longest = LengthOf(m, *sequence(0));
            for (uint32_t i = 1; i < 9; i++)
                longest = longest < LengthOf(m, *sequence(i)) ? LengthOf(m, *sequence(i)) : longest;
            longest = Longer(longest, 0x1.a36e2ep-14f);
            const bool poses = Field<bool>(m, node, u"bPosesOnly"), adds = Field<bool>(m, node, u"bAdditiveBlend");
            if (poses) // only how they begin
            {
                const std::vector<BoneAtom> all = BeginningsOf(m, state, node, &sequence(0), link, adds);
                Resize(m, node, u"m_BoneAtoms", 0), Resize(m, node, u"m_BoneAtoms", int32_t(all.size()));
                std::copy(all.begin(), all.end(), reinterpret_cast<BoneAtom*>(Field<ScriptArray>(m, node, u"m_BoneAtoms").data));
            }
            ScriptObject* above = FirstParent(m, node);
            while (above && !Is(m, *above, u"OurGameAnim.AnimSubTreeNode"))
                above = FirstParent(m, *above);
            if (int32_t index = 0; above && BranchOf(m, node, index) == above)
                if (const ScriptArray& infos = Field<ScriptArray>(m, *above, u"SubTreeInfos"); index < infos.count)
                    InList(m, *above, u"SubTreeInfos", infos, index).Get<bool>(u"bAdditiveBlend") = adds;
            valid = true, keeps = poses || longest < 0.25f;
        }
        void PrepareLook(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node) // 82BF3108
        {
            PrepareSquare(m, state, mesh, node);
            for (const char16_t* name : { u"U", u"V", u"TargetU", u"TargetV" })
                Field<float>(m, node, name) = 0.0f;
            const ObjectVariable& list = *node.type->by_name.at({ m.World().Names().Index(u"m_AnimSequences"), 0 });
            float &side = Field<float>(m, node, u"LeftRightLookAngle"), &up = Field<float>(m, node, u"UpDownLookAngle");
            for (uint32_t i = 0; i < 9; i++)
                if (ScriptObject* limits = LimitsOf(m, *reinterpret_cast<ScriptObject**>(node.data + list.offset + i * list.element_size), false))
                {
                    side = Field<float>(m, *limits, u"LeftRightLookAngle"), up = Field<float>(m, *limits, u"UpDownLookAngle");
                    return;
                }
            side = Field<float>(m, node, u"StoredLeftRightLookAngle"), up = Field<float>(m, node, u"StoredUpDownLookAngle");
            Field<bool>(m, node, u"bAimFlipInProgress") = false;
        }

        // 82A967F0: any number of animations side by side, or none of them is good
        void PrepareFan(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node)
        {
            bool &valid = Field<bool>(m, node, u"bValid"), &keeps = Field<bool>(m, node, u"bEnableCaching");
            valid = keeps = Field<bool>(m, node, u"bCached") = false;
            ScriptObject* const model = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
            const ScriptArray& all = Field<ScriptArray>(m, node, u"Animations");
            if (!model || !all.count)
                return;
            float& longest = Field<float>(m, node, u"MaxAnimSeqLength");
            longest = 0.0f;
            Resize(m, node, u"SortedAnimations", 0);
            float &least = Field<float>(m, node, u"YawMin"), &most = Field<float>(m, node, u"YawMax"), &down = Field<float>(m, node, u"PitchMin"), &up = Field<float>(m, node, u"PitchMax");
            least = 180, most = -180, down = 90, up = -90;
            const auto entry = [&](int32_t i) { return InList(m, node, u"Animations", all, i); };
            struct Way
            {
                const char16_t *name, *sequence, *link;
            };
            constexpr Way kWays[] = { { u"AnimNameDown", u"AnimSeqDown", u"AnimLinkupIndexDown" }, { u"AnimNameCenter", u"AnimSeqCenter", u"AnimLinkupIndexCenter" }, { u"AnimNameUp", u"AnimSeqUp", u"AnimLinkupIndexUp" } };
            for (int32_t i = 0; i < all.count; i++)
                for (const Way& way : kWays)
                    entry(i).Get<ScriptObject*>(way.sequence) = nullptr, entry(i).Get<int32_t>(way.link) = -1;
            ScriptObject*& like = Field<ScriptObject*>(m, node, u"ReferenceAnimSeq");
            like = nullptr, Field<int32_t>(m, node, u"ReferenceAnimLinkupIndex") = -1;
            const bool person = Is(m, node, u"SHGame.AnimNodeLookMulti");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members e = entry(i);
                for (const Way& way : kWays)
                    if (e.Get<ScriptName>(way.name) == ScriptName{})
                        return;
                for (const Way& way : kWays)
                {
                    ScriptObject* const sequence = e.Get<ScriptObject*>(way.sequence) = Named(m, mesh, e.Get<ScriptName>(way.name));
                    if (!sequence)
                        return;
                    e.Get<int32_t>(way.link) = LinkOf(m, state, *sequence, *model);
                }
                for (const Way& way : kWays)
                    longest = Longer(longest, LengthOf(m, *e.Get<ScriptObject*>(way.sequence)));
                float &yaw = e.Get<float>(u"Yaw"), &lowest = e.Get<float>(u"PitchDown"), &highest = e.Get<float>(u"PitchUp");
                if (person) // 82BF3EE8
                {
                    if (ScriptObject* limits = LimitsOf(m, e.Get<ScriptObject*>(u"AnimSeqDown"), true))
                        lowest = -Field<float>(m, *limits, u"UpDownLookAngle");
                    if (ScriptObject* limits = LimitsOf(m, e.Get<ScriptObject*>(u"AnimSeqUp"), true))
                        highest = Field<float>(m, *limits, u"UpDownLookAngle");
                }
                yaw = yaw < -180.0f ? -180.0f : yaw < 180.0f ? yaw : 180.0f;
                lowest = lowest < -90.0f ? -90.0f : lowest >= 0.0f ? 0.0f : lowest;
                highest = highest < 0.0f ? 0.0f : highest < 90.0f ? highest : 90.0f;
                least = least - yaw >= 0.0f ? yaw : least, most = Longer(most, yaw);
                down = down - lowest >= 0.0f ? lowest : down, up = Longer(up, highest);
                ScriptArray& sorted = Field<ScriptArray>(m, node, u"SortedAnimations");
                int32_t at = 0;
                while (at < sorted.count && !(yaw < entry(reinterpret_cast<const int32_t*>(sorted.data)[at]).Get<float>(u"Yaw")))
                    at++;
                InsertInArray(ElementOf(m, node, u"SortedAnimations"), sorted, at, 1);
                reinterpret_cast<int32_t*>(sorted.data)[at] = i;
            }
            const bool adds = Adds(m, *entry(0).Get<ScriptObject*>(u"AnimSeqCenter"));
            for (int32_t i = 0; i < all.count; i++)
                for (const Way& way : kWays)
                    if (Adds(m, *entry(i).Get<ScriptObject*>(way.sequence)) != adds)
                        return;
            if (Field<bool>(m, node, u"bAdditive") && !adds)
                if ((like = Named(m, mesh, Field<ScriptName>(m, node, u"ReferenceAnimName"))))
                {
                    if (Adds(m, *like))
                        like = nullptr;
                    else
                        Field<int32_t>(m, node, u"ReferenceAnimLinkupIndex") = LinkOf(m, state, *like, *model);
                }
            valid = true, keeps = longest < 0.25f;
        }

        void StartSquare(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node) // 82A93968
        {
            StartAnyNode(m, mesh, node);
            const bool look = Is(m, node, u"SHGame.AnimNodeLook");
            look ? PrepareLook(m, state, mesh, node) : PrepareSquare(m, state, mesh, node);
            AppendOnce(m, mesh, u"AnimAlwaysTickArray", &node);
            if (!look)
                return;
            const Aim at = LookedAt(m, state, node, nullptr); // 82BF2FE0
            Field<float>(m, node, u"PreviousLongitude") = at.yaw, Field<float>(m, node, u"PreviousAltitude") = at.pitch;
            Field<float>(m, node, u"StoredLeftRightLookAngle") = Field<float>(m, node, u"LeftRightLookAngle");
            Field<float>(m, node, u"StoredUpDownLookAngle") = Field<float>(m, node, u"UpDownLookAngle");
        }
        void StartFan(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node) // 82A93968
        {
            StartAnyNode(m, mesh, node);
            PrepareFan(m, state, mesh, node);
            AppendOnce(m, mesh, u"AnimAlwaysTickArray", &node);
            if (!Is(m, node, u"SHGame.AnimNodeLookMulti"))
                return;
            const Aim at = AimedAt(m, state, node, nullptr); // 82BF3E88
            for (const char16_t* name : { u"TargetYaw", u"ActualYaw", u"PreviousYaw" })
                Field<float>(m, node, name) = at.yaw;
            for (const char16_t* name : { u"TargetPitch", u"ActualPitch", u"PreviousPitch" })
                Field<float>(m, node, name) = at.pitch;
        }

        // The kinds of nodes with a start of their own, the special ones first (function 316).
        using Start = void (*)(ScriptMachine&, EngineState&, ScriptObject& mesh, ScriptObject& node);
        struct Kind
        {
            const char16_t* cls;
            Start start; // null: not written
        };
        void Choice(ScriptMachine& m, EngineState&, ScriptObject& mesh, ScriptObject& node) { StartChoice(m, mesh, node); }
        const Kind kStarts[] = {
            { u"Engine.AnimTree", [](ScriptMachine& m, EngineState&, ScriptObject& mesh, ScriptObject& node) { StartAnyNode(m, mesh, node), Field<bool>(m, mesh, u"bNeedsInstanceWeightUpdate") = true; } }, // 824F0540
            { u"OurGameAnim.AnimNodeCustomSequence", [](ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node) { StartCustomSequence(m, state, mesh, node); } },
            { u"Engine.AnimNodeSequenceBlendBase", nullptr },
            { u"Engine.AnimNodeSequence", [](ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node) { StartSequence(m, state, mesh, node); } },
            { u"Engine.AnimNode_MultiBlendPerBone", nullptr },
            { u"Engine.AnimNodeAdditiveBlending", [](ScriptMachine& m, EngineState&, ScriptObject& mesh, ScriptObject& node) { StartAnyNode(m, mesh, node), Children(m, node).Weight(0) = 1.0f; } }, // 824F8920
            { u"SHGame.AnimNodeBlendPerBoneInverted", nullptr },
            { u"Engine.AnimNodeBlendPerBone", [](ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node) { StartAnyNode(m, mesh, node), WeighBones(m, state, mesh, node), Children(m, node).Weight(0) = 1.0f; } }, // 824EE368
            { u"Engine.AnimNodeCrossfader", nullptr },
            { u"Engine.AnimNodeBlendByProperty", nullptr },
            { u"Engine.AnimNodeRandom", StartRandom },
            { u"OurGameAnim.AnimNodeBlendRandom", StartBlendRandom },
            { u"OurGameAnim.AnimNodeBlendSequence", // 82A8D810: one child after the other
              [](ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node) { StartList(m, state, mesh, node), ChooseChild(m, state, node, 0, Field<float>(m, node, u"BlendTime")); } },
            { u"Engine.AnimNodeBlendList", StartList },
            { u"Engine.AnimNodeBlendMultiBone", nullptr },
            { u"Engine.AnimNodeSlot", nullptr },
            { u"Engine.AnimNodeSynch", nullptr },
            { u"OurGameAnim.AnimNodeBlendByAngularVelocity", // 82A8B540
              [](ScriptMachine& m, EngineState&, ScriptObject& mesh, ScriptObject& node) {
                  StartChoice(m, mesh, node);
                  if (ScriptObject* owner = Field<ScriptObject*>(m, mesh, u"Owner"); owner && Is(m, *owner, u"Engine.Pawn"))
                      Field<Rotator>(m, node, u"PreviousPawnRotation") = Field<Rotator>(m, *owner, u"Rotation");
                  Field<float>(m, node, u"SliderPosition") = 0.5f;
              } },
            { u"OurGameAnim.AnimNodeBlendByVelocity", nullptr },
            { u"SHGame.AnimNodeBlendByHealth", StartHealthy },
            { u"SHGame.AnimNodeBlendByStamina", StartHealthy },
            { u"SHGame.AnimNodeBlendByLocomotionStyle", StartStyle },
            { u"SHGame.AnimNodeStrafeByDirection", [](ScriptMachine& m, EngineState&, ScriptObject& mesh, ScriptObject& node) { StartStrafe(m, mesh, node); } },
            { u"OurGameAnim.AnimNodeBlendBy", Choice },
            { u"OurGameAnim.AnimNodeBlendTurn", // 82A8D980
              [](ScriptMachine& m, EngineState&, ScriptObject& mesh, ScriptObject& node) {
                  StartAnyNode(m, mesh, node);
                  bool& used = Field<bool>(m, node, u"bProcessTurnNodeExists");
                  used = false;
                  for (ScriptObject* above = FirstParent(m, node); above && !used; above = FirstParent(m, *above))
                      used = Is(m, *above, u"OurGameAnim.AnimNodeProcessTurn");
                  KeepRootMotion(m, node);
              } },
            { u"OurGameAnim.AnimNodeProcessTurn", [](ScriptMachine& m, EngineState&, ScriptObject& mesh, ScriptObject& node) { StartAnyNode(m, mesh, node), KeepRootMotion(m, node); } }, // 82A932D0
            { u"OurGameAnim.AnimNodeIK", // 82AA5D78
              [](ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node) {
                  StartAnyNode(m, mesh, node);
                  if (ScriptObject* skeleton = Field<ScriptObject*>(m, node, u"Skeleton"))
                      StartSkeleton(m, state, *skeleton, mesh);
              } },
            { u"OurGameAnim.AnimNodeUV", StartSquare },
            { u"OurGameAnim.AnimNodeUVMulti", StartFan },
            { u"OurGameAnim.AnimStageNode", StartStage },
            { u"OurGameAnim.AnimSubTreeNode", [](ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node) { StartBranches(m, state, mesh, node); } },
            { u"OurGameAnim.CombatNode", nullptr },
            { u"Engine.AnimNode", [](ScriptMachine& m, EngineState&, ScriptObject& mesh, ScriptObject& node) { StartAnyNode(m, mesh, node); } },
        };

        // 82711E10: which of the tree's controls steers which bone
        void PlaceControls(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject* tree)
        {
            Resize(m, mesh, u"SkelControlIndex", 0), Resize(m, mesh, u"PostPhysSkelControlIndex", 0), Resize(m, mesh, u"SkelControlTickArray", 0);
            ScriptObject* const model = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
            if (!model || !tree)
                return;
            const ScriptArray& lists = Field<ScriptArray>(m, *tree, u"SkelControlLists");
            if (lists.count <= 0)
                return;
            const int32_t count = int32_t(SkeletonOf(state, model).bones.size());
            const auto prepare = [&](const char16_t* list) {
                Resize(m, mesh, list, count);
                uint8_t* const first = reinterpret_cast<uint8_t*>(Field<ScriptArray>(m, mesh, list).data);
                std::fill_n(first, count, uint8_t(255));
                return first;
            };
            uint8_t *const before = prepare(u"SkelControlIndex"), *after = nullptr;
            const int32_t tag = ++Field<int32_t>(m, mesh, u"TickTag");
            for (int32_t i = 0; i < lists.count; i++)
            {
                const Members list = InList(m, *tree, u"SkelControlLists", lists, i);
                const int32_t bone = BoneNamed(state, model, list.Get<ScriptName>(u"BoneName"));
                if (bone == -1 || before[bone] != 255)
                    continue;
                before[bone] = uint8_t(i);
                for (ScriptObject* control = list.Get<ScriptObject*>(u"ControlHead"); control; control = Field<ScriptObject*>(m, *control, u"NextControl"))
                {
                    if (int32_t& seen = Field<int32_t>(m, *control, u"ControlTickTag"); seen != tag)
                        seen = tag, Append(m, mesh, u"SkelControlTickArray", control);
                    if (Field<bool>(m, *control, u"bPostPhysicsController"))
                    {
                        if (!after)
                            after = prepare(u"PostPhysSkelControlIndex");
                        after[bone] = uint8_t(i);
                        break;
                    }
                }
            }
        }
    }

    void RenewNode(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node)
    {
        if (Is(m, node, u"Engine.AnimNodeSequence"))
        {
            if (Is(m, node, u"Engine.AnimNodeSequenceBlendBase")) // 824E8570
                throw NotWritten("other animations for a node that plays several at once");
            if (!Is(m, node, u"OurGameAnim.AnimNodeCustomSequence") || !Field<bool>(m, node, u"bIgnoreAnimSetsUpdate")) // 824E4550, 82A8EF40
                SetSequence(m, state, node, Field<ScriptName>(m, node, u"AnimSeqName"));
        }
        else if (Is(m, node, u"OurGameAnim.AnimNodeUV")) // 82A939D0
            Is(m, node, u"SHGame.AnimNodeLook") ? PrepareLook(m, state, mesh, node) : PrepareSquare(m, state, mesh, node);
        else if (Is(m, node, u"OurGameAnim.AnimNodeUVMulti"))
            PrepareFan(m, state, mesh, node);
        else if (Is(m, node, u"OurGameAnim.AnimSubTreeNode")) // 82A9E390
            PlaceBranches(m, state, mesh, node);
        else if (Is(m, node, u"SHGame.AnimNodeBlendByLocomotion")) // 82BF0000
            Resize(m, node, u"Velocities", 0);
        else if (Is(m, node, u"OurGameAnim.CombatNode")) // 82AA2568
            throw NotWritten("other animations for a node of a fight");
    }

    void RenewAnimations(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        const int32_t tag = Field<int32_t>(m, mesh, u"TickTag");
        StartTree(m, state, mesh, false);
        if (Field<int32_t>(m, mesh, u"TickTag") != tag || !Field<ScriptObject*>(m, mesh, u"Animations"))
            return;
        for (ScriptObject* node : Nodes(m, mesh, u"AnimTickArray"))
            RenewNode(m, state, mesh, node ? *node : throw ScriptError("no node in a tree of animations"));
    }

    std::vector<ScriptObject*> NodesBelow(ScriptMachine& m, ScriptObject* node)
    {
        std::vector<ScriptObject*> all{ node };
        for (size_t i = 0; i < all.size(); i++)
            if (Branches(m, all[i]) && !Is(m, *all[i], u"OurGameAnim.AnimStageNode"))
            {
                const Children children(m, *all[i]);
                for (int32_t k = 0; k < children.Count(); k++)
                    if (ScriptObject* child = children.Node(k); child && std::find(all.begin(), all.end(), child) == all.end())
                        all.push_back(child);
            }
        return all;
    }
    void TakeOffStage(ScriptMachine& m, ScriptObject& node, int32_t branch)
    {
        const Children children(m, node);
        if (branch >= children.Count() || !children.Node(branch))
            return;
        for (ScriptObject* below : NodesBelow(m, children.Node(branch)))
            if (Branches(m, below))
            {
                const Children inner(m, *below);
                for (int32_t k = inner.Count(); k-- > 0;)
                    if (inner.Node(k) && Is(m, *inner.Node(k), u"OurGameAnim.AnimStageNode"))
                        inner.Node(k) = nullptr;
            }
    }

    void PutOnStage(ScriptMachine& m, ScriptObject& node, int32_t branch)
    {
        ScriptObject* const stage = FirstParent(m, node);
        const Children children(m, node);
        if (!stage || !Is(m, *stage, u"OurGameAnim.AnimStageNode") || branch >= children.Count() || !children.Node(branch))
            return;
        for (ScriptObject* below : NodesBelow(m, children.Node(branch)))
            if (Branches(m, below))
            {
                const Children inner(m, *below);
                for (int32_t k = inner.Count(); k-- > 0;)
                    if (!inner.Node(k))
                        inner.Node(k) = stage;
            }
    }

    void StartAnyNode(ScriptMachine& m, ScriptObject& mesh, ScriptObject& node)
    {
        Field<int32_t>(m, node, u"NodeTickTag") = Field<int32_t>(m, mesh, u"TickTag");
        Field<float>(m, node, u"NodeTotalWeight") = 0.0f;
        if (Field<bool>(m, node, u"bCallScriptEventOnInit"))
            m.Event(node, u"OnInit");
    }

    void ChooseChild(ScriptMachine& m, EngineState& state, ScriptObject& list, int32_t to, float seconds) { Choose(m, state, list, to, seconds); }
    void BeginChoice(ScriptMachine& m, ScriptObject& node, int32_t to) { GoTo(m, node, to); }
    int32_t PickRandom(ScriptMachine& m, ScriptObject& node) { return PickNext(m, node); }
    void PlayRandom(ScriptMachine& m, EngineState& state, ScriptObject& node, float seconds, float late) { PlayNext(m, state, node, seconds, late); }
    void ChooseRandom(ScriptMachine& m, EngineState& state, ScriptObject& node, int32_t last, bool plays) { ChooseAny(m, state, node, last, plays); }
    ScriptObject* FirstAbove(ScriptMachine& m, ScriptObject& node) { return FirstParent(m, node); }
    ScriptObject* BranchAbove(ScriptMachine& m, ScriptObject& node, int32_t& index) { return BranchOf(m, node, index); }

    void PlayAnimation(ScriptMachine& m, EngineState& state, ScriptObject& node, bool loops, float rate, float start)
    {
        if (Branches(m, &node)) // 824ED3C8
        {
            const Children children(m, node);
            for (int32_t i = 0; i < children.Count(); i++)
                if (ScriptObject* child = children.Node(i))
                    PlayAnimation(m, state, *child, loops, rate, start);
            return;
        }
        if (!Is(m, node, u"Engine.AnimNodeSequence"))
            return;
        ScriptObject* const sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
        ScriptObject* const mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
        const auto plain = [&](bool again) { // 824E7B50
            if (rate < 0.0f && sequence)
                start = LengthOf(m, *sequence) - start;
            Field<float>(m, node, u"CurrentTime") = Field<float>(m, node, u"PreviousTime") = start;
            Field<bool>(m, node, u"bPlaying") = true, Field<bool>(m, node, u"bLooping") = again, Field<float>(m, node, u"Rate") = rate;
            if (Field<bool>(m, node, u"bForceRefposeWhenNotPlaying") && mesh)
                if (int32_t& rests = Field<int32_t>(m, *mesh, u"bForceRefpose"))
                    rests = 0, MarkComponent(m, state, *mesh, Change::Everything);
            if (ScriptObject* owner = mesh ? Field<ScriptObject*>(m, *mesh, u"Owner") : nullptr; owner && Field<bool>(m, node, u"bCauseActorAnimPlay"))
                m.Event(*owner, u"OnAnimPlay", &node);
            if (!again)
                StartCameraFilm(m, state, node);
        };
        if (!Is(m, node, u"OurGameAnim.AnimNodeCustomSequence"))
            return plain(loops);

        // 82A8F498
        ScriptArray& queue = Field<ScriptArray>(m, node, u"CustomSequenceQueue");
        if (loops)
            Resize(m, node, u"CustomSequenceQueue", 0);
        if (const float offset = Field<float>(m, node, u"AnimStartOffset"); offset > 0.0f && sequence)
        {
            const float length = LengthOf(m, *sequence);
            start = MulAdd(length, offset < 1.0f ? offset : 1.0f, start);
            if (!loops)
                start = start - length >= 0.0f ? length : start;
            else if (start > length)
            {
                if (!(length > 0.0f))
                    throw ScriptError("an animation without a length that starts later"); // the original never ends here
                while (start > length)
                    start -= length;
            }
        }
        if (Field<bool>(m, node, u"bUseBlendingQueue") && !Field<bool>(m, node, u"bLooping") && !loops && Field<float>(m, node, u"NodeTotalWeight") > 0.0f)
        {
            const float given = Field<float>(m, node, u"BlendingQueueTime"), time = -given >= 0.0f ? 0.0f : given;
            const auto add = [&](float left) {
                Resize(m, node, u"CustomSequenceQueue", queue.count + 1);
                const Members last = InList(m, node, u"CustomSequenceQueue", queue, queue.count - 1);
                last.Get<float>(u"PreviousTime") = Field<float>(m, node, u"PreviousTime"), last.Get<float>(u"CurrentTime") = Field<float>(m, node, u"CurrentTime");
                last.Get<bool>(u"bPlaying") = Field<bool>(m, node, u"bPlaying"), last.Get<float>(u"BlendTime") = time, last.Get<float>(u"BlendTime2Go") = left;
            };
            if (!queue.count)
                add(0.0f);
            plain(false);
            add(time);
        }
        else
            plain(loops);
        Field<bool>(m, node, u"bForceAnimEndNotify") = false;
        if (mesh && Field<bool>(m, node, u"bTickWhenZeroWeight") && Field<bool>(m, node, u"bStopTickingOnStop"))
            AppendOnce(m, *mesh, u"AnimAlwaysTickArray", &node);
    }

    ScriptObject* CameraMovedBy(ScriptMachine& m, ScriptObject& node)
    {
        ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, node, u"SkelComponent"));
        ScriptObject* const person = mesh ? As(m, Field<ScriptObject*>(m, *mesh, u"Owner"), u"Engine.Pawn") : nullptr; // function 744
        ScriptObject* const player = person ? As(m, Field<ScriptObject*>(m, *person, u"Controller"), u"Engine.PlayerController") : nullptr; // function 732
        return player ? m.Use(Field<ScriptObject*>(m, *player, u"PlayerCamera")) : nullptr;
    }

    void StartCameraFilm(ScriptMachine& m, EngineState& state, ScriptObject& node)
    {
        ScriptObject* const film = Field<ScriptObject*>(m, node, u"CameraAnim");
        ScriptObject* const camera = film ? CameraMovedBy(m, node) : nullptr;
        if (!camera)
            return;
        EndCameraFilm(m, state, node);
        const auto number = [&](const char16_t* name) { return Field<float>(m, node, name); };
        ScriptObject* const plays = Field<ScriptObject*>(m, node, u"ActiveCameraAnimInstance") = PlayCameraFilm(m, state, *camera,
            { .film = film, .blend_in = number(u"CameraAnimBlendInTime"), .blend_out = number(u"CameraAnimBlendOutTime"), .loops = Field<bool>(m, node, u"bLoopCameraAnim"),
                .rate = number(u"CameraAnimPlayRate"), .scale = number(u"CameraAnimScale"), .anywhere = Field<bool>(m, node, u"bRandomizeCameraAnimLoopStartTime"), .only_once = false });
        if (plays)
            Field<bool>(m, *plays, u"bAutoReleaseWhenFinished") = false, Field<ScriptObject*>(m, *plays, u"SourceAnimNode") = &node;
    }

    void EndCameraFilm(ScriptMachine& m, EngineState& state, ScriptObject& node)
    {
        ScriptObject*& plays = Field<ScriptObject*>(m, node, u"ActiveCameraAnimInstance");
        if (!plays)
            return;
        StopCameraFilm(m, state, *plays);
        Field<bool>(m, *plays, u"bAutoReleaseWhenFinished") = true, plays = nullptr;
    }

    void StopAnimation(ScriptMachine& m, EngineState& state, ScriptObject& node)
    {
        if (Branches(m, &node)) // 824ED4C0
        {
            const Children children(m, node);
            for (int32_t i = 0; i < children.Count(); i++)
                if (ScriptObject* child = children.Node(i))
                    StopAnimation(m, state, *child);
        }
        if (!Is(m, node, u"Engine.AnimNodeSequence")) // 824E7C88, 82A8F708
            return;
        Field<bool>(m, node, u"bPlaying") = false;
        EndCameraFilm(m, state, node);
        ScriptObject* const mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
        if (mesh && Is(m, node, u"OurGameAnim.AnimNodeCustomSequence") && Field<bool>(m, node, u"bTickWhenZeroWeight") && Field<bool>(m, node, u"bStopTickingOnStop"))
        {
            ScriptArray& always = Field<ScriptArray>(m, *mesh, u"AnimAlwaysTickArray"); // 824ACC50
            auto* const first = reinterpret_cast<ScriptObject**>(always.data);
            Resize(m, *mesh, u"AnimAlwaysTickArray", int32_t(std::remove(first, first + always.count, &node) - first));
        }
    }

    void StartNode(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& node)
    {
        for (const Kind& kind : kStarts)
            if (Is(m, node, kind.cls))
            {
                if (!kind.start)
                {
                    const std::u16string cls = kind.cls;
                    throw NotWritten("the start of an " + std::string(cls.begin() + ptrdiff_t(cls.find(u'.') + 1), cls.end()));
                }
                return kind.start(m, state, mesh, node);
            }
        throw ScriptError("a node of an animation tree that is none");
    }

    void StartTree(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool again)
    {
        bool& started = Field<bool>(m, mesh, u"bAnimTreeInitialised");
        ScriptObject* const root = Field<ScriptObject*>(m, mesh, u"Animations");
        if (!root || (started && !again))
            return;
        ScriptObject* const tree = Is(m, *root, u"Engine.AnimTree") ? root : nullptr;
        const ScriptArray& nodes = Field<ScriptArray>(m, mesh, u"AnimTickArray");

        // A tree that was copied from one of the same kind knows its nodes already.
        const bool prepared = state.playing && tree && Field<ScriptArray>(m, *tree, u"AnimTickArray").count > 0;
        const auto copy = [&](ScriptObject& to, ScriptObject& from) {
            const std::vector<ScriptObject*> all = Nodes(m, from, u"AnimTickArray");
            Resize(m, to, u"AnimTickArray", int32_t(all.size()));
            std::copy(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, to, u"AnimTickArray").data));
        };
        if (prepared)
            copy(mesh, *tree);
        if (!tree || !Field<bool>(m, *tree, u"bParentNodeArrayBuilt"))
        {
            state.search++;
            FindParents(m, state, *root);
            if (tree)
                Field<bool>(m, *tree, u"bParentNodeArrayBuilt") = true;
        }
        Field<int32_t>(m, mesh, u"InitTag")++;
        if (!prepared)
        {
            const int32_t tag = ++Field<int32_t>(m, mesh, u"TickTag");
            Resize(m, mesh, u"AnimTickArray", 0);
            Append(m, mesh, u"AnimTickArray", root);
            Field<int32_t>(m, *root, u"TickArrayIndex") = 0;
            Field<ScriptObject*>(m, *root, u"SkelComponent") = &mesh;
            Field<int32_t>(m, *root, u"NodeTickTag") = tag;
            ListNodes(m, mesh, *root);
            if (tree)
                copy(*tree, mesh);
        }
        Resize(m, mesh, u"AnimTickRelevancyArray", 0), Resize(m, mesh, u"AnimTickRelevancyArray", nodes.count);
        Resize(m, mesh, u"AnimTickWeightsArray", nodes.count); // the next tick sets them all
        for (ScriptObject* node : Nodes(m, mesh, u"AnimTickArray"))
        {
            Field<ScriptObject*>(m, *node, u"SkelComponent") = &mesh;
            Field<int32_t>(m, *node, u"NodeTickTag") = Field<int32_t>(m, mesh, u"TickTag");
            StartNode(m, state, mesh, *node);
        }
        // 82711758 also makes a map from the names of shapes to the shapes of a face, which no script can see.
        if (tree)
            for (ScriptObject* shape : Nodes(m, *tree, u"RootMorphNodes")) // 824F0FF8
                if (shape)
                    throw NotWritten("an animation tree that changes the shape of a mesh");
        PlaceControls(m, state, mesh, tree);
        if (ScriptObject* owner = Field<ScriptObject*>(m, mesh, u"Owner"); tree && owner)
            m.Event(*owner, u"PostInitAnimTree", &mesh);
        started = true;
    }
}
