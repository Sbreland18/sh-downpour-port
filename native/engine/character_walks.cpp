// SHGame.AnimStateLocomotion: how somebody who is not the player stands, turns and walks, as their mind wants it (82BD6E98 to 82BD7C90).
#include "character_parts.h"

#include "animation_nodes.h"
#include "animation_stages.h"
#include "animations.h"
#include "aims.h"
#include "player_turn.h"
#include "poses.h"
#include "scalar_math.h"
#include "walks.h"

#include <cmath>

namespace Native::Persons
{
    using namespace Steps;
    namespace
    {
        enum Walk : uint8_t { kNothing, kStands, kTurns, kWalks }; // LocomotionState
        constexpr uint32_t kTurning = 30; // what a person is doing (SetPawnState)
        constexpr float kStep = 0.2f;
        constexpr double kOverPi = 0x1.45f306dc9c883p-2, kDegree = 0x1.1df46a2529d39p-6;

        bool& Flag(ScriptMachine& m, ScriptObject& state, const char16_t* name) { return Field<bool>(m, state, name); }
        uint8_t& Now(ScriptMachine& m, ScriptObject& state) { return Field<uint8_t>(m, state, u"LocomotionState"); }

        bool Shorten(Vector& v) // 82343A08: to a length of 1
        {
            const float square = MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y));
            if (!(square > 1.0e-8f))
                return false;
            const float by = float(1.0 / std::sqrt(double(square)));
            v = { v.x * by, v.y * by, v.z * by };
            return true;
        }
        Vector AsSeen(ScriptMachine& m, ScriptObject& person, const Vector& way) // by the person, on the ground. Not of any length
        {
            const Quaternion turn = ToQuaternion(Matrix::FromRotationAndOrigin(Field<Rotator>(m, person, u"Rotation"), {})); // 8234FF90
            Vector seen = Turned({ -turn.x, -turn.y, -turn.z, turn.w }, way);
            seen.z = 0.0f;
            return seen;
        }
        Vector ToTarget(ScriptMachine& m, const EngineState& engine, ScriptObject& person, ScriptObject& attack)
        {
            if (!Field<ScriptObject*>(m, attack, u"m_Target"))
                return Ahead(Field<Rotator>(m, person, u"Rotation"));
            const Vector at = AimOf(m, engine, attack), from = Field<Vector>(m, person, u"Location");
            return { at.x - from.x, at.y - from.y, at.z - from.z };
        }
        ScriptObject& Tree(ScriptMachine& m, ScriptObject& state)
        {
            ScriptObject* const tree = Field<ScriptObject*>(m, state, u"LocomotionTreeNode");
            return tree ? *tree : throw ScriptError("somebody walks without animations for it");
        }
        bool Play(ScriptMachine& m, EngineState& engine, ScriptObject& state, const char16_t* name, bool plays) // function 472 of a branch, 82A9E4A8
        {
            ScriptObject& tree = Tree(m, state);
            const int32_t child = ChildNamed(m, tree, Named(m, name), false);
            if (child != -1)
                PlayOnBranch(m, engine, tree, child, kStep, plays, false, false);
            return child != -1;
        }

        void Choose(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person) // 82BD7168: turning, walking or standing
        {
            if (Flag(m, state, u"HasInputLook"))
                if (Vector seen = AsSeen(m, person, Field<Vector>(m, state, u"InputLook")); Shorten(seen))
                    if (!(seen.x > float(Cos(double(float(double(Field<float>(m, state, u"StopTurnAngle")) * kDegree))))))
                    {
                        if (Now(m, state) == kTurns)
                            return;
                        if (Play(m, engine, state, u"Turn", true))
                        {
                            Now(m, state) = kTurns, Flag(m, state, u"CanChangeState") = false;
                            return SetPawnState(m, person, kTurning, true, nullptr);
                        }
                    }
            if (Flag(m, state, u"HasInputMove"))
            {
                if (Now(m, state) == kWalks)
                    return;
                if (Play(m, engine, state, u"Move", false))
                {
                    Now(m, state) = kWalks;
                    return SetPawnState(m, person, kTurning, false, nullptr);
                }
            }
            if (Now(m, state) == kStands || !Play(m, engine, state, u"Idle", true))
                return;
            const float part = float(m.random.Next()) * 0x1.0002p-15f; // not everybody alike
            ScriptObject& tree = Tree(m, state);
            GoToPart(m, engine, tree, ChildNamed(m, tree, Named(m, u"Idle"), false), part, false);
            Now(m, state) = kStands;
            SetPawnState(m, person, kTurning, false, nullptr);
        }
    }

    void EnterLocomotion(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BD6FE8
    {
        const Whose who = WhoseIs(m, state);
        ScriptObject* const body = who ? TitleMesh(m, who.mesh) : nullptr;
        if (!body)
            return;
        for (const uint32_t which : { 19u, 20u, 21u, 22u })
            SetPawnState(m, *who.person, which, false, nullptr);
        SetPawnState(m, *who.person, Field<uint8_t>(m, state, u"PawnState"), true, nullptr);
        if (ScriptObject* const action = ActionOf(m, *who.stage))
            Finish(m, action);
        Field<ScriptObject*>(m, state, u"LocomotionTreeNode") = BranchNamed(m, *who.stage, Field<ScriptName>(m, state, u"m_Name"));
        Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = 3, Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 1; // the person goes where the root bone does
        LetLook(m, *body, false);
        Now(m, state) = kNothing, Field<ScriptObject*>(m, state, u"AttackAction") = nullptr;
        Flag(m, state, u"CanChangeState") = Flag(m, state, u"ShouldClearPawnState") = true;
    }

    void TickLocomotion(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BD6F50, 82BD7438
    {
        const Whose who = WhoseIs(m, state);
        if (!who)
            return;
        ScriptObject& person = *who.person;
        Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = 3, Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 1;

        const Vector move = Field<Vector>(m, state, u"InputMove") = Field<Vector>(m, person, u"InputMove");
        Flag(m, state, u"HasInputMove") = float(std::sqrt(double(MulAdd(move.z, move.z, MulAdd(move.x, move.x, move.y * move.y))))) > Field<float>(m, state, u"MoveThreshold");
        ScriptObject* const attack = Field<ScriptObject*>(m, state, u"AttackAction");
        Vector& look = Field<Vector>(m, state, u"InputLook");
        look = attack ? ToTarget(m, engine, person, *attack) : Field<Vector>(m, person, Field<uint8_t>(m, state, u"TurnTargetType") ? u"MoveVelocity" : u"LookDirection");
        Flag(m, state, u"HasInputLook") = Shorten(look);

        if (Now(m, state) != kTurns || Flag(m, state, u"CanChangeState"))
            Choose(m, engine, state, person);
        if (!Flag(m, state, u"HasInputLook"))
            return;
        const float whole = Field<float>(m, state, Now(m, state) == kWalks ? u"MoveRotationRate" : u"SetRotationRate") * seconds, part = 1.0f - whole >= 0.0f ? whole : 1.0f;
        const Vector now = Ahead(Field<Rotator>(m, person, u"Rotation"));
        Vector way{ now.x * (1.0f - part) + part * look.x, now.y * (1.0f - part) + look.y * part, 0.0f };
        Shorten(way);
        TurnTo(m, engine, person, ToRotator(way));
    }

    void LeaveLocomotion(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BD76C8
    {
        const Whose who = WhoseIs(m, state, u"Engine.Actor");
        if (!who.mesh)
            return;
        Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = 3, Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 1;
        ScriptObject* const person = As(m, Field<ScriptObject*>(m, *who.mesh, u"Owner"), u"SHGame.SHPawn");
        if (!person)
            throw ScriptError("nobody stops walking");
        if (Flag(m, state, u"ShouldClearPawnState"))
            SetPawnState(m, *person, Field<uint8_t>(m, state, u"PawnState"), false, nullptr);
        SetPawnState(m, *person, kTurning, false, nullptr);
        Field<ScriptObject*>(m, state, u"AttackAction") = nullptr;
    }

    void LocomotionHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject&) // 82BD7780
    {
        if (&stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode") || &branch != Field<ScriptObject*>(m, state, u"LocomotionTreeNode"))
            return;
        if (ShownChild(m, branch) == ChildNamed(m, branch, Named(m, u"Turn"), false))
            Now(m, state) = kNothing, Flag(m, state, u"CanChangeState") = true;
    }

    void LocomotionHearsNote(ScriptMachine& m, ScriptObject& state) // 82BD7C00
    {
        if (WhoseIs(m, state))
            Flag(m, state, u"CanChangeState") = true;
    }

    WalkerSays LocomotionAnswers(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action) // the beginning of 82BD7840
    {
        bool& clears = Flag(m, state, u"ShouldClearPawnState");
        clears = true;
        if (!action)
            throw ScriptError("somebody who walks is asked to do nothing");
        if (Is(m, *action, u"SHGame.PawnActionDamage"))
        {
            if (Inside(m, *action, u"m_PawnDamageInfo").Get<int32_t>(u"m_Reaction") < Field<int32_t>(m, state, u"ReactionBreakThreshold"))
                return WalkerSays::No;
            clears = false;
            return WalkerSays::Ask;
        }
        for (const char16_t* const one : { u"SHGame.PawnActionPlayGesture", u"SHGame.PawnActionDodge", u"SHGame.PawnActionAttackSpecial" })
            if (Is(m, *action, one))
                clears = false;
        if (Is(m, *action, u"SHGame.PawnActionAttackStandard"))
        {
            ScriptObject*& before = Field<ScriptObject*>(m, state, u"AttackAction");
            if (before && before != action)
                Finish(m, before), before = nullptr;
            const bool any = Is(m, *action, u"SHGame.BogeymanActionAttack") && Field<uint8_t>(m, *action, u"m_AttackType") == 0;
            const float most = any ? 180.0f : Field<float>(m, state, u"StopTurnAngle");
            ScriptObject* const person = WhoseIs(m, state).person;
            if (!person)
                throw ScriptError("nobody attacks");
            Vector way = ToTarget(m, engine, *person, *action);
            Shorten(way);
            Vector seen = AsSeen(m, *person, way);
            Shorten(seen);
            const float ahead = MulAdd(seen.z + seen.y, 0.0f, seen.x);
            if (!(double(float(Acos(double(ahead))) * 180.0f) * kOverPi <= double(most)))
            {
                before = action; // they turn to their target first
                return WalkerSays::Later;
            }
            clears = false;
        }
        if (Is(m, *action, u"SHGame.PawnActionBlocked"))
            Finish(m, action);
        return WalkerSays::Ask;
    }
}
