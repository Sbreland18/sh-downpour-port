// The special blows and habits of single monsters: SHGame.AnimStateAttackBogeyman, -Ferryman, -Flirt, -Miner and -Name, AnimStateSpecialFlirt, -Napier, -Screamer and -Shadow
// (82BC5768 to 82BC8DF8, 82BE74A0 to 82BE84F8). character_enemies.cpp has what the other enemies do.
#include "monster_parts.h"

#include "animation_keys.h"
#include "animation_nodes.h"
#include "animations.h"
#include "components.h"
#include "weapon_animations.h"
#include "world_checks.h"

namespace Native::Persons
{
    using namespace Monsters;
    namespace
    {
        bool& Over(ScriptMachine& m, ScriptObject& state) { return Flag(m, state, u"bTransitionFinished"); }
        // Whether an animation that came to its end was a certain one of the state's own stage
        bool WasCalled(ScriptMachine& m, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node, const char16_t* tree, const char16_t* child)
        {
            return &stage == &StageOf(m, state) && IsNamed(m, branch, tree) && IsCalled(m, branch, ChildOf(m, branch, node), child);
        }
        void FinishAction(ScriptMachine& m, ScriptObject& state) { Finish(m, ActionOf(m, StageOf(m, state))); } // 82BEA7F0
        bool EndsWhenHurt(ScriptMachine& m, ScriptObject& state, ScriptObject* action) // 82BE84F8
        {
            if (action && Is(m, *action, u"SHGame.PawnActionDamage"))
                Over(m, state) = true;
            return false;
        }

        ScriptObject* SequenceOf(ScriptMachine& m, EngineState& engine, ScriptObject& node)
        {
            if (!Field<ScriptObject*>(m, node, u"AnimSeq"))
                SetSequence(m, engine, node, Field<ScriptName>(m, node, u"AnimSeqName")); // function 320
            return Field<ScriptObject*>(m, node, u"AnimSeq");
        }

        // A direction as somebody sees it who is turned like `turn`. 8234FF90, 82343550
        Vector AsSeen(const Rotator& turn, const Vector& way)
        {
            const Quaternion q = ToQuaternion(Matrix::FromRotationAndOrigin(turn, {}));
            return Turned({ -q.x, -q.y, -q.z, q.w }, way);
        }

        // Somebody comes nearer to where a blow goes to, but not nearer than `least`: a part of the way for each frame.
        bool NearerTo(const Vector& at, const Vector& target, float least, float part, Vector& to)
        {
            const Vector way{ target.x - at.x, target.y - at.y, target.z - at.z };
            const float distance = Distance(way);
            if (!(distance > least))
                return false;
            const float by = 1.0f / distance;
            to = Between(at, { target.x - least * (way.x * by), target.y - way.y * by * least, target.z - way.z * by * least }, part);
            return true;
        }
    }

    // ---- The habits of a shadow, a flirt and Napier ----

    void EnterSpecialShadow(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE8350
    {
        Over(m, state) = true;
        ScriptObject* const tree = Doing(m, state, u"SHGame.ShadowActionSpecial") ? TreeOf(m, state, u"Special") : nullptr;
        const int32_t child = tree ? ChildNamed(m, *tree, Named(m, u"ChangePose"), false) : -1;
        if (child == -1)
            return;
        PlayOnBranch(m, engine, *tree, child, 0.2f, false, false, false);
        Over(m, state) = !Flag(m, state, u"bWaitForAnimationToFinish");
    }
    void LeaveSpecialShadow(ScriptMachine& m, EngineState&, ScriptObject& state) { FinishAction(m, state); }
    void SpecialShadowHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BE8450
    {
        if (WasCalled(m, state, stage, branch, node, u"Special", u"ChangePose"))
            Over(m, state) = true;
    }
    bool SpecialShadowTakes(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject* action) { return EndsWhenHurt(m, state, action); }

    void EnterSpecialFlirt(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE74A0
    {
        constexpr uint8_t kLosesArms = 2;
        Over(m, state) = true;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject* const action = who ? As(m, ActionOf(m, *who.stage), u"SHGame.FlirtActionSpecial") : nullptr;
        if (ScriptObject* mesh = action && Field<uint8_t>(m, *action, u"m_ActionType") == kLosesArms ? TitleMesh(m, who.mesh) : nullptr)
            SetWeapon(m, engine, *mesh, Named(m, u"NoArms"), false);
    }
    void LeaveSpecialFlirt(ScriptMachine& m, EngineState&, ScriptObject& state) { FinishAction(m, state); }

    void EnterSpecialNapier(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE7628
    {
        Over(m, state) = true; // although the animation has just begun
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject* const action = who ? As(m, ActionOf(m, *who.stage), u"SHGame.NapierActionSpecial") : nullptr;
        if (!action || Field<uint8_t>(m, *action, u"m_ActionType") != 0)
            return;
        if (ScriptObject* tree = TreeOf(m, state, u"Special"))
            Play(m, engine, *tree, u"Scared");
    }
    void LeaveSpecialNapier(ScriptMachine& m, EngineState&, ScriptObject& state) { FinishAction(m, state); }
    void SpecialNapierHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BE7708
    {
        if (WasCalled(m, state, stage, branch, node, u"Special", u"Scared"))
            Over(m, state) = true;
    }

    // ---- The habits of a screamer ----

    namespace
    {
        enum Habit : uint8_t // SHGame.ScreamerActionSpecial.m_ActionType
        {
            kIdle,
            kLooksAround,
            kLooksAtPlayer,
            kMeasuresDodges, // whoever decides wants to know where each way to dodge leads
            kDodges,
            kFears,
        };
        const char16_t* NameOfHabit(uint8_t habit)
        {
            constexpr const char16_t* kNames[] = { u"SpecialIdle", u"SpecialLookAround", u"SpecialLookAtPlayer", nullptr, u"SpecialDodge", u"SpecialFear" };
            return habit < std::size(kNames) ? kNames[habit] : nullptr;
        }

        void MeasureDodges(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& action) // 82BE7E18
        {
            ScriptArray& all = Field<ScriptArray>(m, action, u"m_DodgeRequestOffsets");
            ResizeArray(ElementOf(m, action, u"m_DodgeRequestOffsets"), all, 0);
            ScriptObject* const tree = TreeOf(m, state, u"Special");
            if (!tree)
                return Finish(m, &action, false);
            const std::vector<ScriptObject*> ways = SequencesBelow(m, *tree, ChildNamed(m, *tree, Named(m, u"SpecialDodge"), false));
            ResizeArray(ElementOf(m, action, u"m_DodgeRequestOffsets"), all, int32_t(ways.size()));
            for (size_t i = 0; i < ways.size(); i++)
            {
                ScriptObject* const sequence = SequenceOf(m, engine, *ways[i]);
                reinterpret_cast<Vector*>(all.data)[i] = sequence ? RootAt(m, *m.Use(Field<ScriptObject*>(m, *ways[i], u"SkelComponent")), *sequence, Field<float>(m, *sequence, u"SequenceLength")).place : Vector{};
            }
            Finish(m, &action);
        }
        void Dodge(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& action) // 82BE8020
        {
            ScriptObject* const tree = TreeOf(m, state, u"Special");
            if (!tree)
                return;
            const int32_t child = ChildNamed(m, *tree, Named(m, u"SpecialDodge"), false), which = Field<int32_t>(m, action, u"m_DodgeIndex");
            const ScriptArray& infos = Field<ScriptArray>(m, *tree, u"SubTreeInfos");
            const float seconds = child >= 0 && child < infos.count ? InList(m, *tree, u"SubTreeInfos", infos, child).Get<float>(u"BlendTime") : 0.0f;
            const std::vector<ScriptObject*> ways = SequencesBelow(m, *tree, child);
            if (which < 0 || size_t(which) >= ways.size() || !SequenceOf(m, engine, *ways[size_t(which)]))
                return;
            ScriptObject& way = *ways[size_t(which)];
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
            Over(m, state) = false;
        }
    }

    void EnterSpecialScreamer(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE7B60
    {
        Over(m, state) = true;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        if (ScriptObject* action = As(m, ActionOf(m, *who.stage), u"SHGame.ScreamerActionSpecial"))
        {
            const uint8_t habit = Field<uint8_t>(m, *action, u"m_ActionType");
            if (habit == kMeasuresDodges)
                MeasureDodges(m, engine, state, *action);
            else if (habit == kDodges)
                Dodge(m, engine, state, *action);
            else if (const char16_t* name = NameOfHabit(habit))
                if (ScriptObject* tree = TreeOf(m, state, u"Special"); tree && Play(m, engine, *tree, name))
                    Over(m, state) = false;
        }
        SetRootMotion(m, *who.mesh, 3, 1);
    }

    void TickSpecialScreamer(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BE7890
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject* const action = who ? As(m, ActionOf(m, *who.stage), u"SHGame.ScreamerActionSpecial") : nullptr;
        if (!action)
            return;
        ScriptObject* const target = Field<ScriptObject*>(m, *action, u"m_Target");
        if (Field<uint8_t>(m, *action, u"m_ActionType") == kLooksAtPlayer && target)
        {
            const auto of = ActorToWorld(m, *who.person).m; // function 408
            const Vector &at = Field<Vector>(m, *who.person, u"Location"), &there = Field<Vector>(m, *target, u"Location");
            const Vector way = FlatUnit({ there.x - at.x, there.y - at.y, there.z - at.z });
            const float ahead = MulAdd(way.x, of[0][0], MulAdd(of[0][2], way.z, of[0][1] * way.y)), right = MulAdd(of[1][0], way.x, MulAdd(of[1][2], way.z, of[1][1] * way.y));
            const float angle = float(Atan2(double(right), double(ahead))), free = float(std::fabs(double(Field<float>(m, state, u"LookAtAngleLimit")) * kDegree));
            if (std::fabs(angle) > free)
            {
                const float time = Field<float>(m, state, u"RotInterpolationTime"), turn = (std::fabs(angle) - free) * (seconds < time ? seconds / time : 1.0f);
                const Vector v = FromAngle(angle > 0.0f ? turn : -turn);
                const auto along = [&](size_t i) { return MulAdd(v.x, of[0][i], MulAdd(v.y, of[1][i], v.z * of[2][i])); };
                TurnTo(m, engine, *who.person, { 0, ToRotator({ along(0), along(1), along(2) }).yaw, 0 });
            }
        }
        if (HasFailed(m, *action))
            Over(m, state) = true;
    }

    void LeaveSpecialScreamer(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BE7C90
    {
        if (ScriptObject* action = ActionOf(m, StageOf(m, state)))
            Finish(m, action);
        if (const Whose who = WhoseIs(m, state, u"Engine.Pawn"))
            SetRootMotion(m, *who.mesh, 2, 0);
    }
    void SpecialScreamerHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BE7D18
    {
        ScriptObject* const action = &stage == &StageOf(m, state) ? Doing(m, state, u"SHGame.ScreamerActionSpecial") : nullptr;
        const char16_t* const name = action ? NameOfHabit(Field<uint8_t>(m, *action, u"m_ActionType")) : nullptr;
        if (name && WasCalled(m, state, stage, branch, node, u"Special", name))
            Over(m, state) = true;
    }
    bool SpecialScreamerTakes(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject* action) { return EndsWhenHurt(m, state, action); }

    // ---- The ferryman ----

    void EnterAttackFerryman(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BC6438
    {
        Flag(m, state, u"bAfterHit") = false;
        Flag(m, state, u"bAttackFinished") = !WhoseIs(m, state, u"Engine.Pawn");
    }
    void LeaveAttackFerryman(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BC64A8
    {
        if (const Whose who = WhoseIs(m, state, u"Engine.Pawn"))
            if (ScriptObject* action = ActionOf(m, *who.stage))
                Finish(m, action);
    }

    // ---- The Bogeyman ----

    namespace
    {
        enum BogeymansBlow : uint8_t // SHGame.BogeymanActionAttack.m_AttackType
        {
            kPlainBlow, // ahead or to a side
            kSwing,
            kShockWave,
            kHeals,
        };
        ScriptObject* OwnTree(ScriptMachine& m, ScriptObject& state) { return BranchNamed(m, StageOf(m, state), Field<ScriptName>(m, state, u"m_Name")); }
        bool IsOwnTree(ScriptMachine& m, ScriptObject& state, ScriptObject& stage, ScriptObject& branch)
        {
            return &stage == &StageOf(m, state) && Field<ScriptName>(m, branch, u"NodeName") == Field<ScriptName>(m, state, u"m_Name");
        }
        ScriptObject& TreeNode(ScriptMachine& m, ScriptObject& state)
        {
            ScriptObject* const tree = Field<ScriptObject*>(m, state, u"SubTreeNode");
            if (!tree)
                throw ScriptError("a monster's blow without its animations");
            return *tree;
        }

        const char16_t* SideOfPlainBlow(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, ScriptObject& attack) // 82BC5CD0
        {
            Vector way = Towards(m, engine, person, attack);
            Shorten(way);
            way = AsSeen(Field<Rotator>(m, person, u"Rotation"), way);
            way.z = 0.0f;
            Shorten(way);
            const float angle = float(Acos(double(MulAdd(way.y, 0.0f, way.z * 0.0f) + way.x)));
            if (double(angle * 180.0f) * 0x1.45f306dc9c883p-2 < double(Field<float>(m, state, u"UseTurnAttackAngle")))
                return u"Normal";
            return MulAdd(way.x, 0.0f, way.z * 0.0f) + way.y >= 0.0f ? u"NormalLeft" : u"NormalRight";
        }

        // What a note in an animation allows from now on or ends, for the Bogeyman and for blows with a name
        bool HearLeave(ScriptMachine& m, ScriptObject& state, uint8_t info)
        {
            switch (info)
            {
            case kTurnsFrom:
            case kTurnsUntil:
                Flag(m, state, u"CanTurn") = info == kTurnsFrom;
                return false;
            case kShiftsFrom:
            case kShiftsUntil:
                Flag(m, state, u"CanShift") = info == kShiftsFrom;
                return false;
            case kBreaksFrom:
                Flag(m, state, u"CanBreak") = true;
                return true;
            default:
                return false;
            }
        }
    }

    void EnterAttackBogeyman(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BC5B20
    {
        const Whose who = WhoseIs(m, state);
        ScriptObject* const mesh = who ? TitleMesh(m, who.mesh) : nullptr;
        ScriptObject* const attack = mesh ? As(m, ActionOf(m, *who.stage), u"SHGame.BogeymanActionAttack") : nullptr;
        if (!attack)
            return;
        ScriptObject* const tree = Field<ScriptObject*>(m, state, u"SubTreeNode") = OwnTree(m, state);
        if (!tree)
            return;
        for (const char16_t* one : { u"bTransitionFinished", u"CanTurn", u"CanShift", u"CanBreak", u"IsBreakFreeAttack", u"HasIncomingAttackAction" })
            Flag(m, state, one) = false;
        SetRootMotion(m, *who.mesh, 3, 1);
        StopLooking(m, *mesh);
        int32_t& child = Field<int32_t>(m, state, u"SubTreeChildIndex");
        child = -1;
        if (const uint8_t type = Field<uint8_t>(m, *attack, u"m_AttackType"); type <= kHeals)
        {
            constexpr const char16_t* kNames[] = { nullptr, u"Swing", u"ShockWave", u"HealBegin" };
            child = ChildNamed(m, *tree, Named(m, type == kPlainBlow ? SideOfPlainBlow(m, engine, state, *who.person, *attack) : kNames[type]), false);
        }
        if (child == -1)
        {
            Over(m, state) = true;
            return Finish(m, attack, false);
        }
        PlayOnBranch(m, engine, *tree, child, 0.25f, true, true, false);
    }

    void TickAttackBogeyman(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BC5768
    {
        if (Flag(m, state, u"HasIncomingAttackAction") && Flag(m, state, u"CanBreak"))
            Over(m, state) = true;
        ScriptObject* const attack = Doing(m, state, u"SHGame.BogeymanActionAttack");
        if (!attack)
            return;
        const Whose who = WhoseIs(m, state);
        if (!who)
            throw ScriptError("nobody strikes like the Bogeyman");
        ScriptObject& person = *who.person;
        if (const Vector& wish = Field<Vector>(m, person, u"MoveVelocity"); Flag(m, state, u"CanBreak") && std::sqrt(MulAdd(wish.x, wish.x, wish.y * wish.y)) > 0.5f)
            Over(m, state) = true;
        if (Flag(m, state, u"CanTurn"))
        {
            const Rotator& now = Field<Rotator>(m, person, u"Rotation");
            Vector way = Towards(m, engine, person, *attack);
            Shorten(way);
            way = AsSeen(now, way);
            way.z = 0.0f;
            if (Shorten(way) && MulAdd(way.y + way.z, 0.0f, way.x) < 0.99f)
            {
                way = Turned(ToQuaternion(Matrix::FromRotationAndOrigin(now, {})), way);
                Vector to = Between(Ahead(now), way, Field<float>(m, state, u"MoveRotationRate") * seconds);
                Shorten(to);
                TurnTo(m, engine, person, ToRotator(to));
            }
        }
        if (Flag(m, state, u"CanShift"))
            if (Vector to; NearerTo(Field<Vector>(m, person, u"Location"), AimOf(m, engine, *attack), Field<float>(m, state, u"DesiredDistance"), Field<float>(m, state, u"MoveShiftRate") * seconds, to))
                PutActor(m, engine, person, to, false, false);
    }

    void LeaveAttackBogeyman(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BC5E78
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        FinishIfBusy(m, ActionOf(m, *who.stage));
        SetRootMotion(m, *who.mesh, 3, 1);
    }

    void AttackBogeymanHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BC5F28
    {
        if (!IsOwnTree(m, state, stage, branch))
            return;
        if (const int32_t ended = ChildOf(m, branch, node); ended != -1)
        {
            int32_t& child = Field<int32_t>(m, state, u"SubTreeChildIndex");
            child = -1;
            constexpr const char16_t* kHealing[] = { u"HealBegin", u"HealCall", u"HealLoop", u"HealEnd" };
            for (size_t i = 0; i + 1 < std::size(kHealing); i++)
                if (IsCalled(m, branch, ended, kHealing[i]))
                {
                    child = ChildNamed(m, TreeNode(m, state), Named(m, kHealing[i + 1]), false);
                    break;
                }
            if (child != -1)
                return PlayOnBranch(m, engine, TreeNode(m, state), child, 0.25f, true, true, false);
        }
        Over(m, state) = true;
    }

    bool AttackBogeymanTakes(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject* action) // 82BC6070
    {
        if (!action)
            throw ScriptError("the Bogeyman is asked to do nothing");
        if (Is(m, *action, u"SHGame.PawnActionDamage"))
        {
            if (Inside(m, *action, u"m_PawnDamageInfo").Get<int32_t>(u"m_Reaction") >= Field<int32_t>(m, state, u"ReactionBreakThreshold") && !Flag(m, state, u"IsBreakFreeAttack"))
                Over(m, state) = true;
        }
        else if (Is(m, *action, u"SHGame.BogeymanActionAttack"))
            Flag(m, state, u"HasIncomingAttackAction") = true;
        return false;
    }

    void AttackBogeymanHearsNote(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& note) // 82BC6140
    {
        const Whose who = WhoseIs(m, state, u"SHGame.SHPawnBogeymanBase");
        if (!who)
            return;
        ScriptObject* const attack = As(m, ActionOf(m, *who.stage), u"SHGame.BogeymanActionAttack");
        if (Is(m, note, u"SHGame.AnimNotifySHInfo"))
        {
            if (!attack)
                throw ScriptError("the Bogeyman hears of a blow without one");
            AimOf(m, engine, *attack); // which the blow remembers
            if (HearLeave(m, state, Field<uint8_t>(m, note, u"Info")))
                Finish(m, attack);
        }
        else if (attack && Is(m, note, u"SHGame.AnimNotifyAttackInfo"))
            Field<float>(m, state, u"DesiredDistance") = std::fabs(Field<Vector>(m, note, u"RelativeAttackTargetLocation").x - Distance(Towards(m, engine, *who.person, *attack)));
    }

    // ---- Blows with a name ----

    namespace
    {
        // 82BD9168: the attack with a name that somebody is at
        ScriptObject* NamedAttackOf(ScriptMachine& m, ScriptObject& person)
        {
            const ScriptArray& all = Field<ScriptArray>(m, person, u"m_ActiveActions");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* one = As(m, At(all, i), u"SHGame.PawnActionAttackName"); one && Field<int32_t>(m, *one, u"m_Status") == int32_t(ActionStatus::Busy))
                    return one;
            return nullptr;
        }
        ScriptObject& NamesAction(ScriptMachine& m, ScriptObject& state)
        {
            ScriptObject* const action = Field<ScriptObject*>(m, state, u"MyAction");
            if (!action)
                throw ScriptError("a blow with a name without its action");
            return *action;
        }
    }

    void EnterAttackName(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BC86D8
    {
        const Whose who = WhoseIs(m, state);
        ScriptObject* const mesh = who ? TitleMesh(m, who.mesh) : nullptr;
        if (!mesh)
            return;
        ScriptObject* const tree = Field<ScriptObject*>(m, state, u"SubTreeNode") = OwnTree(m, state);
        if (!tree)
            return;
        int32_t& child = Field<int32_t>(m, state, u"SubTreeChildIndex");
        child = -1;
        bool& breaks_free = Flag(m, state, u"IsBreakFreeAttack");
        breaks_free = false;
        Field<ScriptObject*>(m, state, u"MyAction") = ActionOf(m, *who.stage);
        ScriptObject& action = NamesAction(m, state);
        float rate = 1.0f;
        if (Is(m, action, u"SHGame.PawnActionAttackName"))
        {
            child = ChildNamed(m, *tree, Field<ScriptName>(m, action, u"m_AttackName"), false);
            breaks_free = !Field<bool>(m, action, u"m_BreakableByDamage");
            rate = Field<float>(m, action, u"m_AttackPlaybackSpeed");
        }
        if (child == -1)
        {
            Over(m, state) = true;
            return Finish(m, &action, false);
        }
        for (const char16_t* one : { u"HasIncomingAttackAction", u"bTransitionFinished", u"CanShift", u"CanBreak" })
            Flag(m, state, one) = false;
        Flag(m, state, u"CanTurn") = Flag(m, state, u"CanTurnDefault");
        PlayOnBranch(m, engine, *tree, child, 0.25f, true, true, false);
        SetRate(m, *tree, child, rate);
        SetRootMotion(m, *who.mesh, 3, 1);
        StopLooking(m, *mesh);
        ScriptObject* const attack = As(m, &action, u"SHGame.PawnActionAttackStandard");
        if (ScriptObject* target = attack ? As(m, Field<ScriptObject*>(m, *attack, u"m_Target"), u"SHGame.SHPawn") : nullptr)
            Field<float>(m, state, u"DesiredDistance") = (RadiusOf(m, *target, 0.0f) + RadiusOf(m, *who.person, 0.0f)) * 1.05f;
    }

    void TickAttackName(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BC8410
    {
        ScriptObject& action = NamesAction(m, state);
        if ((Flag(m, state, u"HasIncomingAttackAction") && Flag(m, state, u"CanBreak")) || HasFailed(m, action))
            Over(m, state) = true;
        ScriptObject* const attack = As(m, &action, u"SHGame.PawnActionAttackStandard");
        if (!attack)
            return;
        const Whose who = WhoseIs(m, state);
        if (!who)
            throw ScriptError("nobody strikes a blow with a name");
        ScriptObject& person = *who.person;
        const float wanted = Field<float>(m, state, Flag(m, state, u"CanTurn") ? u"MoveRotationRate" : +u"SetRotationRate") * seconds, part = 1.0f - wanted >= 0.0f ? wanted : 1.0f;
        if (part > 0.0f)
        {
            Vector way = Towards(m, engine, person, *attack);
            way.z = 0.0f;
            if (Shorten(way))
            {
                Vector to = Between(Ahead(Field<Rotator>(m, person, u"Rotation")), way, part);
                Shorten(to);
                TurnTo(m, engine, person, ToRotator(to));
            }
        }
        if (Flag(m, state, u"CanShift"))
        {
            const Vector at = Field<Vector>(m, person, u"Location");
            if (Vector to; NearerTo(at, AimOf(m, engine, *attack), Field<float>(m, state, u"DesiredDistance"), Field<float>(m, state, u"MoveShiftRate") * seconds, to))
                MoveActor(m, engine, person, { to.x - at.x, to.y - at.y, to.z - at.z }, Field<Rotator>(m, person, u"Rotation")); // 826BEC40
        }
    }

    void LeaveAttackName(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BC88E0
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        ScriptObject& action = NamesAction(m, state);
        FinishIfBusy(m, &action);
        if (ScriptObject* target = Is(m, action, u"SHGame.MinerActionAttack") ? Field<ScriptObject*>(m, action, u"m_Target") : nullptr)
            StopIgnoring(m, *who.mesh, *target);
        SetRootMotion(m, *who.mesh, 3, 1);
    }

    void AttackNameHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BC89B0
    {
        if (IsOwnTree(m, state, stage, branch) && ChildOf(m, branch, node) == Field<int32_t>(m, state, u"SubTreeChildIndex"))
            Over(m, state) = true;
    }

    bool AttackNameTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action) // 82BC8A38
    {
        if (!action)
            throw ScriptError("somebody with a blow that has a name is asked to do nothing");
        const auto at_it = [&] {
            const Whose who = WhoseIs(m, state);
            if (!who)
                throw ScriptError("nobody strikes a blow with a name");
            return NamedAttackOf(m, *who.person);
        };
        if (Is(m, *action, u"SHGame.PawnActionDamage"))
        {
            if (Inside(m, *action, u"m_PawnDamageInfo").Get<int32_t>(u"m_Reaction") >= Field<int32_t>(m, state, u"ReactionBreakThreshold") && !Flag(m, state, u"IsBreakFreeAttack"))
            {
                Over(m, state) = true;
                return false;
            }
            if (ScriptObject* attack = at_it(); attack && Field<bool>(m, *attack, u"m_ShouldIgnoreDamageAction"))
                Finish(m, action);
            return true;
        }
        if (Is(m, *action, u"SHGame.PawnActionAttack"))
        {
            if (ScriptObject* attack = at_it())
                Over(m, state) = Field<bool>(m, *attack, u"m_BreakableByAttack");
            Flag(m, state, u"HasIncomingAttackAction") = true;
        }
        else if (Is(m, *action, u"SHGame.PawnActionBlindedStart"))
            Over(m, state) = true;
        else if (Is(m, *action, u"SHGame.PawnActionBlocked"))
        {
            Over(m, state) = true;
            for (ScriptObject* one : SequencesBelow(m, TreeNode(m, state), Field<int32_t>(m, state, u"SubTreeChildIndex"))) // function 520
                StopAnimation(m, engine, *one);
            Finish(m, action);
        }
        return false;
    }

    void AttackNameHearsNote(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& note) // 82BC8C48
    {
        const Whose who = WhoseIs(m, state);
        if (!who)
            return;
        if (Is(m, note, u"SHGame.AnimNotifySHInfo"))
            HearLeave(m, state, Field<uint8_t>(m, note, u"Info"));
        else if (Is(m, note, u"SHGame.AnimNotifyAttackInfo"))
            if (ScriptObject* attack = As(m, Field<ScriptObject*>(m, state, u"MyAction"), u"SHGame.PawnActionAttackStandard"))
            {
                float& least = Field<float>(m, state, u"DesiredDistance");
                const float there = std::fabs(Field<Vector>(m, note, u"RelativeAttackTargetLocation").x - Distance(Towards(m, engine, *who.person, *attack)));
                least = least - there >= 0.0f ? least : there;
            }
    }

    // ---- The miner ----

    namespace
    {
        ScriptObject* BlendNamed(ScriptMachine& m, ScriptObject& node, const char16_t* name) // 824E9ED0, 82BD9078
        {
            for (ScriptObject* one : NodesBelow(m, &node))
                if (IsNamed(m, *one, name))
                    return As(m, one, u"Engine.AnimNodeBlend");
            return nullptr;
        }
        // How much of an animation for a quarter or for half of a whole turn a smaller turn needs
        float PartOfTurn(float angle) { return LessMul(float(Cos(double(angle))), 0.5f, 0.5f); }
    }

    void EnterAttackMiner(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BC7F70
    {
        const Whose who = WhoseIs(m, state);
        ScriptObject* const attack = who ? As(m, ActionOf(m, *who.stage), u"SHGame.MinerActionAttack") : nullptr;
        if (!attack)
            return;
        ScriptObject* const tree = Field<ScriptObject*>(m, state, u"SubTreeNode") = OwnTree(m, state);
        if (!tree)
            return;
        constexpr const char16_t* kNames[] = { u"AttackFast", u"AttackSlow", u"AttackRange", u"AttackLandOn" };
        const uint8_t type = Field<uint8_t>(m, *attack, u"m_AttackType");
        const int32_t child = Field<int32_t>(m, state, u"SubTreeChildIndex") = type < std::size(kNames) ? ChildNamed(m, *tree, Named(m, kNames[type]), false) : -1;
        if (child == -1)
        {
            Over(m, state) = true;
            return Finish(m, attack, false);
        }
        Over(m, state) = Flag(m, state, u"IsTurning") = false;
        Field<ScriptObject*>(m, state, u"TurnBlendNode") = nullptr;
        PlayOnBranch(m, engine, *tree, child, 0.25f, true, true, false);
        SetRootMotion(m, *who.mesh, 3, 1);
    }

    void TickAttackMiner(ScriptMachine& m, EngineState& engine, ScriptObject& state, float) // 82BC7B90: if the enemy is not ahead any more, the blow turns with the animations for that
    {
        if (Flag(m, state, u"IsTurning"))
            return;
        const Whose who = WhoseIs(m, state);
        ScriptObject* const attack = who ? As(m, ActionOf(m, *who.stage), u"SHGame.MinerActionAttack") : nullptr;
        if (!attack)
            return;
        Vector way = Towards(m, engine, *who.person, *attack);
        Shorten(way);
        way = AsSeen(Field<Rotator>(m, *who.person, u"Rotation"), way);
        way.z = 0.0f;
        if (!Shorten(way))
            return;
        const float up = way.z * 0.0f, angle = float(Acos(double(MulAdd(way.y, 0.0f, up) + way.x)));
        if (!(double(angle) > double(Field<float>(m, state, u"TurnThreshold")) * kDegree))
            return;
        const float turn = Field<float>(m, state, u"TurnPrediction") * angle;
        const float side = Flag(m, state, u"UpsideDown") ? MulAdd(way.x, 0.0f, up) + way.y : MulSub(way.x, 0.0f, way.y) + up;
        ScriptObject* const tree = Field<ScriptObject*>(m, state, u"SubTreeNode") = OwnTree(m, state);
        if (!tree)
            return;
        ScriptObject* blend = nullptr;
        for (ScriptObject* one : NodesBelowChild(m, *tree, Field<int32_t>(m, state, u"SubTreeChildIndex"), u"Engine.AnimNode")) // function 528
            if (IsNamed(m, *one, u"Turn"))
            {
                blend = As(m, one, u"Engine.AnimNodeBlendPerBone");
                break;
            }
        Field<ScriptObject*>(m, state, u"TurnBlendNode") = blend;
        if (!blend)
            return;
        Flag(m, state, u"IsTurning") = true;
        SetBlendTarget(m, *blend, 1.0f, Field<float>(m, state, u"TurnBlendInTime"));
        ScriptObject* const sides = BlendNamed(m, *blend, u"TurnLeftOrRight");
        if (!sides)
            return;
        PlayAll(m, engine, *sides);
        const bool right = side < 0.0f;
        SetBlendTarget(m, *sides, right ? 1.0f : 0.0f, 0.0f);
        ScriptObject* const sizes = BlendNamed(m, *sides, right ? u"TurnR90Or180" : u"TurnL90Or180");
        if (!sizes)
            return;
        constexpr double kHalf = 0x1.921fb54442d18p+1;
        const bool quarter = double(turn) < kHalf / 2;
        const float part = PartOfTurn(quarter ? turn * 2.0f : float(double(float(double(turn) > kHalf ? kHalf : double(turn)) * 2.0f) - kHalf));
        SetBlendTarget(m, *sizes, quarter ? 0.0f : 1.0f, 0.0f);
        if (ScriptObject* weight = BlendNamed(m, *sizes, quarter ? u"Turn90Weight" : +u"Turn180Weight"))
            SetBlendTarget(m, *weight, part, 0.0f);
    }

    namespace
    {
        // Who was struck is in the way again.
        void LeaveBlow(ScriptMachine& m, ScriptObject& state, const char16_t* cls, uint8_t place, uint8_t turn)
        {
            const Whose who = WhoseIs(m, state, u"Engine.Pawn");
            if (!who)
                return;
            ScriptObject* const action = ActionOf(m, *who.stage);
            FinishIfBusy(m, action);
            if (ScriptObject* target = As(m, action, cls) ? Field<ScriptObject*>(m, *action, u"m_Target") : nullptr)
                StopIgnoring(m, *who.mesh, *target);
            SetRootMotion(m, *who.mesh, place, turn);
        }
    }
    void LeaveAttackMiner(ScriptMachine& m, EngineState&, ScriptObject& state) { LeaveBlow(m, state, u"SHGame.MinerActionAttack", 3, 1); } // 82BC80E8

    void AttackMinerHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BC81C8
    {
        if (!IsOwnTree(m, state, stage, branch))
            return;
        ScriptObject* const blend = Field<ScriptObject*>(m, state, u"TurnBlendNode");
        if (!blend)
        {
            Over(m, state) = true;
            return;
        }
        ScriptObject* const sides = BlendNamed(m, *blend, u"TurnLeftOrRight");
        const std::vector<ScriptObject*> turning = sides ? NodesBelow(m, sides) : std::vector<ScriptObject*>{};
        const ScriptName name = Field<ScriptName>(m, node, u"NodeName");
        if (std::none_of(turning.begin(), turning.end(), [&](ScriptObject* one) { return Field<ScriptName>(m, *one, u"NodeName") == name; }))
            Over(m, state) = true;
        SetBlendTarget(m, *blend, 0.0f, Field<float>(m, state, u"TurnBlendOutTime"));
        Flag(m, state, u"IsTurning") = false;
    }

    namespace
    {
        constexpr int32_t kFallsDown = 3; // PawnDamageInfo.m_Reaction
        bool FallsDown(ScriptMachine& m, ScriptObject& damage) { return Inside(m, damage, u"m_PawnDamageInfo").Get<int32_t>(u"m_Reaction") == kFallsDown; }
    }
    bool AttackMinerTakes(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject* action) // 82BC82A8
    {
        if (!action)
            throw ScriptError("a miner is asked to do nothing");
        if (Is(m, *action, u"SHGame.PawnActionDamage"))
        {
            if (Flag(m, state, u"BreakOnDamage"))
                Over(m, state) = true;
            else if (!FallsDown(m, *action))
            {
                Finish(m, action);
                return true;
            }
        }
        else if (Is(m, *action, u"SHGame.PawnActionCrouch"))
            Over(m, state) = true;
        return false;
    }

    // ---- The flirt ----

    namespace
    {
        enum FlirtsPart : uint8_t // InternalState
        {
            kSprints = 1,
            kFlips,    // over and over, until it is near enough
            kLands,    // with a blow
            kJumpsOver,
            kStrikesBack,
        };
        constexpr float kReach = 150.0f;

        // 82BC6610: how far the first animation of a child takes somebody
        float CoveredBy(ScriptMachine& m, EngineState& engine, ScriptObject& tree, const char16_t* child)
        {
            constexpr float kEndless = 3.4e38f;
            ScriptObject* const node = FirstSequence(m, tree, ChildNamed(m, tree, Named(m, child), false));
            ScriptObject* const sequence = node ? SequenceOf(m, engine, *node) : nullptr;
            if (!sequence)
                return kEndless;
            ScriptObject& mesh = *m.Use(Field<ScriptObject*>(m, *node, u"SkelComponent"));
            const Vector from = RootAt(m, mesh, *sequence, 0.0f).place, to = RootAt(m, mesh, *sequence, Field<float>(m, *sequence, u"SequenceLength")).place;
            return Distance({ to.x - from.x, to.y - from.y, to.z - from.z });
        }

        // In a frame in which the loop of flips comes past one of two moments, a blow or a jump may follow. False if the rest of the frame is left out.
        bool FlipOn(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, ScriptObject& attack, ScriptObject& tree, float distance, float seconds)
        {
            Over(m, state) = true;
            const int32_t child = ChildNamed(m, tree, Named(m, u"AttackFlipLoop"), false);
            ScriptObject* const node = child != -1 ? ShownSequence(m, tree, child) : nullptr;
            ScriptObject* const sequence = node ? Field<ScriptObject*>(m, *node, u"AnimSeq") : nullptr;
            if (!sequence)
                return true;
            ScriptObject* const target = As(m, Field<ScriptObject*>(m, attack, u"m_Target"), u"Engine.Pawn");
            const float room = (target ? RadiusOf(m, *target, kRoom) : kRoom) + RadiusOf(m, person, kRoom);
            const float length = Field<float>(m, *sequence, u"SequenceLength"), half = MulSub(length, 0.5f, 0.2f), whole = length - 0.2f;
            const float feet = ToldAt(m, *node, kNearFeet, -half >= 0.0f ? 0.0f : half), hands = ToldAt(m, *node, kNearHands, -whole >= 0.0f ? 0.0f : whole);
            const float now = Field<float>(m, *node, u"CurrentTime"), next = now + seconds;
            const auto passes = [&](float moment) { return !(now > moment) && (next >= moment || !(next >= now)); };
            const auto near = [&](const char16_t* blow) { return distance - CoveredBy(m, engine, tree, blow) - room < kReach; };
            const auto go_on = [&](const char16_t* to, uint8_t part) { Play(m, engine, tree, to), Field<uint8_t>(m, state, u"InternalState") = part; };
            if (passes(hands))
            {
                if (HasFailed(m, attack) || Flag(m, state, u"bDamageArrived"))
                    return false;
                const uint8_t type = Field<uint8_t>(m, attack, u"AttackType");
                if (near(u"AttackFlipAttackFromFeet"))
                {
                    if (type <= 1)
                        go_on(u"AttackFlipAttackFromFeet", kLands);
                    else if (type <= 3)
                        go_on(u"AttackFlipJumpOver", kJumpsOver);
                }
            }
            else if (passes(feet) && near(u"AttackFlipAttackFromHands"))
                go_on(u"AttackFlipAttackFromHands", kLands);
            Over(m, state) = false;
            return true;
        }
    }

    void EnterAttackFlirt(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BC70A8
    {
        Flag(m, state, u"bTransitionFinished") = true, Flag(m, state, u"bAfterHit") = Flag(m, state, u"bDamageArrived") = false;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject* const attack = who ? As(m, ActionOf(m, *who.stage), u"SHGame.FlirtActionAttack") : nullptr;
        ScriptObject* const tree = attack ? TreeOf(m, state, u"Combat") : nullptr;
        if (!tree)
            return;
        const auto begin = [&](const char16_t* child, bool anew, uint8_t part) {
            if (Play(m, engine, *tree, child, anew))
                Field<uint8_t>(m, state, u"InternalState") = part, Over(m, state) = false;
        };
        switch (Field<uint8_t>(m, *attack, u"AttackType"))
        {
        case 0:
        case 2:
            begin(u"AttackFlipLoop", true, kFlips);
            break;
        case 1:
        case 3:
            begin(u"AttackSprint", false, kSprints);
            break;
        case 4:
            begin(u"AttackFlipBackAttack", false, kStrikesBack);
            break;
        default:
            return Finish(m, attack, false);
        }
        const Vector way = Towards(m, engine, *who.person, *attack);
        const float distance = std::sqrt(MulAdd(way.y, way.y, way.x * way.x));
        if (double(distance) > kTiny)
        {
            const float by = 1.0f / distance;
            Field<Vector>(m, state, u"AttackDirection") = { by * way.x, way.y * by, 0.0f };
        }
        else
            Field<Vector>(m, state, u"AttackDirection") = Ahead(Field<Rotator>(m, *who.person, u"Rotation"));
        SetRootMotion(m, *who.mesh, 3, 1);
    }

    void TickAttackFlirt(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BC67A8
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        ScriptObject& person = *who.person;
        ScriptObject* const attack = As(m, ActionOf(m, *who.stage), u"SHGame.FlirtActionAttack");
        ScriptObject* const tree = attack ? TreeOf(m, state, u"Combat") : nullptr;
        if (!tree)
        {
            Over(m, state) = true;
            return;
        }
        const Vector way = Towards(m, engine, person, *attack);
        Vector& ahead = Field<Vector>(m, state, u"AttackDirection");
        const float distance = std::sqrt(MulAdd(way.x, way.x, way.y * way.y));
        if (double(distance) > kTiny) // it does not turn back to whom it has passed
        {
            const float by = 1.0f / distance;
            const Vector to{ by * way.x, by * way.y, 0.0f };
            if (MulAdd(ahead.x, to.x, MulAdd(ahead.y, to.y, ahead.z * 0.0f)) > 0.0f)
                ahead = to;
        }

        const uint8_t part = Field<uint8_t>(m, state, u"InternalState");
        if (part == kFlips && !FlipOn(m, engine, state, person, *attack, *tree, distance, seconds))
            return;
        if (part == kSprints && Flag(m, state, u"bDamageArrived"))
            Over(m, state) = true;
        if (const float speed = Field<float>(m, state, u"RotationSpeed"); part >= kSprints && part <= kLands && double(speed) > kLittle)
        {
            const auto of = ActorToWorld(m, person).m; // function 408
            const float x = MulAdd(of[0][0], ahead.x, MulAdd(of[0][1], ahead.y, of[0][2] * ahead.z)), y = MulAdd(of[1][0], ahead.x, MulAdd(of[1][1], ahead.y, of[1][2] * ahead.z));
            const float angle = float(Atan2(double(y), double(x))), time = float(double(std::fabs(angle)) / (double(speed) * kDegree));
            Vector to = ahead;
            if (seconds < time)
            {
                const Vector v = FromAngle(seconds / time * angle);
                const auto along = [&](size_t i) { return MulAdd(of[1][i], v.y, MulAdd(of[0][i], v.x, of[2][i] * v.z)); };
                to = { along(0), along(1), along(2) };
            }
            TurnTo(m, engine, person, ToRotator(to));
        }
        if (Flag(m, state, u"bAfterHit"))
        {
            Recover(m, state, seconds);
            SetRate(m, *tree, ShownChild(m, *tree), Field<float>(m, state, u"AfterHitAnimRate"));
        }
    }

    namespace
    {
        // 82BC7718: where somebody comes out who goes around a place at a distance, along everything in the way
        Vector GoAround(ScriptMachine& m, EngineState& engine, ScriptObject& person, const Vector& centre, float radius, const Vector& extent)
        {
            constexpr uint32_t kWays = 8390;
            constexpr int32_t kTries = 8;
            Vector at = Field<Vector>(m, person, u"Location"), ahead;
            for (int32_t i = 0; i < kTries; i++)
            {
                const float x = at.x - centre.x, y = at.y - centre.y, square = x * x + y * y, distance = std::sqrt(square);
                if (distance > radius)
                    break;
                if (i == 0)
                {
                    const float by = 1.0f / distance;
                    ahead = double(distance) > kTiny ? Vector{ by * x, by * y, by * 0.0f } : Ahead({ 0, Field<Rotator>(m, person, u"Rotation").yaw, 0 });
                }
                const float a = MulAdd(ahead.y, ahead.y, MulAdd(ahead.z, ahead.z, ahead.x * ahead.x));
                if (double(std::fabs(a)) < kTiny)
                    break;
                const float b = MulAdd(ahead.z, 0.0f, MulAdd(ahead.y, y, ahead.x * x)) * 2.0f, inner = MulSub(b, b, LessMul(radius, radius, square) * a * 4.0f);
                if (inner < 0.0f)
                    break;
                const float root = std::sqrt(inner), first = (root - b) / (a * 2.0f), second = (-b - root) / (a * 2.0f), far_away = first - second >= 0.0f ? first : second;
                const LineHit hit = WorldLine(m, engine, &person, at, { at.x + ahead.x * far_away, at.y + ahead.y * far_away, at.z + ahead.z * far_away }, extent, kWays);
                const float gone = hit.time * far_away;
                at = { gone * ahead.x + at.x, gone * ahead.y + at.y, at.z + ahead.z * gone };
                if (hit.time >= 1.0f)
                    break;
                const Vector& n = hit.normal;
                const float into = MulAdd(n.x, ahead.x, MulAdd(n.z, ahead.z, n.y * ahead.y));
                const Vector left{ ahead.x - n.x * into, ahead.y - n.y * into, ahead.z - n.z * into };
                const float length = Distance(left);
                if (double(length) < kLittle)
                    ahead = { -ahead.y, -ahead.y, ahead.z }; // to the side, or so it was meant
                else
                {
                    const float by = 1.0f / length;
                    ahead = { left.x * by, left.y * by, left.z * by };
                }
            }
            return at;
        }
    }

    void MoveByAttackFlirt(ScriptMachine& m, EngineState& engine, ScriptObject& state, float) // 82BC6DD0: whoever jumps over somebody does not land on them
    {
        constexpr uint8_t kWalking = 1;
        if (Field<uint8_t>(m, state, u"InternalState") != kJumpsOver)
            return;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who || Field<uint8_t>(m, *who.mesh, u"RootMotionMode") != 3 || Field<uint8_t>(m, *who.person, u"Physics") != kWalking)
            return;
        ScriptObject* const attack = As(m, ActionOf(m, *who.stage), u"SHGame.FlirtActionAttack");
        ScriptObject* const tree = attack ? TreeOf(m, state, u"Combat") : nullptr;
        ScriptObject* const target = tree ? As(m, Field<ScriptObject*>(m, *attack, u"m_Target"), u"Engine.Pawn") : nullptr;
        const int32_t child = target ? ChildNamed(m, *tree, Named(m, u"AttackFlipJumpOver"), false) : -1;
        ScriptObject* const node = child != -1 ? ShownSequence(m, *tree, child) : nullptr;
        ScriptObject* const sequence = node ? Field<ScriptObject*>(m, *node, u"AnimSeq") : nullptr;
        if (!sequence)
            return;
        const float length = Field<float>(m, *sequence, u"SequenceLength"), done = ((double(length) > kTiny ? Field<float>(m, *node, u"CurrentTime") / length : 0.0f) - 0.8f) * 0x1.400002p+2f;
        const float part = -done >= 0.0f ? 0.0f : done; // in the last fifth
        if (!(double(part) > kTiny))
            return;
        ScriptObject* const body = Field<ScriptObject*>(m, *who.person, u"CylinderComponent");
        const float radius = body ? Field<float>(m, *body, u"CollisionRadius") : 10.0f;
        const Vector extent{ radius, radius, body ? Field<float>(m, *body, u"CollisionHeight") * 0.75f : 50.0f }, &at = Field<Vector>(m, *who.person, u"Location");
        const Vector to = GoAround(m, engine, *who.person, Field<Vector>(m, *target, u"Location"), RadiusOf(m, *target, 0.0f) + RadiusOf(m, *who.person, 0.0f), extent);
        Vector& move = Inside(m, *who.mesh, u"RootMotionDelta").Get<Vector>(u"Translation");
        move = { move.x + (to.x - at.x) * part, move.y + (to.y - at.y) * part, move.z + (to.z - at.z) * part };
    }

    void LeaveAttackFlirt(ScriptMachine& m, EngineState&, ScriptObject& state) { LeaveBlow(m, state, u"SHGame.FlirtActionAttack", 2, 0); } // 82BC7320

    void AttackFlirtHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BC7400
    {
        uint8_t& part = Field<uint8_t>(m, state, u"InternalState");
        const auto was = [&](const char16_t* child) { return WasCalled(m, state, stage, branch, node, u"Combat", child); };
        if ((part == kStrikesBack && was(u"AttackFlipBackAttack")) || (part == kLands && (was(u"AttackFlipAttackFromFeet") || was(u"AttackFlipAttackFromHands"))) || (part == kJumpsOver && was(u"AttackFlipJumpOver")))
            Over(m, state) = true;
        else if (part == kSprints && was(u"AttackSprint"))
        {
            Over(m, state) = true;
            if (ScriptObject* action = ActionOf(m, stage); action && HasFailed(m, *action))
                return;
            if (Play(m, engine, branch, u"AttackFlipLoop", true))
                part = kFlips, Over(m, state) = false;
        }
    }

    bool AttackFlirtTakes(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject* action) // 82BC75E0
    {
        if (!action)
            throw ScriptError("a flirt is asked to do nothing");
        if (Is(m, *action, u"SHGame.PawnActionDamage"))
        {
            Flag(m, state, u"bDamageArrived") = true;
            if (FallsDown(m, *action))
                return false;
        }
        else if (!Is(m, *action, u"SHGame.PawnActionHit"))
            return false;
        else if (const Whose who = WhoseIs(m, state); who && Field<bool>(m, *who.person, u"bAfterHitInAttack"))
            SlowDown(m, state, *who.person);
        Finish(m, action);
        return true;
    }
}
