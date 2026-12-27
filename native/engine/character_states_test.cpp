// The states of characters (standing, turning, moving, and the ways between them), and the stages of their animations, with a person
// made here (no game data). The comparison with the original is native/parity/script_test.cpp.

#include "aims.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "character_parts.h"
#include "character_states.h"
#include "components.h"
#include "doors.h"
#include "player_turn.h"
#include "poses.h"
#include "test_words.h"
#include "weapon_animations.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <tuple>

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
        words.Structure("Child", "name: Name one: Anim real: Weight flag: bIsAdditive"), words.Structure("Notice", "one: Notify real: Time");
        words.Structure("Guid", "whole: A B"), words.Structure("Linkup", "Guid: SkelMeshLinkupRUID wholes: BoneToTrackTable");
        words.Structure("Chance", "real: Chance BlendInTime LastPosition byte: LoopCountMin LoopCountMax LoopCount Range: PlayRateRange flag: bStillFrame");
        words.Structure("Group", "things: SeqNodes one: SynchMaster NotifyMaster name: GroupName real: RateScale SynchPctPosition"), words.Structure("Controls", "name: BoneName one: ControlHead");
        words.Structure("Number", "name: ParameterName real: ParameterValue");
        const int32_t actor = With(m, build, words, "Actor", root,
                                   "one: Owner Base BaseSkelComponent CollisionComponent PhysicsVolume PendingTouch WorldInfo Instigator things: Attached Components AllComponents Touching Children GeneratedEvents LatentActions "
                                   "Vector: Location RelativeLocation Velocity Acceleration AngularVelocity Floor DrawScale3D PrePivot flag: bStatic bHidden bDeleteMe bNoDelete bNetDirty bMovable bWorldGeometry bHardAttach bIgnoreBaseRotation "
                                   "bCollideActors bCollideWorld bCollideWhenPlacing bBlockActors bNoEncroachCheck bCollideAsEncroacher bIgnoreEncroachers bPushedByEncroachers bJustTeleported bPendingDelete bIsMoving bTickIsDisabled bShadowParented "
                                   "bAlwaysEncroachCheck bForceNetUpdate bStationary bProjTarget bCollideComplex bMoveIgnoresDestruction bForceOctreeSNFilter bComponentOutsideWorld bIgnoreRigidBodyPawns bTearOff bCanStepUpOn BlockRigidBody "
                                   "name: BaseBoneName Rotator: Rotation RelativeRotation byte: Physics RemoteRole Role CollisionType ReplicatedCollisionType real: DrawScale LastRenderTime",
                                   { silent("Touch", "one: Other OtherComp Vector: HitLocation HitNormal"), silent("UnTouch", "one: Other"), silent("PawnLeavingVolume", "one: Other"), silent("PawnEnteredVolume", "one: Other"), silent("ActorLeavingVolume", "one: Other"), silent("ActorEnteredVolume", "one: Other"), silent("HeadVolumeChange", "one: NewHeadVolume"), silent("OnAnimEnd", "one: SeqNode real: PlayedTime ExcessTime"), silent("OnAnimPlay", "one: SeqNode"), silent("PhysicsChangedFor", "one: Other"), silent("BaseChange", ""), silent("Attach", "one: Other"), silent("Detach", "one: Other"), silent("PhysicsVolumeChange", "one: NewVolume"), silent("Falling", "") });
        cls("WorldInfo", actor, "byte: NetMode real: TimeSeconds WorldGravityZ GlobalGravityZ DefaultGravityZ KillZ SoftKill TerminalVelocity flag: bBegunPlay bSoftKillZ bWaterVolume one: KillZDamageType Game Vector: ZoneVelocity things: StreamingLevels");
        cls("PortalTeleporter", actor, "");
        cls("Pawn", actor, "one: Controller Mesh CylinderComponent HeadVolume PhysicsPushBody real: BaseEyeHeight MaxStepHeight WalkableFloorZ LedgeCheckThreshold UncrouchTime CrouchHeight CrouchRadius AvgPhysicsTime GroundSpeed AccelRate JumpZ "
                           "AirControl flag: bForceFloorCheck bCrawler bIsCrouched bWantsToCrouch bCanCrouch bTryToUncrouch bSimulateGravity bLimitFallAccel bForceRMVelocity bForceRegularVelocity bDirectHitWall byte: WalkingPhysics whole: Health "
                           "FailedLandingCount Vector: RMVelocity whole: HealthMax");
        const int32_t controller = cls("Controller", actor, "one: Pawn real: MinHitWall MoveTimer flag: bIsPlayer bNotifyApex bNotifyFallingHitWall bNotifyPostLanded BasedPosition: DestinationPosition Rotator: OldBasedRotation");
        cls("LevelStreamingAlwaysLoaded", cls("LevelStreaming", root, "name: PackageName one: LoadedLevel flag: bHasUnloadRequestPending"), "flag: bIsProceduralBuildingLODLevel"), cls("GameEngine", root, "names: LevelsToLoadForPendingMapChange things: GamePlayers one: DefaultPhysMaterial");
        cls("PlayerController", controller, "one: PlayerCamera"), cls("AIController", controller, "");
        const int32_t shape = cls("PrimitiveComponent", root,
                                  "one: Owner FogVolumeComponent LightEnvironment PreviousLightEnvironment ShadowParent BodyInstance PhysMaterialOverride Matrix: LocalToWorld CachedParentToWorld BoxSphereBounds: Bounds Vector: Translation Scale3D Rotator: Rotation "
                                  "LightingChannelContainer: LightingChannels real: Scale BoundsScale LocalToWorldDeterminant CachedMaxDrawDistance MaxDrawDistance LastRenderTime whole: Scene things: DecalList DecalsToReattach byte: TickGroup "
                                  "flag: bAttached bNeedsReattach bNeedsUpdateTransform CollideActors BlockActors BlockRigidBody BlockZeroExtent BlockNonZeroExtent AlwaysCheckCollision AbsoluteTranslation AbsoluteRotation AbsoluteScale bAcceptsLights "
                                  "bUsePrecomputedShadows bDontForceEnableDynamicChannel bHasExplicitShadowParent CastShadow bCastDynamicShadow bWasSNFiltered CanStepUpOn bDisableAllRigidBody");
        cls("CylinderComponent", shape, "real: CollisionRadius CollisionHeight"), cls("FluidSurfaceComponent", shape, "real: FluidWidth FluidHeight one: FluidMaterial");
        cls("SkeletalMesh", root, "things: Materials Sockets Guid: SkelMeshRUID Rotator: RotOrigin Vector: Origin BoxSphereBounds: Bounds"), cls("AnimSet", root, "things: Sequences list-Linkup: LinkupCache"), cls("SkeletalMeshSocket", root, "name: SocketName BoneName Vector: RelativeLocation RelativeScale Rotator: RelativeRotation");
        const int32_t material = cls("MaterialInterface", root, "");
        cls("MaterialInstanceConstant", material, "one: Parent list-Number: ScalarParameterValues whole: Resources");
        cls("SkeletalMeshComponent", shape, "one: PhysicsAssetInstance PhysicsAsset AnimTreeTemplate AttachedToSkelComponent ParentAnimComponent Animations SkeletalMesh wholes: ParentBoneMap things: AnimTickArray AnimAlwaysTickArray SkelControlTickArray AnimSets reals: AnimTickWeightsArray wholes: AnimTickRelevancyArray whole: TickTag InitTag bForceRefpose real: GlobalAnimRateScale "
                                            "things: Materials list-BoneAtom: SpaceBases whole: bForceRawOffset byte: RootMotionMode PreviousRMM RootMotionRotationMode BoneAtom: RootMotionDelta real: PhysicsWeight BoneAtom: LocalToWorldBoneAtom whole: bTransformFromAnimParent flag: bPauseAnims bUseRawData bRecentlyRendered bNeedsInstanceWeightUpdate bAlwaysUseInstanceWeights");
        cls("AnimSequence", root, "name: SequenceName real: SequenceLength RateScale whole: NumFrames things: MetaData CurveData list-Notice: Notifies flag: bIsAdditive byte: RotationCompressionFormat TranslationCompressionFormat KeyEncodingFormat wholes: CompressedTrackOffsets bytes: CompressedByteStream");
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
            "bRemoveSeqOnCeaseRelevant bAdditiveSequence bIgnoreAnimSetsUpdate bStopTickingOnStop bTickWhenZeroWeight bExtractSpeedFromRootMotion bKeepOldAnimSequence");
        const int32_t data = cls("AnimMetaData", anything, "");
        cls("AnimMetaData_SetBlendOut", data, "real: BlendOutTime"), cls("AnimMetaData_SetBlendTime", data, "real: BlendTime"), cls("AnimNodeIK", node, "");
        words.Structure("Bone", "name: BoneName whole: BoneIndex"), words.Structure("Info", "real: BlendTime byte: BlendType flag: bAdditiveBlend bClearSeqWhenNotUsed name: StartBoneName whole: StartBoneIndex list-Bone: BonesToBlend"), words.Structure("Active", "whole: Index LinkIndex real: BlendTime BlendWeight TargetWeight byte: BlendType");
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
        std::vector<Member> of_pawn = words("things: m_NewActions one: m_ContestCameraMode Bits: m_PawnState Vector: MoveVelocity BodyDirection LookDirection Rotator: ViewRotation flag: bNormalizedMoveVelocity bEnableWalkingWhenBlocking bEnableRotationWhenBlocking real: AnimatedTurnAngleLimit FallingThreshold AfterHitAnimRate AfterHitAnimRateHoldTime AfterHitAnimRateRecoveryTime flag: bAfterHitInDamage m_CountIntoStatistics things: m_ActiveActions reals: MaxAllowedAttackShift MaxAllowedFinishingAttackShift AttackAnimRate real: MaxCombatStaminaAnimRate MinCombatStaminaAnimRate m_CombatStamina m_MaximalCombatStamina AcceptAttackTimeShift MaxTimeToChangeAttack flag: bAfterHitInAttack Vector: InputMove one: FallAction Contest_Enemy m_InventoryController m_InventoryManager");
        of_pawn.push_back({ "m_PawnStateData", "ObjectProperty", 0, anything, 0, 64 });
        cls("SHPlayerPawn", t.Class("SHPawn", m.Import("Engine", "Pawn"), of_pawn), "one: ClothEffect"), cls("SHFXCloth", anything, "real: ClothMaterialParameter");
        cls("SHAnimSkelMeshComponent", m.Import("OurGameAnim", "AnimSkelMeshComponent"),
            "one: LocomotionStyle WantedLocomotionStyle byte: AimingItemType flag: bDisableLookAtLimits bIsAiming bIsLooking bIsLeftHandIK bReverseCamera bIsLookingOld bForceDisableAiming bForceEnableAiming bStopStates bRequestedWeaponName bTranslateMesh name: ActualWeaponName RequestedWeaponName one: WeaponAnimSetsClass real: MeshZLocation TargetMeshZLocation things: MeshesToTick flag: bTickedFromOtherMeshComp");
        words.Structure("Kind", "name: Weapon ParentWeapon"), words.Structure("Swap", "name: SrcWeapon DstWeapon AnimName"), cls("WeaponSets", anything, "list-Kind: AnimSetTable list-Swap: AnimNameTable");
        words.Structure("Record", "text: m_ItemID things: m_AnimSets"), cls("Cache", anything, "list-Record: m_ItemRecords"), cls("AnimNotifySHInfo", anything, "byte: Info");
        const int32_t style = cls("LocomotionStyle", anything, "flag: bLooking bFireWeaponAiming bItemAiming bIsStrafing bNoTurning bNoLeftHandIK");
        for (const char* one : { "LocomotionStyleWalk", "LocomotionStyleStrafe", "LocomotionStyleBlindFire", "LocomotionStyleBlock" })
            cls(one, style, "");
        words.Structure("Turn", "byte: TurnState Rotator: TargetRotation real: TurnTime2Go TurnAngle name: TurnTreeName TurnLinkName");
        cls("AnimStateStand", state, "one: MoveAction StandTreeNode flag: bAllowSlidingTurn bTurnEndNotify real: TurnTime PawnMovingTime Turn: StandTurnInfo"), cls("AnimStateMove", state, "real: RotationRate one: StandAction"), cls("AnimStateDeath", state, "");
        cls("AnimStateBlock", state, "Turn: BlockTurnInfo one: PrevLocomotionStyle StandTreeNode ActiveTurnAction real: RotationRate WaitTime flag: bTurnEndNotify things: TurnActions");
        cls("AnimStateFall", m.Import("OurGameAnim", "AnimStateTransition"), "flag: bTransitionFinished bFallingPhase bBeforeImpactPhase bAfterImpactPhase Vector: PreviousPawnVelocity InitialPawnLocation one: FallTreeNode real: FallAnimDistance SmallImpactHeight MiddleImpactHeight HighImpactHeight");
        const int32_t away = m.Import("OurGameAnim", "AnimStateTransition");
        cls("AnimStateWeaponChange", away, "flag: bTransitionFinished real: DelayTime2Go whole: DelayTick2Go"), cls("AnimStateDrop", away, "flag: bTransitionFinished bPlayingDrop"), cls("AnimStateGesture", away, "flag: bTransitionFinished"), cls("AnimStateHide", away, "flag: bTransitionFinished");
        cls("AnimStateReload", away, "flag: bTransitionFinished one: ItemTreeNode PlayingSeqNode whole: LoopCounter real: LoopStartTime LoopEndTime name: WeaponName"), cls("AnimStateStun", away, "flag: bStunTerminated one: StunTreeNode whole: StunLinkIdx real: MinLoopRate MaxLoopRate");
        cls("SHSkelControlLookAt", m.Import("Engine", "SkelControlLookAt"), "flag: bIgnoredByHandleLookingFunction");
        words.Structure("View", "Vector: Location Rotator: Rotation"), words.Structure("Cache", "View: POV"), words.Structure("OfActor", "one: CameraActor"), words.Structure("Blend", "one: CameraMode real: TargetWeight BlendTime2Go BlendExponent byte: BlendType");
        words.structures["Matrix"] = m.Import("Engine", "Matrix");
        const int32_t mode = cls("CameraMode", anything, "one: Camera OtherWorldMode NormalWorldMode ZoomedMode NormalMode real: Weight BlendTime BlendExp byte: BlendFunction flag: bAnimFOV bSinusAnimFOV real: AnimFOVTime AnimFOVDuration Rotator: Rotation Vector: CameraOffset PivotLocation");
        cls("AnimStateCloseCombat", away, "flag: bTransitionFinished bIsAttacker Rotator: PrevCameraModeRotation one: OtherPawn real: InterpTime byte: InternalState"), cls("AnimStateLocomotionStyle", away, "flag: bTransitionFinished Turn: LocoTurnInfo");
        cls("PawnActionStopCloseCombat", action, "byte: Status CloseCombatEnd Vector: CloseCombatEndImpulse"), cls("CameraModeContest", mode, "flag: bEnableContestCamera real: CameraAnimRate OldNearClippingPlane Rotator: ActualRotation TargetRotation PreviousModeRotation");
        cls("CameraModeMove", mode, ""), cls("CameraModeDoorExt", mode, "Rotator: LocalRotation CameraRotation Vector: CameraLocation real: NearClippingPlane OldNearClippingPlane");
        cls("Door", m.Import("Engine", "Actor"), "one: SkeletalMeshComponent SoundEffectDoorPeek SoundLatch SoundClose SoundRelease AudioComponent AudioComponentClose AudioComponentLatch AudioComponentRelease m_CurrInteraction byte: LockState WingState flag: AllowPeek OpenToMin IsPeeking PeekingForward name: NodeName Vector: DirCenter DirNormal real: AnimationProgress LastAnimTime TimeNotifyPlayDoorLatch TimeNotifyPlayDoorClose texts: StreamingLevels");
        words.Structure("Speeds", "real: MaxSpeed"), cls("SfxDoorSqueakEffect", anything, "Speeds: HighSpeedDefinition byte: CurrentState DesiredState real: CurrentSpeed DesiredSpeed StopTimeInterval"), cls("SHInteraction", anything, "one: m_Target m_Instigator");
        cls("AnimStateDoor", away, "one: DoorTreeNode Door PreviousCameraMode flag: bFront bInterpolating bUpdatePeeking real: InterpTime2Go byte: InternalState Vector: SafeLocation");
        const int32_t visit = cls("PawnActionInteraction", action, "one: m_Desc Vector: m_StartPos m_StartDir");
        cls("PawnActionOpen", visit, "byte: m_OpenType"), cls("PawnActionCheck", visit, "byte: m_OpenType"), cls("PawnActionClose", visit, "byte: m_CloseType"), cls("PawnActionPeek", action, "real: m_Progress");
        cls("SHPlayerCamera", anything, "one: ActiveCameraMode PreviousCameraMode things: CameraModes list-Blend: CameraBlendList flag: bOtherWorld bZoomEnabled bViewRotationCut bLockCamera bCameraStateFrozen Rotator: ViewRotationCut Matrix: PawnMatrix real: DistanceInterpTime list-OfActor: CameraActors things: CameraPaths Cache: CameraCache one: Shake_Light Shake_Medium Shake_Big Shake_Extra AnimCameraActor things: ActiveAnims FreeAnims");
        cls("SHPlayerController", m.Import("Engine", "PlayerController"), "");
        cls("AnimStateAttack", away, "real: BlendTime flag: bAttackFinished bNextAttackActionRefused bWeaponLost bFromLeftLeg bToLeftLeg bAttackReleased bAttackAnimFinished bIsFinishingAttack bIsSmashAttack bAfterHit bAttackUpdatePerformed bAttackBlocked Rotator: AttackRotation PawnStartRotation TargetAttackRotation "
                                     "Vector: AttackLocalDirection real: TargetFollowRotationRate one: NextAttackAction ActiveSequenceNode whole: AttackActionCounter PrevAttackLinkIndex PrevSeqNodeIndex byte: AttackAnimDirection "
                                     "real: AccumulatedAttackShift AfterHitAnimRate AfterHitAnimRateHoldTime AfterHitAnimRateRecoveryTime AfterThrowWaitTime BlockPlayForwardTime BlockPlayForwardRate BlockPlayBackwardTime BlockPlayBackwardRate"),
            cls("AnimNotifyAttackInfo", anything, "real: MaximumChargeSpeedRate MaximumAfterChargeSpeedRate MinAllowedThrowDistance Vector: RelativeAttackTargetLocation flag: bAllowAttackAnimRateChange"), cls("SmashableActor", m.Import("Engine", "Actor"), ""),
            cls("SHGameInfo", anything, "byte: SHGameDifficulty"), cls("CameraModeCombat", anything, "flag: bEnableFinishAttackFOV real: bFinishAttackOn FinishAttackFOVTimeIn FinishAttackFOVTimeOut Vector: FinishAttackLocation"), cls("AnimStateDamage", away, "flag: bDamageFinished bRotatePawn bAfterHit bKnockdownSequence bInKnockdown bPawnKilled bDoNotCheckKnockdown one: DamageTreeNode Attacker whole: PrevLinkIndex PrevSeqNodeIndex Vector: RotateDirection real: AfterHitAnimRate AfterHitAnimRateHoldTime AfterHitAnimRateRecoveryTime");
        cls("PawnActionStandUp", action, ""), cls("PawnActionPushStart", action, "");
        for (const char* one : { "CameraModeStrafe", "CameraModeStrafeLighter", "CameraModeReverse", "CameraModeOrbit" })
            cls(one, anything, "");
        const int32_t turn = cls("PawnActionTurn", action, "Vector: m_DesiredDirection"), attack = cls("PawnActionAttack", action, "one: m_Target Vector: m_TargetPosition real: m_PredictionTime flag: m_StoppedDueToCollision");
        (void)turn;
        cls("PawnActionAttackStandard", attack, "byte: m_Type Vector: m_Direction real: m_PowerAttackCharge m_AnimSpeedCoef m_AnimShiftCoef m_WpnReachDiff whole: m_ChainCounter flag: m_IsBeingProcessed m_Finishing"), cls("PawnActionAttackName", attack, "flag: m_BreakableByDamage"), cls("PawnActionBlockStart", action, "Vector: m_Direction");
        words.Structure("Harm", "one: m_DamageType m_Instigator m_AnimSet byte: m_AttackType whole: m_Reaction m_Damage flag: m_Blocked Vector: m_Location name: m_Animation"), cls("SHDamageType", anything, "whole: HitReaction");
        cls("PawnActionDamage", action, "flag: bKill bPermanentKnockDown bHasBeenHandled Harm: m_PawnDamageInfo"), cls("PawnActionLookAt", action, "flag: m_Enable"), cls("PawnActionStartCloseCombat", action, "one: m_Enemy"), cls("PawnActionSetLocomotionStyle", action, "one: Style");
        for (const char* one : { "PawnActionMove", "PawnActionStand", "PawnActionFall", "PawnActionSpeech", "PawnActionExternalControlStart", "PawnActionExternalControlStop", "PawnActionNothing", "PawnActionBlockStop", "PawnActionLand", "PawnActionActionPointUse", "PawnActionSlideStart", "PawnActionDrop", "PawnActionStopStun", "PawnActionAttackReleased", "PawnActionHit", "PawnActionBlocked" })
            cls(one, action, "");
        cls("PawnActionWeaponChanged", action, "one: m_Weapon"), cls("PawnActionReload", action, "flag: m_AllAtOnce whole: m_AmmoAmout"), cls("PawnActionStartStun", action, "byte: m_StunType flag: bWeaponDropped"), cls("PawnActionSetProgress", action, "real: m_Progress whole: m_Phase");
        cls("PawnActionGesture", action, "name: m_Animation things: m_AnimSets flag: bFullBodyAnim bDoNotFinish"), cls("PawnActionHidespotEnter", action, "Vector: m_StartPos m_StartDir things: m_AnimSets name: m_AnimName m_AnimNameIdle flag: m_SnapToTerrain");
        cls("PawnActionHidespotLeave", action, "name: m_AnimName"), cls("PawnActionHidespotTakenOut", action, "name: m_AnimName");
        words.Structure("Point", "one: m_Item m_Weapon"), cls("Hands", anything, "list-Point: m_AttachPoints");
        words.Structure("Basic", "one: m_Definition"), words.Structure("Moves", "byte: m_UseIK"), words.Structure("Fire", "byte: m_GunType"), words.Structure("XFire", "flag: m_Allowed");
        cls("WeaponSpec", anything, "Basic: m_10Basic Moves: m_20Animation Fire: m_30Fire"), cls("WeaponDefinition", anything, "XFire: m_XFire");
        words.Structure("Data", "text: m_ID"), cls("ThingDefinition", anything, "Data: m_Data");
        const int32_t item = cls("SHInventory", anything, "one: m_Definition m_Owner"), gadget = cls("SHInventory_Gadget", item, "flag: m_Enabled");
        cls("SHInventory_WeaponFlashlight", cls("SHInventory_Weapon", item, "one: m_WeaponSpec"), "flag: FlashlightOn"), cls("SHInventory_GadgetFlashUV", gadget, ""), cls("SHInventory_GadgetLighter", gadget, "");
        words.Structure("Slot", "one: m_Item"), cls("Bag", anything, "list-Slot: m_Slots"), words.Structure("Switched", "name: Enabled Disabled"), cls("GadgetSwitchTable", anything, "list-Switched: GadgetNames"), cls("SHInventoryAnimNotify", anything, "byte: m_ID");
        cls("AnimStatePickUp", away, "one: ItemTreeNode IKTask flag: bTransitionFinished bEnableSliding bWalkToItem bFlashlightInHand bDisableLocomotionStyleChange bDisableItemAdditiveAnimChange real: IKTime TimeToRotate RotationTime TimeToMove WalkSpeed MinDistanceToWalk DistanceToStopWalk "
                                     "Rotator: TargetRotation Vector: MoveDelta byte: LocomotionUsedToWalk name: OrigItemName");
        cls("PawnActionPickUp", action, "one: m_Item whole: m_AttachIndex flag: m_KeepInHand m_Unequip m_KeepAnimSet"), cls("PawnActionEquip", action, "text: m_ItemName"), cls("PawnActionEquipInstant", action, "text: m_ItemName"), cls("PawnActionGadgetUse", action, ""), cls("PawnActionSwitchFlashLight", action, "byte: SwitchType");
        cls("PawnActionUnequipInstant", cls("PawnActionUnequip", action, "whole: m_AttachIndex"), ""), cls("PawnActionSwapItem", action, "text: m_ItemID flag: m_Hide m_Instant");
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

        // ---- States that somebody leaves again: another weapon, loading, letting go, stunned, gestures, hiding ----
        ScriptObject& shape = make(u"Engine.SkeletalMesh"); // one body for all of them
        Inside(machine, shape, u"SkelMeshRUID").Get<int32_t>(u"A") = 7;
        const auto set_of = [&](std::initializer_list<const char16_t*> names) -> ScriptObject& { // animations of a second each
            ScriptObject& set = make(u"Engine.AnimSet");
            more(set, u"LinkupCache"), more(set, u"LinkupCache").Inside(u"SkelMeshLinkupRUID").Get<int32_t>(u"A") = 7;
            for (const char16_t* one : names)
            {
                ScriptObject& sequence = make(u"Engine.AnimSequence");
                in(sequence, u"Outer") = &set, named(sequence, u"SequenceName") = name(one), real(sequence, u"SequenceLength") = 1, real(sequence, u"RateScale") = 1, put(set, u"Sequences", &sequence);
            }
            return set;
        };
        ScriptObject &own_set = set_of({ u"usual", u"other" }), &axe_set = set_of({ u"usual", u"exact" }), &bare_set = set_of({ u"bare" }), &plain_set = set_of({ u"plain" });
        {
            ScriptObject& usual = *(in(*machine.DefaultObject(kind(u"SHGame.SHPlayerPawn")), u"Mesh") = &make(u"SHGame.SHAnimSkelMeshComponent"));
            put(usual, u"AnimSets", &own_set), put(usual, u"AnimSets", &own_set), vector(usual, u"Translation") = { 3, 0, -40 };
            ScriptObject& table = *machine.DefaultObject(kind(u"SHGame.WeaponSets"));
            for (const auto& [one, parent] : { std::pair{ u"Hammer", u"Tool" }, std::pair{ u"Axe", u"Tool" }, std::pair{ u"Bat", u"Tool" }, std::pair{ u"Tool", u"Axe" }, std::pair{ u"Pipe", u"" } })
            {
                const Members row = more(table, u"AnimSetTable");
                row.Get<ScriptName>(u"Weapon") = name(one), row.Get<ScriptName>(u"ParentWeapon") = name(parent);
            }
            for (const auto& [from, to, what] : { std::tuple{ u"Axe", u"Pipe", u"exact" }, std::tuple{ u"Tool", u"Pipe", u"half" }, std::tuple{ u"Axe", u"Tool", u"to a tool" }, std::tuple{ u"NoWeapon", u"Pipe", u"bare" }, std::tuple{ u"Tool", u"Tool", u"any" },
                                                  std::tuple{ u"Tool", u"Bat", u"late" }, std::tuple{ u"Pipe", u"NoWeapon", u"away" }, std::tuple{ u"", u"", u"nothing" } })
            {
                const Members row = more(table, u"AnimNameTable");
                row.Get<ScriptName>(u"SrcWeapon") = name(from), row.Get<ScriptName>(u"DstWeapon") = name(to), row.Get<ScriptName>(u"AnimName") = name(what);
            }
        }
        ScriptObject& cache = make(u"SHGame.Cache");
        for (const auto& [id, set] : { std::pair{ u"AXE", &axe_set }, std::pair{ u"noweapon", &bare_set }, std::pair{ u"DefaultWeapon", &plain_set } })
        {
            const Members record = more(cache, u"m_ItemRecords");
            record.Get<std::u16string>(u"m_ItemID") = id;
            const ObjectVariable& sets = *record.Type().by_name.at({ world.Names().Index(u"m_AnimSets"), 0 });
            ScriptArray& all = record.Get<ScriptArray>(u"m_AnimSets");
            InsertInArray(*sets.element, all, 0, 3);
            reinterpret_cast<ScriptObject**>(all.data)[1] = &own_set, reinterpret_cast<ScriptObject**>(all.data)[2] = set;
        }
        const auto thing_called = [&](const char16_t* id, const char16_t* cls = u"SHGame.SHInventory_Weapon") -> ScriptObject& {
            ScriptObject& one = make(cls);
            Inside(machine, *(in(one, u"m_Definition") = &make(u"SHGame.ThingDefinition")), u"m_Data").Get<std::u16string>(u"m_ID") = id;
            return one;
        };
        struct Branch
        {
            ScriptObject* node = nullptr;
            std::vector<ScriptObject*> plays;
        };
        const auto grow = [&](Person& p, ScriptObject& stage, const char16_t* called, std::initializer_list<const char16_t*> children) {
            Branch b{ &node(p, u"OurGameAnim.AnimSubTreeNode", called), {} };
            ScriptArray& all = list(stage, u"Children");
            const int32_t place = &stage == p.body ? all.count - 1 : all.count; // the next stage stays the last
            InsertInArray(ElementOf(machine, stage, u"Children"), all, place, 1), at(stage, u"Children", place).Get<ScriptObject*>(u"Anim") = b.node, put(*b.node, u"ParentNodes", &stage);
            count(*b.node, u"ActiveChildIndex") = -1;
            for (const char16_t* one : children)
                b.plays.push_back(&animation(p, 1)), below(*b.node, *b.plays.back(), one), real(*b.plays.back(), u"AnimEndPct") = 1, more(*b.node, u"SubTreeInfos");
            return b;
        };
        // Somebody with those animations and a way to one of these states, on the body and on the arms
        struct Actor
        {
            std::unique_ptr<Person> p;
            ScriptObject *body = nullptr, *arms = nullptr, *idle = nullptr; // the state on the body and on the arms, and what the arms do otherwise
        };
        const auto able = [&](const char16_t* cls, const char16_t* action, bool with_body = true, bool with_arms = false) {
            Actor a{ born() };
            Person& p = *a.p;
            ScriptObject& mesh = *p.mesh;
            in(mesh, u"SkeletalMesh") = &shape, p.state.skeletons[&shape].bones = { name(u"root") }, p.state.skeletons[&shape].parents = { 0 }, p.state.skeletons[&shape].rest = { {} };
            InsertInArray(ElementOf(machine, mesh, u"AnimTickWeightsArray"), list(mesh, u"AnimTickWeightsArray"), 0, 1);
            p.state.animations = &cache, in(mesh, u"WeaponAnimSetsClass") = kind(u"SHGame.WeaponSets"), put(mesh, u"AnimSets", &own_set), put(mesh, u"AnimSets", &axe_set), put(mesh, u"AnimSets", &bare_set);
            ScriptObject& graph = *(in(*p.arms, u"m_AnimGraph") = &make(u"OurGameAnim.AnimGraph"));
            in(*p.arms, u"m_ActiveState") = in(graph, u"m_InitialState") = a.idle = &make(u"OurGameAnim.AnimStateVolatile"), in(*a.idle, u"m_AnimStageNode") = p.arms;
            a.body = &make(cls), a.arms = &make(cls);
            in(*a.body, u"m_AnimStageNode") = p.body, in(*a.arms, u"m_AnimStageNode") = p.arms, in(*a.body, u"m_NextState") = p.rest, in(*a.arms, u"m_NextState") = a.idle;
            if (with_body)
                leads(*p.stand, action, *a.body);
            if (with_arms)
                leads(*a.idle, action, *a.arms);
            return a;
        };
        const auto on_way = [&](ScriptObject& stage) { return in(stage, u"m_TransitionState"); };
        const auto ends = [&](Person& p, ScriptObject& stage, const Branch& b, int32_t which, float seen = 0.5f) { real(*b.plays[which], u"NodeTotalWeight") = seen, StatesHearOfEnd(machine, p.state, *p.mesh, stage, *b.node, *b.plays[which]); };
        const auto top = [&](ScriptObject& stage) { return at(stage, u"ActiveChild", list(stage, u"ActiveChild").count - 1); }; // what plays last on a stage
        const auto plays = [&](ScriptObject& stage, const Branch& b, int32_t which, float seconds) {
            return list(stage, u"ActiveChild").count && at(stage, u"Children", top(stage).Get<int32_t>(u"Index")).Get<ScriptObject*>(u"Anim") == b.node && top(stage).Get<int32_t>(u"LinkIndex") == which && Near(top(stage).Get<float>(u"BlendTime"), seconds) &&
                   top(stage).Get<float>(u"TargetWeight") == 1 && yes(*b.plays[which], u"bPlaying");
        };
        const auto sets = [&](ScriptObject& mesh) {
            const ScriptArray& all = list(mesh, u"AnimSets");
            return std::vector<ScriptObject*>(reinterpret_cast<ScriptObject**>(all.data), reinterpret_cast<ScriptObject**>(all.data) + all.count);
        };
        using Sets = std::vector<ScriptObject*>;

        // What a weapon changes
        {
            Actor a = able(u"SHGame.AnimStateDrop", u"SHGame.PawnActionDrop");
            ScriptObject& mesh = *a.p->mesh;
            const auto way = [&](const char16_t* from, const char16_t* to) { return SwapAnimation(machine, mesh, name(from), name(to)); };
            Expect(way(u"Axe", u"Pipe") == name(u"exact") && way(u"Hammer", u"Pipe") == name(u"half") && way(u"Hammer", u"Bat") == name(u"late") && way(u"Axe", u"Hammer") == name(u"to a tool"), "from one weapon to another, by what they count as");
            Expect(way(u"Axe", u"Bat") == name(u"late") && way(u"", u"Pipe") == name(u"bare") && way(u"Pipe", u"") == name(u"away") && way(u"Pipe", u"Axe") == ScriptName{} && way(u"Spoon", u"Pipe") == ScriptName{}, "the last of those that fit equally; from nothing, to nothing, or none");
            const Branch adds = grow(*a.p, *a.p->arms, u"Items_ADD", { u"usual" });
            ScriptObject &plays_usual = animation(*a.p, 1), &always = animation(*a.p, 1), &keeps = animation(*a.p, 1), &plain = animation(*a.p, 1, u"Engine.AnimNodeSequence");
            for (ScriptObject* one : { &plays_usual, &always, &keeps, &plain })
                named(*one, u"AnimSeqName") = name(u"usual");
            yes(keeps, u"bIgnoreAnimSetsUpdate") = true, put(mesh, u"AnimTickArray", &plays_usual), put(mesh, u"AnimTickArray", &keeps), put(mesh, u"AnimTickArray", &plain), put(mesh, u"AnimTickArray", a.p->stands), put(mesh, u"AnimAlwaysTickArray", &always);
            const auto usual_of = [&](ScriptObject& set) { return reinterpret_cast<ScriptObject**>(list(set, u"Sequences").data)[0]; };
            ScriptObject* const kept = in(keeps, u"AnimSeq");
            const Members place = more(*a.p->stands, u"SubTreeInfos");
            place.Get<ScriptName>(u"StartBoneName") = name(u"root"), place.Get<int32_t>(u"StartBoneIndex") = 5;
            named(mesh, u"ActualWeaponName") = name(u"Pipe");
            SetWeapon(machine, a.p->state, mesh, name(u"Pipe"), false);
            const bool same = sets(mesh).size() == 3;
            SetWeapon(machine, a.p->state, mesh, name(u"axe"), false);
            Expect(same && named(mesh, u"ActualWeaponName") == name(u"axe") && sets(mesh) == Sets{ &own_set, &axe_set }, "a weapon has animations of its own, after those that everybody has");
            Expect(in(plays_usual, u"AnimSeq") == usual_of(axe_set) && in(always, u"AnimSeq") == usual_of(axe_set) && in(plain, u"AnimSeq") == usual_of(axe_set) && count(plain, u"AnimLinkupIndex") == 1 && in(keeps, u"AnimSeq") == kept && place.Get<int32_t>(u"StartBoneIndex") == 0,
                   "and what plays takes them from there");
            Expect(plays(*a.p->arms, adds, 0, 0), "what is added begins again");
            SetWeapon(machine, a.p->state, mesh, name(u"Spoon"), false);
            const bool plain_one = sets(mesh) == Sets{ &own_set, &plain_set } && in(plays_usual, u"AnimSeq") == usual_of(own_set);
            SetWeapon(machine, a.p->state, mesh, {}, false);
            Expect(plain_one && sets(mesh) == Sets{ &own_set, &bare_set } && named(mesh, u"ActualWeaponName") == ScriptName{}, "an unknown one has the usual ones, and bare hands too");
            put(mesh, u"AnimSets", &axe_set), SetWeapon(machine, a.p->state, mesh, {}, true);
            Expect(sets(mesh).size() == 2, "also again, if it has to be");
            in(mesh, u"WeaponAnimSetsClass") = nullptr, SetWeapon(machine, a.p->state, mesh, name(u"axe"), false);
            Expect(sets(mesh).size() == 2 && named(mesh, u"ActualWeaponName") == name(u"axe") && way(u"Axe", u"Pipe") == ScriptName{}, "a mesh without them only knows the name");
            Expect(WeaponName(machine, nullptr) == ScriptName{} && WeaponName(machine, &thing_called(u"Pipe")) == name(u"Pipe") && fails([&] { WeaponName(machine, &make(u"SHGame.SHInventory")); }, "without a description"), "things have names");
            // From other sets
            ScriptObject& node_of = animation(*a.p, 1);
            count(mesh, u"InitTag") = 4;
            ScriptArray& given = list(mesh, u"Materials"); // any list of objects
            put(mesh, u"Materials", nullptr);
            SetSequenceFrom(machine, a.p->state, node_of, name(u"plain"), &given);
            const bool none = !in(node_of, u"AnimSeq") && count(node_of, u"NodeInitTag") == 4;
            put(mesh, u"Materials", &plain_set), SetSequenceFrom(machine, a.p->state, node_of, name(u"plain"), &given);
            Expect(none && in(node_of, u"AnimSeq") == usual_of(plain_set) && sets(mesh).size() == 2, "an animation from sets that somebody brings, which the mesh does not keep");
            SetSequenceFrom(machine, a.p->state, node_of, name(u"other"), nullptr);
            Expect(in(node_of, u"AnimSeq") && named(node_of, u"AnimSeqName") == name(u"other"), "or from its own");
        }

        // Another weapon
        const auto change = [&](ScriptObject* to) -> ScriptObject& {
            ScriptObject& action = make(u"SHGame.PawnActionWeaponChanged");
            in(action, u"m_Weapon") = to;
            return action;
        };
        const auto changer = [&](const char16_t* now_has) {
            Actor a = able(u"SHGame.AnimStateWeaponChange", u"SHGame.PawnActionWeaponChanged");
            named(*a.p->mesh, u"ActualWeaponName") = name(now_has);
            return a;
        };
        {
            Actor a = changer(u"Axe");
            Person& p = *a.p;
            const Branch hands = grow(p, *p.body, u"Item", { u"Drop", u"Swap" });
            ScriptObject& action = change(&thing_called(u"Pipe"));
            Expect(ask(p, action) == ActionStatus::Busy && on_way(*p.body) == a.body && plays(*p.body, hands, 1, 0.1f) && named(*hands.plays[1], u"AnimSeqName") == name(u"exact") && in(*hands.plays[1], u"AnimSeq") && !yes(*a.body, u"bTransitionFinished"), "to take another weapon has an animation");
            for (int i = 0; i < 4; i++)
                tick(p);
            const bool lasts = on_way(*p.body) == a.body;
            ends(p, *p.body, hands, 1, 0);
            const bool unseen = yes(*a.body, u"bTransitionFinished");
            real(*hands.plays[1], u"NodeTotalWeight") = 0.5f, StatesHearOfEnd(machine, p.state, *p.mesh, *p.body, *p.stands, *hands.plays[1]);
            const bool elsewhere = yes(*a.body, u"bTransitionFinished");
            ends(p, *p.body, hands, 1);
            Expect(lasts && !unseen && !elsewhere && yes(*a.body, u"bTransitionFinished") && named(*p.mesh, u"ActualWeaponName") == name(u"Axe"), "until that is over");
            tick(p);
            Expect(now(p) == p.rest && status(action) == ActionStatus::Done && named(*p.mesh, u"ActualWeaponName") == name(u"Pipe") && sets(*p.mesh) == Sets{ &own_set, &plain_set }, "then they have it");
        }
        {
            Actor a = changer(u"Axe");
            Person& p = *a.p;
            grow(p, *p.body, u"Item", { u"Drop", u"Swap" });
            ask(p, change(&thing_called(u"Spoon")));
            const bool two = count(*a.body, u"DelayTick2Go") == 2 && on_way(*p.body) == a.body;
            tick(p);
            const bool one = count(*a.body, u"DelayTick2Go") == 1 && on_way(*p.body) == a.body;
            tick(p);
            Expect(two && one && now(p) == p.rest && named(*p.mesh, u"ActualWeaponName") == name(u"Spoon"), "without an animation it takes two frames");
        }
        {
            Actor a = changer(u"Spoon");
            ask(*a.p, change(&thing_called(u"Spoon")));
            Actor b = changer(u"");
            ask(*b.p, change(nullptr));
            Actor c = changer(u"Axe");
            PlayOnBranch(machine, c.p->state, *c.p->stands, 0, 0, true, true, false), TickStage(machine, *c.p->body, 0.1f), real(*c.body, u"DelayTime2Go") = 3, count(*c.body, u"DelayTick2Go") = 3, ask(*c.p, change(nullptr));
            Expect(now(*a.p) == a.p->rest && now(*b.p) == b.p->rest && now(*c.p) == c.p->rest && named(*c.p->mesh, u"ActualWeaponName") == ScriptName{}, "the same again, nothing for nothing, or something put away while standing: at once");
        }
        for (const int how : { 0, 1, 2 })
        {
            Actor a = changer(u"Axe");
            Person& p = *a.p;
            if (how == 0)
                PlayOnBranch(machine, p.state, *p.on_way, 0, 0, true, true, false); // something else is seen
            else if (how == 1)
                PlayOnBranch(machine, p.state, *p.moves, 0, 0.5f, true, true, false), at(*p.moves, u"Children", 0).Get<float>(u"Weight") = 0.9f; // or not all of it yet
            else
                PlayOnBranch(machine, p.state, *p.stands, 0, 0, true, true, false), count(*p.stands, u"ActiveChildIndex") = -1;
            ask(p, change(nullptr));
            const bool waits = on_way(*p.body) == a.body && Near(real(*a.body, u"DelayTime2Go"), 0.2f) && shown(p) == p.still;
            tick(p, 0.15f);
            const bool still = on_way(*p.body) == a.body && Near(real(*a.body, u"DelayTime2Go"), 0.05f);
            tick(p, 0.06f);
            Expect(waits && still && now(p) == p.rest, "otherwise they stand first");
        }
        for (const bool shines : { false, true })
        {
            Actor a = changer(u"Axe");
            ScriptObject& lamp = thing_called(u"Lamp", u"SHGame.SHInventory_WeaponFlashlight");
            yes(lamp, u"FlashlightOn") = shines, ask(*a.p, change(&lamp)), tick(*a.p), tick(*a.p);
            Expect(named(*a.p->mesh, u"ActualWeaponName") == name(shines ? u"Lamp" : u"FlashlightOff"), "a lamp that does not shine is held in another way");
        }
        {
            Actor a = changer(u"Axe");
            ask(*a.p, change(&thing_called(u"Spoon"))), ask(*a.p, make(u"SHGame.PawnActionStand"));
            const bool lasts = on_way(*a.p->body) == a.body;
            leads(*a.p->rest, u"SHGame.PawnActionStartCloseCombat", *a.p->move);
            ScriptObject& fight = make(u"SHGame.PawnActionStartCloseCombat");
            ResizeArray(ElementOf(machine, *a.p->body, u"m_ActionQueue"), list(*a.p->body, u"m_ActionQueue"), 0), ask(*a.p, fight);
            Expect(lasts && now(*a.p) == a.p->move && in(*a.p->body, u"m_ActiveAction") == &fight, "a fight ends it");
        }

        // Loading
        const auto loader = [&](bool all, int32_t rounds, Branch& hands) {
            Actor a = able(u"SHGame.AnimStateReload", u"SHGame.PawnActionReload", false, true);
            Person& p = *a.p;
            hands = grow(p, *p.arms, u"Item", { u"Drop", u"Reload" });
            named(*p.mesh, u"ActualWeaponName") = name(u"Axe"), count(*a.arms, u"LoopCounter") = 8, in(*a.arms, u"PlayingSeqNode") = p.still, real(*a.arms, u"LoopStartTime") = real(*a.arms, u"LoopEndTime") = 5;
            ScriptObject &action = make(u"SHGame.PawnActionReload"), &sequence = *in(*hands.plays[1], u"AnimSeq");
            for (const auto& [info, time] : { std::pair{ 3, 0.1f }, std::pair{ 12, 0.25f }, std::pair{ 13, 0.75f }, std::pair{ 13, 0.8f } })
            {
                const Members one = more(sequence, u"Notifies");
                byte(*(one.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.AnimNotifySHInfo")), u"Info") = uint8_t(info), one.Get<float>(u"Time") = time;
            }
            yes(action, u"m_AllAtOnce") = all, count(action, u"m_AmmoAmout") = rounds, real(*hands.plays[1], u"Rate") = 1.5f;
            ask(p, action);
            return a;
        };
        {
            Branch hands;
            Actor a = loader(false, 3, hands);
            Person& p = *a.p;
            ScriptObject &load = *a.arms, &one = *hands.plays[1];
            Expect(on_way(*p.arms) == &load && plays(*p.arms, hands, 1, 0) && in(load, u"PlayingSeqNode") == &one && in(load, u"ItemTreeNode") == hands.node && count(load, u"LoopCounter") == 2 && real(load, u"LoopStartTime") == 0.25f && real(load, u"LoopEndTime") == 0.75f, "loading one round after another");
            real(one, u"CurrentTime") = 0.7f, tick(p);
            const bool before = count(load, u"LoopCounter") == 2 && real(one, u"CurrentTime") == 0.7f;
            real(one, u"CurrentTime") = 0.75f, tick(p);
            Expect(before && count(load, u"LoopCounter") == 1 && real(one, u"CurrentTime") == 0.25f && real(one, u"Rate") == 1.5f && !yes(one, u"bLooping"), "plays a part of it again");
            ends(p, *p.arms, hands, 1);
            const bool too_early = yes(load, u"bTransitionFinished");
            real(one, u"CurrentTime") = 0.8f, tick(p), real(one, u"CurrentTime") = 0.9f, tick(p);
            const bool last = count(load, u"LoopCounter") == 0 && real(one, u"CurrentTime") == 0.9f;
            ends(p, *p.arms, hands, 0), StatesHearOfEnd(machine, p.state, *p.mesh, *p.arms, *p.aims, one);
            const bool others = yes(load, u"bTransitionFinished");
            ends(p, *p.arms, hands, 1);
            Expect(!too_early && last && !others && yes(load, u"bTransitionFinished") && Near(top(*p.arms).Get<float>(u"BlendTime"), 0.2f) && top(*p.arms).Get<float>(u"TargetWeight") == 0, "until all are loaded; then the arms are free");
            ScriptObject* const action = in(*p.arms, u"m_ActiveAction");
            top(*p.arms).Get<float>(u"TargetWeight") = 1, tick(p);
            Expect(in(*p.arms, u"m_ActiveState") == a.idle && status(*action) == ActionStatus::Done && Near(top(*p.arms).Get<float>(u"BlendTime"), 0.1f) && top(*p.arms).Get<float>(u"TargetWeight") == 0, "and the state is over");
        }
        {
            Branch hands;
            Actor all = loader(true, 6, hands), block = loader(false, 1, hands), other = loader(false, 2, hands), hit = loader(false, 2, hands);
            const bool once = count(*all.arms, u"LoopCounter") == 0 && real(*all.arms, u"LoopStartTime") == 0 && real(*all.arms, u"LoopEndTime") == 0 && !in(*all.arms, u"PlayingSeqNode") && on_way(*all.p->arms) == all.arms && count(*block.arms, u"LoopCounter") == 0;
            tick(*all.p), tick(*block.p), tick(*other.p);
            const bool last = !yes(*all.arms, u"bTransitionFinished") && !yes(*block.arms, u"bTransitionFinished") && !yes(*other.arms, u"bTransitionFinished");
            in(*block.p->mesh, u"LocomotionStyle") = in(*block.p->mesh, u"WantedLocomotionStyle") = kind(u"SHGame.LocomotionStyleBlock"), named(*other.p->mesh, u"ActualWeaponName") = name(u"Pipe");
            tick(*block.p), tick(*other.p), ask(*hit.p, make(u"SHGame.PawnActionAttackStandard"));
            Expect(once && last && in(*block.p->arms, u"m_ActiveState") == block.idle && in(*other.p->arms, u"m_ActiveState") == other.idle && in(*hit.p->arms, u"m_ActiveState") == hit.idle, "all at once; blocking, another weapon or an attack ends it");
            Actor without = able(u"SHGame.AnimStateReload", u"SHGame.PawnActionReload", false, true);
            grow(*without.p, *without.p->arms, u"Item", { u"Drop" }), ask(*without.p, make(u"SHGame.PawnActionReload"));
            Expect(in(*without.p->arms, u"m_ActiveState") == without.idle, "without an animation it is done at once");
        }

        // Letting go
        const auto letting_go = [&](Branch& hands, Branch& adds, const char16_t* child = u"Drop") {
            Actor a = able(u"SHGame.AnimStateDrop", u"SHGame.PawnActionDrop", true, true);
            Person& p = *a.p;
            hands = grow(p, *p.body, u"Item", { u"Swap", child }), adds = grow(p, *p.arms, u"Items_ADD", { u"usual" });
            named(*p.mesh, u"ActualWeaponName") = name(u"Axe"), more(*(in(*p.person, u"m_InventoryController") = &make(u"SHGame.Hands")), u"m_AttachPoints");
            PlayOnBranch(machine, p.state, *adds.node, 0, 0.3f, true, true, false), real(*p.arms, u"FadeOutTime") = 0;
            return a;
        };
        {
            Branch hands, adds;
            Actor a = letting_go(hands, adds);
            Person& p = *a.p;
            ScriptObject& action = make(u"SHGame.PawnActionDrop");
            const ActionStatus asked = ask(p, action);
            Expect(asked == ActionStatus::Busy && on_way(*p.body) == a.body && in(*p.arms, u"m_ActiveState") == a.idle && !yes(*a.body, u"bPlayingDrop") && AllForbid(machine, *p.mesh) == 1025 && top(*p.arms).Get<float>(u"TargetWeight") == 0 && top(*p.arms).Get<float>(u"BlendTime") == 0, "the body lets go of a thing, and the arms do not do it too");
            // Something else forbids it for a moment
            in(*p.arms, u"m_TransitionState") = a.arms, in(*p.arms, u"m_ActiveState") = nullptr, yes(*a.arms, u"bPlayingDrop") = true, yes(*a.arms, u"bTransitionFinished") = false, tick(p);
            const bool waits = !yes(*a.body, u"bPlayingDrop") && !yes(*a.body, u"bTransitionFinished");
            in(*p.arms, u"m_TransitionState") = nullptr, in(*p.arms, u"m_ActiveState") = a.idle, yes(*p.mesh, u"bIsLooking") = true, tick(p);
            Expect(waits && plays(*p.body, hands, 1, 0.2f) && yes(*a.body, u"bPlayingDrop") && !yes(*p.mesh, u"bIsLooking") && AllForbid(machine, *p.mesh) == 1089, "as soon as they may");
            SetWeapon(machine, p.state, *p.mesh, name(u"Pipe"), false);
            Expect(named(*p.mesh, u"ActualWeaponName") == name(u"Axe") && yes(*p.mesh, u"bRequestedWeaponName") && named(*p.mesh, u"RequestedWeaponName") == name(u"Pipe"), "another weapon has to wait meanwhile");
            ends(p, *p.body, hands, 0);
            const bool other = yes(*a.body, u"bTransitionFinished");
            ends(p, *p.body, hands, 1), AllForbid(machine, *p.mesh);
            Expect(!other && yes(*a.body, u"bTransitionFinished") && AllForbid(machine, *p.mesh) == 1, "until the animation is over");
            tick(p);
            Expect(now(p) == p.rest && status(action) == ActionStatus::Done && named(*p.mesh, u"ActualWeaponName") == ScriptName{} && plays(*p.arms, adds, 0, 0), "then the hands are empty");
        }
        {
            Branch hands, adds;
            Actor a = letting_go(hands, adds, u"Nothing"), b = letting_go(hands, adds);
            at(*in(*a.p->person, u"m_InventoryController"), u"m_AttachPoints", 0).Get<ScriptObject*>(u"m_Item") = &thing_called(u"Pipe");
            ask(*a.p, make(u"SHGame.PawnActionDrop")), tick(*a.p);
            Expect(now(*a.p) == a.p->rest && named(*a.p->mesh, u"ActualWeaponName") == name(u"Axe"), "without an animation at once; and who took something else already keeps that");
            leads(*b.p->rest, u"SHGame.PawnActionActionPointUse", *b.p->move), ask(*b.p, make(u"SHGame.PawnActionDrop")), ask(*b.p, make(u"SHGame.PawnActionActionPointUse"));
            Expect(now(*b.p) == b.p->move, "using something ends it");
        }
        {
            Actor a = able(u"SHGame.AnimStateDrop", u"SHGame.PawnActionDrop", false, true);
            Person& p = *a.p;
            const Branch hands = grow(p, *p.arms, u"Item", { u"Drop" });
            ScriptObject& action = make(u"SHGame.PawnActionDrop");
            more(*(in(*p.person, u"m_InventoryController") = &make(u"SHGame.Hands")), u"m_AttachPoints");
            in(*p.body, u"m_ActiveAction") = &action, ask(p, action);
            const bool body_does = in(*p.arms, u"m_ActiveState") == a.idle;
            in(*p.body, u"m_ActiveAction") = nullptr, ask(p, action), tick(p);
            const bool arms = on_way(*p.arms) == a.arms && plays(*p.arms, hands, 0, 0.2f);
            ends(p, *p.arms, hands, 0), tick(p);
            Expect(Near(top(*p.arms).Get<float>(u"BlendTime"), 0.1f) && body_does && arms && in(*p.arms, u"m_ActiveState") == a.idle && !in(*p.arms, u"m_ActiveAction") && top(*p.arms).Get<float>(u"TargetWeight") == 0, "the arms can do it alone, and are free afterwards");
        }

        // Picking up, taking, changing and putting away what the hands hold
        struct Taker
        {
            Actor a;
            Branch hands;
            ScriptObject *state = nullptr, *bag = nullptr, *points = nullptr;
        };
        const auto taker = [&](const char16_t* action, const char16_t* now_has = u"Axe", bool arms = false) {
            Taker t{ able(u"SHGame.AnimStatePickUp", action, !arms, arms), {} };
            Person& p = *t.a.p;
            t.hands = grow(p, arms ? *p.arms : *p.body, u"Item", { u"Drop", u"PickUpLow", u"PickUpMid", u"PickUpHigh", u"PickUpLowLeft", u"PickUpMidLeft", u"PickUpHighLeft", u"Equip", u"Unequip", u"SetFire" });
            t.state = arms ? t.a.arms : t.a.body;
            if (!arms) // nowhere else
                for (const char16_t* one : { u"m_SupportedRequest", u"m_OutputStates" })
                    RemoveFromArray(ElementOf(machine, *p.stand, one), list(*p.stand, one), 0, list(*p.stand, one).count - 1);
            t.bag = in(*p.person, u"m_InventoryManager") = &make(u"SHGame.Bag"), t.points = in(*p.person, u"m_InventoryController") = &make(u"SHGame.Hands"), more(*t.points, u"m_AttachPoints");
            named(*p.mesh, u"ActualWeaponName") = name(now_has), yes(*p.mesh, u"bIsLooking") = true;
            Matrix& place = Field<Matrix>(machine, *p.mesh, u"LocalToWorld");
            for (size_t i = 0; i < 4; i++)
                place.m[i][i] = 1;
            place.m[3][0] = 1, place.m[3][1] = 2, place.m[3][2] = 3;
            for (const auto& [one, value] : { std::pair{ u"MinDistanceToWalk", 80.0f }, std::pair{ u"DistanceToStopWalk", 30.0f }, std::pair{ u"WalkSpeed", 100.0f } })
                real(*t.state, one) = value;
            byte(*t.state, u"LocomotionUsedToWalk") = 1;
            return t;
        };
        const auto holds = [&](Taker& t) -> ScriptObject*& { return at(*t.points, u"m_AttachPoints", 0).Get<ScriptObject*>(u"m_Item"); };
        const auto has_name = [&](Taker& t, const char16_t* what) { return named(*t.a.p->mesh, u"ActualWeaponName") == name(what); };
        const auto finished = [&](Taker& t) -> bool& { return yes(*t.state, u"bTransitionFinished"); };
        const auto carries = [&](Taker& t, ScriptObject& item) { more(*t.bag, u"m_Slots").Get<ScriptObject*>(u"m_Item") = &item; };
        const auto lies = [&](ScriptObject& item, const Vector& where) -> ScriptObject& {
            ScriptObject& actor = *(in(item, u"m_Owner") = &make(u"Engine.Actor"));
            return vector(actor, u"Location") = where, item;
        };
        const auto pick = [&](ScriptObject* item, int32_t hand = 0) -> ScriptObject& {
            ScriptObject& action = make(u"SHGame.PawnActionPickUp");
            return in(action, u"m_Item") = item, count(action, u"m_AttachIndex") = hand, action;
        };
        const auto by_text = [&](const char16_t* cls, const char16_t* field, const char16_t* text) -> ScriptObject& {
            ScriptObject& action = make(cls);
            return Field<std::u16string>(machine, action, field) = text, action;
        };
        {
            const Members row = more(*machine.DefaultObject(kind(u"SHGame.GadgetSwitchTable")), u"GadgetNames"), other = more(*machine.DefaultObject(kind(u"SHGame.GadgetSwitchTable")), u"GadgetNames");
            row.Get<ScriptName>(u"Enabled") = name(u"Pipe"), row.Get<ScriptName>(u"Disabled") = name(u"FlashlightOff"), other.Get<ScriptName>(u"Enabled") = name(u"Spoon");
            for (const auto& [height, hand, child] : { std::tuple{ 62.9f, 0, 1 }, std::tuple{ 63.1f, 0, 2 }, std::tuple{ 142.9f, 0, 2 }, std::tuple{ 143.1f, 0, 3 }, std::tuple{ 62.9f, 1, 4 }, std::tuple{ 63.1f, 2, 5 }, std::tuple{ 143.1f, 1, 6 } })
            {
                Taker t = taker(u"SHGame.PawnActionPickUp");
                Person& p = *t.a.p;
                ask(p, pick(&lies(thing_called(u"Spoon"), { 0, 50, height }), hand));
                Expect(on_way(*p.body) == t.state && plays(*p.body, t.hands, child, 0.1f) && !finished(t) && !yes(*p.mesh, u"bIsLooking") && yaw(p) == 16384 && has_name(t, hand ? u"Axe" : u"Spoon"), "a hand reaches low, in the middle or high, and they turn there at once");
            }
        }
        for (const int how : { 0, 1, 2, 3, 4 })
        {
            Taker t = taker(u"SHGame.PawnActionPickUp");
            ScriptObject& lamp = thing_called(how == 0 ? u"Spoon" : how == 3 ? u"Bat" : u"Pipe", how == 2 ? u"SHGame.SHInventory_GadgetLighter" : how == 4 ? u"SHGame.SHInventory_Weapon" : u"SHGame.SHInventory_Gadget");
            if (how != 4)
                yes(lamp, u"m_Enabled") = how != 2;
            ScriptObject& action = pick(&lies(lamp, { 0, 50, 50 }));
            yes(action, u"m_KeepAnimSet") = how == 4, ask(*t.a.p, action);
            Expect(has_name(t, how == 1 ? u"Pipe" : how == 3 ? u"Bat" : u"Axe"), "they hold it as its animations need, if it has some");
        }
        {
            Taker t = taker(u"SHGame.PawnActionPickUp");
            Person& p = *t.a.p;
            ScriptObject& item = thing_called(u"Pipe");
            ScriptObject& action = pick(&item);
            ask(p, action);
            const bool here = plays(*p.body, t.hands, 1, 0.1f); // it lies nowhere
            ends(p, *p.body, t.hands, 0);
            const bool others = finished(t);
            in(*p.body, u"m_ActiveAction") = &make(u"SHGame.PawnActionEquip"), ends(p, *p.body, t.hands, 1);
            const bool another = finished(t);
            in(*p.body, u"m_ActiveAction") = &action, StatesHearOfEnd(machine, p.state, *p.mesh, *p.body, *p.stands, *t.hands.plays[1]);
            const bool elsewhere = finished(t);
            holds(t) = &item, ends(p, *p.body, t.hands, 1);
            const bool over = finished(t);
            tick(p);
            Expect(here && !others && !another && !elsewhere && over && now(p) == p.rest && status(action) == ActionStatus::Done && has_name(t, u"Pipe"), "until the animation is over");
            Taker none = taker(u"SHGame.PawnActionPickUp");
            ScriptObject& away = pick(&item);
            yes(away, u"m_Unequip") = true, ask(*none.a.p, away), ends(*none.a.p, *none.a.p->body, none.hands, 1);
            const bool puts_away = !finished(none) && plays(*none.a.p->body, none.hands, 8, 0.2f);
            ends(*none.a.p, *none.a.p->body, none.hands, 8), tick(*none.a.p);
            Expect(puts_away && now(*none.a.p) == none.a.p->rest && has_name(none, u""), "it can go into the bag at once");
            Taker lost = taker(u"SHGame.PawnActionPickUp");
            ask(*lost.a.p, pick(&item)), ends(*lost.a.p, *lost.a.p->body, lost.hands, 1), tick(*lost.a.p);
            Expect(has_name(lost, u""), "who gets nothing has empty hands");
            Actor without = able(u"SHGame.AnimStatePickUp", u"SHGame.PawnActionPickUp"), child = able(u"SHGame.AnimStatePickUp", u"SHGame.PawnActionPickUp");
            grow(*child.p, *child.p->body, u"Item", { u"Drop" });
            for (Actor* one : { &without, &child })
                real(*one->body, u"MinDistanceToWalk") = 80, ask(*one->p, pick(nullptr)), tick(*one->p);
            Expect(now(*without.p) == without.p->rest && now(*child.p) == child.p->rest, "without an animation it is done at once");
        }
        // The hand of an animation: two turns, of which the arm's is stored the other way round
        const auto reaching = [&](Taker& t, int32_t child) -> ScriptObject& {
            Skeleton& bones = t.a.p->state.skeletons[&shape];
            bones.bones = { name(u"root"), name(u"arm"), name(u"RightHand"), name(u"LeftHand") }, bones.parents = { 0, 0, 1, 0 }, bones.rest = { {}, {}, {}, { { 0, 0, 0, 1 }, { 20, 0, 5 }, 1 } };
            ScriptObject& sequence = *in(*t.hands.plays[size_t(child)], u"AnimSeq");
            const Members link = at(own_set, u"LinkupCache", 1);
            ScriptArray& tracks = link.Get<ScriptArray>(u"BoneToTrackTable");
            ResizeArray(*link.Type().by_name.at({ world.Names().Index(u"BoneToTrackTable"), 0 })->element, tracks, 4);
            for (int32_t i = 0; i < 4; i++)
                reinterpret_cast<int32_t*>(tracks.data)[i] = i < 3 ? i : -1;
            Bytes keys;
            const float half = std::sqrt(0.5f);
            for (const float v : { 0.0f, 0.0f, 50.0f, 0.0f, 0.0f, half, 10.0f, 0.0f, 0.0f, 0.0f, 0.0f, half, 5.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f })
                keys.U32(std::bit_cast<uint32_t>(v));
            ScriptArray &stream = list(sequence, u"CompressedByteStream"), &offsets = list(sequence, u"CompressedTrackOffsets");
            ResizeArray(ElementOf(machine, sequence, u"CompressedByteStream"), stream, int32_t(keys.data.size())), std::copy(keys.data.begin(), keys.data.end(), reinterpret_cast<uint8_t*>(stream.data));
            ResizeArray(ElementOf(machine, sequence, u"CompressedTrackOffsets"), offsets, 12);
            for (int32_t i = 0; i < 6; i++)
                reinterpret_cast<int32_t*>(offsets.data)[i * 2] = i * 12, reinterpret_cast<int32_t*>(offsets.data)[i * 2 + 1] = 1;
            byte(sequence, u"RotationCompressionFormat") = 1, count(sequence, u"NumFrames") = 1, in(sequence, u"Outer") = &own_set, count(*t.hands.plays[size_t(child)], u"AnimLinkupIndex") = 1;
            for (const auto& [id, time] : { std::pair{ 5, 0.1f }, std::pair{ 1, 0.4f }, std::pair{ 1, 0.7f } })
            {
                const Members one = more(sequence, u"Notifies");
                byte(*(one.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.SHInventoryAnimNotify")), u"m_ID") = uint8_t(id), one.Get<float>(u"Time") = time;
            }
            real(sequence, u"RateScale") = 4, real(*t.hands.plays[size_t(child)], u"Rate") = 0.5f;
            yes(*t.state, u"bEnableSliding") = true, real(*t.state, u"RotationTime") = 0.2f;
            return sequence;
        };
        {
            Taker t = taker(u"SHGame.PawnActionPickUp");
            Person& p = *t.a.p;
            reaching(t, 1), ask(p, pick(&lies(thing_called(u"Pipe"), { 0, 50, 0 })));
            const Vector way = vector(*t.state, u"MoveDelta");
            Expect(Near(way, { 7.9757f, 38.1060f, 0 }) && Near(real(*t.state, u"TimeToMove"), 0.2f) && real(*t.state, u"TimeToRotate") == 0.2f && yaw(p) == 0 && Field<Rotator>(machine, *t.state, u"TargetRotation").yaw == 16384, "they slide to where the hand reaches it");
            tick(p, 0.05f);
            const Vector &at_place = vector(*p.person, u"Location"), first = at_place;
            const bool quarter = Near(first.x, way.x / 4, 0.01f) && Near(first.y, way.y / 4, 0.01f) && std::abs(yaw(p) - 4096) < 3 && Near(vector(*t.state, u"MoveDelta"), { way.x * 0.75f, way.y * 0.75f, 0 }, 0.01f) && Near(real(*t.state, u"TimeToRotate"), 0.15f);
            tick(p, 0.5f);
            const bool there = Near(at_place.x, way.x, 0.01f) && Near(at_place.y, way.y, 0.01f) && std::abs(yaw(p) - 16384) < 3 && real(*t.state, u"TimeToMove") < 0;
            tick(p, 0.5f);
            Expect(quarter && there && Near(at_place.x, way.x, 0.01f) && on_way(*p.body) == t.state && !finished(t), "in the time that the hand needs");
        }
        {
            Taker left = taker(u"SHGame.PawnActionPickUp"), close = taker(u"SHGame.PawnActionPickUp"), exact = taker(u"SHGame.PawnActionPickUp"), slow = taker(u"SHGame.PawnActionPickUp"), quiet = taker(u"SHGame.PawnActionPickUp"), stays = taker(u"SHGame.PawnActionPickUp"), missing = taker(u"SHGame.PawnActionPickUp");
            reaching(left, 4), ask(*left.a.p, pick(&lies(thing_called(u"Pipe"), { 0, 50, 0 }), 1)); // at rest it is at 0, 20 of the root, which is 0, 20 of the body
            const Vector of_left = vector(*left.state, u"MoveDelta");
            Expect(Near(of_left, { 19 - 5 * 19 / std::hypot(19.0f, 48.0f), 48 - 5 * 48 / std::hypot(19.0f, 48.0f), 0 }), "or the left hand, whose bone the animation does not move");
            reaching(close, 1), ask(*close.a.p, pick(&lies(thing_called(u"Pipe"), { -9, 7, 0 }))); // turned another way
            const Vector near_by = vector(*close.state, u"MoveDelta");
            Expect(Near(std::hypot(near_by.x + 0.0f, near_by.y), std::hypot(near_by.x, near_by.y)) && real(*close.state, u"TimeToMove") > 0, "also close by");
            real(reaching(slow, 1), u"RateScale") = 0, real(*slow.hands.plays[1], u"Rate") = 0, ask(*slow.a.p, pick(&lies(thing_called(u"Pipe"), { 0, 50, 0 })));
            ScriptObject& silent = reaching(quiet, 1);
            ResizeArray(ElementOf(machine, silent, u"Notifies"), list(silent, u"Notifies"), 1), ask(*quiet.a.p, pick(&lies(thing_called(u"Pipe"), { 0, 50, 0 })));
            reaching(stays, 1), yes(*stays.state, u"bEnableSliding") = false, ask(*stays.a.p, pick(&lies(thing_called(u"Pipe"), { 0, 50, 0 })));
            Expect(real(*slow.state, u"TimeToMove") == 0.4f && real(*quiet.state, u"TimeToMove") == 0 && real(*stays.state, u"TimeToMove") == 0 && plays(*quiet.a.p->body, quiet.hands, 1, 0.1f), "at the usual rate, or not at all");
            reaching(missing, 1), missing.a.p->state.skeletons[&shape].bones[2] = name(u"other"), ask(*missing.a.p, pick(&lies(thing_called(u"Pipe"), { 0, 50, 0 })));
            Expect(Near(vector(*missing.state, u"MoveDelta"), { -1 + 5 / std::hypot(1.0f, 48.0f), 48 - 240 / std::hypot(1.0f, 48.0f), 0 }), "without that bone the body itself goes there");
            reaching(exact, 1), exact.a.p->state.skeletons[&shape].bones[2] = name(u"other"), ask(*exact.a.p, pick(&lies(thing_called(u"Pipe"), { 1, 2, 0 })));
            Expect(vector(*exact.state, u"MoveDelta") == Vector{}, "who is there does not move");
            Taker raw = taker(u"SHGame.PawnActionPickUp");
            reaching(raw, 1), yes(*raw.a.p->mesh, u"bUseRawData") = true;
            Expect(fails([&] { ask(*raw.a.p, pick(&lies(thing_called(u"Pipe"), { 0, 50, 0 }))); }, "not compressed"), "other animations are refused");
        }
        for (const bool normalized : { true, false })
        {
            Taker t = taker(u"SHGame.PawnActionPickUp");
            Person& p = *t.a.p;
            yes(*p.person, u"bNormalizedMoveVelocity") = normalized, ask(p, pick(&lies(thing_called(u"Pipe"), { 60, 80, 42.19f })));
            const bool far_away = yes(*t.state, u"bWalkToItem") && !finished(t) && Near(real(*t.state, u"TimeToMove"), 0.7f) && Near(real(*t.state, u"TimeToRotate"), 0.7f) && Near(vector(*t.state, u"MoveDelta"), { 42, 56, 0 }) && Field<Rotator>(machine, *t.state, u"TargetRotation") == Rotator{ 0, ToRotator({ 60, 80, 0 }).yaw, 0 };
            yaw(p) = Field<Rotator>(machine, *t.state, u"TargetRotation").yaw, tick(p, 0.35f);
            const float speed = normalized ? 1.0f : 100.0f;
            const bool walks = shown(p) == p.step && !yes(*p.step, u"bPlaying") && Near(vector(*p.person, u"Location").x, 21, 0.01f) && Near(vector(*p.person, u"Location").y, 28, 0.01f) && Near(wish(p), { 0.6f * speed, 0.8f * speed, 0 }, 0.1f) && Near(at(*p.body, u"ActiveChild", list(*p.body, u"ActiveChild").count - 1).Get<float>(u"BlendTime"), 0.2f);
            const int32_t branches = list(*p.body, u"ActiveChild").count;
            tick(p, 0.05f);
            const bool same = list(*p.body, u"ActiveChild").count == branches;
            tick(p, 0.4f);
            Expect(far_away && walks && same && !yes(*t.state, u"bWalkToItem") && plays(*p.body, t.hands, 1, 0.1f) && Near(vector(*p.person, u"Location").x, 42, 0.01f) && !finished(t) && real(*t.state, u"TimeToMove") == 0, "they walk to a thing that is far away, then pick it up");
        }
        {
            Taker t = taker(u"SHGame.PawnActionPickUp"), close = taker(u"SHGame.PawnActionPickUp");
            grow(*t.a.p, *t.a.p->arms, u"Unused", { u"Drop" }), named(*t.hands.node, u"NodeName") = name(u"Nothing");
            ask(*t.a.p, pick(&lies(thing_called(u"Pipe"), { 0, 100, 0 }))), tick(*t.a.p, 1), tick(*t.a.p);
            ask(*close.a.p, pick(&lies(thing_called(u"Pipe"), { 0, 80, 200 })));
            Expect(now(*t.a.p) == t.a.p->rest && !yes(*close.state, u"bWalkToItem"), "and give up there, if they cannot");
        }

        // Taking something out of the bag, and putting it back
        {
            Taker t = taker(u"SHGame.PawnActionEquip"), unknown = taker(u"SHGame.PawnActionEquip"), empty = taker(u"SHGame.PawnActionEquip");
            Person& p = *t.a.p;
            ScriptObject& lamp = thing_called(u"Pipe", u"SHGame.SHInventory_Gadget");
            carries(t, thing_called(u"Bat")), carries(t, lamp);
            ScriptObject& action = by_text(u"SHGame.PawnActionEquip", u"m_ItemName", u"PIPE");
            ask(p, action), ask(*unknown.a.p, by_text(u"SHGame.PawnActionEquip", u"m_ItemName", u"Bat"));
            Expect(on_way(*p.body) == t.state && plays(*p.body, t.hands, 7, 0.2f) && has_name(t, u"FlashlightOff") && !yes(*p.mesh, u"bIsLooking") && !finished(t) && has_name(unknown, u"Bat"), "a thing from the bag, or one that is only named");
            ScriptObject& second = animation(p, 1);
            below(*t.hands.node, second, u"Equip"), yes(second, u"bPlaying") = true;
            holds(t) = &lamp, ends(p, *p.body, t.hands, 7);
            const bool own = yes(*t.hands.plays[7], u"bPlaying"), over = finished(t);
            tick(p), ask(*empty.a.p, by_text(u"SHGame.PawnActionEquip", u"m_ItemName", u"Bat")), ends(*empty.a.p, *empty.a.p->body, empty.hands, 7), tick(*empty.a.p);
            Expect(own && over && now(p) == p.rest && status(action) == ActionStatus::Done && has_name(t, u"FlashlightOff") && has_name(empty, u""), "and it is in the hand, if there is one");
            Taker lost = taker(u"SHGame.PawnActionEquip");
            in(*lost.a.p->person, u"m_InventoryManager") = nullptr;
            Expect(fails([&] { ask(*lost.a.p, by_text(u"SHGame.PawnActionEquip", u"m_ItemName", u"Bat")); }, "without a bag"), "only with a bag");
        }
        {
            Taker t = taker(u"SHGame.PawnActionUnequip"), keeps = taker(u"SHGame.PawnActionUnequip"), quick = taker(u"SHGame.PawnActionUnequipInstant"), quick_keeps = taker(u"SHGame.PawnActionUnequipInstant"), takes = taker(u"SHGame.PawnActionEquipInstant"), other = taker(u"SHGame.PawnActionWeaponChanged"), none = taker(u"SHGame.PawnActionWeaponChanged");
            Person& p = *t.a.p;
            ScriptObject &pipe = thing_called(u"Pipe"), &action = make(u"SHGame.PawnActionUnequip");
            ask(p, action);
            const bool begins = plays(*p.body, t.hands, 8, 0.2f) && !yes(*p.mesh, u"bIsLooking") && !finished(t) && has_name(t, u"Axe");
            ends(p, *p.body, t.hands, 8);
            Expect(begins && finished(t) && has_name(t, u""), "putting it away");
            holds(keeps) = &pipe, ask(*keeps.a.p, make(u"SHGame.PawnActionUnequip")), ends(*keeps.a.p, *keeps.a.p->body, keeps.hands, 8);
            const bool bare = has_name(keeps, u"");
            tick(*keeps.a.p);
            holds(quick_keeps) = &pipe;
            for (Taker* one : { &quick, &quick_keeps })
                ask(*one->a.p, make(u"SHGame.PawnActionUnequipInstant")), tick(*one->a.p);
            Expect(bare && has_name(keeps, u"Pipe") && now(*quick.a.p) == quick.a.p->rest && has_name(quick, u"") && has_name(quick_keeps, u""), "unless they still have it; or at once");
            ask(*takes.a.p, by_text(u"SHGame.PawnActionEquipInstant", u"m_ItemName", u"Pipe")), tick(*takes.a.p);
            ask(*other.a.p, change(&pipe)), ask(*none.a.p, change(nullptr)), tick(*other.a.p), tick(*none.a.p);
            Expect(now(*takes.a.p) == takes.a.p->rest && has_name(takes, u"Pipe") && has_name(other, u"Pipe") && has_name(none, u"") && now(*other.a.p) == other.a.p->rest, "taken at once");
        }
        {
            Taker t = taker(u"SHGame.PawnActionSwapItem"), quick = taker(u"SHGame.PawnActionSwapItem");
            Person& p = *t.a.p;
            ScriptObject &action = by_text(u"SHGame.PawnActionSwapItem", u"m_ItemID", u"Pipe"), &at_once = by_text(u"SHGame.PawnActionSwapItem", u"m_ItemID", u"Pipe");
            ask(p, action);
            const bool first = plays(*p.body, t.hands, 8, 0.2f) && !finished(t) && has_name(t, u"Axe") && AllForbid(machine, *p.mesh) == 1033;
            ends(p, *p.body, t.hands, 8);
            const bool waits = !finished(t) && has_name(t, u"Axe");
            yes(*t.hands.plays[7], u"bPlaying") = yes(*t.hands.plays[8], u"bPlaying") = yes(*t.hands.plays[9], u"bPlaying") = true, ends(p, *p.body, t.hands, 7);
            const bool over = finished(t);
            tick(p);
            Expect(first && waits && over && status(action) == ActionStatus::Done && !yes(*t.hands.plays[7], u"bPlaying") && !yes(*t.hands.plays[8], u"bPlaying") && yes(*t.hands.plays[9], u"bPlaying"), "one thing for another: that one goes, the other comes");
            yes(at_once, u"m_Instant") = true, ask(*quick.a.p, at_once), tick(*quick.a.p);
            Expect(has_name(quick, u"Pipe") && now(*quick.a.p) == quick.a.p->rest && status(at_once) == ActionStatus::Busy, "or at once, of which the action does not hear");
            Actor without = able(u"SHGame.AnimStatePickUp", u"SHGame.PawnActionSwapItem");
            Expect(fails([&] { ask(*without.p, make(u"SHGame.PawnActionSwapItem")); }, "without animations"), "but not without animations");
        }
        {
            Taker lights = taker(u"SHGame.PawnActionGadgetUse"), other = taker(u"SHGame.PawnActionGadgetUse"), empty = taker(u"SHGame.PawnActionGadgetUse");
            holds(lights) = &thing_called(u"Pipe", u"SHGame.SHInventory_GadgetLighter"), holds(other) = &thing_called(u"Pipe", u"SHGame.SHInventory_Gadget");
            for (Taker* one : { &lights, &other, &empty })
                ask(*one->a.p, make(u"SHGame.PawnActionGadgetUse")), tick(*one->a.p);
            const bool burns = plays(*lights.a.p->body, lights.hands, 9, 0.2f) && !finished(lights);
            ends(*lights.a.p, *lights.a.p->body, lights.hands, 9);
            Expect(burns && finished(lights) && now(*other.a.p) == other.a.p->rest && now(*empty.a.p) == empty.a.p->rest, "a lighter sets fire to things");
        }
        // A lamp
        for (const bool shines : { true, false })
        {
            Taker t = taker(u"SHGame.PawnActionSwitchFlashLight", u"Axe", true);
            Person& p = *t.a.p;
            ScriptObject &lamp = thing_called(u"Pipe", u"SHGame.SHInventory_Gadget"), &action = make(u"SHGame.PawnActionSwitchFlashLight");
            Expect(fails([&] { ask(p, action); }, "a lamp that somebody switches"), "switching a lamp is not written yet");
            in(*p.arms, u"m_ActiveState") = nullptr, in(*p.arms, u"m_TransitionState") = t.state, in(*p.arms, u"m_PendingState") = t.a.idle, in(*p.arms, u"m_ActiveAction") = &action, ResizeArray(ElementOf(machine, *p.arms, u"m_ActionQueue"), list(*p.arms, u"m_ActionQueue"), 0);
            yes(*t.state, u"bFlashlightInHand") = true, yes(lamp, u"m_Enabled") = shines, holds(t) = &lamp, finished(t) = false;
            float& up = at(*p.aims, u"Children", 0).Get<float>(u"Weight");
            up = shines ? 0.9998f : 0.0001f, tick(p, 0);
            const bool waits = on_way(*p.arms) == t.state && !finished(t);
            up = shines ? 1.0f : 0.0f, tick(p, 0);
            Expect(waits && in(*p.arms, u"m_ActiveState") == t.a.idle && status(action) == ActionStatus::Done && has_name(t, shines ? u"Pipe" : u"FlashlightOff"), "a lamp is held up, or not any more");
        }
        // What else they are asked for meanwhile, and what the arms do
        {
            const auto meanwhile = [&](const char16_t* first, ScriptObject& action, uint8_t type = 0) {
                Taker t = taker(first);
                ScriptObject& does = make(first);
                if (program.IsA(does.type->id, program.Find(u"SHGame.PawnActionPickUp")))
                    in(does, u"m_Item") = &thing_called(u"Pipe");
                leads(*t.a.p->rest, u"SHGame.PawnActionStartCloseCombat", *t.a.p->move);
                if (program.IsA(action.type->id, program.Find(u"SHGame.PawnActionAttackStandard")))
                    byte(action, u"m_Type") = type;
                ask(*t.a.p, does);
                const ActionStatus s = ask(*t.a.p, action);
                return std::pair{ s, now(*t.a.p) == t.a.p->move };
            };
            const auto as = [](const std::pair<ActionStatus, bool>& got, ActionStatus wanted) { return got.first == wanted && !got.second; };
            ScriptObject& swap = by_text(u"SHGame.PawnActionSwapItem", u"m_ItemID", u"Pipe");
            Expect(meanwhile(u"SHGame.PawnActionPickUp", make(u"SHGame.PawnActionStartCloseCombat")).second && as(meanwhile(u"SHGame.PawnActionPickUp", make(u"SHGame.PawnActionDamage")), ActionStatus::Done) && as(meanwhile(u"SHGame.PawnActionPickUp", make(u"SHGame.PawnActionAttackStandard")), ActionStatus::Failed),
                   "a fight ends it, blows do not matter, and nobody strikes meanwhile");
            Expect(!as(meanwhile(u"SHGame.PawnActionPickUp", make(u"SHGame.PawnActionAttackStandard"), 1), ActionStatus::Failed) && as(meanwhile(u"SHGame.PawnActionSwapItem", swap), ActionStatus::Failed) && !as(meanwhile(u"SHGame.PawnActionPickUp", swap), ActionStatus::Failed) && !as(meanwhile(u"SHGame.PawnActionPickUp", make(u"SHGame.PawnActionSwitchFlashLight")), ActionStatus::Done),
                   "one change after another");
        }
        {
            Actor a = able(u"SHGame.AnimStatePickUp", u"SHGame.PawnActionUnequip", false, true);
            Person& p = *a.p;
            const Branch hands = grow(p, *p.arms, u"Item", { u"Unequip" }), adds = grow(p, *p.arms, u"Items_ADD", { u"usual" });
            ScriptObject &action = make(u"SHGame.PawnActionUnequip"), &busy = make(u"SHGame.AnimStatePickUp"), *const stood = now(p);
            PlayOnBranch(machine, p.state, *adds.node, 0, 0.3f, true, true, false), real(*p.arms, u"FadeOutTime") = 0;
            in(*p.body, u"m_ActiveAction") = &action, ask(p, action);
            const bool body_does = in(*p.arms, u"m_ActiveState") == a.idle;
            in(*p.body, u"m_ActiveAction") = nullptr, in(*p.body, u"m_ActiveState") = nullptr, in(*p.body, u"m_TransitionState") = &busy, in(busy, u"m_AnimStageNode") = p.body, ask(p, action);
            const bool body_picks = in(*p.arms, u"m_ActiveState") == a.idle;
            in(*p.body, u"m_ActiveState") = stood, in(*p.body, u"m_TransitionState") = nullptr;
            for (ScriptObject* one : { p.body, p.arms })
                ResizeArray(ElementOf(machine, *one, u"m_ActionQueue"), list(*one, u"m_ActionQueue"), 0);
            ResizeArray(ElementOf(machine, *p.mesh, u"ReportedActions"), list(*p.mesh, u"ReportedActions"), 0), ask(p, action);
            const bool begins = on_way(*p.arms) == a.arms && yes(*hands.plays[0], u"bPlaying") && (AllForbid(machine, *p.mesh) & 1033) == 1025;
            Expect(body_does && body_picks && begins && at(*p.arms, u"ActiveChild", 0).Get<float>(u"TargetWeight") == 0, "the arms alone, if the body does not do it already; and nothing is added meanwhile");
            ends(p, *p.arms, hands, 0), AllForbid(machine, *p.mesh), tick(p);
            Expect(in(*p.arms, u"m_ActiveState") == a.idle && !in(*p.arms, u"m_ActiveAction") && status(action) == ActionStatus::Done && !yes(*a.arms, u"bDisableItemAdditiveAnimChange") && plays(*p.arms, adds, 0, 0), "then it is added again, and the arms are free");
            leads(*p.stand, u"SHGame.PawnActionSwitchFlashLight", *a.body), ask(p, make(u"SHGame.PawnActionSwitchFlashLight"));
            Expect(now(p) == p.stand, "a lamp never takes the whole body");
        }

        // Hit, knocked down and standing up
        static constexpr const char16_t* kBlows[] = { u"Hit Front From Left Soft", u"Hit Front From Right Soft", u"Hit Back From Left Soft", u"Hit Back From Right Soft", u"Hit Front From Left Medium", u"Hit Front From Right Medium", u"Hit Back From Left Medium", u"Hit Back From Right Medium",
                                                      u"Hit Front From Left Strong", u"Hit Front From Right Strong", u"Hit Back From Left Strong", u"Hit Back From Right Strong", u"Hit Front From Left Superstrong", u"Hit Front From Right Superstrong", u"Hit Back From Left Superstrong", u"Hit Back From Right Superstrong",
                                                      u"Hit Front From Left Boss1", u"Hit Front From Right Boss1", u"Hit Back From Left Boss1", u"Hit Back From Right Boss1", u"Hit Front From Left Boss2", u"Hit Front From Right Boss2", u"Hit Back From Left Boss2", u"Hit Back From Right Boss2",
                                                      u"BlockedFull", u"BlockedPartial", u"FinishedFront", u"FinishedBack", u"StandUpFront", u"StandUpBack", u"HitOnGroundFront", u"HitOnGroundBack", u"Custom", u"Death" };
        const auto child_of = [&](const char16_t* called) { return int32_t(std::find_if(std::begin(kBlows), std::end(kBlows), [&](const char16_t* one) { return std::u16string_view(one) == called; }) - std::begin(kBlows)); };
        struct Victim
        {
            Actor a;
            Branch hits;
            ScriptObject* state = nullptr;
        };
        const auto victim = [&](bool player = false, bool arms = false) {
            Victim v{ able(u"SHGame.AnimStateDamage", u"SHGame.PawnActionDamage", !arms, arms), {} };
            Person& p = *v.a.p;
            v.state = arms ? v.a.arms : v.a.body, v.hits = grow(p, arms ? *p.arms : *p.body, u"Damage", {});
            for (const char16_t* one : kBlows)
                v.hits.plays.push_back(&animation(p, 1)), below(*v.hits.node, *v.hits.plays.back(), one), real(*v.hits.plays.back(), u"AnimEndPct") = 1, more(*v.hits.node, u"SubTreeInfos");
            for (ScriptObject* one : { v.a.arms, v.a.body })
                named(*one, u"m_Name") = name(u"Damage"), count(*one, u"PrevLinkIndex") = count(*one, u"PrevSeqNodeIndex") = -1;
            named(*p.mesh, u"ActualWeaponName") = name(u"Axe"), yes(*p.mesh, u"bIsLooking") = true;
            if (!player)
                in(*p.person, u"Controller") = nullptr;
            return v;
        };
        const auto blow = [&](int32_t strength, const Vector& from, uint8_t type = 0) -> ScriptObject& {
            ScriptObject& action = make(u"SHGame.PawnActionDamage");
            const Members what = Inside(machine, action, u"m_PawnDamageInfo");
            what.Get<int32_t>(u"m_Reaction") = strength, what.Get<Vector>(u"m_Location") = from, what.Get<uint8_t>(u"m_AttackType") = type;
            return action;
        };
        const auto about = [&](ScriptObject& action) { return Inside(machine, action, u"m_PawnDamageInfo"); };
        const auto tells = [&](ScriptObject& plays_it, uint8_t info, float time = 0.5f) {
            const Members one = more(*in(plays_it, u"AnimSeq"), u"Notifies");
            byte(*(one.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.AnimNotifySHInfo")), u"Info") = info, one.Get<float>(u"Time") = time;
        };
        const auto shows = [&](Victim& v, const char16_t* what, float seconds = 0.1f) { return plays(*v.a.p->body, v.hits, child_of(what), seconds); };
        const auto stops = [&](Victim& v) -> bool& { return yes(*v.state, u"bDamageFinished"); };
        const auto hit = [&](Victim& v, ScriptObject& action) -> ScriptObject& { return ask(*v.a.p, action), action; };
        const Vector kHere{ 0, 0, 42.19f }, kAhead{ 50, 10, 42.19f }, kBehind{ -50, 10, 42.19f }, kRight{ 10, 50, 42.19f }, kLeft{ 10, -50, 42.19f };
        {
            constexpr const char16_t* kStrengths[] = { u" Soft", u" Medium", u" Strong", u" Superstrong", u" Boss1", u" Boss2" };
            for (int32_t strength = -1; strength < 7; strength++)
                for (const auto& [from, type, way] : { std::tuple{ kAhead, 0, u"Hit Front From Left" }, std::tuple{ kAhead, 3, u"Hit Front From Right" }, std::tuple{ kBehind, 2, u"Hit Back From Left" }, std::tuple{ kBehind, 3, u"Hit Back From Right" },
                                                       std::tuple{ kRight, 0, u"Hit Back From Right" }, std::tuple{ kRight, 3, u"Hit Front From Right" }, std::tuple{ kLeft, 4, u"Hit Front From Left" }, std::tuple{ kLeft, 3, u"Hit Back From Left" } })
                {
                    Victim v = victim();
                    ScriptObject& action = hit(v, blow(strength, from, uint8_t(type)));
                    Expect(on_way(*v.a.p->body) == v.state && shows(v, (std::u16string(way) + kStrengths[std::clamp(strength, 0, 5)]).c_str()) && yes(action, u"bHasBeenHandled") && !stops(v), "a blow has its animation, by its strength and where it comes from");
                }
            for (const auto& [reaction, expected] : { std::pair{ 1, u"Hit Front From Left Medium" }, std::pair{ -1, u"Hit Front From Left Strong" }, std::pair{ 0, u"Hit Front From Left Soft" } })
            {
                Victim v = victim();
                ScriptObject& action = blow(2, kAhead);
                about(action).Get<ScriptObject*>(u"m_DamageType") = kind(u"SHGame.SHDamageType"), count(*machine.DefaultObject(kind(u"SHGame.SHDamageType")), u"HitReaction") = reaction;
                hit(v, action);
                if (reaction < 0) // that shows nothing if it is asked for; otherwise the blow decides
                {
                    const bool nothing = !on_way(*v.a.p->body) && status(action) == ActionStatus::Done;
                    in(*v.a.p->body, u"m_ActiveAction") = &action, Persons::EnterDamage(machine, v.a.p->state, *v.state);
                    Expect(nothing, "a kind of damage may show nothing");
                }
                Expect(shows(v, expected), "what a kind of damage says about it goes first");
            }
            Victim turned = victim(), one = victim(), over = victim();
            yaw(*turned.a.p) = 16384, hit(turned, blow(0, kRight));
            hit(one, blow(0, kHere)), hit(over, blow(0, { 0.6f, 0.0f, 43.0f }));
            Expect(shows(turned, u"Hit Front From Left Soft") && shows(one, u"Hit Back From Left Soft") && shows(over, u"Hit Front From Left Soft"), "as they see it; nowhere counts as behind");
        }
        {
            Victim v = victim();
            Person& p = *v.a.p;
            for (const char16_t* flag : { u"bCollideWorld", u"bCollideActors", u"bBlockActors" })
                yes(*p.person, flag) = false;
            for (const char16_t* flag : { u"bRotatePawn", u"bAfterHit", u"bInKnockdown", u"bPawnKilled" })
                yes(*v.state, flag) = true;
            byte(*p.person, u"Physics") = 2, in(*v.state, u"Attacker") = p.info, byte(*p.mesh, u"RootMotionMode") = 0;
            ScriptObject& action = hit(v, blow(1, kAhead));
            Expect(byte(*p.person, u"Physics") == 1 && yes(*p.person, u"bCollideWorld") && yes(*p.person, u"bCollideActors") && yes(*p.person, u"bBlockActors") && byte(*p.mesh, u"RootMotionMode") == 3 && byte(*p.mesh, u"RootMotionRotationMode") == 1 && !yes(*p.mesh, u"bIsLooking") &&
                       !in(*v.state, u"Attacker") && !yes(*v.state, u"bRotatePawn") && !yes(*v.state, u"bAfterHit") && !yes(*v.state, u"bInKnockdown") && !yes(*v.state, u"bPawnKilled") && !yes(*v.state, u"bKnockdownSequence") && in(*v.state, u"DamageTreeNode") == v.hits.node,
                   "they stand on the ground, are in the way, and go where the animation goes");
            Expect(AllForbid(machine, *p.mesh) == 513, "meanwhile they cannot do some things");
            const float rate = real(*v.hits.plays[4], u"Rate");
            StatesHearOfEnd(machine, p.state, *p.mesh, *p.arms, *v.hits.node, *v.hits.plays[4]);
            const bool elsewhere = stops(v);
            StatesHearOfEnd(machine, p.state, *p.mesh, *p.body, *p.stands, *v.hits.plays[4]);
            const bool another = stops(v);
            ends(p, *p.body, v.hits, 5);
            const bool not_seen = stops(v);
            in(*v.state, u"Attacker") = p.info, put(*p.mesh, u"IgnoreBlockingActors", p.info), put(*p.mesh, u"IgnoreBlockingActors", p.person), put(*p.mesh, u"IgnoreBlockingActors", p.info);
            ends(p, *p.body, v.hits, 4);
            const bool done = stops(v) && Persons::DamageForbids(machine, *v.state) == 1;
            SetPawnState(machine, *p.person, 11, true, nullptr), tick(p);
            Expect(rate == 1 && !elsewhere && !another && !not_seen && done && now(p) == p.rest && status(action) == ActionStatus::Done && byte(*p.mesh, u"RootMotionMode") == 2 && byte(*p.mesh, u"RootMotionRotationMode") == 0 && !held(p, 11) &&
                       list(*p.mesh, u"IgnoreBlockingActors").count == 1,
                   "until the animation that shows is over");
        }
        // Blocked, with an animation of its own, or none
        {
            for (const auto& [reaction, expected] : { std::pair{ 0, u"BlockedFull" }, std::pair{ 2, u"BlockedPartial" } })
            {
                Victim v = victim();
                ScriptObject& action = blow(reaction, kBehind);
                about(action).Get<bool>(u"m_Blocked") = true, hit(v, action);
                Expect(shows(v, expected) && !yes(*v.state, u"bKnockdownSequence"), "a blow that is held off, or partly");
            }
            const auto own = [&](const char16_t* called, ScriptObject* set) {
                Victim v = victim();
                ScriptObject& action = blow(1, kAhead);
                about(action).Get<ScriptName>(u"m_Animation") = name(called), about(action).Get<ScriptObject*>(u"m_AnimSet") = set;
                hit(v, action);
                return v;
            };
            Victim usual = own(u"other", nullptr), brought = own(u"plain", &plain_set), missing = own(u"plain", nullptr);
            const auto sequence = [&](Victim& v) { return in(*v.hits.plays[size_t(child_of(u"Custom"))], u"AnimSeq"); };
            Expect(shows(usual, u"Custom", 0.2f) && named(*sequence(usual), u"SequenceName") == name(u"other") && shows(brought, u"Custom", 0.2f) && named(*sequence(brought), u"SequenceName") == name(u"plain") && in(*sequence(brought), u"Outer") == &plain_set && shows(missing, u"Hit Front From Left Medium"),
                   "a blow can bring its own animation");
            Actor bare = able(u"SHGame.AnimStateDamage", u"SHGame.PawnActionDamage"), no_child = able(u"SHGame.AnimStateDamage", u"SHGame.PawnActionDamage");
            named(*bare.body, u"m_Name") = named(*no_child.body, u"m_Name") = name(u"Damage"), grow(*no_child.p, *no_child.p->body, u"Damage", { u"Soft" });
            bool all = true;
            for (Actor* one : { &bare, &no_child })
            {
                ScriptObject& action = blow(1, kAhead);
                ask(*one->p, action);
                all = all && !yes(action, u"bHasBeenHandled") && yes(*one->body, u"bDamageFinished"), tick(*one->p), all = all && now(*one->p) == one->p->rest;
            }
            Victim dies = victim();
            ScriptObject& kills = blow(1, kAhead);
            yes(kills, u"bKill") = true, in(*dies.a.p->body, u"m_ActiveAction") = &kills, Persons::EnterDamage(machine, dies.a.p->state, *dies.state);
            Expect(all && stops(dies) && !in(*dies.state, u"DamageTreeNode"), "without one it is over at once");
        }
        // One of several animations, not the same twice
        {
            Victim v = victim();
            Person& p = *v.a.p;
            ScriptObject &any = node(p, u"Engine.AnimNodeBlendList"), &others = node(p, u"Engine.AnimNodeBlendList"), &empty = animation(p, 1);
            ScriptObject* some[3]{ &animation(p, 1), &animation(p, 1), &animation(p, 1) };
            in(empty, u"AnimSeq") = nullptr, below(any, empty), below(any, *some[0]), below(any, others), below(others, *some[1]), below(others, *some[2]);
            for (ScriptObject* one : { &any, &others })
                for (int i = 0; i < list(*one, u"Children").count; i++)
                    InsertInArray(ElementOf(machine, *one, u"TargetWeight"), list(*one, u"TargetWeight"), i, 1);
            at(*v.hits.node, u"Children", 0).Get<ScriptObject*>(u"Anim") = &any, put(any, u"ParentNodes", v.hits.node);
            at(*v.hits.node, u"SubTreeInfos", 0).Get<float>(u"BlendTime") = 0.35f;
            std::set<int32_t> seen;
            bool differs = true, leads_there = true;
            for (int32_t i = 0, last = -1; i < 40; i++)
            {
                hit(v, blow(0, kAhead));
                const int32_t which = count(*v.state, u"PrevSeqNodeIndex");
                differs = differs && which != last && count(*v.state, u"PrevLinkIndex") == 0, last = which, seen.insert(which);
                const std::vector<ScriptObject*> nodes = Persons::SequencesBelow(machine, *v.hits.node, 0);
                ScriptObject& one = *nodes.at(size_t(which));
                const int32_t to = &one == some[0] ? 1 : 2;
                leads_there = leads_there && &one != &empty && yes(one, u"bPlaying") && count(any, u"ActiveChildIndex") == to && (to == 1 || count(others, u"ActiveChildIndex") == (&one == some[2]));
            }
            Expect(differs && leads_there && seen.size() == 3, "one of several animations, never the same twice in a row");
            for (ScriptObject* one : { some[1], some[2] })
                in(*one, u"AnimSeq") = nullptr;
            hit(v, blow(0, kAhead)), hit(v, blow(0, kAhead));
            const bool only = yes(*some[0], u"bPlaying") && !stops(v);
            in(*some[0], u"AnimSeq") = nullptr, hit(v, blow(0, kAhead));
            const bool none = stops(v);
            named(*some[0], u"AnimSeqName") = name(u"usual"), in(*p.body, u"m_ActiveAction") = &blow(0, kAhead), Persons::EnterDamage(machine, p.state, *v.state);
            Expect(only && none && in(*some[0], u"AnimSeq") && !stops(v), "unless there is no other; one that has only a name gets its animation");
        }
        // A blow slows them down for a moment, and they turn
        {
            for (const int way : { 14, 15, 0 })
            {
                Victim v = victim();
                Person& p = *v.a.p;
                ScriptObject &other = make(u"SHGame.SHPlayerPawn"), &action = blow(0, kLeft);
                vector(other, u"Location") = { 40, 30, 90 }, about(action).Get<ScriptObject*>(u"m_Instigator") = &other, yes(*p.person, u"bAfterHitInDamage") = way != 0;
                real(other, u"AfterHitAnimRate") = 0.2f, real(other, u"AfterHitAnimRateHoldTime") = 0.15f, real(other, u"AfterHitAnimRateRecoveryTime") = 0.25f;
                ScriptObject& shown_one = *v.hits.plays[0];
                if (way)
                    tells(shown_one, uint8_t(way), way == 14 ? 0.0f : 0.5f);
                hit(v, action);
                const Vector to = vector(*v.state, u"RotateDirection");
                Expect(shows(v, u"Hit Front From Left Soft") && real(shown_one, u"Rate") == (way ? 0.2f : 1.0f) && yes(*v.state, u"bRotatePawn") == (way != 0) && yes(*v.state, u"bAfterHit") == (way != 0) && Near(to, way == 14 ? Vector{ 0.8f, 0.6f, 0 } : way == 15 ? Vector{ -0.8f, -0.6f, 0 } : Vector{}),
                       "where the other one is decides, who also says how it slows them down");
                if (!way)
                    continue;
                const float angle = way == 14 ? std::atan2(0.6f, 0.8f) : std::atan2(-0.6f, -0.8f), units = 32768 / 3.14159265f;
                tick(p, 0.05f);
                const float all = std::fabs(angle) * 0.3f / 3.14159265f;
                const bool first = std::fabs(float(int16_t(yaw(p))) - angle * 0.05f / all * units) < 3;
                const float then = real(shown_one, u"Rate");
                tick(p, 0.15f); // 0.05 of it after it has held on
                const float third = real(shown_one, u"Rate");
                const bool turned = !yes(*v.state, u"bRotatePawn") || way == 15;
                tick(p, 0.1f);
                const float fourth = real(shown_one, u"Rate");
                tick(p, 0.15f);
                Expect(first && turned && std::fabs(float(int16_t(yaw(p))) - angle * units) < 3 && !yes(*v.state, u"bRotatePawn"), "half a turn takes them 0.3 seconds");
                Expect(then == 0.2f && Near(third, 0.2f + 0.8f * (0.15f / 0.2f)) && Near(fourth, 1.0f) && real(shown_one, u"Rate") == 1 && !yes(*v.state, u"bAfterHit") && real(*v.state, u"AfterHitAnimRateRecoveryTime") == 0, "the animation gets back to its speed little by little");
            }
        }
        // Knocked down
        const auto knocked = [&](const Vector& from = Vector{ 50, 10, 42.19f }) {
            Victim v = victim();
            for (const char16_t* one : { u"Hit Front From Left Superstrong", u"Hit Back From Left Superstrong" })
                tells(*v.hits.plays[size_t(child_of(one))], 8);
            hit(v, blow(3, from));
            return v;
        };
        for (const bool front : { true, false })
        {
            Victim v = knocked(front ? kAhead : kBehind);
            Person& p = *v.a.p;
            const int32_t child = child_of(front ? u"Hit Front From Left Superstrong" : u"Hit Back From Left Superstrong");
            Expect(plays(*p.body, v.hits, child, 0.1f) && yes(*v.state, u"bKnockdownSequence") && !yes(*v.state, u"bInKnockdown"), "a strong blow throws them down");
            ScriptObject &meanwhile = make(u"SHGame.PawnActionDamage"), &too_early = make(u"SHGame.PawnActionStandUp");
            const bool ignored = ask(p, meanwhile) == ActionStatus::Done && ask(p, too_early) == ActionStatus::Failed && plays(*p.body, v.hits, child, 0.1f);
            yes(*v.state, u"bPawnKilled") = true;
            const bool forbids = AllForbid(machine, *p.mesh) & 16;
            yes(*v.state, u"bPawnKilled") = false, ends(p, *p.body, v.hits, child);
            Expect(ignored && forbids && !(AllForbid(machine, *p.mesh) & 16) && shows(v, front ? u"FinishedFront" : u"FinishedBack", 0.3f) && !stops(v) && held(p, 11) && !yes(*p.person, u"bBlockActors") && yes(*v.state, u"bInKnockdown"), "they lie, and nobody stumbles over them");
            for (int again = 0; again < 2; again++)
            {
                ScriptObject& next = blow(1, kAhead);
                hit(v, next);
                const bool shakes = shows(v, front ? u"HitOnGroundFront" : u"HitOnGroundBack") && yes(next, u"bHasBeenHandled") && in(*p.body, u"m_ActiveAction") == &next;
                ends(p, *p.body, v.hits, child_of(front ? u"HitOnGroundFront" : u"HitOnGroundBack"));
                Expect(shakes && shows(v, front ? u"FinishedFront" : u"FinishedBack", 0.5f) && status(next) == ActionStatus::Done && !stops(v), "who lies can be hit again");
            }
            ScriptObject& up = make(u"SHGame.PawnActionStandUp");
            ask(p, up);
            Expect(shows(v, front ? u"StandUpFront" : u"StandUpBack") && !held(p, 11) && yes(*p.person, u"bBlockActors") && !yes(*v.state, u"bInKnockdown") && status(up) == ActionStatus::Busy, "they stand up when they are told to");
            ends(p, *p.body, v.hits, child_of(front ? u"StandUpFront" : u"StandUpBack")), tick(p);
            Expect(now(p) == p.rest && status(up) == ActionStatus::Done, "and are themselves again");
        }
        {
            Victim player = victim(true), told = victim(), quiet = victim();
            hit(player, blow(3, kAhead));
            Expect(shows(player, u"Hit Front From Left Superstrong") && !yes(*player.state, u"bKnockdownSequence"), "the player is never knocked down");
            hit(quiet, blow(3, kAhead)), ends(*quiet.a.p, *quiet.a.p->body, quiet.hits, child_of(u"Hit Front From Left Superstrong"));
            Expect(stops(quiet) && !held(*quiet.a.p, 11), "an animation that does not say that they lie is only an animation");
            const auto count_them = [&](bool counts, int32_t how, bool by_player) {
                Victim v = knocked();
                ScriptObject &harm = blow(3, kAhead), &by = make(u"SHGame.SHPlayerPawn");
                in(by, u"Controller") = &make(by_player ? u"SHGame.SHPlayerController" : u"Engine.PlayerController"), about(harm).Get<ScriptObject*>(u"m_Instigator") = &by, count(harm, u"m_Status") = how;
                put(*v.a.p->person, u"m_ActiveActions", &make(u"SHGame.PawnActionStand")), put(*v.a.p->person, u"m_ActiveActions", &harm), yes(*v.a.p->person, u"m_CountIntoStatistics") = counts;
                return fails([&] { ends(*v.a.p, *v.a.p->body, v.hits, child_of(u"Hit Front From Left Superstrong")); }, "counting whom");
            };
            Expect(count_them(true, 2, true) && !count_them(false, 2, true) && !count_them(true, 1, true) && !count_them(true, 2, false), "the game counts them, which is not written yet");
        }
        // Where there is no room to lie
        {
            const auto beside = [&](const Vector& where, bool permanent, bool unchecked = false, bool ghost = false) {
                Victim v = victim();
                ScriptObject& block = thing(*v.a.p, u"Engine.Actor", where, 8, 10);
                if (ghost)
                    yes(block, u"bBlockActors") = false;
                yes(*v.state, u"bDoNotCheckKnockdown") = unchecked;
                ScriptObject& action = blow(3, kAhead);
                yes(action, u"bPermanentKnockDown") = permanent, hit(v, action);
                return v;
            };
            for (const Vector& where : { Vector{ 25, 0, 10 }, Vector{ -25, 0, 10 }, Vector{ 0, 25, 10 }, Vector{ 0, -25, 10 } })
            {
                Victim v = beside(where, false);
                Expect(shows(v, u"Hit Front From Left Strong") && !yes(*v.state, u"bKnockdownSequence"), "on uneven ground they stay on their feet");
            }
            Victim unchecked = beside({ 25, 0, 10 }, false, true), away = beside({ 40, 0, 10 }, false);
            Expect(yes(*unchecked.state, u"bKnockdownSequence") && yes(*away.state, u"bKnockdownSequence") && fails([&] { beside({ 25, 0, 10 }, true); }, "a blow after which"), "unless nobody looks, or it is further away; a last blow is not written yet");
        }
        // What else is asked of them
        {
            const auto meanwhile = [&](const char16_t* cls, const std::function<void(ScriptObject&)>& with = {}) {
                Victim v = victim();
                hit(v, blow(0, kAhead));
                ScriptObject& action = make(cls);
                if (with)
                    with(action);
                const bool takes = Persons::DamageTakes(machine, v.a.p->state, *v.state, &action);
                return std::tuple{ takes, status(action), stops(v), in(*v.a.p->mesh, u"LocomotionStyle") };
            };
            const auto breakable = [&](ScriptObject& o) { yes(o, u"m_BreakableByDamage") = true; };
            const auto is = [&](const auto& got, bool takes, ActionStatus how, bool over) { return std::get<0>(got) == takes && std::get<1>(got) == how && std::get<2>(got) == over; };
            const auto style = meanwhile(u"SHGame.PawnActionSetLocomotionStyle", [&](ScriptObject& o) { in(o, u"Style") = kind(u"SHGame.LocomotionStyleStrafe"); });
            Expect(is(meanwhile(u"SHGame.PawnActionStartCloseCombat"), false, ActionStatus::New, true) && is(meanwhile(u"SHGame.PawnActionActionPointUse"), false, ActionStatus::New, true) && is(style, true, ActionStatus::Done, false) && std::get<3>(style) == kind(u"SHGame.LocomotionStyleStrafe") &&
                       is(meanwhile(u"SHGame.PawnActionPushStart"), true, ActionStatus::Failed, false) && is(meanwhile(u"SHGame.PawnActionAttackStandard"), true, ActionStatus::Failed, false) && is(meanwhile(u"SHGame.PawnActionAttackName", breakable), true, ActionStatus::Failed, false) &&
                       is(meanwhile(u"SHGame.PawnActionAttackName"), false, ActionStatus::New, false) && is(meanwhile(u"SHGame.PawnActionStand"), false, ActionStatus::New, false),
                   "a fight ends it, another way of walking is taken over, and nobody strikes meanwhile");
            Victim v = victim();
            ScriptObject &first = hit(v, blow(0, kAhead)), &attack = make(u"SHGame.PawnActionAttackName"), &next = blow(1, kAhead);
            put(*v.a.p->body, u"m_ActionQueue", &make(u"SHGame.PawnActionStand")), put(*v.a.p->body, u"m_ActionQueue", &attack);
            const bool waits = !Persons::DamageTakes(machine, v.a.p->state, *v.state, &next) && in(*v.a.p->body, u"m_ActiveAction") == &first && shows(v, u"Hit Front From Left Soft");
            yes(attack, u"m_BreakableByDamage") = true;
            const bool goes_on = Persons::DamageTakes(machine, v.a.p->state, *v.state, &next) && in(*v.a.p->body, u"m_ActiveAction") == &next && status(first) == ActionStatus::Done && status(next) == ActionStatus::Busy && shows(v, u"Hit Front From Left Medium");
            Expect(waits && goes_on, "the next blow counts at once, unless an attack comes that nothing stops");
        }
        // The arms alone, while the body attacks
        {
            Victim v = victim(false, true);
            Person& p = *v.a.p;
            ScriptObject& action = blow(1, kBehind);
            ScriptObject *const stood = now(p), &attack = make(u"SHGame.AnimStateAttack"), &other = make(u"SHGame.AnimStateDrop");
            const auto tries = [&](ScriptObject* on_the_body) {
                in(*p.body, u"m_ActiveState") = on_the_body ? nullptr : stood, in(*p.body, u"m_TransitionState") = on_the_body;
                return Persons::DamageMayBegin(machine, *v.a.arms);
            };
            const bool idle = tries(nullptr), drops = tries(&other), strikes = tries(&attack);
            yes(attack, u"bAttackFinished") = true;
            Expect(!idle && !drops && strikes && !tries(&attack) && Persons::DamageMayBegin(machine, *v.a.body), "a part of the body shows a blow only in the middle of an attack");
            in(*p.arms, u"m_TransitionState") = v.a.arms, in(*p.arms, u"m_ActiveAction") = &action, byte(*p.mesh, u"RootMotionMode") = 9;
            Persons::EnterDamage(machine, p.state, *v.a.arms);
            Expect(plays(*p.arms, v.hits, child_of(u"Hit Back From Left Medium"), 0.2f) && yes(action, u"bHasBeenHandled") && !stops(v) && byte(*p.mesh, u"RootMotionMode") == 9 && yes(*p.mesh, u"bIsLooking"), "that moves nobody");
            Persons::LeaveDamage(machine, p.state, *v.a.arms);
            Expect(status(action) == ActionStatus::Done && !in(*p.arms, u"m_ActiveAction") && byte(*p.mesh, u"RootMotionMode") == 9 && top(*p.arms).Get<float>(u"TargetWeight") == 0 && Near(top(*p.arms).Get<float>(u"BlendTime"), 0.1f), "and the arms are free afterwards");
        }
        {
            Victim v = victim();
            Person& p = *v.a.p;
            hit(v, blow(0, kAhead));
            Expect(fails([&] { ends(p, *p.body, v.hits, child_of(u"Death")); }, "like a doll") && fails([&] { Persons::DamageTakes(machine, p.state, *v.state, nullptr); }, "is asked to do nothing"), "falling down dead is not written yet");
        }

        // ---- Attacks ----
        static constexpr const char16_t* kStrikes[] = { u"AttackForwardLeftToLeft", u"AttackForwardLeftToRight", u"AttackForwardRightToLeft", u"AttackForwardRightToRight", u"AttackPlus90LeftToLeft", u"AttackPlus90LeftToRight", u"AttackPlus90RightToLeft", u"AttackPlus90RightToRight",
                                                        u"AttackMinus90LeftToLeft", u"AttackMinus90LeftToRight", u"AttackMinus90RightToLeft", u"AttackMinus90RightToRight", u"AttackPlus180LeftToLeft", u"AttackPlus180LeftToRight", u"AttackPlus180RightToLeft", u"AttackPlus180RightToRight",
                                                        u"AttackMinus180LeftToLeft", u"AttackMinus180LeftToRight", u"AttackMinus180RightToLeft", u"AttackMinus180RightToRight", u"AttackFinish", u"AttackThrow", u"AttackSmash" };
        constexpr int32_t kFinish = 20, kThrow = 21, kSmash = 22;
        struct Fighter
        {
            Actor a;
            Branch blows;
            ScriptObject *state = nullptr, *game = nullptr;
        };
        // Their animations last a second, in which the first bone goes 40 ahead, 8 aside and 2 up, and turns by a quarter
        const auto fighter = [&](bool goes = true) {
            Fighter f{ able(u"SHGame.AnimStateAttack", u"SHGame.PawnActionAttackStandard"), {} };
            Person& p = *f.a.p;
            f.state = f.a.body, f.blows = grow(p, *p.body, u"Combat", {});
            std::vector<uint8_t> keys;
            for (const float v : { 0.0f, 0.0f, 0.0f, 40.0f, 8.0f, 2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, std::sqrt(0.5f) }) // after six numbers that nobody needs, the turns
                for (int shift = 24; shift >= 0; shift -= 8)
                    keys.push_back(uint8_t(std::bit_cast<uint32_t>(v) >> shift));
            for (const char16_t* one : kStrikes)
            {
                ScriptObject &plays_it = animation(p, 1), &sequence = *in(plays_it, u"AnimSeq");
                f.blows.plays.push_back(&plays_it), below(*f.blows.node, plays_it, one), real(plays_it, u"AnimEndPct") = 1, more(*f.blows.node, u"SubTreeInfos");
                count(sequence, u"NumFrames") = 2, byte(sequence, u"RotationCompressionFormat") = 1;
                ResizeArray(ElementOf(machine, sequence, u"CompressedTrackOffsets"), list(sequence, u"CompressedTrackOffsets"), 4), ResizeArray(ElementOf(machine, sequence, u"CompressedByteStream"), list(sequence, u"CompressedByteStream"), int32_t(keys.size()));
                const int32_t tracks[]{ 0, 2, 24, 2 };
                std::copy(tracks, tracks + 4, reinterpret_cast<int32_t*>(list(sequence, u"CompressedTrackOffsets").data)), std::copy(keys.begin(), keys.end(), reinterpret_cast<uint8_t*>(list(sequence, u"CompressedByteStream").data));
            }
            named(*f.state, u"m_Name") = name(u"Attack"), count(*f.state, u"PrevAttackLinkIndex") = count(*f.state, u"PrevSeqNodeIndex") = -1, real(*f.state, u"BlendTime") = 0.15f;
            f.game = in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo"), byte(*f.game, u"SHGameDifficulty") = 1;
            for (const auto& [what, value] : { std::pair{ u"MaxAllowedAttackShift", 20.0f }, std::pair{ u"MaxAllowedFinishingAttackShift", 60.0f }, std::pair{ u"AttackAnimRate", 0.8f } })
            {
                ScriptArray& all = list(*p.person, what);
                ResizeArray(ElementOf(machine, *p.person, what), all, 2);
                reinterpret_cast<float*>(all.data)[0] = 1000, reinterpret_cast<float*>(all.data)[1] = value;
            }
            real(*p.person, u"MaxCombatStaminaAnimRate") = 1, real(*p.person, u"MinCombatStaminaAnimRate") = 0.5f, real(*p.person, u"m_CombatStamina") = real(*p.person, u"m_MaximalCombatStamina") = 100, real(*p.person, u"AcceptAttackTimeShift") = 0.1f;
            p.state.strikes.order = { 0, 1, 2 }, yes(*p.mesh, u"bIsLooking") = goes;
            return f;
        };
        const auto strike = [&](const Vector& to, uint8_t type = 1, ScriptObject* target = nullptr) -> ScriptObject& {
            ScriptObject& action = make(u"SHGame.PawnActionAttackStandard");
            byte(action, u"m_Type") = type, vector(action, u"m_TargetPosition") = to, vector(action, u"m_Direction") = to, in(action, u"m_Target") = target, real(action, u"m_AnimSpeedCoef") = real(action, u"m_AnimShiftCoef") = 1;
            return action;
        };
        const auto towards = [](float degrees, float far_away = 100) { return Vector{ far_away * std::cos(degrees * 3.14159265f / 180), far_away * std::sin(degrees * 3.14159265f / 180), 42.19f }; };
        const auto units = [](float degrees) { return degrees * 65536 / 360; };
        const auto turn_of = [&](ScriptObject& o, const char16_t* n) { return float(int16_t(Field<Rotator>(machine, o, n).yaw)); };
        const auto active = [&](Fighter& f) -> ScriptObject*& { return in(*f.a.p->body, u"m_ActiveAction"); };
        const auto child_now = [&](Fighter& f) { return count(*f.blows.node, u"ActiveChildIndex"); };
        const auto node_now = [&](Fighter& f) -> ScriptObject& { return *in(*f.state, u"ActiveSequenceNode"); };
        const auto over = [&](Fighter& f) -> bool& { return yes(*f.state, u"bAttackFinished"); };
        const auto tell_all = [&](Fighter& f, uint8_t info, float time) {
            for (ScriptObject* one : f.blows.plays)
                tells(*one, info, time);
        };
        const auto inform = [&](Fighter& f, bool rate = false) { // what all animations say about their blow
            ScriptObject& info = make(u"SHGame.AnimNotifyAttackInfo");
            vector(info, u"RelativeAttackTargetLocation") = { 30, 0, 0 }, real(info, u"MaximumChargeSpeedRate") = 0.4f, real(info, u"MaximumAfterChargeSpeedRate") = 0.6f, real(info, u"MinAllowedThrowDistance") = 100, yes(info, u"bAllowAttackAnimRateChange") = rate;
            for (ScriptObject* one : f.blows.plays)
                more(*in(*one, u"AnimSeq"), u"Notifies").Get<ScriptObject*>(u"Notify") = &info;
            return &info;
        };
        const auto takes = [&](Fighter& f, ScriptObject& action) { return Persons::AttackTakes(machine, f.a.p->state, *f.state, &action); };
        const auto passes = [&](Fighter& f, float seconds) { Persons::TickAttack(machine, f.a.p->state, *f.state, seconds); };
        const auto leads_on = [&](Fighter& f, float seconds) { Persons::MoveByAttack(machine, f.a.p->state, *f.state, seconds); };
        const auto goes_by = [&](Fighter& f) { return Inside(machine, *f.a.p->mesh, u"RootMotionDelta").Get<Vector>(u"Translation"); };
        const auto comes_to = [&](Fighter& f, float now_at, float before) { real(node_now(f), u"CurrentTime") = now_at, real(node_now(f), u"PreviousTime") = before; };

        // Where the blow goes to decides, and which leg they stand on
        for (const auto& [degrees, first, side, way] : { std::tuple{ 10.0f, 0, 1, Vector{ 1, 0, 0 } }, std::tuple{ -10.0f, 0, 2, Vector{ 1, 0, 0 } }, std::tuple{ 0.0f, 0, 2, Vector{ 1, 0, 0 } }, std::tuple{ 60.0f, 4, 3, Vector{ 0, 1, 0 } }, std::tuple{ -60.0f, 8, 4, Vector{ 0, -1, 0 } }, std::tuple{ 115.0f, 4, 3, Vector{ 0, 1, 0 } },
                                                         std::tuple{ -115.0f, 8, 4, Vector{ 0, -1, 0 } }, std::tuple{ 130.0f, 12, 5, Vector{ -1, 0, 0 } }, std::tuple{ -130.0f, 16, 6, Vector{ -1, 0, 0 } }, std::tuple{ 179.0f, 12, 5, Vector{ -1, 0, 0 } }, std::tuple{ -179.0f, 16, 6, Vector{ -1, 0, 0 } } })
        {
            std::set<int32_t> seen;
            bool right = true;
            for (int again = 0; again < 12; again++)
            {
                Fighter f = fighter();
                Person& p = *f.a.p;
                ScriptObject& action = strike(towards(degrees));
                byte(*p.mesh, u"RootMotionMode") = byte(*p.mesh, u"RootMotionRotationMode") = 9;
                ask(p, action);
                const int32_t child = child_now(f);
                const float expected = units(degrees > 178 ? 178.0f : degrees < -178 ? -178.0f : degrees);
                right = right && on_way(*p.body) == f.state && !over(f) && plays(*p.body, f.blows, child, 0.15f) && &node_now(f) == f.blows.plays[size_t(child)] && yes(*f.state, u"bToLeftLeg") == !(child & 1) && yes(*f.state, u"bFromLeftLeg") &&
                        byte(*f.state, u"AttackAnimDirection") == side && Near(vector(*f.state, u"AttackLocalDirection"), way) && std::fabs(turn_of(*f.state, u"AttackRotation") - expected) < 3 && std::fabs(turn_of(*f.state, u"TargetAttackRotation") - expected) < 3 && turn_of(*f.state, u"PawnStartRotation") == 0 &&
                        status(action) == ActionStatus::Busy && yes(action, u"m_IsBeingProcessed") && count(action, u"m_ChainCounter") == 0 && count(*f.state, u"AttackActionCounter") == 1 && real(node_now(f), u"Rate") == 1 && byte(*p.mesh, u"RootMotionMode") == 2 &&
                        byte(*p.mesh, u"RootMotionRotationMode") == 0 && !yes(*p.mesh, u"bIsLooking") && AllForbid(machine, *p.mesh) == 9 && yaw(p) == 0;
                seen.insert(child);
            }
            Expect(right && seen == std::set<int32_t>{ first, first + 1 }, "a blow has its animation by where it goes to, onto either leg");
        }
        {
            Fighter f = fighter();
            Person& p = *f.a.p;
            for (const char16_t* flag : { u"bNextAttackActionRefused", u"bWeaponLost", u"bAttackReleased", u"bAttackAnimFinished", u"bIsFinishingAttack", u"bIsSmashAttack", u"bAfterHit", u"bAttackUpdatePerformed", u"bAttackBlocked" })
                yes(*f.state, flag) = true;
            in(*f.state, u"NextAttackAction") = &strike({}), count(*f.state, u"AttackActionCounter") = 7, real(*f.state, u"AfterHitAnimRate") = 0.1f, real(*f.state, u"AfterThrowWaitTime") = 3, real(*f.state, u"AccumulatedAttackShift") = 5;
            ask(p, strike(towards(0)));
            bool none = !over(f) && !in(*f.state, u"NextAttackAction") && count(*f.state, u"AttackActionCounter") == 1 && real(*f.state, u"AfterHitAnimRate") == 1 && real(*f.state, u"AfterThrowWaitTime") == 0 && real(*f.state, u"AccumulatedAttackShift") == 0;
            for (const char16_t* flag : { u"bNextAttackActionRefused", u"bWeaponLost", u"bAttackReleased", u"bAttackAnimFinished", u"bIsFinishingAttack", u"bIsSmashAttack", u"bAfterHit", u"bAttackUpdatePerformed", u"bAttackBlocked" })
                none = none && !yes(*f.state, flag);
            Expect(none, "nothing is left of the last attack");
            Fighter shot = fighter(), without = fighter(), failed = fighter(), no_branch = fighter();
            const bool refused = !Persons::AttackMayBegin(machine, strike(towards(0), 0)) && Persons::AttackMayBegin(machine, strike(towards(0), 1)) && Persons::AttackMayBegin(machine, strike(towards(0), 2)) && Persons::AttackMayBegin(machine, make(u"SHGame.PawnActionStand"));
            const auto enters = [&](Fighter& one, ScriptObject* action) { active(one) = action, Persons::EnterAttack(machine, one.a.p->state, *one.state); return over(one) && !in(*one.state, u"ActiveSequenceNode"); };
            ScriptObject &gone = strike(towards(0)), &other = make(u"SHGame.PawnActionStand");
            count(gone, u"m_Status") = 3, named(*no_branch.blows.node, u"NodeName") = name(u"else");
            Expect(refused && enters(shot, &strike(towards(0), 0)) && enters(without, nullptr) && enters(without, &other) && enters(failed, &gone) && enters(no_branch, &strike(towards(0))) && enters(no_branch, &strike(towards(0), 2)), "a shot is no such attack, and without an animation it is over at once");
        }
        // One blow after another
        {
            Fighter f = fighter();
            Person& p = *f.a.p;
            tell_all(f, 4, 0.5f), tell_all(f, 5, 0.7f), tell_all(f, 3, 0.9f);
            ScriptObject &first = strike(towards(0)), &early = strike(towards(0)), &next = strike(towards(0)), &better = strike(towards(60)), &late = strike(towards(0)), &meanwhile = strike(towards(-60));
            ask(p, first);
            real(node_now(f), u"CurrentTime") = 0.45f;
            ScriptObject* const node_before = &node_now(f);
            const bool kept = takes(f, next) && in(*f.state, u"NextAttackAction") == &next && status(next) == ActionStatus::New && takes(f, better) && in(*f.state, u"NextAttackAction") == &better && status(next) == ActionStatus::Failed && &node_now(f) == node_before;
            const bool to_left = yes(*f.state, u"bToLeftLeg");
            yes(*f.state, u"bAttackReleased") = true;
            passes(f, 0.01f);
            const bool waits = active(f) == &first;
            real(node_now(f), u"CurrentTime") = 0.5f, passes(f, 0.01f);
            const bool goes_on = waits && active(f) == &better && status(first) == ActionStatus::Done && status(better) == ActionStatus::Busy && !in(*f.state, u"NextAttackAction") && child_now(f) / 2 == (to_left ? 2 : 3) && count(better, u"m_ChainCounter") == 1 && yes(*f.state, u"bFromLeftLeg") == to_left;
            Expect(kept && goes_on, "the next blow of a chain waits for its moment and begins on the leg where the last one ended");
            real(node_now(f), u"CurrentTime") = 0.6f, count(next, u"m_Status") = 0, in(*f.state, u"NextAttackAction") = &next;
            const bool at_once = takes(f, meanwhile) && active(f) == &meanwhile && status(better) == ActionStatus::Done && child_now(f) / 4 == 2 && !in(*f.state, u"NextAttackAction") && !yes(*f.state, u"bAttackReleased") && count(meanwhile, u"m_ChainCounter") == 2 && status(next) == ActionStatus::Failed;
            real(node_now(f), u"CurrentTime") = 0.7f;
            const bool too_late = takes(f, late) && status(late) == ActionStatus::Failed && active(f) == &meanwhile;
            real(node_now(f), u"CurrentTime") = 0.9f, count(late, u"m_Status") = 0, in(*f.state, u"NextAttackAction") = &next;
            const bool anew = takes(f, late) && active(f) == &late && count(late, u"m_ChainCounter") == 0 && child_now(f) / 2 == 0 && status(next) == ActionStatus::Failed;
            Expect(at_once && too_late && anew, "in that time it begins at once, a little later not at all, and after the end as if nothing had been");
            real(node_now(f), u"CurrentTime") = 0.39f;
            const bool too_early = takes(f, early) && status(early) == ActionStatus::Failed && yes(*f.state, u"bNextAttackActionRefused");
            real(node_now(f), u"CurrentTime") = 0.45f, count(early, u"m_Status") = 0;
            Expect(too_early && takes(f, early) && status(early) == ActionStatus::Failed && !in(*f.state, u"NextAttackAction"), "who asks too early has to wait for the end");
        }
        {
            Fighter f = fighter();
            ask(*f.a.p, strike(towards(0)));
            const auto fails_now = [&](ScriptObject& action) { return takes(f, action) && status(action) == ActionStatus::Failed && !in(*f.state, u"NextAttackAction"); };
            tell_all(f, 4, 0.05f), tell_all(f, 5, 0.7f);
            const bool shot = fails_now(strike(towards(0), 0)), thrown = fails_now(strike(towards(0), 2)), odd = fails_now(make(u"SHGame.PawnActionAttack"));
            yes(*f.state, u"bWeaponLost") = true;
            const bool lost = fails_now(strike(towards(0)));
            yes(*f.state, u"bWeaponLost") = false, yes(*f.state, u"bAttackBlocked") = true;
            const bool blocked = fails_now(strike(towards(0)));
            yes(*f.state, u"bAttackBlocked") = false;
            ScriptObject& fine = strike(towards(0)); // earlier than 0 is 0
            Expect(shot && thrown && odd && lost && blocked && takes(f, fine) && in(*f.state, u"NextAttackAction") == &fine && status(fine) == ActionStatus::New, "a chain is made of blows");
        }
        // How fast
        {
            const auto rate = [&](float stamina, bool allowed, float now_at, float other = 1, int difficulty = 1) {
                Fighter f = fighter();
                inform(f, allowed), tell_all(f, 7, 0.3f), tell_all(f, 4, 0.6f), byte(*f.game, u"SHGameDifficulty") = uint8_t(difficulty), real(*f.a.p->person, u"m_CombatStamina") = stamina;
                ScriptObject& action = strike(towards(0));
                real(action, u"m_AnimSpeedCoef") = other, ask(*f.a.p, action), yes(*f.state, u"bAttackReleased") = true, real(node_now(f), u"CurrentTime") = now_at, passes(f, 0.01f);
                return real(node_now(f), u"Rate");
            };
            Expect(Near(rate(100, false, 0.1f), 1) && Near(rate(50, false, 0.1f), 0.75f) && Near(rate(50, true, 0.1f), 0.6f) && Near(rate(0, false, 0.1f, 2), 1) && Near(rate(50, true, 0.4f), 1) && Near(rate(50, true, 0.4f, 0.5f), 0.5f) && Near(rate(50, true, 0.7f), 0.6f) && Near(rate(50, true, 0.1f, 1, 2), 0.75f),
                   "who is tired is slower, and an easier game has its say, but not while the blow falls");
            Fighter f = fighter();
            real(*f.a.p->person, u"m_MaximalCombatStamina") = 0, ask(*f.a.p, strike(towards(0)));
            const bool never_tired = Near(real(node_now(f), u"Rate"), 1);
            const auto charged = [&](bool informed, float now_at, float after = 0.6f, float most = 0.4f) {
                Fighter one = fighter();
                if (informed)
                    if (ScriptObject* info = inform(one))
                        real(*info, u"MaximumAfterChargeSpeedRate") = after, real(*info, u"MaximumChargeSpeedRate") = most;
                tell_all(one, 6, 0.1f), tell_all(one, 7, 0.4f);
                ScriptObject& action = strike(towards(0));
                ask(*one.a.p, action), real(node_now(one), u"CurrentTime") = now_at, real(action, u"m_PowerAttackCharge") = 9, passes(one, 0.01f);
                return std::pair{ real(action, u"m_PowerAttackCharge"), real(node_now(one), u"Rate") };
            };
            const auto is = [](const std::pair<float, float>& got, float charge, float speed) { return Near(got.first, charge) && Near(got.second, speed); };
            Expect(never_tired && is(charged(true, 0.05f), 0, 1) && is(charged(true, 0.2f), 0.5f, 0.7f) && is(charged(false, 0.2f), 0.5f, 0.55f) && is(charged(true, 0.2f, 1, 3), 0.5f, 1) && is(charged(true, 0.5f, 3), 1, 3) && is(charged(true, 0.5f), 1, 1) && is(charged(false, 0.5f), 1, 1.1f),
                   "while the button is held the blow gathers strength");
            const auto released = [&](bool informed, float now_at, float after) {
                Fighter one = fighter();
                if (informed)
                    real(*inform(one), u"MaximumAfterChargeSpeedRate") = after;
                tell_all(one, 7, 0.4f);
                ScriptObject& let_go = make(u"SHGame.PawnActionAttackReleased");
                ask(*one.a.p, strike(towards(0))), real(node_now(one), u"CurrentTime") = now_at, real(*one.state, u"AfterHitAnimRate") = 0.5f;
                const bool done = takes(one, let_go) && status(let_go) == ActionStatus::Done && yes(*one.state, u"bAttackReleased");
                return done ? real(node_now(one), u"Rate") : -1;
            };
            Expect(Near(released(true, 0.2f, 3), 1) && Near(released(true, 0.2f, 0.5f), 0.5f) && Near(released(true, 0.8f, 3), 1.5f) && Near(released(false, 0.2f, 0), 0.525f), "let go, it falls the faster");
        }
        // Another direction, as long as it has only begun
        {
            const auto changes = [&](float from, float to, const std::function<void(Fighter&)>& with = {}) {
                Fighter f = fighter();
                ScriptObject& action = strike(towards(from));
                ask(*f.a.p, action);
                const int32_t child = child_now(f);
                real(*f.a.p->person, u"MaxTimeToChangeAttack") = 0.2f, real(node_now(f), u"CurrentTime") = 0.1f, yes(*f.state, u"bAttackReleased") = yes(*f.state, u"bAttackAnimFinished") = true, vector(action, u"m_TargetPosition") = towards(to);
                if (with)
                    with(f);
                passes(f, 0.01f);
                const bool changed = child_now(f) != child;
                Expect(!changed || (yes(*f.state, u"bAttackUpdatePerformed") && !yes(*f.state, u"bAttackAnimFinished") && yes(*f.state, u"bToLeftLeg") == !(child_now(f) & 1) && ((child ^ child_now(f)) & 2) == 0 && &node_now(f) == f.blows.plays[size_t(child_now(f))] && std::fabs(turn_of(*f.state, u"AttackRotation") - units(to)) < 3 &&
                                    std::fabs(turn_of(*f.state, u"TargetAttackRotation") - units(to)) < 3 && plays(*f.a.p->body, f.blows, child_now(f), 0.15f)),
                       "the other animation goes on from the same leg");
                return changed ? child_now(f) / 4 : -1;
            };
            Expect(changes(0, 60) == 1 && changes(0, -60) == 2 && changes(0, 130) == 3 && changes(60, -130) == 4 && changes(60, 0) == 0 && changes(10, -10) == -1 && changes(0, 0) == -1 && changes(60, 70) == -1, "whoever they strike at has moved on");
            Expect(changes(0, 60, [&](Fighter& f) { real(node_now(f), u"CurrentTime") = 0.2f; }) == -1 && changes(0, 60, [&](Fighter& f) { yes(*f.state, u"bAttackUpdatePerformed") = true; }) == -1 && changes(0, 60, [&](Fighter& f) { yes(*f.state, u"bIsFinishingAttack") = true; }) == -1 &&
                       changes(0, 60, [&](Fighter& f) { yes(*f.state, u"bIsSmashAttack") = true; }) == -1 && changes(0, 60, [&](Fighter& f) { yaw(*f.a.p) = 60 * 65536 / 360; }) == -1 && changes(0, 60, [&](Fighter& f) { Field<Rotator>(machine, *f.state, u"PawnStartRotation").yaw = 60 * 65536 / 360; }) == -1,
                   "but not later, not twice, and not for every kind");
        }
        // The last blow, and things that break
        {
            const auto last = [&](float far_away, bool wanted, bool lies, const std::function<void(Fighter&, ScriptObject& mode, ScriptObject& action)>& with = {}) {
                Fighter f = fighter();
                Person& p = *f.a.p;
                ScriptObject &enemy = thing(p, u"SHGame.SHPawn", towards(0, far_away), 10, 30), &camera = in(*p.mind, u"PlayerCamera") ? *in(*p.mind, u"PlayerCamera") : *(in(*p.mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera")), &mode = *(in(camera, u"ActiveCameraMode") = &make(u"SHGame.CameraModeCombat"));
                ScriptObject &usual = *machine.DefaultObject(kind(u"SHGame.CameraModeCombat")), &action = strike({}, 1, &enemy);
                yes(usual, u"bEnableFinishAttackFOV") = true, real(usual, u"FinishAttackFOVTimeIn") = 2, real(usual, u"FinishAttackFOVTimeOut") = 4;
                yes(mode, u"bEnableFinishAttackFOV") = false, real(mode, u"FinishAttackFOVTimeIn") = 0.5f, real(mode, u"FinishAttackFOVTimeOut") = 1, real(mode, u"bFinishAttackOn") = 0, vector(mode, u"FinishAttackLocation") = {};
                inform(f), yes(action, u"m_Finishing") = wanted, SetPawnState(machine, enemy, 11, lies, nullptr);
                if (with)
                    with(f, mode, action);
                ask(p, action);
                return std::tuple{ std::move(f), &mode, &action, &enemy };
            };
            const auto finishes = [&](const auto& got) {
                Fighter& f = const_cast<Fighter&>(std::get<0>(got));
                return child_now(f) == kFinish && yes(*f.state, u"bIsFinishingAttack") && yes(*std::get<2>(got), u"m_Finishing") && Near(vector(*f.state, u"AttackLocalDirection"), { 1, 0, 0 }) && !yes(*f.state, u"bToLeftLeg");
            };
            const auto plain = [&](const auto& got) {
                Fighter& f = const_cast<Fighter&>(std::get<0>(got));
                return child_now(f) < 2 && !yes(*f.state, u"bIsFinishingAttack") && !yes(*std::get<2>(got), u"m_Finishing");
            };
            const auto coef = [&](float by) { return [&, by](Fighter&, ScriptObject&, ScriptObject& action) { real(action, u"m_AnimShiftCoef") = by; }; };
            Expect(finishes(last(85, true, false)) && finishes(last(85, false, true)) && plain(last(85, false, false)) && plain(last(95, true, false)) && finishes(last(20, true, false)) && plain(last(65, true, false, coef(0.5f))) && finishes(last(140, true, false, coef(2))) && finishes(last(85, true, false, coef(0))),
                   "somebody who lies, or is to be finished, gets another blow, if they are near enough");
            const auto aside = [&](float far_away) { return last(85, true, false, [&, far_away](Fighter&, ScriptObject&, ScriptObject& action) { vector(*in(action, u"m_Target"), u"Location") = towards(60, far_away); }); };
            auto too_far = aside(95);
            Expect(finishes(aside(85)) && child_now(std::get<0>(too_far)) / 4 == 1, "wherever they lie");
            const auto shown_first = last(85, true, false);
            ScriptObject& mode = *std::get<1>(shown_first);
            const Vector where = vector(*std::get<3>(shown_first), u"Location");
            const bool shows_it = real(mode, u"bFinishAttackOn") == 1 && yes(mode, u"bEnableFinishAttackFOV") && real(mode, u"FinishAttackFOVTimeIn") == 2 && real(mode, u"FinishAttackFOVTimeOut") == 4 && Near(vector(mode, u"FinishAttackLocation"), { where.x, where.y, where.z - 30 });
            Fighter& shows_f = const_cast<Fighter&>(std::get<0>(shown_first));
            real(mode, u"FinishAttackFOVTimeIn") = 0.5f, ends(*shows_f.a.p, *shows_f.a.p->body, shows_f.blows, kFinish);
            const bool goes_back = real(mode, u"bFinishAttackOn") == 0 && Near(real(mode, u"FinishAttackFOVTimeOut"), 3) && over(shows_f);
            Expect(shows_it && goes_back, "the camera looks at it, and goes back as far as it had come");
            Fighter again = fighter();
            const auto running = [&](float on) {
                return last(85, true, false, [&, on](Fighter&, ScriptObject& o, ScriptObject&) { yes(o, u"bEnableFinishAttackFOV") = true, real(o, u"bFinishAttackOn") = on, real(o, u"FinishAttackFOVTimeOut") = 1, real(o, u"FinishAttackFOVTimeIn") = 0.5f; });
            };
            // The blow before is over first, so that the way back is what is known
            const auto on = running(1);
            Expect(real(*std::get<1>(on), u"bFinishAttackOn") == 1 && Near(real(*std::get<1>(on), u"FinishAttackFOVTimeOut"), 3) && Near(real(*std::get<1>(on), u"FinishAttackFOVTimeIn"), 0.5f) && vector(*std::get<1>(on), u"FinishAttackLocation").x == 0, "from there it looks there once more");
            const auto hidden = last(85, true, false, [&](Fighter& f, ScriptObject&, ScriptObject&) { in(*in(*f.a.p->mind, u"PlayerCamera"), u"ActiveCameraMode") = &make(u"SHGame.CameraModeStrafe"); });
            yes(*machine.DefaultObject(kind(u"SHGame.CameraModeCombat")), u"bEnableFinishAttackFOV") = false;
            Expect(finishes(hidden), "with another camera it does not");
            const auto [smasher, unused, on_it, target] = [&] {
                Fighter f = fighter();
                ScriptObject &box = thing(*f.a.p, u"SHGame.SmashableActor", towards(60, 50), 10, 30), &action = strike({}, 1, &box);
                yes(*f.state, u"bIsSmashAttack") = false, ask(*f.a.p, action);
                return std::tuple{ std::move(f), 0, &action, &box };
            }();
            Expect(child_now(const_cast<Fighter&>(smasher)) == kSmash && yes(*smasher.state, u"bIsSmashAttack") && std::fabs(turn_of(*smasher.state, u"AttackRotation") - units(60)) < 3 && Near(vector(*smasher.state, u"AttackLocalDirection"), { 1, 0, 0 }) && status(*on_it) == ActionStatus::Busy, "a thing that breaks has a blow of its own");
        }
        // Throwing
        {
            Fighter f = fighter();
            Person& p = *f.a.p;
            ScriptObject& action = strike({ 0, 100, 0 }, 2);
            yes(*f.blows.plays[size_t(kThrow)], u"bLooping") = true, real(action, u"m_AnimSpeedCoef") = 0.7f, real(*p.person, u"m_CombatStamina") = 0;
            named(*in(*f.blows.plays[size_t(kThrow)], u"AnimSeq"), u"SequenceName") = name(u"plain"), named(*f.blows.plays[size_t(kThrow)], u"AnimSeqName") = name(u"usual"), named(*p.mesh, u"ActualWeaponName") = name(u"Axe");
            vector(*p.person, u"Velocity") = vector(*p.person, u"Acceleration") = { 1, 2, 3 }, ask(p, action);
            const ScriptObject* const before = in(node_now(f), u"AnimSeq");
            Expect(child_now(f) == kThrow && std::fabs(turn_of(*f.state, u"AttackRotation") - 16384) < 3 && std::fabs(turn_of(*f.state, u"TargetAttackRotation") - 16384) < 3 && yes(node_now(f), u"bIgnoreAnimSetsUpdate") && yes(node_now(f), u"bLooping") && Near(real(node_now(f), u"Rate"), 0.35f) && yes(action, u"m_IsBeingProcessed") && !over(f),
                   "what they throw goes to where they are told");
            ScriptObject &bag = *(in(*p.person, u"m_InventoryController") = &make(u"SHGame.Hands")), &lost = make(u"SHGame.PawnActionWeaponChanged");
            more(bag, u"m_AttachPoints").Get<ScriptObject*>(u"m_Item") = &make(u"SHGame.SHInventory");
            const bool taken = takes(f, lost) && status(lost) == ActionStatus::Done && yes(*f.state, u"bWeaponLost") && !over(f);
            passes(f, 0.1f);
            const bool same_speed = Near(real(node_now(f), u"Rate"), 0.35f); // only a blow changes that
            ends(p, *p.body, f.blows, kThrow);
            const bool holds = over(f) && named(*p.mesh, u"ActualWeaponName") == name(u"Axe");
            over(f) = false, at(bag, u"m_AttachPoints", 0).Get<ScriptObject*>(u"m_Item") = nullptr, ends(p, *p.body, f.blows, kThrow);
            const bool empty = !over(f) && Near(real(*f.state, u"AfterThrowWaitTime"), 0.4f) && !(named(*p.mesh, u"ActualWeaponName") == name(u"Axe"));
            passes(f, 0.3f);
            const bool waits = !over(f) && Near(real(*f.state, u"AfterThrowWaitTime"), 0.1f);
            passes(f, 0.11f);
            Expect(taken && same_speed && holds && empty && waits && over(f) && in(node_now(f), u"AnimSeq") == before, "then their hand is empty, and they need a moment");
            tick(p);
            Expect(now(p) == p.rest && status(action) == ActionStatus::Done && !yes(*f.blows.plays[size_t(kThrow)], u"bIgnoreAnimSetsUpdate") && in(*f.blows.plays[size_t(kThrow)], u"AnimSeq") != before && Near(vector(*p.person, u"Velocity"), {}) && Near(vector(*p.person, u"Acceleration"), {}), "before they are themselves again");
            const auto leaves = [&](uint8_t type, bool gone) {
                Fighter one = fighter();
                named(*one.a.p->mesh, u"ActualWeaponName") = name(u"Axe"), ask(*one.a.p, strike(towards(0), type)), yes(*one.state, u"bWeaponLost") = gone, active(one) = &strike(towards(0), type);
                in(*one.state, u"NextAttackAction") = &strike(towards(0));
                Persons::LeaveAttack(machine, one.a.p->state, *one.state);
                return status(*in(*one.state, u"NextAttackAction")) == ActionStatus::Failed && !(named(*one.a.p->mesh, u"ActualWeaponName") == name(u"Axe"));
            };
            Expect(leaves(2, true) && !leaves(2, false) && !leaves(1, true), "the animations of an empty hand also when it ends otherwise");
        }
        // The end of an animation, and before it
        {
            Fighter f = fighter();
            Person& p = *f.a.p;
            ScriptObject &first = strike(towards(0)), &next = strike(towards(0));
            ask(p, first);
            const int32_t child = child_now(f);
            StatesHearOfEnd(machine, p.state, *p.mesh, *p.body, *p.stands, node_now(f)), ends(p, *p.body, f.blows, child ^ 1);
            const bool another = !over(f);
            in(*f.state, u"NextAttackAction") = &next, yes(*f.state, u"bAttackReleased") = true, ends(p, *p.body, f.blows, child);
            const bool goes_on = !over(f) && active(f) == &next && status(first) == ActionStatus::Done && yes(*f.state, u"bAttackReleased") && count(next, u"m_ChainCounter") == 0;
            ends(p, *p.body, f.blows, child_now(f));
            Expect(another && goes_on && over(f), "the end of its animation ends a blow, unless another one waits");
            const auto wants = [&](const Vector& where, bool finished, bool more_to_come) {
                Fighter one = fighter();
                ask(*one.a.p, strike(towards(0))), vector(*one.a.p->person, u"InputMove") = where, yes(*one.state, u"bAttackAnimFinished") = finished, in(*one.state, u"NextAttackAction") = more_to_come ? &strike(towards(0)) : nullptr, tell_all(one, 4, 0.9f);
                byte(*one.a.p->mesh, u"RootMotionMode") = byte(*one.a.p->mesh, u"PreviousRMM") = byte(*one.a.p->mesh, u"RootMotionRotationMode") = 7, passes(one, 0.01f);
                Expect(byte(*one.a.p->mesh, u"RootMotionMode") == 2 && byte(*one.a.p->mesh, u"PreviousRMM") == 2 && byte(*one.a.p->mesh, u"RootMotionRotationMode") == 0, "the animation itself moves nobody");
                return over(one) && !yes(*one.state, u"bAttackAnimFinished");
            };
            Expect(wants({ 0.3f, 0, 0 }, true, false) && wants({ 0, -0.3f, 0 }, true, false) && wants({ 0, 0, 0.3f }, true, false) && !wants({ 0.1f, 0.1f, 0.1f }, true, false) && !wants({ 1, 0, 0 }, false, false) && !wants({ 1, 0, 0 }, true, true), "who wants to go does not wait for the last of it");
            Fighter hits_wall = fighter();
            ScriptObject& action = strike(towards(0));
            ask(*hits_wall.a.p, action), yes(action, u"m_StoppedDueToCollision") = true, passes(hits_wall, 0.01f);
            Expect(over(hits_wall), "a blow against a wall is over");
        }
        // Slower after a hit; thrown back when it is blocked
        {
            Fighter f = fighter();
            Person& p = *f.a.p;
            ask(p, strike(towards(0))), yes(*f.state, u"bAttackReleased") = true;
            real(*p.person, u"AfterHitAnimRate") = 0.2f, real(*p.person, u"AfterHitAnimRateHoldTime") = 0.15f, real(*p.person, u"AfterHitAnimRateRecoveryTime") = 0.25f;
            const auto hits = [&] { ScriptObject& action = make(u"SHGame.PawnActionHit"); return takes(f, action) && status(action) == ActionStatus::Done && yes(*f.state, u"bAfterHit"); };
            const bool not_them = hits();
            yes(*p.person, u"bAfterHitInAttack") = yes(*f.state, u"bIsSmashAttack") = true;
            const bool not_breaking = hits();
            yes(*f.state, u"bIsSmashAttack") = false, yes(*f.state, u"bIsFinishingAttack") = true;
            const bool not_last = hits();
            yes(*f.state, u"bIsFinishingAttack") = false;
            const bool slows = hits();
            std::vector<float> rates;
            for (const float seconds : { 0.05f, 0.15f, 0.1f, 0.15f })
                passes(f, seconds), rates.push_back(real(node_now(f), u"Rate"));
            Expect(!not_them && !not_breaking && !not_last && slows && Near(rates[0], 0.2f) && Near(rates[1], 0.2f + 0.8f * (0.15f / 0.2f)) && Near(rates[2], 1) && rates[3] == 1 && !yes(*f.state, u"bAfterHit") && real(*f.state, u"AfterHitAnimRateRecoveryTime") == 0, "a blow that hits stops for a moment");

            ScriptObject &usual = *machine.DefaultObject(kind(u"SHGame.AnimStateAttack")), &blocked = make(u"SHGame.PawnActionBlocked");
            real(usual, u"BlockPlayForwardTime") = 0.1f, real(usual, u"BlockPlayBackwardTime") = 0.2f, real(*f.state, u"BlockPlayForwardRate") = -0.5f, real(*f.state, u"BlockPlayBackwardRate") = 0.8f;
            const bool taken = takes(f, blocked) && status(blocked) == ActionStatus::Done && yes(*f.state, u"bAttackBlocked");
            rates.clear();
            for (int i = 0; i < 4; i++)
            {
                const bool still = !over(f);
                passes(f, 0.09f), rates.push_back(still ? real(node_now(f), u"Rate") : -9);
            }
            Expect(taken && Near(rates[0], 0.5f) && Near(rates[1], -0.8f) && Near(rates[2], -0.8f) && rates[3] == 1 && over(f) && !yes(node_now(f), u"bPlaying"), "a blow that is blocked bounces off");
        }
        // What else is asked of them
        {
            const auto meanwhile = [&](const char16_t* cls, const std::function<void(Fighter&, ScriptObject&)>& with = {}, uint8_t type = 1) {
                Fighter f = fighter();
                ScriptObject &attack = strike(towards(0), type), &action = make(cls);
                if (type)
                    ask(*f.a.p, attack);
                else
                    active(f) = &attack, over(f) = false;
                if (with)
                    with(f, action);
                const bool taken = takes(f, action);
                return std::tuple{ taken, status(action), over(f), status(attack), in(*f.a.p->mesh, u"WantedLocomotionStyle"), in(*f.state, u"ActiveSequenceNode") ? real(node_now(f), u"Rate") : 0.0f, yes(*f.state, u"bWeaponLost") };
            };
            const auto is = [&](const auto& got, bool taken, ActionStatus how, bool done, ActionStatus attack = ActionStatus::Busy) { return std::get<0>(got) == taken && std::get<1>(got) == how && std::get<2>(got) == done && std::get<3>(got) == attack; };
            bool end = true, refused = true;
            for (const char16_t* one : { u"SHGame.PawnActionStartStun", u"SHGame.PawnActionStartCloseCombat", u"SHGame.PawnActionBlockStart", u"SHGame.PawnActionFall", u"SHGame.PawnActionActionPointUse" })
                end = end && is(meanwhile(one), false, ActionStatus::New, true);
            for (const char16_t* one : { u"SHGame.PawnActionEquip", u"SHGame.PawnActionEquipInstant", u"SHGame.PawnActionUnequip", u"SHGame.PawnActionUnequipInstant", u"SHGame.PawnActionSwapItem", u"SHGame.PawnActionDrop", u"SHGame.PawnActionGadgetUse", u"SHGame.PawnActionSwitchFlashLight" })
                refused = refused && is(meanwhile(one), true, ActionStatus::Failed, false);
            Expect(end && refused && is(meanwhile(u"SHGame.PawnActionStand"), false, ActionStatus::New, false), "some things end it, the hands have no time, and all else waits");
            const auto walks = [&](const char16_t* how) { return [&, how](Fighter&, ScriptObject& o) { in(o, u"Style") = kind(how); }; };
            const auto strafes = meanwhile(u"SHGame.PawnActionSetLocomotionStyle", walks(u"SHGame.LocomotionStyleStrafe")), blocks = meanwhile(u"SHGame.PawnActionSetLocomotionStyle", walks(u"SHGame.LocomotionStyleBlock"));
            Expect(is(strafes, true, ActionStatus::Done, false) && std::get<4>(strafes) == kind(u"SHGame.LocomotionStyleStrafe") && is(blocks, true, ActionStatus::Done, true, ActionStatus::Failed) && std::get<4>(blocks) == kind(u"SHGame.LocomotionStyleBlock") &&
                       is(meanwhile(u"SHGame.PawnActionSetLocomotionStyle", walks(u"SHGame.LocomotionStyleBlock"), 2), true, ActionStatus::Done, false) && is(meanwhile(u"SHGame.PawnActionSetLocomotionStyle", walks(u"SHGame.LocomotionStyleBlock"), 0), true, ActionStatus::Done, false, ActionStatus::New),
                   "to block they stop striking, but not throwing");
            ScriptObject& chain = strike(towards(0));
            const auto changed = meanwhile(u"SHGame.PawnActionWeaponChanged", [&](Fighter& f, ScriptObject&) { in(*f.state, u"NextAttackAction") = &chain; }), other = meanwhile(u"SHGame.PawnActionWeaponChanged", [&](Fighter&, ScriptObject& o) { in(o, u"m_Weapon") = &make(u"SHGame.SHInventory"); }),
                       twice = meanwhile(u"SHGame.PawnActionWeaponChanged", [&](Fighter& f, ScriptObject&) { yes(*f.state, u"bWeaponLost") = true; });
            Expect(is(changed, false, ActionStatus::New, false) && status(chain) == ActionStatus::Failed && Near(std::get<5>(changed), 1.3f) && std::get<6>(changed) && is(other, false, ActionStatus::New, false) && std::get<5>(other) == 1 && std::get<6>(other) && std::get<5>(twice) == 1, "when the weapon breaks, the rest goes faster");
        }
        // Hit while they strike
        {
            const auto swings = [&](Fighter& f, std::initializer_list<std::pair<uint8_t, float>> all) {
                for (const auto& [id, time] : all)
                {
                    const Members one = more(*in(node_now(f), u"AnimSeq"), u"Notifies");
                    byte(*(one.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.SHInventoryAnimNotify")), u"m_ID") = id, one.Get<float>(u"Time") = time;
                }
            };
            const auto goes_on = [&](std::initializer_list<std::pair<uint8_t, float>> all, float now_at) {
                Fighter f = fighter();
                ScriptObject &attack = strike(towards(0)), &harm = make(u"SHGame.PawnActionDamage");
                ask(*f.a.p, attack), swings(f, all), real(node_now(f), u"CurrentTime") = now_at;
                const bool taken = takes(f, harm);
                Expect(taken ? status(harm) == ActionStatus::Done && !over(f) && status(attack) == ActionStatus::Busy : status(harm) == ActionStatus::New && over(f) && status(attack) == ActionStatus::Failed, "either the blow counts or it does not");
                return taken;
            };
            bool all = !goes_on({}, 0.5f);
            for (const uint8_t begins : { uint8_t(15), uint8_t(16), uint8_t(19), uint8_t(20) })
                for (const uint8_t done : { uint8_t(17), uint8_t(21) })
                    all = all && !goes_on({ { begins, 0.3f }, { done, 0.6f } }, 0.29f) && goes_on({ { 6, 0.0f }, { begins, 0.3f }, { done, 0.6f } }, 0.3f) && goes_on({ { begins, 0.3f }, { done, 0.6f } }, 0.6f) && !goes_on({ { begins, 0.3f }, { done, 0.6f } }, 0.61f) && goes_on({ { begins, 0.3f }, { done, 0.4f }, { done, 0.7f } }, 0.61f);
            Expect(all && goes_on({ { 15, 0.3f } }, 0.9f) && !goes_on({ { 17, 0.6f } }, 0.5f) && goes_on({ { 17, 0.1f }, { 15, 0.3f } }, 0.9f), "who is hit while their weapon falls strikes on");
            // Both at once
            const auto both = [&](const std::function<void(Fighter& other, ScriptObject& theirs)>& with) {
                Fighter f = fighter(), other = fighter();
                ScriptObject &harm = make(u"SHGame.PawnActionDamage"), &theirs = make(u"SHGame.PawnActionDamage");
                about(harm).Get<ScriptObject*>(u"m_Instigator") = other.a.p->person, about(theirs).Get<ScriptObject*>(u"m_Instigator") = f.a.p->person, ask(*f.a.p, strike(towards(0)));
                with(other, theirs);
                return takes(f, harm);
            };
            Expect(both([&](Fighter& o, ScriptObject& theirs) { active(o) = &theirs; }) && both([&](Fighter& o, ScriptObject& theirs) { put(*o.a.p->arms, u"m_ActionQueue", &make(u"SHGame.PawnActionStand")), put(*o.a.p->arms, u"m_ActionQueue", &theirs); }) && !both([&](Fighter&, ScriptObject&) {}) &&
                       !both([&](Fighter& o, ScriptObject& theirs) { active(o) = &theirs, count(theirs, u"m_Status") = 3; }) && !both([&](Fighter& o, ScriptObject& theirs) { active(o) = &theirs, about(theirs).Get<ScriptObject*>(u"m_Instigator") = o.a.p->person; }),
                   "two who hit each other both strike on");
        }
        // Where an attack takes the person
        {
            const auto turned = [](const Vector& v, float degrees) { const float a = degrees * 3.14159265f / 180; return Vector{ v.x * std::cos(a) - v.y * std::sin(a), v.x * std::sin(a) + v.y * std::cos(a), v.z }; };
            for (const auto& [degrees, own] : { std::pair{ 0.0f, 0.0f }, std::pair{ 20.0f, 0.0f }, std::pair{ 90.0f, 90.0f }, std::pair{ 60.0f, 90.0f }, std::pair{ -60.0f, -90.0f }, std::pair{ 130.0f, 180.0f }, std::pair{ -130.0f, 180.0f } })
            {
                Fighter f = fighter();
                Person& p = *f.a.p;
                ask(p, strike(towards(degrees))), comes_to(f, 0.5f, 0.4f), tell_all(f, 1, 0.25f), tell_all(f, 2, 0.75f);
                byte(*p.mesh, u"RootMotionRotationMode") = 9, Inside(machine, *p.mesh, u"RootMotionDelta").Get<Quaternion>(u"Rotation") = { 1, 1, 1, 1 };
                leads_on(f, 0.05f);
                const Quaternion q = Inside(machine, *p.mesh, u"RootMotionDelta").Get<Quaternion>(u"Rotation");
                Expect(Near(goes_by(f), turned({ 4, 0.8f, 0.2f }, degrees - own), 0.01f) && std::fabs(float(int16_t(yaw(p))) - units(degrees) / 2) < 30 && byte(*p.mesh, u"RootMotionMode") == 3 && byte(*p.mesh, u"PreviousRMM") == 3 && byte(*p.mesh, u"RootMotionRotationMode") == 0 && q.x == 0 && q.y == 0 && q.z == 0 && q.w == 1,
                       "the animation takes them along the blow, and turns them as it turns itself");
            }
            // How they follow the other one
            const auto follows = [&](float from, float to, float seconds, float now_at = 0.9f, float before = 0.85f, uint8_t type = 1, const std::function<void(Fighter&)>& with = {}) {
                Fighter f = fighter();
                ScriptObject& action = strike(towards(from), type);
                ask(*f.a.p, action), comes_to(f, now_at, before), tell_all(f, 1, 0.25f), tell_all(f, 2, 0.75f), real(*f.state, u"TargetFollowRotationRate") = 100, vector(action, u"m_TargetPosition") = vector(action, u"m_Direction") = towards(to);
                if (with)
                    with(f);
                leads_on(f, seconds);
                return std::tuple{ turn_of(*f.state, u"AttackRotation") / units(1), turn_of(*f.state, u"TargetAttackRotation") / units(1), int(byte(*f.state, u"AttackAnimDirection")), float(int16_t(yaw(*f.a.p))) / units(1) };
            };
            const auto are = [](const auto& got, float turn, float target, int side, float body) { return Near(std::get<0>(got), turn, 0.1f) && Near(std::get<1>(got), target, 0.1f) && std::get<2>(got) == side && Near(std::get<3>(got), body, 0.1f); };
            Expect(are(follows(10, 30, 0.1f), 20, 30, 1, 10) && are(follows(10, 30, 0.2f), 30, 30, 1, 20) && are(follows(10, 30, 0.5f), 30, 30, 1, 30) && are(follows(10, -30, 0.1f), -10, -30, 2, -10) && are(follows(30, 60, 0.2f), 60, 60, 3, 20) && are(follows(-30, -60, 0.2f), -30, -30, 2, -20) &&
                       are(follows(30, 130, 0.2f), 130, 130, 5, 20) && are(follows(60, -60, 0.2f), 60, 60, 3, -20) && are(follows(-60, -70, 0.2f), -60, -60, 4, -20),
                   "a blow can turn a little further, on the same side");
            Expect(are(follows(30, -60, 0.1f, 0.9f, 0.85f, 2), -15, -60, 2, 0) && are(follows(10, 30, 0.1f, 0.2f, 0.1f), 20, 30, 1, 0) && are(follows(10, 30, 0.1f, 0.9f, 0.85f, 1, [&](Fighter& f) { yes(*f.state, u"bIsFinishingAttack") = true; }), 20, 30, 1, 0) &&
                       are(follows(10, 30, 0.1f, 0.9f, 0.85f, 1, [&](Fighter& f) { yes(*f.state, u"bIsSmashAttack") = true; }), 20, 30, 1, 0) && are(follows(10, 30, 0.1f, 0.9f, 0.85f, 1, [&](Fighter& f) { real(*f.state, u"TargetFollowRotationRate") = 0; }), 20, 30, 1, 0) &&
                       are(follows(10, 30, 0.1f, 0.9f, 0.85f, 1, [&](Fighter& f) { vector(*active(f), u"m_TargetPosition") = { 0, 0, 90 }; }), 10, 10, 1, 1.0f * 10),
                   "what is thrown goes anywhere; the body follows only a usual blow, after its own turn");
            Fighter blocked = fighter(), still = fighter(), raw = fighter(), other = fighter();
            for (Fighter* f : { &blocked, &still, &raw, &other })
                ask(*f->a.p, strike(towards(0))), comes_to(*f, 0.5f, 0.4f), Inside(machine, *f->a.p->mesh, u"RootMotionDelta").Get<Vector>(u"Translation") = { 7, 7, 7 }, byte(*f->a.p->mesh, u"RootMotionMode") = 0;
            yes(*blocked.state, u"bAttackBlocked") = true, in(node_now(still), u"AnimSeq") = nullptr, yes(*raw.a.p->mesh, u"bUseRawData") = true, active(other) = &make(u"SHGame.PawnActionStand");
            StatesMove(machine, blocked.a.p->state, *blocked.a.p->mesh, 0.1f), leads_on(still, 0.1f), leads_on(other, 0.1f);
            Expect(goes_by(blocked).x == 7 && byte(*blocked.a.p->mesh, u"RootMotionMode") == 3 && goes_by(still).x == 7 && byte(*still.a.p->mesh, u"RootMotionMode") == 0 && goes_by(other).x == 7 && byte(*other.a.p->mesh, u"RootMotionMode") == 3 && fails([&] { leads_on(raw, 0.1f); }, "is not compressed"), "nowhere, if it is blocked");
            // Nearer to the other one
            const auto nears = [&](float far_away, float seconds, const std::function<void(Fighter&, ScriptObject&)>& with = {}, float now_at = 0.5f, float before = 0.4f) {
                Fighter f = fighter();
                ScriptObject &enemy = thing(*f.a.p, u"SHGame.SHPawn", towards(0, far_away), 10, 30), &action = strike({}, 1, &enemy);
                inform(f), tell_all(f, 10, 0.4f), tell_all(f, 11, 0.7f), ask(*f.a.p, action), comes_to(f, now_at, before), real(action, u"m_WpnReachDiff") = 5;
                if (with)
                    with(f, action);
                leads_on(f, seconds);
                return std::pair{ goes_by(f).x - (now_at - before) * 40, real(*f.state, u"AccumulatedAttackShift") };
            };
            const auto by = [](const std::pair<float, float>& got, float shift, float sum) { return Near(got.first, shift, 0.02f) && Near(got.second, sum, 0.02f); };
            const auto sum = [&](float so_far) { return [&, so_far](Fighter& f, ScriptObject&) { real(*f.state, u"AccumulatedAttackShift") = so_far; }; };
            Expect(by(nears(25, 0.05f), 2.5f, 2.5f) && by(nears(100, 0.05f), 5, 5) && by(nears(100, 0.5f), 20, 20) && by(nears(100, 0.05f, sum(18)), 2, 20) && by(nears(11, 0.05f), -1, -1) && by(nears(5, 0.4f), -4, -10) && by(nears(100, 0.05f, [&](Fighter&, ScriptObject& o) { real(o, u"m_AnimShiftCoef") = 0.5f; }), 2.5f, 2.5f) &&
                       by(nears(100, 0.05f, [&](Fighter&, ScriptObject& o) { real(o, u"m_AnimShiftCoef") = 0; }), 5, 5),
                   "they come as near as the blow needs, but not further than allowed and never backwards");
            Expect(by(nears(100, 0.05f, [&](Fighter& f, ScriptObject&) { yes(*f.state, u"bIsFinishingAttack") = true; }), 15, 15) && by(nears(5, 0.4f, [&](Fighter& f, ScriptObject&) { yes(*f.state, u"bIsFinishingAttack") = true; }), -10, -10) &&
                       by(nears(100, 0.05f, [&](Fighter& f, ScriptObject&) { yes(*f.state, u"bIsSmashAttack") = true; }), 21.25f, 0) && by(nears(100, 0.05f, {}, 0.39f, 0.35f), 0, 0) && by(nears(100, 0.05f, {}, 0.8f, 0.71f), 0, 0) && by(nears(100, 0.05f, {}, 0.8f, 0.7f), 20, 20) &&
                       by(nears(100, 0.05f, [&](Fighter& f, ScriptObject&) { byte(*f.game, u"SHGameDifficulty") = 2; }), 0, 0),
                   "nearer for the last blow, all the way to a thing that breaks, and only at its time");
            {
                Fighter f = fighter();
                ScriptObject &enemy = thing(*f.a.p, u"SHGame.SHPawn", towards(90, 41), 10, 30), &action = strike({}, 1, &enemy);
                vector(*inform(f), u"RelativeAttackTargetLocation") = { 12, 30, 0 }, tell_all(f, 10, 0.4f), tell_all(f, 11, 0.7f), ask(*f.a.p, action), comes_to(f, 0.5f, 0.4f), real(action, u"m_WpnReachDiff") = 5;
                leads_on(f, 0.05f);
                Expect(Near(goes_by(f), { 4, 3.3f, 0.2f }, 0.03f) && Near(real(*f.state, u"AccumulatedAttackShift"), 2.5f, 0.02f), "also to their right");
            }
            // Away from a wall
            const auto wall = [&](bool stands, float now_at, float before, const std::function<void(Fighter&)>& with = {}) {
                Fighter f = fighter();
                if (stands)
                    thing(*f.a.p, u"Engine.Actor", { 120, 0, 42 }, 50, 60);
                ask(*f.a.p, strike({ 100, 0, 0 }, 2)), comes_to(f, now_at, before);
                const Members one = more(*in(node_now(f), u"AnimSeq"), u"Notifies"), leaves = more(*in(node_now(f), u"AnimSeq"), u"Notifies");
                byte(*(one.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.SHInventoryAnimNotify")), u"m_ID") = 5, byte(*(leaves.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.SHInventoryAnimNotify")), u"m_ID") = 6, leaves.Get<float>(u"Time") = 0.8f;
                if (with)
                    with(f);
                leads_on(f, 0.05f);
                return goes_by(f).x - (now_at - before) * 40;
            };
            Expect(Near(wall(true, 0.5f, 0.4f), -80 * 0.625f, 1.5f) && Near(wall(false, 0.5f, 0.4f), 0) && Near(wall(true, 0.9f, 0.8f), 0) && Near(wall(true, 0.9f, 0.7f), -80, 1.5f) && Near(wall(true, 0.5f, 0.3f, [&](Fighter& f) { real(node_now(f), u"Rate") = 2; }), -80, 1.5f) && Near(wall(true, 0.2f, 0.1f, [&](Fighter& f) { real(*in(node_now(f), u"AnimSeq"), u"RateScale") = 2; }), -40, 1.5f) &&
                       Near(wall(true, 0.5f, 0.4f, [&](Fighter& f) { inform(f); }), -30 * 0.625f, 1.5f) && Near(wall(true, 0.5f, 0.4f, [&](Fighter& f) { real(*inform(f), u"MinAllowedThrowDistance") = 40; }), 0) && Near(wall(true, 0.5f, 0.4f, [&](Fighter& f) { yaw(*f.a.p) = 32768; }), 0),
                   "to throw something they step back from a wall");
            {
                Fighter f = fighter();
                thing(*f.a.p, u"Engine.Actor", { 0, 120, 42 }, 50, 60), yaw(*f.a.p) = 16384;
                ask(*f.a.p, strike({ 0, 100, 0 }, 2)), comes_to(f, 0.5f, 0.4f);
                const Members one = more(*in(node_now(f), u"AnimSeq"), u"Notifies");
                byte(*(one.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.SHInventoryAnimNotify")), u"m_ID") = 6, one.Get<float>(u"Time") = 0.8f;
                leads_on(f, 0.05f);
                Expect(Near(goes_by(f).y, 4 - 80 * 0.625f, 1.5f) && Near(goes_by(f).x, -0.8f, 0.1f), "on whatever side it is");
            }
        }
        // The order in which blows are chosen
        {
            Fighter f = fighter();
            Person& p = *f.a.p;
            ScriptObject &any = node(p, u"Engine.AnimNodeBlendList"), *some[3]{ &animation(p, 1), &animation(p, 1), &animation(p, 1) };
            for (ScriptObject* one : some)
                below(any, *one), InsertInArray(ElementOf(machine, any, u"TargetWeight"), list(any, u"TargetWeight"), 0, 1);
            at(*f.blows.node, u"Children", kThrow).Get<ScriptObject*>(u"Anim") = &any, put(any, u"ParentNodes", f.blows.node);
            const auto begins = [&](int32_t avoid) { active(f) = &strike(towards(0), 2), count(*f.state, u"PrevSeqNodeIndex") = avoid, Persons::EnterAttack(machine, p.state, *f.state); return count(*f.state, u"PrevSeqNodeIndex"); };
            p.state.strikes.order = { 5, 1, 3, 2 }, p.state.strikes.now = 0, count(*f.state, u"PrevAttackLinkIndex") = kThrow;
            const std::vector<int32_t> got{ begins(-1), begins(-1), begins(-1), begins(-1), begins(2) };
            Expect(got == std::vector<int32_t>{ 2, 1, 0, 2, 0 } && p.state.strikes.now == 1, "one number after the other, but not the same animation twice");
            p.state.strikes = {}, begins(-1);
            const std::vector<int32_t>& order = p.state.strikes.order;
            bool good = order.size() == 30 && p.state.strikes.now == 1;
            for (size_t i = 0; i < order.size(); i++)
                good = good && order[i] >= 0 && order[i] < 10 && (!i || order[i] != order[i - 1]);
            Expect(good && std::set<int32_t>(order.begin(), order.end()).size() > 5, "30 numbers are thought up for that, no two alike in a row");
        }
        Expect(fails([&] { Fighter f = fighter(); Persons::AttackTakes(machine, f.a.p->state, *f.state, nullptr); }, "asked to do nothing"), "nothing is no action");

        // Stunned
        const auto stunned = [&](uint8_t how, bool drops, Branch& falls) {
            Actor a = able(u"SHGame.AnimStateStun", u"SHGame.PawnActionStartStun");
            Person& p = *a.p;
            falls = grow(p, *p.body, u"Stun", { u"OnKneeStunStart", u"OnKneeStunLoop", u"OnKneeStunStop", u"DeafennedStunStart", u"DeafennedStunLoop", u"DeafennedStunStop" });
            named(*p.mesh, u"ActualWeaponName") = name(u"Axe"), real(*a.body, u"MinLoopRate") = 0.5f, real(*a.body, u"MaxLoopRate") = 2.5f, yes(*p.mesh, u"bIsLooking") = true;
            ScriptObject& action = make(u"SHGame.PawnActionStartStun");
            byte(action, u"m_StunType") = how, yes(action, u"bWeaponDropped") = drops, byte(*p.mesh, u"RootMotionMode") = 0;
            ask(p, action);
            return a;
        };
        for (const uint8_t how : { uint8_t(0), uint8_t(1) })
        {
            Branch falls;
            Actor a = stunned(how, how == 1, falls);
            Person& p = *a.p;
            const int32_t first = how ? 0 : 3;
            ScriptObject &stun = *a.body, &began = *in(*p.body, u"m_ActiveAction");
            Expect(on_way(*p.body) == &stun && plays(*p.body, falls, first, 0.1f) && in(stun, u"StunTreeNode") == falls.node && count(stun, u"StunLinkIdx") == first && held(p, 7) && byte(*p.mesh, u"RootMotionMode") == 3 && byte(*p.mesh, u"RootMotionRotationMode") == 1 && !yes(*p.mesh, u"bIsLooking"), "somebody is stunned");
            Expect(named(*p.mesh, u"ActualWeaponName") == name(how ? u"" : u"Axe"), "and may lose what they hold");
            ends(p, *p.body, falls, first + 1);
            const bool other = count(stun, u"StunLinkIdx") == first;
            ends(p, *p.body, falls, first);
            Expect(other && count(stun, u"StunLinkIdx") == first + 1 && plays(*p.body, falls, first + 1, 0.1f) && real(*falls.plays[first + 1], u"Rate") == 0.5f && status(began) == ActionStatus::Done && on_way(*p.body) == &stun, "that lasts");
            ScriptObject& progress = make(u"SHGame.PawnActionSetProgress");
            const auto speed = [&](float part) { return real(progress, u"m_Progress") = part, ask(p, progress) == ActionStatus::Done ? real(*falls.plays[first + 1], u"Rate") : -1; };
            Expect(speed(0.25f) == 1 && speed(-1) == 0.5f && speed(3) == 2.5f && real(*falls.plays[first], u"Rate") == 1, "the nearer they are to get free, the faster");
            Expect(ask(p, make(u"SHGame.PawnActionStartStun")) == ActionStatus::Done && ask(p, make(u"SHGame.PawnActionDamage")) == ActionStatus::Done && ask(p, change(&thing_called(u"Pipe"))) == ActionStatus::Done && named(*p.mesh, u"ActualWeaponName") == name(u"Pipe") && on_way(*p.body) == &stun, "other blows change nothing, another weapon is only shown");
            ScriptObject& stop = make(u"SHGame.PawnActionStopStun");
            count(began, u"m_Status") = 2;
            Expect(ask(p, stop) == ActionStatus::Busy && plays(*p.body, falls, first + 2, 0.1f) && in(*p.body, u"m_ActiveAction") == &stop && status(began) == ActionStatus::Done && !yes(stun, u"bStunTerminated"), "they get up");
            ends(p, *p.body, falls, first + 2);
            const bool over = yes(stun, u"bStunTerminated");
            tick(p);
            Expect(over && now(p) == p.rest && status(stop) == ActionStatus::Done && !held(p, 7) && byte(*p.mesh, u"RootMotionMode") == 2 && byte(*p.mesh, u"RootMotionRotationMode") == 0, "and are free");
        }
        {
            Branch falls;
            Actor a = stunned(0, false, falls);
            leads(*a.p->rest, u"SHGame.PawnActionStartCloseCombat", *a.p->move), ask(*a.p, make(u"SHGame.PawnActionStartCloseCombat"));
            Actor without = able(u"SHGame.AnimStateStun", u"SHGame.PawnActionStartStun");
            ask(*without.p, make(u"SHGame.PawnActionStartStun"));
            Expect(now(*a.p) == a.p->move && now(*without.p) == without.p->rest, "a fight ends it; and nobody is stunned without animations");
        }

        // Gestures
        const auto gesture = [&](bool whole, const char16_t* what = u"usual") -> ScriptObject& {
            ScriptObject& action = make(u"SHGame.PawnActionGesture");
            yes(action, u"bFullBodyAnim") = whole, named(action, u"m_Animation") = name(what), put(action, u"m_AnimSets", &axe_set);
            return action;
        };
        const auto three = [&](ScriptObject& o, const char16_t* n) { return std::array{ (&byte(o, n))[0], (&byte(o, n))[1], (&byte(o, n))[2] }; };
        const auto info = [&](const Branch& b, int32_t i, const char16_t* n) -> bool& { return at(*b.node, u"SubTreeInfos", i).Get<bool>(n); };
        for (const bool whole : { true, false })
        {
            Actor a = able(u"SHGame.AnimStateGesture", u"SHGame.PawnActionGesture", true, true);
            Person& p = *a.p;
            const Branch body = grow(p, *p.body, u"Gesture", { u"GestureEx", u"Gesture" }), arms = grow(p, *p.arms, u"Gesture", { u"GestureEx", u"Gesture" }), &moves = whole ? body : arms;
            ScriptObject &stage = whole ? *p.body : *p.arms, &state = whole ? *a.body : *a.arms, &action = gesture(whole), &second = gesture(whole);
            for (int i = 0; i < 2; i++)
                info(moves, i, u"bClearSeqWhenNotUsed") = info(moves, i, u"bAdditiveBlend") = true;
            byte(*p.mesh, u"RootMotionMode") = 0, yes(*p.mesh, u"bIsLooking") = true, byte(*moves.plays[1], u"CachedNumDesiredBones") = 5;
            const ActionStatus asked = ask(p, action);
            ScriptObject* const from = reinterpret_cast<ScriptObject**>(list(axe_set, u"Sequences").data)[0];
            Expect(on_way(stage) == &state && !on_way(whole ? *p.arms : *p.body) && plays(stage, moves, 1, 0.2f) && in(*moves.plays[1], u"AnimSeq") == from && sets(*p.mesh).size() == 3 && !info(moves, 1, u"bClearSeqWhenNotUsed") && info(moves, 0, u"bClearSeqWhenNotUsed") && !info(moves, 1, u"bAdditiveBlend"), "a gesture of the whole body or of the arms");
            const uint8_t root = whole ? 2 : 0;
            Expect(asked == (whole ? ActionStatus::Busy : ActionStatus::Done) && byte(*p.mesh, u"RootMotionMode") == (whole ? 3 : 0) && three(*moves.plays[1], u"RootBoneOption") == std::array{ root, root, root } && three(*moves.plays[1], u"RootRotationOption") == std::array{ root, root, root } && !yes(*p.mesh, u"bIsLooking") && (AllForbid(machine, *p.mesh) & 2048),
                   "only the whole body moves the person");
            yes(*from, u"bIsAdditive") = true;
            const ActionStatus next = ask(p, second);
            Expect(next == asked && status(action) == ActionStatus::Done && on_way(stage) == &state && plays(stage, moves, 0, 0.2f) && in(*moves.plays[0], u"AnimSeq") == from && info(moves, 0, u"bAdditiveBlend"), "one gesture after another");
            yes(*from, u"bIsAdditive") = false;
            StatesHearOfEnd(machine, p.state, *p.mesh, stage, *p.stands, *moves.plays[0]);
            const bool other = yes(state, u"bTransitionFinished");
            yes(second, u"bDoNotFinish") = true, ends(p, stage, moves, 0);
            const bool stays = !yes(state, u"bTransitionFinished") && status(second) == ActionStatus::Done;
            yes(second, u"bDoNotFinish") = false, ends(p, stage, moves, 0);
            Expect(!other && stays && yes(state, u"bTransitionFinished") && (AllForbid(machine, *p.mesh) & 2048) == 0, "some stay as they are, others are over with their animation");
            at(*moves.node, u"Children", 0).Get<float>(u"Weight") = 0.5f, at(*moves.node, u"Children", 1).Get<float>(u"Weight") = 0, count(second, u"m_Status") = 2, tick(p);
            Expect(!on_way(stage) && status(second) == ActionStatus::Done && (whole || Near(top(stage).Get<float>(u"BlendTime"), 0.2f)) && info(moves, 0, u"bClearSeqWhenNotUsed") && in(*moves.plays[0], u"AnimSeq") && !in(*moves.plays[1], u"AnimSeq") && !p.state.brought.contains(&state) && yes(*p.mesh, u"bIsLooking") && byte(*p.mesh, u"RootMotionMode") == (whole ? 2 : 0) &&
                       (whole || top(stage).Get<float>(u"TargetWeight") == 0),
                   "then nothing keeps those animations");
        }
        {
            Actor a = able(u"SHGame.AnimStateGesture", u"SHGame.PawnActionGesture");
            grow(*a.p, *a.p->body, u"Gesture", { u"Gesture" });
            ask(*a.p, gesture(false));
            const bool not_for_it = now(*a.p) == a.p->stand;
            ask(*a.p, gesture(true, u"nothing like that"));
            Expect(not_for_it && now(*a.p) == a.p->rest, "the body does not make the gestures of the arms, and none without an animation");
        }

        // Hiding
        const auto hiding = [&](bool ground, Branch& hides) {
            Actor a = able(u"SHGame.AnimStateHide", u"SHGame.PawnActionHidespotEnter");
            Person& p = *a.p;
            hides = grow(p, *p.body, u"Hide", { u"Idle", u"Enter", u"Leave", u"PullOut" });
            for (int i = 0; i < 4; i++)
                info(hides, i, u"bClearSeqWhenNotUsed") = true;
            ScriptObject& action = make(u"SHGame.PawnActionHidespotEnter");
            vector(action, u"m_StartPos") = { 100, 50, 20 }, vector(action, u"m_StartDir") = { 0, 1, 0 }, put(action, u"m_AnimSets", &axe_set), named(action, u"m_AnimName") = name(u"exact"), named(action, u"m_AnimNameIdle") = name(u"usual"), yes(action, u"m_SnapToTerrain") = ground;
            yes(*p.mesh, u"bTranslateMesh") = yes(*p.mesh, u"bIsLooking") = true, byte(*p.mesh, u"PreviousRMM") = 9, vector(*p.mesh, u"Scale3D") = { 1, 1, 1 }, real(*p.mesh, u"Scale") = 1;
            ask(p, action);
            return a;
        };
        {
            Branch hides;
            Actor a = hiding(false, hides), b = hiding(true, hides);
            Expect(Near(vector(*a.p->person, u"Location"), { 100, 50, 60 }) && Near(vector(*b.p->person, u"Location"), { 100, 50, 42.15f }, 0.3f) && yaw(*a.p) == 16384, "who hides is at the place at once");
            Person& p = *b.p;
            ScriptObject& hide = *b.body;
            const auto solid = [&] { return int(yes(*p.person, u"bBlockActors")) + int(yes(*p.person, u"bCollideActors")) + int(yes(*p.person, u"bCollideWorld")); };
            Expect(on_way(*p.body) == &hide && plays(*p.body, hides, 1, 0.2f) && named(*hides.plays[1], u"AnimSeqName") == name(u"exact") && in(*hides.plays[1], u"AnimSeq") && named(*hides.plays[0], u"AnimSeqName") == name(u"usual") && in(*hides.plays[0], u"AnimSeq") && !info(hides, 3, u"bClearSeqWhenNotUsed"), "with an animation from there");
            Expect(solid() == 0 && byte(*p.mesh, u"RootMotionMode") == 0 && byte(*p.mesh, u"PreviousRMM") == 0 && byte(*p.mesh, u"RootMotionRotationMode") == 1 && !yes(*p.mesh, u"bIsLooking") && vector(*p.mesh, u"Translation") == Vector{ 3, 0, -40 } && Near(real(*p.mesh, u"MeshZLocation"), vector(*p.person, u"Location").z - 40) && real(*p.mesh, u"TargetMeshZLocation") == real(*p.mesh, u"MeshZLocation") && Near(Field<Matrix>(machine, *p.mesh, u"LocalToWorld").m[3][2], real(*p.mesh, u"MeshZLocation")),
                   "through everything, and the mesh is where it belongs");
            ScriptObject& entered = *in(*p.body, u"m_ActiveAction");
            ends(p, *p.body, hides, 1);
            Expect(status(entered) == ActionStatus::Done && plays(*p.body, hides, 0, 0.2f) && on_way(*p.body) == &hide, "there they wait");
            ends(p, *p.body, hides, 0);
            const bool waits = !yes(hide, u"bTransitionFinished") && ask(p, make(u"SHGame.PawnActionStand")) != ActionStatus::Done && on_way(*p.body) == &hide;
            ResizeArray(ElementOf(machine, *p.body, u"m_ActionQueue"), list(*p.body, u"m_ActionQueue"), 0);
            ScriptObject& leave = make(u"SHGame.PawnActionHidespotLeave");
            count(entered, u"m_Status") = 2;
            named(leave, u"m_AnimName") = name(u"exact");
            Expect(waits && ask(p, leave) == ActionStatus::Busy && plays(*p.body, hides, 2, 0.2f) && named(*hides.plays[2], u"AnimSeqName") == name(u"exact") && status(entered) == ActionStatus::Done && !yes(hide, u"bTransitionFinished"), "until they leave");
            ends(p, *p.body, hides, 2), tick(p);
            Expect(now(p) == p.rest && status(leave) == ActionStatus::Done && solid() == 3 && byte(*p.mesh, u"RootMotionMode") == 2 && byte(*p.mesh, u"RootMotionRotationMode") == 0 && !in(*hides.plays[1], u"AnimSeq") && !in(*hides.plays[2], u"AnimSeq") && !p.state.brought.contains(&hide), "and are as before");
        }
        {
            Branch hides;
            Actor a = hiding(false, hides);
            ScriptObject& out = make(u"SHGame.PawnActionHidespotTakenOut");
            ask(*a.p, out);
            const bool pulled = plays(*a.p->body, hides, 3, 0.2f);
            ends(*a.p, *a.p->body, hides, 3), tick(*a.p);
            Actor without = able(u"SHGame.AnimStateHide", u"SHGame.PawnActionHidespotEnter");
            ask(*without.p, make(u"SHGame.PawnActionHidespotEnter"));
            Expect(pulled && now(*a.p) == a.p->rest && now(*without.p) == without.p->rest, "somebody may pull them out");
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

        // ---- Doors ----
        static constexpr const char16_t* kDoorWays[] = { u"DoorFrontBegin", u"DoorFrontPeek", u"DoorFrontFinish", u"DoorBackBegin", u"DoorBackPeek", u"DoorBackFinish", u"CloseLeftFront", u"CloseLeftBack", u"CloseRightFront", u"CloseRightBack", u"JogDoorLeft", u"JogDoorRight" };
        enum : int32_t { kFrontBegin, kFrontPeek, kFrontFinish, kBackBegin, kBackPeek, kBackFinish, kLeftFront, kLeftBack, kRightFront, kRightBack, kJogLeft, kJogRight };
        struct Visitor
        {
            Actor a;
            Branch ways, hands;
            ScriptObject *state = nullptr, *door = nullptr, *door_mesh = nullptr, *moves = nullptr, *squeak = nullptr, *camera = nullptr, *usual = nullptr, *through = nullptr, *level = nullptr;
            std::vector<ScriptObject*> swings = {}; // the door's own animations
        };
        // A door 100 ahead whose bones for the camera are 7 up at its front and 9 at its back. All animations of the person last a second, those of the door two.
        const auto visitor = [&](std::initializer_list<const char16_t*> known = {}) {
            Visitor v{ able(u"SHGame.AnimStateDoor", u"SHGame.PawnActionOpen"), {}, {} };
            Person& p = *v.a.p;
            v.state = v.a.body, leads(*p.stand, u"SHGame.PawnActionClose", *v.state), leads(*p.stand, u"SHGame.PawnActionCheck", *v.state);
            v.ways = grow(p, *p.body, u"Door", {}), v.hands = grow(p, *p.arms, u"Items_ADD", { u"usual", u"other" });
            for (const char16_t* one : std::vector<const char16_t*>(known.size() ? known.begin() : std::begin(kDoorWays), known.size() ? known.end() : std::end(kDoorWays)))
                v.ways.plays.push_back(&animation(p, 1)), below(*v.ways.node, *v.ways.plays.back(), one), real(*v.ways.plays.back(), u"AnimEndPct") = 1, more(*v.ways.node, u"SubTreeInfos");
            ScriptObject &door = *(v.door = &thing(p, u"SHGame.Door", { 100, 0, 40 }, 5, 40)), &mesh = *(v.door_mesh = in(door, u"SkeletalMeshComponent") = &make(u"Engine.SkeletalMeshComponent")), &skin = *(in(mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh"));
            v.level = in(door, u"Outer") = in(*p.person, u"Outer") = &make(u"Engine.Object"), p.state.levels[0].object = v.level, p.state.levels[0].with_tick = { v.door, p.person, nullptr, p.info };
            byte(door, u"LockState") = 1, yes(door, u"AllowPeek") = true, vector(door, u"DirNormal") = { 1, 0, 0 }, vector(door, u"DirCenter") = { 0, 0, 1 };
            p.state.skeletons[&skin].bones = { name(u"root"), name(u"camera_front"), name(u"camera_back") }, p.state.skeletons[&skin].parents = { 0, 0, 0 }, p.state.skeletons[&skin].rest = { {}, {}, {} };
            in(mesh, u"Owner") = v.door, Field<Matrix>(machine, mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({ 0, 16384, 0 }, { 100, 0, 0 });
            for (const float up : { 0.0f, 7.0f, 9.0f })
                reinterpret_cast<BoneAtom&>(more(mesh, u"SpaceBases").Get<Quaternion>(u"Rotation")) = { {}, { 0, 0, up }, 1 };
            ScriptObject& tree = *(in(mesh, u"Animations") = &make(u"Engine.AnimNodeBlendBase"));
            v.moves = &make(u"Engine.AnimNodeBlendList"), named(*v.moves, u"NodeName") = named(door, u"NodeName") = name(u"DoorAnimNode"), put(mesh, u"AnimTickArray", &tree), put(mesh, u"AnimTickArray", v.moves);
            ResizeArray(ElementOf(machine, *v.moves, u"TargetWeight"), list(*v.moves, u"TargetWeight"), 2);
            for (int i = 0; i < 2; i++)
            {
                ScriptObject &swing = make(u"Engine.AnimNodeSequence"), &film = *(in(swing, u"AnimSeq") = &make(u"Engine.AnimSequence"));
                real(film, u"SequenceLength") = 2, count(film, u"NumFrames") = 20, in(swing, u"SkelComponent") = v.door_mesh, more(*v.moves, u"Children").Get<ScriptObject*>(u"Anim") = &swing, v.swings.push_back(&swing);
            }
            in(door, u"AudioComponentClose") = &make(u"Engine.Object");
            v.squeak = in(door, u"SoundEffectDoorPeek") = &make(u"SHGame.SfxDoorSqueakEffect"), byte(*v.squeak, u"CurrentState") = 3;
            v.camera = in(*p.mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera"), v.usual = &make(u"SHGame.CameraModeMove"), v.through = &make(u"SHGame.CameraModeDoorExt");
            for (ScriptObject* mode : { v.usual, v.through })
                in(*mode, u"Class") = kind(mode == v.usual ? u"SHGame.CameraModeMove" : u"SHGame.CameraModeDoorExt"), in(*mode, u"Camera") = v.camera, put(*v.camera, u"CameraModes", mode);
            in(*v.camera, u"ActiveCameraMode") = v.usual, real(*v.camera, u"DistanceInterpTime") = 5;
            Field<Matrix>(machine, *v.camera, u"PawnMatrix") = Matrix::FromRotationAndOrigin({}, {});
            return v;
        };
        real(*machine.DefaultObject(kind(u"SHGame.SHPlayerCamera")), u"DistanceInterpTime") = 0.3f;
        const auto visits = [&](Visitor& v, const char16_t* cls, uint8_t type = 2) -> ScriptObject& {
            ScriptObject &action = make(cls), &use = *(in(action, u"m_Desc") = &make(u"SHGame.SHInteraction"));
            in(use, u"m_Target") = v.door, vector(action, u"m_StartPos") = { 60, 20, 5 }, vector(action, u"m_StartDir") = { 0, 1, 0 };
            for (const char16_t* which : { u"m_OpenType", u"m_CloseType" })
                if (action.type->by_name.contains(name(which)))
                    byte(action, which) = type;
            return action;
        };
        const auto peeks = [&](float how_far) -> ScriptObject& {
            ScriptObject& action = make(u"SHGame.PawnActionPeek");
            real(action, u"m_Progress") = how_far;
            return action;
        };
        const auto phase = [&](Visitor& v) -> uint8_t& { return byte(*v.state, u"InternalState"); };
        const auto doing = [&](Visitor& v) -> ScriptObject*& { return in(*v.a.p->body, u"m_ActiveAction"); };
        const auto goes = [&](Visitor& v, ScriptObject& action) { return Persons::DoorTakes(machine, v.a.p->state, *v.state, &action); };
        const auto waits_for = [&](Visitor& v, float seconds) { Persons::TickDoorState(machine, v.a.p->state, *v.state, seconds); };
        const auto ends_at = [&](Visitor& v, int32_t which) { Persons::DoorHearsOfEnd(machine, v.a.p->state, *v.state, *v.a.p->body, *v.ways.node, *v.ways.plays[size_t(which)]); };
        const auto ignores = [&](Visitor& v) { return list(*v.a.p->mesh, u"IgnoreBlockingActors").count; };
        const auto place_of = [&](Visitor& v) { return vector(*v.a.p->person, u"Location"); };
        const auto camera_at = [&](Visitor& v) { return vector(*v.through, u"CameraLocation"); };

        // Which animation, and what else begins with it
        for (const auto& [cls, type, locked, child] : { std::tuple{ u"SHGame.PawnActionOpen", 2, false, int(kFrontBegin) }, std::tuple{ u"SHGame.PawnActionOpen", 1, false, int(kBackBegin) }, std::tuple{ u"SHGame.PawnActionOpen", 2, true, int(kJogRight) }, std::tuple{ u"SHGame.PawnActionOpen", 1, true, int(kJogLeft) },
                                                         std::tuple{ u"SHGame.PawnActionCheck", 2, false, int(kJogRight) }, std::tuple{ u"SHGame.PawnActionCheck", 1, false, int(kJogLeft) } })
        {
            Visitor v = visitor();
            Person& p = *v.a.p;
            const bool opens = std::u16string_view(cls).ends_with(u"Open");
            PlayOnBranch(machine, p.state, *v.hands.node, 0, 0, true, true, false), TickStage(machine, *p.arms, 0.1f);
            byte(*v.door, u"LockState") = locked ? 0 : 1, byte(*p.mesh, u"RootMotionMode") = byte(*p.mesh, u"RootMotionRotationMode") = 9, yes(*p.mesh, u"bIsLooking") = true, in(*v.state, u"PreviousCameraMode") = v.usual, yes(*v.state, u"bUpdatePeeking") = true;
            ScriptObject& action = visits(v, cls, uint8_t(type));
            const bool taken = ask(p, action) == ActionStatus::Busy && on_way(*p.body) == v.state;
            Expect(taken && plays(*p.body, v.ways, child, 0.1f) && phase(v) == 1 && yes(*v.state, u"bFront") == (type == 2) && in(*v.state, u"Door") == (opens ? v.door : nullptr) && in(*v.state, u"DoorTreeNode") == v.ways.node, "a door is opened from one side or the other, or it is locked");
            Expect(Near(real(*v.state, u"InterpTime2Go"), 0.1f) && yes(*v.state, u"bInterpolating") && !yes(*v.state, u"bUpdatePeeking") && !in(*v.state, u"PreviousCameraMode") && byte(*p.mesh, u"RootMotionMode") == 0 && byte(*p.mesh, u"RootMotionRotationMode") == 0 && byte(*p.person, u"Physics") == 0 &&
                       !yes(*p.person, u"bCollideWorld") && ignores(v) == (opens ? 1 : 0) && !yes(*p.mesh, u"bIsLooking") && AllForbid(machine, *p.mesh) == 512 && Near(vector(*v.state, u"SafeLocation"), { 0, 0, 42.19f }) && top(*p.arms).Get<float>(u"TargetWeight") == 0,
                   "the person is led to it, and the door is not in their way");
            Expect(p.state.levels[0].with_tick == (opens ? std::vector<ScriptObject*>{ p.info, p.person, nullptr, v.door } : std::vector<ScriptObject*>{ v.door, p.person, nullptr, p.info }), "it has its turn after them");
        }
        {
            bool right = true;
            std::set<int32_t> seen;
            for (const bool to_min : { false, true })
                for (const float side : { 100.0f, -100.0f })
                {
                    Visitor v = visitor();
                    yes(*v.door, u"OpenToMin") = to_min, vector(*v.door, u"Location").x = side;
                    const uint8_t which = SideToCloseDoor(machine, *v.door, v.a.p->person);
                    const int32_t child = which == 1 ? kLeftFront : which == 2 ? kRightFront : which == 3 ? kLeftBack : kRightBack;
                    ask(*v.a.p, visits(v, u"SHGame.PawnActionClose", side > 0 ? 2 : 1));
                    right = right && phase(v) == 1 && plays(*v.a.p->body, v.ways, child, 0.1f) && yes(*v.state, u"bFront") == (side > 0) && in(*v.state, u"Door") == v.door && ignores(v) == 1;
                    seen.insert(child);
                }
            Expect(right && seen.size() == 4, "one that is open is closed, with either hand");
        }
        {
            const auto enters = [&](Visitor& v, ScriptObject* action) {
                phase(v) = 3, real(*v.state, u"InterpTime2Go") = 4, doing(v) = action, Persons::EnterDoor(machine, v.a.p->state, *v.state);
                return phase(v) == 0 && real(*v.state, u"InterpTime2Go") == 0 && !yes(*v.state, u"bInterpolating") && byte(*v.a.p->person, u"Physics") == 1 && yes(*v.a.p->person, u"bCollideWorld");
            };
            Visitor v = visitor(), bare = visitor({ u"DoorFrontPeek" }), without = visitor(), other = visitor();
            named(*without.ways.node, u"NodeName") = name(u"else");
            ScriptObject &wrong = visits(v, u"SHGame.PawnActionOpen"), &none = visits(v, u"SHGame.PawnActionClose");
            in(*in(wrong, u"m_Desc"), u"m_Target") = v.a.p->person, in(none, u"m_Desc") = nullptr;
            Expect(enters(v, nullptr) && enters(v, &make(u"SHGame.PawnActionStand")) && enters(bare, &visits(bare, u"SHGame.PawnActionOpen")) && enters(without, &visits(without, u"SHGame.PawnActionOpen")) && !in(*without.state, u"DoorTreeNode"), "without a reason or an animation it is over at once");
            Expect(fails([&] { enters(v, &wrong); }, "a door that is none") && fails([&] { enters(v, &none); }, "a door that is none"), "it has to be a door");
            in(*other.door, u"Outer") = &make(u"Engine.Object"), put(*other.a.p->mesh, u"IgnoreBlockingActors", other.door), ask(*other.a.p, visits(other, u"SHGame.PawnActionOpen"));
            Expect(phase(other) == 1 && other.a.p->state.levels[0].with_tick.front() == other.door && ignores(other) == 1, "one in another level keeps its turn");
            Visitor busy = visitor();
            busy.a.p->state.levels[0].with_tick.clear(), ask(*busy.a.p, visits(busy, u"SHGame.PawnActionOpen"));
            Expect(phase(busy) == 1 && busy.a.p->state.levels[0].with_tick.empty(), "and one that has none");
        }
        // To the door
        {
            Visitor v = visitor();
            Person& p = *v.a.p;
            ScriptObject& action = visits(v, u"SHGame.PawnActionOpen");
            ask(p, action), in(*v.state, u"PreviousCameraMode") = nullptr, in(*v.camera, u"ActiveCameraMode") = v.usual, real(*v.door, u"AnimationProgress") = 0.7f;
            Field<Rotator>(machine, *v.through, u"LocalRotation") = { 100, 60000, 0 };
            real(*v.state, u"InterpTime2Go") = 0.4f, vector(*p.person, u"Location") = { 0, 0, 40 }, Field<Rotator>(machine, *p.person, u"Rotation") = {};
            waits_for(v, 0.1f);
            const bool on = Near(place_of(v), { 15, 5, 41.25f }) && std::abs(yaw(p) - 4096) < 3 && Near(real(*v.state, u"InterpTime2Go"), 0.3f) && yes(*v.state, u"bInterpolating");
            waits_for(v, 0.1f);
            const bool further = Near(place_of(v), { 30, 10, 42.5f }) && std::abs(yaw(p) - 8192) < 3;
            waits_for(v, 0.25f);
            Expect(on && further && Near(place_of(v), { 60, 20, 45 }) && std::abs(yaw(p) - 16384) < 2 && !yes(*v.state, u"bInterpolating") && status(action) == ActionStatus::Busy, "they come to where they have to stand, at an even pace");
            Expect(real(*v.door, u"AnimationProgress") == 0 && yes(*v.camera, u"bCameraStateFrozen") && in(*v.camera, u"ActiveCameraMode") == v.through && in(*v.state, u"PreviousCameraMode") == v.usual && Near(camera_at(v), { 100, 0, 7 }), "meanwhile the eye is at the gap");
            const Rotator turned = Field<Rotator>(machine, *v.through, u"CameraRotation"), sum = Field<Rotator>(machine, *v.through, u"Rotation");
            const Members fade = at(*v.camera, u"CameraBlendList", list(*v.camera, u"CameraBlendList").count - 1);
            Expect(std::abs(turned.yaw - 16384) < 2 && std::abs(int16_t(sum.yaw - 16384)) < 2 && Near(fade.Get<float>(u"BlendTime2Go"), 0.5f), "and looks along it");
            Field<Rotator>(machine, *v.through, u"LocalRotation") = { 100, 60000, 7 }, yes(*v.camera, u"bCameraStateFrozen") = false, yes(*v.state, u"bFront") = false, waits_for(v, 0.1f);
            const Rotator again = Field<Rotator>(machine, *v.through, u"Rotation");
            Expect(again.pitch == 100 && std::abs(again.yaw - (16384 + 60000 - 65536)) < 2 && again.roll == 7 && Near(camera_at(v), { 100, 0, 9 }) && !yes(*v.camera, u"bCameraStateFrozen") && in(*v.state, u"PreviousCameraMode") == v.usual, "the player's own turn is added, and the other side has another place");
            vector(*p.person, u"Location") = { 1, 2, 3 }, waits_for(v, 0.1f);
            const bool stays = Near(place_of(v), { 1, 2, 3 });
            yes(*v.state, u"bInterpolating") = true, real(*v.state, u"InterpTime2Go") = 0.1f, waits_for(v, 0.1f);
            Expect(stays && Near(place_of(v), { 60, 20, 45 }) && !yes(*v.state, u"bInterpolating"), "only once, and in the last frame exactly");
            in(*v.door, u"SkeletalMeshComponent") = nullptr;
            doing(v) = &visits(v, u"SHGame.PawnActionCheck"), waits_for(v, 0.1f);
            const bool same = Near(camera_at(v), { 100, 0, 9 });
            doing(v) = &make(u"SHGame.PawnActionStand"), yes(*v.state, u"bInterpolating") = true, vector(*p.person, u"Location") = { 1, 2, 3 }, waits_for(v, 0.1f);
            Expect(same && Near(place_of(v), { 1, 2, 3 }), "the camera only goes with one that opens");
            in(*v.state, u"Door") = nullptr, doing(v) = &action, yes(*v.state, u"bInterpolating") = false, waits_for(v, 0.1f), in(*p.mind, u"PlayerCamera") = nullptr, in(*v.state, u"Door") = v.door, waits_for(v, 0.1f);
            Expect(Near(camera_at(v), { 100, 0, 9 }), "nor without a door or a camera");
        }
        // Until the animation is over, and what is behind the door is there
        {
            const auto end_of = [&](int32_t which, uint8_t in_phase, const char16_t* cls = u"SHGame.PawnActionOpen") {
                Visitor v = visitor();
                ScriptObject& action = visits(v, cls);
                ask(*v.a.p, action), phase(v) = in_phase, ends_at(v, which);
                return std::pair{ int(phase(v)), status(action) == ActionStatus::Done && Near(place_of(v), { 60, 20, 45 }) && std::abs(yaw(*v.a.p) - 16384) < 2 };
            };
            using Got = std::pair<int, bool>;
            bool begins = true, rest = true, finishes = true;
            for (const int32_t which : { kFrontBegin, kBackBegin })
                begins = begins && end_of(which, 1) == Got{ 4, true } && end_of(which, 1, u"SHGame.PawnActionClose") == Got{ 0, false } && end_of(which, 5) == Got{ 5, false } && end_of(which, 2) == Got{ 2, false };
            for (const int32_t which : { kLeftFront, kLeftBack, kRightFront, kRightBack, kJogLeft, kJogRight })
                rest = rest && end_of(which, 1) == Got{ 0, false } && end_of(which, 5) == Got{ 5, false } && end_of(which, 4) == Got{ 4, false };
            for (const int32_t which : { kFrontFinish, kBackFinish })
                finishes = finishes && end_of(which, 5) == Got{ 0, false } && end_of(which, 1) == Got{ 1, false };
            Expect(begins && rest && finishes && end_of(kFrontPeek, 1) == Got{ 1, false } && end_of(kBackPeek, 5) == Got{ 5, false }, "each animation has its end");
            Visitor v = visitor();
            ask(*v.a.p, visits(v, u"SHGame.PawnActionCheck"));
            Persons::DoorHearsOfEnd(machine, v.a.p->state, *v.state, *v.a.p->arms, *v.ways.node, *v.ways.plays[kJogRight]), Persons::DoorHearsOfEnd(machine, v.a.p->state, *v.state, *v.a.p->body, *v.hands.node, *v.ways.plays[kJogRight]);
            const bool elsewhere = phase(v) == 1;
            tick(*v.a.p);
            const bool lasts = on_way(*v.a.p->body) == v.state;
            ends_at(v, kJogRight), tick(*v.a.p);
            Expect(elsewhere && lasts && now(*v.a.p) == v.a.p->rest, "a locked one is left again");
        }
        {
            Visitor v = visitor();
            Person& p = *v.a.p;
            ScriptObject &part = make(u"Engine.LevelStreaming"), &far_away = make(u"Engine.LevelStreaming"), &block = make(u"Engine.LevelStreamingAlwaysLoaded"), &nameless = make(u"Engine.LevelStreaming"), &behind = make(u"Engine.Object"), &game = *(p.state.engine = &make(u"Engine.GameEngine"));
            named(part, u"PackageName") = name(u"Hall_AI"), named(far_away, u"PackageName") = name(u"Yard"), named(block, u"PackageName") = name(u"hall_ai"), yes(block, u"bIsProceduralBuildingLODLevel") = true;
            for (ScriptObject* one : std::initializer_list<ScriptObject*>{ nullptr, &nameless, &far_away, &block, &part })
                put(*p.info, u"StreamingLevels", one);
            const auto behind_it = [&](std::initializer_list<const char16_t*> names) {
                ScriptArray& all = list(*v.door, u"StreamingLevels");
                ResizeArray(ElementOf(machine, *v.door, u"StreamingLevels"), all, int32_t(names.size()));
                std::copy(names.begin(), names.end(), reinterpret_cast<std::u16string*>(all.data));
                machine.ClearWarnings();
                return IsReadyBehindDoor(machine, p.state, *v.door);
            };
            const bool none = behind_it({}), no_part = behind_it({ u"nowhere" }) && !machine.Warnings().empty(), no_name = behind_it({ u"" }) && !machine.Warnings().empty(), not_yet = !behind_it({ u"nowhere", u"hall_ai" });
            in(part, u"LoadedLevel") = &behind;
            const bool not_in_world = !behind_it({ u"hall_ai" });
            p.state.levels.emplace_back().object = &behind;
            const bool there = behind_it({ u"HALL_ai" }) && machine.Warnings().empty(), one_more = !behind_it({ u"hall_ai", u"yard" });
            yes(part, u"bHasUnloadRequestPending") = true;
            const bool goes_away = !behind_it({ u"hall_ai" });
            yes(part, u"bHasUnloadRequestPending") = false, p.state.levels.back().leaving = true;
            const bool leaves = !behind_it({ u"hall_ai" });
            p.state.levels.back().leaving = false;
            InsertInArray(ElementOf(machine, game, u"LevelsToLoadForPendingMapChange"), list(game, u"LevelsToLoadForPendingMapChange"), 0, 1), *reinterpret_cast<ScriptName*>(list(game, u"LevelsToLoadForPendingMapChange").data) = name(u"hall_ai");
            const bool comes_anew = !behind_it({ u"hall_ai" });
            ResizeArray(ElementOf(machine, game, u"LevelsToLoadForPendingMapChange"), list(game, u"LevelsToLoadForPendingMapChange"), 0);
            Expect(none && no_part && no_name && not_yet && not_in_world && there && one_more && goes_away && leaves && comes_anew, "a door knows which parts of the world are behind it");
            in(part, u"LoadedLevel") = nullptr, ask(p, visits(v, u"SHGame.PawnActionOpen")), waits_for(v, 1), phase(v) = 4;
            in(*v.ways.plays[kFrontPeek], u"SkelComponent") = p.mesh, real(*v.ways.plays[kFrontPeek], u"CurrentTime") = 0.8f, real(*v.ways.plays[kFrontPeek], u"PreviousTime") = 0.7f, behind_it({ u"hall_ai" }), waits_for(v, 0.1f);
            const bool waits = phase(v) == 4;
            in(*v.state, u"Door") = nullptr, in(part, u"LoadedLevel") = &behind, waits_for(v, 0.1f);
            const bool no_door = phase(v) == 4;
            in(*v.state, u"Door") = v.door, vector(*v.through, u"CameraLocation") = {}, waits_for(v, 0.1f);
            ScriptObject& gap = *v.ways.plays[kFrontPeek];
            Expect(waits && no_door && phase(v) == 2 && top(*p.body).Get<int32_t>(u"LinkIndex") == kFrontPeek && real(gap, u"CurrentTime") == 0 && real(gap, u"PreviousTime") == 0 && !yes(gap, u"bPlaying") && !yes(*v.door, u"IsPeeking") && Near(camera_at(v), { 100, 0, 7 }), "then they look through");
        }
        // Looking through, as far as the player says
        const auto looks = [&](bool front = true) {
            Visitor v = visitor();
            Person& p = *v.a.p;
            ask(p, visits(v, u"SHGame.PawnActionOpen", front ? 2 : 1)), waits_for(v, 1), ends_at(v, front ? kFrontBegin : kBackBegin), waits_for(v, 0.1f);
            return v;
        };
        for (const bool front : { true, false })
        {
            Visitor v = looks(front);
            const int32_t child = front ? kFrontPeek : kBackPeek;
            ScriptObject &gap = *v.ways.plays[size_t(child)], &breath = animation(*v.a.p, 1), &first = peeks(0.25f), &second = peeks(0.75f), &before = *doing(v);
            yes(*in(breath, u"AnimSeq"), u"bIsAdditive") = true, yes(breath, u"bLooping") = true, real(breath, u"Rate") = 0.6f;
            ScriptObject &both = node(*v.a.p, u"Engine.AnimNodeBlend"), &empty = animation(*v.a.p, 1);
            in(empty, u"AnimSeq") = nullptr, below(both, gap), below(both, breath), below(both, empty), at(*v.ways.node, u"Children", child).Get<ScriptObject*>(u"Anim") = &both;
            const bool asked = phase(v) == 2 && goes(v, first);
            const bool begins = doing(v) == &first && status(first) == ActionStatus::Done && status(before) == ActionStatus::Done && yes(*v.state, u"bUpdatePeeking") && yes(*v.door, u"IsPeeking") && phase(v) == 2 && plays(*v.a.p->body, { v.ways.node, { size_t(12), &breath } }, child, 0) && yes(breath, u"bLooping") && !yes(gap, u"bPlaying");
            real(gap, u"PreviousTime") = 0.1f, vector(*v.through, u"CameraLocation") = {}, real(breath, u"CurrentTime") = 0.4f, waits_for(v, 0.1f);
            const bool one = Near(real(gap, u"CurrentTime"), 0.25f) && real(gap, u"PreviousTime") == 0.1f && !yes(gap, u"bPlaying") && real(breath, u"CurrentTime") == 0.4f && yes(breath, u"bPlaying") && real(*v.door, u"AnimationProgress") == 0.25f && Near(real(*v.swings[1], u"CurrentTime"), 0.5f) &&
                             !yes(*v.state, u"bUpdatePeeking") && Near(camera_at(v), { 100, 0, front ? 7.0f : 9.0f });
            real(gap, u"CurrentTime") = 0.9f, waits_for(v, 0.1f);
            const bool rests = real(gap, u"CurrentTime") == 0.9f;
            byte(*v.squeak, u"DesiredState") = 0, goes(v, second);
            const bool goes_on = byte(*v.squeak, u"DesiredState") == 0 && doing(v) == &second && real(breath, u"CurrentTime") == 0.4f;
            waits_for(v, 0.1f);
            Expect(asked && begins && one && rests && goes_on && Near(real(gap, u"CurrentTime"), 0.75f) && real(*v.door, u"AnimationProgress") == 0.75f, "the player moves the door, and the person with it");
            yes(*v.state, u"bUpdatePeeking") = true, doing(v) = &before, waits_for(v, 0.1f);
            Expect(!yes(*v.state, u"bUpdatePeeking") && real(*v.door, u"AnimationProgress") == 0.75f, "but nothing else does");
            doing(v) = &first, yes(*v.state, u"bUpdatePeeking") = true, in(*v.state, u"Door") = nullptr, waits_for(v, 0.1f);
            Expect(Near(real(gap, u"CurrentTime"), 0.25f) && real(*v.door, u"AnimationProgress") == 0.75f, "a person without a door only moves");
            yes(*v.state, u"bUpdatePeeking") = true, in(*v.state, u"DoorTreeNode") = nullptr;
            Expect(fails([&] { waits_for(v, 0.1f); }, "without animations") && fails([&] { goes(v, visits(v, u"SHGame.PawnActionOpen")); }, "without animations"), "and not without its animations");
        }
        // In
        for (const bool front : { true, false })
            for (const bool seen : { true, false })
            {
                Visitor v = looks(front);
                const int32_t child = front ? kFrontFinish : kBackFinish;
                goes(v, peeks(0.5f)), waits_for(v, 0.1f);
                ScriptObject &gap = *v.ways.plays[size_t(front ? kFrontPeek : kBackPeek)], &action = visits(v, u"SHGame.PawnActionOpen"), &before = *doing(v);
                real(*v.ways.plays[size_t(child)], u"Rate") = 0.5f, count(before, u"m_Status") = 2, yes(gap, u"bPlaying") = true;
                if (!seen)
                    in(*v.state, u"PreviousCameraMode") = nullptr;
                const bool taken = goes(v, action);
                const Members fade = at(*v.camera, u"CameraBlendList", list(*v.camera, u"CameraBlendList").count - 1);
                Expect(taken && phase(v) == 5 && doing(v) == &action && status(before) == ActionStatus::Done && status(action) == ActionStatus::Busy && plays(*v.a.p->body, v.ways, child, 0.1f) && real(gap, u"CurrentTime") == 1 && !yes(gap, u"bPlaying") && !yes(*v.door, u"IsPeeking") &&
                           in(*v.camera, u"ActiveCameraMode") == (seen ? v.usual : v.through) && Near(fade.Get<float>(u"BlendTime2Go"), seen ? 2.0f : 0.5f) && AllForbid(machine, *v.a.p->mesh) == 513,
                       "they go in, and the camera goes back behind them in that time");
            }
        {
            Visitor v = visitor({ u"DoorFrontBegin", u"DoorFrontPeek" });
            ask(*v.a.p, visits(v, u"SHGame.PawnActionOpen")), phase(v) = 2;
            in(*v.ways.plays[0], u"AnimSeq") = nullptr;
            const bool taken = goes(v, visits(v, u"SHGame.PawnActionOpen"));
            Expect(taken && phase(v) == 0 && AllForbid(machine, *v.a.p->mesh) == 0, "without an animation for that they are there at once");
        }
        // Or closes it again
        for (const bool seen : { true, false })
        {
            Visitor v = looks();
            Person& p = *v.a.p;
            goes(v, peeks(0.5f)), waits_for(v, 0.1f);
            ScriptObject &gap = *v.ways.plays[kFrontPeek], &action = visits(v, u"SHGame.PawnActionClose"), &before = *doing(v);
            count(before, u"m_Status") = 2, real(*v.usual, u"Weight") = real(*v.through, u"Weight") = 0.9f, real(*p.still, u"CurrentTime") = 0.5f, yes(*p.still, u"bLooping") = yes(*p.still, u"bPlaying") = true, more(*p.stands, u"SubTreeInfos").Get<float>(u"BlendTime") = 0.3f;
            if (!seen)
                in(*v.state, u"PreviousCameraMode") = nullptr;
            const bool taken = goes(v, action);
            Expect(taken && phase(v) == 3 && doing(v) == &action && status(before) == ActionStatus::Done && status(action) == ActionStatus::Busy && real(gap, u"CurrentTime") == 0 && !yes(gap, u"bPlaying") && !yes(*v.door, u"IsPeeking") && AllForbid(machine, *p.mesh) == 513, "they close it again");
            Expect(seen ? shown(p) == p.still && Near(top(*p.body).Get<float>(u"BlendTime"), 0.5f) && real(*p.still, u"CurrentTime") == 0.5f && in(*v.camera, u"ActiveCameraMode") == v.usual && real(*v.camera, u"DistanceInterpTime") == 0 && Near(at(*v.camera, u"CameraBlendList", list(*v.camera, u"CameraBlendList").count - 1).Get<float>(u"BlendTime2Go"), 0.5f)
                        : shown(p) == &gap && in(*v.camera, u"ActiveCameraMode") == v.through && real(*v.camera, u"DistanceInterpTime") == 5,
                   "and stand while the camera goes back");
            waits_for(v, 0.1f);
            const bool still = phase(v) == 3;
            real(*in(*v.camera, u"ActiveCameraMode"), u"Weight") = 1, waits_for(v, 0.1f);
            const bool done = still && phase(v) == 0;
            real(*in(*v.camera, u"ActiveCameraMode"), u"Weight") = 0, phase(v) = 3, in(*v.camera, u"ActiveCameraMode") = nullptr, waits_for(v, 0.1f);
            const bool no_mode = phase(v) == 0;
            phase(v) = 3, in(*p.mind, u"PlayerCamera") = nullptr, waits_for(v, 0.1f);
            Expect(done && no_mode && phase(v) == 0, "which ends it");
        }
        // Everything else
        {
            bool others = true, forbids = true;
            for (const uint8_t in_phase : { 0, 1, 3, 4, 5 })
                for (const char16_t* cls : { u"SHGame.PawnActionOpen", u"SHGame.PawnActionClose", u"SHGame.PawnActionPeek", u"SHGame.PawnActionDamage" })
                {
                    Visitor v = looks();
                    ScriptObject *const before = doing(v), &action = std::u16string_view(cls).ends_with(u"Peek") ? peeks(1) : std::u16string_view(cls).ends_with(u"Damage") ? make(cls) : visits(v, cls);
                    phase(v) = in_phase;
                    others = others && goes(v, action) && status(action) == ActionStatus::Done && doing(v) == before && phase(v) == in_phase && !yes(*v.state, u"bUpdatePeeking");
                    forbids = forbids && Persons::DoorForbids(machine, *v.state) == (in_phase == 0 ? 0u : in_phase == 3 || in_phase == 5 ? 513u : 512u);
                }
            Visitor v = looks();
            ScriptObject &harm = make(u"SHGame.PawnActionDamage"), &walks = make(u"SHGame.PawnActionSetLocomotionStyle"), &moves = make(u"SHGame.PawnActionMove");
            in(walks, u"Style") = kind(u"SHGame.LocomotionStyleStrafe");
            const bool hit = goes(v, harm) && status(harm) == ActionStatus::Done && phase(v) == 2, walk = goes(v, walks) && status(walks) == ActionStatus::Done && in(*v.a.p->mesh, u"WantedLocomotionStyle") == kind(u"SHGame.LocomotionStyleStrafe"), waits = !goes(v, moves) && status(moves) == ActionStatus::New;
            ScriptObject* const mesh = in(*v.a.p->body, u"SkelComponent");
            in(*v.a.p->body, u"SkelComponent") = nullptr, count(walks, u"m_Status") = 0;
            const bool nobody = !goes(v, walks) && status(walks) == ActionStatus::New;
            in(*v.a.p->body, u"SkelComponent") = mesh;
            Expect(others && forbids && hit && walk && waits && nobody && fails([&] { Persons::DoorTakes(machine, v.a.p->state, *v.state, nullptr); }, "asked to do nothing"), "nothing hurts them there, and what comes at the wrong time counts as done");
            doing(v) = nullptr;
            Expect(fails([&] { goes(v, peeks(1)); }, "for no reason"), "somebody who looks through has a reason");
            Visitor bare = looks();
            in(*bare.state, u"Door") = nullptr, in(*bare.state, u"DoorTreeNode") = bare.ways.node;
            const bool opens = goes(bare, visits(bare, u"SHGame.PawnActionOpen")) && phase(bare) == 5;
            phase(bare) = 2;
            Expect(opens && goes(bare, visits(bare, u"SHGame.PawnActionClose")) && phase(bare) == 3, "they do not need the door for that");
        }
        // It is over
        const auto leaves = [&](Visitor& v) { Persons::LeaveDoor(machine, v.a.p->state, *v.state); };
        {
            Visitor v = looks();
            Person& p = *v.a.p;
            ScriptObject& action = visits(v, u"SHGame.PawnActionOpen");
            goes(v, action), put(*p.mesh, u"IgnoreBlockingActors", p.info), put(*p.mesh, u"IgnoreBlockingActors", v.door), byte(*p.mesh, u"RootMotionMode") = byte(*p.mesh, u"RootMotionRotationMode") = 9;
            vector(*p.person, u"Location") = { -50, 0, 42.19f };
            leaves(v);
            Expect(status(action) == ActionStatus::Done && byte(*p.mesh, u"RootMotionMode") == 2 && byte(*p.mesh, u"RootMotionRotationMode") == 0 && !yes(*v.camera, u"bCameraStateFrozen") && real(*v.camera, u"DistanceInterpTime") == 0.3f && byte(*p.person, u"Physics") == 2 && yes(*p.person, u"bCollideWorld") &&
                       ignores(v) == 1 && !in(*v.state, u"Door") && plays(*p.arms, v.hands, 0, 0) && Near(place_of(v), { -50, 0, 42.19f }),
                   "all is as it was, and they stand where they are");
            in(*p.mind, u"PlayerCamera") = nullptr, doing(v) = nullptr, leaves(v);
            Expect(ignores(v) == 1 && real(*v.camera, u"DistanceInterpTime") == 0.3f, "also without a door, an action and a camera");
        }
        {
            Visitor v = visitor();
            ScriptObject &hands = *(in(*v.a.p->person, u"m_InventoryController") = &make(u"SHGame.Hands")), &rifle = make(u"SHGame.SHInventory_Weapon");
            more(hands, u"m_AttachPoints").Get<ScriptObject*>(u"m_Weapon") = &rifle, Inside(machine, *(in(rifle, u"m_WeaponSpec") = &make(u"SHGame.WeaponSpec")), u"m_20Animation").Get<uint8_t>(u"m_UseIK") = 2;
            yes(*v.a.p->mesh, u"bIsLeftHandIK") = true, ask(*v.a.p, visits(v, u"SHGame.PawnActionOpen"));
            const bool free_hand = !yes(*v.a.p->mesh, u"bIsLeftHandIK");
            phase(v) = 0, leaves(v);
            Expect(free_hand && yes(*v.a.p->mesh, u"bIsLeftHandIK"), "the left hand lets go of a weapon for that, and takes it again");
        }
        // Where there is room for them
        {
            const auto room = [&](const Vector& at_first, bool step_up, float thick, bool own = false) {
                Visitor v = looks();
                Person& p = *v.a.p;
                ScriptObject& box = thing(p, u"Engine.Actor", { -200, 0, thick }, 30, thick);
                yes(box, u"bCanStepUpOn") = step_up, yes(box, u"bWorldGeometry") = true;
                if (own)
                    put(*p.mesh, u"IgnoreBlockingActors", &box), yes(box, u"bBlockActors") = false;
                vector(*p.person, u"Location") = at_first, vector(*v.state, u"SafeLocation") = { 7, 8, 9 };
                AttachComponent(machine, p.state, *in(*p.person, u"CylinderComponent"), p.person, ActorToWorld(machine, *p.person));
                leaves(v);
                return place_of(v);
            };
            const Vector up = room({ -200, 0, 42.19f }, true, 10), aside = room({ -200, 0, 42.19f }, false, 10), high = room({ -200, 0, 42.19f }, true, 25), free_place = room({ -100, 0, 42.19f }, false, 10), beside = room({ -200, 0, 42.19f }, false, 10, true);
            Expect(up.x == -200 && up.y == 0 && up.z > 60 && up.z < 61, "on something low they are put on top of it");
            Expect(Near(free_place, { -100, 0, 42.19f }) && Near(beside, { -200, 0, 42.19f }), "with nothing in the way they stay");
            Expect(Near(aside, { -200, 0, 62.08f }, 0.01f) && !Near(up, aside, 1), "if nobody can stand on it they find a place close by");
            Expect(Near(high, { 7, 8, 9 }), "and where there is none they go back to where they were safe");
            Expect(Near(room({ -200, 0, 900 }, false, 900), { -200, 0, 900 }), "deep inside of something they stay");
        }

        // ---- Close combat ----
        const auto first_of = [](const ScriptArray& a) { return reinterpret_cast<ScriptObject**>(a.data)[0]; };
        static constexpr const char16_t* kHoldWays[] = { u"Grab", u"GrabBiteProgress", u"GrabBiteSuccess", u"GrabBiteFail" };
        enum : int32_t { kGrab, kProgress, kSuccess, kFail };
        // One of two who hold each other. The animation of the progress is a list of three; all others last a second.
        struct Holder
        {
            Actor a;
            Branch ways;
            ScriptObject *state = nullptr, *pushes = nullptr, *camera = nullptr, *usual = nullptr, *contest = nullptr;
        };
        const auto holder = [&](bool player) {
            Holder h{ able(u"SHGame.AnimStateCloseCombat", u"SHGame.PawnActionStartCloseCombat"), {} };
            Person& p = *h.a.p;
            h.state = h.a.body, h.ways = grow(p, *p.body, u"CloseCombat", { kHoldWays[0], kHoldWays[1], kHoldWays[2], kHoldWays[3] });
            h.pushes = &node(p, u"Engine.AnimNodeBlendList");
            ResizeArray(ElementOf(machine, *h.pushes, u"TargetWeight"), list(*h.pushes, u"TargetWeight"), 3);
            for (int i = 0; i < 3; i++)
                more(*h.pushes, u"Children").Get<ScriptObject*>(u"Anim") = i ? &animation(p, 1) : h.ways.plays[kProgress], put(i ? *at(*h.pushes, u"Children", i).Get<ScriptObject*>(u"Anim") : *h.ways.plays[kProgress], u"ParentNodes", h.pushes);
            at(*h.ways.node, u"Children", kProgress).Get<ScriptObject*>(u"Anim") = h.pushes, put(*h.pushes, u"ParentNodes", h.ways.node), count(*h.pushes, u"ActiveChildIndex") = 2;
            for (size_t i = 0; i < 4; i++)
                named(*h.ways.plays[i], u"AnimSeqName") = name(((player ? u"own " : u"their ") + std::u16string(kHoldWays[i])).c_str());
            if (player)
            {
                h.camera = in(*p.mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera"), h.usual = &make(u"SHGame.CameraModeMove"), h.contest = &make(u"SHGame.CameraModeContest");
                for (ScriptObject* mode : { h.usual, h.contest })
                    in(*mode, u"Class") = kind(mode == h.usual ? u"SHGame.CameraModeMove" : u"SHGame.CameraModeContest"), in(*mode, u"Camera") = h.camera, put(*h.camera, u"CameraModes", mode);
                in(*h.camera, u"ActiveCameraMode") = h.usual, Field<Rotator>(machine, *h.usual, u"Rotation") = { 100, 200, 300 }, yes(*h.contest, u"bEnableContestCamera") = true;
                Field<Matrix>(machine, *h.camera, u"PawnMatrix") = Matrix::FromRotationAndOrigin({}, {});
            }
            else
                in(*p.person, u"Controller") = nullptr, in(*p.person, u"m_ContestCameraMode") = kind(u"SHGame.CameraModeContest"), vector(*p.person, u"Location") = { 40, -20, 52.19f }, real(*in(*p.person, u"CylinderComponent"), u"CollisionHeight") = 50, Field<Rotator>(machine, *p.person, u"Rotation") = { 0, 8192, 0 };
            return h;
        };
        real(*machine.DefaultObject(kind(u"SHGame.CameraModeContest")), u"CameraAnimRate") = 2;
        const auto against = [&](Holder& one) -> ScriptObject& {
            ScriptObject& action = make(u"SHGame.PawnActionStartCloseCombat");
            in(action, u"m_Enemy") = one.a.p->person;
            return action;
        };
        const auto stage_of = [&](Holder& h) { return byte(*h.state, u"InternalState"); };
        const auto done = [&](Holder& h) -> bool& { return yes(*h.state, u"bTransitionFinished"); };
        const auto hears = [&](Holder& h, int32_t which) { Persons::CloseCombatHearsOfEnd(machine, h.a.p->state, *h.state, *h.a.p->body, *h.ways.node, *h.ways.plays[size_t(which)]); };
        const auto passes_by = [&](Holder& h, float seconds) { Persons::TickCloseCombat(machine, h.a.p->state, *h.state, seconds); };
        const auto told = [&](Holder& h, ScriptObject& action) { return Persons::CloseCombatTakes(machine, h.a.p->state, *h.state, &action); };
        const auto busy_with = [&](Holder& h) -> ScriptObject*& { return in(*h.a.p->body, u"m_ActiveAction"); };
        const auto child_now_of = [&](Holder& h) { return count(*h.ways.node, u"ActiveChildIndex"); };
        const auto roots = [&](Holder& h) { return byte(*h.a.p->mesh, u"RootMotionMode") * 10 + byte(*h.a.p->mesh, u"RootMotionRotationMode"); };
        const auto rate_of = [&](Holder& h, int32_t which) -> float& { return real(*h.ways.plays[size_t(which)], u"Rate"); };
        struct Fight
        {
            Holder own, other;
            ScriptObject* action;
        };
        const auto fight = [&](float slow = 0) { // the player is held; the other one stands to the side of them
            Fight f{ holder(true), holder(false), nullptr };
            for (Holder* h : { &f.own, &f.other })
                for (int32_t i = 0; i < 4; i++)
                {
                    rate_of(*h, i) = 7;
                    if (slow > 0 && i == kGrab)
                        at(*h->ways.node, u"SubTreeInfos", i).Get<float>(u"BlendTime") = slow;
                }
            f.action = &against(f.other), byte(*f.own.a.p->person, u"Physics") = byte(*f.other.a.p->person, u"Physics") = 2, yes(*f.own.a.p->mesh, u"bIsLooking") = true;
            ask(*f.own.a.p, *f.action);
            return f;
        };
        const auto pushing = [&] { // both hold each other, and the player does something against it
            Fight f = fight();
            passes_by(f.own, 1), hears(f.own, kGrab), passes_by(f.own, 0.1f);
            return f;
        };
        {
            Fight f = fight();
            Person &own = *f.own.a.p, &other = *f.other.a.p;
            Expect(on_way(*own.body) == f.own.state && stage_of(f.own) == 1 && !done(f.own) && !yes(*f.own.state, u"bIsAttacker") && in(*f.own.state, u"OtherPawn") == other.person && status(*f.action) == ActionStatus::Busy, "somebody is grabbed");
            Expect(roots(f.own) == 31 && roots(f.other) == 31 && !yes(*own.mesh, u"bIsLooking") && byte(*own.person, u"Physics") == 1 && byte(*other.person, u"Physics") == 1 && Persons::ClassObject(machine, own.mesh->type->id), "both stand on the ground, and their animations move them");
            Expect(list(*own.mesh, u"IgnoreBlockingActors").count == 1 && first_of(list(*own.mesh, u"IgnoreBlockingActors")) == other.person && list(*own.mesh, u"MeshesToTick").count == 1 && first_of(list(*own.mesh, u"MeshesToTick")) == other.mesh && yes(*other.mesh, u"bStopAnimate") &&
                       yes(*other.mesh, u"bTickedFromOtherMeshComp") && !yes(*own.mesh, u"bStopAnimate"),
                   "they are not in each other's way, and the player's frame is that of both");
            bool same = true;
            for (int32_t i = 0; i < 4; i++)
                same &= named(*f.own.ways.plays[size_t(i)], u"AnimSeqName") == name((u"their " + std::u16string(kHoldWays[i])).c_str()) && named(*f.own.ways.plays[size_t(i)], u"AnimSeqName") == named(*f.other.ways.plays[size_t(i)], u"AnimSeqName");
            Expect(same, "both use the animations of the one who attacks");
            Expect(child_now_of(f.own) == kGrab && child_now_of(f.other) == kGrab && rate_of(f.own, kGrab) == 1 && rate_of(f.other, kGrab) == 1 && rate_of(f.own, kFail) == 7 && plays(*own.body, f.own.ways, kGrab, 0.2f) && plays(*other.body, f.other.ways, kGrab, 0.2f), "from its beginning, at the usual speed");
            Expect(in(*f.own.camera, u"ActiveCameraMode") == f.own.contest && Field<Rotator>(machine, *f.own.state, u"PrevCameraModeRotation") == Rotator{ 100, 200, 300 } && Near(real(*f.own.state, u"InterpTime"), 0.2f), "the camera shows it, and remembers how it looked");
            // They come together
            passes_by(f.own, 0.05f);
            Expect(Near(vector(*other.person, u"Location"), { 30, -15, 52.19f }) && Near(real(*f.own.state, u"InterpTime"), 0.15f) && Field<Rotator>(machine, *other.person, u"Rotation").yaw == 6144, "a quarter of the time brings them a quarter closer");
            passes_by(f.own, 0.15f);
            Expect(Near(vector(*other.person, u"Location"), { 0, 0, 52.19f }) && Field<Rotator>(machine, *other.person, u"Rotation") == Rotator{}, "then both are at the same place, on the same ground");
            byte(*own.mesh, u"RootMotionMode") = byte(*other.mesh, u"RootMotionRotationMode") = 0, byte(*own.person, u"Physics") = byte(*other.person, u"Physics") = 2, vector(*other.person, u"Location") = { 5, 5, 5 };
            Persons::PlaceByCloseCombat(machine, own.state, *f.own.state);
            Expect(Near(vector(*other.person, u"Location"), { 5, 5, 5 }), "nothing else puts them there yet");
            passes_by(f.own, 0.15f);
            Expect(roots(f.own) == 31 && roots(f.other) == 31 && byte(*own.person, u"Physics") == 1 && byte(*other.person, u"Physics") == 1, "all of it stays as it was at the beginning");
            // The first animation is over
            hears(f.own, kFail);
            const bool early = done(f.own);
            done(f.own) = false, busy_with(f.own) = f.action, count(*f.action, u"m_Status") = 2;
            Persons::CloseCombatHearsOfEnd(machine, own.state, *f.own.state, *own.arms, *f.own.ways.node, *f.own.ways.plays[kGrab]);
            Persons::CloseCombatHearsOfEnd(machine, own.state, *f.own.state, *own.body, *own.stands, *own.still);
            Expect(early && stage_of(f.own) == 1 && status(*f.action) == ActionStatus::Busy, "other animations are not meant");
            hears(f.own, kGrab);
            Expect(stage_of(f.own) == 2 && status(*f.action) == ActionStatus::Done && !done(f.own), "they hold each other");
            hears(f.own, kSuccess - 2);
            Expect(stage_of(f.own) == 2, "only once");
            passes_by(f.own, 0.1f);
            Expect(stage_of(f.own) == 3 && child_now_of(f.own) == kProgress && child_now_of(f.other) == kProgress && count(*f.own.pushes, u"ActiveChildIndex") == 0 && count(*f.other.pushes, u"ActiveChildIndex") == 0 && rate_of(f.own, kProgress) == 1 && rate_of(f.other, kProgress) == 1 && Near(real(*f.own.pushes, u"BlendTimeToGo"), 0.2f), "and the player pushes");
            vector(*other.person, u"Location") = { 5, 5, 5 }, vector(*own.person, u"Location") = { 1, 2, 42 };
            passes_by(f.own, 0.1f);
            const bool stays = Near(vector(*other.person, u"Location"), { 5, 5, 5 });
            Persons::PlaceByCloseCombat(machine, own.state, *f.own.state);
            Expect(stays && Near(vector(*other.person, u"Location"), { 1, 2, 52 }), "now the other one is put to the player before the mesh moves");
            in(*own.person, u"CylinderComponent") = nullptr, vector(*own.person, u"Location").z = 7;
            Persons::PlaceByCloseCombat(machine, own.state, *f.own.state);
            const float without = vector(*other.person, u"Location").z;
            in(*other.person, u"CylinderComponent") = nullptr;
            Persons::PlaceByCloseCombat(machine, own.state, *f.own.state);
            Expect(Near(without, 57) && Near(vector(*other.person, u"Location").z, 7), "a body without a shape has no height");
        }
        {
            Fight f = fight(0.5f);
            Expect(Near(real(*f.own.state, u"InterpTime"), 0.5f), "how long they need is how long the animation needs");
            in(*f.other.a.p->person, u"CylinderComponent") = nullptr, passes_by(f.own, 1);
            Expect(Near(vector(*f.other.a.p->person, u"Location"), { 40, -20, 52.19f }), "nobody without a shape is put anywhere");
            Fight g = fight();
            in(*g.own.state, u"OtherPawn") = nullptr, byte(*g.own.a.p->person, u"Physics") = 2, passes_by(g.own, 1);
            Persons::PlaceByCloseCombat(machine, g.own.a.p->state, *g.own.state);
            Expect(byte(*g.own.a.p->person, u"Physics") == 2, "and nothing happens with nobody");
        }
        // The one who attacks only waits
        {
            Holder one = holder(false), player = holder(true);
            ScriptObject& action = against(player);
            ask(*one.a.p, action);
            Expect(yes(*one.state, u"bIsAttacker") && stage_of(one) == 0 && !done(one) && status(action) == ActionStatus::Done && roots(one) == 31 && list(*one.a.p->mesh, u"MeshesToTick").count == 0 && list(*one.a.p->mesh, u"IgnoreBlockingActors").count == 1 && child_now_of(one) == -1, "the attacker has nothing to do");
            byte(*one.a.p->person, u"Physics") = 2, byte(*one.state, u"InternalState") = 3, passes_by(one, 1), Persons::PlaceByCloseCombat(machine, one.a.p->state, *one.state);
            Expect(byte(*one.a.p->person, u"Physics") == 2 && Near(vector(*player.a.p->person, u"Location"), { 0, 0, 42.19f }), "and leads nobody");
            byte(*one.state, u"InternalState") = 1, hears(one, kGrab);
            Expect(stage_of(one) == 1, "nor does the end of an animation matter");
            ScriptObject &push = make(u"SHGame.PawnActionSetProgress"), &harm = make(u"SHGame.PawnActionDamage"), &stop = make(u"SHGame.PawnActionStopCloseCombat"), &late = make(u"SHGame.PawnActionDamage");
            byte(*one.state, u"InternalState") = 3, rate_of(one, kProgress) = 7;
            Expect(told(one, push) && status(push) == ActionStatus::Done && rate_of(one, kProgress) == 7 && told(one, harm) && status(harm) == ActionStatus::Done && !done(one), "blows do nothing meanwhile");
            Expect(told(one, stop) && busy_with(one) == &stop && status(stop) == ActionStatus::Busy && stage_of(one) == 4 && child_now_of(one) == -1, "it ends for both");
            Expect(!told(one, late) && done(one) && status(late) == ActionStatus::New, "then a blow is one again");
            done(one) = false, hears(one, kSuccess);
            Expect(done(one) && status(stop) == ActionStatus::Done && list(*one.a.p->person, u"m_NewActions").count == 0, "the attacker survives");
            put(*one.a.p->mesh, u"MeshesToTick", player.a.p->mesh), yes(*player.a.p->mesh, u"bStopAnimate") = true, Persons::LeaveCloseCombat(machine, one.a.p->state, *one.state);
            Expect(!in(*one.state, u"OtherPawn") && list(*one.a.p->mesh, u"IgnoreBlockingActors").count == 0 && yes(*player.a.p->mesh, u"bStopAnimate"), "and lets go");
        }
        // What the player does
        {
            Fight f = pushing();
            ScriptObject &push = make(u"SHGame.PawnActionSetProgress"), &again = make(u"SHGame.PawnActionSetProgress"), &harm = make(u"SHGame.PawnActionDamage"), &weapon = make(u"SHGame.PawnActionWeaponChanged"), &gesture_now = make(u"SHGame.PawnActionGesture");
            real(push, u"m_Progress") = 0.5f, count(push, u"m_Phase") = 1;
            Expect(told(f.own, push) && status(push) == ActionStatus::Done && rate_of(f.own, kProgress) == 0.5f && rate_of(f.other, kProgress) == 0.5f && count(*f.own.pushes, u"ActiveChildIndex") == 1 && count(*f.other.pushes, u"ActiveChildIndex") == 1 && real(*f.own.contest, u"CameraAnimRate") == 1 && stage_of(f.own) == 3, "the harder they push the faster it goes");
            real(*f.own.pushes, u"BlendTimeToGo") = 0.07f, real(again, u"m_Progress") = 0.25f, count(again, u"m_Phase") = 1, in(*f.own.camera, u"ActiveCameraMode") = f.own.usual;
            Expect(told(f.own, again) && Near(real(*f.own.pushes, u"BlendTimeToGo"), 0.07f) && rate_of(f.own, kProgress) == 0.25f && real(*f.own.contest, u"CameraAnimRate") == 1, "the same phase does not begin again");
            Expect(told(f.own, harm) && status(harm) == ActionStatus::Done && !done(f.own) && !told(f.own, weapon) && status(weapon) == ActionStatus::New && told(f.own, gesture_now) && status(gesture_now) == ActionStatus::Failed, "nothing else is possible meanwhile, but another weapon");
            Fight g = fight();
            ScriptObject& early = make(u"SHGame.PawnActionSetProgress");
            real(early, u"m_Progress") = 0.5f;
            Expect(told(g.own, early) && status(early) == ActionStatus::Done && rate_of(g.own, kProgress) == 7, "it is too early at first");
            Expect(fails([&] { Persons::CloseCombatTakes(machine, g.own.a.p->state, *g.own.state, nullptr); }, "is asked to do nothing"), "nothing is no action");
        }
        // How it ends
        const auto stopped = [&](uint8_t how, uint8_t end = 0) {
            Fight f = pushing();
            ScriptObject& stop = make(u"SHGame.PawnActionStopCloseCombat");
            byte(stop, u"Status") = how, byte(stop, u"CloseCombatEnd") = end, in(*f.own.camera, u"PreviousCameraMode") = f.own.usual, Field<Rotator>(machine, *f.own.usual, u"Rotation") = {};
            told(f.own, stop), f.action = &stop;
            return f;
        };
        {
            Fight f = stopped(1);
            Person &own = *f.own.a.p, &other = *f.other.a.p;
            Expect(stage_of(f.own) == 4 && busy_with(f.own) == f.action && status(*f.action) == ActionStatus::Busy && child_now_of(f.own) == kFail && child_now_of(f.other) == kFail && rate_of(f.own, kFail) == 1 && rate_of(f.other, kFail) == 1 && rate_of(f.own, kSuccess) == 7, "the player gets free");
            Expect(in(*f.own.camera, u"ActiveCameraMode") == f.own.usual && Field<Rotator>(machine, *f.own.usual, u"Rotation").yaw == 200 && Near(at(*f.own.camera, u"CameraBlendList", list(*f.own.camera, u"CameraBlendList").count - 1).Get<float>(u"BlendTime2Go"), 0.3f), "the camera looks as it did before");
            put(*other.mesh, u"IgnoreBlockingActors", own.person), put(*other.mesh, u"IgnoreBlockingActors", own.info);
            hears(f.own, kFail);
            Expect(done(f.own) && status(*f.action) == ActionStatus::Done && list(*own.mesh, u"IgnoreBlockingActors").count == 0 && list(*other.mesh, u"IgnoreBlockingActors").count == 1 && list(*own.person, u"m_NewActions").count == 0, "and both are in each other's way again");
            put(*own.mesh, u"IgnoreBlockingActors", other.person), busy_with(f.own) = f.action, count(*f.action, u"m_Status") = 2;
            Persons::LeaveCloseCombat(machine, own.state, *f.own.state);
            Expect(!in(*f.own.state, u"OtherPawn") && list(*own.mesh, u"MeshesToTick").count == 0 && list(*own.mesh, u"IgnoreBlockingActors").count == 0 && !yes(*other.mesh, u"bStopAnimate") && !yes(*other.mesh, u"bTickedFromOtherMeshComp") && status(*f.action) == ActionStatus::Done, "each has a frame of their own");
            yes(*other.mesh, u"bStopAnimate") = true, in(*f.own.state, u"OtherPawn") = other.person, Persons::LeaveCloseCombat(machine, own.state, *f.own.state);
            Expect(yes(*other.mesh, u"bStopAnimate"), "which is not changed twice");
            in(*f.own.state, u"OtherPawn") = nullptr;
            Expect(fails([&] { hears(f.own, kFail); }, "a fight with nobody"), "nobody gets free of nobody");
        }
        {
            Fight f = stopped(0);
            Person& own = *f.own.a.p;
            count(*own.person, u"HealthMax") = 77, vector(*own.person, u"Location") = { 3, 2, 1 };
            const bool lost = child_now_of(f.own) == kSuccess && child_now_of(f.other) == kSuccess;
            hears(f.own, kSuccess);
            ScriptObject* const death = list(*own.person, u"m_NewActions").count == 1 ? first_of(list(*own.person, u"m_NewActions")) : nullptr;
            const bool dies = death && yes(*death, u"bKill") && in(*death, u"Outer") == own.person && about(*death).Get<ScriptObject*>(u"m_Instigator") == own.person && about(*death).Get<int32_t>(u"m_Damage") == 77 && Near(about(*death).Get<Vector>(u"m_Location"), { 3, 2, 1 });
            Expect(lost && dies && done(f.own) && status(*f.action) == ActionStatus::Done, "or does not, and dies of it");
            Fight g = stopped(0, 1);
            Expect(fails([&] { hears(g.own, kSuccess); }, "like a doll"), "being thrown is not written yet");
        }
        {
            Fight f = pushing();
            ScriptObject& stop = make(u"SHGame.PawnActionStopCloseCombat");
            in(*f.own.camera, u"ActiveCameraMode") = f.own.usual, Field<Rotator>(machine, *f.own.usual, u"Rotation") = {}, in(*f.own.camera, u"PreviousCameraMode") = f.own.usual, told(f.own, stop);
            const bool stays = Field<Rotator>(machine, *f.own.usual, u"Rotation") == Rotator{};
            Fight g = pushing();
            in(*g.own.camera, u"PreviousCameraMode") = nullptr, told(g.own, make(u"SHGame.PawnActionStopCloseCombat"));
            Expect(stays && in(*g.own.camera, u"ActiveCameraMode") == g.own.contest, "a camera that shows something else is left alone, as is one that showed nothing before");
        }
        // Without all that it needs
        {
            const auto begins = [&](const std::function<void(Fight&)>& with) {
                Fight f{ holder(true), holder(false), nullptr };
                f.action = &against(f.other), with(f), ask(*f.own.a.p, *f.action);
                return f;
            };
            const Rotator none = Field<Rotator>(machine, *begins([&](Fight& f) { yes(*f.own.contest, u"bEnableContestCamera") = false; }).own.state, u"PrevCameraModeRotation");
            Fight plain = begins([&](Fight& f) { in(*f.other.a.p->person, u"m_ContestCameraMode") = nullptr; }), unseen = begins([&](Fight& f) { in(*f.own.a.p->mind, u"PlayerCamera") = nullptr; }), first = begins([&](Fight& f) { in(*f.own.camera, u"ActiveCameraMode") = nullptr; });
            Expect(none == Rotator{} && in(*plain.own.camera, u"ActiveCameraMode") == plain.own.usual && stage_of(plain.own) == 1 && stage_of(unseen.own) == 1 && in(*first.own.camera, u"ActiveCameraMode") == first.own.contest && Field<Rotator>(machine, *first.own.state, u"PrevCameraModeRotation") == Rotator{}, "not every fight is seen in its own way");
            Expect(fails([&] { begins([&](Fight& f) { in(*f.other.a.p->person, u"m_ContestCameraMode") = kind(u"SHGame.CameraModeMove"); }); }, "in an unusual way"), "another kind of view is refused");
            Expect(fails([&] { begins([&](Fight& f) { in(*f.action, u"m_Enemy") = nullptr; }); }, "a fight with nobody") && fails([&] { begins([&](Fight& f) { in(*f.other.a.p->person, u"Mesh") = nullptr; }); }, "a fight with nobody") &&
                       fails([&] { begins([&](Fight& f) { named(*f.other.ways.node, u"NodeName") = {}; }); }, "without animations") && fails([&] { begins([&](Fight& f) { named(*f.own.ways.node, u"NodeName") = {}; }); }, "without animations"),
                   "it needs two, and animations for both");
            Holder h = holder(true);
            Expect(fails([&] { Persons::EnterCloseCombat(machine, h.a.p->state, *h.state); }, "for no reason"), "and a reason");
            done(h) = false, yes(*h.state, u"bIsAttacker") = true, busy_with(h) = &against(h), in(*h.a.p->mesh, u"Owner") = nullptr;
            Persons::EnterCloseCombat(machine, h.a.p->state, *h.state);
            Expect(done(h) && !yes(*h.state, u"bIsAttacker") && stage_of(h) == 0, "a mesh of nobody is over at once");
            Fight seen = fight();
            Expect(at(*seen.own.camera, u"CameraBlendList", list(*seen.own.camera, u"CameraBlendList").count - 1).Get<float>(u"BlendTime2Go") == 0, "the view of a fight comes at once");
            Fight again = pushing();
            ScriptObject &before = make(u"SHGame.PawnActionStartCloseCombat"), &stop = make(u"SHGame.PawnActionStopCloseCombat");
            busy_with(again.own) = &before, count(before, u"m_Status") = 2, told(again.own, stop);
            Expect(status(before) == ActionStatus::Done && busy_with(again.own) == &stop, "the end of a fight is the end of what began it");
        }

        // ---- Another way of walking ----
        struct Walker
        {
            Actor a;
            ScriptObject *state = nullptr, *action = nullptr;
        };
        const auto walker = [&](float to, const char16_t* style = u"SHGame.LocomotionStyleStrafe") {
            Walker w{ able(u"SHGame.AnimStateLocomotionStyle", u"SHGame.PawnActionSetLocomotionStyle") };
            w.state = w.a.body, w.action = &make(u"SHGame.PawnActionSetLocomotionStyle"), in(*w.action, u"Style") = kind(style), in(*w.state, u"m_PrevState") = w.a.p->stand;
            vector(*w.a.p->person, u"BodyDirection") = towards(to);
            return w;
        };
        const auto turn_in = [&](Walker& w) { return Inside(machine, *w.state, u"LocoTurnInfo"); };
        const auto kind_of_turn = [&](Walker& w) -> uint8_t& { return turn_in(w).Get<uint8_t>(u"TurnState"); };
        const auto is_over = [&](Walker& w) -> bool& { return yes(*w.state, u"bTransitionFinished"); };
        const auto starts = [&](Walker& w) { in(*w.a.p->body, u"m_ActiveAction") = w.action, count(*w.action, u"m_Status") = 2, Persons::EnterLocomotionStyle(machine, w.a.p->state, *w.state); };
        const auto goes_on_for = [&](Walker& w, float seconds) { Persons::TickLocomotionStyle(machine, w.a.p->state, *w.state, seconds); };
        {
            Walker w = walker(100);
            Person& p = *w.a.p;
            starts(w);
            Expect(!is_over(w) && kind_of_turn(w) == 2 && Near(turn_in(w).Get<float>(u"TurnTime2Go"), 100 * 0.3f / 180) && byte(*p.mesh, u"RootMotionMode") == 3 && byte(*p.mesh, u"RootMotionRotationMode") == 1 && in(*p.mesh, u"LocomotionStyle") == kind(u"SHGame.LocomotionStyleWalk"), "who will walk with the legs to the side turns to where the body points first");
            StatesHearOfEnd(machine, p.state, *p.mesh, *p.body, *p.stands, *p.still);
            Persons::LocomotionStyleHearsOfEnd(machine, p.state, *w.state, *p.body, *p.stands, *p.still);
            const bool waits = !is_over(w);
            Persons::LocomotionStyleHearsOfEnd(machine, p.state, *w.state, *p.body, *p.stands, *p.turns[4]);
            Expect(waits && is_over(w), "until that animation ends");
            is_over(w) = false, kind_of_turn(w) = 0, Persons::LocomotionStyleHearsOfEnd(machine, p.state, *w.state, *p.body, *p.stands, *p.turns[4]);
            Expect(!is_over(w), "which means nothing if nobody turns");
            Persons::LeaveLocomotionStyle(machine, p.state, *w.state);
            Expect(byte(*p.mesh, u"RootMotionMode") == 2 && byte(*p.mesh, u"RootMotionRotationMode") == 0 && status(*w.action) == ActionStatus::Done && in(*p.mesh, u"LocomotionStyle") == kind(u"SHGame.LocomotionStyleStrafe"), "then they walk that way");
            in(*p.body, u"m_ActiveAction") = nullptr, in(*p.mesh, u"LocomotionStyle") = kind(u"SHGame.LocomotionStyleWalk"), Persons::LeaveLocomotionStyle(machine, p.state, *w.state);
            Expect(in(*p.mesh, u"LocomotionStyle") == kind(u"SHGame.LocomotionStyleWalk"), "not without having been asked");
        }
        {
            Walker small = walker(20), moves = walker(20), straight = walker(0), back = walker(100, u"SHGame.LocomotionStyleBlock"), from_walk = walker(100), strafing = walker(100), nothing = walker(100), still = walker(100);
            starts(small), wish(*moves.a.p) = { 1, 0, 0 }, starts(moves), starts(straight), starts(back), in(*from_walk.state, u"m_PrevState") = from_walk.a.p->move, starts(from_walk);
            in(*strafing.a.p->mesh, u"LocomotionStyle") = kind(u"SHGame.LocomotionStyleStrafe"), starts(strafing), in(*nothing.action, u"Style") = nullptr, starts(nothing), named(*still.a.p->stands, u"NodeName") = {}, starts(still);
            Expect(!is_over(small) && kind_of_turn(small) == 5 && Near(turn_in(small).Get<float>(u"TurnTime2Go"), 20 * 0.3f / 180), "a small turn is made without an animation");
            Expect(is_over(moves) && kind_of_turn(moves) == 5 && is_over(straight) && kind_of_turn(straight) == 0 && is_over(back) && is_over(from_walk) && is_over(strafing) && is_over(nothing) && is_over(still), "and no turn is needed otherwise");
            goes_on_for(small, 0.01f);
            const bool on = !is_over(small);
            goes_on_for(small, 1);
            Expect(on && is_over(small) && Near(turn_of(*small.a.p->person, u"Rotation"), 20 * 65536 / 360.0f, 2), "it goes on until it is made");
            Walker nowhere = walker(100);
            in(*nowhere.state, u"m_PrevState") = nullptr;
            Expect(fails([&] { starts(nowhere); }, "from nowhere"), "it comes from somewhere");
        }
        // Without a turn: until standing is seen
        {
            const auto sees = [&](const char16_t* child, float weight, float to, const char16_t* style = u"SHGame.LocomotionStyleBlock", bool other = false) {
                Walker w = walker(100, style);
                Person& p = *w.a.p;
                in(*p.body, u"m_ActiveAction") = w.action, kind_of_turn(w) = 0, is_over(w) = false;
                other ? PlayOnBranch(machine, p.state, *p.moves, 0, 0.2f) : PlayOnBranch(machine, p.state, *p.stands, ChildNamed(machine, *p.stands, name(child)), 0.2f);
                top(*p.body).Get<float>(u"BlendWeight") = weight, top(*p.body).Get<float>(u"TargetWeight") = to;
                goes_on_for(w, 0.01f);
                return std::tuple{ is_over(w), top(*p.body).Get<int32_t>(u"LinkIndex"), top(*p.body).Get<float>(u"BlendTime"), int32_t(kind_of_turn(w)) };
            };
            const auto partly = sees(u"Stand", 0.5f, 1), fully = sees(u"Stand", 1, 1), goes_away = sees(u"Stand", 1, 0), elsewhere = sees(u"Stand", 0.5f, 1, u"SHGame.LocomotionStyleBlock", true), turns_now = sees(u"Stand", 1, 1, u"SHGame.LocomotionStyleStrafe");
            Expect(!std::get<0>(partly) && std::get<0>(fully) && !std::get<0>(goes_away) && std::get<0>(elsewhere) && !std::get<0>(turns_now) && std::get<3>(turns_now) == 2, "it waits until they stand, and then turns if it has to");
            const auto turning_half = sees(u"Turn", 0.5f, 1), turned_whole = sees(u"Turn", 1, 1);
            Expect(!std::get<0>(turning_half) && std::get<1>(turning_half) == 1 && !std::get<0>(turned_whole) && std::get<1>(turned_whole) == 0 && Near(std::get<2>(turned_whole), 0.25f), "after a turn they stand first");
            Walker none = walker(100);
            is_over(none) = false, ResizeArray(ElementOf(machine, *none.a.p->body, u"ActiveChild"), list(*none.a.p->body, u"ActiveChild"), 0), goes_on_for(none, 0.01f);
            Walker nobody = walker(100);
            is_over(nobody) = false, in(*nobody.a.p->mesh, u"Owner") = nullptr, goes_on_for(nobody, 0.01f);
            Expect(is_over(none) && is_over(nobody), "nothing to see is over at once");
        }
        {
            const auto asked_for = [&](const char16_t* cls) {
                Walker w = walker(100);
                is_over(w) = false;
                ScriptObject& action = make(cls);
                const bool taken = Persons::LocomotionStyleTakes(machine, w.a.p->state, *w.state, &action);
                return taken || status(action) != ActionStatus::New ? -1 : int(is_over(w));
            };
            Expect(asked_for(u"SHGame.PawnActionDamage") == 1 && asked_for(u"SHGame.PawnActionStartStun") == 1 && asked_for(u"SHGame.PawnActionStartCloseCombat") == 1 && asked_for(u"SHGame.PawnActionActionPointUse") == 1 && asked_for(u"SHGame.PawnActionMove") == 0, "a blow does not wait for it, all else does");
            Walker w = walker(100);
            Expect(fails([&] { Persons::LocomotionStyleTakes(machine, w.a.p->state, *w.state, nullptr); }, "is asked to do nothing"), "nothing is no action");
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
