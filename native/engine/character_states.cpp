#include "character_states.h"
#include "character_parts.h"

#include "aims.h"
#include "animation_nodes.h"
#include "animation_stages.h"
#include "animations.h"
#include "components.h"
#include "gadgets.h"
#include "level_steps.h"
#include "pawn_moves.h"
#include "player_camera.h"
#include "player_turn.h"
#include "poses.h"
#include "scalar_math.h"
#include "walks.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    using namespace Steps;
    using namespace Persons;

    namespace Persons
    {
        // ---- Actions ----

        ActionStatus StatusOf(ScriptMachine& m, ScriptObject& action) { return ActionStatus(Field<int32_t>(m, action, u"m_Status")); }
        void SetStatus(ScriptMachine& m, ScriptObject& action, ActionStatus to) { Field<int32_t>(m, action, u"m_Status") = int32_t(to); }
        bool IsOver(ScriptMachine& m, ScriptObject& action) { return StatusOf(m, action) == ActionStatus::Done || StatusOf(m, action) == ActionStatus::Failed; }
        void Finish(ScriptMachine& m, ScriptObject* action, bool well)
        {
            if (action)
                SetStatus(m, *action, well ? ActionStatus::Done : ActionStatus::Failed);
        }
        ScriptObject*& ActionOf(ScriptMachine& m, ScriptObject& stage) { return Field<ScriptObject*>(m, stage, u"m_ActiveAction"); }
        void Begin(ScriptMachine& m, ScriptObject& stage, ScriptObject& action) // 82A9C040
        {
            if (!IsOver(m, action))
                SetStatus(m, action, ActionStatus::Busy);
            ActionOf(m, stage) = &action;
        }

        ScriptName Named(ScriptMachine& m, const char16_t* text) { return { m.World().Names().Index(text), 0 }; }

        std::u16string ClassOf(ScriptMachine& m, ScriptObject& o) { return m.Program().Path(m.Use(&o)->type->id); }
        // Classes as objects refer to them
        ScriptObject* ClassObject(ScriptMachine& m, DefinitionId id) { return m.World().Refer(id.package, id.object); }
        bool IsExactly(ScriptMachine& m, ScriptObject& o, const ScriptObject* cls) { return cls && ClassObject(m, m.Use(&o)->type->id) == cls; }
        template <size_t N> bool Among(const std::u16string& name, const char16_t* const (&all)[N])
        {
            return std::any_of(std::begin(all), std::end(all), [&](const char16_t* one) { return name == one; });
        }

        // The title's meshes leave these to others, from when their states begin, which those of weapons never do. 82BAD810 puts them into IgnoredActions;
        // natively only the size of its table is noted (newcomers.cpp).
        bool LeavesToOthers(ScriptMachine& m, ScriptObject& mesh, ScriptObject& action)
        {
            constexpr const char16_t* kIgnored[] = { u"SHGame.PawnActionSetCamera", u"SHGame.PawnActionSpeech", u"SHGame.PawnActionSpecialEffect", u"SHGame.PawnActionAutohealSetting", u"SHGame.PawnActionSetGameSpeed" };
            return Is(m, mesh, u"SHGame.SHAnimSkelMeshComponent") && Inside(m, mesh, u"IgnoredActions").Get<int32_t>(u"HashSize") > 0 && Among(ClassOf(m, action), kIgnored);
        }

        // Whether some state of a mesh can take on an action. 82A97730, 82BAD688
        bool Supports(ScriptMachine& m, ScriptObject& mesh, ScriptObject& action)
        {
            constexpr const char16_t* kAlways[] = { u"SHGame.PawnActionTurn", u"SHGame.PawnActionStopStun", u"SHGame.PawnActionSwitchFlashLight", u"SHGame.PawnActionEquip", u"SHGame.PawnActionStartCloseCombat",
                                                    u"SHGame.PawnActionStopCloseCombat", u"SHGame.PawnActionWeaponChanged", u"SHGame.PawnActionAttackReleased", u"SHGame.PawnActionHit", u"SHGame.PawnActionGesture",
                                                    u"SHGame.PawnActionDodge", u"SHGame.PawnActionStartProgress", u"SHGame.PawnActionSetProgress", u"SHGame.PawnActionBlockStart", u"SHGame.PawnActionBlockStop",
                                                    u"SHGame.PawnActionStandUp", u"SHGame.PawnActionBlocked" };
            if (Is(m, mesh, u"SHGame.SHAnimSkelMeshComponent") && Among(ClassOf(m, action), kAlways))
                return true;
            for (ScriptObject* stage = FirstStage(m, mesh); stage; stage = StageBelow(m, *stage))
            {
                ScriptObject* const graph = Field<ScriptObject*>(m, *stage, u"m_AnimGraph");
                if (!graph)
                    continue;
                for (ScriptObject* one : StatesOf(m, *graph, false))
                {
                    if (!Is(m, *one, u"OurGameAnim.AnimStateVolatile"))
                        continue;
                    const ScriptArray& asked = Field<ScriptArray>(m, *one, u"m_SupportedRequest");
                    for (int32_t i = 0; i < asked.count; i++)
                        if (IsExactly(m, action, At(asked, i)))
                            return true;
                }
            }
            return false;
        }

        // 82A98AA0: a stage has taken an action or has no use for it. Once all have said so, one that nobody wanted has failed.
        void Told(ScriptMachine& m, ScriptObject& mesh, ScriptObject* action, bool taken)
        {
            const ScriptArray& reports = Field<ScriptArray>(m, mesh, u"ReportedActions");
            const auto at = [&](int32_t i) { return InList(m, mesh, u"ReportedActions", reports, i); };
            const auto resize = [&](int32_t to) { ResizeArray(ElementOf(m, mesh, u"ReportedActions"), Field<ScriptArray>(m, mesh, u"ReportedActions"), to); };
            int32_t place = 0;
            while (place < reports.count && at(place).Get<ScriptObject*>(u"Action") != action)
                place++;
            if (place == reports.count)
            {
                resize(reports.count + 1);
                at(place).Get<ScriptObject*>(u"Action") = action;
                at(place).Get<int32_t>(u"PCount") = at(place).Get<int32_t>(u"NCount") = 0;
            }
            at(place).Get<int32_t>(taken ? u"PCount" : +u"NCount")++;
            for (int32_t i = 0; i < reports.count; i++)
            {
                const int32_t yes = at(i).Get<int32_t>(u"PCount"), no = at(i).Get<int32_t>(u"NCount");
                if (yes + no < Field<int32_t>(m, mesh, u"StageNum"))
                    continue;
                if (ScriptObject* of = at(i).Get<ScriptObject*>(u"Action"); yes == 0 && of && Supports(m, mesh, *of))
                    Finish(m, of, false);
                RemoveFromArray(ElementOf(m, mesh, u"ReportedActions"), Field<ScriptArray>(m, mesh, u"ReportedActions"), i--, 1);
            }
        }

        // ---- Persons ----

        Whose WhoseIs(ScriptMachine& m, ScriptObject& state, const char16_t* person)
        {
            ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
            ScriptObject* const mesh = stage ? As(m, Field<ScriptObject*>(m, *stage, u"SkelComponent"), u"OurGameAnim.AnimSkelMeshComponent") : nullptr;
            return { stage, mesh, mesh ? As(m, Field<ScriptObject*>(m, *mesh, u"Owner"), person) : nullptr };
        }
        ScriptObject* TitleMesh(ScriptMachine& m, ScriptObject* mesh) { return As(m, mesh, u"SHGame.SHAnimSkelMeshComponent"); }

        ScriptObject* StageAbove(ScriptMachine& m, ScriptObject& node) { return As(m, FirstAbove(m, node), u"OurGameAnim.AnimStageNode"); }
        ScriptObject* StageOn(ScriptMachine& m, ScriptObject& node)
        {
            for (ScriptObject* on = &node; on; on = FirstAbove(m, *on))
                if (Is(m, *on, u"OurGameAnim.AnimStageNode"))
                    return on;
            return nullptr;
        }
        ScriptObject* FirstSequence(ScriptMachine& m, ScriptObject& branch, int32_t child) { return FirstBelow(m, branch, child, u"Engine.AnimNodeSequence"); }
        ScriptObject* FirstBelow(ScriptMachine& m, ScriptObject& branch, int32_t child, const char16_t* cls)
        {
            const Children children(m, branch);
            if (child < 0 || child >= children.Count() || !children.Node(child))
                return nullptr;
            std::vector<ScriptObject*> all{ children.Node(child) };
            for (size_t i = 0; i < all.size(); i++)
            {
                if (Is(m, *all[i], cls))
                    return all[i];
                if (!Is(m, *all[i], u"Engine.AnimNodeBlendBase"))
                    continue;
                const Children below(m, *all[i]);
                for (int32_t k = 0; k < below.Count(); k++)
                    if (ScriptObject* one = below.Node(k); one && std::find(all.begin(), all.end(), one) == all.end())
                        all.push_back(one);
            }
            return nullptr;
        }
        std::vector<ScriptObject*> NodesBelowChild(ScriptMachine& m, ScriptObject& branch, int32_t child, const char16_t* cls)
        {
            const Children children(m, branch);
            if (child < 0 || child >= children.Count() || !children.Node(child))
                return {};
            std::vector<ScriptObject*> all = NodesBelow(m, children.Node(child));
            std::erase_if(all, [&](ScriptObject* one) { return !Is(m, *one, cls); });
            return all;
        }
        std::vector<ScriptObject*> SequencesBelow(ScriptMachine& m, ScriptObject& branch, int32_t child) { return NodesBelowChild(m, branch, child, u"Engine.AnimNodeSequence"); }

        void GoToPart(ScriptMachine& m, EngineState& engine, ScriptObject& branch, int32_t child, float part, bool notifies)
        {
            for (ScriptObject* one : SequencesBelow(m, branch, child))
            {
                if (!Field<ScriptObject*>(m, *one, u"AnimSeq"))
                    SetSequence(m, engine, *one, Field<ScriptName>(m, *one, u"AnimSeqName")); // function 320
                if (ScriptObject* sequence = Field<ScriptObject*>(m, *one, u"AnimSeq"))
                    if (const float length = Field<float>(m, *sequence, u"SequenceLength"); double(length) > 0x1.5798ee2308c3ap-27)
                        SetSequencePosition(m, engine, *one, length * part, notifies);
            }
        }
        void StopIgnoring(ScriptMachine& m, ScriptObject& mesh, const ScriptObject& actor)
        {
            ScriptArray& all = Field<ScriptArray>(m, mesh, u"IgnoreBlockingActors");
            for (int32_t i = all.count; i-- > 0;)
                if (At(all, i) == &actor)
                    RemoveFromArray(ElementOf(m, mesh, u"IgnoreBlockingActors"), all, i, 1);
        }
        void SetRate(ScriptMachine& m, ScriptObject& branch, int32_t child, float rate)
        {
            for (ScriptObject* one : SequencesBelow(m, branch, child))
                Field<float>(m, *one, u"Rate") = rate;
        }
        void PlayChild(ScriptMachine& m, EngineState& engine, ScriptObject& branch, const char16_t* child, float seconds, bool anew)
        {
            PlayOnBranch(m, engine, branch, ChildNamed(m, branch, Named(m, child)), seconds, true, anew, false);
        }
        float ToldAt(ScriptMachine& m, ScriptObject& node, uint8_t info, float otherwise)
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

        bool AboveDoes(ScriptMachine& m, ScriptObject& above, ScriptObject& action)
        {
            if (IsOver(m, action))
                return true;
            for (ScriptObject* one = &above; one; one = StageAbove(m, *one))
                if (ActionOf(m, *one) == &action)
                    return true;
            return false;
        }

        const Act* ActOf(ScriptMachine& m, ScriptObject& state)
        {
            constexpr auto nothing = [](ScriptMachine&, ScriptObject&) -> uint32_t { return 0; }; // 82882AD0
            constexpr auto sixteen = [](ScriptMachine&, ScriptObject&) -> uint32_t { return 16; }; // 8274FD98
            static constexpr Act kActs[] = {
                { u"SHGame.AnimStateFall", EnterFall, TickFall, LeaveFall, FallHearsOfEnd, FallTakes, nothing },
                { u"SHGame.AnimStateWeaponChange", EnterWeaponChange, TickWeaponChange, LeaveWeaponChange, WeaponChangeHearsOfEnd, WeaponChangeTakes, [](ScriptMachine&, ScriptObject&) -> uint32_t { return 1; } }, // 82A84CA8
                { u"SHGame.AnimStateReload", EnterReload, TickReload, LeaveReload, ReloadHearsOfEnd, ReloadTakes, [](ScriptMachine&, ScriptObject&) -> uint32_t { return 4; } }, // 828B5F30
                { u"SHGame.AnimStateDrop", EnterDrop, TickDrop, LeaveDrop, DropHearsOfEnd, DropTakes, DropForbids },
                { u"SHGame.AnimStateStun", EnterStun, nullptr, LeaveStun, StunHearsOfEnd, StunTakes, nothing, u"bStunTerminated" },
                { u"SHGame.AnimStateGesture", EnterGesture, nullptr, LeaveGesture, GestureHearsOfEnd, GestureTakes, GestureForbids },
                { u"SHGame.AnimStatePlayGesture", EnterNamedGesture, nullptr, LeaveNamedGesture, NamedGestureHearsOfEnd, NamedGestureTakes, nothing, u"bAnimFinished" },
                { u"SHGame.AnimStateHide", EnterHide, nullptr, LeaveHide, HideHearsOfEnd, HideTakes, nothing },
                { u"SHGame.AnimStatePickUp", EnterPickUp, TickPickUp, LeavePickUp, PickUpHearsOfEnd, PickUpTakes, PickUpForbids },
                { u"SHGame.AnimStateDamage", EnterDamage, TickDamage, LeaveDamage, DamageHearsOfEnd, DamageTakes, DamageForbids, u"bDamageFinished" },
                { u"SHGame.AnimStateDeath", EnterDeath, TickDeath, LeaveDeath, DeathHearsOfEnd, DeathTakes, nothing, nullptr },
                { u"SHGame.AnimStateAttack", EnterAttack, TickAttack, LeaveAttack, AttackHearsOfEnd, AttackTakes, [](ScriptMachine&, ScriptObject&) -> uint32_t { return 9; }, u"bAttackFinished", MoveByAttack }, // 8303D998
                { u"SHGame.AnimStateDoor", EnterDoor, TickDoorState, LeaveDoor, DoorHearsOfEnd, DoorTakes, DoorForbids, nullptr },
                { u"SHGame.AnimStateCloseCombat", EnterCloseCombat, TickCloseCombat, LeaveCloseCombat, CloseCombatHearsOfEnd, CloseCombatTakes, [](ScriptMachine&, ScriptObject&) -> uint32_t { return 16; } }, // 8274FD98
                { u"SHGame.AnimStateLocomotionStyle", EnterLocomotionStyle, TickLocomotionStyle, LeaveLocomotionStyle, LocomotionStyleHearsOfEnd, LocomotionStyleTakes, [](ScriptMachine&, ScriptObject&) -> uint32_t { return 3; } }, // 823D2EE8
                { u"SHGame.AnimStateActionPoint", EnterActionPoint, TickActionPoint, LeaveActionPoint, ActionPointHearsOfEnd, ActionPointTakes, ActionPointForbids },
                { u"SHGame.AnimStateTrajectory", EnterTrajectory, TickTrajectory, LeaveTrajectory, TrajectoryHearsOfEnd, TrajectoryTakes, TrajectoryForbids, nullptr },
                { u"SHGame.AnimStatePush", EnterPush, TickPush, LeavePush, PushHearsOfEnd, PushTakes, [](ScriptMachine&, ScriptObject&) -> uint32_t { return 1; } }, // 82A84CA8
                { u"SHGame.AnimStateSlide", EnterSlide, TickSlide, LeaveSlide, SlideHearsOfEnd, SlideTakes, SlideForbids },
                { u"SHGame.AnimStateRide", EnterRide, TickRide, LeaveRide, RideHearsOfEnd, RideTakes, [](ScriptMachine&, ScriptObject&) -> uint32_t { return 4096; }, nullptr }, // 82BE22A8
                { u"SHGame.AnimStateDodge", EnterDodge, nullptr, LeaveDodge, DodgeHearsOfEnd, DodgeTakes, nothing, u"bTransitionFinished" },
                { u"SHGame.AnimStateLocomotion", EnterLocomotion, TickLocomotion, LeaveLocomotion, LocomotionHearsOfEnd, nullptr, [](ScriptMachine&, ScriptObject&) -> uint32_t { return 1; }, nullptr }, // 82A84CA8
                { u"SHGame.AnimStateAttackBogeyman", EnterAttackBogeyman, TickAttackBogeyman, LeaveAttackBogeyman, AttackBogeymanHearsOfEnd, AttackBogeymanTakes, nothing },
                { u"SHGame.AnimStateAttackFerryman", EnterAttackFerryman, nullptr, LeaveAttackFerryman, nullptr, nullptr, sixteen, u"bAttackFinished" },
                { u"SHGame.AnimStateAttackFlirt", EnterAttackFlirt, TickAttackFlirt, LeaveAttackFlirt, AttackFlirtHearsOfEnd, AttackFlirtTakes, nothing, u"bTransitionFinished", MoveByAttackFlirt },
                { u"SHGame.AnimStateAttackMiner", EnterAttackMiner, TickAttackMiner, LeaveAttackMiner, AttackMinerHearsOfEnd, AttackMinerTakes, nothing },
                { u"SHGame.AnimStateMinerJump", EnterMinerJump, nullptr, LeaveMinerJump, MinerJumpHearsOfEnd, nullptr, [](ScriptMachine&, ScriptObject&) -> uint32_t { return 32; } }, // 828A41D0
                { u"SHGame.AnimStateMinerCrawl", EnterMinerCrawl, TickMinerCrawl, LeaveMinerCrawl, MinerCrawlHearsOfEnd, nullptr, [](ScriptMachine&, ScriptObject&) -> uint32_t { return 32; }, nullptr },
                { u"SHGame.AnimStateMoveShadeMass", EnterMoveShadeMass, TickMoveShadeMass, [](ScriptMachine&, EngineState&, ScriptObject&) {}, nullptr, nullptr, nothing, nullptr },
                { u"SHGame.AnimStateAttackName", EnterAttackName, TickAttackName, LeaveAttackName, AttackNameHearsOfEnd, AttackNameTakes, nothing },
                { u"SHGame.AnimStateAttackNPC", EnterAttackNPC, TickAttackNPC, LeaveAttackNPC, AttackNPCHearsOfEnd, AttackNPCTakes, sixteen, u"bAttackFinished", MoveByAttackNPC },
                { u"SHGame.AnimStateAttackScreamer", EnterAttackScreamer, TickAttackScreamer, LeaveAttackScreamer, AttackScreamerHearsOfEnd, AttackScreamerTakes, sixteen, u"bAttackFinished", MoveByAttackScreamer },
                { u"SHGame.AnimStateSpecialFlirt", EnterSpecialFlirt, nullptr, LeaveSpecialFlirt, nullptr, nullptr, nothing },
                { u"SHGame.AnimStateSpecialNapier", EnterSpecialNapier, nullptr, LeaveSpecialNapier, SpecialNapierHearsOfEnd, nullptr, nothing },
                { u"SHGame.AnimStateSpecialScreamer", EnterSpecialScreamer, TickSpecialScreamer, LeaveSpecialScreamer, SpecialScreamerHearsOfEnd, SpecialScreamerTakes, nothing },
                { u"SHGame.AnimStateSpecialShadow", EnterSpecialShadow, nullptr, LeaveSpecialShadow, SpecialShadowHearsOfEnd, SpecialShadowTakes, nothing },
                { u"SHGame.AnimStateFire", EnterFire, TickFire, LeaveFire, FireHearsOfEnd, FireTakes, FireForbids, u"bAttackFinished" },
            };
            const std::u16string& cls = m.Program().Path(m.Use(&state)->type->id);
            for (const Act& one : kActs)
                if (cls == one.cls)
                    return &one;
            return nullptr;
        }

        ScriptObject* CameraOf(ScriptMachine& m, ScriptObject& person)
        {
            ScriptObject* const player = As(m, Field<ScriptObject*>(m, person, u"Controller"), u"Engine.PlayerController");
            return player ? As(m, Field<ScriptObject*>(m, *player, u"PlayerCamera"), u"SHGame.SHPlayerCamera") : nullptr;
        }
        bool IsPlayed(ScriptMachine& m, ScriptObject& person) // function 364
        {
            ScriptObject* const controller = Field<ScriptObject*>(m, person, u"Controller");
            return controller && Field<bool>(m, *controller, u"bIsPlayer");
        }
        bool WantsToMove(ScriptMachine& m, ScriptObject& person) // 82BE92A0
        {
            const Vector& wish = Field<Vector>(m, person, u"MoveVelocity");
            return MulAdd(wish.x, wish.x, wish.y * wish.y) > (Field<bool>(m, person, u"bNormalizedMoveVelocity") ? 0x1.47ae16p-9f : 25.0f);
        }
        bool CameraTurnsPerson(ScriptMachine& m, ScriptObject& person) // 82BE8570: function 352 of the way to look
        {
            constexpr const char16_t* kTurning[] = { u"SHGame.CameraModeStrafeLighter", u"SHGame.CameraModeStrafeLighterOTW" };
            ScriptObject* const camera = CameraOf(m, person);
            ScriptObject* const mode = camera ? ActiveMode(m, *camera) : nullptr;
            return mode && Among(ClassOf(m, *mode), kTurning);
        }
        // Function 1484, 82C15D40: somebody whose body keeps its direction while the legs go to the side
        bool Strafes(ScriptMachine& m, ScriptObject& person)
        {
            constexpr const char16_t* kStrafing[] = { // function 332 of a way to look
                u"SHGame.CameraModeFixed", u"SHGame.CameraModePushObject", u"SHGame.CameraModeStrafe", u"SHGame.CameraModeStrafeBogeyman", u"SHGame.CameraModeStrafeFire", u"SHGame.CameraModeStrafeFireOTW",
                u"SHGame.CameraModeStrafeFireZoom", u"SHGame.CameraModeStrafeFireZoomOTW", u"SHGame.CameraModeStrafeLighter", u"SHGame.CameraModeStrafeLighterOTW", u"SHGame.CameraModeStrafeOTW",
                u"SHGame.CameraModeStrafeZoom", u"SHGame.CameraModeStrafeZoomOTW", u"SHGame.CameraModeTrajectory"
            };
            ScriptObject* const mesh = TitleMesh(m, Field<ScriptObject*>(m, person, u"Mesh"));
            ScriptObject* const style = mesh ? StyleOf(m, *mesh) : nullptr;
            if (!style || !Field<bool>(m, *style, u"bIsStrafing"))
                return false;
            ScriptObject* const camera = CameraOf(m, person);
            if (!camera)
                return true;
            if (Field<ScriptArray>(m, *camera, u"CameraActors").count > 0 || Field<ScriptArray>(m, *camera, u"CameraPaths").count > 0) // 82B46888
                return false;
            ScriptObject* const mode = ActiveMode(m, *camera);
            return mode && Among(ClassOf(m, *mode), kStrafing);
        }

        void Ask(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject* action) // for an action of a state's own, which is used again and again
        {
            if (!action)
                throw ScriptError("a state without the action that it asks for");
            SetStatus(m, *action, ActionStatus::New);
            DoAction(m, state, mesh, action);
        }

        // Function 1480, 82C15BE8: somebody with nothing below them starts to fall.
        bool Falls(ScriptMachine& m, EngineState& state, ScriptObject& person)
        {
            constexpr uint8_t kFalling = 2;
            constexpr float kDeep = 50.0f;
            if (Field<uint8_t>(m, person, u"Physics") != kFalling || HasGround(m, state, person, kDeep))
                return false;
            ScriptObject* const mesh = As(m, Field<ScriptObject*>(m, person, u"Mesh"), u"OurGameAnim.AnimSkelMeshComponent");
            if (!mesh)
                return false;
            Ask(m, state, *mesh, Field<ScriptObject*>(m, person, u"FallAction"));
            Vector& velocity = Field<Vector>(m, person, u"Velocity");
            const float slowest = -Field<float>(m, person, u"FallingThreshold");
            velocity = { velocity.x * 0.5f, velocity.y * 0.5f, velocity.z - slowest >= 0.0f ? slowest : velocity.z };
            return true;
        }

        // Along the ground, with a length of 1, or none
        Vector FlatUnit(const Vector& v)
        {
            const float squared = MulAdd(v.x, v.x, v.y * v.y);
            if (squared == 1.0f)
                return v.z == 0.0f ? v : Vector{ v.x, v.y, 0.0f };
            if (squared < 0x1.5798eep-27f)
                return {};
            const float scale = float(1.0 / std::sqrt(double(squared)));
            return { v.x * scale, v.y * scale, 0.0f };
        }
        Vector Ahead(const Rotator& r) // 8234FF38
        {
            const auto row = Matrix::FromRotationAndOrigin(r, {}).m[0];
            return { row[0], row[1], row[2] };
        }

        float DegreesTo(const Rotator& from, const Rotator& to) // 82B91F78: how far to turn, to the right if positive
        {
            const auto near = [](uint32_t angle) { return int32_t(int16_t(uint16_t(angle))); };
            return float(near(uint32_t(near(uint32_t(to.yaw))) - uint32_t(near(uint32_t(from.yaw))))) * 0x1.68p-8f;
        }
        void TurnTo(ScriptMachine& m, EngineState& state, ScriptObject& person, const Rotator& to) { MoveActor(m, state, person, {}, to); } // 826BF0B8

        // ---- Turning on the spot (SHGame.AnimStateStand) ----

        bool IsTurning(uint8_t turn) { return turn != kStill && turn != kSliding; } // so that nothing else can begin

        Members TurnOf(ScriptMachine& m, ScriptObject& stand) { return Inside(m, stand, u"StandTurnInfo"); }

        bool Turns(ScriptMachine& m, ScriptObject* action) // 82BE9E78: actions that are done facing something
        {
            return action && (Is(m, *action, u"SHGame.PawnActionTurn") || Is(m, *action, u"SHGame.PawnActionBlockStart") || Is(m, *action, u"SHGame.PawnActionAttack"));
        }

        // Function 348 of an attack: where it goes to. 82BA2798, 82BA24B8
        Vector AimOf(ScriptMachine& m, const EngineState& state, ScriptObject& attack)
        {
            if (!Is(m, attack, u"SHGame.PawnActionAttack"))
                throw NotWritten("where an unusual attack goes to");
            ScriptObject* const target = Field<ScriptObject*>(m, attack, u"m_Target");
            if (Is(m, attack, u"SHGame.PawnActionAttackStandard") && Field<uint8_t>(m, attack, u"m_Type") == 0)
                if (ScriptObject* other = As(m, target, u"SHGame.SHPawn"))
                {
                    ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, *other, u"Mesh"));
                    if (!mesh)
                        throw ScriptError("an attack on somebody without a body");
                    if (Matrix at; SocketOnMesh(m, state, *mesh, u"FireAttackWeakSpot", at))
                        return { at.m[3][0], at.m[3][1], at.m[3][2] };
                }
            Vector& place = Field<Vector>(m, attack, u"m_TargetPosition");
            if (target)
            {
                const Vector &way = Field<Vector>(m, *target, u"Velocity"), &from = Field<Vector>(m, *target, u"Location");
                const float time = Field<float>(m, attack, u"m_PredictionTime");
                place = { from.x + way.x * time, from.y + way.y * time, way.z * time + from.z };
            }
            return place;
        }
        Vector DirectionOf(ScriptMachine& m, const EngineState& state, ScriptObject& person, ScriptObject& action) // 82BE9F48
        {
            if (Is(m, action, u"SHGame.PawnActionTurn"))
                return FlatUnit(Field<Vector>(m, action, u"m_DesiredDirection"));
            if (Is(m, action, u"SHGame.PawnActionBlockStart"))
                return FlatUnit(Field<Vector>(m, action, u"m_Direction"));
            const Vector at = AimOf(m, state, action), from = Field<Vector>(m, person, u"Location");
            return FlatUnit({ at.x - from.x, at.y - from.y, at.z - from.z });
        }

        void StartTurn(ScriptMachine& m, EngineState& state, ScriptObject& person, const TurnWish& wish)
        {
            const Members& turn = wish.turn;
            uint8_t& kind = turn.Get<uint8_t>(u"TurnState");
            Rotator& target = turn.Get<Rotator>(u"TargetRotation");
            float& angle = turn.Get<float>(u"TurnAngle");
            kind = kStill, turn.Get<float>(u"TurnTime2Go") = angle = 0.0f, turn.Get<ScriptName>(u"TurnTreeName") = turn.Get<ScriptName>(u"TurnLinkName") = {};
            if (!wish.tree)
                return;
            const Rotator& now = Field<Rotator>(m, person, u"Rotation");
            const bool asked = Turns(m, wish.action);
            target = { 0, !asked && wish.to ? wish.to->yaw : ToRotator(asked ? DirectionOf(m, state, person, *wish.action) : Field<Vector>(m, person, u"BodyDirection")).yaw, 0 };
            if (!asked && !wish.to && wish.strafes && !wish.moves && !wish.slides && std::fabs(DegreesTo(now, target)) < 45.0f)
                return;
            angle = DegreesTo(now, target);
            turn.Get<float>(u"TurnTime2Go") = std::fabs(angle) * 1.0f * wish.time * 0x1.6c16c2p-8f; // 1 / 180
            if (std::fabs(angle) > Field<float>(m, person, u"AnimatedTurnAngleLimit") && !wish.slides)
            {
                const ScriptName name = wish.link == ScriptName{} ? Named(m, u"Turn") : wish.link;
                if (const int32_t child = ChildNamed(m, *wish.tree, name); child != -1)
                {
                    kind = angle > 0.0f ? (angle > 90.0f ? kFarRight : kRight) : (angle < -90.0f ? kFarLeft : kLeft);
                    std::vector<ScriptObject*> nodes;
                    for (ScriptObject* one : NodesBelow(m, Children(m, *wish.tree).Node(child)))
                        if (Is(m, *one, u"OurGameAnim.AnimNodeBlendTurn"))
                            nodes.push_back(one);
                    if (!nodes.empty())
                    {
                        for (ScriptObject* one : nodes)
                            Field<Vector>(m, *one, u"TurnDirection") = Ahead(target);
                        PlayOnBranch(m, state, *wish.tree, child, kPlainStep, false, false, false);
                        turn.Get<ScriptName>(u"TurnTreeName") = Field<ScriptName>(m, *wish.tree, u"NodeName"), turn.Get<ScriptName>(u"TurnLinkName") = name;
                        return;
                    }
                }
            }
            if ((wish.may_slide || wish.slides) && std::fabs(angle) > 0.1f)
            {
                kind = kSliding;
                return;
            }
            TurnTo(m, state, person, target);
            if (asked)
                Finish(m, wish.action);
        }

        void StartStandingTurn(ScriptMachine& m, EngineState& state, ScriptObject& stand, bool strafes, bool moves, bool slides) // 82BE9528
        {
            const Whose who = WhoseIs(m, stand);
            ScriptObject* const mesh = TitleMesh(m, who.mesh);
            if (!who || !mesh)
                throw ScriptError("somebody without a body turns");
            if (ScriptObject* style = Field<ScriptObject*>(m, *mesh, u"LocomotionStyle"); style && style == ClassObject(m, m.Program().Find(u"SHGame.LocomotionStyleBlindFire"))) // 82B41B10
                return;
            Field<bool>(m, stand, u"bTurnEndNotify") = false;
            TurnWish wish{ TurnOf(m, stand), Field<ScriptObject*>(m, stand, u"StandTreeNode"), ActionOf(m, *who.stage), Field<float>(m, stand, u"TurnTime"), strafes, moves, Field<bool>(m, stand, u"bAllowSlidingTurn"), slides };
            if (wish.action && IsOver(m, *wish.action))
                wish.action = nullptr;
            StartTurn(m, state, *who.person, wish);
            constexpr uint32_t kTurns = 30;
            if (wish.turn.Get<uint8_t>(u"TurnState") != kStill) // a person who turns is in a state of its own
                SetPawnState(m, *who.person, kTurns, true, nullptr);
        }

        // 82BE9BA8: true if the turn is over
        bool GoOnTurning(ScriptMachine& m, EngineState& state, ScriptObject& person, const Members& turn, float seconds)
        {
            float& left = turn.Get<float>(u"TurnTime2Go");
            if (turn.Get<uint8_t>(u"TurnState") != kSliding)
            {
                const float rest = left - seconds;
                left = rest >= 0.0f ? rest : 0.0f;
                return false;
            }
            if (seconds >= left)
            {
                TurnTo(m, state, person, turn.Get<Rotator>(u"TargetRotation"));
                left = 0.0f;
                return true;
            }
            TurnTo(m, state, person, BetweenTurns(Field<Rotator>(m, person, u"Rotation"), turn.Get<Rotator>(u"TargetRotation"), seconds / left));
            left = left - seconds;
            return false;
        }

        void EndTurn(ScriptMachine& m, ScriptObject& stand) // 82BE9680
        {
            const Whose who = WhoseIs(m, stand);
            if (!who)
                throw ScriptError("nobody turns");
            constexpr uint32_t kTurns = 30;
            TurnOf(m, stand).Get<uint8_t>(u"TurnState") = kStill;
            SetPawnState(m, *who.person, kTurns, false, nullptr);
            Field<Vector>(m, *who.person, u"BodyDirection") = Ahead(Field<Rotator>(m, *who.person, u"Rotation"));
            if (ScriptObject* action = ActionOf(m, *who.stage); Turns(m, action))
                Finish(m, action);
        }

        // ---- Standing ----

        void ShowStanding(ScriptMachine& m, EngineState& state, ScriptObject& stand) // 82BE9400
        {
            const ScriptName name{ m.World().Names().Index(u"Stand"), 0 };
            ScriptObject* const tree = Field<ScriptObject*>(m, stand, u"StandTreeNode");
            if (!tree)
                throw ScriptError("somebody stands without an animation for it");
            const Children children(m, *tree);
            ScriptObject* const stage = As(m, FirstAbove(m, *tree), u"OurGameAnim.AnimStageNode");
            const int32_t now = stage && LastBranch(m, *stage) == tree ? Field<int32_t>(m, *tree, u"ActiveChildIndex") : -1;
            if (now >= 0 && now < children.Count() && children[now].Get<ScriptName>(u"Name") == name)
                return;
            PlayOnBranch(m, state, *tree, ChildNamed(m, *tree, name), kPlainStep, true, false, false); // function 472
            if (ScriptObject* mesh = TitleMesh(m, WhoseIs(m, stand).mesh))
                LetLook(m, *mesh, false);
        }

        bool ShowsFirst(ScriptMachine& m, ScriptObject& stage, ScriptName branch)
        {
            ScriptObject* const last = LastBranch(m, stage);
            return last && Field<ScriptName>(m, *last, u"NodeName") == branch && Field<int32_t>(m, *last, u"ActiveChildIndex") == 0;
        }

        // 82BDBD90: `into` the step, as a part of it, if the animation was not to be seen yet. False if it goes on already.
        bool ShowMoving(ScriptMachine& m, EngineState& state, ScriptObject& stage, float into)
        {
            const ScriptName name = Named(m, u"Move");
            if (ShowsFirst(m, stage, name))
                return false;
            ScriptObject* const branch = BranchNamed(m, stage, name);
            if (!branch)
                return false;
            const bool fresh = double(Field<float>(m, *branch, u"NodeTotalWeight")) < kLittle;
            PlayOnBranch(m, state, *branch, 0, kPlainStep, fresh, true, false);
            if (fresh && into > 0.0f)
            {
                GoToPart(m, state, *branch, 0, std::min(into, 1.0f), false);
            }
            return true;
        }

        // Function 416 of a standing person, 82BE92F0: goes, if they want to. `shows`: with the animation at once.
        bool Go(ScriptMachine& m, EngineState& state, ScriptObject& stand, bool shows, float into)
        {
            if (Is(m, stand, u"SHGame.AnimStateStandMiner")) // 82BEA370: now and then only
            {
                float& since = Field<float>(m, stand, u"CurrentTime");
                if (since < Field<float>(m, stand, u"StepDelay"))
                    return false;
                since = 0.0f;
            }
            const Whose who = WhoseIs(m, stand);
            if (!who || !WantsToMove(m, *who.person))
                return false;
            if (IsPlayed(m, *who.person))
            {
                TryWalking(m, state, *who.person, 0.0f);
                if (!WantsToMove(m, *who.person))
                    return false;
            }
            if (shows)
                ShowMoving(m, state, *who.stage, into);
            Ask(m, state, *who.mesh, Field<ScriptObject*>(m, stand, u"MoveAction"));
            return true;
        }

        // Whether somebody who turns may go already: they have wanted to for a while, and not back to where they come from.
        bool MayGo(ScriptMachine& m, ScriptObject& stand, ScriptObject& person)
        {
            if (Strafes(m, person))
                return true;
            const Vector way = FlatUnit(Field<Vector>(m, person, u"MoveVelocity")), ahead = Ahead(TurnOf(m, stand).Get<Rotator>(u"TargetRotation"));
            return Field<float>(m, stand, u"PawnMovingTime") > 0.3f && !(MulAdd(ahead.x, way.x, MulAdd(ahead.z, way.z, ahead.y * way.y)) < -1.0f);
        }
        float IntoStep(uint8_t turn) { return turn == kRight || turn == kFarRight ? 0.5f : 0.0f; } // with the other foot after a turn to the right

        void TickStand(ScriptMachine& m, EngineState& state, ScriptObject& stand, float seconds) // 82BE86A8
        {
            if (Is(m, stand, u"SHGame.AnimStateStandMiner")) // 82BEA360
                Field<float>(m, stand, u"CurrentTime") += seconds;
            const Whose who = WhoseIs(m, stand);
            ScriptObject* const mesh = TitleMesh(m, who.mesh);
            if (!who || !mesh || Falls(m, state, *who.person))
                return;
            ScriptObject& person = *who.person;
            const bool moves = WantsToMove(m, person), strafes = Strafes(m, person);
            if (moves)
                if (ScriptObject* style = StyleOf(m, *mesh); style && Field<bool>(m, *style, u"bNoTurning") && Go(m, state, stand, false, 0.0f))
                    return;
            float& time = Field<float>(m, stand, u"PawnMovingTime");
            time = moves ? time + seconds : 0.0f;
            const Members turn = TurnOf(m, stand);
            const uint8_t& kind = turn.Get<uint8_t>(u"TurnState");
            if (kind == kStill)
            {
                StartStandingTurn(m, state, stand, strafes, moves, CameraTurnsPerson(m, person));
                if (!IsTurning(kind))
                {
                    if (Go(m, state, stand, false, 0.0f))
                        return;
                    ShowStanding(m, state, stand);
                }
            }
            if (kind == kStill)
                return;
            if (GoOnTurning(m, state, person, turn, seconds))
                return EndTurn(m, stand);
            if ((kind == kSliding || Field<bool>(m, stand, u"bTurnEndNotify")) && MayGo(m, stand, person))
                Go(m, state, stand, true, IntoStep(kind));
        }

        void LeaveStand(ScriptMachine& m, ScriptObject& stand) // 82BE8B60
        {
            const Whose who = WhoseIs(m, stand);
            if (!who.stage)
                throw ScriptError("a state that is on no stage");
            Finish(m, ActionOf(m, *who.stage));
            if (!who)
                return;
            constexpr uint32_t kTurns = 30;
            SetPawnState(m, *who.person, kTurns, false, nullptr);
            Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = 2, Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 0;
            if (ScriptObject* body = TitleMesh(m, Field<ScriptObject*>(m, *who.person, u"Mesh")))
                SetLeftHand(m, *body, false, false);
        }

        int32_t ChildOf(ScriptMachine& m, ScriptObject& branch, ScriptObject& node)
        {
            int32_t child = -1;
            return BranchAbove(m, node, child) == &branch ? child : -1;
        }
        ScriptName LinkTo(ScriptMachine& m, ScriptObject& branch, ScriptObject& node)
        {
            const int32_t child = ChildOf(m, branch, node);
            return child >= 0 ? Children(m, branch)[child].Get<ScriptName>(u"Name") : ScriptName{};
        }
        bool IsEndOfTurn(ScriptMachine& m, const Members& turn, ScriptObject& branch, ScriptObject& node)
        {
            return IsTurning(turn.Get<uint8_t>(u"TurnState")) && Field<ScriptName>(m, branch, u"NodeName") == turn.Get<ScriptName>(u"TurnTreeName") && LinkTo(m, branch, node) == turn.Get<ScriptName>(u"TurnLinkName");
        }

        void StandHearsOfEnd(ScriptMachine& m, EngineState& state, ScriptObject& stand, ScriptObject& branch, ScriptObject& node) // 82BE8C30
        {
            if (!IsEndOfTurn(m, TurnOf(m, stand), branch, node))
                return;
            EndTurn(m, stand);
            const Whose who = WhoseIs(m, stand);
            if (who && MayGo(m, stand, *who.person) && Go(m, state, stand, true, 0.0f)) // the turn is over, so that it does not say which foot
                return;
            ShowStanding(m, state, stand);
        }

        // ---- Moving (SHGame.AnimStateMove) ----

        // Function 284 of what makes a coat swing, 82C2C4F8
        void SwingCoat(ScriptMachine& m, ScriptObject& person, float to)
        {
            ScriptObject* const effect = Is(m, person, u"SHGame.SHPlayerPawn") ? Field<ScriptObject*>(m, person, u"ClothEffect") : nullptr;
            if (!effect)
                return;
            float& now = Field<float>(m, *effect, u"ClothMaterialParameter");
            if (to == now)
                return;
            now = to;
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, person, u"Mesh"));
            if (!mesh)
                throw ScriptError("a coat without a body");
            const ScriptArray& own = Field<ScriptArray>(m, *mesh, u"Materials");
            ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, *mesh, u"SkeletalMesh"));
            for (int32_t i = 0; i < own.count; i++)
            {
                ScriptObject* material = At(own, i); // 82709620
                if (!material && shape)
                    if (const ScriptArray& usual = Field<ScriptArray>(m, *shape, u"Materials"); i < usual.count)
                        material = At(usual, i);
                if (As(m, material, u"Engine.MaterialInstanceConstant"))
                    SetMaterialNumber(m, *material, { m.World().Names().Index(u"codeClothShift"), 0 }, to);
            }
        }

        void TickMove(ScriptMachine& m, EngineState& state, ScriptObject& move, float seconds) // 82BDB6F0
        {
            const Whose who = WhoseIs(m, move);
            ScriptObject* const mesh = TitleMesh(m, who.mesh);
            if (!who || !mesh || Falls(m, state, *who.person))
                return;
            ScriptObject& person = *who.person;
            const auto stop = [&] { Ask(m, state, *who.mesh, Field<ScriptObject*>(m, move, u"StandAction")); }; // 82BDBD10
            const bool played = IsPlayed(m, person);
            if (played && WantsToMove(m, person))
                TryWalking(m, state, person, seconds);
            if (!WantsToMove(m, person))
                return stop();
            Vector& body = Field<Vector>(m, person, u"BodyDirection");
            if (!Strafes(m, person))
                body = FlatUnit(Field<Vector>(m, person, u"MoveVelocity"));
            const Rotator to{ 0, ToRotator(body).yaw, 0 };
            const Rotator now = Field<Rotator>(m, person, u"Rotation");
            const float rate = Field<float>(m, move, u"RotationRate");
            if (played)
                TurnTo(m, state, person, BetweenTurns(now, to, seconds < rate ? seconds / rate : 1.0f));
            else
            {
                const float angle = std::fabs(DegreesTo(now, to)), time = angle * rate * 0x1.6c16c2p-8f;
                if (angle > 80.0f) // better turn on the spot
                    return stop();
                TurnTo(m, state, person, BetweenTurns({ 0, now.yaw, 0 }, to, seconds < time ? seconds / time : 1.0f));
            }
            if (ShowMoving(m, state, *who.stage, 0.0f))
            {
                constexpr uint8_t kWalking = 1;
                LetLook(m, *mesh, false);
                SetPhysics(m, state, person, kWalking);
            }
            ScriptObject* const tree = Field<ScriptObject*>(m, *who.mesh, u"Animations");
            if (!Is(m, person, u"SHGame.SHPlayerPawn") || !tree)
                return;
            // The coat swings with the steps.
            const ScriptName steps{ m.World().Names().Index(u"Locomotion"), 0 };
            const ScriptArray& groups = Field<ScriptArray>(m, *tree, u"AnimGroups");
            for (int32_t i = 0; i < groups.count; i++)
                if (const Members group = InList(m, *tree, u"AnimGroups", groups, i); group.Get<ScriptName>(u"GroupName") == steps)
                    if (Field<ScriptObject*>(m, person, u"ClothEffect"))
                        return SwingCoat(m, person, float(Sin(double(float(double(group.Get<float>(u"SynchPctPosition")) * 6.283185307179586)))));
        }

        void LeaveMove(ScriptMachine& m, ScriptObject& move) // 82BDBBA0
        {
            const Whose who = WhoseIs(m, move);
            if (!who)
                return;
            Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = 2, Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 0;
            SwingCoat(m, *who.person, 0.0f);
            if (ScriptObject* body = TitleMesh(m, Field<ScriptObject*>(m, *who.person, u"Mesh")))
                SetLeftHand(m, *body, false, false);
        }

        // ---- On the way from one state to another (OurGameAnim.AnimStatePlay) ----

        bool HasArrived(ScriptMachine& m, ScriptObject& way) // function 408, 82A86C70
        {
            if (ClassOf(m, way) == u"OurGameAnim.AnimStatePlay")
                return Field<bool>(m, way, u"bAnimFinished");
            if (const Act* act = ActOf(m, way)) // 82BAC420, 823CF970; 82BC4D20
                return act->over ? Field<bool>(m, way, act->over) : Field<uint8_t>(m, way, u"InternalState") == 0;
            throw NotWritten("an unusual way from one state to another");
        }
        bool TakesOnTheWay(ScriptMachine& m, EngineState& state, ScriptObject& way, ScriptObject* action) // function 412, 82A9CB88: only to refuse it
        {
            if (const Act* act = ActOf(m, way))
                return act->takes && act->takes(m, state, way, action); // 82882AD0: never
            if (!Field<bool>(m, way, u"bRejectActions"))
                return false;
            if (Field<bool>(m, way, u"bFailActions"))
            {
                if (!action)
                    throw ScriptError("nothing is refused on the way");
                Finish(m, action, false);
            }
            return true;
        }
        void LeavePlay(ScriptMachine& m, ScriptObject& way) // 82A9CA80
        {
            ScriptObject* const stage = Field<ScriptObject*>(m, way, u"m_AnimStageNode");
            if (Field<bool>(m, way, u"bSetSuccessToAction"))
            {
                if (!stage)
                    throw ScriptError("a state that is on no stage");
                if (ScriptObject* action = ActionOf(m, *stage); action && !IsOver(m, *action))
                    Finish(m, action);
            }
            ScriptObject* const mesh = stage ? As(m, Field<ScriptObject*>(m, *stage, u"SkelComponent"), u"OurGameAnim.AnimSkelMeshComponent") : nullptr;
            ScriptObject* const person = mesh ? As(m, Field<ScriptObject*>(m, *mesh, u"Owner"), u"Engine.Pawn") : nullptr;
            if (!person)
                return;
            if (Field<uint8_t>(m, way, u"CollideWorld"))
                Field<bool>(m, *person, u"bCollideWorld") = true;
            if (Field<uint8_t>(m, way, u"CollideActors")) // though its beginning is about bBlockActors
                Field<bool>(m, *person, u"bCollideActors") = true;
            if (Field<uint8_t>(m, way, u"RootMotionMode"))
                Field<uint8_t>(m, *mesh, u"RootMotionMode") = 2;
            if (Field<uint8_t>(m, way, u"RootMotionRotationMode"))
                Field<uint8_t>(m, *mesh, u"RootMotionRotationMode") = 0;
        }
        void PlayHearsOfEnd(ScriptMachine& m, ScriptObject& way, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82A9CBF0
        {
            if (&stage == Field<ScriptObject*>(m, way, u"m_AnimStageNode") && &branch == Field<ScriptObject*>(m, way, u"AnimSubTreeNode") && LinkTo(m, branch, node) == Field<ScriptName>(m, way, u"LinkName"))
                Field<bool>(m, way, u"bAnimFinished") = true;
        }

        // ---- All states ----

        enum class Kind
        {
            Volatile, // one that only waits for actions
            Play,     // a way from one state to another that takes as long as an animation
            Stand,
            Move,
            Block,
            Act, // one of those that a person leaves again, and a ride
        };
        Kind KindOf(ScriptMachine& m, ScriptObject& state)
        {
            const std::u16string& cls = ClassOf(m, state);
            if (cls == u"OurGameAnim.AnimStateVolatile" || cls == u"SHGame.AnimStateBackgroundAdditiveDamage" || cls == u"SHGame.AnimStateMinerDamage")
                return Kind::Volatile;
            if (cls == u"OurGameAnim.AnimStatePlay")
                return Kind::Play;
            if (cls == u"SHGame.AnimStateStand" || cls == u"SHGame.AnimStateStandMiner")
                return Kind::Stand;
            if (cls == u"SHGame.AnimStateMove")
                return Kind::Move;
            if (cls == u"SHGame.AnimStateBlock")
                return Kind::Block;
            if (ActOf(m, state))
                return Kind::Act;
            throw NotWritten("what a person does in an " + std::string(cls.begin() + ptrdiff_t(cls.find(u'.') + 1), cls.end()));
        }
        void Tick(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // function 308
        {
            switch (KindOf(m, state))
            {
            case Kind::Stand: return TickStand(m, engine, state, seconds);
            case Kind::Move: return TickMove(m, engine, state, seconds);
            case Kind::Block: return TickBlock(m, engine, state, seconds);
            case Kind::Act:
                if (const Act& act = *ActOf(m, state); act.tick)
                    act.tick(m, engine, state, seconds);
                return;
            case Kind::Play:
            case Kind::Volatile: return;
            }
        }
        void Leave(ScriptMachine& m, EngineState& engine, ScriptObject& state) // function 332
        {
            switch (KindOf(m, state))
            {
            case Kind::Stand: return LeaveStand(m, state);
            case Kind::Move: return LeaveMove(m, state);
            case Kind::Block: return LeaveBlock(m, engine, state);
            case Kind::Act: return ActOf(m, state)->leave(m, engine, state);
            case Kind::Play: return LeavePlay(m, state);
            case Kind::Volatile: return;
            }
        }

        // Function 416 of a way: whether an action may begin it. What a stage above does already, the ones below do not do too.
        bool MayBegin(ScriptMachine& m, ScriptObject& way, ScriptObject& action)
        {
            const std::u16string& cls = ClassOf(m, way);
            if (cls == u"SHGame.AnimStatePickUp")
                return PickUpMayBegin(m, way, action);
            if (cls == u"SHGame.AnimStateDamage")
                return DamageMayBegin(m, way);
            if (cls == u"SHGame.AnimStateAttack")
                return AttackMayBegin(m, action);
            if (cls == u"SHGame.AnimStateFire")
                return FireMayBegin(m, action);
            const bool gesture = cls == u"SHGame.AnimStateGesture" && Is(m, action, u"SHGame.PawnActionGesture"); // 82BD6370
            if (!gesture && cls != u"SHGame.AnimStateDrop") // 82BD3DF0
                return true;
            ScriptObject* const above = StageAbove(m, *Field<ScriptObject*>(m, way, u"m_AnimStageNode"));
            if (gesture && Field<bool>(m, action, u"bFullBodyAnim") != !above) // the whole body or, on the other stages, a part
                return false;
            return !above || !AboveDoes(m, *above, action);
        }

        // 82A9DCE0: the state that an action leads to from this one, by the first way out that it fits, and what is played `on_the_way`. False if there is none.
        bool FindNext(ScriptMachine& m, ScriptObject& state, ScriptObject* action, ScriptObject*& next, ScriptObject*& on_the_way)
        {
            const ScriptArray &asked = Field<ScriptArray>(m, state, u"m_SupportedRequest"), &ways = Field<ScriptArray>(m, state, u"m_OutputStates");
            bool found = false;
            for (int32_t i = asked.count; i-- > 0;)
            {
                ScriptObject* const to = i < ways.count ? At(ways, i) : nullptr;
                if (!to || !action || !IsExactly(m, *action, At(asked, i)))
                    continue;
                if (Is(m, *to, u"OurGameAnim.AnimStateVolatile"))
                    next = to, found = true;
                else if (Is(m, *to, u"OurGameAnim.AnimStateTransition") && MayBegin(m, *to, *action))
                    if (ScriptObject* end = As(m, Field<ScriptObject*>(m, *to, u"m_NextState"), u"OurGameAnim.AnimStateVolatile"))
                        next = end, on_the_way = to, found = true;
            }
            return found;
        }

        // Function 408 of a state: false if it has no use for an action. `next`: where that leads to, if anywhere. `later`: it has to wait.
        bool Accept(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action, ScriptObject*& next, ScriptObject*& on_the_way, bool& later)
        {
            const Kind kind = KindOf(m, state);
            if (Is(m, state, u"SHGame.AnimStateBackgroundAdditiveDamage"))
                return FlinchInPassing(m, engine, state, action);
            if (Is(m, state, u"SHGame.AnimStateMinerDamage"))
                return MinerFlinches(m, engine, state, action);
            if (kind == Kind::Block && BlockKeeps(m, state, action))
                return false; // the original says so, though the turn will be made
            if (const bool crawls = Is(m, state, u"SHGame.AnimStateMinerCrawl"); crawls || Is(m, state, u"SHGame.AnimStateLocomotion"))
            {
                const WalkerSays says = crawls ? MinerCrawlAnswers(m, engine, state, action) : LocomotionAnswers(m, engine, state, action);
                later = says == WalkerSays::Later;
                return says == WalkerSays::Ask && FindNext(m, state, action, next, on_the_way);
            }
            if (const Act* act = kind == Kind::Act ? ActOf(m, state) : nullptr; act && act->takes && act->takes(m, engine, state, action)) // on a ride
                return true;
            if (action && (kind == Kind::Stand || kind == Kind::Move) && Is(m, *action, u"SHGame.PawnActionSetLocomotionStyle"))
            {
                if (ScriptObject* mesh = TitleMesh(m, WhoseIs(m, state).mesh))
                    SetStyle(m, engine, *mesh, Field<ScriptObject*>(m, *action, u"Style"));
                Finish(m, action);
                return true;
            }
            if (action && kind == Kind::Stand) // 82BE9038
            {
                const bool turning = IsTurning(TurnOf(m, state).Get<uint8_t>(u"TurnState"));
                const Whose who = WhoseIs(m, state);
                if (Is(m, *action, u"SHGame.PawnActionTurn"))
                {
                    if (turning)
                        Finish(m, action, false);
                    else
                    {
                        if (!who)
                            throw ScriptError("nobody is asked to turn");
                        Finish(m, ActionOf(m, *who.stage));
                        Begin(m, *who.stage, *action);
                        StartStandingTurn(m, engine, state, false, false, CameraTurnsPerson(m, *who.person));
                    }
                    return true;
                }
                if (turning && Is(m, *action, u"SHGame.PawnActionAttackStandard") && Field<uint8_t>(m, *action, u"m_Type") == 0)
                {
                    if (!who)
                        throw ScriptError("nobody is asked to attack");
                    if (!Strafes(m, *who.person))
                    {
                        Finish(m, action, false);
                        return true;
                    }
                }
            }
            return FindNext(m, state, action, next, on_the_way);
        }

        // A stage has come to the end of its way. False if that leads nowhere.
        bool Arrive(ScriptMachine& m, EngineState& state, ScriptObject& stage, bool forgets)
        {
            ScriptObject *&way = Field<ScriptObject*>(m, stage, u"m_TransitionState"), *&pending = Field<ScriptObject*>(m, stage, u"m_PendingState"), *&active = Field<ScriptObject*>(m, stage, u"m_ActiveState");
            Leave(m, state, *way);
            Field<ScriptObject*>(m, stage, u"m_PreviousState") = Field<ScriptObject*>(m, stage, u"m_PreviousTransition") = way;
            way = nullptr;
            active = As(m, pending, u"OurGameAnim.AnimStateVolatile");
            if (forgets)
                pending = nullptr;
            if (!active)
                return false;
            EnterState(m, state, *active);
            return true;
        }

        void EndStage(ScriptMachine& m, EngineState& engine, ScriptObject& stage) // function 476, 82A9BF30
        {
            ScriptObject *&active = Field<ScriptObject*>(m, stage, u"m_ActiveState"), *&way = Field<ScriptObject*>(m, stage, u"m_TransitionState");
            for (ScriptObject* one : { way, active }) // function 396: most states do nothing
                if (one && Is(m, *one, u"SHGame.AnimStateTrajectory"))
                    DieOnPath(m, engine, *one);
                else if (one && Is(m, *one, u"SHGame.AnimStateSlide")) // 82BE4C60
                    DieSliding(m, engine, *one);
            const ScriptArray& queue = Field<ScriptArray>(m, stage, u"m_ActionQueue");
            for (int32_t i = 0; i < queue.count; i++)
                Finish(m, At(queue, i), false);
            ResizeArray(ElementOf(m, stage, u"m_ActionQueue"), Field<ScriptArray>(m, stage, u"m_ActionQueue"), 0);
            Field<ScriptObject*>(m, stage, u"m_PreviousState") = active, Field<ScriptObject*>(m, stage, u"m_PreviousTransition") = way;
            active = way = nullptr, Field<ScriptObject*>(m, stage, u"m_PendingState") = nullptr;
            ScriptObject*& action = ActionOf(m, stage);
            if (action && !IsOver(m, *action))
                Finish(m, action, false);
            action = nullptr;
        }
        void ForgetIgnored(ScriptMachine& m, ScriptObject& mesh)
        {
            for (const char16_t* list : { u"IgnoreBlockingActors", u"IgnoreBlockingClasses" })
                ResizeArray(ElementOf(m, mesh, list), Field<ScriptArray>(m, mesh, list), 0);
        }
        // The state that a stage begins with, if it has a plan of states
        ScriptObject* InitialState(ScriptMachine& m, ScriptObject& stage, bool of_transition)
        {
            ScriptObject* const graph = Field<ScriptObject*>(m, stage, u"m_AnimGraph");
            ScriptObject* first = graph ? Field<ScriptObject*>(m, *graph, u"m_InitialState") : nullptr;
            if (ScriptObject* on_the_way = of_transition ? As(m, first, u"OurGameAnim.AnimStateTransition") : nullptr)
                first = Field<ScriptObject*>(m, *on_the_way, u"m_NextState");
            return As(m, first, u"OurGameAnim.AnimStateVolatile");
        }
        void BeginStages(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool of_transitions)
        {
            for (ScriptObject* stage = FirstStage(m, mesh); stage; stage = StageBelow(m, *stage))
                if (ScriptObject* first = InitialState(m, *stage, of_transitions))
                {
                    Field<ScriptObject*>(m, *stage, u"m_ActiveState") = first;
                    EnterState(m, state, *first);
                }
        }
    }

    void EnterStand(ScriptMachine& m, EngineState& state, ScriptObject& stand)
    {
        TurnOf(m, stand).Get<uint8_t>(u"TurnState") = kStill;
        Field<bool>(m, stand, u"bTurnEndNotify") = false, Field<float>(m, stand, u"PawnMovingTime") = 0.0f;
        const Whose who = WhoseIs(m, stand);
        if (!who)
            return;
        Field<ScriptObject*>(m, stand, u"StandTreeNode") = BranchNamed(m, *who.stage, Is(m, stand, u"SHGame.AnimStateStandMiner") ? Field<ScriptName>(m, stand, u"m_Name") : ScriptName{ m.World().Names().Index(u"Stand"), 0 }); // function 412
        Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = 3, Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 1; // the person goes where the root bone does
        if (ScriptObject* action = ActionOf(m, *who.stage))
        {
            if (Is(m, *action, u"SHGame.PawnActionStand"))
                Finish(m, action);
            if (Turns(m, action) && !IsOver(m, *action))
                StartStandingTurn(m, state, stand, false, false, CameraTurnsPerson(m, *who.person));
        }
        if (ScriptObject* body = TitleMesh(m, Field<ScriptObject*>(m, *who.person, u"Mesh")))
            SetLeftHand(m, *body, true, false);
    }

    void EnterStandMiner(ScriptMachine& m, EngineState& state, ScriptObject& stand)
    {
        constexpr uint32_t kOnCeiling = 22;
        constexpr std::pair<const char16_t*, uint32_t> kStands[] = { { u"Stand", 19 }, { u"StandLow", 20 }, { u"Crouch", 21 } };
        EnterStand(m, state, stand);
        const Whose who = WhoseIs(m, stand);
        if (!who)
            return;
        SetPawnState(m, *who.person, kOnCeiling, false, nullptr);
        for (const auto& [name, one] : kStands)
            SetPawnState(m, *who.person, one, Field<ScriptName>(m, stand, u"m_Name") == Named(m, name), nullptr);
        Finish(m, ActionOf(m, *who.stage));
    }

    void EnterMove(ScriptMachine& m, ScriptObject& move)
    {
        const Whose who = WhoseIs(m, move);
        if (!who.mesh || !As(m, Field<ScriptObject*>(m, *who.mesh, u"Owner"), u"Engine.Pawn"))
            return;
        Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = 3, Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 0;
        if (ScriptObject* body = TitleMesh(m, Field<ScriptObject*>(m, *Field<ScriptObject*>(m, *who.mesh, u"Owner"), u"Mesh")))
            SetLeftHand(m, *body, true, false);
    }

    bool Process(ScriptMachine& m, EngineState& state, ScriptObject& stage, ScriptObject* given)
    {
        ScriptObject* const mesh = As(m, Field<ScriptObject*>(m, stage, u"SkelComponent"), u"OurGameAnim.AnimSkelMeshComponent");
        if (!mesh)
            return false;
        ScriptObject*& active = Field<ScriptObject*>(m, stage, u"m_ActiveState");
        if (!Field<ScriptObject*>(m, stage, u"m_AnimGraph") || !StateNow(m, stage))
        {
            if (given)
                Told(m, *mesh, given, false);
            return false;
        }
        ScriptObject*& way = Field<ScriptObject*>(m, stage, u"m_TransitionState");
        const ScriptArray& queue = Field<ScriptArray>(m, stage, u"m_ActionQueue");
        const auto next_one = [&] { RemoveFromArray(ElementOf(m, stage, u"m_ActionQueue"), Field<ScriptArray>(m, stage, u"m_ActionQueue"), 0, 1); }; // 82AB1720
        if (given && way && !HasArrived(m, *way) && TakesOnTheWay(m, state, *way, given))
            Told(m, *mesh, given, true);
        else if (given)
        {
            Append(m, stage, u"m_ActionQueue", given);
            if (StatusOf(m, *given) == ActionStatus::New)
                SetStatus(m, *given, ActionStatus::Taken);
        }
        bool changed = false;
        for (bool again = false; queue.count || again;)
        {
            again = false;
            ScriptObject* const action = queue.count ? At(queue, 0) : nullptr;
            if (action)
            {
                const ActionStatus now = StatusOf(m, *action);
                // Function 708, 82BAD8A8: whether it has become useless meanwhile
                const auto useless = [&] {
                    if (Is(m, *mesh, u"SHGame.SHAnimSkelMeshComponent") && Is(m, *action, u"SHGame.PawnActionEquipInstant"))
                        return false;
                    return action == given ? now == ActionStatus::Failed : IsOver(m, *action);
                };
                if (now == ActionStatus::Busy || useless())
                {
                    Told(m, *mesh, action, now == ActionStatus::Done || now == ActionStatus::Busy);
                    next_one();
                    continue;
                }
            }
            if (way)
            {
                const bool refused = !HasArrived(m, *way) && TakesOnTheWay(m, state, *way, action);
                if (refused)
                    Told(m, *mesh, action, true), next_one();
                if (HasArrived(m, *way))
                    Arrive(m, state, stage, false), changed = true;
                else if (!refused)
                    break;
                continue;
            }
            if (!active)
                break;
            ScriptObject *next = nullptr, *on_the_way = nullptr;
            bool later = false;
            const bool taken = Accept(m, state, *active, action, next, on_the_way, later);
            if (later)
                break;
            Told(m, *mesh, action, taken);
            next_one();
            if (!next)
                continue;
            Leave(m, state, *active);
            Field<ScriptObject*>(m, stage, u"m_PreviousState") = active;
            active = nullptr;
            if (action)
                Begin(m, stage, *action);
            else
                ActionOf(m, stage) = nullptr;
            changed = true;
            if (on_the_way)
            {
                way = on_the_way, Field<ScriptObject*>(m, *way, u"m_PrevState") = Field<ScriptObject*>(m, stage, u"m_PreviousState");
                Field<ScriptObject*>(m, stage, u"m_PendingState") = next;
                EnterState(m, state, *way);
                again = HasArrived(m, *way);
                continue;
            }
            active = next;
            EnterState(m, state, *next);
        }
        return changed;
    }

    void DoAction(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject* action)
    {
        if (!action)
            return;
        // 82BAD3F8
        if (Is(m, mesh, u"SHGame.SHAnimSkelMeshComponent") && !Field<bool>(m, mesh, u"bTerminated"))
        {
            ScriptObject* const person = As(m, Field<ScriptObject*>(m, mesh, u"Owner"), u"SHGame.SHPawn");
            if (Is(m, *action, u"SHGame.PawnActionStartCloseCombat"))
            {
                if (person)
                    Field<ScriptObject*>(m, *person, u"Contest_Enemy") = Field<ScriptObject*>(m, *action, u"m_Enemy");
            }
            else if (Is(m, *action, u"SHGame.PawnActionDamage"))
            {
                if (person && (Field<bool>(m, *action, u"bKill") || Field<int32_t>(m, *person, u"Health") <= 0))
                {
                    AskToEnd(m, mesh, action, true, false);
                    return Finish(m, action);
                }
                ScriptObject* const cls = Inside(m, *action, u"m_PawnDamageInfo").Get<ScriptObject*>(u"m_DamageType");
                if (ScriptObject* kind = cls ? As(m, m.DefaultObject(cls), u"SHGame.SHDamageType") : nullptr; kind && Field<int32_t>(m, *kind, u"HitReaction") < 0)
                    return Finish(m, action);
            }
            else if (Is(m, *action, u"SHGame.PawnActionLookAt"))
            {
                if (Field<bool>(m, *action, u"m_Enable"))
                    LetLook(m, mesh, false);
                else
                    StopLooking(m, mesh);
                Finish(m, action);
            }
            else if (Is(m, *action, u"SHGame.PawnActionExternalControlStart"))
            {
                LeaveStates(m, state, mesh);
                return Finish(m, action);
            }
            else if (Is(m, *action, u"SHGame.PawnActionExternalControlStop"))
            {
                ReturnToStates(m, state, mesh);
                return Finish(m, action);
            }
        }
        // 82A98570
        if (LeavesToOthers(m, mesh, *action))
            return;
        ScriptObject* const tree = As(m, Field<ScriptObject*>(m, mesh, u"Animations"), u"OurGameAnim.CustomAnimTree");
        if (Field<bool>(m, mesh, u"bTerminated") || !tree || !Field<ScriptArray>(m, *tree, u"Children").count)
            return Finish(m, action, false);
        for (ScriptObject* stage = FirstStage(m, mesh); stage; stage = StageBelow(m, *stage))
            Process(m, state, *stage, action);
    }

    void AskToEnd(ScriptMachine& m, ScriptObject& mesh, ScriptObject* action, bool lasts, bool stops)
    {
        if (Field<bool>(m, mesh, u"bTerminated") || Field<bool>(m, mesh, u"bTerminationRequested"))
            return Finish(m, action, false);
        Field<ScriptObject*>(m, mesh, u"TerminalAction") = action;
        Field<bool>(m, mesh, u"bTerminationRequested") = true;
        Field<bool>(m, mesh, u"bActivateTerminalState") = lasts, Field<bool>(m, mesh, u"bStopAnimateWhenTerminated") = stops;
    }

    void EndStates(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        bool& ended = Field<bool>(m, mesh, u"bTerminated");
        if (ended)
            return;
        ended = true, Field<bool>(m, mesh, u"bTerminationRequested") = false;
        ForgetIgnored(m, mesh);
        for (ScriptObject* stage = FirstStage(m, mesh); stage; stage = StageBelow(m, *stage))
            EndStage(m, state, *stage);
        ScriptObject*& last_action = Field<ScriptObject*>(m, mesh, u"TerminalAction");
        ScriptObject *const first = FirstStage(m, mesh), *const last = Field<ScriptObject*>(m, mesh, u"TerminalState");
        if (Field<bool>(m, mesh, u"bActivateTerminalState") && first && last)
        {
            if (last_action)
                Begin(m, *first, *last_action);
            else
                ActionOf(m, *first) = nullptr;
            Field<ScriptObject*>(m, *first, u"m_ActiveState") = last;
            EnterState(m, state, *last);
        }
        Finish(m, last_action);
        last_action = nullptr;
        Field<bool>(m, mesh, u"bStopAnimate") = Field<bool>(m, mesh, u"bStopAnimateWhenTerminated");
    }

    void LeaveStates(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        bool& stopped = Field<bool>(m, mesh, u"bStopStates");
        if (stopped)
            return;
        stopped = true;
        for (ScriptObject* stage = FirstStage(m, mesh); stage; stage = StageBelow(m, *stage))
        {
            ScriptObject*& active = Field<ScriptObject*>(m, *stage, u"m_ActiveState");
            if (active)
                Leave(m, state, *active), active = nullptr;
            else if (ScriptObject*& way = Field<ScriptObject*>(m, *stage, u"m_TransitionState"))
                Leave(m, state, *way), way = nullptr;
            for (const char16_t* one : { u"m_PreviousState", u"m_PreviousTransition", u"m_PendingState" })
                Field<ScriptObject*>(m, *stage, one) = nullptr;
        }
    }

    void ReturnToStates(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        bool& stopped = Field<bool>(m, mesh, u"bStopStates");
        if (!stopped)
            return;
        stopped = false;
        BeginStages(m, state, mesh, true);
    }

    void RestartStates(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        if (Field<bool>(m, mesh, u"bTerminated"))
            return;
        ForgetIgnored(m, mesh);
        for (ScriptObject* stage = FirstStage(m, mesh); stage; stage = StageBelow(m, *stage))
            EndStage(m, state, *stage);
        BeginStages(m, state, mesh, false);
    }

    void Persons::StandHearsNote(ScriptMachine& m, EngineState& engine, ScriptObject& stand)
    {
        const uint8_t kind = TurnOf(m, stand).Get<uint8_t>(u"TurnState");
        const Whose who = WhoseIs(m, stand);
        if (!IsTurning(kind))
            return;
        if (!who)
            throw ScriptError("nobody stands there");
        if (ScriptObject* controller = Field<ScriptObject*>(m, *who.person, u"Controller"); !controller || !Is(m, *controller, u"Engine.PlayerController"))
            return;
        Field<bool>(m, stand, u"bTurnEndNotify") = true;
        if (MayGo(m, stand, *who.person))
            Go(m, engine, stand, true, IntoStep(kind));
    }

    void TickStates(ScriptMachine& m, EngineState& state, ScriptObject& mesh, float seconds)
    {
        const bool &ended = Field<bool>(m, mesh, u"bTerminated"), &asked = Field<bool>(m, mesh, u"bTerminationRequested");
        for (ScriptObject* stage = FirstStage(m, mesh); stage && !ended; stage = StageBelow(m, *stage))
            for (uint32_t times = 0;;)
            {
                if (++times > 1000)
                    throw ScriptError("two states that both want the other");
                if (!asked)
                    Process(m, state, *stage, nullptr);
                if (asked)
                {
                    EndStates(m, state, mesh);
                    break;
                }
                // Function 472, 82A9BDC8
                if (ScriptObject* way = Field<ScriptObject*>(m, *stage, u"m_AnimGraph") ? Field<ScriptObject*>(m, *stage, u"m_TransitionState") : nullptr)
                {
                    if (!HasArrived(m, *way))
                    {
                        Tick(m, state, *way, seconds);
                        ScriptObject* const now = Field<ScriptObject*>(m, *stage, u"m_TransitionState");
                        if (!now || !HasArrived(m, *now))
                        {
                            if (now == way)
                                break;
                            continue;
                        }
                    }
                    Arrive(m, state, *stage, true);
                    continue;
                }
                ScriptObject* const now = Field<ScriptObject*>(m, *stage, u"m_ActiveState");
                if (now && Field<ScriptObject*>(m, *stage, u"m_AnimGraph"))
                    Tick(m, state, *now, seconds);
                if (ended || !now || Field<ScriptObject*>(m, *stage, u"m_ActiveState") == now)
                    break;
            }
        if (ScriptObject* last = ended ? Field<ScriptObject*>(m, mesh, u"TerminalState") : nullptr)
            Tick(m, state, *last, seconds);
    }

    void StatesMove(ScriptMachine& m, EngineState& state, ScriptObject& mesh, float seconds)
    {
        for (ScriptObject* stage = FirstStage(m, mesh); stage; stage = StageBelow(m, *stage))
            if (ScriptObject* now = StateNow(m, *stage); now && KindOf(m, *now) == Kind::Act)
                if (const Act* act = ActOf(m, *now); act->moves)
                    act->moves(m, state, *now, seconds);
    }

    void StatesHearOfEnd(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& of, ScriptObject& branch, ScriptObject& node)
    {
        if (Is(m, node, u"Engine.AnimNodeSequence") && double(Field<float>(m, node, u"NodeTotalWeight")) < kLittle)
            return;
        for (ScriptObject* stage = FirstStage(m, mesh); stage; stage = StageBelow(m, *stage))
            if (ScriptObject* now = StateNow(m, *stage))
            {
                const Kind kind = KindOf(m, *now);
                if (kind == Kind::Stand)
                    StandHearsOfEnd(m, state, *now, branch, node);
                else if (kind == Kind::Play)
                    PlayHearsOfEnd(m, *now, of, branch, node);
                else if (kind == Kind::Block)
                    BlockHearsOfEnd(m, *now, branch, node);
                else if (const Act* act = kind == Kind::Act ? ActOf(m, *now) : nullptr; act && act->hears_of_end)
                    act->hears_of_end(m, state, *now, of, branch, node);
            }
    }

    void SetStyle(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject* style)
    {
        constexpr uint32_t kOtherStyles = 8;
        ScriptObject *&now = Field<ScriptObject*>(m, mesh, u"LocomotionStyle"), *&wanted = Field<ScriptObject*>(m, mesh, u"WantedLocomotionStyle");
        if (!style || (style == now && style == wanted))
            return;
        const bool forbidden = IsForbidden(m, mesh, kOtherStyles);
        wanted = style;
        if (forbidden)
            return;
        now = style;
        ScriptObject* const described = StyleOf(m, mesh);
        if (!described)
            return;
        if (!Field<bool>(m, *described, u"bLooking"))
            StopLooking(m, mesh);
        UpdateAiming(m, state, mesh);
        SetLeftHand(m, mesh, true, false);
    }

    namespace
    {
        ScriptObject* AimingStage(ScriptMachine& m, ScriptObject& mesh, ScriptObject*& branch) // the first after the lowest that can aim
        {
            const ScriptName name{ m.World().Names().Index(u"Aim"), 0 };
            ScriptObject* stage = FirstStage(m, mesh);
            for (stage = stage ? StageBelow(m, *stage) : nullptr; stage; stage = StageBelow(m, *stage))
                if ((branch = BranchNamed(m, *stage, name)) != nullptr)
                    break;
            return stage;
        }
        // The controls that belong to aiming: the feet and hands, and the light that points where the weapon does within `seconds`.
        void EachAiming(ScriptMachine& m, ScriptObject& mesh, bool aims, bool light, float seconds)
        {
            const auto name = [&](const char16_t* text) { return ScriptName{ m.World().Names().Index(text), 0 }; };
            const ScriptName hand = name(u"RightHandIK"), left = name(u"FixLeftFoot"), right = name(u"FixRightFoot"), lamp = name(u"FlashlightAiming");
            EachControl(m, mesh, [&](ScriptObject& one, ScriptName) {
                const ScriptName its = Field<ScriptName>(m, one, u"ControlName");
                if (its == lamp)
                {
                    float &strength = Field<float>(m, one, u"ControlStrength"), &rest = Field<float>(m, one, u"BlendTimeToGo");
                    const float target = Field<float>(m, one, u"StrengthTarget") = light ? 1.0f : 0.0f;
                    rest = std::fabs(target - strength) * (seconds >= 0.0f ? seconds : 0.0f);
                    if (!(rest > 0.0f))
                        strength = target, rest = 0.0f;
                }
                else if (its == left || its == right || (!aims && its == hand))
                    SetControl(m, one, aims);
            });
        }

    }

    void StopAiming(ScriptMachine& m, ScriptObject& mesh, float seconds)
    {
        ScriptObject* branch = nullptr;
        if (ScriptObject* stage = AimingStage(m, mesh, branch))
            FadeStage(m, *stage, seconds);
        EachAiming(m, mesh, false, false, seconds * 0.5f);
        Field<bool>(m, mesh, u"bIsAiming") = false;
    }

    namespace
    {

        enum Aimed : uint8_t
        {
            kNoItem,
            kPistol,
            kLongGun,
            kUltravioletLight,
            kLighter,
        };

        void StartAiming(ScriptMachine& m, EngineState& state, ScriptObject& mesh) // 82BB2698
        {
            float seconds = 0.1f;
            ScriptObject* branch = nullptr;
            if (ScriptObject* stage = AimingStage(m, mesh, branch))
            {
                PlayOnBranch(m, state, *branch, 0, seconds, true, false, false);
                const ScriptArray& active = Field<ScriptArray>(m, *stage, u"ActiveChild");
                seconds = active.count ? InList(m, *stage, u"ActiveChild", active, active.count - 1).Get<float>(u"BlendTime") : 0.0f;
            }
            const bool light = Field<uint8_t>(m, mesh, u"AimingItemType") == kUltravioletLight;
            EachAiming(m, mesh, true, light, seconds * (light ? 6.0f : 0.5f));
            Field<bool>(m, mesh, u"bIsAiming") = true;
        }

        bool CanBeAimed(ScriptMachine& m, ScriptObject& item) // function 292 of a thing in the hand
        {
            const std::u16string& cls = ClassOf(m, item);
            if (cls == u"SHGame.SHInventory_Weapon") // 82B0EA58
            {
                ScriptObject* const spec = Field<ScriptObject*>(m, item, u"m_WeaponSpec");
                ScriptObject* const what = spec ? Inside(m, *spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition") : nullptr;
                if (!what)
                    throw ScriptError("a weapon without a description");
                return Inside(m, *what, u"m_XFire").Get<bool>(u"m_Allowed");
            }
            if (IsGadget(m, item))
                return IsGadgetOn(m, item);
            return false; // 82882AD0
        }
    }

    void UpdateAiming(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        constexpr uint32_t kAims = 2, kNoAiming = 4;
        ScriptObject* const person = As(m, Field<ScriptObject*>(m, mesh, u"Owner"), u"SHGame.SHPawn");
        if (!person)
            return;
        const uint32_t bits = AllForbid(m, mesh);
        bool &never = Field<bool>(m, mesh, u"bForceDisableAiming"), &again = Field<bool>(m, mesh, u"bForceEnableAiming");
        const bool& aims = Field<bool>(m, mesh, u"bIsAiming");
        never = never || (bits & kNoAiming) != 0;
        uint8_t& type = Field<uint8_t>(m, mesh, u"AimingItemType");
        type = kNoItem;
        ScriptObject* item = nullptr;
        if (ScriptObject* hands = Field<ScriptObject*>(m, *person, u"m_InventoryController"))
            if (const ScriptArray& points = Field<ScriptArray>(m, *hands, u"m_AttachPoints"); points.count > 0)
                item = InList(m, *hands, u"m_AttachPoints", points, 0).Get<ScriptObject*>(u"m_Item");
        bool stops = true;
        if (item)
        {
            ScriptObject* const style = StyleOf(m, mesh);
            const auto may = [&](const char16_t* how) { return style && (bits & kAims) != 0 && !never && Field<bool>(m, *style, how); };
            if (Is(m, *item, u"SHGame.SHInventory_Weapon"))
            {
                ScriptObject* const spec = Field<ScriptObject*>(m, *item, u"m_WeaponSpec");
                ScriptObject* const what = spec ? Inside(m, *spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition") : nullptr;
                if (!what)
                    throw ScriptError("a weapon without a description");
                if (Inside(m, *what, u"m_XFire").Get<bool>(u"m_Allowed"))
                {
                    if (may(u"bFireWeaponAiming"))
                        stops = !CanBeAimed(m, *item);
                    const uint8_t gun = Inside(m, *spec, u"m_30Fire").Get<uint8_t>(u"m_GunType");
                    type = gun == 0 ? kPistol : gun == 1 || gun == 3 ? kLongGun : kNoItem;
                }
            }
            else
            {
                if (may(u"bItemAiming"))
                    stops = !CanBeAimed(m, *item);
                type = Is(m, *item, u"SHGame.SHInventory_GadgetFlashUV") ? kUltravioletLight : Is(m, *item, u"SHGame.SHInventory_GadgetLighter") ? kLighter : kNoItem;
            }
        }
        if (stops)
        {
            if (aims || never)
                StopAiming(m, mesh, 0.1f);
        }
        else if (!aims || again)
            StartAiming(m, state, mesh);
        never = again = false;
    }

    void UpdateLooking(ScriptMachine& m, const EngineState& state, ScriptObject& mesh)
    {
        constexpr const char16_t* kBackwards[] = { u"SHGame.CameraModeReverse", u"SHGame.CameraModeReverseOTW", u"SHGame.CameraModeReverseZoom", u"SHGame.CameraModeReverseZoomOTW" }; // function 344 of a way to look
        constexpr uint32_t kNoBackwards = 4096;
        constexpr float kFar = 1000.0f;
        ScriptObject* const person = As(m, Field<ScriptObject*>(m, mesh, u"Owner"), u"SHGame.SHPawn");
        if (!person)
            return;
        Vector& look = Field<Vector>(m, *person, u"LookDirection");
        const Vector& at = Field<Vector>(m, *person, u"Location");
        bool &backwards = Field<bool>(m, mesh, u"bReverseCamera"), &free = Field<bool>(m, mesh, u"bDisableLookAtLimits"), &before = Field<bool>(m, mesh, u"bIsLookingOld");
        bool now = false; // the camera shows them from the front, and they look back over a shoulder
        if (ScriptObject* camera = Field<bool>(m, mesh, u"bIsAiming") ? nullptr : CameraOf(m, *person))
        {
            const ScriptArray &actors = Field<ScriptArray>(m, *camera, u"CameraActors"), &paths = Field<ScriptArray>(m, *camera, u"CameraPaths");
            ScriptObject* const mode = ActiveMode(m, *camera);
            now = !(actors.count && InList(m, *camera, u"CameraActors", actors, actors.count - 1).Get<ScriptObject*>(u"CameraActor")) && !paths.count && mode && Among(ClassOf(m, *mode), kBackwards) &&
                  !IsForbidden(m, mesh, kNoBackwards);
            if (now)
            {
                if (!backwards)
                {
                    before = Field<bool>(m, mesh, u"bIsLooking"), backwards = free = true;
                    LetLook(m, mesh, true);
                }
                const auto turned = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *person, u"Rotation"), {});
                const Vector side{ turned.m[1][0], turned.m[1][1], turned.m[1][2] }; // over the shoulder that is nearer to the camera
                const Vector& eye = Inside(m, *camera, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location"); // function 968, 82B46738
                const bool right = !(MulAdd(side.x, eye.x - at.x, MulAdd(side.z, eye.z - at.z, side.y * (eye.y - at.y))) < 0.0f);
                look = right ? side : Vector{ -side.x, -side.y, -side.z };
            }
        }
        if (!now && backwards)
        {
            backwards = free = false;
            if (before)
                LetLook(m, mesh, false);
            else
                StopLooking(m, mesh);
        }

        ScriptObject* const shape = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
        const Matrix& world = Field<Matrix>(m, mesh, u"LocalToWorld");
        BoneAtom body; // without its size
        body.place = { world.m[3][0], world.m[3][1], world.m[3][2] };
        Matrix turned = world;
        for (size_t i = 0; i < 3; i++)
        {
            const auto& axis = world.m[i]; // 8272B990
            const float squared = MulAdd(axis[2], axis[2], MulAdd(axis[0], axis[0], axis[1] * axis[1])), inverse = 1.0f / (squared > 0x1.5798eep-27f ? std::sqrt(squared) : 1.0f);
            for (size_t k = 0; k < 3; k++)
                turned.m[i][k] = inverse * axis[k];
        }
        body.turn = ToQuaternion(turned);
        EachControl(m, mesh, [&](ScriptObject& one, ScriptName bone) {
            if (!TurnsHead(m, one))
                return;
            const int32_t number = shape && !(bone == ScriptName{}) ? BoneNamed(state, shape, bone) : -1;
            Vector from = at;
            if (number != -1)
            {
                const ScriptArray& all = Field<ScriptArray>(m, mesh, u"SpaceBases");
                if (number >= all.count)
                    throw ScriptError("a head that is nowhere");
                from = Carried(body, reinterpret_cast<const BoneAtom*>(all.data)[number]).place;
            }
            Field<Vector>(m, one, u"TargetLocation") = { from.x + look.x * kFar, from.y + look.y * kFar, from.z + look.z * kFar }; // function 348, 826F6DA8
        });
    }
}
