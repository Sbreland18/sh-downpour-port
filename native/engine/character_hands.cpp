// States of a character whose hands are busy: another weapon, loading one, letting something go.
#include "character_parts.h"

#include "animation_nodes.h"
#include "animation_stages.h"
#include "animations.h"
#include "scalar_math.h"
#include "weapon_animations.h"

#include <algorithm>
#include <initializer_list>

namespace Native::Persons
{
    using namespace Steps;
    namespace
    {
        constexpr uint32_t kLettingGo = 64, kAdditions = 1024; // what a state may forbid

        bool& Over(ScriptMachine& m, ScriptObject& state) { return Field<bool>(m, state, u"bTransitionFinished"); }
        bool IsAny(ScriptMachine& m, ScriptObject* action, std::initializer_list<const char16_t*> kinds)
        {
            return action && std::any_of(kinds.begin(), kinds.end(), [&](const char16_t* one) { return Is(m, *action, one); });
        }
        // Function 412 of these states: some actions end them, but they take none themselves.
        bool EndsWith(ScriptMachine& m, ScriptObject& state, ScriptObject* action, std::initializer_list<const char16_t*> kinds)
        {
            if (IsAny(m, action, kinds))
                Over(m, state) = true;
            return false;
        }
        // What a person has in the first hand
        ScriptObject* Held(ScriptMachine& m, ScriptObject& person)
        {
            ScriptObject* const inventory = Field<ScriptObject*>(m, person, u"m_InventoryController");
            const ScriptArray* const points = inventory ? &Field<ScriptArray>(m, *inventory, u"m_AttachPoints") : nullptr;
            return points && points->count > 0 ? InList(m, *inventory, u"m_AttachPoints", *points, 0).Get<ScriptObject*>(u"m_Item") : nullptr;
        }

        // ---- Another weapon ----

        // 82BEE958: whether something else than standing or going is seen, at least a little
        bool ShowsOthers(ScriptMachine& m, ScriptObject& stage)
        {
            ScriptObject* const last = LastBranch(m, stage);
            if (!last || !(Field<ScriptName>(m, *last, u"NodeName") == Named(m, u"Stand") || Field<ScriptName>(m, *last, u"NodeName") == Named(m, u"Move")))
                return true;
            ScriptObject* const on = StageAbove(m, *last);
            const int32_t child = Field<int32_t>(m, *last, u"ActiveChildIndex");
            if (!on || LastBranch(m, *on) != last || child == -1)
                return true;
            return double(Children(m, *last).Weight(child)) < 0x1.ffffffaa19c47p-1;
        }

        // 82BEEF50: the way from one weapon to another, if there is an animation for it
        bool PlaySwap(ScriptMachine& m, EngineState& state, ScriptObject& stage, ScriptObject& mesh, ScriptObject* item)
        {
            if (!item)
                return false;
            const ScriptName name = SwapAnimation(m, mesh, Field<ScriptName>(m, mesh, u"ActualWeaponName"), WeaponName(m, item));
            ScriptObject* const tree = name == ScriptName{} ? nullptr : BranchNamed(m, stage, Named(m, u"Item"));
            if (!tree)
                return false;
            const int32_t child = ChildNamed(m, *tree, Named(m, u"Swap"), false);
            ScriptObject* const node = FirstSequence(m, *tree, child);
            if (!node)
                return false;
            SetSequence(m, *node, name);
            if (!Field<ScriptObject*>(m, *node, u"AnimSeq"))
                return false;
            PlayOnBranch(m, state, *tree, child, 0.1f, true, false, false);
            return true;
        }
    }

    void EnterWeaponChange(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BEEB50
    {
        const Whose who = WhoseIs(m, state);
        if (!who.stage)
            throw ScriptError("a state of nobody begins");
        ScriptObject* const mesh = TitleMesh(m, who.mesh);
        float& time = Field<float>(m, state, u"DelayTime2Go");
        int32_t& frames = Field<int32_t>(m, state, u"DelayTick2Go");
        Over(m, state) = true, frames = 0, time = 0.0f;
        ScriptObject* const action = As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionWeaponChanged");
        if (!action)
            return;
        ScriptObject* const item = Field<ScriptObject*>(m, *action, u"m_Weapon");
        if (mesh && PlaySwap(m, engine, *who.stage, *mesh, item))
        {
            Over(m, state) = false;
            return;
        }
        if (item)
        {
            if (!mesh)
                throw ScriptError("a weapon for something without animations");
            if (!(WeaponName(m, item) == Field<ScriptName>(m, *mesh, u"ActualWeaponName")))
                frames = 2, Over(m, state) = false;
            return;
        }
        if (!mesh || Field<ScriptName>(m, *mesh, u"ActualWeaponName") == ScriptName{} || !ShowsOthers(m, *who.stage))
            return;
        if (ScriptObject* tree = BranchNamed(m, *who.stage, Named(m, u"Stand"))) // back to standing first
        {
            PlayOnBranch(m, engine, *tree, 0, 0.2f, true, true, true);
            const ScriptArray& active = Field<ScriptArray>(m, *who.stage, u"ActiveChild");
            time = active.count ? InList(m, *who.stage, u"ActiveChild", active, active.count - 1).Get<float>(u"BlendTime") : 0.0f;
            if (time > 0.0f)
                Over(m, state) = false;
        }
    }

    void TickWeaponChange(ScriptMachine& m, EngineState&, ScriptObject& state, float seconds) // 82BEEAF0
    {
        float& time = Field<float>(m, state, u"DelayTime2Go");
        int32_t& frames = Field<int32_t>(m, state, u"DelayTick2Go");
        if (time > 0.0f)
        {
            if (time > seconds)
                time -= seconds;
            else
                Over(m, state) = true;
        }
        if (frames > 0 && --frames == 0)
            Over(m, state) = true;
    }

    void LeaveWeaponChange(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BEED38
    {
        const Whose who = WhoseIs(m, state);
        if (!who.stage)
            throw ScriptError("a state of nobody ends");
        ScriptObject* const done = ActionOf(m, *who.stage);
        Finish(m, done);
        ScriptObject *const action = As(m, done, u"SHGame.PawnActionWeaponChanged"), *const mesh = TitleMesh(m, who.mesh);
        if (!action || !mesh)
            return;
        ScriptObject* const item = Field<ScriptObject*>(m, *action, u"m_Weapon");
        const bool dark = item && Is(m, *item, u"SHGame.SHInventory_WeaponFlashlight") && !Field<bool>(m, *item, u"FlashlightOn");
        SetWeapon(m, engine, *mesh, dark ? Named(m, u"FlashlightOff") : WeaponName(m, item), false);
    }

    void WeaponChangeHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject&, ScriptObject& branch, ScriptObject& node) // 82BEEEB0
    {
        if (Field<ScriptName>(m, branch, u"NodeName") == Named(m, u"Item") && ChildOf(m, branch, node) != -1 && double(Field<float>(m, node, u"NodeTotalWeight")) > kLittle)
            Over(m, state) = true;
    }
    bool WeaponChangeTakes(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject* action) // 82BEE880
    {
        return EndsWith(m, state, action, { u"SHGame.PawnActionStartCloseCombat" });
    }

    // ---- Loading a weapon ----

    namespace
    {
        // 82BACBC8: when an animation tells the title about something, or `otherwise`
        float TimeOf(ScriptMachine& m, ScriptObject& node, uint8_t info, float otherwise)
        {
            if (ScriptObject* sequence = Field<ScriptObject*>(m, node, u"AnimSeq"))
            {
                const ScriptArray& notifies = Field<ScriptArray>(m, *sequence, u"Notifies");
                for (int32_t i = 0; i < notifies.count; i++)
                {
                    const Members one = InList(m, *sequence, u"Notifies", notifies, i);
                    if (ScriptObject* what = As(m, one.Get<ScriptObject*>(u"Notify"), u"SHGame.AnimNotifySHInfo"); what && Field<uint8_t>(m, *what, u"Info") == info)
                        return one.Get<float>(u"Time");
                }
            }
            return otherwise;
        }
    }

    void EnterReload(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE1080
    {
        constexpr uint8_t kFrom = 12, kTo = 13; // the part that is played again for each round
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject* const mesh = TitleMesh(m, who.mesh);
        Over(m, state) = true;
        if (!who || !mesh)
            return;
        ScriptObject *&tree = Field<ScriptObject*>(m, state, u"ItemTreeNode"), *&plays = Field<ScriptObject*>(m, state, u"PlayingSeqNode");
        int32_t& rounds = Field<int32_t>(m, state, u"LoopCounter");
        float &from = Field<float>(m, state, u"LoopStartTime"), &to = Field<float>(m, state, u"LoopEndTime");
        tree = plays = nullptr, rounds = 0, from = to = 0.0f;
        Field<ScriptName>(m, state, u"WeaponName") = Field<ScriptName>(m, *mesh, u"ActualWeaponName");
        ScriptObject* const action = As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionReload");
        if (!action || !(tree = BranchNamed(m, *who.stage, Named(m, u"Item"))))
            return;
        const int32_t child = ChildNamed(m, *tree, Named(m, u"Reload"), false);
        if (child == -1)
            return;
        rounds = Field<bool>(m, *action, u"m_AllAtOnce") ? 0 : Field<int32_t>(m, *action, u"m_AmmoAmout") - 1;
        if (rounds)
        {
            const std::vector<ScriptObject*> all = SequencesBelow(m, *tree, child);
            if (all.empty())
                return;
            plays = all.front();
            if (!Field<ScriptObject*>(m, *plays, u"AnimSeq"))
                SetSequence(m, *plays, Field<ScriptName>(m, *plays, u"AnimSeqName"));
            if (!Field<ScriptObject*>(m, *plays, u"AnimSeq"))
                return;
            from = TimeOf(m, *plays, kFrom, 0.0f), to = TimeOf(m, *plays, kTo, 0.0f);
        }
        PlayOnBranch(m, engine, *tree, child, 0.0f, true, false, false);
        Over(m, state) = false;
    }

    void TickReload(ScriptMachine& m, EngineState& engine, ScriptObject& state, float) // 82BE0F98
    {
        int32_t& rounds = Field<int32_t>(m, state, u"LoopCounter");
        if (ScriptObject* node = Field<ScriptObject*>(m, state, u"PlayingSeqNode"); rounds && node && !(Field<float>(m, *node, u"CurrentTime") < Field<float>(m, state, u"LoopEndTime")))
        {
            PlayAnimation(m, engine, *node, false, Field<float>(m, *node, u"Rate"), Field<float>(m, state, u"LoopStartTime"));
            rounds--;
        }
        ScriptObject* const mesh = TitleMesh(m, WhoseIs(m, state).mesh);
        if (!mesh)
            throw ScriptError("something without animations loads a weapon");
        if (ScriptObject* style = StyleOf(m, *mesh); style && Is(m, *style, u"SHGame.LocomotionStyleBlock"))
            Over(m, state) = true;
        if (!(Field<ScriptName>(m, state, u"WeaponName") == Field<ScriptName>(m, *mesh, u"ActualWeaponName")))
            Over(m, state) = true;
    }

    void LeaveReload(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BE1298
    {
        ScriptObject& stage = *Field<ScriptObject*>(m, state, u"m_AnimStageNode");
        Finish(m, ActionOf(m, stage));
        if (StageAbove(m, stage))
            FadeStage(m, stage, 0.1f);
    }

    void ReloadHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BE13B8
    {
        if (&stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode") || !(Field<ScriptName>(m, branch, u"NodeName") == Named(m, u"Item")))
            return;
        if (!(LinkTo(m, branch, node) == Named(m, u"Reload")) || Field<int32_t>(m, state, u"LoopCounter"))
            return;
        if (StageAbove(m, stage))
            FadeStage(m, stage, 0.2f);
        Over(m, state) = true;
    }
    bool ReloadTakes(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject* action) // 82BE1318
    {
        return EndsWith(m, state, action, { u"SHGame.PawnActionStartCloseCombat", u"SHGame.PawnActionAttack" });
    }

    // ---- Letting something go ----

    void EnterDrop(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BD3B38
    {
        ScriptObject* const mesh = TitleMesh(m, WhoseIs(m, state).mesh);
        if (!mesh)
            throw ScriptError("something without animations lets a thing go");
        Over(m, state) = true;
        if (!IsForbidden(m, *mesh, kAdditions))
            if (ScriptObject* branch = AnyBranchNamed(m, *mesh, Named(m, u"Items_ADD")))
                for (ScriptObject* on = branch; on; on = FirstAbove(m, *on)) // 82A9A420
                    if (Is(m, *on, u"OurGameAnim.AnimStageNode"))
                    {
                        FadeStage(m, *on, 0.0f);
                        break;
                    }
        Over(m, state) = Field<bool>(m, state, u"bPlayingDrop") = false;
    }

    void TickDrop(ScriptMachine& m, EngineState& engine, ScriptObject& state, float) // 82BD3AC0
    {
        bool& plays = Field<bool>(m, state, u"bPlayingDrop");
        const Whose who = WhoseIs(m, state);
        ScriptObject* const mesh = TitleMesh(m, who.mesh);
        if (plays || !mesh || IsForbidden(m, *mesh, kLettingGo))
            return;
        if (ScriptObject* tree = BranchNamed(m, *who.stage, Named(m, u"Item"))) // 82BD3F38
            if (const int32_t child = ChildNamed(m, *tree, Named(m, u"Drop"), false); child != -1)
            {
                PlayOnBranch(m, engine, *tree, child, 0.2f, true, false, false);
                StopLooking(m, *mesh);
                plays = true;
            }
        Over(m, state) = !plays;
    }

    void LeaveDrop(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD3BF0
    {
        const Whose who = WhoseIs(m, state);
        ScriptObject* const mesh = TitleMesh(m, who.mesh);
        if (!who || !mesh)
            throw ScriptError("somebody without hands has let a thing go");
        Finish(m, ActionOf(m, *who.stage));
        if (!Held(m, *who.person))
            SetWeapon(m, engine, *mesh, {}, false);
        if (StageAbove(m, *who.stage))
        {
            ActionOf(m, *who.stage) = nullptr;
            FadeStage(m, *who.stage, 0.1f);
        }
        if (!IsForbidden(m, *mesh, kAdditions))
            if (ScriptObject* branch = AnyBranchNamed(m, *mesh, Named(m, u"Items_ADD")))
                PlayOnBranch(m, engine, *branch, 0, 0.0f, true, true, false);
    }

    void DropHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BD3D48
    {
        if (&stage == Field<ScriptObject*>(m, state, u"m_AnimStageNode") && Field<ScriptName>(m, branch, u"NodeName") == Named(m, u"Item") && LinkTo(m, branch, node) == Named(m, u"Drop"))
            Over(m, state) = true;
    }
    bool DropTakes(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject* action) // 82BD3E68
    {
        return EndsWith(m, state, action, { u"SHGame.PawnActionStartCloseCombat", u"SHGame.PawnActionActionPointUse" });
    }
    uint32_t DropForbids(ScriptMachine& m, ScriptObject& state) // 82BD3F08
    {
        return Over(m, state) ? 1 : Field<bool>(m, state, u"bPlayingDrop") ? 65 | kAdditions : 1 | kAdditions;
    }
}
