// States of a character in which it stays as it is until something ends them: stunned, making a gesture, hiding.
#include "character_parts.h"
#include "character_states.h"

#include "aims.h"
#include "animation_nodes.h"
#include "animation_stages.h"
#include "animations.h"
#include "components.h"
#include "player_turn.h"
#include "scalar_math.h"
#include "teleport.h"
#include "weapon_animations.h"

namespace Native::Persons
{
    using namespace Steps;
    namespace
    {
        constexpr uint32_t kStunned = 7; // the state of a person
        constexpr uint8_t kIgnores = 2, kMoves = 3; // what the root bone does to the person

        void SetRootMotion(ScriptMachine& m, ScriptObject& mesh, uint8_t place, uint8_t turn)
        {
            Field<uint8_t>(m, mesh, u"RootMotionMode") = place, Field<uint8_t>(m, mesh, u"RootMotionRotationMode") = turn;
        }
        bool& Over(ScriptMachine& m, ScriptObject& state) { return Field<bool>(m, state, u"bTransitionFinished"); }
        Members Info(ScriptMachine& m, ScriptObject& tree, int32_t child) { return InList(m, tree, u"SubTreeInfos", Field<ScriptArray>(m, tree, u"SubTreeInfos"), child); }
        bool HasInfo(ScriptMachine& m, ScriptObject& tree, int32_t child) { return child < Field<ScriptArray>(m, tree, u"SubTreeInfos").count; }
    }

    // Function 540 of a branch, 82A9F910: the sequences of a child are not needed any more, as soon as it is not seen.
    void TakeSequences(ScriptMachine& m, const EngineState& state, ScriptObject& tree, int32_t child)
    {
        const Children children(m, tree);
        if (child < 0 || child >= children.Count())
            return;
        if (children.Weight(child) > 0.0f && HasInfo(m, tree, child))
        {
            Info(m, tree, child).Get<bool>(u"bClearSeqWhenNotUsed") = true;
            return;
        }
        for (ScriptObject* one : SequencesBelow(m, tree, child))
            SetSequence(m, state, *one, {});
    }

    namespace
    {
        // Function 472 of a branch, 82A9E4A8: the child with a name. False if there is none.
        bool Play(ScriptMachine& m, EngineState& engine, ScriptObject& tree, const char16_t* name, float seconds, bool anew)
        {
            const int32_t child = ChildNamed(m, tree, Named(m, name), false);
            if (child == -1)
                return false;
            PlayOnBranch(m, engine, tree, child, seconds, true, anew, false);
            return true;
        }

        // The animation sets that an action has brought along, which a state keeps in mind (AnimSetArrayPtr)
        const ScriptArray* SetsOf(ScriptMachine& m, const EngineState& engine, const ScriptObject& state)
        {
            const auto found = engine.brought.find(&state);
            return found == engine.brought.end() ? nullptr : &Field<ScriptArray>(m, *found->second, u"m_AnimSets");
        }
    }

    // ---- Stunned ----

    namespace
    {
        // The three parts of the animation, for each of the two kinds
        enum Part
        {
            kStart,
            kLoop,
            kStop,
        };
        int32_t StunChild(ScriptMachine& m, ScriptObject& tree, ScriptObject& action, Part part)
        {
            constexpr const char16_t* kNames[2][3] = { { u"DeafennedStunStart", u"DeafennedStunLoop", u"DeafennedStunStop" }, { u"OnKneeStunStart", u"OnKneeStunLoop", u"OnKneeStunStop" } };
            return ChildNamed(m, tree, Named(m, kNames[Field<uint8_t>(m, action, u"m_StunType") != 0][part]), false);
        }
        ScriptObject& StunTree(ScriptMachine& m, ScriptObject& state)
        {
            ScriptObject* const tree = Field<ScriptObject*>(m, state, u"StunTreeNode");
            if (!tree)
                throw ScriptError("somebody is stunned without animations for it");
            return *tree;
        }
    }

    void EnterStun(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BEA948
    {
        ScriptObject*& tree = Field<ScriptObject*>(m, state, u"StunTreeNode");
        int32_t& child = Field<int32_t>(m, state, u"StunLinkIdx");
        bool& over = Field<bool>(m, state, u"bStunTerminated");
        tree = nullptr, child = -1, over = true;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject* const action = who ? As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionStartStun") : nullptr;
        if (!action || !(tree = BranchNamed(m, *who.stage, Named(m, u"Stun"))) || (child = StunChild(m, *tree, *action, kStart)) == -1)
            return;
        PlayOnBranch(m, engine, *tree, child, 0.1f, true, false, false);
        ScriptObject* const mesh = TitleMesh(m, who.mesh);
        if (mesh && Field<bool>(m, *action, u"bWeaponDropped"))
            SetWeapon(m, engine, *mesh, {}, false);
        SetRootMotion(m, *who.mesh, kMoves, 1);
        if (mesh)
            StopLooking(m, *mesh);
        if (Is(m, *who.person, u"SHGame.SHPawn"))
            SetPawnState(m, *who.person, kStunned, true, nullptr);
        over = false;
    }

    void LeaveStun(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BEAB18
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (who.stage)
            Finish(m, ActionOf(m, *who.stage));
        if (!who)
            return;
        SetRootMotion(m, *who.mesh, kIgnores, 0);
        if (Is(m, *who.person, u"SHGame.SHPawn"))
            SetPawnState(m, *who.person, kStunned, false, nullptr);
    }

    void StunHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BEAF80
    {
        int32_t& now = Field<int32_t>(m, state, u"StunLinkIdx");
        if (&stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode") || &branch != Field<ScriptObject*>(m, state, u"StunTreeNode") || ChildOf(m, branch, node) != now)
            return;
        ScriptObject* const action = ActionOf(m, stage);
        if (!action)
            return;
        if (Is(m, *action, u"SHGame.PawnActionStartStun"))
        {
            now = StunChild(m, branch, *action, kLoop);
            if (now != -1)
            {
                PlayOnBranch(m, engine, branch, now, 0.1f, true, false, false);
                SetRate(m, branch, now, Field<float>(m, state, u"MinLoopRate"));
            }
            Finish(m, action);
        }
        else if (Is(m, *action, u"SHGame.PawnActionStopStun"))
            Field<bool>(m, state, u"bStunTerminated") = true;
    }

    bool StunTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action) // 82BEABC8
    {
        if (!action)
            throw ScriptError("somebody stunned is asked to do nothing");
        const Whose who = WhoseIs(m, state);
        if (!who.stage)
            throw ScriptError("nobody is stunned");
        ScriptObject*& before = ActionOf(m, *who.stage);
        bool& over = Field<bool>(m, state, u"bStunTerminated");
        if (Is(m, *action, u"SHGame.PawnActionStopStun"))
        {
            over = true;
            if (ScriptObject* stun = As(m, before, u"SHGame.PawnActionStartStun"))
            {
                ScriptObject& tree = StunTree(m, state);
                if (const int32_t child = Field<int32_t>(m, state, u"StunLinkIdx") = StunChild(m, tree, *stun, kStop); child != -1)
                    PlayOnBranch(m, engine, tree, child, 0.1f, true, false, false), over = false;
            }
            Finish(m, before);
            Begin(m, *who.stage, *action);
            return true;
        }
        if (Is(m, *action, u"SHGame.PawnActionSetProgress"))
        {
            // The nearer somebody is to get free, the faster they move.
            if (ScriptObject* stun = As(m, before, u"SHGame.PawnActionStartStun"))
            {
                ScriptObject& tree = StunTree(m, state);
                const float done = Field<float>(m, *action, u"m_Progress"), part = done < 0.0f ? 0.0f : done < 1.0f ? done : 1.0f;
                const float least = Field<float>(m, state, u"MinLoopRate"), most = Field<float>(m, state, u"MaxLoopRate");
                if (const int32_t child = StunChild(m, tree, *stun, kLoop); child != -1)
                    SetRate(m, tree, child, MulAdd(most - least, part, least));
            }
        }
        else if (Is(m, *action, u"SHGame.PawnActionWeaponChanged"))
        {
            if (ScriptObject* mesh = TitleMesh(m, who.mesh))
                SetWeapon(m, engine, *mesh, WeaponName(m, Field<ScriptObject*>(m, *action, u"m_Weapon")), false);
        }
        else if (!Is(m, *action, u"SHGame.PawnActionStartStun") && !Is(m, *action, u"SHGame.PawnActionDamage"))
        {
            if (Is(m, *action, u"SHGame.PawnActionStartCloseCombat"))
                over = true;
            return false;
        }
        Finish(m, action);
        return true;
    }

    // ---- Gestures ----

    namespace
    {
        // The two children of a branch that make gestures by turns forget what they were.
        void ForgetGestures(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* tree)
        {
            if (const ScriptArray* sets = SetsOf(m, engine, state); tree && sets && sets->count)
                for (const char16_t* name : { u"Gesture", u"GestureEx" })
                    if (const int32_t child = ChildNamed(m, *tree, Named(m, name), false); child != -1)
                        TakeSequences(m, engine, *tree, child);
            engine.brought.erase(&state);
        }

        void PlayGesture(ScriptMachine& m, EngineState& engine, ScriptObject& state, const Whose& who, ScriptObject& action, bool whole)
        {
            ScriptObject* const tree = BranchNamed(m, *who.stage, Named(m, u"Gesture"));
            int32_t child = tree ? ChildNamed(m, *tree, Named(m, u"Gesture"), false) : -1;
            if (child == -1)
                return;
            const auto keep = [&] {
                if (HasInfo(m, *tree, child))
                    Info(m, *tree, child).Get<bool>(u"bClearSeqWhenNotUsed") = false;
            };
            keep();
            ScriptObject* const on = StageAbove(m, *tree);
            if (child == (on && LastBranch(m, *on) == tree ? Field<int32_t>(m, *tree, u"ActiveChildIndex") : -1))
                if (const int32_t other = ChildNamed(m, *tree, Named(m, u"GestureEx"), false); other != -1) // one gesture after another
                    child = other, keep();
            ScriptObject* const node = FirstSequence(m, *tree, child);
            if (!node)
                return;
            engine.brought[&state] = &action;
            SetSequenceFrom(m, engine, *node, Field<ScriptName>(m, action, u"m_Animation"), SetsOf(m, engine, state));
            ScriptObject* const sequence = Field<ScriptObject*>(m, *node, u"AnimSeq");
            if (!sequence)
                return;
            if (HasInfo(m, *tree, child))
                Info(m, *tree, child).Get<bool>(u"bAdditiveBlend") = Field<bool>(m, *sequence, u"bIsAdditive");
            PlayOnBranch(m, engine, *tree, child, 0.2f, true, false, false);
            if (whole)
                SetRootMotion(m, *who.mesh, kMoves, 1);
            for (const char16_t* option : { u"RootBoneOption", u"RootRotationOption" })
                for (size_t i = 0; i < 3; i++)
                    (&Field<uint8_t>(m, *node, option))[i] = whole ? 2 : 0;
            ForgetPose(m, *node);
            Over(m, state) = false;
        }
    }

    void EnterGesture(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD5D80
    {
        engine.brought.erase(&state);
        Over(m, state) = true;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        const bool whole = !StageAbove(m, *who.stage); // or only a part of the body
        ScriptObject*& action = ActionOf(m, *who.stage);
        if (ScriptObject* gesture = As(m, action, u"SHGame.PawnActionGesture"))
            PlayGesture(m, engine, state, who, *gesture, whole);
        if (!whole)
            Finish(m, action);
        if (ScriptObject* mesh = TitleMesh(m, who.mesh))
            StopLooking(m, *mesh);
    }

    void LeaveGesture(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD60C0
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (who.stage)
            Finish(m, ActionOf(m, *who.stage));
        if (!who)
            return;
        const bool whole = !StageAbove(m, *who.stage);
        if (whole)
            SetRootMotion(m, *who.mesh, kIgnores, 0);
        if (ScriptObject* tree = BranchNamed(m, *who.stage, Named(m, u"Gesture")))
        {
            if (!whole)
                FadeStage(m, *who.stage, 0.2f);
            ForgetGestures(m, engine, state, tree);
        }
        if (ScriptObject* mesh = TitleMesh(m, who.mesh))
            LetLook(m, *mesh, false);
    }

    void GestureHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BD6278
    {
        if (&stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode") || !(Field<ScriptName>(m, branch, u"NodeName") == Named(m, u"Gesture")))
            return;
        if (const ScriptName child = LinkTo(m, branch, node); !(child == Named(m, u"Gesture")) && !(child == Named(m, u"GestureEx")))
            return;
        if (ScriptObject* action = As(m, ActionOf(m, stage), u"SHGame.PawnActionGesture"); action && Field<bool>(m, *action, u"bDoNotFinish"))
            Finish(m, action);
        else
            Over(m, state) = true;
    }

    bool GestureTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action) // 82BD6448
    {
        if (!action || !Is(m, *action, u"SHGame.PawnActionGesture"))
            return false;
        ScriptObject& stage = *Field<ScriptObject*>(m, state, u"m_AnimStageNode");
        Finish(m, ActionOf(m, stage));
        Begin(m, stage, *action);
        ForgetGestures(m, engine, state, BranchNamed(m, stage, Named(m, u"Gesture")));
        EnterGesture(m, engine, state);
        return true;
    }
    uint32_t GestureForbids(ScriptMachine& m, ScriptObject& state) { return Over(m, state) ? 1 : 2049; } // 82BD65B0

    // ---- A gesture that its level or its mind has chosen by the name of its branch ----

    namespace
    {
        constexpr uint8_t kWalking = 1, kFalling = 2; // Physics

        ScriptObject* GestureNow(ScriptMachine& m, ScriptObject* person) // 82BEF328: the one that it is busy with
        {
            if (!person)
                throw ScriptError("a gesture without somebody who makes it");
            const ScriptArray& all = Field<ScriptArray>(m, *person, u"m_ActiveActions");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const one = As(m, At(all, i), u"SHGame.PawnActionPlayGesture"); one && Field<uint32_t>(m, *one, u"m_Status") == uint32_t(ActionStatus::Busy))
                    return one;
            return nullptr;
        }
    }

    void EnterNamedGesture(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BDF738
    {
        ScriptObject*& tree = Field<ScriptObject*>(m, state, u"AnimSubTreeNode");
        bool& finished = Field<bool>(m, state, u"bAnimFinished");
        tree = nullptr, finished = true;
        const Whose who = WhoseIs(m, state);
        ScriptObject* const action = GestureNow(m, who.person);
        if (const ScriptName branch = Field<ScriptName>(m, state, u"SubTreeName"); !(branch == ScriptName{}))
        {
            const auto play = [&](ScriptName child) { // 82A9A4B8
                if (child == ScriptName{} || tree)
                    return;
                ScriptObject* const on = BranchNamed(m, *who.stage, branch);
                if (const int32_t i = on ? ChildNamed(m, *on, child, false) : -1; i != -1)
                    PlayOnBranch(m, engine, *on, i, Field<float>(m, state, u"BlendTime"), true, false, false), tree = on;
            };
            if (action)
                play(Field<ScriptName>(m, *action, u"m_GestureLinkName")); // its function 352
            play(Field<ScriptName>(m, state, u"LinkName"));
            finished = !tree;
        }
        const bool stays = Field<bool>(m, state, u"bCollideWorld");
        Field<bool>(m, *who.person, u"bCollideWorld") = stays, Field<bool>(m, *who.person, u"bCollideActors") = Field<bool>(m, state, u"bCollideActors");
        SetRootMotion(m, *who.mesh, Field<uint8_t>(m, state, u"RootMotionMode"), Field<uint8_t>(m, state, u"RootMotionRotationMode"));
        SetPhysics(m, engine, *who.person, stays ? kWalking : 0);
    }

    void LeaveNamedGesture(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BDF8F8
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (Field<bool>(m, state, u"bSetSuccessToAction"))
        {
            if (!who.stage)
                throw ScriptError("a gesture on no stage");
            if (ScriptObject* const action = ActionOf(m, *who.stage); action && !IsOver(m, *action))
                Finish(m, action);
        }
        if (!who)
            return;
        Field<bool>(m, *who.person, u"bCollideWorld") = Field<bool>(m, *who.person, u"bCollideActors") = true;
        SetRootMotion(m, *who.mesh, kIgnores, 0);
        if (const uint8_t now = Field<uint8_t>(m, *who.person, u"Physics"); now != kWalking && now != kFalling)
            SetPhysics(m, engine, *who.person, kFalling);
    }

    void NamedGestureHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BDFA10
    {
        if (&stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode") || &branch != Field<ScriptObject*>(m, state, u"AnimSubTreeNode"))
            return;
        ScriptName name = Field<ScriptName>(m, state, u"LinkName");
        if (ScriptObject* const action = GestureNow(m, WhoseIs(m, state).person))
            if (const ScriptName own = Field<ScriptName>(m, *action, u"m_GestureLinkName"); !(own == ScriptName{}))
                name = own;
        if (const int32_t child = ChildOf(m, branch, node); child >= 0 && Children(m, branch)[child].Get<ScriptName>(u"Name") == name) // 82A85D68
            Field<bool>(m, state, u"bAnimFinished") = true;
    }

    bool NamedGestureTakes(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject* action) // 82BDFB10: whether a blow ends it
    {
        ScriptObject* const gesture = GestureNow(m, WhoseIs(m, state).person);
        bool& finished = Field<bool>(m, state, u"bAnimFinished");
        if (!action)
            throw ScriptError("somebody who makes a gesture is asked to do nothing");
        if (Is(m, *action, u"SHGame.PawnActionDamage"))
        {
            if (!gesture)
                throw ScriptError("a blow during a gesture that is over");
            if (!Field<bool>(m, *gesture, u"m_BreakableByDamage"))
                return Finish(m, action, false), true;
            finished = true;
        }
        else if (gesture && Is(m, *action, u"SHGame.PawnActionAttack"))
            finished = Field<bool>(m, *gesture, u"m_BreakableByAttack");
        return false;
    }

    // ---- Hiding ----

    namespace
    {
        // The sequence of a child, from the sets of the place
        bool SetHidden(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& tree, const char16_t* child, ScriptName sequence)
        {
            ScriptObject* const node = FirstSequence(m, tree, ChildNamed(m, tree, Named(m, child), false));
            if (node)
                SetSequenceFrom(m, engine, *node, sequence, SetsOf(m, engine, state));
            return node != nullptr;
        }
    }

    // 82BAE6C8: a mesh is where its person's kind has it, at once
    void PlaceMesh(ScriptMachine& m, EngineState& engine, ScriptObject& mesh, bool always)
    {
        constexpr uint32_t kPlaces = 32;
        ScriptObject* const person = As(m, Field<ScriptObject*>(m, mesh, u"Owner"), u"Engine.Pawn");
        if (!person || Field<ScriptObject*>(m, *person, u"Mesh") != &mesh || (!always && (!Field<bool>(m, mesh, u"bTranslateMesh") || IsForbidden(m, mesh, kPlaces))))
            return;
        ScriptObject* const model = m.DefaultObject(m.World().Refer(person->type->id.package, person->type->id.object));
        ScriptObject* const usual = model ? Field<ScriptObject*>(m, *model, u"Mesh") : nullptr;
        if (!usual)
            throw ScriptError("a kind of person without a mesh");
        const Vector at = Field<Vector>(m, mesh, u"Translation") = Field<Vector>(m, *usual, u"Translation");
        const Matrix to = ActorToWorld(m, *person);
        Field<float>(m, mesh, u"MeshZLocation") = Field<float>(m, mesh, u"TargetMeshZLocation") = MulAdd(to.m[2][2], at.z, MulAdd(to.m[0][2], at.x, to.m[1][2] * at.y)) + to.m[3][2];
        PutInPlace(m, engine, mesh);
    }

    namespace
    {
    }

    void EnterHide(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD66D0
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        engine.brought.erase(&state);
        Over(m, state) = true;
        ScriptObject* const tree = who ? BranchNamed(m, *who.stage, Named(m, u"Hide")) : nullptr;
        if (!tree)
            return;
        ScriptObject& person = *who.person;
        for (const char16_t* one : { u"bBlockActors", u"bCollideActors", u"bCollideWorld" })
            Field<bool>(m, person, one) = false;
        SetRootMotion(m, *who.mesh, 0, 1);
        Field<uint8_t>(m, *who.mesh, u"PreviousRMM") = 0;
        ScriptObject* const action = As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionHidespotEnter");
        if (!action)
            return;
        engine.brought[&state] = action;
        if (SetsOf(m, engine, state)->count)
            for (int32_t i = 0; i < Field<ScriptArray>(m, *tree, u"SubTreeInfos").count; i++)
                Info(m, *tree, i).Get<bool>(u"bClearSeqWhenNotUsed") = false;
        SetHidden(m, engine, state, *tree, u"Enter", Field<ScriptName>(m, *action, u"m_AnimName"));
        SetHidden(m, engine, state, *tree, u"Idle", Field<ScriptName>(m, *action, u"m_AnimNameIdle"));
        if (!Play(m, engine, *tree, u"Enter", 0.2f, false))
            return;

        // The person is at the place from the beginning.
        ScriptObject* const shape = Field<ScriptObject*>(m, person, u"CylinderComponent");
        if (!shape)
            throw ScriptError("a person without a shape hides");
        Vector place = Field<Vector>(m, *action, u"m_StartPos");
        float height = Field<float>(m, *shape, u"CollisionHeight");
        if (Field<bool>(m, *action, u"m_SnapToTerrain"))
            place = OnGround(m, engine, person, place, 50.0f), height += 0x1.133334p+1f;
        place.z += height;
        PutAt(m, engine, person, place);
        TurnTo(m, engine, person, ToRotator(Field<Vector>(m, *action, u"m_StartDir")));
        if (ScriptObject* mesh = TitleMesh(m, who.mesh))
        {
            PlaceMesh(m, engine, *mesh);
            StopLooking(m, *mesh);
        }
        Over(m, state) = false;
    }

    void LeaveHide(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD69E0
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (who.stage)
            Finish(m, ActionOf(m, *who.stage));
        if (!who)
            return;
        for (const char16_t* one : { u"bBlockActors", u"bCollideActors", u"bCollideWorld" })
            Field<bool>(m, *who.person, one) = true;
        SetRootMotion(m, *who.mesh, kIgnores, 0);
        const ScriptArray* const sets = SetsOf(m, engine, state);
        if (!sets || !sets->count)
            return;
        if (ScriptObject* tree = BranchNamed(m, *who.stage, Named(m, u"Hide")))
            for (int32_t i = 0; i < Children(m, *tree).Count(); i++)
                TakeSequences(m, engine, *tree, i);
        engine.brought.erase(&state);
    }

    void HideHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BD6AE8
    {
        if (&stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode") || !(Field<ScriptName>(m, branch, u"NodeName") == Named(m, u"Hide")))
            return;
        const ScriptName child = LinkTo(m, branch, node);
        if (child == Named(m, u"Enter"))
        {
            Finish(m, ActionOf(m, stage));
            Play(m, engine, branch, u"Idle", 0.2f, true);
        }
        else if (child == Named(m, u"Leave") || child == Named(m, u"PullOut"))
            Over(m, state) = true;
    }

    bool HideTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action) // 82BD6C10
    {
        const bool leaves = action && Is(m, *action, u"SHGame.PawnActionHidespotLeave");
        if (!leaves && !(action && Is(m, *action, u"SHGame.PawnActionHidespotTakenOut")))
            return false;
        ScriptObject& stage = *Field<ScriptObject*>(m, state, u"m_AnimStageNode");
        Finish(m, ActionOf(m, stage));
        Begin(m, stage, *action);
        Over(m, state) = true;
        const char16_t* const way = leaves ? u"Leave" : u"PullOut";
        if (ScriptObject* tree = BranchNamed(m, stage, Named(m, u"Hide")); tree && SetHidden(m, engine, state, *tree, way, Field<ScriptName>(m, *action, u"m_AnimName")))
        {
            Play(m, engine, *tree, way, 0.2f, false);
            Over(m, state) = false;
        }
        return true;
    }
}
