#include "animations.h"
#include "books.h"
#include "animation_nodes.h"
#include "animation_notes.h"
#include "animation_trees.h"
#include "character_parts.h"
#include "character_states.h"
#include "poses.h"
#include "sounds.h"
#include "tree_copies.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr double kTiny = 0x1.5798ee2308c3ap-27, kLittle = 0x1.a36e2eb1c432dp-14; // 1e-8, 1e-4

        std::vector<ScriptObject*> All(ScriptMachine& m, ScriptObject& o, const char16_t* list)
        {
            const ScriptArray& a = Field<ScriptArray>(m, o, list);
            std::vector<ScriptObject*> all;
            for (int32_t i = 0; i < a.count; i++)
                all.push_back(At(a, i));
            return all;
        }
        void Empty(ScriptMachine& m, ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0); }

        int32_t LinkFor(ScriptMachine& m, const EngineState& state, ScriptObject& node, ScriptObject& sequence)
        {
            ScriptObject* component = Field<ScriptObject*>(m, node, u"SkelComponent");
            if (!component)
                throw ScriptError("an animation of no mesh");
            ScriptObject* mesh = Field<ScriptObject*>(m, *component, u"SkeletalMesh");
            return mesh ? LinkOf(m, state, sequence, *mesh) : -1;
        }

        // Functions 284 and 288 of a sequence's data: only those that steer bones do something
        void MeetData(ScriptMachine& m, ScriptObject* sequence)
        {
            if (sequence)
                for (ScriptObject* data : All(m, *sequence, u"MetaData"))
                    if (data && Is(m, *data, u"Engine.AnimMetaData_SkelControl"))
                        throw NotWritten("an animation that steers bones");
        }

        float Length(ScriptMachine& m, ScriptObject& sequence) { return Field<float>(m, sequence, u"SequenceLength"); }

        // 824E4568
        void SetPlainSequence(ScriptMachine& m, const EngineState& state, ScriptObject& node, ScriptName name)
        {
            ScriptName& current = Field<ScriptName>(m, node, u"AnimSeqName");
            if (Field<bool>(m, node, u"bIsIssuingNotifies") && !(current == name))
                return;
            ScriptObject*& sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
            ScriptObject *const before = sequence, *const component = Field<ScriptObject*>(m, node, u"SkelComponent");
            int32_t& link = Field<int32_t>(m, node, u"AnimLinkupIndex");
            current = name, link = -1, sequence = nullptr;
            if (!(name == ScriptName{}) && component && Field<ScriptObject*>(m, *component, u"SkeletalMesh"))
                if ((sequence = SequenceNamed(m, Field<ScriptArray>(m, *component, u"AnimSets"), name)))
                    link = LinkFor(m, state, node, *sequence);
            if (sequence == before)
                return;
            ForgetPose(m, node);
            MeetData(m, before);
            MeetData(m, sequence);
        }

        // 82A8EF68: a node that comes from one sequence to the next slowly
        void SetBlendedSequence(ScriptMachine& m, const EngineState& state, ScriptObject& node, ScriptName name)
        {
            ScriptObject*& sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
            ScriptObject* const before = sequence;
            const ScriptName name_before = Field<ScriptName>(m, node, u"AnimSeqName");
            float &now = Field<float>(m, node, u"CurrentTime"), &earlier = Field<float>(m, node, u"PreviousTime");
            const float length = before ? Length(m, *before) : 0.0f;
            const float part = double(length) > kTiny ? now / length : 0.0f, part_earlier = double(length) > kTiny ? earlier / length : 0.0f;
            SetPlainSequence(m, state, node, name);

            const bool seen = Field<float>(m, node, u"NodeTotalWeight") > kUnseen;
            if (!sequence && Field<bool>(m, node, u"bKeepOldAnimSequence") && before && seen)
            {
                sequence = before;
                Field<ScriptName>(m, node, u"AnimSeqName") = name_before;
                Field<int32_t>(m, node, u"AnimLinkupIndex") = LinkFor(m, state, node, *before);
                Field<bool>(m, node, u"bRemoveSeqOnCeaseRelevant") = true;
            }
            ScriptObject*& old = Field<ScriptObject*>(m, node, u"OldAnimSeq");
            if (sequence && before != sequence)
            {
                if (const float blend = Field<float>(m, node, u"SwitchAnimBlendTime"); seen && blend > 0.0f && before)
                {
                    old = before;
                    Field<float>(m, node, u"SwitchAnimBlendTime2Go") = blend;
                    const float whole = Length(m, *sequence), to = whole * part, to_earlier = whole * part_earlier, end = EndsBefore(m, node);
                    const auto last = [&](float of) { return of - end >= 0.0f ? of - end : 0.0f; };
                    if (double(end) > kTiny && !(now > last(length)) && to > last(whole))
                        Field<bool>(m, node, u"bForceAnimEndNotify") = true;
                    now = to, earlier = to_earlier;
                }
                const ScriptArray& notifies = Field<ScriptArray>(m, *sequence, u"Notifies");
                if (const float length = Length(m, *sequence); Field<bool>(m, node, u"bExtractSpeedFromRootMotion") && double(length) > kLittle)
                {
                    const Vector way = Persons::RootAt(m, *Field<ScriptObject*>(m, node, u"SkelComponent"), *sequence, length).place;
                    Field<float>(m, node, u"Speed") = std::sqrt(MulAdd(way.x, way.x, MulAdd(way.y, way.y, way.z * way.z))) / length;
                }
                else for (int32_t i = 0; i < notifies.count; i++)
                    if (ScriptObject* one = InList(m, *sequence, u"Notifies", notifies, i).Get<ScriptObject*>(u"Notify"); one && Is(m, *one, u"OurGameAnim.AnimNotifySpeedInfo"))
                        Field<float>(m, node, u"Speed") = Field<float>(m, *one, u"Speed");
                Field<bool>(m, node, u"bAdditiveSequence") = Field<bool>(m, *sequence, u"bIsAdditive");
                ForgetPose(m, node);
            }
            if (old)
                Field<int32_t>(m, node, u"OldAnimLinkupIndex") = LinkFor(m, state, node, *old);
        }

        std::string KindName(ScriptMachine& m, const ScriptObject& o)
        {
            const std::u16string name = m.Program().Name(o.type->id);
            return { name.begin(), name.end() };
        }

        // 82702C60: a sound at the mesh
        void NotifySound(ScriptMachine& m, EngineState& state, ScriptObject& notify, ScriptObject& mesh)
        {
            ScriptObject* owner = Field<ScriptObject*>(m, mesh, u"Owner");
            if (Field<bool>(m, notify, u"bIgnoreIfActorHidden") && owner && Field<bool>(m, *owner, u"bHidden"))
                return;
            if (Field<float>(m, notify, u"PercentToPlay") < 1.0f)
                throw NotWritten("an animation's sound that chance decides on");
            ScriptObject* sound = MakeSound(m, state, Field<ScriptObject*>(m, notify, u"SoundCue"), owner, false, false);
            if (!sound)
                return;
            if (!(Field<ScriptName>(m, notify, u"BoneName") == ScriptName{}))
                throw NotWritten("an animation's sound at a bone");
            if (!Field<bool>(m, notify, u"bFollowActor") || !owner)
            {
                Field<bool>(m, *sound, u"bUseOwnerLocation") = false;
                const auto& at = Field<Matrix>(m, mesh, u"LocalToWorld").m[3];
                Field<Vector>(m, *sound, u"ComponentLocation") = { at[0], at[1], at[2] };
            }
            Field<float>(m, *sound, u"VolumeMultiplier") = Field<float>(m, notify, u"VolumeMultiplier");
            Field<float>(m, *sound, u"PitchMultiplier") = Field<float>(m, notify, u"PitchMultiplier");
            Field<float>(m, *sound, u"SubtitlePriority") = 10000.0f;
            Field<bool>(m, *sound, u"bAutoDestroy") = true;
            if (!state.playing)
                Field<bool>(m, *sound, u"bAllowSpatialization") = false;
            Field<bool>(m, *sound, u"bIsUISound") = !state.playing;
            StartSound(m, state, *sound);
        }

        // 82703530: particles at the mesh, which its actor or its script makes
        void NotifyEffect(ScriptMachine& m, EngineState& state, ScriptObject& notify, ScriptObject& mesh)
        {
            if (!Field<ScriptObject*>(m, notify, u"PSTemplate"))
                return;
            ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, mesh, u"Owner"));
            const bool hidden = owner && Field<bool>(m, *owner, u"bHidden");
            bool& skips = Field<bool>(m, notify, u"bSkipIfOwnerIsHidden");
            if (skips && (hidden || Field<bool>(m, mesh, u"HiddenGame")))
                return;
            if (hidden)
                skips = true; // the notify itself is changed, for all who have this animation
            if (ScriptObject* const world = WorldInfo(state); owner && world && Field<bool>(m, *world, u"bBegunPlay") && m.AskWith(*owner, u"PlayParticleEffect", &notify))
                return;
            m.AskWith(mesh, u"PlayParticleEffect", &notify);
        }

        // Functions 284, 288 and 292 of a notify: it is passed, goes on, or ends
        enum class Moment { Passed, GoesOn, Ends };
        void Notify(ScriptMachine& m, EngineState& state, ScriptObject& notify, ScriptObject& node, Moment moment)
        {
            const auto is = [&](const char16_t* cls) { return Is(m, notify, cls); };
            if (moment != Moment::Passed)
            {
                if (is(u"Engine.AnimNotify_Script") || is(u"Engine.AnimNotify_Trails") || (moment == Moment::Ends && is(u"Engine.AnimNotify_Scripted")))
                    throw NotWritten("an animation's " + KindName(m, notify) + " that lasts");
                return;
            }
            ScriptObject* mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
            if (is(u"Engine.AnimNotify_Sound"))
            {
                if (!mesh)
                    throw ScriptError("an animation of no mesh");
                return NotifySound(m, state, notify, *mesh);
            }
            if (is(u"Engine.AnimNotify_PlayParticleEffect"))
            {
                if (!mesh)
                    throw ScriptError("an animation of no mesh");
                return NotifyEffect(m, state, notify, *mesh);
            }
            if (HearNote(m, state, notify, node))
                return;
            if (is(u"SHGame.AnimNotify_DiaryPages")) // 82AE67F8
            {
                ScriptObject* const shelf = mesh ? ShelfOf(m, state) : nullptr;
                if (ScriptObject* const book = shelf ? Field<ScriptObject*>(m, *shelf, u"CurrentBook") : nullptr)
                    HearPages(m, state, *m.Use(book), Field<uint8_t>(m, notify, u"PageAction"));
                return;
            }
            for (const char16_t* cls : { u"Engine.AnimNotify_CameraEffect", u"Engine.AnimNotify_Rumble", u"Engine.AnimNotify_Script",
                     u"Engine.AnimNotify_Scripted", u"Engine.AnimNotify_Trails",
                     u"SHGame.SHSpeechAnimNotify", u"SHGame.SHAIMemTagAnimNotify",
                     u"SHGame.AnimNotifyControlAnimEnd", u"SHGame.AnimNotifyToggleVertexWeights" })
                if (is(cls))
                    throw NotWritten("an animation's " + KindName(m, notify));
        }

        struct Mark
        {
            float time, lasts;
            ScriptObject* notify;
        };
        Mark MarkOf(ScriptMachine& m, ScriptObject& sequence, int32_t i)
        {
            const Members one = InList(m, sequence, u"Notifies", Field<ScriptArray>(m, sequence, u"Notifies"), i);
            return { one.Get<float>(u"Time"), one.Get<float>(u"Duration"), one.Get<ScriptObject*>(u"Notify") };
        }

        // 824E7430
        void Pass(ScriptMachine& m, EngineState& state, ScriptObject& node, float way)
        {
            ScriptObject*& playing = Field<ScriptObject*>(m, node, u"AnimSeq");
            ScriptObject* const sequence = playing;
            const int32_t count = sequence ? Field<ScriptArray>(m, *sequence, u"Notifies").count : 0;
            if (count == 0)
                return;
            const bool back = way < 0.0f; // 824E77E0
            way = back ? -way : way;
            const float &now = Field<float>(m, node, u"CurrentTime"), length = Length(m, *sequence);
            const auto loops = [&] { return Field<bool>(m, node, u"bLooping"); };

            // The next one on the way
            int32_t next = -1;
            float until = 0x1.ff933cp127f, at = until;
            for (int32_t n = 0; n < count; n++)
            {
                const int32_t i = back ? count - 1 - n : n;
                const float time = MarkOf(m, *sequence, i).time;
                float gap = back ? now - time : time - now;
                if (gap < 0.0f)
                {
                    if (!loops())
                        continue;
                    gap += length;
                }
                if (gap < until)
                    until = gap, next = i, at = time;
            }
            if (back && next < 0)
                return;
            bool& busy = Field<bool>(m, node, u"bIsIssuingNotifies");
            busy = true;

            // Those that last, and are under way
            for (int32_t i = 0; i < count && !back && playing == sequence; i++)
                if (const Mark mark = MarkOf(m, *sequence, i); mark.lasts > 0.0f && now < mark.lasts + mark.time && now > mark.time && mark.notify)
                {
                    Notify(m, state, *mark.notify, node, Moment::GoesOn);
                    if (!(now + way < mark.lasts + mark.time))
                        Notify(m, state, *mark.notify, node, Moment::Ends);
                }

            for (float left = next < 0 ? 0.0f : way - until; left > 0.0f;)
            {
                if (ScriptObject* notify = MarkOf(m, *sequence, next).notify)
                    Notify(m, state, *notify, node, Moment::Passed);
                next = (next + (back ? count - 1 : 1)) % count;
                const float then = MarkOf(m, *sequence, next).time;
                float gap = back ? at - then : then - at;
                if (next == (back ? count - 1 : 0))
                {
                    if (!loops())
                        break;
                    gap += length;
                }
                left -= gap;
                at = then;
            }
            busy = false;
        }

        // 824E7E70
        void SetPlainPosition(ScriptMachine& m, EngineState& state, ScriptObject& node, float to, bool notifies)
        {
            ScriptObject* sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
            const float last = float(double(sequence ? Length(m, *sequence) : 0.0f) + kLittle);
            to = !(to >= 0.0f) ? 0.0f : !(to < last) ? last : to;
            float& now = Field<float>(m, node, u"CurrentTime");
            if (notifies && to - now != 0.0f && !Field<bool>(m, node, u"bNoNotifies") && !(Field<float>(m, node, u"NodeTotalWeight") < Field<float>(m, node, u"NotifyWeightThreshold")))
                Pass(m, state, node, to - now);
            now = to;
            sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
            if (!notifies)
                Field<float>(m, node, u"PreviousTime") = to;
            if (!sequence || Field<int32_t>(m, *sequence, u"NumFrames") > 1)
                ForgetPose(m, node);
        }

        ScriptObject* MeshOf(ScriptMachine& m, ScriptObject& actor) { return Field<ScriptObject*>(m, actor, Is(m, actor, u"Engine.Pawn") ? u"Mesh" : u"SkeletalMeshComponent"); }

        void CopyList(ScriptMachine& m, ScriptObject& mesh, const char16_t* from, const char16_t* to)
        {
            const std::vector<ScriptObject*> all = All(m, mesh, from);
            Empty(m, mesh, to);
            for (ScriptObject* one : all)
                Append(m, mesh, to, one);
        }

        // 82798418 and 82798388: a film's sets come after the mesh's own, which are kept. The original marks that with this bit.
        constexpr const char16_t* kKept = u"bAlwaysUseInstanceWeights";
        void OwnSetsAgain(ScriptMachine& m, ScriptObject& mesh)
        {
            bool& kept = Field<bool>(m, mesh, kKept);
            if (!kept)
                return;
            CopyList(m, mesh, u"TemporarySavedAnimSets", u"AnimSets");
            Empty(m, mesh, u"TemporarySavedAnimSets");
            kept = false;
        }
        void KeepOwnSets(ScriptMachine& m, ScriptObject& mesh)
        {
            OwnSetsAgain(m, mesh);
            if (Field<ScriptArray>(m, mesh, u"TemporarySavedAnimSets").count == 0)
                CopyList(m, mesh, u"AnimSets", u"TemporarySavedAnimSets");
            Field<bool>(m, mesh, kKept) = true;
        }

        // Function 888, 8271BD90: the sets of the films that an actor is in
        void TakeSetsOfFilms(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            ScriptObject* mesh = MeshOf(m, actor);
            if (!mesh)
                throw ScriptError("animations of an actor without a mesh");
            KeepOwnSets(m, *mesh);
            for (ScriptObject* one : All(m, actor, u"InterpGroupList"))
                if (one)
                    for (ScriptObject* set : All(m, *one, u"GroupAnimSets"))
                        if (const auto now = All(m, *mesh, u"AnimSets"); std::find(now.begin(), now.end(), set) == now.end())
                            Append(m, *mesh, u"AnimSets", set);
            bool& quiet = Field<bool>(m, *mesh, u"bDisableWarningWhenAnimNotFound");
            quiet = true;
            RenewAnimations(m, state, *mesh);
            quiet = false;
        }

        void BeginFilm(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject* group) // 8271C0C8
        {
            if (Is(m, actor, u"Engine.Pawn"))
                throw NotWritten("a film that animates a pawn");
            if (const auto now = All(m, actor, u"InterpGroupList"); std::find(now.begin(), now.end(), group) == now.end())
                Append(m, actor, u"InterpGroupList", group);
            TakeSetsOfFilms(m, state, actor);
        }

        std::vector<ScriptObject*> SlotsNamed(ScriptMachine& m, ScriptObject& actor, ScriptName name)
        {
            std::vector<ScriptObject*> slots;
            for (ScriptObject* slot : All(m, actor, u"SlotNodes"))
                if (slot && Field<ScriptName>(m, *slot, u"NodeName") == name)
                    slots.push_back(slot);
            return slots;
        }

        // 8271C5A0, 824F75B0: one of a slot's channels
        void SetSlotPosition(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptName slot_name, int32_t channel, ScriptName name, float to, bool notifies, bool loops, bool moves_root)
        {
            for (ScriptObject* slot : SlotsNamed(m, actor, slot_name))
            {
                // Child 0 is what the slot is laid over.
                ScriptArray& children = Field<ScriptArray>(m, *slot, u"Children");
                if (channel < -1 || channel + 1 >= children.count)
                    continue;
                const Members child = InList(m, *slot, u"Children", children, channel + 1);
                ScriptObject* node = As(m, child.Get<ScriptObject*>(u"Anim"), u"Engine.AnimNodeSequence");
                if (!node)
                    continue;
                if (!(Field<ScriptName>(m, *node, u"AnimSeqName") == name))
                    SetSequence(m, state, *node, name);
                child.Get<bool>(u"bMirrorSkeleton") = false;
                if (ScriptObject* mesh = Field<ScriptObject*>(m, *slot, u"SkelComponent"))
                {
                    Field<uint8_t>(m, *mesh, u"RootMotionMode") = moves_root ? 0 : 2;
                    const auto& options = *node->type->by_name.at({ m.World().Names().Index(u"RootBoneOption"), 0 });
                    for (int i = 0; i < 3; i++)
                        reinterpret_cast<uint8_t*>(node->data + options.offset)[i] = moves_root ? 2 : 0;
                    ForgetPose(m, *node);
                }
                Field<float>(m, *node, u"Rate") = 1.0f;
                Field<bool>(m, *node, u"bLooping") = loops;
                SetSequencePosition(m, state, *node, to, notifies);
            }
        }
    }

    void ForgetPose(ScriptMachine& m, ScriptObject& node)
    {
        Empty(m, node, u"CachedBoneAtoms");
        Field<uint8_t>(m, node, u"CachedNumDesiredBones") = 0;
    }

    void SetOff(ScriptMachine& m, EngineState& state, ScriptObject& node, float way) { Pass(m, state, node, way); }

    float EndsBefore(ScriptMachine& m, ScriptObject& node)
    {
        if (ScriptObject* sequence = Field<ScriptObject*>(m, node, u"AnimSeq"))
            for (ScriptObject* data : All(m, *sequence, u"MetaData"))
                if (data && Is(m, *data, u"OurGameAnim.AnimMetaData_SetBlendOut"))
                    return Field<float>(m, *data, u"BlendOutTime");
        return Field<float>(m, node, u"AnimEndDeltaTime");
    }

    int32_t GroupNamed(ScriptMachine& m, ScriptObject& tree, ScriptName name)
    {
        const ScriptArray& groups = Field<ScriptArray>(m, tree, u"AnimGroups");
        for (int32_t i = 0; i < groups.count && !(name == ScriptName{}); i++)
            if (InList(m, tree, u"AnimGroups", groups, i).Get<ScriptName>(u"GroupName") == name)
                return i;
        return -1;
    }

    float RateOf(ScriptMachine& m, ScriptObject& node)
    {
        ScriptObject *const mesh = Field<ScriptObject*>(m, node, u"SkelComponent"), *const sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
        if (!mesh)
            throw ScriptError("an animation of no mesh");
        float rate = Field<float>(m, *mesh, u"GlobalAnimRateScale") * Field<float>(m, node, u"Rate");
        if (sequence)
            rate = Field<float>(m, *sequence, u"RateScale") * rate;
        if (InGroup(m, node))
            if (ScriptObject* tree = As(m, Field<ScriptObject*>(m, *mesh, u"Animations"), u"Engine.AnimTree"))
                if (const int32_t group = GroupNamed(m, *tree, Field<ScriptName>(m, node, u"SynchGroupName")); group != -1)
                    rate = InList(m, *tree, u"AnimGroups", Field<ScriptArray>(m, *tree, u"AnimGroups"), group).Get<float>(u"RateScale") * rate;
        return rate;
    }
    float TimeLeft(ScriptMachine& m, ScriptObject& node)
    {
        ScriptObject* const sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
        if (!sequence)
            return 0.0f;
        const float now = Field<float>(m, node, u"CurrentTime"), rate = RateOf(m, node), left = Length(m, *sequence) - now;
        return rate > 0.0f ? (left >= 0.0f ? left : 0.0f) / rate : rate < 0.0f ? -((now >= 0.0f ? now : 0.0f) / rate) : 0.0f;
    }
    float PartNow(ScriptMachine& m, ScriptObject& node)
    {
        ScriptObject* const sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
        if (!sequence || !(Length(m, *sequence) > 0.0f))
            return 0.0f;
        const float part = float(std::fmod(double(Field<float>(m, node, u"CurrentTime") / Length(m, *sequence) - Field<float>(m, node, u"SynchPosOffset")), 1.0));
        const float at = part >= 0.0f ? part : part + 1.0f;
        return Field<bool>(m, node, u"bReverseSync") ? 1.0f - at : at;
    }
    float PositionAt(ScriptMachine& m, ScriptObject& node, float part)
    {
        ScriptObject* const sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
        if (!sequence)
            return 0.0f;
        const float own = float(std::fmod(double(Field<float>(m, node, u"SynchPosOffset") + part), 1.0)), at = own >= 0.0f ? own : own + 1.0f; // 824E7FB8
        return (Field<bool>(m, node, u"bReverseSync") ? 1.0f - at : at) * Length(m, *sequence);
    }

    int32_t LinkOf(ScriptMachine& m, const EngineState& state, ScriptObject& sequence, ScriptObject& mesh)
    {
        ScriptObject* set = Field<ScriptObject*>(m, sequence, u"Outer");
        if (!set)
            throw ScriptError("a sequence of no set");
        ScriptArray& links = Field<ScriptArray>(m, *set, u"LinkupCache");
        const auto number = [](const Members& id) { return std::pair{ id.Get<int32_t>(u"A"), id.Get<int32_t>(u"B") }; };
        const auto of_mesh = number(Inside(m, mesh, u"SkelMeshRUID"));
        for (int32_t i = 0; i < links.count; i++)
            if (number(InList(m, *set, u"LinkupCache", links, i).Inside(u"SkelMeshLinkupRUID")) == of_mesh)
                return i;
        // 82700318: which track each of the mesh's bones follows, and what of its place comes from where
        const Skeleton& skeleton = SkeletonOf(state, &mesh);
        const auto names = [&](const char16_t* list) -> const ScriptArray& { return Field<ScriptArray>(m, *set, list); };
        const ScriptArray &tracks = names(u"TrackBoneNames"), &own = names(u"UseTranslationBoneNames"), &meshes = names(u"ForceMeshTranslationBoneNames");
        const auto place = [](const ScriptArray& all, ScriptName name) {
            const ScriptName* const from = reinterpret_cast<const ScriptName*>(all.data);
            const ScriptName* const found = std::find(from, from + all.count, name);
            return found == from + all.count ? -1 : int32_t(found - from);
        };
        const int32_t link = links.count, bones = int32_t(skeleton.bones.size());
        InsertInArray(ElementOf(m, *set, u"LinkupCache"), links, link, 1);
        const Members made = InList(m, *set, u"LinkupCache", links, link);
        for (const char16_t* list : { u"BoneToTrackTable", u"BoneUseAnimTranslation", u"ForceUseMeshTranslation" })
            ResizeArray(made.ElementOf(list), made.Get<ScriptArray>(list), bones);
        for (int32_t i = 0; i < bones; i++)
        {
            const ScriptName bone = skeleton.bones[size_t(i)];
            reinterpret_cast<int32_t*>(made.Get<ScriptArray>(u"BoneToTrackTable").data)[i] = place(tracks, bone);
            reinterpret_cast<uint8_t*>(made.Get<ScriptArray>(u"BoneUseAnimTranslation").data)[i] = place(own, bone) >= 0;
            reinterpret_cast<uint8_t*>(made.Get<ScriptArray>(u"ForceUseMeshTranslation").data)[i] = place(meshes, bone) >= 0;
        }
        const Members id = made.Inside(u"SkelMeshLinkupRUID");
        id.Get<int32_t>(u"A") = of_mesh.first, id.Get<int32_t>(u"B") = of_mesh.second;
        return link;
    }

    ScriptObject* SequenceNamed(ScriptMachine& m, const ScriptArray& sets, ScriptName name)
    {
        if (name == ScriptName{})
            return nullptr;
        for (int32_t i = sets.count; i-- > 0;)
            if (ScriptObject* set = At(sets, i))
                for (ScriptObject* sequence : All(m, *set, u"Sequences"))
                    if (sequence && Field<ScriptName>(m, *sequence, u"SequenceName") == name)
                        return sequence;
        return nullptr;
    }

    void SetSequence(ScriptMachine& m, const EngineState& state, ScriptObject& node, ScriptName name)
    {
        Is(m, node, u"OurGameAnim.AnimNodeCustomSequence") ? SetBlendedSequence(m, state, node, name) : SetPlainSequence(m, state, node, name);
    }

    void SetSequencePosition(ScriptMachine& m, EngineState& state, ScriptObject& node, float to, bool notifies)
    {
        if (!Is(m, node, u"OurGameAnim.AnimNodeCustomSequence"))
            return SetPlainPosition(m, state, node, to, notifies);
        // 82A8F780: of several one after the other it is the last
        const auto with_last = [&](bool keeps) {
            const ScriptArray& queue = Field<ScriptArray>(m, node, u"CustomSequenceQueue");
            if (!Field<bool>(m, node, u"bUseBlendingQueue") || !queue.count || Field<bool>(m, node, u"bLooping"))
                return;
            const Members last = InList(m, node, u"CustomSequenceQueue", queue, queue.count - 1);
            for (const char16_t* time : { u"PreviousTime", u"CurrentTime" })
                (keeps ? last.Get<float>(time) : Field<float>(m, node, time)) = keeps ? Field<float>(m, node, time) : last.Get<float>(time);
        };
        with_last(false);
        SetPlainPosition(m, state, node, to, notifies);
        Field<bool>(m, node, u"bKeepPreviousTime") = true;
        with_last(true);
    }

    // 8271C680, 82687CE8, 82548868; 824F76E8: the last channels come first, and what they leave goes to the next and at last to what lies under the slot
    void MixSlots(ScriptMachine& m, ScriptObject& actor, const SlotWeights& weights)
    {
        if (Is(m, actor, u"Engine.Controller"))
        {
            if (ScriptObject* pawn = Field<ScriptObject*>(m, actor, u"Pawn"))
                MixSlots(m, *pawn, weights);
            return;
        }
        if (!Is(m, actor, u"Engine.Pawn") && !Is(m, actor, u"Engine.SkeletalMeshActorMAT"))
            return;
        for (const auto& [name, channels] : weights)
            for (ScriptObject* slot : SlotsNamed(m, actor, name))
            {
                ScriptArray& children = Field<ScriptArray>(m, *slot, u"Children");
                const auto weight = [&](int32_t i) -> float& { return InList(m, *slot, u"Children", children, i).Get<float>(u"Weight"); };
                float sum = 0.0f;
                for (int32_t i = children.count; i-- > 1;)
                {
                    const float asked = size_t(i - 1) < channels.size() ? channels[size_t(i - 1)] : 0.0f;
                    weight(i) = (1.0f - sum) * (asked < 0.0f ? 0.0f : asked < 1.0f ? asked : 1.0f);
                    sum = weight(i) + sum;
                }
                if (children.count > 0)
                    weight(0) = 1.0f - sum;
            }
    }

    void RegisterAnimations(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"OurGameFramework.ActorAction.Reset", [](NativeCall& call) { Field<int32_t>(call.machine, *call.self, u"m_Status") = 0; }); // 82A53488, 82A613B0
        machine.Register(u"OurGameAnim.AnimSkelMeshComponent.DoAction", [&state](NativeCall& call) { DoAction(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); }); // 82A86130, function 660
        machine.Register(u"OurGameAnim.AnimSkelMeshComponent.Terminate", [](NativeCall& call) { AskToEnd(call.machine, *call.self, call.Get<ScriptObject*>(0), call.Get<bool>(1, true), call.Get<bool>(2)); }); // function 664
        machine.Register(u"OurGameAnim.AnimSkelMeshComponent.Restart", [&state](NativeCall& call) { RestartStates(call.machine, state, *call.self); });                                                   // function 668
        const auto move_root = [](NativeCall& call, ScriptObject& node, const char16_t* what) {
            const ObjectVariable& options = VariableOf(call.machine, *node.type, what);
            for (uint32_t i = 0; i < 3; i++)
                node.data[options.offset + i * options.element_size] = std::byte(call.Get<uint8_t>(i));
            ForgetPose(call.machine, node);
        };
        const auto move_played = [move_root](NativeCall& call, const char16_t* what) { // of the animation that the slot plays
            ScriptMachine& m = call.machine;
            const ScriptArray& children = Field<ScriptArray>(m, *call.self, u"Children");
            const int32_t now = Field<int32_t>(m, *call.self, u"CustomChildIndex");
            if (now <= 0)
                return;
            if (now >= children.count)
                throw ScriptError("an animation node that plays what it does not have");
            if (ScriptObject* const one = As(m, m.Use(InList(m, *call.self, u"Children", children, now).Get<ScriptObject*>(u"Anim")), u"Engine.AnimNodeSequence"))
                move_root(call, *one, what);
        };
        machine.Register(u"Engine.SkeletalMeshActor.UpdateAnimSetList", [&state](NativeCall& call) { TakeSetsOfFilms(call.machine, state, *call.self); }); // 825AB088
        machine.Register(u"Engine.AnimNodeSequence.SetRootBoneAxisOption", [move_root](NativeCall& call) { move_root(call, *call.self, u"RootBoneOption"); });          // 825511A8
        machine.Register(u"Engine.AnimNodeSequence.SetRootBoneRotationOption", [move_root](NativeCall& call) { move_root(call, *call.self, u"RootRotationOption"); }); // 825512B0
        machine.Register(u"Engine.AnimNodeSlot.SetRootBoneAxisOption", [move_played](NativeCall& call) { move_played(call, u"RootBoneOption"); });                     // 82552890
        machine.Register(u"Engine.AnimNodeSlot.SetRootBoneRotationOption", [move_played](NativeCall& call) { move_played(call, u"RootRotationOption"); });             // 825529C8
        machine.Register(u"Engine.AnimNodeSequence.SetAnim", [&state](NativeCall& call) { SetSequence(call.machine, state, *call.self, call.Get<ScriptName>(0)); });           // 82550DD0
        for (const char16_t* kind : { u"Engine.AnimNode", u"Engine.AnimNodeBlendBase", u"Engine.AnimNodeSequence" })
        {
            machine.Register(std::u16string(kind) + u".PlayAnim", [&state](NativeCall& call) { PlayAnimation(call.machine, state, *call.self, call.Get<bool>(0, false), call.Get<float>(1, 1.0f), call.Get<float>(2, 0.0f)); }); // 82550550
            machine.Register(std::u16string(kind) + u".StopAnim", [&state](NativeCall& call) { StopAnimation(call.machine, state, *call.self); });
        }
        machine.Register(u"OurGameAnim.AnimNodeCustomSequence.SetAnim", [&state](NativeCall& call) { SetSequence(call.machine, state, *call.self, call.Get<ScriptName>(0)); });
        machine.Register(u"Engine.AnimNodeSequence.SetPosition", [&state](NativeCall& call) { SetSequencePosition(call.machine, state, *call.self, call.Get<float>(0), call.Get<bool>(1)); }); // 82550E68
        for (const char16_t* path : { u"Engine.SkeletalMeshActor.MAT_BeginAnimControl", u"Engine.Pawn.MAT_BeginAnimControl" }) // 8254EB18
            machine.Register(path, [&state](NativeCall& call) { BeginFilm(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); });
        // VERIFIED_NOOP: 8254EBA8, function 896 of a mesh's actor is 82A0BD40, which only returns. The film's sets stay.
        machine.Register(u"Engine.SkeletalMeshActor.MAT_FinishAnimControl", [](NativeCall&) {});
        for (const char16_t* path : { u"Engine.SkeletalMeshActorMAT.MAT_SetAnimPosition", u"Engine.Pawn.MAT_SetAnimPosition" }) // 8254F198, 82597278
            machine.Register(path, [&state](NativeCall& call) {
                SetSlotPosition(call.machine, state, *call.self, call.Get<ScriptName>(0), call.Get<int32_t>(1), call.Get<ScriptName>(2), call.Get<float>(3), call.Get<bool>(4), call.Get<bool>(5), call.Get<bool>(6));
            });
        machine.Register(u"SHGame.SHSkeletalMeshActor.OnBegin", [&state](NativeCall& call) { // 825A9ED0, 82C328E8
            ScriptObject* mesh = Field<ScriptObject*>(call.machine, *call.self, u"SkeletalMeshComponent");
            if (!mesh)
                throw ScriptError("animations of an actor without a mesh");
            ScriptMachine& m = call.machine;
            ScriptObject*& plays = Field<ScriptObject*>(m, *mesh, u"Animations");
            if (As(m, plays, u"Engine.AnimNodeSequence"))
                return;
            // The film needs a single animation. The tree is kept.
            if (ScriptObject*& tree = Field<ScriptObject*>(m, *call.self, u"AnimTree"); !tree)
                tree = As(m, plays, u"Engine.AnimTree");
            ScriptObject*& single = Field<ScriptObject*>(m, *call.self, u"AnimSeqNode");
            if (!single)
                single = m.MakeObject(m.Program().Find(u"Engine.AnimNodeSequence"), mesh, {}, nullptr);
            DropTree(m, state, *mesh);
            plays = single;
            StartTree(m, state, *mesh, true);
            RenewAnimations(m, state, *mesh);
        });
        // VERIFIED_NOOP: 82B8D350, function 904 of these actors is 82A0BD40, which only returns.
        machine.Register(u"SHGame.SHSkeletalMeshActor.OnFinish", [](NativeCall&) {});
    }
}
