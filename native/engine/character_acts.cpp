// States of a character that it is in for a while and leaves again: falling, and holding something up against blows.
#include "character_parts.h"

#include "aims.h"
#include "animation_nodes.h"
#include "animation_stages.h"
#include "animations.h"
#include "character_states.h"
#include "pawn_moves.h"
#include "player_camera.h"
#include "player_turn.h"
#include "scalar_math.h"
#include "teleport.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    using namespace Steps;

    namespace Persons
    {
        namespace
        {
            constexpr uint8_t kWalking = 1, kFalling = 2;
            constexpr uint32_t kBlocks = 2; // the state of a person

            // ---- Falling ----

            // By how far down it is from where they began: three kinds of animations, or none for a small step
            ScriptName ByDepth(ScriptMachine& m, ScriptObject& fall, ScriptObject& person, const char16_t* fast, const char16_t* medium, const char16_t* slow)
            {
                const float deep = Field<Vector>(m, fall, u"InitialPawnLocation").z - Field<Vector>(m, person, u"Location").z;
                return deep > Field<float>(m, fall, u"HighImpactHeight") ? Named(m, fast) : deep > Field<float>(m, fall, u"MiddleImpactHeight") ? Named(m, medium) : deep > Field<float>(m, fall, u"SmallImpactHeight") ? Named(m, slow) : ScriptName{};
            }

            void Land(ScriptMachine& m, EngineState& state, ScriptObject& fall) // 82BD4950
            {
                bool &landed = Field<bool>(m, fall, u"bAfterImpactPhase"), &over = Field<bool>(m, fall, u"bTransitionFinished");
                if (landed)
                {
                    over = false;
                    return;
                }
                const Whose who = WhoseIs(m, fall, u"Engine.Pawn");
                if (!who)
                    return;
                ScriptObject* const tree = Field<ScriptObject*>(m, fall, u"FallTreeNode");
                if (!tree)
                    throw ScriptError("somebody lands without animations for it");
                const int32_t child = ChildNamed(m, *tree, ByDepth(m, fall, *who.person, u"AfterImpactFast", u"AfterImpactMedium", u"AfterImpactSlow"), false);
                if (child == -1)
                {
                    over = true;
                    return;
                }
                PlayOnBranch(m, state, *tree, child, 0.1f, true, false, false);
                over = false, landed = true;
            }

            // Function 504 of a branch, 82A9E8D0: how long its longest animation plays
            float Lasts(ScriptMachine& m, ScriptObject& branch, int32_t child)
            {
                constexpr double kNone = 0x1.5798ee2308c3ap-27;
                float longest = 0.0f;
                for (ScriptObject* one : NodesBelow(m, Children(m, branch).Node(child)))
                {
                    if (!one || !Is(m, *one, u"Engine.AnimNodeSequence"))
                        continue;
                    if (!Field<ScriptObject*>(m, *one, u"AnimSeq"))
                        SetSequence(m, *one, Field<ScriptName>(m, *one, u"AnimSeqName")); // function 320
                    ScriptObject* const sequence = Field<ScriptObject*>(m, *one, u"AnimSeq");
                    if (!sequence)
                        continue;
                    float length = Field<float>(m, *sequence, u"SequenceLength");
                    if (Is(m, *one, u"OurGameAnim.AnimNodeCustomSequence"))
                    {
                        const float later = Field<float>(m, *one, u"AnimEndDeltaTime"), part = Field<float>(m, *one, u"AnimEndPct");
                        if (later > 0.0f)
                            length = length - later >= 0.0f ? length - later : 0.0f;
                        else
                            length = part * length;
                    }
                    if (const float rate = Field<float>(m, *sequence, u"RateScale"); double(rate) > kNone)
                        length = length / rate;
                    if (const float rate = Field<float>(m, *one, u"Rate"); double(rate) > kNone)
                        length = length / rate;
                    if (length > longest)
                        longest = length;
                }
                return longest;
            }
        }

        void EnterFall(ScriptMachine& m, EngineState&, ScriptObject& fall) // 82BD4430
        {
            const Whose who = WhoseIs(m, fall, u"Engine.Pawn");
            bool& over = Field<bool>(m, fall, u"bTransitionFinished");
            over = true;
            if (!who)
                return;
            Field<bool>(m, fall, u"bFallingPhase") = Field<bool>(m, fall, u"bBeforeImpactPhase") = Field<bool>(m, fall, u"bAfterImpactPhase") = false;
            Finish(m, ActionOf(m, *who.stage));
            if ((Field<ScriptObject*>(m, fall, u"FallTreeNode") = BranchNamed(m, *who.stage, Named(m, u"Fall"))) != nullptr)
                Field<Vector>(m, fall, u"InitialPawnLocation") = Field<Vector>(m, *who.person, u"Location"), over = false;
        }

        void TickFall(ScriptMachine& m, EngineState& state, ScriptObject& fall, float) // 82BD4110
        {
            const Whose who = WhoseIs(m, fall, u"Engine.Pawn");
            ScriptObject* const tree = Field<ScriptObject*>(m, fall, u"FallTreeNode");
            if (!who || !tree)
                return;
            ScriptObject& person = *who.person;
            bool &over = Field<bool>(m, fall, u"bTransitionFinished"), &falling = Field<bool>(m, fall, u"bFallingPhase"), &near = Field<bool>(m, fall, u"bBeforeImpactPhase"), &landed = Field<bool>(m, fall, u"bAfterImpactPhase");
            over = Field<uint8_t>(m, person, u"Physics") != kFalling && !landed;
            if (over)
                Land(m, state, fall);
            if (over)
                return;
            const Vector& velocity = Field<Vector>(m, person, u"Velocity");
            if (!near && !landed)
            {
                if (!falling && !(Field<Vector>(m, fall, u"InitialPawnLocation").z - Field<Vector>(m, person, u"Location").z < Field<float>(m, fall, u"FallAnimDistance")))
                {
                    if (ScriptObject* branch = BranchNamed(m, *who.stage, Named(m, u"Fall"))) // 82A9A4B8
                        if (const int32_t child = ChildNamed(m, *branch, Named(m, u"Falling")); child != -1)
                            PlayOnBranch(m, state, *branch, child, 0.25f, true, false, false);
                    falling = true;
                }
                const int32_t child = ChildNamed(m, *tree, ByDepth(m, fall, person, u"BeforeImpactFast", u"BeforeImpactMedium", u"BeforeImpactSlow"), false);
                if (const float time = child != -1 ? Lasts(m, *tree, child) : 0.0f; time > 0.0f)
                {
                    // Whether they will have met something by the end of that animation
                    const auto& place = Field<Matrix>(m, *who.mesh, u"LocalToWorld").m[3];
                    const float gravity = Gravity(m, state, person);
                    const Vector from{ place[0], place[1], place[2] }, to{ time * velocity.x + from.x, velocity.y * time + from.y, velocity.z * time + from.z + gravity * time * time * 0.5f };
                    for (const LineHit& hit : WorldHits(m, state, &person, from, to, {}, 8351)) // 82BD9820
                        if (!hit.actor || Stops(m, person, *hit.actor, hit.component))
                        {
                            PlayOnBranch(m, state, *tree, child, 0.1f, true, false, false);
                            near = true;
                            break;
                        }
                }
            }
            Field<Vector>(m, fall, u"PreviousPawnVelocity") = velocity;
        }

        void LeaveFall(ScriptMachine& m, EngineState& state, ScriptObject& fall) // 82BD4510
        {
            const Whose who = WhoseIs(m, fall, u"Engine.Pawn");
            if (who && Field<uint8_t>(m, *who.person, u"Physics") == kFalling)
                SetPhysics(m, state, *who.person, kWalking);
            ScriptObject* const stage = Field<ScriptObject*>(m, fall, u"m_AnimStageNode");
            if (!stage)
                throw ScriptError("a state that is on no stage");
            Finish(m, ActionOf(m, *stage));
        }

        void FallHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& fall, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BD45D0
        {
            if (&stage != Field<ScriptObject*>(m, fall, u"m_AnimStageNode") || !(Field<ScriptName>(m, branch, u"NodeName") == Named(m, u"Fall")) || !Field<bool>(m, fall, u"bAfterImpactPhase"))
                return;
            const ScriptName link = LinkTo(m, branch, node);
            for (const char16_t* one : { u"AfterImpactSlow", u"AfterImpactMedium", u"AfterImpactFast" })
                if (link == Named(m, one))
                    Field<bool>(m, fall, u"bTransitionFinished") = true;
        }

        bool FallTakes(ScriptMachine& m, EngineState& state, ScriptObject& fall, ScriptObject* action) // 82BD46E0
        {
            if (!action)
                throw ScriptError("somebody who falls is asked for nothing");
            const auto is = [&](std::initializer_list<const char16_t*> all) { return std::any_of(all.begin(), all.end(), [&](const char16_t* one) { return Is(m, *action, one); }); };
            if (is({ u"SHGame.PawnActionFall" }))
            {
                Finish(m, action);
                return true;
            }
            if (is({ u"SHGame.PawnActionLand" }))
            {
                ScriptObject* const stage = Field<ScriptObject*>(m, fall, u"m_AnimStageNode");
                if (!stage)
                    throw ScriptError("a state that is on no stage");
                ScriptObject* const before = ActionOf(m, *stage);
                if (!before || !Is(m, *before, u"SHGame.PawnActionLand"))
                {
                    Finish(m, before);
                    Begin(m, *stage, *action);
                    Finish(m, action);
                    Field<bool>(m, fall, u"bTransitionFinished") = true;
                    Land(m, state, fall);
                    return true;
                }
                Finish(m, action);
                return true;
            }
            if (is({ u"SHGame.PawnActionAttack" }))
            {
                Finish(m, action, false);
                return true;
            }
            if (is({ u"SHGame.PawnActionDamage" }))
            {
                Finish(m, action);
                return true;
            }
            if (is({ u"SHGame.PawnActionStartCloseCombat", u"SHGame.PawnActionActionPointUse", u"SHGame.PawnActionSlideStart" }))
                Field<bool>(m, fall, u"bTransitionFinished") = true;
            return false;
        }

        // ---- Holding something up against blows ----

        void EnterBlock(ScriptMachine& m, EngineState& state, ScriptObject& block) // 82BCBDF0
        {
            const Whose who = WhoseIs(m, block);
            ScriptObject* const mesh = TitleMesh(m, who.mesh);
            if (!who || !mesh)
                return;
            float& wait = Field<float>(m, block, u"WaitTime");
            Inside(m, block, u"BlockTurnInfo").Get<uint8_t>(u"TurnState") = kStill;
            Field<bool>(m, block, u"bTurnEndNotify") = false, wait = 0.0f;
            ResizeArray(ElementOf(m, block, u"TurnActions"), Field<ScriptArray>(m, block, u"TurnActions"), 0);
            Field<ScriptObject*>(m, block, u"ActiveTurnAction") = nullptr;
            SetPawnState(m, *who.person, kBlocks, true, nullptr);
            const ScriptName stand = Named(m, u"Stand");
            Field<ScriptObject*>(m, block, u"StandTreeNode") = BranchNamed(m, *who.stage, stand);
            Field<uint8_t>(m, *mesh, u"RootMotionMode") = 3, Field<uint8_t>(m, *mesh, u"RootMotionRotationMode") = 1;
            Field<ScriptObject*>(m, block, u"PrevLocomotionStyle") = Field<ScriptObject*>(m, *mesh, u"LocomotionStyle");
            const DefinitionId style = m.Program().Find(u"SHGame.LocomotionStyleBlock");
            SetStyle(m, state, *mesh, m.World().Refer(style.package, style.object));
            if (!WantsToMove(m, *who.person))
                wait = 0.2f;
            // Out of a turn, first to their feet. 82A9C0A8
            const auto last = [&](const char16_t* what) {
                const ScriptArray& active = Field<ScriptArray>(m, *who.stage, u"ActiveChild");
                return active.count ? InList(m, *who.stage, u"ActiveChild", active, active.count - 1).Get<float>(what) : 0.0f;
            };
            if (ScriptObject* branch = LastBranch(m, *who.stage); branch && Field<ScriptName>(m, *branch, u"NodeName") == stand)
            {
                const ScriptArray& active = Field<ScriptArray>(m, *who.stage, u"ActiveChild");
                const int32_t child = InList(m, *who.stage, u"ActiveChild", active, active.count - 1).Get<int32_t>(u"LinkIndex");
                const Children children(m, *branch);
                if (child >= 0 && child < children.Count() && children[child].Get<ScriptName>(u"Name") == Named(m, u"Turn"))
                {
                    if (ScriptObject* tree = BranchNamed(m, *who.stage, stand)) // 82A9A4B8
                        if (const int32_t standing = ChildNamed(m, *tree, stand); standing != -1)
                            PlayOnBranch(m, state, *tree, standing, 0.25f, true, false, false);
                    const float time = last(u"BlendTime");
                    wait = wait - time >= 0.0f ? wait : time;
                }
            }
            if (ScriptObject* action = ActionOf(m, *who.stage); action && Is(m, *action, u"SHGame.PawnActionBlockStart"))
                Append(m, block, u"TurnActions", action);
        }

        void TickBlock(ScriptMachine& m, EngineState& state, ScriptObject& block, float seconds) // 82BCB840
        {
            float& wait = Field<float>(m, block, u"WaitTime");
            if (wait > 0.0f)
            {
                wait = wait - seconds;
                if (wait > 0.0f)
                    return;
            }
            const Whose who = WhoseIs(m, block);
            ScriptObject* const mesh = TitleMesh(m, who.mesh);
            if (!who)
                return;
            if (!mesh)
                throw ScriptError("somebody without a body blocks");
            ScriptObject& person = *who.person;
            if (Falls(m, state, person))
                return;
            const bool strafes = As(m, Field<ScriptObject*>(m, person, u"Controller"), u"Engine.PlayerController") && Strafes(m, person);
            const Members turn = Inside(m, block, u"BlockTurnInfo");
            uint8_t& kind = turn.Get<uint8_t>(u"TurnState");
            bool& may_end = Field<bool>(m, block, u"bTurnEndNotify");
            ScriptObject*& now = Field<ScriptObject*>(m, block, u"ActiveTurnAction");
            const auto free = [&] { return kind == kStill || kind == kSliding; };
            if (kind != kStill)
            {
                if (GoOnTurning(m, state, person, turn, seconds))
                    may_end = false, kind = kStill, Finish(m, now);
                if (!free() && !may_end)
                    return;
            }
            const auto start = [&](ScriptObject* action, bool moves) { StartTurn(m, state, person, { turn, Field<ScriptObject*>(m, block, u"StandTreeNode"), action, 0.3f, strafes, moves, true, false }); };
            if (Field<ScriptArray>(m, block, u"TurnActions").count > 0 && free())
            {
                Finish(m, now), now = nullptr;
                while (!now && Field<ScriptArray>(m, block, u"TurnActions").count > 0)
                {
                    now = At(Field<ScriptArray>(m, block, u"TurnActions"), 0);
                    RemoveFromArray(ElementOf(m, block, u"TurnActions"), Field<ScriptArray>(m, block, u"TurnActions"), 0, 1);
                    start(now, false);
                    if (free())
                        Finish(m, now), now = nullptr;
                }
                if (now)
                    return;
            }
            const bool turns = Field<bool>(m, person, u"bEnableRotationWhenBlocking");
            const auto goes = [&] {
                if (!Field<bool>(m, person, u"bEnableWalkingWhenBlocking") || !WantsToMove(m, person))
                    return false;
                TryWalking(m, state, person, 0.0f);
                return WantsToMove(m, person);
            };
            const auto show = [&](const char16_t* what, bool always) {
                const ScriptName name = Named(m, what);
                ScriptObject* const branch = ShowsFirst(m, *who.stage, name) ? nullptr : BranchNamed(m, *who.stage, name);
                if (branch)
                    PlayOnBranch(m, state, *branch, 0, 0.25f, always || double(Field<float>(m, *branch, u"NodeTotalWeight")) < kLittle, true, false);
            };
            if (goes())
            {
                if (turns)
                {
                    const Rotator to{ 0, strafes ? Field<Rotator>(m, person, u"ViewRotation").yaw : ToRotator(Field<Vector>(m, person, u"MoveVelocity")).yaw, 0 };
                    const float rate = Field<float>(m, block, u"RotationRate");
                    TurnAtOnce(m, state, person, BetweenTurns({ 0, Field<Rotator>(m, person, u"Rotation").yaw, 0 }, to, seconds < rate ? seconds / rate : 1.0f));
                }
                show(u"Move", false);
            }
            else if (kind == kStill)
            {
                show(u"Stand", true);
                if (turns)
                {
                    start(nullptr, true);
                    if (kind != kStill)
                        may_end = false;
                }
            }
            Field<Vector>(m, person, u"LookDirection") = Ahead(Field<Rotator>(m, person, u"Rotation"));
        }

        void LeaveBlock(ScriptMachine& m, EngineState& state, ScriptObject& block) // 82BCBFD0
        {
            const Whose who = WhoseIs(m, block);
            ScriptObject* const mesh = TitleMesh(m, who.mesh);
            if (!who || !mesh)
                return;
            SetStyle(m, state, *mesh, Field<ScriptObject*>(m, block, u"PrevLocomotionStyle"));
            SetPawnState(m, *who.person, kBlocks, false, nullptr);
            Field<uint8_t>(m, *mesh, u"RootMotionRotationMode") = 0, Field<uint8_t>(m, *mesh, u"RootMotionMode") = 2;
            const ScriptArray& waiting = Field<ScriptArray>(m, block, u"TurnActions");
            for (int32_t i = 0; i < waiting.count; i++)
                Finish(m, At(waiting, i), false);
            ResizeArray(ElementOf(m, block, u"TurnActions"), Field<ScriptArray>(m, block, u"TurnActions"), 0);
            ScriptObject*& now = Field<ScriptObject*>(m, block, u"ActiveTurnAction");
            Finish(m, now, false), now = nullptr;
        }

        void BlockHearsOfEnd(ScriptMachine& m, ScriptObject& block, ScriptObject& branch, ScriptObject& node) // 82BCC0F0
        {
            const Members turn = Inside(m, block, u"BlockTurnInfo");
            if (!IsEndOfTurn(m, turn, branch, node))
                return;
            Field<bool>(m, block, u"bTurnEndNotify") = false, turn.Get<uint8_t>(u"TurnState") = kStill;
            ScriptObject*& now = Field<ScriptObject*>(m, block, u"ActiveTurnAction");
            Finish(m, now), now = nullptr;
        }

        bool BlockKeeps(ScriptMachine& m, ScriptObject& block, ScriptObject* action) // 82BCC200
        {
            if (!action)
                return false;
            if (Is(m, *action, u"SHGame.PawnActionBlockStop"))
                Finish(m, action);
            else if (Is(m, *action, u"SHGame.PawnActionBlockStart") || Is(m, *action, u"SHGame.PawnActionTurn"))
            {
                const ScriptArray& waiting = Field<ScriptArray>(m, block, u"TurnActions");
                bool there = false;
                for (int32_t i = 0; i < waiting.count; i++)
                    there |= At(waiting, i) == action;
                if (!there)
                    Append(m, block, u"TurnActions", action);
                return true;
            }
            return false;
        }
    }
}
