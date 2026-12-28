// Two persons who hold each other: SHGame.AnimStateCloseCombat. Both play the same animations, those of the one who attacks. The state of the
// player leads both of them; the attacker's own state only waits. The player shakes the other one off, or does not, as the title counts
// (PawnActionSetProgress, PawnActionStopCloseCombat).

#include "character_parts.h"

#include "animation_nodes.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "animations.h"
#include "character_states.h"
#include "player_camera.h"
#include "ragdolls.h"
#include "sequences.h"
#include "teleport.h"

#include <algorithm>
#include <initializer_list>
#include <vector>

namespace Native::Persons
{
    using namespace Steps;

    namespace
    {
        enum Phase : uint8_t // InternalState
        {
            kNone,
            kGrabs,
            kHolds, // the first animation is over
            kPushes, // the player does something against it
            kEnds,
        };
        constexpr uint8_t kWalking = 1;

        uint8_t& PhaseOf(ScriptMachine& m, ScriptObject& state) { return Field<uint8_t>(m, state, u"InternalState"); }
        bool& Over(ScriptMachine& m, ScriptObject& state) { return Field<bool>(m, state, u"bTransitionFinished"); }
        bool Attacks(ScriptMachine& m, ScriptObject& state) { return Field<bool>(m, state, u"bIsAttacker"); }
        ScriptObject*& OtherOf(ScriptMachine& m, ScriptObject& state) { return Field<ScriptObject*>(m, state, u"OtherPawn"); }
        ScriptObject* MeshOf(ScriptMachine& m, ScriptObject& person) { return As(m, Field<ScriptObject*>(m, person, u"Mesh"), u"OurGameAnim.AnimSkelMeshComponent"); }
        ScriptObject& NeededMesh(ScriptMachine& m, ScriptObject* person)
        {
            ScriptObject* const mesh = person ? MeshOf(m, *person) : nullptr;
            if (!mesh)
                throw ScriptError("a fight with nobody");
            return *mesh;
        }
        void FinishActive(ScriptMachine& m, ScriptObject& stage) { Finish(m, ActionOf(m, stage)); }

        // Both branches with these animations: the person's own and the other one's; either may be missing.
        struct Both
        {
            ScriptObject *own = nullptr, *other = nullptr;
        };
        Both BranchesOf(ScriptMachine& m, ScriptObject& stage, ScriptObject* other)
        {
            const ScriptName name = Named(m, u"CloseCombat");
            ScriptObject* const mesh = other ? MeshOf(m, *other) : nullptr;
            return { BranchNamed(m, stage, name), mesh ? AnyBranchNamed(m, *mesh, name) : nullptr };
        }
        void NeedBoth(const Both& all)
        {
            if (!all.own || !all.other)
                throw ScriptError("a fight without animations for it");
        }

        // How the animations of a list below a child go on
        void ChoosePhase(ScriptMachine& m, EngineState& engine, ScriptObject& branch, int32_t child, int32_t to, bool anew)
        {
            if (ScriptObject* list = FirstBelow(m, branch, child, u"Engine.AnimNodeBlendList"); list && (anew || Field<int32_t>(m, *list, u"ActiveChildIndex") != to))
                ChooseChild(m, engine, *list, to, kPlainStep);
        }
        int32_t PlayFromStart(ScriptMachine& m, EngineState& engine, ScriptObject& branch, int32_t child)
        {
            PlayOnBranch(m, engine, branch, child, kPlainStep, true, true, false);
            SetRate(m, branch, child, 1.0f);
            return child;
        }

        // 82BCC2F0: a child of one branch takes the animations of the same child of the other
        void TakeAnimations(ScriptMachine& m, const EngineState& state, const Both& all, const char16_t* child)
        {
            const std::vector<ScriptObject*> theirs = SequencesBelow(m, *all.other, ChildNamed(m, *all.other, Named(m, child), false)), own = SequencesBelow(m, *all.own, ChildNamed(m, *all.own, Named(m, child), false));
            for (size_t i = 0; i < std::min(theirs.size(), own.size()); i++)
                SetSequence(m, state, *own[i], Field<ScriptName>(m, *theirs[i], u"AnimSeqName"));
        }

        // 82BADF60, 82BADFE8: one mesh has its frame together with another
        void TickTogether(ScriptMachine& m, ScriptObject& mesh, ScriptObject& other, bool on)
        {
            ScriptArray& all = Field<ScriptArray>(m, mesh, u"MeshesToTick");
            bool there = false;
            for (int32_t i = all.count; i-- > 0;)
                if (At(all, i) == &other)
                {
                    there = true;
                    if (!on)
                        RemoveFromArray(ElementOf(m, mesh, u"MeshesToTick"), all, i, 1);
                }
            if (there == on)
                return;
            if (on)
                Append(m, mesh, u"MeshesToTick", &other);
            Field<bool>(m, other, u"bStopAnimate") = on;
            if (TitleMesh(m, &other))
                Field<bool>(m, other, u"bTickedFromOtherMeshComp") = on;
        }

        // 82BCC460: the camera of a fight, and how it looked before
        Rotator LeadCamera(ScriptMachine& m, EngineState& engine, ScriptObject& person, ScriptObject* cls)
        {
            ScriptObject* const camera = CameraOf(m, person);
            ScriptObject* const mode = camera ? ModeOf(m, *camera, cls) : nullptr;
            if (!mode)
                return {};
            if (!Is(m, *mode, u"SHGame.CameraModeContest"))
                throw NotWritten("a fight that is seen in an unusual way");
            if (!Field<bool>(m, *mode, u"bEnableContestCamera"))
                return {};
            ScriptObject* const active = ActiveMode(m, *camera);
            const Rotator before = active ? Field<Rotator>(m, *active, u"Rotation") : Rotator{};
            SetMode(m, engine, *camera, cls, 0.0f);
            return before;
        }
        // 82BCC540
        void CameraGoesBack(ScriptMachine& m, EngineState& engine, ScriptObject& person, const Rotator& before)
        {
            ScriptObject* const camera = CameraOf(m, person);
            if (!camera || !As(m, ActiveMode(m, *camera), u"SHGame.CameraModeContest"))
                return;
            if (ScriptObject* usual = Field<ScriptObject*>(m, *camera, u"PreviousCameraMode")) // function 932
                if (ScriptObject* mode = SetMode(m, engine, *camera, Field<ScriptObject*>(m, *usual, u"Class"), 0.3f))
                    TurnMode(m, *mode, before);
        }

        // Where the other one stands: at the same place, with the feet on the same ground
        Vector BesideOf(ScriptMachine& m, ScriptObject& person, float height, float other_height)
        {
            const Vector& at = Field<Vector>(m, person, u"Location");
            return { at.x, at.y, at.z + (other_height - height) };
        }

        // 82BCC618: somebody does not survive it
        void Kill(ScriptMachine& m, ScriptObject& person)
        {
            ScriptObject* const action = m.MakeObject(m.Program().Find(u"SHGame.PawnActionDamage"), &person, {}, nullptr);
            if (!action)
                throw ScriptError("an action that cannot be made");
            const Members harm = Inside(m, *action, u"m_PawnDamageInfo");
            harm.Get<ScriptObject*>(u"m_Instigator") = &person;
            harm.Get<int32_t>(u"m_Damage") = Field<int32_t>(m, person, u"HealthMax");
            harm.Get<Vector>(u"m_Location") = Field<Vector>(m, person, u"Location");
            Field<bool>(m, *action, u"bKill") = true;
            Append(m, person, u"m_NewActions", action); // function 1228, 82C1EA70
        }
    }

    void EnterCloseCombat(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BCCCA0
    {
        Over(m, state) = true, Field<bool>(m, state, u"bIsAttacker") = false;
        PhaseOf(m, state) = kNone;
        ScriptObject* const stage = As(m, Field<ScriptObject*>(m, state, u"m_AnimStageNode"), u"OurGameAnim.AnimStageNode");
        ScriptObject* const action = stage ? As(m, ActionOf(m, *stage), u"SHGame.PawnActionStartCloseCombat") : nullptr;
        if (!action)
            throw ScriptError("a fight for no reason");
        ScriptObject* const other = OtherOf(m, state) = Field<ScriptObject*>(m, *action, u"m_Enemy");
        const Whose who = WhoseIs(m, state);
        if (!who || !TitleMesh(m, who.mesh))
            return;
        Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 1, Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = 3;
        StopLooking(m, *who.mesh);
        if (!other)
            throw ScriptError("a fight with nobody");
        for (ScriptObject* one : { who.person, other })
            SetPhysics(m, engine, *one, kWalking, Field<ScriptObject*>(m, *one, u"Base"), { 0, 0, 1 });
        AppendNew(m, *who.mesh, u"IgnoreBlockingActors", other); // function 692
        if ((Field<bool>(m, state, u"bIsAttacker") = !As(m, Field<ScriptObject*>(m, *who.person, u"Controller"), u"Engine.PlayerController")))
            Finish(m, action);
        else
        {
            ScriptObject& mesh = NeededMesh(m, other);
            const Both all = BranchesOf(m, *who.stage, other);
            NeedBoth(all);
            for (const char16_t* child : { u"Grab", u"GrabBiteProgress", u"GrabBiteSuccess", u"GrabBiteFail" })
                TakeAnimations(m, engine, all, child);
            TickTogether(m, *who.mesh, mesh, true);
            for (ScriptObject* one : { all.own, all.other })
                PlayFromStart(m, engine, *one, ChildNamed(m, *one, Named(m, u"Grab"), false));
            const ScriptArray& active = Field<ScriptArray>(m, *who.stage, u"ActiveChild");
            Field<float>(m, state, u"InterpTime") = active.count ? InList(m, *who.stage, u"ActiveChild", active, active.count - 1).Get<float>(u"BlendTime") : 0.0f;
            Field<uint8_t>(m, mesh, u"RootMotionMode") = 3, Field<uint8_t>(m, mesh, u"RootMotionRotationMode") = 1;
            Field<Rotator>(m, state, u"PrevCameraModeRotation") = LeadCamera(m, engine, *who.person, Field<ScriptObject*>(m, *other, u"m_ContestCameraMode"));
            PhaseOf(m, state) = kGrabs;
        }
        Over(m, state) = false;
    }

    void TickCloseCombat(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BCC7B8
    {
        ScriptObject* const other = OtherOf(m, state);
        if (Attacks(m, state) || !other)
            return;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        ScriptObject* const mesh = Field<ScriptObject*>(m, *other, u"Mesh");
        if (!mesh)
            throw ScriptError("a fight with nobody");
        for (ScriptObject* one : { mesh, who.mesh })
            Field<uint8_t>(m, *one, u"RootMotionMode") = 3, Field<uint8_t>(m, *one, u"RootMotionRotationMode") = 1;
        for (ScriptObject* one : { who.person, other })
            SetPhysics(m, engine, *one, kWalking, Field<ScriptObject*>(m, *one, u"Base"), { 0, 0, 1 });

        if (PhaseOf(m, state) == kHolds)
        {
            const Both all = BranchesOf(m, *who.stage, other);
            NeedBoth(all);
            for (ScriptObject* one : { all.own, all.other })
                ChoosePhase(m, engine, *one, PlayFromStart(m, engine, *one, ChildNamed(m, *one, Named(m, u"GrabBiteProgress"), false)), 0, true);
            PhaseOf(m, state) = kPushes;
            return;
        }
        if (PhaseOf(m, state) != kGrabs)
            return;
        // They come together
        ScriptObject *const body = Field<ScriptObject*>(m, *who.person, u"CylinderComponent"), *const other_body = Field<ScriptObject*>(m, *other, u"CylinderComponent");
        if (!body || !other_body)
            return;
        const Vector to = BesideOf(m, *who.person, Field<float>(m, *body, u"CollisionHeight"), Field<float>(m, *other_body, u"CollisionHeight"));
        float& left = Field<float>(m, state, u"InterpTime");
        if (!(left > seconds))
        {
            PutAt(m, engine, *other, to);
            return TurnAtOnce(m, engine, *other, Field<Rotator>(m, *who.person, u"Rotation"));
        }
        const float part = seconds / left;
        const Vector at = Field<Vector>(m, *other, u"Location");
        PutAt(m, engine, *other, { at.x + (to.x - at.x) * part, at.y + (to.y - at.y) * part, at.z + (to.z - at.z) * part });
        TurnAtOnce(m, engine, *other, BetweenTurns({ 0, Field<Rotator>(m, *other, u"Rotation").yaw, 0 }, { 0, Field<Rotator>(m, *who.person, u"Rotation").yaw, 0 }, part));
        left = left - seconds;
    }

    void PlaceByCloseCombat(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BCCBB8
    {
        ScriptObject* const other = OtherOf(m, state);
        if (Attacks(m, state) || !other || PhaseOf(m, state) != kPushes)
            return;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            throw ScriptError("nobody fights");
        const auto height = [&](ScriptObject& person) {
            ScriptObject* const body = Field<ScriptObject*>(m, person, u"CylinderComponent");
            return body ? Field<float>(m, *body, u"CollisionHeight") : 0.0f;
        };
        const Vector at = Field<Vector>(m, *who.person, u"Location");
        PutAt(m, engine, *other, { at.x, at.y, height(*other) + (at.z - height(*who.person)) });
    }

    void LeaveCloseCombat(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BCD000
    {
        const Whose who = WhoseIs(m, state);
        if (ScriptObject* stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode"))
            FinishActive(m, *stage);
        if (!who || !TitleMesh(m, who.mesh))
            return;
        ScriptObject*& other = OtherOf(m, state);
        if (ScriptObject* mesh = !Attacks(m, state) && other ? MeshOf(m, *other) : nullptr)
            TickTogether(m, *who.mesh, *mesh, false);
        if (other)
            StopIgnoring(m, *who.mesh, *other);
        other = nullptr;
    }

    void CloseCombatHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BCD618
    {
        if (&stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode") || Field<ScriptName>(m, branch, u"NodeName") != Named(m, u"CloseCombat"))
            return;
        const ScriptName child = LinkTo(m, branch, node);
        const bool attacks = Attacks(m, state);
        if (child == Named(m, u"Grab"))
        {
            if (attacks || PhaseOf(m, state) != kGrabs)
                return;
            FinishActive(m, stage);
            PhaseOf(m, state) = kHolds;
        }
        else if (child == Named(m, u"GrabBiteFail"))
        {
            FinishActive(m, stage);
            ScriptObject* const mesh = Field<ScriptObject*>(m, stage, u"SkelComponent");
            ScriptObject* const other = OtherOf(m, state);
            if (!mesh || !other)
                throw ScriptError("a fight with nobody");
            StopIgnoring(m, *mesh, *other);
            if (ScriptObject* owner = Field<ScriptObject*>(m, *mesh, u"Owner"))
                StopIgnoring(m, NeededMesh(m, other), *owner);
            Over(m, state) = true;
        }
        else if (child == Named(m, u"GrabBiteSuccess"))
        {
            FinishActive(m, stage);
            if (!attacks)
            {
                constexpr uint8_t kThrown = 1;
                if (ScriptObject* action = As(m, ActionOf(m, stage), u"SHGame.PawnActionStopCloseCombat"); action && Field<uint8_t>(m, *action, u"CloseCombatEnd") == kThrown)
                {
                    ScriptObject* const mesh = TitleMesh(m, Field<ScriptObject*>(m, stage, u"SkelComponent"));
                    if (!mesh)
                        throw ScriptError("somebody without a mesh is thrown");
                    StartDoll(m, engine, *mesh, false, false);
                    ScriptObject *const person = As(m, Field<ScriptObject*>(m, *mesh, u"Owner"), u"Engine.Pawn"), *const player = person ? As(m, Field<ScriptObject*>(m, *person, u"Controller"), u"Engine.PlayerController") : nullptr;
                    ScriptObject* const camera = player ? Field<ScriptObject*>(m, *player, u"PlayerCamera") : nullptr; // as the player sees it
                    const auto seen = Matrix::FromRotationAndOrigin(camera ? Field<Rotator>(m, *camera, u"Rotation") : Rotator{}, {}).m;
                    const Vector& push = Field<Vector>(m, *action, u"CloseCombatEndImpulse");
                    const auto along = [&](size_t i) { return MulAdd(seen[3][i], 0.0f, MulAdd(seen[1][i], push.y, MulAdd(seen[2][i], push.z, seen[0][i] * push.x))); };
                    PushBodyAt(m, engine, *mesh, { along(0), along(1), along(2) }, {}, {}, false);
                }
                if (const Whose who = WhoseIs(m, state))
                    Kill(m, *who.person);
            }
            Over(m, state) = true;
        }
    }

    bool CloseCombatTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action) // 82BCD0D0
    {
        if (!action)
            throw ScriptError("somebody in a fight is asked to do nothing");
        ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
        if (!stage)
            throw ScriptError("a state without a stage");
        const bool attacks = Attacks(m, state);
        const auto person = [&] { return WhoseIs(m, state, u"Engine.Pawn").person; };
        if (Is(m, *action, u"SHGame.PawnActionStopCloseCombat"))
        {
            FinishActive(m, *stage);
            Begin(m, *stage, *action);
            PhaseOf(m, state) = kEnds;
            if (attacks)
                return true;
            if (ScriptObject* who = person())
                CameraGoesBack(m, engine, *who, Field<Rotator>(m, state, u"PrevCameraModeRotation"));
            const Both all = BranchesOf(m, *stage, OtherOf(m, state));
            constexpr uint8_t kFree = 1;
            const char16_t* const child = Field<uint8_t>(m, *action, u"Status") == kFree ? u"GrabBiteFail" : u"GrabBiteSuccess";
            for (ScriptObject* one : { all.own, all.other })
                if (one)
                    PlayFromStart(m, engine, *one, ChildNamed(m, *one, Named(m, child)));
            return true;
        }
        if (Is(m, *action, u"SHGame.PawnActionSetProgress"))
        {
            Finish(m, action);
            if (attacks || PhaseOf(m, state) != kPushes)
                return true;
            const float progress = Field<float>(m, *action, u"m_Progress");
            const Both all = BranchesOf(m, *stage, OtherOf(m, state));
            for (ScriptObject* one : { all.own, all.other })
                if (one)
                {
                    const int32_t child = ChildNamed(m, *one, Named(m, u"GrabBiteProgress"), false);
                    SetRate(m, *one, child, progress);
                    ChoosePhase(m, engine, *one, child, Field<int32_t>(m, *action, u"m_Phase"), false);
                }
            ScriptObject *const who = person(), *const camera = who ? CameraOf(m, *who) : nullptr;
            if (ScriptObject* mode = camera ? As(m, ActiveMode(m, *camera), u"SHGame.CameraModeContest") : nullptr)
                if (ScriptObject* usual = As(m, m.DefaultObject(ClassObject(m, mode->type->id)), u"SHGame.CameraModeContest"))
                    Field<float>(m, *mode, u"CameraAnimRate") = Field<float>(m, *usual, u"CameraAnimRate") * progress;
            return true;
        }
        if (Is(m, *action, u"SHGame.PawnActionDamage"))
        {
            if (attacks && PhaseOf(m, state) == kEnds)
            {
                Over(m, state) = true;
                return false;
            }
            Finish(m, action);
            return true;
        }
        if (Is(m, *action, u"SHGame.PawnActionWeaponChanged"))
            return false;
        Finish(m, action, false);
        return true;
    }
}
