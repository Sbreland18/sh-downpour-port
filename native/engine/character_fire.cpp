// SHGame.AnimStateFire: a character that aims, shoots, and loads its weapon again.
#include "character_parts.h"

#include "animation_nodes.h"
#include "animation_stages.h"
#include "animations.h"
#include "character_states.h"
#include "scalar_math.h"

#include <cmath>

namespace Native::Persons
{
    using namespace Steps;
    namespace
    {
        enum Phase : uint8_t // ShotStatus and ReloadStatus
        {
            kNotYet,
            kGoesOn,
            kDone,
            kLoads, // only of ReloadStatus: the animation of that has begun
        };
        constexpr uint8_t kShot = 0; // SHGame.PawnActionAttackStandard.m_Type
        constexpr float kFades = 0.3f;

        uint8_t& ShotOf(ScriptMachine& m, ScriptObject& state) { return Field<uint8_t>(m, state, u"ShotStatus"); }
        uint8_t& ReloadOf(ScriptMachine& m, ScriptObject& state) { return Field<uint8_t>(m, state, u"ReloadStatus"); }
        bool& Flag(ScriptMachine& m, ScriptObject& state, const char16_t* name) { return Field<bool>(m, state, name); }
        ScriptObject& StageOf(ScriptMachine& m, ScriptObject& state)
        {
            ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
            if (!stage)
                throw ScriptError("somebody shoots without a stage for it");
            return *stage;
        }
        ScriptObject* MeshOf(ScriptMachine& m, ScriptObject& state) { return As(m, Field<ScriptObject*>(m, StageOf(m, state), u"SkelComponent"), u"OurGameAnim.AnimSkelMeshComponent"); }
        ScriptObject* TreeOf(ScriptMachine& m, ScriptObject& state) { return BranchNamed(m, StageOf(m, state), Named(m, u"Fire")); }

        // What the stage does, if that is a shot
        ScriptObject* ShotNow(ScriptMachine& m, ScriptObject& state)
        {
            ScriptObject* const attack = As(m, ActionOf(m, StageOf(m, state)), u"SHGame.PawnActionAttackStandard");
            return attack && Field<uint8_t>(m, *attack, u"m_Type") == kShot ? attack : nullptr;
        }
        void FinishNow(ScriptMachine& m, ScriptObject& state)
        {
            if (ScriptObject* action = ActionOf(m, StageOf(m, state)); action && !IsOver(m, *action))
                Finish(m, action);
        }

        bool IsNoPlayers(ScriptMachine& m, ScriptObject& state) // 82BD4BD0
        {
            ScriptObject* const mesh = MeshOf(m, state);
            ScriptObject* const person = mesh ? As(m, Field<ScriptObject*>(m, *mesh, u"Owner"), u"Engine.Pawn") : nullptr;
            return person && !As(m, Field<ScriptObject*>(m, *person, u"Controller"), u"Engine.PlayerController");
        }

        ScriptObject* BlindFire(ScriptMachine& m) { return ClassObject(m, m.Program().Find(u"SHGame.LocomotionStyleBlindFire")); }
        bool IsBlindFire(ScriptMachine& m, ScriptObject* style) { return style && Is(m, *m.DefaultObject(style), u"SHGame.LocomotionStyleBlindFire"); }

        float AimsNow(ScriptMachine& m, ScriptObject& mesh) // 82BB2B60: how much of its pose is from aiming
        {
            ScriptObject* const branch = AnyBranchNamed(m, mesh, Named(m, u"Aim"));
            if (!branch)
                return 0.0f;
            const Children all(m, *branch);
            if (all.Count() < 1)
                throw ScriptError("a branch for aiming without anything in it");
            return all.Weight(0);
        }

        Vector WayToAim(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* person) // 82BD5A00
        {
            ScriptObject* const attack = person ? As(m, ActionOf(m, StageOf(m, state)), u"SHGame.PawnActionAttackStandard") : nullptr;
            if (!attack)
                return { 1.0f, 0.0f, 0.0f };
            const Vector to = AimOf(m, engine, *attack), &at = Field<Vector>(m, *person, u"Location"), way{ to.x - at.x, to.y - at.y, to.z - at.z };
            const float squared = MulAdd(way.y, way.y, MulAdd(way.z, way.z, way.x * way.x));
            if (squared == 1.0f)
                return way;
            if (squared < 0x1.5798eep-27f)
                return {};
            const float scale = float(1.0 / std::sqrt(double(squared)));
            return { scale * way.x, scale * way.y, scale * way.z };
        }

        void FreeRightHand(ScriptMachine& m, ScriptObject& mesh) // 82BD4AC8
        {
            const ScriptName hand = Named(m, u"RightHandIK");
            EachControl(m, mesh, [&](ScriptObject& control, ScriptName) {
                if (Field<ScriptName>(m, control, u"ControlName") == hand)
                    SetControl(m, control, false);
            });
        }

        void Restyle(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& mesh, ScriptObject* style) // which is forbidden otherwise
        {
            Flag(m, state, u"bAllowLocomotionStyleChange") = true;
            SetStyle(m, engine, mesh, style);
            Flag(m, state, u"bAllowLocomotionStyleChange") = false;
        }

        void WalkAsBefore(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD5C50
        {
            ScriptObject*& before = Field<ScriptObject*>(m, state, u"OrigLocomotionStyle");
            ScriptObject* const mesh = before ? TitleMesh(m, MeshOf(m, state)) : nullptr;
            if (!mesh)
                return;
            Flag(m, state, u"bAllowLocomotionStyleChange") = true;
            SetStyle(m, engine, *mesh, before);
            before = nullptr;
            Flag(m, state, u"bAllowLeftHandIKChange") = true;
            SetLeftHand(m, *mesh, true, false);
            FreeRightHand(m, *mesh);
        }

        bool Shoot(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD5B38: false if there is no animation for it
        {
            ScriptObject* const tree = TreeOf(m, state);
            if (!tree)
                return false;
            ScriptObject* const mesh = TitleMesh(m, MeshOf(m, state));
            if (!mesh)
                throw ScriptError("somebody shoots without a body");
            ScriptObject* const style = Field<ScriptObject*>(m, state, u"LocomotionStyleWhenFire") = Field<ScriptObject*>(m, *mesh, u"LocomotionStyle");
            const int32_t child = IsNoPlayers(m, state) ? 0 : ChildNamed(m, *tree, Named(m, IsBlindFire(m, style) ? u"BlindFire" : u"Fire"), false);
            PlayOnBranch(m, engine, *tree, child, 0.0f, true, false, true);
            if (ScriptObject* attack = As(m, ActionOf(m, StageOf(m, state)), u"SHGame.PawnActionAttackStandard"))
                Field<bool>(m, *attack, u"m_IsBeingProcessed") = true;
            return true;
        }

        bool Load(ScriptMachine& m, EngineState& engine, ScriptObject& state) // false if there is no branch for it
        {
            ScriptObject* const tree = TreeOf(m, state);
            if (!tree)
                return false;
            PlayChild(m, engine, *tree, u"Reload", 0.2f, false);
            ReloadOf(m, state) = kLoads;
            return true;
        }

        void KeepWay(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person) // where the player aims, as the body sees it
        {
            const Matrix body = Matrix::FromRotationAndOrigin(Field<Rotator>(m, person, u"Rotation"), {});
            const Vector way = WayToAim(m, engine, state, &person);
            const auto along = [&](int row) { return MulAdd(way.z, body.m[row][2], MulAdd(way.x, body.m[row][0], way.y * body.m[row][1])); };
            Field<Vector>(m, state, u"LocalAimDirection") = { along(0), along(1), along(2) };
        }
    }

    void EnterFire(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD5168
    {
        Flag(m, state, u"bAttackFinished") = Flag(m, state, u"bAllowLocomotionStyleChange") = Flag(m, state, u"bAllowLeftHandIKChange") = true;
        Flag(m, state, u"bUseLocalAimDirection") = Flag(m, state, u"bReloadAvailable") = false;
        Field<ScriptObject*>(m, state, u"OrigLocomotionStyle") = Field<ScriptObject*>(m, state, u"LocomotionStyleWhenFire") = nullptr;
        ShotOf(m, state) = ReloadOf(m, state) = kNotYet;
        ScriptObject* const attack = ShotNow(m, state);
        if (!attack || IsOver(m, *attack))
            return;
        if (IsNoPlayers(m, state))
        {
            if (!Shoot(m, engine, state))
                return;
            ShotOf(m, state) = kGoesOn;
        }
        bool loads = false;
        if (ScriptObject* tree = TreeOf(m, state))
            if (const int32_t child = ChildNamed(m, *tree, Named(m, u"Reload"), false); child != -1)
                if (ScriptObject* node = FirstSequence(m, *tree, child))
                {
                    if (!Field<ScriptObject*>(m, *node, u"AnimSeq"))
                        SetSequence(m, engine, *node, Field<ScriptName>(m, *node, u"AnimSeqName")); // function 320
                    loads = Field<ScriptObject*>(m, *node, u"AnimSeq");
                }
        Flag(m, state, u"bReloadAvailable") = loads;
        if (ScriptObject* mesh = TitleMesh(m, MeshOf(m, state)))
            StopLooking(m, *mesh);
        Flag(m, state, u"bAttackFinished") = false;
    }

    void TickFire(ScriptMachine& m, EngineState& engine, ScriptObject& state, float) // 82BD4CC8
    {
        if (IsNoPlayers(m, state) || !ShotNow(m, state))
            return;
        const Whose who = WhoseIs(m, state);
        ScriptObject* const mesh = who ? TitleMesh(m, who.mesh) : nullptr;
        ScriptObject* style = mesh ? StyleOf(m, *mesh) : nullptr;
        if (!style)
            return;
        ScriptObject &person = *who.person, &stage = *who.stage;
        const auto aims = [&] { return Field<bool>(m, *mesh, u"bIsAiming"); };
        const auto look = [&] {
            if (!Field<bool>(m, *style, u"bIsStrafing"))
                Field<Vector>(m, person, u"AimDirection") = WayToAim(m, engine, state, &person);
        };
        ScriptObject*& before = Field<ScriptObject*>(m, state, u"OrigLocomotionStyle");

        if (const uint8_t loads = ReloadOf(m, state); loads != kNotYet)
        {
            if (loads == kLoads)
                return;
            if (loads == kDone && !LastBranch(m, stage)) // the shot is not to be seen any more
            {
                ReloadOf(m, state) = kGoesOn;
                bool at_once = true;
                if (before)
                {
                    Restyle(m, engine, state, *mesh, before);
                    style = m.DefaultObject(before);
                    at_once = Field<bool>(m, *style, u"bFireWeaponAiming");
                }
                if (at_once)
                    Load(m, engine, state);
            }
            if (!aims() && double(AimsNow(m, *mesh)) < 0x1.5798ee2308c3ap-27 && ReloadOf(m, state) != kLoads) // the weapon is down
            {
                Load(m, engine, state);
                return;
            }
            return look();
        }

        uint8_t& shot = ShotOf(m, state);
        if (!aims() && !Field<bool>(m, *style, u"bFireWeaponAiming") && shot == kNotYet)
        {
            before = Field<ScriptObject*>(m, *mesh, u"LocomotionStyle");
            Restyle(m, engine, state, *mesh, BlindFire(m));
            style = StyleOf(m, *mesh);
            if (!style)
                throw ScriptError("somebody shoots without a way of walking");
            Flag(m, state, u"bAllowLeftHandIKChange") = true;
            SetLeftHand(m, *mesh, false, false);
            Flag(m, state, u"bAllowLeftHandIKChange") = false;
            Flag(m, state, u"bUseLocalAimDirection") = true;
            KeepWay(m, engine, state, person);
        }
        if (aims())
        {
            look();
            if (shot == kNotYet && !(double(AimsNow(m, *mesh)) < 0x1.ffffffaa19c47p-1))
            {
                if (!Shoot(m, engine, state))
                    Flag(m, state, u"bAttackFinished") = true;
                shot = kGoesOn;
            }
        }
        if (shot != kNotYet)
            if (ScriptObject* action = ActionOf(m, stage); action && IsOver(m, *action) && !LastBranch(m, stage))
                Flag(m, state, u"bAttackFinished") = true;
    }

    void LeaveFire(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD5308
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        ScriptObject* const mesh = TitleMesh(m, who.mesh);
        FinishNow(m, state);
        if (ShotNow(m, state))
            WalkAsBefore(m, engine, state);
        if (!mesh)
            throw ScriptError("somebody who shot has no body");
        LetLook(m, *mesh, false);
        Field<ScriptObject*>(m, state, u"OrigLocomotionStyle") = Field<ScriptObject*>(m, state, u"LocomotionStyleWhenFire") = nullptr;
    }

    void FireHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BD5708
    {
        if (&stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode") || !(Field<ScriptName>(m, branch, u"NodeName") == Named(m, u"Fire")))
            return;
        const bool loaded = LinkTo(m, branch, node) == Named(m, u"Reload");
        if (loaded)
            FinishNow(m, state);
        else
            ShotOf(m, state) = kDone;
        if (loaded || IsNoPlayers(m, state))
        {
            FadeStage(m, stage, kFades);
            Flag(m, state, u"bAttackFinished") = true;
            return;
        }
        ScriptObject* const style = Field<ScriptObject*>(m, state, u"LocomotionStyleWhenFire");
        if (Flag(m, state, u"bReloadAvailable") && (!style || IsBlindFire(m, style)))
        {
            FadeStage(m, stage, kFades);
            ReloadOf(m, state) = kDone;
            return;
        }
        FinishNow(m, state);
        WalkAsBefore(m, engine, state);
        FadeStage(m, stage, kFades);
    }

    bool FireTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action) // 82BD5458
    {
        if (!action)
            throw ScriptError("somebody who shoots is asked to do nothing");
        const auto is = [&](const char16_t* cls) { return Is(m, *action, cls); };
        ScriptObject& stage = StageOf(m, state);
        if (is(u"SHGame.PawnActionAttack")) // another shot
        {
            if (!is(u"SHGame.PawnActionAttackStandard") || Field<uint8_t>(m, *action, u"m_Type") != kShot || IsOver(m, *action))
            {
                Finish(m, action, false);
                return true;
            }
            Finish(m, ActionOf(m, stage));
            Begin(m, stage, *action);
            ShotOf(m, state) = kNotYet;
            Flag(m, state, u"bUseLocalAimDirection") = true;
            ScriptObject* const mesh = MeshOf(m, state);
            ScriptObject* const person = mesh ? As(m, Field<ScriptObject*>(m, *mesh, u"Owner"), u"Engine.Pawn") : nullptr;
            if (!person)
                throw ScriptError("nobody shoots once more");
            const Matrix body = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *person, u"Rotation"), {});
            const Vector way = WayToAim(m, engine, state, person);
            Field<Vector>(m, state, u"LocalAimDirection") = { MulAdd(way.z, body.m[0][2], MulAdd(way.x, body.m[0][0], way.y * body.m[0][1])), MulAdd(way.x, body.m[1][0], MulAdd(way.y, body.m[1][1], way.z * body.m[1][2])),
                                                              MulAdd(way.z, body.m[2][2], MulAdd(way.x, body.m[2][0], way.y * body.m[2][1])) };
            return true;
        }
        if (is(u"SHGame.PawnActionSetLocomotionStyle"))
        {
            ScriptObject* const wanted = Field<ScriptObject*>(m, state, u"OrigLocomotionStyle") = Field<ScriptObject*>(m, *action, u"Style");
            if (ScriptObject* mesh = TitleMesh(m, MeshOf(m, state)))
            {
                SetStyle(m, engine, *mesh, wanted);
                if (Field<ScriptObject*>(m, *mesh, u"LocomotionStyle") == wanted)
                    FreeRightHand(m, *mesh);
            }
            Finish(m, action);
            return true;
        }
        if (is(u"SHGame.PawnActionStartCloseCombat") || is(u"SHGame.PawnActionDamage"))
            Flag(m, state, u"bAttackFinished") = true;
        return false;
    }

    uint32_t FireForbids(ScriptMachine& m, ScriptObject& state) // 82BD59A8
    {
        const bool shoots = ShotOf(m, state) == kGoesOn;
        return 4160 | (!Flag(m, state, u"bAllowLocomotionStyleChange") || shoots ? 8 : 0) | (!Flag(m, state, u"bAllowLeftHandIKChange") || shoots ? 512 : 0) | (Flag(m, state, u"bAttackFinished") ? 0 : 2048);
    }

    bool FireMayBegin(ScriptMachine& m, ScriptObject& action) // 82BD5418
    {
        return Is(m, action, u"SHGame.PawnActionAttackStandard") && Field<uint8_t>(m, action, u"m_Type") == kShot;
    }
}
