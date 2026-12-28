// SHGame.AnimStateDeath: how a character dies, with an animation or like a doll, and what becomes of the body.
#include "character_parts.h"

#include "animation_nodes.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "animations.h"
#include "bone_meshes.h"
#include "character_states.h"
#include "components.h"
#include "player_camera.h"
#include "player_turn.h"
#include "poses.h"
#include "ragdolls.h"
#include "scalar_math.h"
#include "solid_joints.h"
#include "statistics.h"
#include "teleport.h"
#include "weapon_animations.h"

#include <algorithm>
#include <cmath>

namespace Native::Persons
{
    using namespace Steps;
    namespace
    {
        constexpr uint8_t kWalking = 1, kSolid = 10;
        constexpr uint32_t kLies = 11; // the state of a person
        constexpr uint32_t kNoAnimation = 16, kNoDoll = 128, kNoCamera = 256; // what the state before it may forbid
        constexpr float kBlend = 0.2f, kTiny = 0x1.5798eep-27f;

        Members About(ScriptMachine& m, ScriptObject& action) { return Inside(m, action, u"m_PawnDamageInfo"); }
        bool& Flag(ScriptMachine& m, ScriptObject& state, const char16_t* name) { return Field<bool>(m, state, name); }
        ScriptObject* PersonOf(ScriptMachine& m, ScriptObject* one) { return As(m, one, u"SHGame.SHPawn"); }
        float Shorter(float square) { return square == 1.0f ? 1.0f : square < kTiny ? 0.0f : float(1.0 / std::sqrt(double(square))); }

        // Function 1440 of a person, 82C15E08: monsters fade away after a while.
        void BeginToDissolve(ScriptMachine& m, EngineState& engine, ScriptObject& person)
        {
            if (!Field<bool>(m, person, u"bIsDissolvableBody"))
                return;
            ScriptObject* const effect = m.MakeObject(m.Program().Find(u"SHGame.SHMonsterDissolveEffect"), &person, {}, nullptr);
            if (!effect)
                throw ScriptError("an effect that cannot be made");
            Field<ScriptObject*>(m, person, u"DissolveEffect") = effect;
            // Its function 284, 82C472E0
            Field<float>(m, *effect, u"Duration") = Field<float>(m, person, u"DissolveDuration");
            Field<bool>(m, *effect, u"bShouldSpawnCloud") = Field<bool>(m, person, u"bUseDissolveCloud");
            Field<float>(m, *effect, u"StartTime") = Field<float>(m, *WorldInfo(engine), u"TimeSeconds") + Field<float>(m, person, u"TimeUntilDissolvingStarts");
            const auto add = [&](ScriptObject& mesh, int32_t count) {
                for (int32_t i = 0; i < count; i++)
                    if (ScriptObject* one = As(m, MaterialOf(m, mesh, i), u"Engine.MaterialInstanceConstant"))
                        Append(m, *effect, u"MatList", one);
            };
            ScriptObject* const mesh = Field<ScriptObject*>(m, person, u"Mesh");
            if (!mesh)
                throw ScriptError("somebody without a mesh dissolves");
            add(*mesh, Field<ScriptArray>(m, *mesh, u"Materials").count);
            const ScriptArray& parts = Field<ScriptArray>(m, *mesh, u"Attachments");
            for (int32_t i = 0; i < parts.count; i++)
                if (ScriptObject* part = As(m, InList(m, *mesh, u"Attachments", parts, i).Get<ScriptObject*>(u"Component"), u"Engine.SkeletalMeshComponent"))
                    add(*part, MaterialCount(m, *part));
        }

        // The animations of a death change with the weapon that it comes from.
        void TakeWeapon(ScriptMachine& m, EngineState& engine, ScriptObject& mesh, ScriptObject* killer, bool or_none)
        {
            ScriptObject* const other = PersonOf(m, killer) ? TitleMesh(m, Field<ScriptObject*>(m, *killer, u"Mesh")) : nullptr;
            if (other || or_none)
                SetDeathAnimations(m, engine, mesh, other ? Field<ScriptName>(m, *other, u"ActualWeaponName") : ScriptName{});
        }

        void Stay(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, ScriptObject& mesh)
        {
            Flag(m, state, u"bPlayRagdoll") = false;
            SetPhysics(m, engine, person, kWalking);
            Field<bool>(m, person, u"bCollideActors") = Field<bool>(m, person, u"bCollideWorld") = true;
            Field<uint8_t>(m, mesh, u"RootMotionMode") = 3, Field<uint8_t>(m, mesh, u"RootMotionRotationMode") = 1;
        }

        // 82BD16A0: with an animation of its own
        void DieAsTold(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, const Members& blow)
        {
            ScriptObject* const tree = BranchNamed(m, stage, Named(m, u"Damage"));
            if (!tree)
                return;
            const int32_t child = ChildNamed(m, *tree, Named(m, u"Custom"), false);
            ScriptObject* const node = FirstSequence(m, *tree, child);
            if (!node)
                return;
            ScriptObject* set = blow.Get<ScriptObject*>(u"m_AnimSet");
            ScriptArray sets;
            sets.data = reinterpret_cast<std::byte*>(&set), sets.count = 1;
            SetSequenceFrom(m, engine, *node, blow.Get<ScriptName>(u"m_Animation"), set ? &sets : nullptr);
            if (!Field<ScriptObject*>(m, *node, u"AnimSeq"))
                return;
            PlayOnBranch(m, engine, *tree, child, kBlend, true, false, false);
            Flag(m, state, u"bPlayRagdoll") = false;
            Flag(m, state, u"bDoNotPlayRagdoll") = blow.Get<bool>(u"m_DoNotStartRagdoll");
            if (blow.Get<bool>(u"m_DoNotUseDefaultDeathCamera"))
                Flag(m, state, u"bEnableDeathCamera") = false;
        }

        // 82BD1808: a doll that is thrown, and that an animation moves for a while
        void DieThrown(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& mesh, const Members& blow)
        {
            TakeWeapon(m, engine, mesh, blow.Get<ScriptObject*>(u"m_Instigator"), false);
            ScriptObject* const tree = BranchNamed(m, stage, Named(m, u"Death"));
            const int32_t child = tree ? ChildNamed(m, *tree, Named(m, u"Ragdoll"), false) : -1;
            if (child == -1)
                return;
            PlayOnBranch(m, engine, *tree, child, kBlend, true, true, false);
            StartDoll(m, engine, mesh, true, false);
            if (const float weight = Field<float>(m, state, u"AngularDriveWeight"); weight < 1.0f)
                if (ScriptObject* bones = Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"))
                    ScaleJoints(m, engine, *bones, weight, Field<float>(m, *bones, u"AngularDampingScale"), Field<float>(m, *bones, u"AngularForceLimitScale"));
            const Vector way = blow.Get<Vector>(u"m_Momentum");
            const float by = Shorter(MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y))), strength = Field<float>(m, state, u"ImpulseMagnitude");
            PushBodyAt(m, engine, mesh, { by * way.x * strength, way.y * by * strength, strength * (way.z * by) }, blow.Get<Vector>(u"m_Location"), {}, false);
            Field<float>(m, state, u"DeathAnimTimer") = Field<float>(m, state, u"DeathAnimDuration");
            Flag(m, state, u"bDeathAnim") = true, Flag(m, state, u"bPlayRagdoll") = false;
        }

        // 82BD0E50: one of the animations below a child, at random; the lists above it go there. Null if there is none.
        ScriptObject* AnyBelow(ScriptMachine& m, EngineState& engine, ScriptObject& tree, int32_t child)
        {
            const std::vector<ScriptObject*> all = SequencesBelow(m, tree, child);
            if (all.empty())
                return nullptr;
            const size_t first = size_t(m.random.Next()) % all.size();
            ScriptObject* chosen = nullptr;
            for (size_t i = 0; i < all.size() && !chosen; i++)
            {
                ScriptObject& one = *all[(first + i) % all.size()];
                if (!Field<ScriptObject*>(m, one, u"AnimSeq"))
                    SetSequence(m, engine, one, Field<ScriptName>(m, one, u"AnimSeqName"));
                if (Field<ScriptObject*>(m, one, u"AnimSeq"))
                    chosen = &one;
            }
            if (!chosen)
                return nullptr;
            for (ScriptObject *node = chosen, *above = FirstAbove(m, *node); above && above != &tree; node = above, above = FirstAbove(m, *node))
            {
                if (m.Program().Path(above->type->id) != u"Engine.AnimNodeBlendList")
                    return nullptr;
                const Children children(m, *above);
                for (int32_t i = 0; i < children.Count(); i++)
                    if (children.Node(i) == node)
                    {
                        ChooseChild(m, engine, *above, i, kBlend);
                        break;
                    }
            }
            return chosen;
        }

        // 82BD1050: by where the blow comes from, or as somebody who lies already
        void DieInAnimation(ScriptMachine& m, EngineState& engine, ScriptObject& state, const Whose& who, ScriptObject& mesh, const Members& blow)
        {
            static constexpr const char16_t* kNames[] = { u"Hit Front From Left", u"Hit Front From Right", u"Hit Back From Left", u"Hit Back From Right" };
            constexpr uint8_t kFromLeftHand = 3; // of an attack

            ScriptObject& person = *who.person;
            ScriptObject* const tree = BranchNamed(m, *who.stage, Named(m, u"Death"));
            if (!tree)
                return;
            ScriptObject* const killer = blow.Get<ScriptObject*>(u"m_Instigator");
            TakeWeapon(m, engine, mesh, killer, true);
            if (HasPawnState(m, person, kLies))
            {
                const int32_t hips = BoneNamed(engine, Field<ScriptObject*>(m, mesh, u"SkeletalMesh"), Named(m, u"Hips"));
                const bool front = hips != -1 && BoneInWorld(m, mesh, hips).m[1][2] < 0.0f;
                PlayChild(m, engine, *tree, front ? u"Finished Front" : u"Finished Back", kBlend, false);
                return Stay(m, engine, state, person, mesh);
            }
            const auto at = ActorToWorld(m, person).m;
            const Vector from = killer ? Field<Vector>(m, *killer, u"Location") : blow.Get<Vector>(u"m_Location");
            Vector way{ from.x - at[3][0], from.y - at[3][1], from.z - at[3][2] };
            const float by = Shorter(MulAdd(way.y, way.y, MulAdd(way.x, way.x, way.z * way.z)));
            way = { by * way.x, way.y * by, way.z * by };
            const float right = MulAdd(at[1][1], way.y, MulAdd(at[1][0], way.x, at[1][2] * way.z)), ahead = MulAdd(at[0][1], way.y, MulAdd(at[0][0], way.x, at[0][2] * way.z));
            const int32_t child = ChildNamed(m, *tree, Named(m, kNames[SideOfBlow(ahead, right, blow.Get<uint8_t>(u"m_AttackType") == kFromLeftHand)]), false);
            ScriptObject* const node = child != -1 ? AnyBelow(m, engine, *tree, child) : nullptr;
            if (!node)
                return;
            PlayAnimation(m, engine, *node, false, 1.0f, 0.0f);
            PlayOnBranch(m, engine, *tree, child, kBlend, false, false, false);
            Stay(m, engine, state, person, mesh);
            if (killer)
            {
                // They may turn to who killed them, or away.
                const Vector &their = Field<Vector>(m, *killer, u"Location"), &own = Field<Vector>(m, person, u"Location");
                Vector& to = Field<Vector>(m, state, u"RotateDirection");
                if (!(ToldAt(m, *node, 14, -1.0f) < 0.0f))
                {
                    const float x = their.x - own.x, y = their.y - own.y, shorter = Shorter(MulAdd(x, x, y * y));
                    to = { shorter * x, y * shorter, 0.0f }, Flag(m, state, u"bRotatePawn") = true;
                }
                else if (!(ToldAt(m, *node, 15, -1.0f) < 0.0f))
                {
                    const float x = own.x - their.x, y = own.y - their.y, shorter = Shorter(MulAdd(y, y, x * x));
                    to = { shorter * x, y * shorter, 0.0f }, Flag(m, state, u"bRotatePawn") = true;
                }
            }
            if (ScriptObject* sequence = Field<ScriptObject*>(m, *node, u"AnimSeq"))
                Field<float>(m, state, u"CameraBlendTime") = Field<float>(m, *sequence, u"SequenceLength") * 0.3f;
        }

        // 82BD02F0: the player's camera looks at the one who dies.
        void WatchDeath(ScriptMachine& m, EngineState& engine, ScriptObject& person, float seconds)
        {
            ScriptObject* const camera = CameraOf(m, person);
            if (!camera)
                return;
            ScriptObject* const cls = ClassObject(m, m.Program().Find(u"SHGame.CameraModeDeath"));
            if (ScriptObject* mode = ModeOf(m, *camera, cls))
                seconds = Field<float>(m, *mode, u"BlendTime");
            SetMode(m, engine, *camera, cls, seconds);
        }

        bool MayFall(ScriptMachine& m, ScriptObject& state, ScriptObject& mesh)
        {
            return !Flag(m, state, u"bDoNotPlayRagdoll") && !Field<bool>(m, mesh, u"bDoNotStartRagdoll") && !Flag(m, state, u"bStateDisablesRagdoll");
        }
    }

    void EnterDeath(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD0868
    {
        const Whose who = WhoseIs(m, state);
        ScriptObject* const mesh = who ? TitleMesh(m, who.mesh) : nullptr;
        if (!mesh)
            return;
        if (Flag(m, state, u"bTerminateMachine") && !Field<bool>(m, *mesh, u"bTerminated"))
            return AskToEnd(m, *mesh, nullptr, false, true);
        BeginToDissolve(m, engine, *who.person);
        StopLooking(m, *mesh);
        Field<float>(m, state, u"CameraBlendTime") = 0.5f;
        for (const char16_t* on : { u"bPlayRagdoll", u"bEnableDeathCamera", u"bEnableAnimation" })
            Flag(m, state, on) = true;
        for (const char16_t* off : { u"bEnableRagdollAnimation", u"bAnimateRagdollRoot", u"bDeathAnim", u"bAllStagesCleared" })
            Flag(m, state, off) = false;
        ScriptObject *const way = Field<ScriptObject*>(m, *who.stage, u"m_PreviousTransition"), *const before = way ? way : Field<ScriptObject*>(m, *who.stage, u"m_PreviousState");
        const uint32_t forbids = before ? Forbids(m, *before) : 0;
        Flag(m, state, u"bStateDisablesAnim") = forbids & kNoAnimation;
        Flag(m, state, u"bStateDisablesRagdoll") = forbids & kNoDoll;
        Flag(m, state, u"bStateDisablesDeathCamera") = forbids & kNoCamera;
        ScriptObject* const action = As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionDamage");
        ScriptObject* const cls = action ? About(m, *action).Get<ScriptObject*>(u"m_DamageType") : nullptr;
        ScriptObject* const kind = cls ? As(m, m.DefaultObject(cls), u"SHGame.SHDamageType") : nullptr;
        if (kind)
        {
            if (Field<bool>(m, *kind, u"DisableCamera"))
                Flag(m, state, u"bEnableDeathCamera") = false;
            if (Field<int32_t>(m, *kind, u"HitReaction") == -1)
                Flag(m, state, u"bEnableAnimation") = false;
            if (Field<bool>(m, *kind, u"DisableRagdoll"))
                Flag(m, state, u"bDoNotPlayRagdoll") = true;
        }
        if (Field<uint8_t>(m, *who.person, u"Physics") == kSolid)
            StartDoll(m, engine, *mesh, false, false);
        else
        {
            if (action && Flag(m, state, u"bEnableAnimation") && !Flag(m, state, u"bStateDisablesAnim"))
            {
                const Members blow = About(m, *action);
                if (blow.Get<ScriptName>(u"m_Animation") != ScriptName{})
                    DieAsTold(m, engine, state, *who.stage, blow);
                else if (kind && Field<bool>(m, *kind, u"UseRagdoll"))
                    DieThrown(m, engine, state, *who.stage, *mesh, blow);
                else if (cls && m.Program().Name(cls->stored) == u"DmgType_Fell")
                {
                    if (ScriptObject* tree = BranchNamed(m, *who.stage, Named(m, u"Death")))
                    {
                        PlayChild(m, engine, *tree, u"Fell", kBlend, false);
                        Flag(m, state, u"bPlayRagdoll") = false;
                    }
                }
                else
                    DieInAnimation(m, engine, state, who, *mesh, blow);
            }
            if (Flag(m, state, u"bPlayRagdoll") && MayFall(m, state, *mesh))
                StartDoll(m, engine, *mesh, Flag(m, state, u"bEnableRagdollAnimation"), Flag(m, state, u"bAnimateRagdollRoot"));
        }
        if (Flag(m, state, u"bEnableDeathCamera") && !Flag(m, state, u"bStateDisablesDeathCamera"))
            WatchDeath(m, engine, *who.person, Field<float>(m, state, u"CameraBlendTime"));
    }

    void TickDeath(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BD04B0
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        ScriptObject &mesh = *who.mesh, &person = *who.person;
        const auto turn = [&] {
            if (bool& turns = Flag(m, state, u"bRotatePawn"); turns && TurnTowards(m, engine, person, Field<Vector>(m, state, u"RotateDirection"), seconds, true))
                turns = false;
        };
        if (Field<uint8_t>(m, person, u"Physics") != kSolid)
            return SetPhysics(m, engine, person, kWalking), turn();
        if (ScriptObject* hips = BodyOfBone(m, mesh, Named(m, u"Hips"))) // where the body lies
        {
            const SolidWorld::Id body = BodyOf(m, engine, hips);
            if (!body)
                throw ScriptError("hips without a solid body");
            const Matrix place = engine.solid->world.PlaceOf(body);
            ScriptObject* const cylinder = Field<ScriptObject*>(m, person, u"CylinderComponent");
            PutAt(m, engine, person, { place.m[3][0], place.m[3][1], place.m[3][2] + (cylinder ? Field<float>(m, *cylinder, u"CollisionHeight") : 0.0f) });
        }
        ScriptObject* const own = TitleMesh(m, &mesh);
        if (bool& moves = Flag(m, state, u"bDeathAnim"))
        {
            float& left = Field<float>(m, state, u"DeathAnimTimer");
            left -= seconds;
            if (!(left > 0.0f))
            {
                if (own)
                    LoosenDoll(m, engine, *own);
                moves = false;
            }
        }
        if (bool& cleared = Flag(m, state, u"bAllStagesCleared"); !cleared && own && Field<float>(m, *own, u"PhysicsWeight") == 1.0f
            && (!Field<ScriptObject*>(m, *own, u"PhysicsAssetInstance") || !Field<bool>(m, *own, u"bUpdateJointsFromAnimation")))
        {
            for (ScriptObject* stage = FirstStage(m, *own); stage; stage = StageBelow(m, *stage))
                FadeStage(m, *stage, 0.0f);
            cleared = true;
        }
        turn();
    }

    void LeaveDeath(ScriptMachine&, EngineState&, ScriptObject&) {} // nobody comes back from it: 82A0BD40

    void DeathHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BD0C98
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject* const mesh = who ? TitleMesh(m, who.mesh) : nullptr;
        if (!mesh || &stage != who.stage)
            return;
        const ScriptName name = Field<ScriptName>(m, branch, u"NodeName");
        if (name != Named(m, u"Death"))
        {
            if (name != Named(m, u"Damage"))
                return;
            const int32_t child = ChildOf(m, branch, node);
            if (!IsCalled(m, branch, child, u"Death") && !IsCalled(m, branch, child, u"Custom"))
                return;
        }
        if (Field<uint8_t>(m, *who.person, u"Physics") == kSolid)
            LoosenDoll(m, engine, *mesh);
        else if (MayFall(m, state, *mesh))
            StartDoll(m, engine, *mesh, false, false);
    }

    bool DeathTakes(ScriptMachine& m, EngineState&, ScriptObject&, ScriptObject* action) // 82BD0E18
    {
        if (!action)
            throw ScriptError("somebody who is dead is asked to do nothing");
        Finish(m, action, false);
        return true;
    }

    void DieLying(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, ScriptObject* action)
    {
        constexpr uint8_t kFirearm = 2;
        if (Flag(m, state, u"bPawnKilled"))
            return;
        if (action)
            if (ScriptObject* killer = PersonOf(m, About(m, *action).Get<ScriptObject*>(u"m_Instigator")); killer)
                if (ScriptObject* who = Field<ScriptObject*>(m, *killer, u"Controller"); who && Is(m, *who, u"SHGame.SHPlayerController"))
                    CountPerson(m, engine, person, About(m, *action).Get<uint8_t>(u"m_WpnCharacter") == kFirearm ? u"enemy.instantlykilled.firearm.*" : u"enemy.instantlykilled.melee.*", 1, 1);
        Field<bool>(m, person, u"m_CountIntoStatistics") = false;
        ScriptObject* const last = m.MakeObject(m.Program().Find(u"SHGame.PawnActionDamage"), &person, {}, nullptr);
        if (!last)
            throw ScriptError("an action that cannot be made");
        const Members to = About(m, *last);
        if (action)
            CopyValues(to.Type(), to.Data(), About(m, *action).Data());
        Field<bool>(m, *last, u"bKill") = true;
        to.Get<bool>(u"m_WithoutParticleEffect") = true;
        Append(m, person, u"m_NewActions", last); // function 1228, 82C1EA70
        Flag(m, state, u"bPawnKilled") = true;
    }
}
