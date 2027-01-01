// SHGame.AnimStateDodge: the player steps out of the way of a blow (82BD1AD8 to 82BD20C4).
#include "character_parts.h"

#include "animation_keys.h"
#include "animation_nodes.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "animations.h"

namespace Native::Persons
{
    using namespace Steps;
    namespace
    {
        constexpr uint8_t kMayBeHitAgain = 17; // AnimNotifySHInfo.Info

        bool& Over(ScriptMachine& m, ScriptObject& state) { return Field<bool>(m, state, u"bTransitionFinished"); }
        bool IsSpecial(ScriptMachine& m, ScriptObject& branch) { return Field<ScriptName>(m, branch, u"NodeName") == Named(m, u"Special"); }

        ScriptObject* SequenceOf(ScriptMachine& m, EngineState& engine, ScriptObject& node)
        {
            if (!Field<ScriptObject*>(m, node, u"AnimSeq"))
                SetSequence(m, engine, node, Field<ScriptName>(m, node, u"AnimSeqName")); // function 320
            return Field<ScriptObject*>(m, node, u"AnimSeq");
        }

        // Whoever asks for it wants to know where each way to dodge leads first.
        void MeasureDodges(ScriptMachine& m, EngineState& engine, ScriptObject& action, const std::vector<ScriptObject*>& ways)
        {
            ScriptArray& all = Field<ScriptArray>(m, action, u"DodgeRequestOffsets");
            ResizeArray(ElementOf(m, action, u"DodgeRequestOffsets"), all, 0);
            ResizeArray(ElementOf(m, action, u"DodgeRequestOffsets"), all, int32_t(ways.size()));
            for (size_t i = 0; i < ways.size(); i++)
            {
                Vector& to = reinterpret_cast<Vector*>(all.data)[i];
                to = {};
                if (ScriptObject* const sequence = SequenceOf(m, engine, *ways[i]))
                {
                    if (Field<bool>(m, *m.Use(Field<ScriptObject*>(m, *ways[i], u"SkelComponent")), u"bUseRawData"))
                        throw NotWritten("dodging with an animation that is not compressed");
                    to = AnimationKeys(m, *sequence).At(0, Field<float>(m, *sequence, u"SequenceLength"), false).place; // 826FFC70
                }
            }
        }
    }

    void EnterDodge(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD1AD8
    {
        Over(m, state) = true;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject* const action = who ? As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionDodge") : nullptr;
        ScriptObject* const tree = action ? BranchNamed(m, *who.stage, Named(m, u"Special")) : nullptr;
        const int32_t child = tree ? ChildNamed(m, *tree, Named(m, u"Dodge"), false) : -1;
        if (child == -1)
            return;
        const std::vector<ScriptObject*> ways = SequencesBelow(m, *tree, child);
        if (ways.empty())
            return;
        if (Field<bool>(m, *action, u"bDodgeRequest"))
            return MeasureDodges(m, engine, *action, ways);
        const int32_t which = Field<int32_t>(m, *action, u"DodgeIndex");
        if (which < 0 || size_t(which) >= ways.size() || !SequenceOf(m, engine, *ways[size_t(which)]))
            return;
        ScriptObject& way = *ways[size_t(which)];
        const ScriptArray& infos = Field<ScriptArray>(m, *tree, u"SubTreeInfos");
        const float seconds = child < infos.count ? InList(m, *tree, u"SubTreeInfos", infos, child).Get<float>(u"BlendTime") : 0.0f;
        PlayAnimation(m, engine, way, false, Field<float>(m, way, u"Rate"), 0.0f);
        for (ScriptObject *node = &way, *above = FirstAbove(m, *node); above; node = above, above = FirstAbove(m, *node))
        {
            if (above == tree)
            {
                PlayOnBranch(m, engine, *tree, child, seconds, false, false, false);
                break;
            }
            if (m.Program().Path(above->type->id) != u"Engine.AnimNodeBlendList")
                return;
            const Children children(m, *above);
            for (int32_t i = 0; i < children.Count(); i++)
                if (children.Node(i) == node)
                    ChooseChild(m, engine, *above, i, seconds);
        }
        Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 1, Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = 3;
        Over(m, state) = false;
    }

    void LeaveDodge(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BEA7F0
    {
        ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
        if (!stage)
            throw ScriptError("somebody dodges on no stage");
        Finish(m, ActionOf(m, *stage));
    }

    void DodgeHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BD1EF0
    {
        if (&stage == Field<ScriptObject*>(m, state, u"m_AnimStageNode") && IsSpecial(m, branch) && IsCalled(m, branch, ChildOf(m, branch, node), u"Dodge"))
            Over(m, state) = true;
    }

    bool DodgeTakes(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject* action) // 82BD1F98
    {
        if (!action)
            throw ScriptError("somebody who dodges is asked to do nothing");
        if (!Is(m, *action, u"SHGame.PawnActionDamage"))
            return false;
        constexpr int32_t kSuperstrong = 3;
        ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
        if (!stage)
            throw ScriptError("somebody dodges on no stage");
        ScriptObject* const branch = LastBranch(m, *stage);
        ScriptObject* const node = branch && IsSpecial(m, *branch) ? ShownSequence(m, *branch, ChildNamed(m, *branch, Named(m, u"Dodge"), false)) : nullptr;
        if (node && !(ToldAt(m, *node, kMayBeHitAgain, -1.0f) < 0.0f) && Inside(m, *action, u"m_PawnDamageInfo").Get<int32_t>(u"m_Reaction") != kSuperstrong)
        {
            Finish(m, action);
            return true;
        }
        Over(m, state) = true;
        return false;
    }
}
