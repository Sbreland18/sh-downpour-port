#include "animation_turns.h"

#include "aims.h"
#include "animation_nodes.h"
#include "animation_poses.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "animations.h"
#include "bone_meshes.h"
#include "character_states.h"
#include "components.h"
#include "player_camera.h"
#include "poses.h"
#include "scalar_math.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr double kTiny = 0x1.5798ee2308c3ap-27, kLittle = 0x1.a36e2eb1c432dp-14; // 1e-8, 1e-4
        constexpr float kLeast = 0x1.5798eep-27f;

        void Resize(ScriptMachine& m, ScriptObject& o, const char16_t* list, int32_t count) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), count); }
        template <typename T> T* Data(const ScriptArray& list) { return reinterpret_cast<T*>(list.data); }

        ScriptObject& MeshOf(ScriptMachine& m, ScriptObject& node)
        {
            ScriptObject* const mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
            return mesh ? *mesh : throw ScriptError("a node of an animation tree without a mesh");
        }
        // Whose mesh it is, if that is a person of the class
        ScriptObject* PersonOf(ScriptMachine& m, ScriptObject& node, const char16_t* cls = u"SHGame.SHPawn")
        {
            ScriptObject* const mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
            return mesh ? As(m, Field<ScriptObject*>(m, *mesh, u"Owner"), cls) : nullptr;
        }
        float TimeOf(ScriptMachine& m, ScriptObject& node, int32_t i) // BlendTimes
        {
            const ScriptArray& times = Field<ScriptArray>(m, node, u"BlendTimes");
            return i >= 0 && i < times.count ? Data<float>(times)[i] : throw ScriptError("a node of an animation tree without a time that it needs");
        }
        // How much of a change is made in this time, if all of it takes `whole`.
        float PartOf(float seconds, float whole) { return !(seconds < whole) ? 1.0f : seconds / whole; }
        float Limit(float x) { return x < 0.0f ? 0.0f : x < 1.0f ? x : 1.0f; }
        float LengthOf(const Vector& v) { return float(std::sqrt(double(MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y))))); }
        // Time that is left, less what passes now
        void Pass(float& left, float seconds)
        {
            const float rest = left - seconds;
            left = -rest >= 0.0f ? 0.0f : rest;
        }

        // ---- The time of an animation ----

        // Function 444 of a node: an animation below it is over. `late` seconds are left of this frame's, `rest` passed before.
        void Ended(ScriptMachine& m, EngineState& state, ScriptObject& node, ScriptObject& sequence, float rest, float late)
        {
            const auto forward = [&] { // 824ED348
                for (int32_t i = 0; i < Field<ScriptArray>(m, node, u"ParentNodes").count; i++)
                    if (ScriptObject* parent = At(Field<ScriptArray>(m, node, u"ParentNodes"), i))
                        Ended(m, state, *parent, sequence, rest, late);
            };
            if (Is(m, node, u"OurGameAnim.AnimSubTreeNode")) // 82A9FB18
            {
                const ScriptArray& parents = Field<ScriptArray>(m, node, u"ParentNodes");
                ScriptObject* const stage = parents.count ? As(m, At(parents, 0), u"OurGameAnim.AnimStageNode") : nullptr;
                if (!stage)
                    return forward();
                // 82A992A0, 82A97DB8: the states hear of it, unless it hardly counted
                if (!Is(m, MeshOf(m, *stage), u"OurGameAnim.AnimSkelMeshComponent") || Field<float>(m, sequence, u"NodeTotalWeight") < kLittle)
                    return;
                return StatesHearOfEnd(m, state, MeshOf(m, *stage), *stage, node, sequence);
            }
            if (Is(m, node, u"OurGameAnim.AnimNodeBlendRandom") && Field<bool>(m, node, u"bHandleAnimEnd")) // 82A8D380
                return ChooseRandom(m, state, node, Field<int32_t>(m, node, u"ActiveChildIndex"), Field<bool>(m, node, u"bAutomaticSequenceNodesPlay"));
            if (Is(m, node, u"OurGameAnim.AnimNodeBlendSequence")) // 82A8D878
                if (const int32_t now = Field<int32_t>(m, node, u"ActiveChildIndex"); now < Children(m, node).Count() - 1)
                    return ChooseChild(m, state, node, now + 1, Field<float>(m, node, u"BlendTime"));
            if (Is(m, node, u"OurGameAnim.AnimNodeBlendTurn")) // 82A8E8A8: the one that stands is never over
                if (Children(m, node).Node(0) == &sequence)
                    return;
            forward();
            if (Is(m, node, u"Engine.AnimNodeRandom")) // 824F6630
                if (Field<ScriptObject*>(m, node, u"PlayingSeqNode") == &sequence && Field<bool>(m, node, u"bPickedPendingChildIndex"))
                    PlayRandom(m, state, node, 0.0f, late);
        }

        // Function 472 of a node with a sequence, 824E4BD0
        void End(ScriptMachine& m, EngineState& state, ScriptObject& node, float rest, float late)
        {
            for (int32_t i = 0; i < Field<ScriptArray>(m, node, u"ParentNodes").count; i++)
                if (ScriptObject* parent = At(Field<ScriptArray>(m, node, u"ParentNodes"), i))
                    Ended(m, state, *parent, node, rest, late);
            ScriptObject& mesh = MeshOf(m, node);
            if (Field<bool>(m, node, u"bForceRefposeWhenNotPlaying"))
                if (int32_t& rests = Field<int32_t>(m, mesh, u"bForceRefpose"); !rests)
                    rests = 1, MarkComponent(m, state, mesh, Change::Everything);
            if (ScriptObject* owner = Field<ScriptObject*>(m, mesh, u"Owner"); owner && Field<bool>(m, node, u"bCauseActorAnimEnd"))
                m.Tell(*owner, u"OnAnimEnd", &node, rest, late);
        }

        // The rest of a division, as an animation that begins again needs it
        float Around(float time, float length) { return float(std::fmod(double(time), double(length))); }

        void Advance(ScriptMachine& m, EngineState& state, ScriptObject& node, float way, float seconds, bool notifies) // 824E4998
        {
            ScriptObject*& sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
            if (!sequence || way == 0.0f || seconds == 0.0f)
                return;
            if (Field<int32_t>(m, *sequence, u"NumFrames") > 1)
                ForgetPose(m, node);
            if (!Field<bool>(m, node, u"bNoNotifies") && notifies)
                if ((InGroup(m, node) && Field<bool>(m, node, u"bRelevant")) || !(Field<float>(m, node, u"NodeTotalWeight") < Field<float>(m, node, u"NotifyWeightThreshold")))
                {
                    SetOff(m, state, node, way);
                    if (!sequence)
                        return;
                }
            float& now = Field<float>(m, node, u"CurrentTime");
            const float to = now = way + now, length = Field<float>(m, *sequence, u"SequenceLength");
            const bool loops = Field<bool>(m, node, u"bLooping");
            if (to > length)
            {
                const float late = (to - length) / (way / seconds);
                if (loops)
                {
                    now = Around(to, length);
                    return;
                }
                now = length;
                StopAnimation(m, state, node);
                End(m, state, node, seconds - late, late);
            }
            else if (to < 0.0f)
            {
                if (loops)
                {
                    if (now = Around(to, length); now < 0.0f)
                        now = length + now;
                    return;
                }
                const float late = to / std::fabs(way / seconds);
                now = 0.0f;
                StopAnimation(m, state, node);
                End(m, state, node, late + seconds, late);
            }
        }

        // An animation that moves the camera
        void TickCameraFilm(ScriptMachine& m, EngineState& state, ScriptObject& node)
        {
            const bool plays = Field<bool>(m, node, u"bPlaying") && Field<bool>(m, node, u"bRelevant");
            if (ScriptObject* const film = Field<ScriptObject*>(m, node, u"ActiveCameraAnimInstance"))
            {
                if (CameraMovedBy(m, node) && plays)
                    Field<float>(m, *film, u"TransientScaleModifier") *= Field<float>(m, node, u"NodeTotalWeight");
                else
                    EndCameraFilm(m, state, node);
            }
            else if (plays && Field<bool>(m, node, u"bLoopCameraAnim"))
                StartCameraFilm(m, state, node);
        }

        void TickSequence(ScriptMachine& m, EngineState& state, ScriptObject& node, float seconds) // 824E46F8
        {
            ScriptObject* const sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
            ScriptObject& mesh = MeshOf(m, node);
            if (!InGroup(m, node))
            {
                Field<float>(m, node, u"PreviousTime") = Field<float>(m, node, u"CurrentTime");
                if (Field<bool>(m, node, u"bPlaying") && sequence)
                    Advance(m, state, node, Field<float>(m, mesh, u"GlobalAnimRateScale") * Field<float>(m, *sequence, u"RateScale") * Field<float>(m, node, u"Rate") * seconds, seconds, !Field<bool>(m, mesh, u"bUseRawData"));
            }
            else if (ScriptObject* const tree = sequence ? As(m, Field<ScriptObject*>(m, mesh, u"Animations"), u"Engine.AnimTree") : nullptr)
                if (const int32_t i = GroupNamed(m, *tree, Field<ScriptName>(m, node, u"SynchGroupName")); i != -1)
                {
                    // The one of a group that counts most leads the others; they all go on once the whole tree is done.
                    const Members group = InList(m, *tree, u"AnimGroups", Field<ScriptArray>(m, *tree, u"AnimGroups"), i);
                    const auto counts_more = [&](ScriptObject* than) { return !than || Field<float>(m, *than, u"NodeTotalWeight") < Field<float>(m, node, u"NodeTotalWeight"); };
                    if (ScriptObject*& master = group.Get<ScriptObject*>(u"SynchMaster"); Field<bool>(m, node, u"bSynchronize") && !Field<bool>(m, node, u"bForceAlwaysSlave") && counts_more(master))
                    {
                        const bool follows = master;
                        master = &node;
                        if (follows && Field<bool>(m, node, u"bJustBecameRelevant"))
                            SetSequencePosition(m, state, node, PositionAt(m, node, group.Get<float>(u"SynchPctPosition")), false);
                    }
                    if (ScriptObject*& tells = group.Get<ScriptObject*>(u"NotifyMaster"); !Field<bool>(m, node, u"bNoNotifies") && counts_more(tells))
                        tells = &node;
                    ScriptArray& nodes = group.Get<ScriptArray>(u"SeqNodes");
                    InsertInArray(group.ElementOf(u"SeqNodes"), nodes, nodes.count, 1);
                    Data<ScriptObject*>(nodes)[nodes.count - 1] = &node;
                }
            TickCameraFilm(m, state, node);
        }

        void TickGroups(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& tree, float seconds) // 824F08C8
        {
            const ScriptArray& groups = Field<ScriptArray>(m, tree, u"AnimGroups");
            for (int32_t i = 0; i < groups.count; i++)
            {
                const Members group = InList(m, tree, u"AnimGroups", groups, i);
                const ScriptArray& nodes = group.Get<ScriptArray>(u"SeqNodes");
                if (!nodes.count)
                    continue;
                ScriptObject *&master = group.Get<ScriptObject*>(u"SynchMaster"), *&tells = group.Get<ScriptObject*>(u"NotifyMaster");
                const auto leads = [&] { return master && Field<ScriptObject*>(m, *master, u"AnimSeq") && Field<bool>(m, *master, u"bSynchronize"); };
                if (!leads())
                    master = nullptr;
                if (tells && (!Field<ScriptObject*>(m, *tells, u"AnimSeq") || Field<bool>(m, *tells, u"bNoNotifies")))
                    tells = nullptr;
                const float each = Field<float>(m, mesh, u"GlobalAnimRateScale") * group.Get<float>(u"RateScale") * seconds;
                const auto way_of = [&](ScriptObject& node) { return Field<float>(m, *Field<ScriptObject*>(m, node, u"AnimSeq"), u"RateScale") * Field<float>(m, node, u"Rate") * each; };
                const auto go_on = [&](ScriptObject& node) { // by itself
                    Field<float>(m, node, u"PreviousTime") = Field<float>(m, node, u"CurrentTime");
                    if (Field<ScriptObject*>(m, node, u"AnimSeq") && Field<bool>(m, node, u"bPlaying"))
                        Advance(m, state, node, way_of(node), seconds, &node == tells);
                };
                if (!master)
                {
                    for (int32_t k = 0; k < nodes.count; k++)
                        if (ScriptObject* node = At(nodes, k))
                            go_on(*node);
                    continue;
                }
                ScriptObject& first = *master;
                const float way = way_of(first), before = PartNow(m, first);
                if (Field<bool>(m, first, u"bRelevant"))
                    go_on(first);
                if (master != &first)
                    continue;
                const float after = group.Get<float>(u"SynchPctPosition") = PartNow(m, first);
                for (int32_t k = 0; k < nodes.count; k++)
                {
                    ScriptObject* const node = At(nodes, k);
                    ScriptObject* const sequence = node && node != &first ? Field<ScriptObject*>(m, *node, u"AnimSeq") : nullptr;
                    if (!sequence)
                        continue;
                    const float length = Field<float>(m, *sequence, u"SequenceLength");
                    if (!Field<bool>(m, *node, u"bSynchronize") || !(length > 0.0f))
                    {
                        if (Field<bool>(m, *node, u"bPlaying"))
                            go_on(*node);
                        continue;
                    }
                    SetSequencePosition(m, state, *node, PositionAt(m, *node, before), false);
                    float to = Around(PositionAt(m, *node, after) - Field<float>(m, *node, u"CurrentTime"), length);
                    if (to * way < 0.0f) // it began again
                        to = to < 0.0f ? length + to : to - length;
                    Advance(m, state, *node, to, seconds, node == tells);
                }
            }
        }

        // ---- The title's own nodes with a sequence ----

        struct Partner
        {
            ScriptObject *stage = nullptr, *branch = nullptr;
            int32_t plays = -1; // which child of the branch, if the branch is the one that moves the bones
        };
        // The branch of another stage that an animation goes together with.
        Partner PartnerOf(ScriptMachine& m, ScriptObject& node)
        {
            const auto name = [&](const char16_t* field) { return Field<ScriptName>(m, node, field); };
            for (const char16_t* one : { u"OtherAnimStageNodeName", u"OtherAnimSubTreeNodeName", u"OtherAnimSubTreeLinkName" })
                if (name(one) == ScriptName{})
                    return {};
            ScriptObject& mesh = MeshOf(m, node);
            Partner found;
            if (Is(m, mesh, u"OurGameAnim.AnimSkelMeshComponent"))
                found.stage = StageNamed(m, mesh, name(u"OtherAnimStageNodeName"));
            if (found.stage)
                found.branch = BranchNamed(m, *found.stage, name(u"OtherAnimSubTreeNodeName"));
            if (found.branch)
                if (ScriptObject* above = FirstAbove(m, *found.branch); above && Is(m, *above, u"OurGameAnim.AnimStageNode") && LastBranch(m, *above) == found.branch) // 82A9A9D0
                    found.plays = Field<int32_t>(m, *found.branch, u"ActiveChildIndex");
            return found;
        }
        void PlayPartner(ScriptMachine& m, EngineState& state, ScriptObject& node) // 82A8F860
        {
            const Partner other = PartnerOf(m, node);
            if (!other.branch)
                return;
            const int32_t child = ChildNamed(m, *other.branch, Field<ScriptName>(m, node, u"OtherAnimSubTreeLinkName"));
            if (child != -1 && child != other.plays)
                PlayOnBranch(m, state, *other.branch, child, 0.2f);
        }
        void EndPartner(ScriptMachine& m, ScriptObject& node) // 82A8F998
        {
            const Partner other = PartnerOf(m, node);
            if (!other.branch || other.plays < 0)
                return;
            const Children children(m, *other.branch);
            if (other.plays < children.Count() && children[other.plays].Get<ScriptName>(u"Name") == Field<ScriptName>(m, node, u"OtherAnimSubTreeLinkName"))
                FadeStage(m, *other.stage, 0.2f);
        }

        // 82A8FE00. `ends`: others hear when it is over; `notifies`: it may set things off.
        void AdvanceCustom(ScriptMachine& m, EngineState& state, ScriptObject& node, float seconds, bool ends, bool notifies)
        {
            if (Field<bool>(m, node, u"bDoNotTick"))
                return;
            float &now = Field<float>(m, node, u"CurrentTime"), &before = Field<float>(m, node, u"PreviousTime");
            const bool plays = Field<bool>(m, node, u"bPlaying");
            if (!Field<bool>(m, node, u"bKeepPreviousTime") || plays)
                before = now;
            ScriptObject*& sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
            if (!sequence || !plays)
                return;
            const float way = Field<float>(m, MeshOf(m, node), u"GlobalAnimRateScale") * Field<float>(m, *sequence, u"RateScale") * Field<float>(m, node, u"Rate") * seconds;
            if (Field<int32_t>(m, *sequence, u"NumFrames") > 1)
                ForgetPose(m, node);
            Field<float>(m, node, u"CurrentDeltaTime") = seconds, Field<float>(m, node, u"CurrentMoveDelta") = way;
            if (!Field<bool>(m, node, u"bNoNotifies") && notifies && Field<float>(m, node, u"NodeTotalWeight") > Field<float>(m, node, u"NotifyWeightThreshold"))
            {
                SetOff(m, state, node, way);
                if (!sequence)
                    return;
            }
            now = now + way;
            const auto length = [&] { return Field<float>(m, *sequence, u"SequenceLength"); };
            bool& forced = Field<bool>(m, node, u"bForceAnimEndNotify");
            if (Field<bool>(m, node, u"bLooping"))
            {
                if ((now > length() || now < 0.0f) && !(length() > 0.0f))
                    throw ScriptError("an animation without a length that plays again and again"); // the original never ends here
                while (way >= 0.0f && now > length())
                    now = now - length();
                while (way < 0.0f && now < 0.0f)
                    now = length() + now;
                return;
            }
            const auto over = [&](float by) {
                forced = false;
                const float late = by / (way / seconds);
                End(m, state, node, seconds - late, late);
            };
            if (!(way < 0.0f))
            {
                const float early = EndsBefore(m, node);
                const float end = early < kTiny ? length() * Field<float>(m, node, u"AnimEndPct") : -(length() - early) >= 0.0f ? 0.0f : length() - early;
                if (ends && (forced || (!(before > end) && now > end)))
                {
                    over(now - end);
                    if (!sequence)
                        return;
                }
                if (!(now > length()))
                    return;
                now = length();
            }
            else
            {
                if (ends && (forced || (!(before < 0.0f) && now < 0.0f)))
                {
                    over(-now);
                    if (!sequence)
                        return;
                }
                if (!(now < 0.0f))
                    return;
                now = 0.0f;
            }
            StopAnimation(m, state, node);
        }

        void TickCustom(ScriptMachine& m, EngineState& state, ScriptObject& node, float seconds) // 82A8FAA0
        {
            if (Field<ScriptObject*>(m, node, u"OldAnimSeq"))
                if (float& left = Field<float>(m, node, u"SwitchAnimBlendTime2Go"); left = left - seconds, left < 0.0f)
                    Field<ScriptObject*>(m, node, u"OldAnimSeq") = nullptr, Field<int32_t>(m, node, u"OldAnimLinkupIndex") = -1;
            const ScriptArray& queue = Field<ScriptArray>(m, node, u"CustomSequenceQueue");
            if (InGroup(m, node))
            {
                Resize(m, node, u"CustomSequenceQueue", 0);
                TickSequence(m, state, node, seconds);
            }
            else if (Field<bool>(m, node, u"bUseBlendingQueue") && queue.count > 0 && !Field<bool>(m, node, u"bLooping"))
            {
                float &now = Field<float>(m, node, u"CurrentTime"), &before = Field<float>(m, node, u"PreviousTime");
                bool& plays = Field<bool>(m, node, u"bPlaying");
                for (int32_t i = 0; i < queue.count; i++)
                {
                    const Members one = InList(m, node, u"CustomSequenceQueue", queue, i);
                    const bool last = i == queue.count - 1;
                    before = one.Get<float>(u"PreviousTime"), now = one.Get<float>(u"CurrentTime"), plays = one.Get<bool>(u"bPlaying");
                    AdvanceCustom(m, state, node, seconds, last, last);
                    if (i >= queue.count)
                        break;
                    const Members after = InList(m, node, u"CustomSequenceQueue", queue, i);
                    after.Get<float>(u"PreviousTime") = before, after.Get<float>(u"CurrentTime") = now, after.Get<bool>(u"bPlaying") = plays;
                    if (float& left = after.Get<float>(u"BlendTime2Go"); !(left < seconds))
                        left = left - seconds;
                    else if (left = 0.0f; i > 0) // it counts alone, and those before it are gone
                        RemoveFromArray(ElementOf(m, node, u"CustomSequenceQueue"), Field<ScriptArray>(m, node, u"CustomSequenceQueue"), 0, i), i = 0;
                }
                if (queue.count == 1)
                    Resize(m, node, u"CustomSequenceQueue", 0);
            }
            else
                AdvanceCustom(m, state, node, seconds, true, true);
            TickCameraFilm(m, state, node);

            Field<bool>(m, node, u"bForceAnimEndNotify") = false;
            const float weight = Field<float>(m, node, u"NodeTotalWeight");
            float& before = Field<float>(m, node, u"PrevTickNodeTotalWeight");
            bool& grows = Field<bool>(m, node, u"bBlendingIn");
            if (weight > before)
            {
                if (!grows && Field<bool>(m, node, u"bPlayOtherAnim")) // 82A8F470
                    PlayPartner(m, state, node);
                grows = true;
            }
            else
                grows = false;
            before = Field<float>(m, node, u"NodeTotalWeight");
        }

        // ---- Nodes that mix others ----

        void TickBlend(ScriptMachine& m, ScriptObject& node, float seconds, bool added) // 824ED818, 824EE3C0
        {
            float &weight = Field<float>(m, node, u"Child2Weight"), &left = Field<float>(m, node, u"BlendTimeToGo");
            const float wanted = Field<float>(m, node, u"Child2WeightTarget");
            if (left > seconds)
                weight = left > 0.0f ? MulAdd((wanted - weight) / left, seconds, weight) : weight, left = left > 0.0f ? left - seconds : left;
            else if (left > 0.0f)
                weight = wanted, left = 0.0f;
            const Children children(m, node);
            children.Weight(0) = added ? 1.0f : 1.0f - weight, children.Weight(1) = weight;
            PassWeights(m, node);
        }

        void TickList(ScriptMachine& m, EngineState& state, ScriptObject& node, float seconds) // 824EF4A0
        {
            const Children children(m, node);
            const int32_t active = Field<int32_t>(m, node, u"ActiveChildIndex");
            if (Field<bool>(m, node, u"bJustBecameRelevant") && Field<bool>(m, node, u"bForceChildFullWeightWhenBecomingRelevant") && active >= 0 && active < children.Count() && children.Weight(active) != 1.0f)
                ChooseChild(m, state, node, active, 0.0f);
            if (float& left = Field<float>(m, node, u"BlendTimeToGo"); left > 0.0f)
            {
                const ScriptArray& wanted = Field<ScriptArray>(m, node, u"TargetWeight");
                if (wanted.count < children.Count())
                    throw ScriptError("a list of animations that has not been started");
                const bool done = !(left > seconds);
                for (int32_t i = 0; i < children.Count(); i++)
                {
                    float& weight = children.Weight(i);
                    const float to = Data<float>(wanted)[i];
                    weight = done ? to : MulAdd((to - weight) / left, seconds, weight);
                }
                left = done ? 0.0f : left - seconds;
            }
            PassWeights(m, node);
        }

        void TickBySpeed(ScriptMachine& m, EngineState& state, ScriptObject& node, float seconds) // 824EFD50
        {
            const int32_t count = Children(m, node).Count();
            const ScriptArray& limits = Field<ScriptArray>(m, node, u"Constraints");
            if (count >= 2 && limits.count >= count)
            {
                const float* const limit = Data<float>(limits);
                ScriptObject* const owner = Field<ScriptObject*>(m, MeshOf(m, node), u"Owner");
                float& speed = Field<float>(m, node, u"Speed");
                if (owner) // function 468, 824EFF70
                    speed = LengthOf(Field<Vector>(m, *owner, Field<bool>(m, node, u"bUseAcceleration") ? u"Acceleration" : u"Velocity"));
                int32_t channel = 0;
                while (channel < count - 1 && speed > limit[channel])
                    channel++;
                if (channel > 0 && !((speed - limit[channel - 1]) / (limit[channel] - limit[channel - 1]) > Field<float>(m, node, u"BlendDownPerc")))
                    channel--;
                int32_t& last = Field<int32_t>(m, node, u"LastChannel");
                float& waits = Field<float>(m, node, u"BlendDelayRemaining");
                const float up = Field<float>(m, node, u"BlendUpDelay"), down = Field<float>(m, node, u"BlendDownDelay");
                bool change = channel != last;
                if (!change)
                    waits = 0.0f;
                else if (up > 0.0f || down > 0.0f)
                {
                    if (waits == 0.0f)
                        waits = channel > last ? up : down;
                    if (waits > 0.0f)
                    {
                        waits = waits - seconds;
                        if (change = !(waits > 0.0f); change)
                            waits = 0.0f;
                    }
                }
                if (change)
                {
                    ChooseChild(m, state, node, channel, Field<float>(m, node, channel < last ? u"BlendDownTime" : u"BlendUpTime"));
                    last = channel;
                }
            }
            TickList(m, state, node, seconds);
        }

        void TickRandom(ScriptMachine& m, EngineState& state, ScriptObject& node, float seconds) // 824F6CF8
        {
            const int32_t active = Field<int32_t>(m, node, u"ActiveChildIndex");
            const ScriptArray& infos = Field<ScriptArray>(m, node, u"RandomInfo");
            if (active < 0 || active >= infos.count)
                PlayRandom(m, state, node, 0.0f, 0.0f);
            else
            {
                const Members info = InList(m, node, u"RandomInfo", infos, active);
                ScriptObject* const plays = Field<ScriptObject*>(m, node, u"PlayingSeqNode");
                int32_t& next = Field<int32_t>(m, node, u"PendingChildIndex");
                float& before = info.Get<float>(u"LastPosition");
                if (!Field<bool>(m, node, u"bPickedPendingChildIndex") && plays && InGroup(m, *plays) && Field<bool>(m, *plays, u"bLooping") && RateOf(m, *plays) * (Field<float>(m, *plays, u"CurrentTime") - before) < 0.0f)
                    next = PickRandom(m, node);
                if (plays)
                    before = Field<float>(m, *plays, u"CurrentTime");
                if (const float time = info.Get<float>(u"BlendInTime"); active != next && time > 0.0f && plays && Field<ScriptObject*>(m, *plays, u"AnimSeq"))
                    if (const float left = TimeLeft(m, *plays); !(left > time)) // all that is left of this one is for the change
                        PlayRandom(m, state, node, left, 0.0f);
            }
            TickList(m, state, node, seconds);
        }

        void TickOwnList(ScriptMachine& m, ScriptObject& node, float seconds) // 82A8B090
        {
            PassWeights(m, node);
            float& left = Field<float>(m, node, u"TimeToBlend");
            if (!(left > 0.0f))
                return;
            const Children children(m, node);
            const int32_t active = Field<int32_t>(m, node, u"ActiveChild");
            const bool done = !(seconds < left);
            const float part = seconds / left;
            for (int32_t i = children.Count(); i-- > 0;)
            {
                float& weight = children.Weight(i);
                weight = done ? (i == active ? 1.0f : 0.0f) : MulAdd(i == active ? 1.0f - weight : -weight, part, weight);
            }
            left = done ? 0.0f : left - seconds;
        }

        void TickByTurning(ScriptMachine& m, ScriptObject& node, float seconds) // 82A8B5C8
        {
            float &value = Field<float>(m, node, u"BlendValue"), &wanted = Field<float>(m, node, u"DstBlendValue");
            if (ScriptObject* person = PersonOf(m, node, u"Engine.Pawn"))
            {
                Rotator& before = Field<Rotator>(m, node, u"PreviousPawnRotation");
                const Rotator& now = Field<Rotator>(m, *person, u"Rotation");
                const Matrix turned = Matrix::FromRotationAndOrigin(now, {}) * Matrix::FromRotationAndOrigin(before, {}).Inverse();
                const float angle = float(Atan2(double(turned.m[0][1]), double(turned.m[0][0])));
                const float each = seconds > kTiny ? 1.0f / seconds : 0.0f; // of a second
                const float speed = float(double(angle * 180.0f) * 0x1.45f306dc9c883p-2 * double(each)); // degrees in a second
                const bool left = speed < 0.0f;
                const float full = Field<float>(m, node, left ? u"VelocityLeft" : u"VelocityRight"), part = full > kLittle ? speed / full : 0.0f;
                wanted = left ? (-1.0f - part >= 0.0f ? -1.0f : part) : (1.0f - part >= 0.0f ? part : 1.0f);
                before = now;
            }
            const float part = Eased(PartOf(seconds, std::fabs(wanted - value) * Field<float>(m, node, u"InterpolationTime")), Field<uint8_t>(m, node, u"InterpolationType"));
            value = MulAdd(wanted - value, part, value);
            const Children children(m, node);
            children.Weight(0) = value > 0.0f ? 0.0f : -value, children.Weight(1) = value > 0.0f ? value : 0.0f;
            PassWeights(m, node);
        }

        void TickByBalance(ScriptMachine& m, ScriptObject& node) // 82A8BC18
        {
            if (const Children children(m, node); children.Count() == 3)
            {
                const float balance = Field<float>(m, node, u"Balance");
                const bool right = balance > 0.0f;
                children.Weight(0) = right ? 0.0f : -balance, children.Weight(1) = right ? 1.0f - balance : balance + 1.0f, children.Weight(2) = right ? balance : 0.0f;
            }
            PassWeights(m, node);
        }

        void TickByDirection(ScriptMachine& m, ScriptObject& node, float seconds) // 82A8BC98: forwards, right, back, left
        {
            const Children children(m, node);
            const Vector& input = Field<Vector>(m, node, u"InputDirection");
            float ahead = input.x, right = input.y;
            if (!Field<bool>(m, node, u"bForceDirectControl"))
            {
                const bool own = Is(m, node, u"SHGame.AnimNodeBlendByDirectionSH"); // 82BEF9D0, otherwise 82A8C218
                ScriptObject *const person = PersonOf(m, node, u"Engine.Pawn"), *const walks = own ? PersonOf(m, node) : person;
                Matrix at;
                for (size_t i = 0; i < 4; i++)
                    at.m[i][i] = 1.0f;
                if (person)
                    at = ActorToWorld(m, *person);
                Vector way = walks ? Field<Vector>(m, *walks, own ? u"MoveVelocity" : u"Velocity") : Vector{};
                if (const float size = MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y)); size < kLeast)
                    way = {};
                else if (size != 1.0f)
                {
                    const float scale = float(1.0 / std::sqrt(double(size)));
                    way = { way.x * scale, way.y * scale, way.z * scale };
                }
                const auto along = [&](const std::array<float, 4>& axis) { return MulAdd(axis[0], way.x, MulAdd(axis[2], way.z, axis[1] * way.y)); };
                ahead = along(at.m[0]), right = along(at.m[1]);
            }
            std::array<float, 4> wanted{};
            float& left = Field<float>(m, node, u"TimeToBlend");
            if (children.Count() < 4)
                throw ScriptError("a node for four directions without four animations");
            if (const float all = std::fabs(ahead) + std::fabs(right); all > kTiny)
            {
                const size_t one = ahead > 0.0f ? 0 : 2, other = right > 0.0f ? 1 : 3;
                wanted[one] = one == 0 ? (other == 1 ? 1.0f / all * ahead : ahead / all) : -1.0f / all * ahead;
                wanted[other] = other == 1 ? (one == 0 ? 1.0f / all * right : right / all) : -1.0f / all * right;
                const auto time = [&](size_t i) { return std::fabs(wanted[i] - children.Weight(int32_t(i))); };
                const float first = time(one) * TimeOf(m, node, int32_t(one));
                left = MulAdd(MulSub(time(other), TimeOf(m, node, int32_t(other)), first), wanted[other], first);
            }
            else
                for (int32_t i = 0; i < 4; i++)
                    wanted[size_t(i)] = children.Weight(i);
            const float part = PartOf(seconds, left);
            Pass(left, seconds);
            for (int32_t i = 4; i-- > 0;)
                children.Weight(i) = MulAdd(wanted[size_t(i)] - children.Weight(i), part, children.Weight(i));
            if (Field<bool>(m, node, u"bUseScale"))
            {
                const float size = float(std::sqrt(double(MulAdd(input.y, input.y, input.x * input.x)))), full = size - 1.0f >= 0.0f ? 1.0f : size;
                float& scale = Field<float>(m, node, u"Scale");
                scale = MulAdd(full - scale, part, scale);
            }
            PassWeights(m, node);
        }

        // Between two levels of something: 0 below the first, 1 above the second.
        float Between(ScriptMachine& m, ScriptObject& node, float level)
        {
            const float least = Field<float>(m, node, u"MinLevel"), most = Field<float>(m, node, u"MaxLevel");
            return level < least ? 0.0f : level > most ? 1.0f : (level - least) / (most - least);
        }
        void SetTwo(const Children& children, float second) { children.Weight(0) = 1.0f - second, children.Weight(1) = second; }

        void TickByHealth(ScriptMachine& m, ScriptObject& node, float seconds) // 82BEFB30
        {
            if (ScriptObject* person = PersonOf(m, node))
            {
                const int32_t most = Field<int32_t>(m, *person, u"HealthMax");
                const float health = most > 0 ? Limit(float(Field<int32_t>(m, *person, u"Health")) / float(most)) : 0.0f, wanted = Between(m, node, health);
                const Children children(m, node);
                if (const float now = children.Weight(1); now != wanted)
                    SetTwo(children, MulAdd(wanted - now, PartOf(seconds, std::fabs(wanted - now) * (Field<ScriptArray>(m, node, u"BlendTimes").count > 0 ? TimeOf(m, node, 0) : 0.25f)), now));
            }
            PassWeights(m, node);
        }

        // 82BEFCB8: the fastest of the animations below a node
        float SpeedBelow(ScriptMachine& m, EngineState& state, ScriptObject* node)
        {
            float fastest = 0.0f;
            if (node && Is(m, *node, u"Engine.AnimNodeBlendBase"))
            {
                for (int32_t i = 0; i < Children(m, *node).Count(); i++)
                    if (const float speed = SpeedBelow(m, state, Children(m, *node).Node(i)); speed > fastest)
                        fastest = speed;
            }
            else if (node && Is(m, *node, u"OurGameAnim.AnimNodeCustomSequence"))
            {
                BeginNode(m, state, MeshOf(m, *node), *node);
                fastest = Field<float>(m, *node, u"Speed");
            }
            return fastest;
        }

        // 82BF0040: how fast each child of a node moves its person
        const ScriptArray& SpeedsOf(ScriptMachine& m, EngineState& state, ScriptObject& node)
        {
            const Children children(m, node);
            const ScriptArray& speeds = Field<ScriptArray>(m, node, u"Velocities");
            if (const int32_t count = children.Count(); speeds.count != count)
            {
                Resize(m, node, u"Velocities", 0), Resize(m, node, u"Velocities", count);
                for (int32_t i = 0; i < count; i++)
                    Data<float>(speeds)[i] = SpeedBelow(m, state, children.Node(i));
            }
            return speeds;
        }

        // A node and all below it, also what stages carry. Function 496
        void EachBelow(ScriptMachine& m, ScriptObject* node, std::vector<ScriptObject*>& all)
        {
            if (!node || std::ranges::find(all, node) != all.end())
                return;
            all.push_back(node);
            if (Is(m, *node, u"Engine.AnimNodeBlendBase"))
                for (int32_t i = 0; i < Children(m, *node).Count(); i++)
                    EachBelow(m, Children(m, *node).Node(i), all);
        }

        void TickByGait(ScriptMachine& m, EngineState& state, ScriptObject& node, float seconds) // 82BEFD70: standing, walking, running
        {
            const Children children(m, node);
            const int32_t count = children.Count();
            float wanted = float(count - 1) * Field<float>(m, node, u"SliderPosition");
            if (ScriptObject* person = PersonOf(m, node))
            {
                const float speed = LengthOf(Field<Vector>(m, *person, u"MoveVelocity"));
                if (Field<bool>(m, *person, u"bNormalizedMoveVelocity"))
                    wanted = speed;
                else
                {
                    const ScriptArray& speeds = SpeedsOf(m, state, node);
                    int32_t i = 0;
                    while (i < speeds.count && !(speed < Data<float>(speeds)[i]))
                        i++;
                    wanted = i == speeds.count ? float(i - 1) : 0.0f;
                    if (i > 0 && i < speeds.count)
                        wanted = (speed - Data<float>(speeds)[i - 1]) / (Data<float>(speeds)[i] - Data<float>(speeds)[i - 1]) + float(i - 1);
                }
            }
            float &now = Field<float>(m, node, u"ActiveState"), &target = Field<float>(m, node, u"TargetState"), &left = Field<float>(m, node, u"TimeToBlend");
            { // 82BF00E8
                const float most = float(count - 1);
                wanted = wanted < 0.0f ? 0.0f : wanted < most ? wanted : most;
                if (!Field<bool>(m, node, u"bBlendStandAndWalk") && wanted < 1.0f)
                    wanted = float(int32_t(Floor(double(wanted + 0.5f))));
                if (std::fabs(wanted - target) > 0.01f)
                {
                    const float each = 1.0f / most, from = now * each, to = each * wanted;
                    left = to > from ? (to - from) * Field<float>(m, node, u"BlendTimeUp") : (from - to) * Field<float>(m, node, u"BlendTimeDown");
                    target = wanted;
                }
            }
            const float part = PartOf(seconds, left);
            Pass(left, seconds);
            now = MulAdd(target - now, part, now);
            int32_t first = WholeNumber(now);
            float weight = 1.0f - (now - float(first));
            if (first == count - 1)
                first--, weight = 0.0f;
            for (int32_t i = 0; i < count; i++)
                children.Weight(i) = i == first ? weight : i == first + 1 && i > 0 ? 1.0f - weight : 0.0f;
            PassWeights(m, node);
        }

        void TickByStyle(ScriptMachine& m, ScriptObject& node, float seconds) // 82BF0680
        {
            ScriptObject& mesh = MeshOf(m, node);
            if (Is(m, mesh, u"SHGame.SHAnimSkelMeshComponent"))
                if (ScriptObject *const style = Field<ScriptObject*>(m, mesh, u"LocomotionStyle"), *&known = Field<ScriptObject*>(m, node, u"LocomotionStyle"); style != known)
                    if (known = style; style)
                    {
                        const ScriptName name = Field<ScriptName>(m, *m.DefaultObject(style), u"StyleName");
                        for (int32_t i = 0; i < Children(m, node).Count(); i++)
                            if (Children(m, node)[i].Get<ScriptName>(u"Name") == name)
                                BeginChoice(m, node, i);
                    }
            TickOwnList(m, node, seconds);
        }

        void TickByPose(ScriptMachine& m, ScriptObject& node, float seconds) // 82A8C500: the first child stands, the second one crouches
        {
            if (ScriptObject* const person = PersonOf(m, node, u"Engine.Pawn"))
                BeginChoice(m, node, Field<bool>(m, *person, u"bIsCrouched"));
            TickOwnList(m, node, seconds);
        }

        void TickByScare(ScriptMachine& m, ScriptObject& node, float seconds) // 82BF0900
        {
            if (ScriptObject* person = PersonOf(m, node))
            {
                const Children children(m, node);
                const float now = children.Weight(1), wanted = Limit(Field<float>(m, *person, u"ScareLevel")), change = wanted - now, slowest = TimeOf(m, node, 0);
                const float time = std::fabs(change) * MulAdd(TimeOf(m, node, 1) - slowest, wanted, slowest);
                SetTwo(children, MulAdd(change, PartOf(seconds, time), now));
            }
            PassWeights(m, node);
        }

        void TickByStamina(ScriptMachine& m, ScriptObject& node) // 82BF0A88
        {
            if (ScriptObject* person = PersonOf(m, node))
            {
                const auto part = [&](const char16_t* what, const char16_t* most) {
                    const float full = Field<float>(m, *person, most);
                    return full > kLittle ? Limit(Field<float>(m, *person, what) / full) : 0.0f;
                };
                const auto runs = [&] { return part(u"m_Stamina", u"m_MaximalStamina"); };
                const auto fights = [&] { return part(u"m_CombatStamina", u"m_MaximalCombatStamina"); };
                const uint8_t type = Field<uint8_t>(m, node, u"StaminaType");
                float level = 1.0f;
                if (type == 0)
                    level = runs();
                else if (type == 1)
                    level = fights();
                else if (type == 2)
                    level = (fights() + runs()) * 0.5f;
                else if (type == 3)
                    level = std::min(fights(), runs());
                SetTwo(Children(m, node), Between(m, node, level));
            }
            PassWeights(m, node);
        }

        // 82A8E648: all animations that turn a person in the branch take the same time, the mean of their own.
        void MatchTurns(ScriptMachine& m, ScriptObject& node)
        {
            int32_t index = 0;
            ScriptObject* const branch = BranchAbove(m, node, index);
            if (!branch)
                return;
            const auto length = [&](ScriptObject& one) {
                ScriptObject& sequence = *Field<ScriptObject*>(m, one, u"AnimSeq");
                const float rate = Field<float>(m, sequence, u"RateScale");
                return rate > kTiny ? Field<float>(m, sequence, u"SequenceLength") / rate : 0.0f;
            };
            std::vector<ScriptObject*> all;
            float sum = 0.0f, weights = 0.0f;
            const Children branches(m, *branch);
            if (index >= 0 && index < branches.Count() && branches.Node(index))
                for (ScriptObject* one : NodesBelow(m, branches.Node(index)))
                {
                    if (!Is(m, *one, u"OurGameAnim.AnimNodeBlendTurn"))
                        continue;
                    Field<int32_t>(m, *one, u"SynchroTag") = Field<int32_t>(m, MeshOf(m, node), u"TickTag");
                    const Children turns(m, *one);
                    for (int32_t i = 1; i < turns.Count(); i++) // the first one stands
                        if (ScriptObject* turn = As(m, turns.Node(i), u"Engine.AnimNodeSequence"); turn && Field<ScriptObject*>(m, *turn, u"AnimSeq"))
                            if (const float own = length(*turn); own > kTiny)
                            {
                                const float weight = turns.Weight(i) * Field<float>(m, *one, u"NodeTotalWeight");
                                sum = MulAdd(weight, own, sum), weights = weight + weights;
                                all.push_back(turn);
                            }
                }
            if (!(sum > kTiny) || !(weights > kTiny))
                return;
            const float each = 1.0f / (sum / weights);
            for (ScriptObject* turn : all)
                Field<float>(m, *turn, u"Rate") = each * length(*turn);
        }

        // ---- Walking to the side, 82C70B48 ----

        Quaternion ToLength1(const Quaternion& q)
        {
            const float size = MulAdd(q.w, q.w, MulAdd(q.z, q.z, MulAdd(q.x, q.x, q.y * q.y)));
            if (!(size > kLeast))
                return { 0, 0, 0, 1 };
            const float scale = float(1.0 / std::sqrt(double(size)));
            return { q.x * scale, q.y * scale, q.z * scale, q.w * scale };
        }
        Quaternion Mixed(const Quaternion& a, const Quaternion& b, float part)
        {
            const float left = 1.0f - part;
            return ToLength1({ left * a.x + b.x * part, left * a.y + b.y * part, left * a.z + b.z * part, left * a.w + b.w * part });
        }

        void FollowWay(ScriptMachine& m, ScriptObject& node, float seconds) // 82C70510: where the person goes, as it sees that itself, smoothly
        {
            const auto rate = [&](const char16_t* field) {
                const float part = Field<float>(m, node, field) * seconds;
                return 0.1f - part >= 0.0f ? part : 0.1f;
            };
            const float part = rate(u"InputSmoothingRate"), back = rate(u"FeedbackSmoothingRate");
            bool& moves = Field<bool>(m, node, u"HasMove");
            Vector& smooth = Field<Vector>(m, node, u"MoveSmooth");
            Quaternion &error = Field<Quaternion>(m, node, u"MoveErrorFeedback"), &slow_error = Field<Quaternion>(m, node, u"MoveErrorFeedbackSmoothed");
            ScriptObject* const person = PersonOf(m, node);
            if (!person)
                throw ScriptError("steps to the side of nobody");
            const Vector& way = Field<Vector>(m, *person, u"MoveVelocity");
            moves = !(std::fabs(way.x) < 0.1f) || !(std::fabs(way.y) < 0.1f) || !(std::fabs(way.z) < 0.1f);
            if (!moves)
            {
                const float left = 1.0f - part;
                smooth = { smooth.x * left, smooth.y * left, smooth.z * left };
                slow_error = Mixed(slow_error, { 0, 0, 0, 1 }, back);
                error = { 0, 0, 0, 1 };
                return;
            }
            const Quaternion turn = ToQuaternion(Matrix::FromRotationAndOrigin(Field<Rotator>(m, *person, u"Rotation"), {}));
            Vector to = Turned({ -turn.x, -turn.y, -turn.z, turn.w }, way);
            to.Normalize(kLeast);
            bool anew = true;
            if (const float size = LengthOf(smooth); size > 0.2f)
            {
                const float scale = 1.0f / size;
                smooth = { smooth.x * scale, smooth.y * scale, smooth.z * scale };
                if (const float same = MulAdd(smooth.x, to.x, MulAdd(to.z, smooth.z, to.y * smooth.y)); same > 0.98f)
                {
                    const float left = 1.0f - part;
                    smooth = { left * smooth.x + to.x * part, left * smooth.y + to.y * part, left * smooth.z + to.z * part };
                    anew = false;
                }
                else if (same > 0.7f) // a little to the side where it goes
                {
                    const Vector side{ -smooth.y * part, smooth.x * part, part * 0.0f };
                    const bool right = MulAdd(to.z, 0.0f, MulAdd(smooth.x, to.y, -smooth.y * to.x)) > 0.0f;
                    smooth = right ? Vector{ smooth.x + side.x, smooth.y + side.y, smooth.z + side.z } : Vector{ smooth.x - side.x, smooth.y - side.y, smooth.z - side.z };
                    anew = false;
                }
            }
            if (anew)
                smooth = to, slow_error = error = { 0, 0, 0, 1 };
            else
                smooth.Normalize(kLeast);
            smooth.Normalize(kLeast);

            Vector& raw = Field<Vector>(m, node, u"RawMoveDirection");
            raw = { smooth.x, smooth.y, 0.0f };
            raw.Normalize(kLeast);
            slow_error = Mixed(slow_error, error, back);
            Field<Vector>(m, node, u"MoveDirection") = Turned(slow_error, raw);
        }

        void TickSideways(ScriptMachine& m, EngineState& state, ScriptObject& node, float seconds)
        {
            FollowWay(m, node, seconds);
            const Children children(m, node); // forwards, right, back and left, and what is added to each
            if (children.Count() < 8)
                throw ScriptError("steps to the side without their eight animations");
            const Vector& way = Field<Vector>(m, node, u"MoveDirection");
            const bool moves = Field<bool>(m, node, u"HasMove");
            int32_t zone = -1;
            if (moves)
            {
                const float flat = way.z * 0.0f, along[] = { way.x + MulAdd(way.y, 0.0f, flat), way.x * 0.0f + way.y + flat, MulAdd(way.y, 0.0f, flat) - way.x, way.x * 0.0f - way.y + flat };
                float most = 0.0f;
                for (int32_t i = 0; i < 4; i++)
                    if (along[i] > most)
                        most = along[i], zone = i;
            }
            const float widest = float(double(Field<float>(m, node, u"MaximumStrafeAngle")) * 0x1.1df46a2529d39p-6);
            int32_t& now = Field<int32_t>(m, node, u"CurrentStrafeZone");
            const int32_t before = now;
            const ObjectVariable& weights = *node.type->by_name.at({ m.World().Names().Index(u"DesiredWeights"), 0 });
            float* const wanted = reinterpret_cast<float*>(node.data + weights.offset);
            constexpr float kAhead[] = { 1.0f, 0.0f, -1.0f, 0.0f }, kRight[] = { 0.0f, 1.0f, 0.0f, -1.0f };
            if (now < -1 || now > 3)
                throw ScriptError("steps into a direction that is none");
            const bool changes = zone != -1 && now != zone && (now == -1 || MulAdd(kAhead[now], way.x, MulAdd(way.z, 0.0f, way.y * kRight[now])) < float(Cos(double(widest))));
            float& left = Field<float>(m, node, u"TimeToBlend");
            if (changes)
            {
                for (int32_t i = 0; i < 4; i++)
                    wanted[i] = i == zone ? 1.0f : 0.0f;
                Field<Quaternion>(m, node, u"MoveErrorFeedbackSmoothed") = { 0, 0, 0, 1 };
                left = TimeOf(m, node, zone);
                now = zone;
            }
            if (ScriptObject *const added = As(m, children.Node(now + 4), u"OurGameAnim.AnimNodeCustomSequence"), *const sequence = added ? Field<ScriptObject*>(m, *added, u"AnimSeq") : nullptr; moves && sequence)
            {
                if (now == -1)
                    throw ScriptError("steps into no direction");
                // The added animation leans from one side to the other.
                const float ahead[] = { way.x, way.y, -way.x, -way.y }, side[] = { way.y, -way.x, -way.y, way.x };
                const float angle = float(Acos(double(ahead[now]))), lean = (widest - angle >= 0.0f ? angle : widest) / widest;
                const float place = Limit(-side[now] < 0.0f ? LessMul(lean, 0.5f, 0.5f) : (lean + 1.0f) * 0.5f), length = Field<float>(m, *sequence, u"SequenceLength");
                float& goal = Field<float>(m, node, u"DesiredAddPosition");
                if (changes && !(double(children.Weight(now + 4)) > 0x1.47ae147ae147bp-7)) // it does not show yet: from the side where the last one ended
                {
                    if (before == ((now - 1) & 3))
                        goal = 0.0f;
                    else if (before == ((now + 1) & 3))
                        goal = length;
                    SetSequencePosition(m, state, *added, goal, false);
                }
                else
                    goal = length * place;
                const float step = Field<float>(m, node, u"AddRate") * seconds, part = 1.0f - step >= 0.0f ? step : 1.0f;
                SetSequencePosition(m, state, *added, MulAdd(1.0f - part, Field<float>(m, *added, u"CurrentTime"), goal * part), false);
            }
            const float part = PartOf(seconds, left);
            Pass(left, seconds);
            float sum = 0.0f;
            for (int32_t i = 4; i-- > 0;)
            {
                float& weight = children.Weight(i);
                weight = Limit(MulAdd(wanted[i] - weight, part, weight));
                sum = weight + sum;
            }
            const float scale = sum != 0.0f ? 1.0f / sum : 1.0f;
            for (int32_t i = 4; i-- > 0;)
                children.Weight(i) = scale * children.Weight(i), children.Weight(i + 4) = children.Weight(i);
            PassWeights(m, node);
        }

        // ---- Nodes that look or aim ----

        // The time of several animations that play as one
        void TickSeveral(ScriptMachine& m, ScriptObject& node, float& now, float length, float seconds)
        {
            if (!Field<bool>(m, node, u"bPlay") || !(length > 0.0f))
                return;
            now = seconds + now;
            if (now > length && !Field<bool>(m, node, u"bLoop"))
                now = length;
            while (now > length)
                now = now - length;
        }
        void TickLook(ScriptMachine& m, const EngineState& state, ScriptObject& node, float seconds) // 82A939E0
        {
            if (!Field<bool>(m, node, u"m_Valid"))
                return;
            TickSeveral(m, node, Field<float>(m, node, u"m_Time"), Field<float>(m, node, u"m_MaxAnimSeqTime"), seconds);
            Field<float>(m, node, u"DeltaTime") = seconds;
            if (Field<float>(m, node, u"NodeTotalWeight") > kUnseen)
                return;
            // Nobody sees it, so that its pose does not ask where to look.
            float &u = Field<float>(m, node, u"U"), &v = Field<float>(m, node, u"V");
            const float u_before = u, v_before = v;
            FollowLook(m, state, node, seconds, nullptr);
            bool& kept = Field<bool>(m, node, u"bCached");
            kept = Field<bool>(m, node, u"bEnableCaching") && kept && std::fabs(u - u_before) < kLittle && std::fabs(v - v_before) < kLittle;
        }
        void TickAim(ScriptMachine& m, const EngineState& state, ScriptObject& node, float seconds) // 82A959A8
        {
            if (!Field<bool>(m, node, u"bValid"))
                return;
            TickSeveral(m, node, Field<float>(m, node, u"Time"), Field<float>(m, node, u"MaxAnimSeqLength"), seconds);
            Field<float>(m, node, u"DeltaTime") = seconds;
            if (!(Field<float>(m, node, u"NodeTotalWeight") > kUnseen))
                FollowAim(m, state, node, seconds, nullptr);
        }

        // ---- Any node ----

        [[noreturn]] void Refuse(ScriptMachine& m, ScriptObject& node, const char* what)
        {
            const std::u16string& cls = m.Program().Path(node.type->id);
            throw NotWritten(what + std::string(cls.begin() + ptrdiff_t(cls.find(u'.') + 1), cls.end()));
        }

        void TickNode(ScriptMachine& m, EngineState& state, ScriptObject& node, float seconds) // function 336
        {
            const std::u16string& cls = m.Program().Path(m.Use(&node)->type->id);
            const auto is = [&](const char16_t* one) { return cls == one; };
            if (is(u"Engine.AnimNodeSequence"))
                TickSequence(m, state, node, seconds);
            else if (is(u"OurGameAnim.AnimNodeCustomSequence"))
                TickCustom(m, state, node, seconds);
            else if (is(u"Engine.AnimTree") || is(u"OurGameAnim.CustomAnimTree") || is(u"OurGameAnim.AnimSubTreeNode") || is(u"SHGame.AnimNodeTurnToTarget"))
                PassWeights(m, node);
            else if (is(u"Engine.AnimNodeBlend"))
                TickBlend(m, node, seconds, false);
            else if (is(u"Engine.AnimNodeAdditiveBlending") || is(u"Engine.AnimNodeBlendPerBone"))
                TickBlend(m, node, seconds, true);
            else if (is(u"Engine.AnimNodeBlendList") || is(u"OurGameAnim.AnimNodeBlendRandom") || is(u"OurGameAnim.AnimNodeBlendSequence"))
                TickList(m, state, node, seconds);
            else if (is(u"Engine.AnimNodeBlendBySpeed"))
                TickBySpeed(m, state, node, seconds);
            else if (is(u"Engine.AnimNodeRandom"))
                TickRandom(m, state, node, seconds);
            else if (is(u"OurGameAnim.AnimStageNode"))
                TickStage(m, state, node, seconds);
            else if (is(u"OurGameAnim.AnimNodeBlendByAngularVelocity"))
                TickByTurning(m, node, seconds);
            else if (is(u"OurGameAnim.AnimNodeBlendByBalance"))
                TickByBalance(m, node);
            else if (is(u"OurGameAnim.AnimNodeBlendByDirection") || is(u"SHGame.AnimNodeBlendByDirectionSH"))
                TickByDirection(m, node, seconds);
            else if (is(u"OurGameAnim.AnimNodeBlendByPose"))
                TickByPose(m, node, seconds);
            else if (is(u"SHGame.AnimNodeBlendByHealth"))
                TickByHealth(m, node, seconds);
            else if (is(u"SHGame.AnimNodeBlendByLocomotion"))
                TickByGait(m, state, node, seconds);
            else if (is(u"SHGame.AnimNodeBlendByLocomotionStyle"))
                TickByStyle(m, node, seconds);
            else if (is(u"SHGame.AnimNodeBlendByScare"))
                TickByScare(m, node, seconds);
            else if (is(u"SHGame.AnimNodeBlendByStamina"))
                TickByStamina(m, node);
            else if (is(u"OurGameAnim.AnimNodeBlendTurn")) // 82A8E5F0
            {
                PassWeights(m, node);
                if (!Field<bool>(m, node, u"bProcessTurnNodeExists") && Field<bool>(m, node, u"bSyncTurnAnims") && Field<int32_t>(m, node, u"SynchroTag") != Field<int32_t>(m, MeshOf(m, node), u"TickTag"))
                    MatchTurns(m, node);
            }
            else if (is(u"OurGameAnim.AnimNodeProcessTurn")) // 82A93860
            {
                PassWeights(m, node);
                if (Field<bool>(m, node, u"bSyncTurnAnims"))
                    MatchTurns(m, node);
            }
            else if (is(u"SHGame.AnimNodeStrafeByDirection"))
                TickSideways(m, state, node, seconds);
            else if (is(u"SHGame.AnimNodeLook"))
                TickLook(m, state, node, seconds);
            else if (is(u"SHGame.AnimNodeLookMulti"))
                TickAim(m, state, node, seconds);
            else if (!is(u"OurGameAnim.AnimNodeIK"))
                Refuse(m, node, "the turn of an ");
        }

        void Begins(ScriptMachine& m, EngineState& state, ScriptObject& node) // function 368: it counts for something from now on
        {
            if (Is(m, node, u"SHGame.AnimNodeStrafeByDirection"))
                return;
            if (Field<bool>(m, node, u"bCallScriptEventOnBecomeRelevant")) // 824E94D8
                m.Event(node, u"OnBecomeRelevant");
            if (ScriptObject* film = Is(m, node, u"Engine.AnimNodeSequence") ? Field<ScriptObject*>(m, node, u"ActiveCameraAnimInstance") : nullptr) // 824E7CA8
                Field<float>(m, *film, u"CurTime") = Field<float>(m, node, u"CurrentTime"), Field<float>(m, *film, u"PlayRate") = Field<float>(m, node, u"Rate");
            if (Is(m, node, u"OurGameAnim.AnimNodeCustomSequence")) // 82A8F298
            {
                if (Field<bool>(m, node, u"bPlayOtherAnim"))
                    PlayPartner(m, state, node);
                else if (Field<bool>(m, node, u"bFadeOutOtherAnim"))
                    EndPartner(m, node);
                Field<bool>(m, node, u"bBlendingIn") = false, Field<float>(m, node, u"PrevTickNodeTotalWeight") = 0.0f;
            }
            else if (Is(m, node, u"Engine.AnimNodeBlendBySpeed")) // 824EFD18
                Field<int32_t>(m, node, u"LastChannel") = -1;
            else if (Is(m, node, u"Engine.AnimNodeRandom")) // 824F6C58
            {
                const int32_t active = Field<int32_t>(m, node, u"ActiveChildIndex");
                const ScriptArray& infos = Field<ScriptArray>(m, node, u"RandomInfo");
                ScriptObject* const plays = Field<ScriptObject*>(m, node, u"PlayingSeqNode");
                if (active < 0 || active >= infos.count || !plays || !Field<ScriptObject*>(m, *plays, u"AnimSeq")
                    || !Field<bool>(m, *plays, u"bPlaying") || InList(m, node, u"RandomInfo", infos, active).Get<bool>(u"bStillFrame"))
                    PlayRandom(m, state, node, 0.0f, 0.0f);
            }
        }
        void Stops(ScriptMachine& m, EngineState& state, ScriptObject& node) // function 372
        {
            const auto film = [&] { return Is(m, node, u"Engine.AnimNodeSequence") ? Field<ScriptObject*>(m, node, u"ActiveCameraAnimInstance") : nullptr; };
            if (ScriptObject* const stays = film()) // 824E7CF8
                Field<float>(m, *stays, u"PlayRate") = 0.0f;
            if (Field<bool>(m, node, u"bCallScriptEventOnCeaseRelevant")) // 824E9548
                m.Event(node, u"OnCeaseRelevant");
            if (!Is(m, node, u"OurGameAnim.AnimNodeCustomSequence"))
                return;
            // 82A8F330
            Field<ScriptObject*>(m, node, u"OldAnimSeq") = nullptr, Field<int32_t>(m, node, u"OldAnimLinkupIndex") = -1;
            if (bool& removes = Field<bool>(m, node, u"bRemoveSeqOnCeaseRelevant"))
                removes = false, Field<ScriptObject*>(m, node, u"AnimSeq") = nullptr, Field<int32_t>(m, node, u"AnimLinkupIndex") = -1;
            if (ScriptObject* const fades = film())
            {
                Field<float>(m, *fades, u"PlayRate") = 1.0f, Field<bool>(m, *fades, u"bAutoReleaseWhenFinished") = true;
                if (!Field<bool>(m, *fades, u"bBlendingOut"))
                    StopCameraFilm(m, state, *fades, false);
                Field<ScriptObject*>(m, node, u"ActiveCameraAnimInstance") = nullptr;
            }
            if (Field<bool>(m, node, u"bPlayOtherAnim") && Field<bool>(m, node, u"bFadeOutOtherAnimOnCeaseRelevant"))
                EndPartner(m, node);
            Field<float>(m, node, u"PrevTickNodeTotalWeight") = 0.0f, Field<bool>(m, node, u"bBlendingIn") = false;
        }
    }

    void PassWeights(ScriptMachine& m, ScriptObject& node)
    {
        const Children children(m, node);
        const ScriptArray& weights = Field<ScriptArray>(m, MeshOf(m, node), u"AnimTickWeightsArray");
        const float all = Field<float>(m, node, u"NodeTotalWeight");
        for (int32_t i = 0; i < children.Count(); i++)
            if (ScriptObject* child = children.Node(i))
            {
                const int32_t index = Field<int32_t>(m, *child, u"TickArrayIndex");
                if (index < 0 || index >= weights.count)
                    throw ScriptError("a node of an animation tree that is not on its list");
                float& weight = Data<float>(weights)[index];
                const float sum = MulAdd(children.Weight(i), all, weight);
                weight = sum - 1.0f >= 0.0f ? 1.0f : sum;
            }
    }

    void TickTree(ScriptMachine& m, EngineState& state, ScriptObject& mesh, float seconds)
    {
        ScriptObject* const root = Field<ScriptObject*>(m, mesh, u"Animations");
        ScriptObject* const tree = As(m, root, u"Engine.AnimTree");
        if (tree)
        {
            if (Field<bool>(m, *tree, u"bUseSavedPose"))
                return;
            const ScriptArray& groups = Field<ScriptArray>(m, *tree, u"AnimGroups");
            for (int32_t i = 0; i < groups.count; i++)
            {
                const Members group = InList(m, *tree, u"AnimGroups", groups, i);
                ResizeArray(group.ElementOf(u"SeqNodes"), group.Get<ScriptArray>(u"SeqNodes"), 0);
            }
        }
        const ScriptArray &nodes = Field<ScriptArray>(m, mesh, u"AnimTickArray"), &relevant = Field<ScriptArray>(m, mesh, u"AnimTickRelevancyArray"), &weights = Field<ScriptArray>(m, mesh, u"AnimTickWeightsArray");
        const int32_t count = nodes.count;
        const auto weight = [&](int32_t i) -> float& { return i < weights.count ? Data<float>(weights)[i] : throw ScriptError("an animation tree that has not been started"); };
        if (!count || relevant.count < count)
            throw ScriptError("an animation tree that has not been started");
        for (int32_t i = 0; i < count; i++)
            weight(i) = 0.0f;
        weight(0) = 1.0f;
        const int32_t tag = ++Field<int32_t>(m, mesh, u"TickTag");
        const auto begin = [&](ScriptObject& node) {
            if (int32_t& known = Field<int32_t>(m, node, u"NodeInitTag"); known != Field<int32_t>(m, mesh, u"InitTag"))
            {
                known = Field<int32_t>(m, mesh, u"InitTag");
                BeginAnyNode(m, state, node);
            }
        };
        const bool paused = Field<bool>(m, mesh, u"bPauseAnims");
        for (int32_t i = 0; i < count; i++)
        {
            int32_t& counts = Data<int32_t>(relevant)[i];
            ScriptObject* const node = i < nodes.count ? At(nodes, i) : nullptr;
            if (!node)
                throw ScriptError("an animation tree that changes while it moves");
            bool &now = Field<bool>(m, *node, u"bRelevant"), &anew = Field<bool>(m, *node, u"bJustBecameRelevant");
            float& total = Field<float>(m, *node, u"NodeTotalWeight");
            if (!counts)
            {
                if (!(weight(i) > kUnseen))
                    continue;
                counts = 1, now = anew = true;
                Begins(m, state, *node);
            }
            else if (!(weight(i) > kUnseen))
            {
                counts = 0, Field<int32_t>(m, *node, u"NodeTickTag") = tag;
                Stops(m, state, *node);
                now = anew = false, total = weight(i);
                continue;
            }
            else
                anew = false;
            total = weight(i);
            begin(*node);
            if (paused && !Field<bool>(m, *node, u"bTickDuringPausedAnims"))
                continue;
            Field<int32_t>(m, *node, u"NodeTickTag") = tag;
            TickNode(m, state, *node, seconds);
        }

        // Those that go on although nobody sees them
        const ScriptArray& always = Field<ScriptArray>(m, mesh, u"AnimAlwaysTickArray");
        int32_t known = always.count;
        for (int32_t i = 0; i < always.count; i++)
        {
            ScriptObject* const node = At(always, i);
            if (!node)
                throw ScriptError("an animation tree that ticks nothing");
            begin(*node);
            if (int32_t& last = Field<int32_t>(m, *node, u"NodeTickTag"); last != Field<int32_t>(m, mesh, u"TickTag"))
            {
                last = Field<int32_t>(m, mesh, u"TickTag");
                TickNode(m, state, *node, seconds);
                if (known != always.count) // almost from the beginning again
                    known = always.count, i = 0;
            }
        }
        if (tree && !Field<bool>(m, mesh, u"bPauseAnims"))
            TickGroups(m, state, mesh, *tree, seconds);
    }

    void TickControls(ScriptMachine& m, ScriptObject& mesh, float seconds)
    {
        ScriptObject* const tree = As(m, Field<ScriptObject*>(m, mesh, u"Animations"), u"Engine.AnimTree");
        if (!tree)
            return;
        const ScriptArray& controls = Field<ScriptArray>(m, mesh, u"SkelControlTickArray");
        for (int32_t i = 0; i < controls.count; i++)
        {
            ScriptObject* const control = m.Use(At(controls, i));
            if (Is(m, *control, u"Engine.SkelControlTrail") || Is(m, *control, u"GameFramework.GameSkelCtrl_Recoil")) // 826FBE60, 82953990
                Refuse(m, *control, "the turn of a ");
            for (const char16_t* one : { u"SHGame.SHSkelControlCCDChain", u"SHGame.SHSkelControlLookAt" }) // 82BB6958, 82BB9808
                if (Is(m, *control, one))
                    Field<float>(m, *control, u"DeltaTime") = seconds;
            // 826F1C68
            Field<ScriptObject*>(m, *control, u"SkelComponent") = &mesh;
            if (Field<bool>(m, *control, u"bShouldTickInScript"))
                m.Tell(*control, u"TickSkelControl", seconds, &mesh);
            float &strength = Field<float>(m, *control, u"ControlStrength"), &wanted = Field<float>(m, *control, u"StrengthTarget"), &left = Field<float>(m, *control, u"BlendTimeToGo");
            if (Field<bool>(m, *control, u"bSetStrengthFromAnimNode"))
            {
                const ScriptArray& known = Field<ScriptArray>(m, *control, u"CachedNodeList");
                if (bool& looked = Field<bool>(m, *control, u"bInitializedCachedNodeList"); !looked)
                {
                    looked = true;
                    Resize(m, *control, u"CachedNodeList", 0);
                    const ScriptArray &all = Field<ScriptArray>(m, mesh, u"AnimTickArray"), &names = Field<ScriptArray>(m, *control, u"StrengthAnimNodeNameList");
                    for (int32_t k = 0; k < all.count; k++)
                        if (ScriptObject* node = At(all, k))
                            if (const ScriptName name = Field<ScriptName>(m, *node, u"NodeName"); !(name == ScriptName{}) && std::find(Data<ScriptName>(names), Data<ScriptName>(names) + names.count, name) != Data<ScriptName>(names) + names.count)
                                AppendNew(m, *control, u"CachedNodeList", node);
                }
                float sum = 0.0f;
                for (int32_t k = 0; k < known.count; k++)
                    if (ScriptObject* node = At(known, k); node && Field<bool>(m, *node, u"bRelevant"))
                        sum = Field<float>(m, *node, u"NodeTotalWeight") + sum;
                strength = wanted = sum - 1.0f >= 0.0f ? 1.0f : sum;
            }
            if (int32_t& seen = Field<int32_t>(m, *control, u"AnimMetaDataUpdateTag"); seen != Field<int32_t>(m, mesh, u"TickTag"))
                Field<float>(m, *control, u"AnimMetadataWeight") = 0.0f, seen = Field<int32_t>(m, mesh, u"TickTag");
            if (left > seconds && left > 0.0f)
                strength = MulAdd((wanted - strength) / left, seconds, strength), left = left - seconds;
            else if (left > 0.0f)
                strength = wanted, left = 0.0f;
            if (Is(m, *control, u"Engine.SkelControlLookAt")) // 826F4830
            {
                float &part = Field<float>(m, *control, u"LookAtAlpha"), &rest = Field<float>(m, *control, u"LookAtAlphaBlendTimeToGo");
                const float to = Field<float>(m, *control, u"LookAtAlphaTarget"), change = to - part;
                if (rest > seconds && std::fabs(change) > kLittle)
                    part = MulAdd(change / rest, seconds, part), rest = rest - seconds;
                else
                    part = to, rest = 0.0f;
            }
        }
    }

    std::vector<float> SpeedsOfGaits(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        ScriptObject* const tree = Field<ScriptObject*>(m, mesh, u"Animations");
        if (!tree || !Is(m, *m.Use(tree), u"OurGameAnim.CustomAnimTree") || Children(m, *tree).Count() == 0)
            return {};
        ScriptObject* const stage = Children(m, *tree).Node(0);
        ScriptObject* const legs = stage && Is(m, *stage, u"OurGameAnim.AnimStageNode") ? BranchNamed(m, *stage, m.NameFrom(u"Move")) : nullptr;
        if (!legs)
            return {};
        std::vector<ScriptObject*> nodes;
        EachBelow(m, legs, nodes);
        std::vector<float> fastest(3);
        bool gaits = false;
        for (ScriptObject* node : nodes)
            if (Is(m, *node, u"SHGame.AnimNodeBlendByLocomotion"))
            {
                const ScriptArray& speeds = SpeedsOf(m, state, *node);
                for (int32_t i = 0; i < std::min(speeds.count, 3); i++)
                    if (const float speed = Data<float>(speeds)[i]; speed > fastest[i])
                        fastest[i] = speed;
                gaits = true;
            }
        if (gaits)
            return fastest;
        float any = 0.0f; // the same for walking and running
        bool found = false;
        for (ScriptObject* node : nodes)
            if (Is(m, *node, u"OurGameAnim.AnimNodeCustomSequence"))
            {
                BeginNode(m, state, mesh, *node);
                if (const float speed = Field<float>(m, *node, u"Speed"); speed > any)
                    any = speed;
                found = true;
            }
        if (ScriptObject* const person = found ? nullptr : Field<ScriptObject*>(m, mesh, u"Owner"); person && Is(m, *person, u"Engine.Pawn"))
            any = Field<float>(m, *person, u"GroundSpeed");
        fastest[1] = fastest[2] = any;
        return fastest;
    }
}
