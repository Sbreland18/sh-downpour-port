// What the states of a character do when an animation of theirs comes to a note (animation_notes.h).
#include "character_parts.h"

#include "animation_stages.h"
#include "animation_trees.h"
#include "sequences.h"
#include "walks.h"

#include <vector>

namespace Native::Persons
{
    using namespace Steps;
    namespace
    {
        enum Info : uint8_t // OurGameAnim's numbers for the notes
        {
            kEndOfTurn = 2,
            kEndOfWalkersTurn = 3,
            kEndOfUse = 3,
            kEndOfAttack = 3,
            kSwing = 7,
            kLies = 8,
            kShotOver = 16,
            kRateChanges = 20,
            kRateStays = 21,
        };

        bool& Flag(ScriptMachine& m, ScriptObject& state, const char16_t* name) { return Field<bool>(m, state, name); }
        bool Turns(ScriptMachine& m, ScriptObject& state, const char16_t* turn) { return Inside(m, state, turn).Get<uint8_t>(u"TurnState") != kStill; }

        void AttackHearsNote(ScriptMachine& m, ScriptObject& state, uint8_t info, ScriptObject& node) // 82BC27D0
        {
            const Whose who = WhoseIs(m, state, u"Engine.Pawn");
            if (!who || Field<ScriptObject*>(m, state, u"ActiveSequenceNode") != &node)
                return;
            if (info == kEndOfAttack)
                Flag(m, state, u"bAttackAnimFinished") = true;
            else if (info == kSwing)
                if (ScriptObject* attack = As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionAttackStandard"))
                    Flag(m, *attack, u"m_SwingPhase") = true;
        }

        void FireHearsNote(ScriptMachine& m, ScriptObject& state) // 82BD58E8
        {
            constexpr uint8_t kOver = 2;
            if (Flag(m, state, u"bReloadAvailable"))
                return;
            ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
            if (!stage)
                throw ScriptError("a state that is on no stage");
            if (ScriptObject* action = ActionOf(m, *stage); action && !IsOver(m, *action))
                Finish(m, action);
            Field<uint8_t>(m, state, u"ShotStatus") = kOver;
        }

        void ActionPointHearsNote(ScriptMachine& m, ScriptObject& state, uint8_t info, ScriptObject& node) // 82BBDC40
        {
            int32_t child = -1;
            ScriptObject* const branch = BranchAbove(m, node, child);
            if (!branch || !(Field<ScriptName>(m, *branch, u"NodeName") == Named(m, u"ActionPoint")))
                return;
            ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
            if (info == kRateChanges)
                Flag(m, state, u"bEnableRateChange") = true;
            else if (!stage)
                return;
            else if (info == kRateStays)
            {
                constexpr uint8_t kByPlayer = 2; // EAnimProgressType: how fast it goes is the player's doing
                ScriptObject* const mesh = As(m, Field<ScriptObject*>(m, *stage, u"SkelComponent"), u"OurGameAnim.AnimSkelMeshComponent");
                if (!mesh)
                    return;
                Flag(m, state, u"bEnableRateChange") = false;
                ScriptObject* const action = As(m, ActionOf(m, *stage), u"SHGame.PawnActionStartProgress");
                if (!action || Field<uint8_t>(m, *action, u"AnimProgressType") != kByPlayer)
                    return;
                std::vector<ScriptObject*> meshes{ mesh };
                const ScriptArray& others = Field<ScriptArray>(m, state, u"OtherMeshes");
                for (int32_t i = 0; i < others.count; i++)
                    meshes.push_back(At(others, i));
                const ScriptName link = Named(m, Field<int32_t>(m, state, u"ActiveLinkId") ? u"ProgressRate2" : +u"ProgressRate1");
                for (ScriptObject* one : meshes)
                    if (ScriptObject* tree = one ? AnyBranchNamed(m, *one, Named(m, u"ActionPoint")) : nullptr)
                        SetRate(m, *tree, ChildNamed(m, *tree, link, false), 1.0f);
            }
            else if (info == kEndOfUse)
                if (ScriptObject* use = As(m, ActionOf(m, *stage), u"SHGame.PawnActionActionPointUse"); use && !Flag(m, *use, u"bDoNotFinish"))
                {
                    Finish(m, use);
                    Flag(m, state, u"bEnableInputCheck") = true;
                }
        }
    }

    void StateHearsNote(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& note, ScriptObject& node)
    {
        const auto is = [&](const char16_t* cls) { return Is(m, state, cls); };
        for (const char16_t* cls : { u"SHGame.AnimStatePlayAnim", u"SHGame.AnimStateTurn" })
            if (is(cls))
                throw NotWritten("a note for an unusual character");
        if (is(u"SHGame.AnimStateAttackBogeyman"))
            return AttackBogeymanHearsNote(m, engine, state, note);
        if (is(u"SHGame.AnimStateAttackName"))
            return AttackNameHearsNote(m, engine, state, note);
        if (is(u"SHGame.AnimStatePickUp"))
        {
            constexpr uint8_t kPutAway = 5;
            if (Is(m, note, u"SHGame.SHInventoryAnimNotify") && Field<uint8_t>(m, note, u"m_ID") == kPutAway)
                SwapHearsNote(m, engine, state, node);
            return;
        }
        if (!Is(m, note, u"SHGame.AnimNotifySHInfo"))
            return;
        const uint8_t info = Field<uint8_t>(m, note, u"Info");
        const float weight = Field<float>(m, node, u"NodeTotalWeight");
        const bool turned = info == kEndOfTurn && !(double(weight) < kLittle);
        if (is(u"SHGame.AnimStateMinerCrawl")) // 82BD8E90
        {
            constexpr uint8_t kBreaksFrom = 3;
            if (info == kBreaksFrom)
                Flag(m, state, u"BlockRequest") = false;
        }
        else if (is(u"SHGame.AnimStateStand") || is(u"SHGame.AnimStateStandMiner"))
        {
            if (turned)
                StandHearsNote(m, engine, state);
        }
        else if (is(u"SHGame.AnimStateBlock")) // 82BCC170
        {
            if (turned && Turns(m, state, u"BlockTurnInfo"))
                Flag(m, state, u"bTurnEndNotify") = true;
        }
        else if (is(u"SHGame.AnimStateLocomotionStyle")) // 82BD8098
        {
            if (turned && Turns(m, state, u"LocoTurnInfo"))
                Flag(m, state, u"bTransitionFinished") = true;
        }
        else if (is(u"SHGame.AnimStateLocomotion"))
        {
            if (info == kEndOfWalkersTurn)
                LocomotionHearsNote(m, state);
        }
        else if (is(u"SHGame.AnimStateActionPoint"))
        {
            if (!Turns(m, state, u"APTurnInfo"))
                ActionPointHearsNote(m, state, info, node);
            else if (turned && Flag(m, state, u"bWalkToTarget"))
                Inside(m, state, u"APTurnInfo").Get<uint8_t>(u"TurnState") = kStill;
        }
        else if (is(u"SHGame.AnimStateDamage"))
        {
            if (info == kLies)
                DamageHearsNote(m, engine, state);
        }
        else if (is(u"SHGame.AnimStateAttack"))
            AttackHearsNote(m, state, info, node);
        else if (is(u"SHGame.AnimStateFire"))
        {
            if (info == kShotOver && !(weight <= 0.0f))
                FireHearsNote(m, state);
        }
    }
}
