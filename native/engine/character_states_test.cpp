// The states of characters (standing, turning, moving, and the ways between them), and the stages of their animations, with a person
// made here (no game data). The comparison with the original is native/parity/script_test.cpp.

#include "animation_stages.h"
#include "animation_trees.h"
#include "character_states.h"
#include "components.h"
#include "poses.h"
#include "test_words.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual();
        const auto silent = [](const char* name, const std::string& given) { return Task{ name, given, "", false }; };
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer ObjectArchetype Class name: Name", root);
        words.Structure("Quat", "real: X Y Z W"), words.Structure("BoneAtom", "Quat: Rotation Vector: Translation real: Scale"), words.Structure("Range", "real: X Y");
        words.Structure("Plane", "real: X Y Z W"), words.Structure("Matrix", "Plane: XPlane YPlane ZPlane WPlane"), words.Structure("BoxSphereBounds", "Vector: Origin BoxExtent real: SphereRadius");
        words.Structure("LightingChannelContainer", "flag: bInitialized Static Dynamic CompositeDynamic"), words.Structure("BasedPosition", "one: Base Vector: Position CachedBaseLocation Rotator: CachedBaseRotation Vector: CachedTransPosition");
        words.Structure("Child", "name: Name one: Anim real: Weight flag: bIsAdditive"), words.Structure("Notice", "one: Notify");
        words.Structure("Chance", "real: Chance BlendInTime LastPosition byte: LoopCountMin LoopCountMax LoopCount Range: PlayRateRange flag: bStillFrame");
        words.Structure("Group", "things: SeqNodes one: SynchMaster NotifyMaster name: GroupName real: RateScale SynchPctPosition"), words.Structure("Controls", "name: BoneName one: ControlHead");
        words.Structure("Number", "name: ParameterName real: ParameterValue");
        const int32_t actor = With(m, build, words, "Actor", root,
                                   "one: Owner Base BaseSkelComponent CollisionComponent PhysicsVolume PendingTouch WorldInfo Instigator things: Attached Components AllComponents Touching Children GeneratedEvents LatentActions "
                                   "Vector: Location RelativeLocation Velocity Acceleration AngularVelocity Floor DrawScale3D PrePivot flag: bStatic bHidden bDeleteMe bNoDelete bNetDirty bMovable bWorldGeometry bHardAttach bIgnoreBaseRotation "
                                   "bCollideActors bCollideWorld bCollideWhenPlacing bBlockActors bNoEncroachCheck bCollideAsEncroacher bIgnoreEncroachers bPushedByEncroachers bJustTeleported bPendingDelete bIsMoving bTickIsDisabled bShadowParented "
                                   "bAlwaysEncroachCheck bForceNetUpdate bStationary bProjTarget bCollideComplex bMoveIgnoresDestruction bForceOctreeSNFilter bComponentOutsideWorld bIgnoreRigidBodyPawns bTearOff bCanStepUpOn BlockRigidBody "
                                   "name: BaseBoneName Rotator: Rotation RelativeRotation byte: Physics RemoteRole Role CollisionType ReplicatedCollisionType real: DrawScale LastRenderTime",
                                   { silent("OnAnimEnd", "one: SeqNode real: PlayedTime ExcessTime"), silent("OnAnimPlay", "one: SeqNode"), silent("PhysicsChangedFor", "one: Other"), silent("BaseChange", ""), silent("Attach", "one: Other"), silent("Detach", "one: Other"), silent("PhysicsVolumeChange", "one: NewVolume"), silent("Falling", "") });
        cls("WorldInfo", actor, "byte: NetMode real: TimeSeconds WorldGravityZ GlobalGravityZ DefaultGravityZ KillZ SoftKill TerminalVelocity flag: bBegunPlay bSoftKillZ bWaterVolume one: KillZDamageType Vector: ZoneVelocity things: StreamingLevels");
        cls("PortalTeleporter", actor, "");
        cls("Pawn", actor, "one: Controller Mesh CylinderComponent HeadVolume PhysicsPushBody real: BaseEyeHeight MaxStepHeight WalkableFloorZ LedgeCheckThreshold UncrouchTime CrouchHeight CrouchRadius AvgPhysicsTime GroundSpeed AccelRate JumpZ "
                           "AirControl flag: bForceFloorCheck bCrawler bIsCrouched bWantsToCrouch bCanCrouch bTryToUncrouch bSimulateGravity bLimitFallAccel bForceRMVelocity bForceRegularVelocity bDirectHitWall byte: WalkingPhysics whole: Health "
                           "FailedLandingCount Vector: RMVelocity whole: HealthMax");
        const int32_t controller = cls("Controller", actor, "one: Pawn real: MinHitWall MoveTimer flag: bIsPlayer bNotifyApex bNotifyFallingHitWall bNotifyPostLanded BasedPosition: DestinationPosition Rotator: OldBasedRotation");
        cls("PlayerController", controller, "one: PlayerCamera"), cls("AIController", controller, "");
        const int32_t shape = cls("PrimitiveComponent", root,
                                  "one: Owner FogVolumeComponent LightEnvironment PreviousLightEnvironment ShadowParent BodyInstance PhysMaterialOverride Matrix: LocalToWorld CachedParentToWorld BoxSphereBounds: Bounds Vector: Translation Scale3D Rotator: Rotation "
                                  "LightingChannelContainer: LightingChannels real: Scale BoundsScale LocalToWorldDeterminant CachedMaxDrawDistance MaxDrawDistance LastRenderTime whole: Scene things: DecalList DecalsToReattach byte: TickGroup "
                                  "flag: bAttached bNeedsReattach bNeedsUpdateTransform CollideActors BlockActors BlockRigidBody BlockZeroExtent BlockNonZeroExtent AlwaysCheckCollision AbsoluteTranslation AbsoluteRotation AbsoluteScale bAcceptsLights "
                                  "bUsePrecomputedShadows bDontForceEnableDynamicChannel bHasExplicitShadowParent CastShadow bCastDynamicShadow bWasSNFiltered CanStepUpOn bDisableAllRigidBody");
        cls("CylinderComponent", shape, "real: CollisionRadius CollisionHeight"), cls("FluidSurfaceComponent", shape, "real: FluidWidth FluidHeight one: FluidMaterial");
        cls("SkeletalMesh", root, "things: Materials Sockets"), cls("SkeletalMeshSocket", root, "name: SocketName BoneName Vector: RelativeLocation RelativeScale Rotator: RelativeRotation");
        const int32_t material = cls("MaterialInterface", root, "");
        cls("MaterialInstanceConstant", material, "one: Parent list-Number: ScalarParameterValues whole: Resources");
        cls("SkeletalMeshComponent", shape, "one: PhysicsAssetInstance AttachedToSkelComponent ParentAnimComponent Animations SkeletalMesh things: AnimTickArray AnimAlwaysTickArray SkelControlTickArray AnimSets reals: AnimTickWeightsArray wholes: AnimTickRelevancyArray whole: TickTag InitTag bForceRefpose real: GlobalAnimRateScale "
                                            "things: Materials list-BoneAtom: SpaceBases byte: RootMotionMode PreviousRMM RootMotionRotationMode BoneAtom: RootMotionDelta real: PhysicsWeight BoneAtom: LocalToWorldBoneAtom whole: bTransformFromAnimParent flag: bPauseAnims bUseRawData bRecentlyRendered bNeedsInstanceWeightUpdate bAlwaysUseInstanceWeights");
        cls("AnimSequence", root, "name: SequenceName real: SequenceLength RateScale whole: NumFrames things: MetaData list-Notice: Notifies");
        const int32_t node = With(m, build, words, "AnimNode", root, "one: SkelComponent things: ParentNodes name: NodeName list-BoneAtom: CachedBoneAtoms byte: CachedNumDesiredBones real: NodeTotalWeight whole: NodeTickTag NodeInitTag TickArrayIndex SearchTag "
                                                                    "flag: bCallScriptEventOnInit bRelevant bJustBecameRelevant bTickDuringPausedAnims bCallScriptEventOnBecomeRelevant bCallScriptEventOnCeaseRelevant",
                                  { silent("OnBecomeRelevant", ""), silent("OnCeaseRelevant", "") });
        cls("AnimNodeSequence", node, "trio: RootBoneOption RootRotationOption one: AnimSeq CameraAnim ActiveCameraAnimInstance name: AnimSeqName SynchGroupName whole: AnimLinkupIndex real: CurrentTime PreviousTime Rate NotifyWeightThreshold SynchPosOffset "
                                      "flag: bPlaying bLooping bNoNotifies bIsIssuingNotifies bSynchronize bForceAlwaysSlave bReverseSync bForceRefposeWhenNotPlaying bCauseActorAnimEnd bCauseActorAnimPlay bLoopCameraAnim");
        const int32_t blend = cls("AnimNodeBlendBase", node, "list-Child: Children byte: BlendType"), two = cls("AnimNodeBlend", blend, "real: Child2Weight Child2WeightTarget BlendTimeToGo");
        cls("AnimNodeAdditiveBlending", two, ""), cls("AnimNodeCrossfader", two, "");
        const int32_t list = cls("AnimNodeBlendList", blend, "reals: TargetWeight real: BlendTimeToGo whole: ActiveChildIndex flag: bPlayActiveChild bForceChildFullWeightWhenBecomingRelevant bSkipBlendWhenNotRendered");
        cls("AnimNodeBlendBySpeed", list, "reals: Constraints real: Speed BlendUpTime BlendDownTime BlendDownPerc BlendUpDelay BlendDownDelay BlendDelayRemaining whole: LastChannel flag: bUseAcceleration");
        cls("AnimNodeRandom", list, "list-Chance: RandomInfo one: PlayingSeqNode whole: PendingChildIndex flag: bPickedPendingChildIndex");
        cls("AnimTree", blend, "list-Group: AnimGroups list-Controls: SkelControlLists flag: bUseSavedPose bParentNodeArrayBuilt");
        const int32_t control = cls("SkelControlBase", root, "one: SkelComponent NextControl name: ControlName real: ControlStrength BlendInTime BlendOutTime StrengthTarget BlendTimeToGo flag: bPropagateSetActive");
        cls("SkelControlLookAt", control, "Vector: TargetLocation");
        return m.Finish();
    }

    std::vector<uint8_t> Actions()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        t.Class("ActorAction", t.anything, words("whole: m_Status"));
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), node = m.Import("Engine", "AnimNode"), blend = m.Import("Engine", "AnimNodeBlendBase");
        Types t{ m, build, anything };
        Words words{ t, {} };
        for (const char* one : { "Rotator", "Vector", "Quat", "BoneAtom" })
            words.structures[one] = m.Import("Engine", one);
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        std::vector<Member> none;
        const Builder::Class hears = build.AddClass("AnimNodeInterface", anything, none);
        m.PutName(m.Data(hears.defaults), "None");
        const auto told = [&](const char* name, const std::string& members) { // when its branch plays
            std::vector<Member> own = words(members);
            m.PutName(m.Data(build.AddClass(name, blend, own, {}, 0, "None", 0, { hears.object }).defaults), "None");
        };
        words.Structure("Item", "real: BlendTime BlendTime2Go CurrentTime PreviousTime flag: bPlaying");
        cls("AnimNodeCustomSequence", m.Import("Engine", "AnimNodeSequence"),
            "real: AnimEndPct AnimStartOffset AnimEndDeltaTime BlendingQueueTime SwitchAnimBlendTime SwitchAnimBlendTime2Go Speed CurrentDeltaTime CurrentMoveDelta PrevTickNodeTotalWeight one: OldAnimSeq whole: OldAnimLinkupIndex list-Item: CustomSequenceQueue "
            "name: OtherAnimStageNodeName OtherAnimSubTreeNodeName OtherAnimSubTreeLinkName flag: bDoNotTick bKeepPreviousTime bUseBlendingQueue bForceAnimEndNotify bBlendingIn bPlayOtherAnim bFadeOutOtherAnim bFadeOutOtherAnimOnCeaseRelevant "
            "bRemoveSeqOnCeaseRelevant bStopTickingOnStop bTickWhenZeroWeight bExtractSpeedFromRootMotion bKeepOldAnimSequence");
        const int32_t data = cls("AnimMetaData", anything, "");
        cls("AnimMetaData_SetBlendOut", data, "real: BlendOutTime"), cls("AnimMetaData_SetBlendTime", data, "real: BlendTime"), cls("AnimNodeIK", node, "");
        words.Structure("Info", "real: BlendTime byte: BlendType flag: bAdditiveBlend bClearSeqWhenNotUsed"), words.Structure("Active", "whole: Index LinkIndex real: BlendTime BlendWeight TargetWeight byte: BlendType");
        cls("AnimSubTreeNode", blend, "list-Info: SubTreeInfos whole: ActiveChildIndex"), cls("CustomAnimTree", m.Import("Engine", "AnimTree"), "");
        cls("AnimStageNode", blend, "one: m_AnimGraph m_ActiveState m_TransitionState m_PendingState m_PreviousState m_PreviousTransition m_ActiveAction things: m_ActionQueue real: FadeOutTime list-Active: ActiveChild");
        told("AnimNodeBlendTurn", "Vector: TurnDirection flag: bBlend90and180 bProcessTurnNodeExists Quat: AccRootRotation AccBlendedRootRotation");
        told("AnimNodeProcessTurn", "BoneAtom: PreviousRootAtom Quat: AccRootRotation AccBlendedRootRotation"), told("AnimNodeOther", "");
        const int32_t state = cls("AnimState", anything, "name: m_Name one: m_AnimStageNode whole: m_TraverseTag");
        cls("AnimGraph", state, "one: m_InitialState");
        const int32_t way = cls("AnimStateTransition", state, "one: m_PrevState m_NextState");
        cls("AnimStatePlay", way, "name: SubTreeName LinkName real: BlendTime flag: bSetSuccessToAction bFinishState bRejectActions bFailActions bAnimFinished byte: RootMotionMode RootMotionRotationMode CollideWorld CollideActors one: AnimSubTreeNode");
        cls("AnimStateVolatile", state, "things: m_SupportedRequest m_OutputStates wholes: m_OutputDrawY m_OutputKnotX m_OutputKnotY");
        words.Structure("Report", "one: Action whole: PCount NCount");
        cls("AnimSkelMeshComponent", m.Import("Engine", "SkeletalMeshComponent"),
            "one: TerminalState TerminalAction things: IgnoreBlockingActors IgnoreBlockingClasses list-Report: ReportedActions whole: StageNum flag: bStopAnimate bTerminated bTerminationRequested bActivateTerminalState bStopAnimateWhenTerminated");
        return m.Finish();
    }

    std::vector<uint8_t> Title()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), state = m.Import("OurGameAnim", "AnimStateVolatile"), action = m.Import("OurGameFramework", "ActorAction");
        Types t{ m, build, anything };
        Words words{ t, {} };
        words.structures["Vector"] = m.Import("Engine", "Vector"), words.structures["Rotator"] = m.Import("Engine", "Rotator");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        words.Structure("Bits", "whole: High Low");
        std::vector<Member> of_pawn = words("Bits: m_PawnState Vector: MoveVelocity BodyDirection LookDirection Rotator: ViewRotation flag: bNormalizedMoveVelocity bEnableWalkingWhenBlocking bEnableRotationWhenBlocking real: AnimatedTurnAngleLimit FallingThreshold one: FallAction Contest_Enemy m_InventoryController");
        of_pawn.push_back({ "m_PawnStateData", "ObjectProperty", 0, anything, 0, 64 });
        cls("SHPlayerPawn", t.Class("SHPawn", m.Import("Engine", "Pawn"), of_pawn), "one: ClothEffect"), cls("SHFXCloth", anything, "real: ClothMaterialParameter");
        cls("SHAnimSkelMeshComponent", m.Import("OurGameAnim", "AnimSkelMeshComponent"),
            "one: LocomotionStyle WantedLocomotionStyle byte: AimingItemType flag: bDisableLookAtLimits bIsAiming bIsLooking bIsLeftHandIK bReverseCamera bIsLookingOld bForceDisableAiming bForceEnableAiming bStopStates");
        const int32_t style = cls("LocomotionStyle", anything, "flag: bLooking bFireWeaponAiming bItemAiming bIsStrafing bNoTurning bNoLeftHandIK");
        for (const char* one : { "LocomotionStyleWalk", "LocomotionStyleStrafe", "LocomotionStyleBlindFire", "LocomotionStyleBlock" })
            cls(one, style, "");
        words.Structure("Turn", "byte: TurnState Rotator: TargetRotation real: TurnTime2Go TurnAngle name: TurnTreeName TurnLinkName");
        cls("AnimStateStand", state, "one: MoveAction StandTreeNode flag: bAllowSlidingTurn bTurnEndNotify real: TurnTime PawnMovingTime Turn: StandTurnInfo"), cls("AnimStateMove", state, "real: RotationRate one: StandAction"), cls("AnimStateDeath", state, "");
        cls("AnimStateBlock", state, "Turn: BlockTurnInfo one: PrevLocomotionStyle StandTreeNode ActiveTurnAction real: RotationRate WaitTime flag: bTurnEndNotify things: TurnActions");
        cls("AnimStateFall", m.Import("OurGameAnim", "AnimStateTransition"), "flag: bTransitionFinished bFallingPhase bBeforeImpactPhase bAfterImpactPhase Vector: PreviousPawnVelocity InitialPawnLocation one: FallTreeNode real: FallAnimDistance SmallImpactHeight MiddleImpactHeight HighImpactHeight");
        cls("SHSkelControlLookAt", m.Import("Engine", "SkelControlLookAt"), "flag: bIgnoredByHandleLookingFunction");
        words.Structure("View", "Vector: Location Rotator: Rotation"), words.Structure("Cache", "View: POV"), words.Structure("OfActor", "one: CameraActor");
        cls("SHPlayerCamera", anything, "one: ActiveCameraMode list-OfActor: CameraActors things: CameraPaths Cache: CameraCache");
        for (const char* one : { "CameraModeStrafe", "CameraModeStrafeLighter", "CameraModeReverse", "CameraModeOrbit" })
            cls(one, anything, "");
        const int32_t turn = cls("PawnActionTurn", action, "Vector: m_DesiredDirection"), attack = cls("PawnActionAttack", action, "one: m_Target Vector: m_TargetPosition real: m_PredictionTime");
        (void)turn;
        cls("PawnActionAttackStandard", attack, "byte: m_Type"), cls("PawnActionBlockStart", action, "Vector: m_Direction");
        words.Structure("Harm", "one: m_DamageType"), cls("SHDamageType", anything, "whole: HitReaction");
        cls("PawnActionDamage", action, "flag: bKill Harm: m_PawnDamageInfo"), cls("PawnActionLookAt", action, "flag: m_Enable"), cls("PawnActionStartCloseCombat", action, "one: m_Enemy"), cls("PawnActionSetLocomotionStyle", action, "one: Style");
        for (const char* one : { "PawnActionMove", "PawnActionStand", "PawnActionFall", "PawnActionSpeech", "PawnActionExternalControlStart", "PawnActionExternalControlStop", "PawnActionEquipInstant", "PawnActionNothing", "PawnActionEquip", "PawnActionBlockStop", "PawnActionLand", "PawnActionActionPointUse", "PawnActionSlideStart" })
            cls(one, action, "");
        words.Structure("Point", "one: m_Item m_Weapon"), cls("Hands", anything, "list-Point: m_AttachPoints");
        words.Structure("Basic", "one: m_Definition"), words.Structure("Moves", "byte: m_UseIK"), words.Structure("Fire", "byte: m_GunType"), words.Structure("XFire", "flag: m_Allowed");
        cls("WeaponSpec", anything, "Basic: m_10Basic Moves: m_20Animation Fire: m_30Fire"), cls("WeaponDefinition", anything, "XFire: m_XFire");
        const int32_t item = cls("SHInventory", anything, ""), gadget = cls("SHInventory_Gadget", item, "flag: m_Enabled");
        cls("SHInventory_Weapon", item, "one: m_WeaponSpec"), cls("SHInventory_GadgetFlashUV", gadget, ""), cls("SHInventory_GadgetLighter", gadget, "");
        return m.Finish();
    }

    bool Near(float a, float b, float by = 0.001f) { return std::fabs(a - b) < by; }
    bool Near(const Vector& a, const Vector& b, float by = 0.001f) { return Near(a.x, b.x, by) && Near(a.y, b.y, by) && Near(a.z, b.z, by); }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, data] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameFramework", Actions() }, std::pair{ u"OurGameAnim", Game() }, std::pair{ u"SHGame", Title() } })
    {
        auto package = Package::Parse(data, error);
        if (!package || !program.Add(name, std::move(*package), error))
        {
            std::printf("FAIL: %s\n", error.c_str());
            return 1;
        }
    }
    try
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        const auto name = [&](const char16_t* n) { return *n ? ScriptName{ world.Names().Index(n), 0 } : ScriptName{}; };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto count = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto named = [&](ScriptObject& o, const char16_t* n) -> ScriptName& { return Field<ScriptName>(machine, o, n); };
        const auto vector = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto at = [&](ScriptObject& o, const char16_t* n, int32_t i) { return InList(machine, o, n, list(o, n), i); };
        const auto more = [&](ScriptObject& o, const char16_t* n) {
            InsertInArray(ElementOf(machine, o, n), list(o, n), list(o, n).count, 1);
            return at(o, n, list(o, n).count - 1);
        };
        const auto put = [&](ScriptObject& o, const char16_t* n, ScriptObject* what) {
            ScriptArray& a = list(o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            reinterpret_cast<ScriptObject**>(a.data)[a.count - 1] = what;
        };
        int made = 0;
        const auto make = [&](const std::u16string& cls) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(cls), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto kind = [&](const char16_t* cls) { // as objects refer to it
            const DefinitionId id = program.Find(cls);
            return world.Refer(id.package, id.object);
        };
        const auto fails = [](const auto& what, const char* text) {
            try
            {
                what();
            }
            catch (const std::exception& e) // NotWritten or ScriptError
            {
                if (std::string(e.what()).find(text) != std::string::npos)
                    return true;
                std::printf("      it says: %s\n", e.what());
            }
            return false;
        };
        for (const char16_t* one : { u"SHGame.LocomotionStyleWalk", u"SHGame.LocomotionStyleStrafe" })
            yes(*machine.DefaultObject(kind(one)), u"bLooking") = true;
        yes(*machine.DefaultObject(kind(u"SHGame.LocomotionStyleStrafe")), u"bIsStrafing") = true;

        // Somebody on the ground who looks along x, with two stages: the body and, above it, the arms. The body has the branches Stand (with the children Stand and Turn),
        // Move and Way; the arms have Aim. The body can stand, go, and take its time from one to the other.
        struct Person
        {
            EngineState state;
            ScriptObject *info = nullptr, *person = nullptr, *mind = nullptr, *mesh = nullptr, *tree = nullptr, *body = nullptr, *arms = nullptr, *stands = nullptr, *moves = nullptr, *on_way = nullptr, *aims = nullptr, *turner = nullptr;
            ScriptObject *step = nullptr, *still = nullptr, *passage = nullptr, *turns[5]{}; // the animations
            ScriptObject *graph = nullptr, *stand = nullptr, *move = nullptr, *way = nullptr, *rest = nullptr;
            ScriptObject *go = nullptr, *stop = nullptr, *fall = nullptr;
        };
        const auto thing = [&](Person& p, const char16_t* cls, const Vector& where, float radius, float height) -> ScriptObject& {
            ScriptObject &o = make(cls), &c = make(u"Engine.CylinderComponent");
            yes(o, u"bMovable") = true, real(o, u"DrawScale") = 1, vector(o, u"DrawScale3D") = { 1, 1, 1 }, in(o, u"WorldInfo") = in(o, u"PhysicsVolume") = p.info, vector(o, u"Location") = where;
            for (const char16_t* flag : { u"bCollideActors", u"bCollideWorld", u"bBlockActors" })
                yes(o, flag) = true;
            vector(c, u"Scale3D") = { 1, 1, 1 }, real(c, u"Scale") = real(c, u"BoundsScale") = 1, real(c, u"CollisionRadius") = radius, real(c, u"CollisionHeight") = height;
            for (const char16_t* flag : { u"CollideActors", u"BlockActors", u"BlockZeroExtent", u"BlockNonZeroExtent" })
                yes(c, flag) = true;
            put(o, u"Components", &c), in(o, u"CollisionComponent") = &c;
            if (program.IsA(o.type->id, program.Find(u"Engine.Pawn")))
                in(o, u"CylinderComponent") = &c, in(o, u"HeadVolume") = p.info;
            AttachComponent(machine, p.state, c, &o, ActorToWorld(machine, o));
            return o;
        };
        const auto below = [&](ScriptObject& parent, ScriptObject& child, const char16_t* called = u"") {
            const Members entry = more(parent, u"Children");
            entry.Get<ScriptObject*>(u"Anim") = &child, entry.Get<ScriptName>(u"Name") = name(called);
            put(child, u"ParentNodes", &parent);
        };
        const auto node = [&](Person& p, const char16_t* cls, const char16_t* called = u"") -> ScriptObject& {
            ScriptObject& o = make(cls);
            in(o, u"SkelComponent") = p.mesh, named(o, u"NodeName") = name(called);
            return o;
        };
        const auto animation = [&](Person& p, float length, const char16_t* cls = u"OurGameAnim.AnimNodeCustomSequence") -> ScriptObject& {
            ScriptObject &o = node(p, cls), &sequence = make(u"Engine.AnimSequence");
            real(sequence, u"SequenceLength") = length, real(sequence, u"RateScale") = 1, in(o, u"AnimSeq") = &sequence, real(o, u"Rate") = 1;
            return o;
        };
        const auto control = [&](Person& p, const char16_t* cls, const char16_t* called, const char16_t* bone) -> ScriptObject& {
            ScriptObject& o = make(cls);
            const Members entry = more(*p.tree, u"SkelControlLists");
            entry.Get<ScriptObject*>(u"ControlHead") = &o, entry.Get<ScriptName>(u"BoneName") = name(bone);
            named(o, u"ControlName") = name(called), real(o, u"BlendInTime") = 0.4f, real(o, u"BlendOutTime") = 0.8f;
            return o;
        };
        const auto leads = [&](ScriptObject& from, const char16_t* action, ScriptObject& to) { put(from, u"m_SupportedRequest", kind(action)), put(from, u"m_OutputStates", &to); };
        const auto status = [&](ScriptObject& action) { return ActionStatus(count(action, u"m_Status")); };
        const auto born = [&](bool title = true) {
            auto kept = std::make_unique<Person>();
            Person& p = *kept;
            ScriptObject& info = *(p.info = &make(u"Engine.WorldInfo"));
            p.state.levels.resize(1), p.state.levels[0].actors = { p.info }, p.state.playing = true;
            in(info, u"PhysicsVolume") = p.info, yes(info, u"bBegunPlay") = true, real(info, u"WorldGravityZ") = -1000, real(info, u"KillZ") = -5000, real(info, u"SoftKill") = 1000, real(info, u"TerminalVelocity") = 4000;
            yes(thing(p, u"Engine.Actor", { 0, 0, -50 }, 1000, 50), u"bWorldGeometry") = true;
            ScriptObject &man = *(p.person = &thing(p, u"SHGame.SHPlayerPawn", { 0, 0, 42.19f }, 20, 40)), &mind = *(p.mind = in(man, u"Controller") = &make(u"Engine.PlayerController")), &mesh = *(p.mesh = &make(title ? u"SHGame.SHAnimSkelMeshComponent" : u"OurGameAnim.AnimSkelMeshComponent"));
            in(mind, u"Pawn") = &man, real(mind, u"MinHitWall") = -0.5f, byte(man, u"Physics") = 1, count(man, u"Health") = 100, real(man, u"MaxStepHeight") = 35, real(man, u"WalkableFloorZ") = 0.7f, real(man, u"LedgeCheckThreshold") = 4;
            in(man, u"Mesh") = &mesh, in(mesh, u"Owner") = &man, count(mesh, u"StageNum") = 2, vector(man, u"BodyDirection") = { 1, 0, 0 }, real(man, u"AnimatedTurnAngleLimit") = 45, real(man, u"FallingThreshold") = 300, yes(man, u"bNormalizedMoveVelocity") = true;
            if (title)
                in(mesh, u"LocomotionStyle") = in(mesh, u"WantedLocomotionStyle") = kind(u"SHGame.LocomotionStyleWalk");
            p.tree = in(mesh, u"Animations") = &node(p, u"OurGameAnim.CustomAnimTree");
            p.body = &node(p, u"OurGameAnim.AnimStageNode", u"Body"), p.arms = &node(p, u"OurGameAnim.AnimStageNode", u"Arms");
            p.stands = &node(p, u"OurGameAnim.AnimSubTreeNode", u"Stand"), p.moves = &node(p, u"OurGameAnim.AnimSubTreeNode", u"Move"), p.on_way = &node(p, u"OurGameAnim.AnimSubTreeNode", u"Way"), p.aims = &node(p, u"OurGameAnim.AnimSubTreeNode", u"Aim");
            p.turner = &node(p, u"OurGameAnim.AnimNodeBlendTurn"), p.still = &animation(p, 2), p.step = &animation(p, 1.2f), p.passage = &animation(p, 0.5f);
            for (int i = 0; i < 5; i++)
                p.turns[i] = &animation(p, float(i == 0 ? 2 : i % 2 ? 1 : 3)), below(*p.turner, *p.turns[i]);
            below(*p.tree, *p.body), below(*p.body, *p.stands), below(*p.body, *p.moves), below(*p.body, *p.on_way), below(*p.body, *p.arms), below(*p.arms, *p.aims);
            below(*p.stands, *p.still, u"Stand"), below(*p.stands, *p.turner, u"Turn"), below(*p.moves, *p.step, u"Move"), below(*p.on_way, *p.passage, u"Off"), below(*p.aims, animation(p, 1), u"Aim");
            p.go = &make(u"SHGame.PawnActionMove"), p.stop = &make(u"SHGame.PawnActionStand"), p.fall = in(man, u"FallAction") = &make(u"SHGame.PawnActionFall");
            p.graph = in(*p.body, u"m_AnimGraph") = &make(u"OurGameAnim.AnimGraph"), p.stand = &make(u"SHGame.AnimStateStand"), p.move = &make(u"SHGame.AnimStateMove"), p.rest = &make(u"OurGameAnim.AnimStateVolatile"), p.way = &make(u"OurGameAnim.AnimStatePlay");
            in(*p.graph, u"m_InitialState") = p.stand, in(*p.stand, u"MoveAction") = p.go, in(*p.move, u"StandAction") = p.stop, real(*p.stand, u"TurnTime") = 0.9f, real(*p.move, u"RotationRate") = 0.5f;
            leads(*p.stand, u"SHGame.PawnActionMove", *p.move), leads(*p.move, u"SHGame.PawnActionStand", *p.stand), leads(*p.stand, u"SHGame.PawnActionFall", *p.rest), leads(*p.move, u"SHGame.PawnActionFall", *p.rest);
            leads(*p.stand, u"SHGame.PawnActionEquip", *p.way), leads(*p.rest, u"SHGame.PawnActionStand", *p.stand);
            in(*p.way, u"m_NextState") = p.rest, named(*p.way, u"SubTreeName") = name(u"Way"), named(*p.way, u"LinkName") = name(u"Off"), real(*p.way, u"BlendTime") = 0.25f;
            StartStage(machine, p.state, mesh, *p.body), StartStage(machine, p.state, mesh, *p.arms);
            return kept;
        };
        const auto now = [&](Person& p) { return in(*p.body, u"m_ActiveState"); };
        const auto tick = [&](Person& p, float seconds = 0.1f) { TickStates(machine, p.state, *p.mesh, seconds); };
        const auto yaw = [&](Person& p) -> int32_t& { return Field<Rotator>(machine, *p.person, u"Rotation").yaw; };
        const auto turning = [&](Person& p) { return Inside(machine, *p.stand, u"StandTurnInfo").Get<uint8_t>(u"TurnState"); };
        const auto held = [&](Person& p, int which) { return (uint32_t(Inside(machine, *p.person, u"m_PawnState").Get<int32_t>(which < 32 ? u"Low" : u"High")) >> (which & 31) & 1) != 0; };
        const auto shown = [&](Person& p) -> ScriptObject* { // what plays last on the body, and which part of it
            const ScriptArray& active = list(*p.body, u"ActiveChild");
            if (!active.count)
                return nullptr;
            const Members last = at(*p.body, u"ActiveChild", active.count - 1);
            ScriptObject* branch = at(*p.body, u"Children", last.Get<int32_t>(u"Index")).Get<ScriptObject*>(u"Anim");
            return at(*branch, u"Children", last.Get<int32_t>(u"LinkIndex")).Get<ScriptObject*>(u"Anim");
        };
        const auto ask = [&](Person& p, ScriptObject& action) {
            count(action, u"m_Status") = 0;
            DoAction(machine, p.state, *p.mesh, &action);
            return status(action);
        };
        const auto wish = [&](Person& p) -> Vector& { return vector(*p.person, u"MoveVelocity"); };

        // ---- Standing and going ----
        {
            auto p = born();
            Expect(now(*p) == p->stand && in(*p->stand, u"StandTreeNode") == p->stands && byte(*p->mesh, u"RootMotionMode") == 3 && byte(*p->mesh, u"RootMotionRotationMode") == 1, "somebody begins by standing, and goes where the animation does");
            tick(*p);
            Expect(shown(*p) == p->still && yes(*p->still, u"bPlaying") && list(*p->body, u"ActiveChild").count == 1 && Near(at(*p->body, u"ActiveChild", 0).Get<float>(u"BlendTime"), 0.2f) && yes(*p->mesh, u"bIsLooking"), "that shows");
            real(*p->still, u"CurrentTime") = 1;
            tick(*p);
            Expect(real(*p->still, u"CurrentTime") == 1 && turning(*p) == 0, "and goes on without beginning again");
            wish(*p) = { 0.05f, 0, 0 }, tick(*p);
            const bool too_little = now(*p) == p->stand;
            wish(*p) = { 0.051f, 0, 0 }, tick(*p);
            Expect(too_little && now(*p) == p->move && in(*p->body, u"m_PreviousState") == p->stand && status(*p->go) == ActionStatus::Busy && in(*p->body, u"m_ActiveAction") == p->go && shown(*p) == p->step, "they go once they really want to");
            Expect(byte(*p->mesh, u"RootMotionRotationMode") == 0 && list(*p->body, u"m_ActionQueue").count == 0 && list(*p->mesh, u"ReportedActions").count == 0, "and nothing is left to be done");
            wish(*p) = {}, tick(*p);
            Expect(now(*p) == p->stand && status(*p->stop) == ActionStatus::Done && status(*p->go) == ActionStatus::Busy && shown(*p) == p->still, "without a wish they stand again");
            yes(*p->person, u"bNormalizedMoveVelocity") = false, wish(*p) = { 3, 4, 0 }, tick(*p);
            const bool slow = now(*p) == p->stand;
            wish(*p) = { 3, 4.1f, 0 }, tick(*p);
            Expect(slow && now(*p) == p->move, "a wish as a speed is measured differently");
        }
        // The player's wish is tried in the world first
        {
            auto p = born();
            yes(*p->mind, u"bIsPlayer") = true;
            thing(*p, u"Engine.Actor", { 45, 0, 40 }, 20, 40), wish(*p) = { 1, 0, 0 }, tick(*p);
            const bool stays = now(*p) == p->stand && !(wish(*p).x > 0.01f);
            wish(*p) = { -1, 0, 0 }, vector(*p->person, u"BodyDirection") = { 1, 0, 0 }, tick(*p);
            Expect(stays && now(*p) == p->move && Near(wish(*p), { -1, 0, 0 }, 0.02f), "the player does not walk against a wall");
            thing(*p, u"Engine.Actor", { -45, 0, 40 }, 20, 40), tick(*p);
            Expect(now(*p) == p->stand, "nor go on against one");
        }
        // Turning on the spot
        for (const auto& [to, turn, first, second, weight] : { std::tuple{ 60, 1, 0, 3, 60 / 90.0f }, std::tuple{ 135, 2, 0, 4, 0.75f }, std::tuple{ -60, 3, 0, 1, 60 / 90.0f }, std::tuple{ -135, 4, 0, 2, 0.75f } })
        {
            auto p = born();
            tick(*p);
            const float angle = float(to) * 3.14159265f / 180;
            yaw(*p) = 1000;
            const float all = angle + 1000 * 3.14159265f / 32768;
            vector(*p->person, u"BodyDirection") = { std::cos(all), std::sin(all), 0 }, yes(*p->mesh, u"bIsLooking") = false;
            for (int i = 0; i < 5; i++)
                at(*p->turner, u"Children", i).Get<float>(u"Weight") = 9;
            tick(*p);
            const Members how = Inside(machine, *p->stand, u"StandTurnInfo");
            const auto part = [&](int i) { return at(*p->turner, u"Children", i).Get<float>(u"Weight"); };
            float sum = 0;
            for (int i = 0; i < 5; i++)
                sum += part(i);
            Expect(turning(*p) == turn && Near(how.Get<float>(u"TurnAngle"), float(to), 0.01f) && Near(how.Get<float>(u"TurnTime2Go"), std::fabs(float(to)) / 180 * 0.9f - 0.1f, 0.001f) && held(*p, 30) && yaw(*p) == 1000, "somebody turns to where the body should look, with an animation");
            Expect(Near(vector(*p->turner, u"TurnDirection"), { std::cos(all), std::sin(all), 0 }) && Near(part(first), 1 - weight) && Near(part(second), weight) && Near(sum, 1), "with those next to the angle");
            Expect(yes(*p->turns[first], u"bPlaying") && yes(*p->turns[second], u"bPlaying") && real(*p->turns[second], u"Rate") == 1 && how.Get<ScriptName>(u"TurnTreeName") == name(u"Stand") && how.Get<ScriptName>(u"TurnLinkName") == name(u"Turn"), "which play");
            // Which bones the animations of the turn move, unless something else does it
            const auto option = [&](ScriptObject& o, const char16_t* n) { const uint8_t* b = &byte(o, n); return b[0] * 100 + b[1] * 10 + b[2]; };
            Expect(option(*p->turns[2], u"RootBoneOption") == 222 && option(*p->turns[2], u"RootRotationOption") == 112 && yes(*p->turns[2], u"bTickWhenZeroWeight") && yes(*p->turns[2], u"bStopTickingOnStop"), "and move the person");

            // While they turn, they do not go at once
            wish(*p) = { std::cos(all), std::sin(all), 0 };
            for (int i = 0; i < 3; i++)
                tick(*p);
            const bool waits = now(*p) == p->stand && Near(real(*p->stand, u"PawnMovingTime"), 0.3f);
            yes(*p->stand, u"bTurnEndNotify") = true, yaw(*p) = 1000 + to * 182, tick(*p, 0.05f); // which the animation has done
            Expect(waits && now(*p) == p->move && !held(*p, 30) && shown(*p) == p->step, "until the turn is nearly over");
            Expect(Near(real(*p->step, u"CurrentTime"), to > 0 ? 0.6f : 0), "then with the other foot, if it was to the right");
        }
        {
            auto p = born();
            tick(*p), vector(*p->person, u"BodyDirection") = { 0, 1, 0 }, tick(*p);
            for (ScriptObject* one : { p->still, p->turns[1] })
                real(*one, u"NodeTotalWeight") = 1, StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->stands, *one);
            const bool others = turning(*p) == 1 && !held(*p, 31);
            real(*p->turns[1], u"NodeTotalWeight") = 0, StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->stands, *p->turns[1]);
            Expect(!others && turning(*p) == 0 && !held(*p, 30) && shown(*p) == p->still, "a turn ends with its animation");
        }
        {
            auto p = born();
            tick(*p), vector(*p->person, u"BodyDirection") = { 0, 1, 0 }, tick(*p);
            real(*p->still, u"NodeTotalWeight") = 1, StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->stands, *p->still);
            const bool other = turning(*p) == 1;
            StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->stands, *p->turns[1]);
            const bool unseen = turning(*p) == 1;
            real(*p->turns[1], u"NodeTotalWeight") = 1, StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->moves, *p->turns[1]);
            const bool elsewhere = turning(*p) == 1;
            real(*p->stand, u"PawnMovingTime") = 0.4f, wish(*p) = { 0, 1, 0 }, yaw(*p) = 8000;
            StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->stands, *p->turns[1]);
            Expect(other && unseen && elsewhere && now(*p) == p->move && real(*p->step, u"CurrentTime") == 0 && Near(vector(*p->person, u"BodyDirection"), { std::cos(8000 / 32768.0f * 3.14159265f), std::sin(8000 / 32768.0f * 3.14159265f), 0 }, 0.002f), "only with its own, and they go if they want to");
        }
        // Without an animation
        {
            auto p = born();
            yes(*p->stand, u"bAllowSlidingTurn") = true, real(*p->person, u"AnimatedTurnAngleLimit") = 200, tick(*p), vector(*p->person, u"BodyDirection") = { 0, 1, 0 }, tick(*p, 0.09f);
            const bool begins = turning(*p) == 5 && std::abs(yaw(*p) - 16384 / 5) < 3 && held(*p, 30) && shown(*p) == p->still;
            tick(*p, 0.18f);
            const bool goes_on = std::abs(yaw(*p) - 16384 * 3 / 5) < 3;
            tick(*p, 0.5f);
            Expect(begins && goes_on && turning(*p) == 0 && yaw(*p) == 16384 && !held(*p, 30), "a turn without an animation takes its time");
            vector(*p->person, u"BodyDirection") = { 1, 0, 0 }, tick(*p, 0.09f), real(*p->stand, u"PawnMovingTime") = 0.3f, wish(*p) = { 1, 0, 0 }, tick(*p, 0.01f);
            Expect(now(*p) == p->move, "and can be left for going at any time");
            yes(*p->stand, u"bAllowSlidingTurn") = false, wish(*p) = {}, tick(*p), vector(*p->person, u"BodyDirection") = { -1, 0, 0 }, tick(*p);
            Expect(std::abs(yaw(*p)) == 32768 && turning(*p) == 0, "or happens at once");
        }
        // Asked to turn
        {
            auto p = born();
            ScriptObject &turn = make(u"SHGame.PawnActionTurn"), &again = make(u"SHGame.PawnActionTurn"), &attack = make(u"SHGame.PawnActionAttackStandard");
            vector(turn, u"m_DesiredDirection") = { 0, 5, 7 }, tick(*p);
            const bool begins = ask(*p, turn) == ActionStatus::Busy && turning(*p) == 1 && in(*p->body, u"m_ActiveAction") == &turn;
            Expect(begins && ask(*p, again) == ActionStatus::Failed && ask(*p, attack) == ActionStatus::Failed && status(turn) == ActionStatus::Busy, "one turn at a time, and no attack meanwhile");
            real(*p->turns[3], u"NodeTotalWeight") = 1, StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->stands, *p->turns[3]);
            Expect(status(turn) == ActionStatus::Done && turning(*p) == 0, "it is done when its animation ends");
            byte(attack, u"m_Type") = 1, vector(again, u"m_DesiredDirection") = { 1, 0.1f, 0 };
            Expect(ask(*p, again) == ActionStatus::Done && turning(*p) == 0 && std::abs(yaw(*p) - 1039) < 3, "or at once, if it is a small one");
        }
        // Somebody who goes to the side keeps their direction
        {
            auto p = born();
            in(*p->mesh, u"LocomotionStyle") = kind(u"SHGame.LocomotionStyleStrafe"), tick(*p), vector(*p->person, u"BodyDirection") = { 0.8f, 0.6f, 0 }, tick(*p);
            const bool small = yaw(*p) == 0;
            wish(*p) = { 0, 1, 0 }, tick(*p);
            const bool turned = now(*p) == p->move && std::abs(yaw(*p) - 6711) < 3 && vector(*p->person, u"BodyDirection").x == 0.8f;
            Expect(small && turned, "while they stand only a big turn matters, and on the way the body keeps its own");
            ScriptObject &camera = *(in(*p->mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera")), &mode = make(u"SHGame.CameraModeStrafe");
            in(camera, u"ActiveCameraMode") = &mode, tick(*p);
            const bool still = vector(*p->person, u"BodyDirection").x == 0.8f;
            put(camera, u"CameraPaths", nullptr), tick(*p);
            const bool path = vector(*p->person, u"BodyDirection").x == 0;
            in(camera, u"ActiveCameraMode") = &make(u"SHGame.CameraModeOrbit"), ResizeArray(ElementOf(machine, camera, u"CameraPaths"), list(camera, u"CameraPaths"), 0), vector(*p->person, u"BodyDirection") = { 0.8f, 0.6f, 0 }, tick(*p);
            Expect(still && path && vector(*p->person, u"BodyDirection").x == 0, "unless the camera looks in another way");
        }
        // A camera that turns the person with it
        {
            auto p = born();
            in(*(in(*p->mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera")), u"ActiveCameraMode") = &make(u"SHGame.CameraModeStrafeLighter"), tick(*p);
            vector(*p->person, u"BodyDirection") = { 0, 1, 0 }, tick(*p, 0.045f);
            Expect(turning(*p) == 5 && std::abs(yaw(*p) - 1638) < 3, "with some ways to look nobody turns with an animation");
        }
        // Turning on the way
        {
            auto p = born();
            wish(*p) = { 1, 0, 0 }, tick(*p), wish(*p) = { 0, 1, 0 }, tick(*p, 0.05f);
            Expect(now(*p) == p->stand && yaw(*p) == 0, "a character stops for a sharp turn");
            p = born(), wish(*p) = { 1, 0, 0 }, tick(*p), wish(*p) = { 1, 1, 0 }, tick(*p, 0.0625f);
            const bool half = now(*p) == p->move && std::abs(yaw(*p) - 4096) < 3 && Near(vector(*p->person, u"BodyDirection"), { 0.70711f, 0.70711f, 0 });
            tick(*p, 0.2f);
            Expect(half && std::abs(yaw(*p) - 8192) < 2, "for others it takes a part of the time for a whole one");
            yes(*p->mind, u"bIsPlayer") = true, wish(*p) = { -1, 1, 0 }, tick(*p, 0.125f);
            const int32_t part = yaw(*p);
            tick(*p, 0.5f);
            Expect(now(*p) == p->move && std::abs(part - 12288) < 4 && std::abs(yaw(*p) - 24576) < 4, "the player turns always as fast");
        }
        // The coat
        {
            auto p = born();
            ScriptObject &cloth = *(in(*p->person, u"ClothEffect") = &make(u"SHGame.SHFXCloth")), &own = make(u"Engine.MaterialInstanceConstant"), &usual = make(u"Engine.MaterialInstanceConstant"), &shape = *(in(*p->mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh"));
            for (ScriptObject* one : { &own, &usual })
                more(*one, u"ScalarParameterValues").Get<ScriptName>(u"ParameterName") = name(u"codeClothShift");
            put(*p->mesh, u"Materials", &own), put(*p->mesh, u"Materials", nullptr), put(*p->mesh, u"Materials", nullptr), put(shape, u"Materials", nullptr), put(shape, u"Materials", &usual);
            const Members group = more(*p->tree, u"AnimGroups");
            group.Get<ScriptName>(u"GroupName") = name(u"Locomotion"), group.Get<float>(u"SynchPctPosition") = 0.125f;
            const auto value = [&](ScriptObject& o) { return at(o, u"ScalarParameterValues", 0).Get<float>(u"ParameterValue"); };
            tick(*p);
            const bool none = real(cloth, u"ClothMaterialParameter") == 0;
            wish(*p) = { 1, 0, 0 }, tick(*p);
            Expect(none && Near(real(cloth, u"ClothMaterialParameter"), 0.70711f) && Near(value(own), 0.70711f) && Near(value(usual), 0.70711f), "the coat swings with the steps");
            wish(*p) = {}, tick(*p);
            Expect(real(cloth, u"ClothMaterialParameter") == 0 && value(own) == 0 && value(usual) == 0, "and hangs when they stand");
        }
        // Falling
        {
            auto p = born();
            byte(*p->person, u"Physics") = 2, vector(*p->person, u"Velocity") = { 40, 20, -100 }, tick(*p);
            const bool ground = now(*p) == p->stand;
            vector(*p->person, u"Location").z = 400, tick(*p);
            Expect(ground && now(*p) == p->rest && status(*p->fall) == ActionStatus::Busy && Near(vector(*p->person, u"Velocity"), { 20, 10, -300 }), "with nothing below them they fall");
            ask(*p, *p->stop), vector(*p->person, u"Velocity") = { 40, 20, -500 }, wish(*p) = { 1, 0, 0 }, byte(*p->person, u"Physics") = 1, tick(*p);
            const bool goes = now(*p) == p->move;
            byte(*p->person, u"Physics") = 2, tick(*p);
            Expect(goes && now(*p) == p->rest && Near(vector(*p->person, u"Velocity"), { 20, 10, -500 }), "also when they go, and not slower than before");
        }

        // ---- Ways that take time ----
        {
            auto p = born();
            ScriptObject &equip = make(u"SHGame.PawnActionEquip"), &way = *p->way;
            yes(way, u"bSetSuccessToAction") = true, byte(way, u"RootMotionMode") = 2, byte(way, u"RootMotionRotationMode") = 2, byte(way, u"CollideWorld") = 2, byte(way, u"CollideActors") = 2, tick(*p);
            Expect(ask(*p, equip) == ActionStatus::Busy && !now(*p) && in(*p->body, u"m_TransitionState") == &way && in(*p->body, u"m_PendingState") == p->rest && in(way, u"m_PrevState") == p->stand && shown(*p) == p->passage, "a way to another state");
            Expect(byte(*p->mesh, u"RootMotionMode") == 0 && byte(*p->mesh, u"RootMotionRotationMode") == 1 && !yes(*p->person, u"bCollideWorld") && !yes(*p->person, u"bBlockActors") && yes(*p->person, u"bCollideActors"), "sets how the person moves meanwhile");
            tick(*p), ask(*p, *p->stop);
            const bool waits = in(*p->body, u"m_TransitionState") == &way && status(*p->stop) == ActionStatus::Taken && list(*p->body, u"m_ActionQueue").count == 1;
            yes(way, u"bRejectActions") = true, ask(*p, *p->go);
            const bool refuses = status(*p->go) == ActionStatus::New && list(*p->body, u"m_ActionQueue").count == 0 && status(*p->stop) == ActionStatus::Taken;
            yes(way, u"bFailActions") = true;
            Expect(waits && refuses && ask(*p, *p->go) == ActionStatus::Failed && in(*p->body, u"m_TransitionState") == &way, "actions wait, or are refused");
            real(*p->passage, u"NodeTotalWeight") = 1;
            StatesHearOfEnd(machine, p->state, *p->mesh, *p->arms, *p->on_way, *p->passage), StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->stands, *p->passage);
            const bool others = !yes(way, u"bAnimFinished");
            StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->on_way, *p->passage), tick(*p);
            Expect(others && now(*p) == p->rest && !in(*p->body, u"m_TransitionState") && !in(*p->body, u"m_PendingState") && in(*p->body, u"m_PreviousState") == &way && in(*p->body, u"m_PreviousTransition") == &way && status(equip) == ActionStatus::Done, "it ends with its animation");
            Expect(byte(*p->mesh, u"RootMotionMode") == 2 && byte(*p->mesh, u"RootMotionRotationMode") == 0 && yes(*p->person, u"bCollideWorld"), "and gives back what it has set");
        }
        {
            auto p = born();
            ScriptObject &equip = make(u"SHGame.PawnActionEquip"), &way = *p->way;
            yes(way, u"bFinishState") = true, ask(*p, equip);
            Expect(now(*p) == p->rest && status(equip) == ActionStatus::Busy && in(*p->body, u"m_PendingState") == p->rest, "one that waits for nothing is over at once");
            ask(*p, *p->stop), yes(way, u"bFinishState") = false, yes(*p->passage, u"bLooping") = true, ask(*p, equip);
            Expect(now(*p) == p->rest, "and one that would never end too");
            ask(*p, *p->stop), yes(*p->passage, u"bLooping") = false, ask(*p, equip), yes(way, u"bAnimFinished") = true, ask(*p, *p->stop);
            Expect(now(*p) == p->stand && status(*p->stop) == ActionStatus::Done, "an action finds the state after it");
            ask(*p, equip), LeaveStates(machine, p->state, *p->mesh);
            Expect(!in(*p->body, u"m_TransitionState") && !in(*p->body, u"m_PendingState"), "and it can be left");
            in(*p->graph, u"m_InitialState") = &way, yes(*p->mesh, u"bStopStates") = false, StartStage(machine, p->state, *p->mesh, *p->body);
            Expect(in(*p->body, u"m_TransitionState") == &way && in(*p->body, u"m_PendingState") == p->rest && !now(*p), "or be the first");
        }

        // ---- What is done with actions ----
        {
            auto p = born();
            ScriptObject &nothing = make(u"SHGame.PawnActionNothing"), &speech = make(u"SHGame.PawnActionSpeech"), &stop = *p->stop;
            tick(*p);
            Expect(ask(*p, nothing) == ActionStatus::Taken && list(*p->mesh, u"ReportedActions").count == 0, "an action that no state knows stays as it is");
            Expect(ask(*p, stop) == ActionStatus::Failed, "one that only others know has failed");
            Expect(ask(*p, speech) == ActionStatus::New, "speech is left to others");
            count(*p->mesh, u"StageNum") = 3, ask(*p, stop);
            const bool waits = status(stop) == ActionStatus::Taken && list(*p->mesh, u"ReportedActions").count == 1 && at(*p->mesh, u"ReportedActions", 0).Get<int32_t>(u"NCount") == 2 && at(*p->mesh, u"ReportedActions", 0).Get<ScriptObject*>(u"Action") == &stop;
            DoAction(machine, p->state, *p->mesh, &stop);
            Expect(waits && status(stop) == ActionStatus::Failed && list(*p->mesh, u"ReportedActions").count == 1, "once every stage has said no"), DoAction(machine, p->state, *p->mesh, nullptr);
            count(*p->mesh, u"StageNum") = 2, count(*p->go, u"m_Status") = int32_t(ActionStatus::Failed), DoAction(machine, p->state, *p->mesh, p->go);
            Expect(now(*p) == p->stand && status(*p->go) == ActionStatus::Failed, "a failed one is not begun");
            count(*p->go, u"m_Status") = int32_t(ActionStatus::Done), DoAction(machine, p->state, *p->mesh, p->go);
            Expect(now(*p) == p->move && status(*p->go) == ActionStatus::Done, "but one that is done, if it comes just now");
        }
        {
            auto p = born();
            ScriptObject &style = make(u"SHGame.PawnActionSetLocomotionStyle"), &look = make(u"SHGame.PawnActionLookAt"), &close = make(u"SHGame.PawnActionStartCloseCombat"), &harm = make(u"SHGame.PawnActionDamage");
            ScriptObject &head = control(*p, u"Engine.SkelControlLookAt", u"Head", u"Bip"), &free = control(*p, u"SHGame.SHSkelControlLookAt", u"Other", u"Bip");
            yes(free, u"bIgnoredByHandleLookingFunction") = true, real(head, u"ControlStrength") = 0.25f;
            yes(look, u"m_Enable") = true, ask(*p, look);
            Expect(status(look) == ActionStatus::Done && yes(*p->mesh, u"bIsLooking") && real(head, u"StrengthTarget") == 1 && Near(real(head, u"BlendTimeToGo"), 0.3f) && real(free, u"StrengthTarget") == 0, "somebody may look at things");
            yes(look, u"m_Enable") = false, ask(*p, look);
            Expect(!yes(*p->mesh, u"bIsLooking") && real(head, u"StrengthTarget") == 0 && Near(real(head, u"BlendTimeToGo"), 0.2f), "or no longer");
            in(style, u"Style") = kind(u"SHGame.LocomotionStyleBlindFire"), yes(*p->mesh, u"bIsLooking") = true;
            Expect(ask(*p, style) == ActionStatus::Done && in(*p->mesh, u"LocomotionStyle") == in(style, u"Style") && in(*p->mesh, u"WantedLocomotionStyle") == in(style, u"Style") && !yes(*p->mesh, u"bIsLooking"), "another way of walking, without looking");
            tick(*p), vector(*p->person, u"BodyDirection") = { 0, 1, 0 }, tick(*p);
            Expect(turning(*p) == 0 && yaw(*p) == 0, "which does not turn");
            in(close, u"m_Enemy") = &harm, ask(*p, close);
            Expect(in(*p->person, u"Contest_Enemy") == &harm, "who they fight with");
            Inside(machine, harm, u"m_PawnDamageInfo").Get<ScriptObject*>(u"m_DamageType") = kind(u"SHGame.SHDamageType"), count(*machine.DefaultObject(kind(u"SHGame.SHDamageType")), u"HitReaction") = -1;
            Expect(ask(*p, harm) == ActionStatus::Done, "a blow that nobody shows");
            count(*machine.DefaultObject(kind(u"SHGame.SHDamageType")), u"HitReaction") = 0;
            Expect(ask(*p, harm) == ActionStatus::Taken && !yes(*p->mesh, u"bTerminationRequested"), "and one that somebody should");
            count(*p->person, u"Health") = 0;
            Expect(ask(*p, harm) == ActionStatus::Done && yes(*p->mesh, u"bTerminationRequested") && in(*p->mesh, u"TerminalAction") == &harm && yes(*p->mesh, u"bActivateTerminalState") && !yes(*p->mesh, u"bStopAnimateWhenTerminated"), "the last one");
        }

        // ---- The end, and others who move the mesh ----
        {
            auto p = born();
            ScriptObject& last = make(u"SHGame.PawnActionNothing");
            tick(*p), in(*p->mesh, u"TerminalState") = p->rest, put(*p->mesh, u"IgnoreBlockingActors", p->person);
            yes(*p->way, u"bRejectActions") = false, ask(*p, *p->go), put(*p->body, u"m_ActionQueue", p->stop), count(*p->stop, u"m_Status") = 1;
            AskToEnd(machine, *p->mesh, &last, true, true);
            ScriptObject& later = make(u"SHGame.PawnActionNothing");
            AskToEnd(machine, *p->mesh, &later, false, false);
            Expect(status(later) == ActionStatus::Failed && in(*p->mesh, u"TerminalAction") == &last && now(*p) == p->move, "the end is asked for once");
            tick(*p);
            Expect(yes(*p->mesh, u"bTerminated") && !yes(*p->mesh, u"bTerminationRequested") && yes(*p->mesh, u"bStopAnimate") && now(*p) == p->rest && status(last) == ActionStatus::Done && in(*p->body, u"m_ActiveAction") == &last && !in(*p->mesh, u"TerminalAction"), "then comes the last state");
            Expect(status(*p->stop) == ActionStatus::Failed && status(*p->go) == ActionStatus::Failed && list(*p->body, u"m_ActionQueue").count == 0 && in(*p->body, u"m_PreviousState") == p->move && list(*p->mesh, u"IgnoreBlockingActors").count == 0, "all else has failed");
            Expect(ask(*p, *p->go) == ActionStatus::Failed && now(*p) == p->rest, "and nothing is done any more"), RestartStates(machine, p->state, *p->mesh);
            Expect(now(*p) == p->rest, "nor begun again");
        }
        {
            auto p = born();
            ScriptObject &start = make(u"SHGame.PawnActionExternalControlStart"), &stop = make(u"SHGame.PawnActionExternalControlStop");
            tick(*p), wish(*p) = { 1, 0, 0 }, tick(*p);
            Expect(ask(*p, start) == ActionStatus::Done && !now(*p) && !in(*p->body, u"m_PreviousState") && yes(*p->mesh, u"bStopStates") && byte(*p->mesh, u"RootMotionMode") == 2, "somebody else moves the mesh"), tick(*p);
            Expect(!now(*p) && ask(*p, stop) == ActionStatus::Done && now(*p) == p->stand && !yes(*p->mesh, u"bStopStates"), "and gives it back");
            tick(*p), RestartStates(machine, p->state, *p->mesh);
            Expect(now(*p) == p->stand && in(*p->body, u"m_PreviousState") == p->move && !in(*p->body, u"m_ActiveAction"), "from the beginning again");
            in(*p->body, u"m_ActiveState") = &make(u"SHGame.AnimStateDeath");
            Expect(fails([&] { tick(*p); }, "in an AnimStateDeath"), "other states are refused");
        }

        // ---- What is in the hand ----
        {
            auto p = born();
            ScriptObject &hand = control(*p, u"Engine.SkelControlBase", u"RightHandIK", u"Hand"), &foot = control(*p, u"Engine.SkelControlBase", u"FixLeftFoot", u"Foot"), &lamp = control(*p, u"Engine.SkelControlBase", u"FlashlightAiming", u"Hand"), &left = control(*p, u"Engine.SkelControlBase", u"LeftHandIK", u"Hand");
            ScriptObject &weapon = make(u"SHGame.SHInventory_Weapon"), &spec = *(in(weapon, u"m_WeaponSpec") = &make(u"SHGame.WeaponSpec")), &what = make(u"SHGame.WeaponDefinition");
            Inside(machine, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition") = &what, Inside(machine, spec, u"m_20Animation").Get<uint8_t>(u"m_UseIK") = 1;
            const Members point = more(*(in(*p->person, u"m_InventoryController") = &make(u"SHGame.Hands")), u"m_AttachPoints");
            point.Get<ScriptObject*>(u"m_Item") = point.Get<ScriptObject*>(u"m_Weapon") = &weapon;
            ScriptObject& walk = *machine.DefaultObject(kind(u"SHGame.LocomotionStyleWalk"));
            const auto update = [&] { UpdateAiming(machine, p->state, *p->mesh); };
            bool& aims = yes(*p->mesh, u"bIsAiming");
            uint8_t& type = byte(*p->mesh, u"AimingItemType");
            const auto weight = [&](Members entry) { return entry.Get<float>(u"TargetWeight"); };
            update();
            const bool hits = !aims && type == 0;
            Inside(machine, what, u"m_XFire").Get<bool>(u"m_Allowed") = true, update();
            const bool relaxed = !aims && type == 1;
            yes(walk, u"bFireWeaponAiming") = true, update();
            Expect(hits && relaxed && aims && type == 1 && list(*p->arms, u"ActiveChild").count == 1 && real(foot, u"StrengthTarget") == 1 && real(lamp, u"StrengthTarget") == 0 && real(hand, u"StrengthTarget") == 0, "a pistol is aimed, if the way of walking has it");
            const bool taken = !yes(*p->mesh, u"bIsLeftHandIK");
            SetLeftHand(machine, *p->mesh, true, false);
            Expect(taken && yes(*p->mesh, u"bIsLeftHandIK") && real(left, u"StrengthTarget") == 1, "with both hands");
            for (const auto& [gun, is] : { std::pair{ 1, 2 }, std::pair{ 2, 0 }, std::pair{ 3, 2 } })
            {
                Inside(machine, spec, u"m_30Fire").Get<uint8_t>(u"m_GunType") = uint8_t(gun), update();
                Expect(type == is && aims, "kinds of guns");
            }
            yes(*p->mesh, u"bForceDisableAiming") = true, real(hand, u"StrengthTarget") = real(hand, u"ControlStrength") = 1, update();
            Expect(!aims && !yes(*p->mesh, u"bForceDisableAiming") && weight(at(*p->arms, u"ActiveChild", 0)) == 0 && Near(at(*p->arms, u"ActiveChild", 0).Get<float>(u"BlendTime"), 0.1f) && real(hand, u"StrengthTarget") == 0 && real(foot, u"StrengthTarget") == 0, "or put down");
            ScriptObject& light = make(u"SHGame.SHInventory_Gadget");
            point.Get<ScriptObject*>(u"m_Item") = &light, yes(walk, u"bItemAiming") = true, update();
            const bool off = !aims;
            yes(light, u"m_Enabled") = true, update();
            Expect(off && aims && type == 0, "a thing that is on");
            point.Get<ScriptObject*>(u"m_Item") = nullptr, update();
            Expect(!aims, "with empty hands nobody aims");
            point.Get<ScriptObject*>(u"m_Item") = &make(u"SHGame.SHInventory_GadgetFlashUV");
            Expect(fails(update, "a lamp can be aimed"), "lamps are refused");
        }

        // ---- Looking back to the camera ----
        {
            auto p = born();
            ScriptObject &head = control(*p, u"Engine.SkelControlLookAt", u"Head", u""), &camera = *(in(*p->mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera"));
            in(camera, u"ActiveCameraMode") = &make(u"SHGame.CameraModeOrbit"), vector(*p->person, u"LookDirection") = { 0, 0, 1 }, vector(*p->person, u"Location") = { 10, 20, 30 };
            Field<Matrix>(machine, *p->mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, {});
            Vector& eye = Inside(machine, camera, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location");
            eye = { -100, 60, 30 };
            const auto update = [&] { UpdateLooking(machine, p->state, *p->mesh); };
            update();
            Expect(Near(vector(head, u"TargetLocation"), { 10, 20, 1030 }) && !yes(*p->mesh, u"bReverseCamera"), "the head turns to where they look");
            in(camera, u"ActiveCameraMode") = &make(u"SHGame.CameraModeReverse"), update();
            Expect(yes(*p->mesh, u"bReverseCamera") && yes(*p->mesh, u"bDisableLookAtLimits") && yes(*p->mesh, u"bIsLooking") && !yes(*p->mesh, u"bIsLookingOld") && Near(vector(head, u"TargetLocation"), { 10, 1020, 30 }), "over the shoulder, if the camera looks backwards");
            eye.y = -60, update();
            Expect(Near(vector(head, u"TargetLocation"), { 10, -980, 30 }), "over the nearer one");
            in(camera, u"ActiveCameraMode") = &make(u"SHGame.CameraModeOrbit"), update();
            Expect(!yes(*p->mesh, u"bReverseCamera") && !yes(*p->mesh, u"bIsLooking") && real(head, u"StrengthTarget") == 0, "and no longer");
        }

        // ---- More of turning ----
        // Two turns together: the longer one is played faster, so that both take the same time
        for (const auto& [to, one, other] : { std::tuple{ 112.5f, 3, 4 }, std::tuple{ -112.5f, 1, 2 } })
        {
            auto p = born();
            const float angle = to * 3.14159265f / 180;
            yes(*p->turner, u"bBlend90and180") = yes(*p->turner, u"bProcessTurnNodeExists") = true, vector(*p->person, u"BodyDirection") = { std::cos(angle), std::sin(angle), 0 }, tick(*p);
            const auto part = [&](int i) { return at(*p->turner, u"Children", i).Get<float>(u"Weight"); };
            Expect(Near(part(one), 0.75f) && Near(part(other), 0.25f) && part(0) == 0 && Near(real(*p->turns[one], u"Rate"), 2 / 3.0f) && Near(real(*p->turns[other], u"Rate"), 2) && !yes(*p->turns[0], u"bPlaying"), "a turn between a quarter and a half");
            Expect(byte(*p->turns[one], u"RootBoneOption") == 0 && byte(*p->turns[one], u"RootRotationOption") == 0, "which another node moves the person by");
            p = born(), yes(*p->turner, u"bBlend90and180") = true, in(*p->turns[other], u"AnimSeq") = nullptr, vector(*p->person, u"BodyDirection") = { std::cos(angle), std::sin(angle), 0 }, tick(*p);
            Expect(turning(*p) != 0 && !yes(*p->turns[one], u"bPlaying"), "not without both");
        }
        // Whom an attack is meant for
        for (const int how : { 0, 1, 2, 3 })
        {
            auto p = born();
            ScriptObject &attack = make(how == 3 ? u"SHGame.PawnActionBlockStart" : u"SHGame.PawnActionAttackStandard"), &enemy = make(u"SHGame.SHPawn");
            vector(enemy, u"Location") = { 0, -50, 0 }, vector(enemy, u"Velocity") = { 0, 200, 0 };
            if (how == 3)
                vector(attack, u"m_Direction") = { 0, 2, 0 };
            else
                byte(attack, u"m_Type") = uint8_t(how), in(attack, u"m_Target") = how == 2 ? nullptr : &enemy, vector(attack, u"m_TargetPosition") = { 0, 70, 0 }, real(attack, u"m_PredictionTime") = 0.5f;
            in(*p->body, u"m_ActiveAction") = &attack;
            if (how == 0)
            {
                Expect(fails([&] { EnterState(machine, p->state, *p->stand); }, "without a body"), "an enemy without a body");
                ScriptObject &body = *(in(enemy, u"Mesh") = &make(u"SHGame.SHAnimSkelMeshComponent")), &shape = *(in(body, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh")), &spot = make(u"Engine.SkeletalMeshSocket");
                named(spot, u"SocketName") = name(u"FireAttackWeakSpot"), named(spot, u"BoneName") = name(u"chest"), vector(spot, u"RelativeLocation") = { 0, 5, 0 }, vector(spot, u"RelativeScale") = { 1, 1, 1 }, put(shape, u"Sockets", &spot);
                Skeleton& bones = p->state.skeletons[&shape];
                bones.bones = { name(u"chest") }, bones.parents = { 0 }, bones.rest = { {} };
                more(body, u"SpaceBases"), *reinterpret_cast<BoneAtom*>(list(body, u"SpaceBases").data) = { { 0, 0, 0, 1 }, { 0, 90, 0 }, 1 };
                Field<Matrix>(machine, body, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 100, 0, 0 });
            }
            EnterState(machine, p->state, *p->stand);
            const int32_t to = Inside(machine, *p->stand, u"StandTurnInfo").Get<Rotator>(u"TargetRotation").yaw;
            Expect(how == 0 ? std::abs(to - 7925) < 3 && turning(*p) == 0 && status(attack) == ActionStatus::Done : std::abs(to - 16384) < 3 && turning(*p) == 1, "somebody turns to what they attack: a spot of its body, where it will be, a place, or a way");
        }
        {
            auto p = born();
            in(*p->body, u"m_ActiveAction") = &make(u"SHGame.PawnActionAttack");
            Expect(fails([&] { EnterState(machine, p->state, *p->stand); }, "where an unusual attack goes to"), "other attacks are refused");
            in(*p->body, u"m_ActiveAction") = p->stop, count(*p->stop, u"m_Status") = 2, yes(*p->stand, u"bTurnEndNotify") = true, real(*p->stand, u"PawnMovingTime") = 7, EnterState(machine, p->state, *p->stand);
            Expect(status(*p->stop) == ActionStatus::Done && !yes(*p->stand, u"bTurnEndNotify") && real(*p->stand, u"PawnMovingTime") == 0, "standing begins anew");
        }
        // A way of walking that does not turn
        {
            auto p = born();
            bool& straight = yes(*machine.DefaultObject(kind(u"SHGame.LocomotionStyleWalk")), u"bNoTurning");
            tick(*p), vector(*p->person, u"BodyDirection") = { 0, 1, 0 }, wish(*p) = { 1, 0, 0 }, straight = true, tick(*p);
            straight = false;
            Expect(now(*p) == p->move && turning(*p) == 0, "goes at once");
        }
        // Going begins with looking and walking
        {
            auto p = born();
            tick(*p), yes(*p->mesh, u"bIsLooking") = false, byte(*p->person, u"Physics") = 0, wish(*p) = { 1, 0, 0 }, tick(*p);
            Expect(yes(*p->mesh, u"bIsLooking") && byte(*p->person, u"Physics") == 1, "somebody who goes walks, and looks around");
            ScriptObject& turn = make(u"SHGame.PawnActionTurn");
            p = born(), tick(*p), vector(turn, u"m_DesiredDirection") = { 0, 1, 0 }, ask(*p, turn), ask(*p, *p->go);
            Expect(now(*p) == p->move && status(turn) == ActionStatus::Done && !held(*p, 30), "and what they stood for is done");
            p = born(), tick(*p), vector(turn, u"m_DesiredDirection") = { 0, 1, 0 }, ask(*p, turn), vector(*p->person, u"BodyDirection") = {}, ask(*p, *p->fall), ask(*p, *p->stop);
            ScriptObject& next = make(u"SHGame.PawnActionTurn");
            vector(next, u"m_DesiredDirection") = { 0, 1, 0 };
            count(*p->go, u"m_Status") = 2, in(*p->body, u"m_ActiveAction") = p->go, ask(*p, next);
            Expect(status(*p->go) == ActionStatus::Done && status(next) == ActionStatus::Busy, "a new turn too ends what was before");
        }

        // ---- The last state, and what waits ----
        {
            auto p = born();
            tick(*p), in(*p->mesh, u"TerminalState") = p->move, AskToEnd(machine, *p->mesh, nullptr, true, false), tick(*p);
            Expect(yes(*p->mesh, u"bTerminated") && byte(*p->mesh, u"RootMotionMode") == 3 && byte(*p->mesh, u"RootMotionRotationMode") == 0 && status(*p->stop) == ActionStatus::Failed && !in(*p->body, u"m_ActiveAction"), "the last state begins, and has its turns");
            p = born(), put(*p->mesh, u"IgnoreBlockingClasses", p->person), put(*p->body, u"m_ActionQueue", p->go), tick(*p);
            Expect(now(*p) == p->stand && list(*p->body, u"m_ActionQueue").count == 0, "what waits has its turn"), RestartStates(machine, p->state, *p->mesh);
            Expect(list(*p->mesh, u"IgnoreBlockingClasses").count == 0 && byte(*p->mesh, u"RootMotionRotationMode") == 1, "all is as at the beginning");
            in(*p->way, u"m_NextState") = nullptr, in(*p->body, u"m_ActiveState") = nullptr, in(*p->body, u"m_TransitionState") = p->way, yes(*p->way, u"bAnimFinished") = true, byte(*p->way, u"CollideActors") = 1, yes(*p->person, u"bCollideActors") = false, tick(*p);
            Expect(!now(*p) && !in(*p->body, u"m_TransitionState") && yes(*p->person, u"bCollideActors"), "a way that leads nowhere"), ask(*p, *p->go);
            Expect(!now(*p), "from where nothing goes on");
        }

        // ---- Controls ----
        {
            auto p = born();
            ScriptObject &lamp = control(*p, u"Engine.SkelControlBase", u"FlashlightAiming", u"Hand"), &left = control(*p, u"Engine.SkelControlBase", u"LeftHandIK", u"Hand"), &after = make(u"Engine.SkelControlBase"), &hand = control(*p, u"Engine.SkelControlBase", u"RightHandIK", u"Hand");
            in(left, u"NextControl") = &after, yes(left, u"bPropagateSetActive") = true, real(after, u"BlendInTime") = 2, real(left, u"BlendTimeToGo") = 9;
            ScriptObject &weapon = make(u"SHGame.SHInventory_Weapon"), &spec = *(in(weapon, u"m_WeaponSpec") = &make(u"SHGame.WeaponSpec")), &what = make(u"SHGame.WeaponDefinition");
            Inside(machine, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition") = &what, Inside(machine, spec, u"m_20Animation").Get<uint8_t>(u"m_UseIK") = 2, Inside(machine, what, u"m_XFire").Get<bool>(u"m_Allowed") = true;
            const Members point = more(*(in(*p->person, u"m_InventoryController") = &make(u"SHGame.Hands")), u"m_AttachPoints");
            point.Get<ScriptObject*>(u"m_Item") = point.Get<ScriptObject*>(u"m_Weapon") = &weapon;
            bool& holds = yes(*p->mesh, u"bIsLeftHandIK");
            LeaveStates(machine, p->state, *p->mesh);
            const bool free = !holds;
            ReturnToStates(machine, p->state, *p->mesh);
            const bool stands = holds && real(left, u"StrengthTarget") == 1 && Near(real(after, u"BlendTimeToGo"), 2) && real(after, u"StrengthTarget") == 1;
            LeaveStates(machine, p->state, *p->mesh);
            Expect(free && stands && !holds && real(left, u"StrengthTarget") == 0, "whoever stands holds a big weapon with both hands"), in(*p->graph, u"m_InitialState") = p->move, ReturnToStates(machine, p->state, *p->mesh);
            Expect(holds, "whoever goes too"), LeaveStates(machine, p->state, *p->mesh);
            Expect(!holds, "until they stop");
            // Aiming takes as long as it takes to be shown
            in(*p->body, u"m_ActiveState") = p->stand;
            yes(*machine.DefaultObject(kind(u"SHGame.LocomotionStyleStrafe")), u"bFireWeaponAiming") = true, more(*p->aims, u"SubTreeInfos").Get<float>(u"BlendTime") = 0.4f, real(lamp, u"ControlStrength") = 0.5f, holds = false;
            SetStyle(machine, p->state, *p->mesh, kind(u"SHGame.LocomotionStyleStrafe"));
            Expect(yes(*p->mesh, u"bIsAiming") && holds && Near(real(lamp, u"BlendTimeToGo"), 0.1f) && real(lamp, u"StrengthTarget") == 0 && real(lamp, u"ControlStrength") == 0.5f, "another way of walking may have them aim");
            real(hand, u"ControlStrength") = 0.5f, point.Get<ScriptObject*>(u"m_Item") = nullptr, UpdateAiming(machine, p->state, *p->mesh);
            Expect(!yes(*p->mesh, u"bIsAiming") && Near(real(lamp, u"BlendTimeToGo"), 0.025f) && Near(real(hand, u"BlendTimeToGo"), 0.4f), "and it takes less to stop");
            real(lamp, u"ControlStrength") = 0, yes(*p->mesh, u"bIsAiming") = true, UpdateAiming(machine, p->state, *p->mesh);
            Expect(real(lamp, u"BlendTimeToGo") == 0, "or no time");
            const auto style = in(*p->mesh, u"LocomotionStyle");
            SetStyle(machine, p->state, *p->mesh, nullptr);
            Expect(in(*p->mesh, u"LocomotionStyle") == style, "no way of walking is none");
        }
        {
            auto p = born();
            ScriptObject &head = control(*p, u"Engine.SkelControlLookAt", u"Head", u"head"), &camera = *(in(*p->mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera")), &shape = *(in(*p->mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh"));
            Skeleton& bones = p->state.skeletons[&shape];
            bones.bones = { name(u"root"), name(u"head") }, bones.parents = { 0, 0 }, bones.rest = { {}, {} };
            in(camera, u"ActiveCameraMode") = &make(u"SHGame.CameraModeReverse"), vector(*p->person, u"Location") = { 0, 0, 40 }, Field<Rotator>(machine, *p->person, u"Rotation") = { 0, 8192, 0 };
            Vector& eye = Inside(machine, camera, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location");
            eye = { 100, 90, 0 };
            Matrix& world_of = Field<Matrix>(machine, *p->mesh, u"LocalToWorld");
            world_of = Matrix::FromRotationAndOrigin({ 0, 16384, 0 }, { 10, 20, 30 });
            for (size_t i = 0; i < 3; i++)
                for (size_t k = 0; k < 3; k++)
                    world_of.m[i][k] *= 2; // the size does not count
            Expect(fails([&] { UpdateLooking(machine, p->state, *p->mesh); }, "a head that is nowhere"), "a head has a place");
            more(*p->mesh, u"SpaceBases"), more(*p->mesh, u"SpaceBases"), reinterpret_cast<BoneAtom*>(list(*p->mesh, u"SpaceBases").data)[1] = { { 0, 0, 0, 1 }, { 5, 0, 60 }, 1 };
            UpdateLooking(machine, p->state, *p->mesh);
            Expect(Near(vector(head, u"TargetLocation"), { 10 + 707.107f, 25 - 707.107f, 90 }, 0.1f), "they look back from where the head is"), eye = { 90, 100, 0 }, UpdateLooking(machine, p->state, *p->mesh);
            Expect(Near(vector(head, u"TargetLocation"), { 10 - 707.107f, 25 + 707.107f, 90 }, 0.1f), "to the side of the camera");
            LetLook(machine, *p->mesh, false);
            const bool kept = yes(*p->mesh, u"bIsLookingOld");
            StopLooking(machine, *p->mesh);
            const bool dropped = !yes(*p->mesh, u"bIsLookingOld") && yes(*p->mesh, u"bIsLooking");
            LetLook(machine, *p->mesh, false), in(camera, u"ActiveCameraMode") = nullptr, UpdateLooking(machine, p->state, *p->mesh);
            Expect(kept && dropped && yes(*p->mesh, u"bIsLooking") && !yes(*p->mesh, u"bReverseCamera"), "and afterwards go on looking, if somebody wanted that meanwhile");
        }

        // ---- The stages of animations ----
        {
            auto p = born();
            for (int i = 0; i < 8; i++)
                InsertInArray(ElementOf(machine, *p->mesh, u"AnimTickWeightsArray"), list(*p->mesh, u"AnimTickWeightsArray"), 0, 1);
            real(*p->body, u"NodeTotalWeight") = real(*p->arms, u"NodeTotalWeight") = 1;
            const auto play = [&](ScriptObject& branch, int32_t child, float seconds, bool anew = true, bool exact = false) { PlayOnBranch(machine, p->state, branch, child, seconds, true, anew, exact); };
            const auto turn = [&](ScriptObject& stage, float seconds) { TickStage(machine, stage, seconds); };
            const auto weight = [&](ScriptObject& o, int32_t i) -> float& { return at(o, u"Children", i).Get<float>(u"Weight"); };
            const auto active = [&](ScriptObject& stage) { return list(stage, u"ActiveChild").count; };
            const auto entry = [&](ScriptObject& stage, int32_t i, const char16_t* n) -> float& { return at(stage, u"ActiveChild", i).Get<float>(n); };
            ScriptObject &body = *p->body, &arms = *p->arms;
            count(*p->arms, u"TickArrayIndex") = 3, count(*p->moves, u"TickArrayIndex") = 2;
            weight(body, 0) = weight(body, 3) = 0.5f, turn(body, 0.1f);
            Expect(weight(body, 3) == 1 && reinterpret_cast<float*>(list(*p->mesh, u"AnimTickWeightsArray").data)[3] == 1, "the next stage always counts");
            play(*p->stands, 0, 0.4f), turn(body, 0.1f);
            Expect(weight(body, 0) == 1 && weight(*p->stands, 0) == 1 && Near(entry(body, 0, u"BlendWeight"), 0.25f) && Near(entry(body, 0, u"BlendTime"), 0.3f), "the first animation of the lowest stage counts whole");
            play(*p->aims, 0, 0.4f), turn(arms, 0.1f);
            Expect(weight(arms, 0) == 1 && Near(weight(*p->aims, 0), 0.25f), "above it comes slowly"), turn(arms, 0.2f), turn(arms, 0.2f);
            Expect(weight(*p->aims, 0) == 1 && entry(arms, 0, u"BlendWeight") == 1 && entry(arms, 0, u"BlendTime") == 0, "until it is there");
            play(*p->moves, 0, 0.2f), turn(body, 0.05f);
            Expect(active(body) == 2 && weight(*p->stands, 0) == 1 && Near(weight(*p->moves, 0), 0.25f) && weight(body, 1) == 1 && reinterpret_cast<float*>(list(*p->mesh, u"AnimTickWeightsArray").data)[2] == 1, "another comes over it"), turn(body, 0.2f);
            Expect(active(body) == 1 && weight(*p->stands, 0) == 0 && weight(body, 0) == 0 && weight(*p->moves, 0) == 1 && weight(body, 1) == 1 && LastBranch(machine, body) == p->moves, "and takes its place");
            play(*p->moves, 0, 0.8f);
            Expect(active(body) == 1 && entry(body, 0, u"BlendTime") == 0, "the same again changes nothing");
            FadeStage(machine, body, 0.5f), turn(body, 0.1f);
            Expect(entry(body, 0, u"TargetWeight") == 0 && Near(entry(body, 0, u"BlendWeight"), 0.8f) && Near(entry(body, 0, u"BlendTime"), 0.4f) && weight(*p->moves, 0) == 1, "it fades"), play(*p->moves, 0, 0.5f);
            Expect(active(body) == 2 && entry(body, 1, u"BlendWeight") == 0, "to begin again it needs another place"), FadeStage(machine, body, 0.2f);
            Expect(Near(entry(body, 0, u"BlendTime"), 0.2f), "no later than others"), FadeStage(machine, body, 0.3f);
            Expect(Near(entry(body, 0, u"BlendTime"), 0.2f), "but not later than before"), real(body, u"FadeOutTime") = 0.1f, FadeStage(machine, body, 0.3f), turn(body, 0.15f);
            Expect(active(body) == 0 && weight(*p->moves, 0) == 0 && weight(body, 1) == 0 && !LastBranch(machine, body), "or as long as the stage says");

            // Its own time, and what is told by the animation
            const Members info = more(*p->on_way, u"SubTreeInfos");
            info.Get<float>(u"BlendTime") = 0.7f, info.Get<uint8_t>(u"BlendType") = 2, info.Get<bool>(u"bAdditiveBlend") = info.Get<bool>(u"bClearSeqWhenNotUsed") = true;
            play(*p->on_way, 0, 0.2f), play(*p->stands, 0, 0.2f), byte(*p->moves, u"BlendType") = 3, play(*p->moves, 0, 0.2f), play(*p->on_way, 0, 0.2f, true, true);
            Expect(Near(entry(body, 0, u"BlendTime"), 0.7f) && Near(entry(body, 3, u"BlendTime"), 0.2f) && at(body, u"ActiveChild", 0).Get<uint8_t>(u"BlendType") == 2 && at(body, u"ActiveChild", 2).Get<uint8_t>(u"BlendType") == 3, "a part may have its own time");
            ScriptObject& data = make(u"OurGameAnim.AnimMetaData_SetBlendTime");
            real(data, u"BlendTime") = 0.9f, put(*in(*p->step, u"AnimSeq"), u"MetaData", &make(u"OurGameAnim.AnimMetaData_SetBlendOut")), put(*in(*p->step, u"AnimSeq"), u"MetaData", &data), entry(body, 0, u"BlendWeight") = 0.5f;
            play(*p->moves, 0, 0.2f);
            Expect(active(body) == 5 && Near(entry(body, 4, u"BlendTime"), 0.9f) && entry(body, 0, u"TargetWeight") == 0 && Near(entry(body, 0, u"BlendTime"), 0.1f) && entry(body, 1, u"TargetWeight") == 1, "or the animation; and the oldest of more than four has to go");
            entry(body, 0, u"TargetWeight") = 0, entry(body, 0, u"BlendTime") = 0, turn(body, 0.01f);
            const bool needed = in(*p->passage, u"AnimSeq") != nullptr && active(body) == 4;
            entry(body, 2, u"TargetWeight") = 0, entry(body, 2, u"BlendTime") = 0, turn(body, 0.01f);
            Expect(needed && !in(*p->passage, u"AnimSeq"), "what is not used any more is forgotten, if it should be");

            // What adds to others can come back
            ResizeArray(ElementOf(machine, body, u"ActiveChild"), list(body, u"ActiveChild"), 0), play(*p->on_way, 0, 0.7f), entry(body, 0, u"TargetWeight") = 0, entry(body, 0, u"BlendWeight") = 0.5f, play(*p->on_way, 0, 0.7f);
            Expect(active(body) == 1 && entry(body, 0, u"TargetWeight") == 1 && Near(entry(body, 0, u"BlendTime"), 0.35f), "on its way out it turns back");
            // One that is over and over
            yes(*p->still, u"bLooping") = true, real(*p->still, u"CurrentTime") = 1.5f, real(*p->still, u"PreviousTime") = 1.25f, play(*p->stands, 0, 0.2f, false);
            const bool goes_on = real(*p->still, u"CurrentTime") == 1.5f && real(*p->still, u"PreviousTime") == 1.25f;
            play(*p->stands, 0, 0.2f, true);
            Expect(goes_on && real(*p->still, u"CurrentTime") == 0 && real(*p->still, u"PreviousTime") == 0, "goes on, if it should not begin anew");
            Expect(StageNamed(machine, *p->mesh, name(u"Arms")) == &arms && StageNamed(machine, *p->mesh, name(u"Body")) == &body && !StageNamed(machine, *p->mesh, name(u"Aim")), "stages by their names");
            Expect(fails([&] { turn(node(*p, u"OurGameAnim.AnimStageNode"), 0.1f); }, "in no tree"), "a stage is in a tree");
            Expect(ChildNamed(machine, *p->stands, name(u"Turn")) == 1 && ChildNamed(machine, *p->stands, {}) == 0 && ChildNamed(machine, *p->stands, name(u"Aim")) == -1 && ChildNamed(machine, node(*p, u"OurGameAnim.AnimSubTreeNode"), {}) == -1, "and parts by theirs");
        }
        // ---- Falling ----
        const auto item = [&](ScriptObject& o, const char16_t* n, int32_t i) -> ScriptObject*& { return reinterpret_cast<ScriptObject**>(list(o, n).data)[i]; };
        const auto falling = [&](float height) { // somebody in the air, whose fall begins at once
            auto p = born();
            ScriptObject &fall = *(p->way = &make(u"SHGame.AnimStateFall")), &branch = node(*p, u"OurGameAnim.AnimSubTreeNode", u"Fall");
            below(*p->body, branch), p->on_way = &branch;
            float length = 1;
            for (const char16_t* one : { u"Falling", u"BeforeImpactSlow", u"BeforeImpactMedium", u"BeforeImpactFast", u"AfterImpactSlow", u"AfterImpactMedium", u"AfterImpactFast" })
            {
                ScriptObject& part = animation(*p, length);
                below(branch, part, one), real(part, u"AnimEndPct") = 1, length = 0.2f;
            }
            in(fall, u"m_NextState") = p->rest, in(fall, u"m_AnimStageNode") = p->body, real(fall, u"FallAnimDistance") = 30, real(fall, u"SmallImpactHeight") = 50, real(fall, u"MiddleImpactHeight") = 200, real(fall, u"HighImpactHeight") = 400;
            for (int32_t i = 0; i < list(*p->stand, u"m_OutputStates").count; i++)
                if (ScriptObject*& one = item(*p->stand, u"m_OutputStates", i); one->type->id == program.Find(u"OurGameAnim.AnimStatePlay"))
                    one = &fall;
            byte(*p->person, u"Physics") = 2, vector(*p->person, u"Location").z = height;
            ask(*p, make(u"SHGame.PawnActionEquip"));
            return p;
        };
        const auto falls_to = [&](Person& p, float height, float seconds = 0.1f) { // the body and its mesh
            vector(*p.person, u"Location").z = height, Field<Matrix>(machine, *p.mesh, u"LocalToWorld").m[3][2] = height;
            tick(p, seconds);
        };
        const auto child = [&](Person& p, int i) { return at(*p.on_way, u"Children", i).Get<ScriptObject*>(u"Anim"); };
        {
            auto p = falling(1000);
            ScriptObject& fall = *p->way;
            Expect(in(*p->body, u"m_TransitionState") == &fall && !now(*p) && in(fall, u"FallTreeNode") == p->on_way && vector(fall, u"InitialPawnLocation").z == 1000 && !yes(fall, u"bTransitionFinished"), "falling is a way to another state, that begins where they are");
            const bool done = status(*in(*p->body, u"m_ActiveAction")) == ActionStatus::Done;
            vector(*p->person, u"Velocity") = { 1, 2, -30 }, falls_to(*p, 971);
            const bool little = !yes(fall, u"bFallingPhase") && vector(fall, u"PreviousPawnVelocity") == Vector{ 1, 2, -30 };
            falls_to(*p, 970);
            Expect(done && little && yes(fall, u"bFallingPhase") && shown(*p) == child(*p, 0) && yes(*child(*p, 0), u"bPlaying"), "after a while it shows");
            falls_to(*p, 950);
            const bool far_off = !yes(fall, u"bBeforeImpactPhase");
            // 0.2 seconds before the ground: 0.2 * 300 + 1000 * 0.2 * 0.2 / 2 = 80 below them
            vector(*p->person, u"Velocity").z = -300, falls_to(*p, 81);
            const bool above = !yes(fall, u"bBeforeImpactPhase");
            falls_to(*p, 79);
            Expect(far_off && above && yes(fall, u"bBeforeImpactPhase") && shown(*p) == child(*p, 3), "shortly before the ground they prepare for it");
            falls_to(*p, 78);
            const bool goes_on = in(*p->body, u"m_TransitionState") == &fall && shown(*p) == child(*p, 3);
            byte(*p->person, u"Physics") = 1, falls_to(*p, 42);
            Expect(goes_on && yes(fall, u"bAfterImpactPhase") && !yes(fall, u"bTransitionFinished") && shown(*p) == child(*p, 6), "and land");
            falls_to(*p, 42);
            const bool lies = in(*p->body, u"m_TransitionState") == &fall;
            for (int i = 0; i < 7; i++)
                real(*child(*p, i), u"NodeTotalWeight") = 1;
            for (int i = 0; i < 4; i++)
                StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->on_way, *child(*p, i));
            const bool others = yes(fall, u"bTransitionFinished");
            StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->stands, *child(*p, 6));
            const bool elsewhere = yes(fall, u"bTransitionFinished");
            StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->on_way, *child(*p, 6));
            Expect(lies && !others && !elsewhere && yes(fall, u"bTransitionFinished"), "until that animation is over");
            tick(*p);
            Expect(now(*p) == p->rest && !in(*p->body, u"m_TransitionState") && !in(*p->body, u"m_PendingState") && in(*p->body, u"m_PreviousState") == &fall && in(*p->body, u"m_PreviousTransition") == &fall, "then they go on");
        }
        // How far it was
        for (const auto& [deep, before, after] : { std::tuple{ 50, -1, -1 }, std::tuple{ 51, 1, 4 }, std::tuple{ 200, 1, 4 }, std::tuple{ 201, 2, 5 }, std::tuple{ 400, 2, 5 }, std::tuple{ 401, 3, 6 } })
        {
            auto p = falling(float(45 + deep));
            vector(*p->person, u"Velocity").z = -500, falls_to(*p, 45);
            const bool ready = shown(*p) == child(*p, before < 0 ? 0 : before) && yes(*p->way, u"bBeforeImpactPhase") == (before >= 0);
            byte(*p->person, u"Physics") = 1, falls_to(*p, 45);
            Expect(ready && (after < 0 ? now(*p) == p->rest : shown(*p) == child(*p, after)), "by how deep it was");
        }
        {
            // The time that the animation takes until then
            auto p = falling(1000);
            ScriptObject &one = *child(*p, 3), &sequence = *in(one, u"AnimSeq");
            const auto meets = [&](float height) {
                yes(*p->way, u"bBeforeImpactPhase") = false, vector(*p->person, u"Velocity") = { 0, 0, -300 }, falls_to(*p, height);
                return yes(*p->way, u"bBeforeImpactPhase");
            };
            real(sequence, u"SequenceLength") = 1, real(one, u"AnimEndPct") = 0.4f, real(sequence, u"RateScale") = 2;
            const bool part = !meets(81) && meets(79);
            real(sequence, u"RateScale") = 0, real(one, u"AnimEndDeltaTime") = 0.6f, real(one, u"Rate") = 2;
            const bool shorter = !meets(81) && meets(79);
            real(one, u"Rate") = 0, real(one, u"AnimEndDeltaTime") = 0.8f;
            const bool plain = !meets(81) && meets(79);
            real(one, u"AnimEndDeltaTime") = 2;
            Expect(part && shorter && plain && !meets(1), "only what it plays counts, at its speed");
        }
        {
            auto p = falling(1000);
            ScriptObject &fall = *p->way, &again = make(u"SHGame.PawnActionFall"), &attack = make(u"SHGame.PawnActionAttackStandard"), &harm = make(u"SHGame.PawnActionDamage"), &other = make(u"SHGame.PawnActionStand"), &land = make(u"SHGame.PawnActionLand"), &land_again = make(u"SHGame.PawnActionLand");
            Expect(ask(*p, again) == ActionStatus::Done && ask(*p, attack) == ActionStatus::Failed && ask(*p, harm) == ActionStatus::Done && list(*p->body, u"m_ActionQueue").count == 0 && in(*p->body, u"m_TransitionState") == &fall, "who falls takes no other notice of blows, and does not attack");
            Expect(ask(*p, other) == ActionStatus::Taken && list(*p->body, u"m_ActionQueue").count == 1, "others wait");
            falls_to(*p, 700);
            Expect(ask(*p, land) == ActionStatus::Done && yes(fall, u"bAfterImpactPhase") && !yes(fall, u"bTransitionFinished") && in(*p->body, u"m_ActiveAction") == &land && shown(*p) == child(*p, 5), "being asked to land is landing");
            Expect(ask(*p, land_again) == ActionStatus::Done && in(*p->body, u"m_ActiveAction") == &land, "once");
            byte(*p->person, u"Physics") = 2, yes(fall, u"bTransitionFinished") = true, tick(*p);
            Expect(byte(*p->person, u"Physics") == 1 && now(*p) == p->stand && status(other) == ActionStatus::Done, "afterwards they walk, and do what waited");
        }
        for (const char16_t* one : { u"SHGame.PawnActionStartCloseCombat", u"SHGame.PawnActionActionPointUse", u"SHGame.PawnActionSlideStart" })
        {
            auto p = falling(1000);
            ScriptObject& action = make(one);
            leads(*p->rest, one, *p->move);
            Expect(ask(*p, action) == ActionStatus::Busy && now(*p) == p->move && in(*p->body, u"m_ActiveAction") == &action, "some actions end a fall");
        }
        {
            auto p = born();
            ScriptObject& fall = make(u"SHGame.AnimStateFall");
            EnterState(machine, p->state, fall);
            const bool nobody = yes(fall, u"bTransitionFinished");
            in(fall, u"m_AnimStageNode") = p->body, yes(fall, u"bTransitionFinished") = false, EnterState(machine, p->state, fall);
            Expect(nobody && yes(fall, u"bTransitionFinished") && !in(fall, u"FallTreeNode"), "without animations for it a fall is over at once");
        }

        // ---- Blocking ----
        const auto blocking = [&](bool turning_first = false) {
            auto p = born();
            ScriptObject &block = *(p->way = &make(u"SHGame.AnimStateBlock")), &start = make(u"SHGame.PawnActionBlockStart");
            in(block, u"m_AnimStageNode") = p->body, real(block, u"RotationRate") = 0.5f, real(block, u"WaitTime") = 9;
            leads(*p->stand, u"SHGame.PawnActionBlockStart", block), leads(block, u"SHGame.PawnActionBlockStop", *p->stand);
            tick(*p);
            if (turning_first)
                vector(*p->person, u"BodyDirection") = { 0, 1, 0 }, tick(*p);
            vector(start, u"m_Direction") = { 1, 0, 0 };
            ask(*p, start);
            return p;
        };
        const auto block_turn = [&](Person& p) { return Inside(machine, *p.way, u"BlockTurnInfo"); };
        {
            auto p = blocking();
            ScriptObject& block = *p->way;
            Expect(now(*p) == &block && held(*p, 2) && in(*p->mesh, u"LocomotionStyle") == kind(u"SHGame.LocomotionStyleBlock") && in(block, u"PrevLocomotionStyle") == kind(u"SHGame.LocomotionStyleWalk") && in(block, u"StandTreeNode") == p->stands && Near(real(block, u"WaitTime"), 0.2f) && list(block, u"TurnActions").count == 1 && byte(*p->mesh, u"RootMotionMode") == 3 && byte(*p->mesh, u"RootMotionRotationMode") == 1, "who blocks moves in another way");
            ScriptObject& start = *item(block, u"TurnActions", 0);
            tick(*p, 0.15f);
            const bool waits = list(block, u"TurnActions").count == 1 && status(start) == ActionStatus::Busy;
            vector(*p->person, u"LookDirection") = {}, tick(*p, 0.1f);
            Expect(waits && list(block, u"TurnActions").count == 0 && status(start) == ActionStatus::Done && !in(block, u"ActiveTurnAction") && shown(*p) == p->still && Near(vector(*p->person, u"LookDirection"), { 1, 0, 0 }), "after a moment, and looks ahead");

            // Turns, one after another
            ScriptObject &turn = make(u"SHGame.PawnActionTurn"), &second = make(u"SHGame.PawnActionBlockStart");
            vector(turn, u"m_DesiredDirection") = { -0.17632698f, 1, 0 }, vector(second, u"m_Direction") = { 1, 0.1f, 0 };
            Expect(ask(*p, turn) == ActionStatus::Failed && ask(*p, second) == ActionStatus::Failed && ask(*p, turn) == ActionStatus::Failed && list(block, u"TurnActions").count == 2, "turns wait, each once; the original counts them as refused meanwhile");
            tick(*p);
            Expect(block_turn(*p).Get<uint8_t>(u"TurnState") == 2 && in(block, u"ActiveTurnAction") == &turn && list(block, u"TurnActions").count == 1 && Near(block_turn(*p).Get<float>(u"TurnTime2Go"), 100 * 0.3f / 180) && yes(*p->turns[4], u"bPlaying"), "the first begins");
            tick(*p, 0.01f);
            const bool goes_on = in(block, u"ActiveTurnAction") == &turn && list(block, u"TurnActions").count == 1;
            real(*p->turns[4], u"NodeTotalWeight") = 1, yes(block, u"bTurnEndNotify") = true, StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->moves, *p->turns[4]);
            const bool elsewhere = in(block, u"ActiveTurnAction") == &turn;
            StatesHearOfEnd(machine, p->state, *p->mesh, *p->body, *p->stands, *p->turns[4]);
            Expect(goes_on && elsewhere && !in(block, u"ActiveTurnAction") && status(turn) == ActionStatus::Done && block_turn(*p).Get<uint8_t>(u"TurnState") == 0 && !yes(block, u"bTurnEndNotify"), "and ends with its animation");
            tick(*p);
            Expect(block_turn(*p).Get<uint8_t>(u"TurnState") == 5 && in(block, u"ActiveTurnAction") == nullptr && status(second) == ActionStatus::Done && list(block, u"TurnActions").count == 0, "the next one slides");

            // Leaving
            ScriptObject &stop = make(u"SHGame.PawnActionBlockStop"), &late = make(u"SHGame.PawnActionTurn"), &active = make(u"SHGame.PawnActionTurn");
            ask(*p, late), in(block, u"ActiveTurnAction") = &active, count(active, u"m_Status") = 2;
            Expect(ask(*p, stop) == ActionStatus::Done && now(*p) == p->stand && status(late) == ActionStatus::Failed && status(active) == ActionStatus::Failed && !in(block, u"ActiveTurnAction") && list(block, u"TurnActions").count == 0 && !held(*p, 2) && in(*p->mesh, u"LocomotionStyle") == kind(u"SHGame.LocomotionStyleWalk"), "afterwards all is as before, and what waited has failed");
        }
        {
            auto p = blocking(true);
            Expect(shown(*p) == p->still && Near(real(*p->way, u"WaitTime"), 0.25f), "out of a turn they stand first");
        }
        {
            auto p = blocking();
            ScriptObject &block = *p->way, &man = *p->person;
            tick(*p, 0.3f);
            const auto option = [&](bool walks, bool turns) { yes(man, u"bEnableWalkingWhenBlocking") = walks, yes(man, u"bEnableRotationWhenBlocking") = turns; };
            wish(*p) = { 0, 1, 0 }, option(false, false), tick(*p);
            const bool stays = shown(*p) == p->still && yaw(*p) == 0;
            option(true, false), tick(*p);
            const bool goes = shown(*p) == p->step && yaw(*p) == 0 && real(*p->step, u"CurrentTime") == 0 && yes(*p->step, u"bPlaying") && Near(at(*p->body, u"ActiveChild", list(*p->body, u"ActiveChild").count - 1).Get<float>(u"BlendTime"), 0.25f);
            option(true, true), tick(*p);
            Expect(stays && goes && std::abs(yaw(*p) - 16384 / 5) < 3 && Near(vector(man, u"LookDirection"), { std::cos(0.314159f), std::sin(0.314159f), 0 }, 0.002f), "they may go and turn meanwhile");
            tick(*p, 0.6f);
            const bool all = yaw(*p) == 16384;
            in(*p->mesh, u"LocomotionStyle") = kind(u"SHGame.LocomotionStyleStrafe"), Field<Rotator>(machine, man, u"ViewRotation") = { 5, 8192, 5 }, tick(*p, 0.5f);
            const bool strafes = yaw(*p) == 8192;
            Expect(all && strafes, "to where they go, or where they look");
            in(*p->mesh, u"LocomotionStyle") = kind(u"SHGame.LocomotionStyleBlock"), wish(*p) = {}, vector(man, u"BodyDirection") = { 1, 0, 0 }, yes(block, u"bTurnEndNotify") = true, tick(*p);
            const bool turns = block_turn(*p).Get<uint8_t>(u"TurnState") == 5 && !yes(block, u"bTurnEndNotify") && shown(*p) == p->still;
            tick(*p, 0.5f);
            Expect(turns && yaw(*p) == 0 && block_turn(*p).Get<uint8_t>(u"TurnState") == 0, "and standing they turn the body to its direction");
        }
        {
            auto p = blocking();
            vector(*p->person, u"Location").z = 500, byte(*p->person, u"Physics") = 2, vector(*p->person, u"Velocity").z = -400, leads(*p->way, u"SHGame.PawnActionFall", *p->rest), tick(*p, 0.3f);
            Expect(now(*p) == p->rest, "nobody blocks in the air");
        }

        // Nodes that hear when their branch plays
        {
            auto p = born();
            ScriptObject &process = node(*p, u"OurGameAnim.AnimNodeProcessTurn"), &shape = *(in(*p->mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh"));
            Skeleton& bones = p->state.skeletons[&shape];
            bones.bones = { name(u"root") }, bones.parents = { 0 }, bones.rest = { { { 0, 0, 1, 0 }, { 1, 2, 3 }, 5 } };
            Field<Quaternion>(machine, process, u"AccRootRotation") = { 1, 0, 0, 0 };
            below(*p->stands, process, u"Other"), PlayOnBranch(machine, p->state, *p->stands, 2, 0.1f, true, true, false);
            const BoneAtom& before = Field<BoneAtom>(machine, process, u"PreviousRootAtom");
            Expect(before.turn.z == 1 && before.place == Vector{ 1, 2, 3 } && before.scale == 1 && Field<Quaternion>(machine, process, u"AccRootRotation").w == 1 && Field<Quaternion>(machine, process, u"AccBlendedRootRotation").w == 1, "one begins from how the skeleton rests");
            below(*p->stands, node(*p, u"OurGameAnim.AnimNodeOther"), u"Third");
            Expect(fails([&] { PlayOnBranch(machine, p->state, *p->stands, 3, 0.1f, true, true, false); }, "an unusual node that is told"), "others are refused");
        }
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
