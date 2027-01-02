// People made for the tests of characters (no game data): what the packages of the title have for them, and somebody on the ground with two stages
// of animations.
#pragma once

#include "aims.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "character_parts.h"
#include "character_states.h"
#include "components.h"
#include "doors.h"
#include "effect_words.h"
#include "particles.h"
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

    // An event in script code that does nothing but ask a function in C++, with all that it is given
    std::function<void(Code&, const std::vector<Member>&)> Passes(const char* native)
    {
        return [native](Code& c, const std::vector<Member>& v) {
            const bool answers = !v.empty() && (v.back().flags & kResult);
            if (answers)
                c.Do(Op::Return);
            c.Do(Op::VirtualFunction), c.maker.PutName(c.bytes, native);
            for (size_t i = 0; i < v.size() - answers; i++)
                c.Variable(Op::LocalVariable, v[i].object);
            c.Do(Op::EndOfParameters);
            if (!answers)
                c.Do(Op::Return).Do(Op::Nothing);
        };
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
        words.Structure("Double", "whole: A B");
        cls("Object", 0, "one: Outer ObjectArchetype Class name: Name Double: ObjectFlags", root);
        words.Structure("Quat", "real: X Y Z W"), words.Structure("BoneAtom", "Quat: Rotation Vector: Translation real: Scale"), words.Structure("Range", "real: X Y"), words.Structure("Vector2D", "real: X Y");
        words.Structure("Plane", "real: X Y Z W"), words.Structure("Matrix", "Plane: XPlane YPlane ZPlane WPlane"), words.Structure("BoxSphereBounds", "Vector: Origin BoxExtent real: SphereRadius");
        words.Structure("LightingChannelContainer", "flag: bInitialized Static Dynamic CompositeDynamic Unnamed#2 Unnamed#3 Unnamed#4 Unnamed#5 Unnamed#6 Unnamed#7 Flashlight"), words.Structure("BasedPosition", "one: Base Vector: Position CachedBaseLocation Rotator: CachedBaseRotation Vector: CachedTransPosition");
        words.Structure("Child", "name: Name one: Anim real: Weight BlendWeight flag: bIsAdditive"), words.Structure("Notice", "one: Notify real: Time Duration name: Comment");
        words.Structure("Guid", "whole: A B C D"), words.Structure("Linkup", "Guid: SkelMeshLinkupRUID wholes: BoneToTrackTable");
        words.Structure("Chance", "real: Chance BlendInTime LastPosition byte: LoopCountMin LoopCountMax LoopCount Range: PlayRateRange flag: bStillFrame");
        words.Structure("Group", "things: SeqNodes one: SynchMaster NotifyMaster name: GroupName real: RateScale SynchPctPosition"), words.Structure("Controls", "name: BoneName one: ControlHead");
        words.Structure("Number", "name: ParameterName real: ParameterValue"), words.Structure("Painted", "name: ParameterName one: ParameterValue"), words.Structure("LinearColor", "real: R G B A"), words.Structure("Coloured", "name: ParameterName LinearColor: ParameterValue");
        words.Structure("Timer", "flag: bLoop bPaused name: FuncName real: Rate Count TimerTimeDilation one: TimerObj"), words.Structure("Channels", "flag: Default Nothing Pawn Vehicle BlockingVolume DeadPawn");
        const int32_t actor = With(m, build, words, "Actor", root,
                                   "list-Timer: Timers name: Tag byte: TickGroup flag: bScriptInitialized bRouteBeginPlayEvenIfStatic bTicked bNetTemporary bShouldBaseAtStartup real: CreationTime one: Owner Base BaseSkelComponent CollisionComponent PhysicsVolume PendingTouch WorldInfo Instigator parts: Components things: Attached AllComponents Touching Children GeneratedEvents LatentActions "
                                   "real: CustomTimeDilation Vector: Location RelativeLocation Velocity Acceleration AngularVelocity Floor DrawScale3D PrePivot flag: bStatic bHidden bOnlyOwnerSee bDeleteMe bNoDelete bNetDirty bMovable bWorldGeometry bHardAttach bIgnoreBaseRotation "
                                   "bCollideActors bCollideWorld bCollideWhenPlacing bBlockActors bNoEncroachCheck bCollideAsEncroacher bIgnoreEncroachers bPushedByEncroachers bJustTeleported bPendingDelete bIsMoving bTickIsDisabled bShadowParented "
                                   "bAlwaysEncroachCheck bForceNetUpdate bStationary bProjTarget bCollideComplex bMoveIgnoresDestruction bForceOctreeSNFilter bComponentOutsideWorld bIgnoreRigidBodyPawns bTearOff bCanStepUpOn BlockRigidBody "
                                   "name: BaseBoneName Rotator: Rotation RelativeRotation byte: Physics RemoteRole Role CollisionType ReplicatedCollisionType real: DrawScale LastRenderTime flag: bPhysRigidBodyOutOfWorldCheck bKillDuringLevelTransition bCallRigidBodyWakeEvents bRigidBodyWasAwake Rotator: RotationRate",
                                   { silent("GainedChild", "one: Other"), silent("LostChild", "one: Other"), silent("ReceivedNewEvent", "one: Evt"), Task{ "EncroachingOn", "one: Other", "flag: ReturnValue", false, [](Code& c, const auto&) { c.Do(Op::Return).Do(Op::True); }, false }, silent("OnWakeRBPhysics", ""), silent("OnSleepRBPhysics", ""), Task{ "FellOutOfWorld", "one: dmgType", "" }, silent("PreBeginPlay", ""), silent("PostBeginPlay", ""), silent("SetInitialState", ""), silent("Touch", "one: Other OtherComp Vector: HitLocation HitNormal"), silent("UnTouch", "one: Other"), silent("PawnLeavingVolume", "one: Other"), silent("PawnEnteredVolume", "one: Other"), silent("ActorLeavingVolume", "one: Other"), silent("ActorEnteredVolume", "one: Other"), silent("HeadVolumeChange", "one: NewHeadVolume"), silent("OnAnimEnd", "one: SeqNode real: PlayedTime ExcessTime"), silent("OnAnimPlay", "one: SeqNode"), silent("PhysicsChangedFor", "one: Other"), silent("BaseChange", ""), silent("Attach", "one: Other"), silent("Detach", "one: Other"), silent("PhysicsVolumeChange", "one: NewVolume"), silent("Falling", ""), silent("PostInitAnimTree", "one: SkelComp"), silent("AnimTreeUpdated", "one: SkelMesh"), silent("PreBeginPlay", ""), silent("PostBeginPlay", ""), silent("SetInitialState", ""), silent("Destroyed", ""), silent("CollisionChanged", ""), silent("SpawnedByKismet", ""), silent("EndState", "name: NextStateName"), Task{ "GetFaceFXAudioComponent", "", "one: ReturnValue" } });
        cls("CameraActor", actor, "real: FOVAngle"), cls("Emitter", actor, "one: ParticleSystemComponent flag: bPostUpdateTickGroup");
        With(m, build, words, "WorldInfo", actor, "name: CommittedPersistentLevelName flag: bStartup bIsMenuLevel bRequestedBlockOnAsyncLoading text: EngineVersion MinNetVersion ComputerName one: MyFractureManager one: NavigationPointList CoverList PylonList byte: NetMode real: TimeSeconds RealTimeSeconds AudioTimeSeconds DeltaSeconds RBPhysicsGravityScaling WorldGravityZ GlobalGravityZ DefaultGravityZ KillZ SoftKill TerminalVelocity flag: bBegunPlay bSoftKillZ bWaterVolume one: KillZDamageType Game ControllerList PawnList MyEmitterPool MyDecalManager WorldPostProcessChain Vector: ZoneVelocity things: StreamingLevels PortalVolumes names: PreparingLevelNames one: Pauser text: NextURL byte: NextTravelType real: PauseDelay NextSwitchCountdown TimeDilation flag: bDropDetail bAggressiveLOD",
             { Task{ "NotifyMatchStarted", "flag: bShouldActivateLevelStartupEvents bShouldActivateLevelBeginningEvents bShouldActivateLevelLoadedEvents", "" }, Task{ "PrepareMapChange", "names: LevelNames", "" }, Task{ "IsPreparingMapChange", "", "flag: ReturnValue" }, Task{ "IsMapChangeReady", "", "flag: ReturnValue" }, Task{ "CancelPendingMapChange", "", "" }, Task{ "CommitMapChange", "", "" } });
        words.Structure("OwnStores", "one: PlayerOwner things: DataStores");
        With(m, build, words, "DataStoreClient", root, "things: GlobalDataStores list-OwnStores: PlayerDataStores", { Task{ "FindDataStore", "name: Tag one: Player", "one: ReturnValue" }, Task{ "RegisterDataStore", "one: Store Player", "flag: ReturnValue" }, Task{ "UnregisterDataStore", "one: Store", "flag: ReturnValue" }, Task{ "FindPlayerDataStoreIndex", "one: Player", "whole: ReturnValue" } });
        const int32_t store = With(m, build, words, "UIDataStore", root, "name: Tag", { silent("Registered", "one: Player"), silent("Unregistered", "one: Player") });
        cls("UIDataStore_Images", store, ""), cls("UIDataStore_GameResource", store, "");
        const int32_t provider = With(m, build, words, "UIDataProvider", root, "things: ComplexPropertyTypes delegate: __CanSupportComplexPropertyType__Delegate", { Task{ "GetProviderFieldType", "text: DataTag byte: out_ProviderFieldType", "flag: ReturnValue" } });
        {
            constexpr uint64_t kTold = 0x40000000; // of a variable that the interface may show
            const int32_t range = t.Structure("UIRangeData", { Real("CurrentValue") }, cls("UIRoot", root, "")), who = t.Structure("UniqueNetId", { Whole("Uid") }, cls("OnlineSubsystem", root, "one: PlayerInterface")), pair = t.Structure("TwoNumbers", { Whole("A"), Whole("B") });
            const auto told = [&](Member v) { return v.flags |= kTold, v; };
            t.Class("ToldThings", root, { told(Whole("Score")), Whole("Secret"), told({ "Range", "StructProperty", 0, range }), told({ "Who", "StructProperty", 0, who }), told({ "Two", "StructProperty", 0, pair }), told(t.Things("Others")), told(t.List("Tellers", "ObjectProperty", provider)),
                                          told(One("Teller", provider)), told(One("Friend", root)), told({ "Three", "IntProperty", 0, 0, 0, 3 }), told(t.List("Ranges", "StructProperty", range)) });
            cls("PlayerOwnerDataProvider", provider, "one: DataSource PlayerData");
        }
        With(m, build, words, "UIDynamicDataProvider", provider, "one: DataClass DataSource", { Task{ "BindProviderInstance", "one: Source", "flag: ReturnValue" }, Task{ "UnbindProviderInstance", "", "flag: ReturnValue" }, silent("ProviderInstanceBound", "one: Source"), silent("ProviderInstanceUnbound", "one: Source") });
        With(m, build, words, "GameInfo", actor, "delegates: Pausers one: MyAutoTestManager", { Task{ "SetGameType", "text: MapName Options Portal", "one: ReturnValue", false, Passes("KindOfGame"), false }, Task{ "KindOfGame", "text: MapName Options Portal", "one: ReturnValue" }, Task{ "InitGame", "text: Options ErrorMessage", "", false, Passes("Inits"), false }, Task{ "Inits", "text: Options ErrorMessage", "" },
             Task{ "Login", "text: Portal Options Double: UniqueId text: ErrorMessage", "one: ReturnValue", false, Passes("LetsIn"), false }, Task{ "LetsIn", "text: Portal Options Double: UniqueId text: ErrorMessage", "one: ReturnValue" }, Task{ "PostLogin", "one: NewPlayer", "", false, Passes("IsIn"), false }, Task{ "IsIn", "one: NewPlayer", "" }, Task{ "GetNextPlayerID", "", "whole: ReturnValue" }, silent("ClearPause", ""), Task{ "GameEnding", "", "", false, Passes("Ends"), false }, Task{ "Ends", "", "" }, silent("PreCommitMapChange", "text: PreviousMapName NextMapName"), silent("PostCommitMapChange", ""), Task{ "ForceClearUnpauseDelegates", "one: PauseActor", "" } }), cls("PortalTeleporter", actor, ""), cls("DmgType_Fell", root, ""), cls("StaticMeshCollectionActor", actor, ""), cls("Terrain", actor, "");
        words.Structure("CurveKey", "real: InVal Vector: OutVal ArriveTangent LeaveTangent byte: InterpMode"), words.Structure("CurveOfKeys", "list-CurveKey: Points byte: InterpMethod"), words.Structure("RootCurve", "name: AnimName CurveOfKeys: Curve real: MaxCurveTime");
        cls("SkeletalMeshActor", actor, "one: SkeletalMeshComponent");
        With(m, build, words, "Pawn", actor, "flag: bPushesRigidBodies bRootMotionFromInterpCurve bLockDesiredRotation bDesiredRotationSet bUnlockWhenReached Rotator: DesiredRotation RootCurve: RootMotionInterpCurve real: RootMotionInterpRate RootMotionInterpCurrentTime LastValidAnchorTime Vector: RootMotionInterpCurveLastValue one: NextPawn Anchor LastAnchor PhysicsPushBody Controller Mesh CylinderComponent PreRagdollCollisionComponent HeadVolume PhysicsPushBody real: RBPushStrength BaseEyeHeight EyeHeight MaxStepHeight WalkableFloorZ LedgeCheckThreshold UncrouchTime CrouchHeight CrouchRadius AvgPhysicsTime GroundSpeed AccelRate JumpZ "
                           "AirControl flag: bForceFloorCheck bCrawler bIsCrouched bWantsToCrouch bCanCrouch bTryToUncrouch bSimulateGravity bLimitFallAccel bForceRMVelocity bForceRegularVelocity bDirectHitWall byte: WalkingPhysics whole: Health "
                           "FailedLandingCount Vector: RMVelocity whole: HealthMax",
             { Task{ "InitRagdoll", "", "flag: ReturnValue" }, Task{ "TermRagdoll", "", "flag: ReturnValue" }, Task{ "SetAnchor", "one: NewAnchor", "" } });
        const int32_t controller = With(m, build, words, "Controller", actor, "one: NextController MoveTarget CurrentPath NextRoutePath things: RouteCache one: Pawn whole: PlayerNum real: MinHitWall MoveTimer flag: bIsPlayer bNotifyApex bNotifyFallingHitWall bNotifyPostLanded BasedPosition: DestinationPosition FocalPosition Rotator: OldBasedRotation", { { "SetFocalPoint", "Vector: FP flag: bOffsetFromBase", "" } });
        words.Structure("ToActor", "one: Actor Guid: Guid"), words.Structure("InTree", "whole: Dummy"), words.Structure("PointInTree", "InTree: OctreeNode"), cls("NavigationPoint", actor, "one: AnchoredPawn nextNavigationPoint CylinderComponent real: LastAnchoredPawnTime things: PathList list-ToActor: Volumes Guid: NavGuid PointInTree: NavOctreeObject flag: bHasCrossLevelPaths bMayCausePain"),
            cls("ReachSpec", root, "InTree: NavOctreeObject one: Start ToActor: End flag: bAddToNavigationOctree bDisabled"), cls("TextureRenderTarget2D", root, "whole: SizeX SizeY byte: Format flag: bForceLinearGamma"), cls("Subsystem", root, "");
        const int32_t streaming = cls("LevelStreaming", root, "name: PackageName one: LoadedLevel Vector: Offset OldOffset flag: bHasUnloadRequestPending bHasLoadRequestPending bIsVisible bHasBeenAddedToWorld bShouldBeLoaded bShouldBeVisible bIsRequestingUnloadAndRemoval bShouldBlockOnLoad");
        cls("LevelStreamingAlwaysLoaded", streaming, "flag: bIsProceduralBuildingLODLevel"),
            cls("LevelStreamingKismet", streaming, ""), cls("LevelStreamingPersistent", streaming, ""), words.Structure("Address", "text: Protocol Host Map Portal whole: Port Valid texts: Op"), words.Structure("NextState", "name: PackageName flag: bShouldBeLoaded bShouldBeVisible"), words.Structure("NextChapter", "text: ChapterName flag: bIsDirty bShowLoadingScreen"),
            cls("GameEngine", root, "Address: LastURL NextURL NextChapter: PendingChapter list-NextState: PendingLevelStreamingStatusUpdates things: ObjectReferencers flag: bWorldWasLoadedThisTick LoadMapInProgress bAsyncChapterLoads names: LevelsToLoadForPendingMapChange PackagesToFullyLoad things: LoadedLevelsForPendingMapChange GamePlayers text: PendingMapChangeFailureDescription TransitionDescription TransitionGameType byte: TransitionType flag: bShouldCommitPendingMapChange one: GameViewport SubsystemManager OnlineSubsystem DefaultPhysMaterial DefaultPostProcess text: DefaultPostProcessName flag: bUseSound HACK_UseTickFrequency bUseBackgroundLevelStreaming real: TimeBetweenPurgingPendingKillObjects text: TravelURL byte: TravelType flag: bAreConstraintsDirty");
        With(m, build, words, "PlayerController", controller, "one: Player OnlineSub PlayerCamera PlayerInput ViewTarget PlayerReplicationInfo CheatManager NavigationHandle flag: bCheckSoundOcclusion byte: NetPlayerIndex", { Task{ "ClientPlayForceFeedbackWaveform", "one: FFWaveform FFWaveformInstigator", "" }, silent("ServerUpdateLevelVisibility", "name: PackageName flag: bIsVisible"), Task{ "InitInputSystem", "", "", false, Passes("Hears"), false }, Task{ "SpawnPlayerCamera", "", "", false, Passes("Sees"), false }, Task{ "ReceivedPlayer", "", "", false, Passes("IsPlayed"), false }, silent("ClientUpdateLevelStreamingStatus", "name: PackageName flag: bNewShouldBeLoaded bNewShouldBeVisible bNewShouldBlockOnLoad"), Task{ "CauseEvent", "name: Which", "", false, Passes("Causes"), false }, Task{ "Causes", "name: Which", "" }, Task{ "ClientTravel", "text: URL byte: TravelType flag: bSeamless", "" }, Task{ "Hears", "", "" }, Task{ "Sees", "", "" }, Task{ "IsPlayed", "", "" } }), (words.Structure("ColoursOf", "things: LUTTextures reals: LUTWeights"), words.Structure("SeenAs", "one: ColorGrading_LookupTable ColoursOf: ColorGradingLUT"), words.Structure("SeenIn", "one: LastVolumeUsed SeenAs: LastSettings")), With(m, build, words, "LocalPlayer", root, "one: Actor ViewportClient PlayerPostProcess things: PlayerPostProcessChains whole: ControllerId SeenIn: CurrentPPInfo LevelPPInfo SeenAs: OverridePPDeltaSettings PostProcessSettingsOverride flag: bSentSplitJoin bOverridePostProcessSettings", { Task{ "GetNickname", "", "text: ReturnValue", false, Passes("NameOfPlayer") }, Task{ "NameOfPlayer", "", "text: ReturnValue" }, Task{ "GetUniqueNetId", "", "Double: ReturnValue", false, Passes("NumberOfPlayer") }, Task{ "NumberOfPlayer", "", "Double: ReturnValue" } }), With(m, build, words, "GameViewportClient", root, "one: UIController ViewportConsole things: GlobalInteractions flag: bUIMouseCaptureOverride", { silent("GameSessionEnded", ""), silent("Tick", "real: Seconds"), silent("LayoutPlayers", ""), Task{ "SetProgressMessage", "byte: Kind text: Message Title", "", false, Passes("Says"), false }, Task{ "Says", "byte: Kind text: Message Title", "" } }), With(m, build, words, "Interaction", root, "real: Told", { Task{ "Tick", "real: Seconds", "", false, Passes("Turns"), false }, Task{ "Turns", "real: Seconds", "" } }), cls("PlayerInput", root, "real: RawJoyRight"), cls("DefaultPhysicsVolume", cls("PhysicsVolume", With(m, build, words, "Volume", actor, "flag: bProcessAllActors one: Brush", { silent("ProcessActorSetVolume", "one: Other") }), "whole: Priority real: DamagePerSec flag: bPhysicsOnContact one: DamageType BrushComponent real: RigidBodyDamping MaxDampingForce Vector: ZoneVelocity"), ""), cls("AIController", controller, "");
        const int32_t component = cls("ActorComponent", root, "name: TemplateName"), shape = With(m, build, words, "PrimitiveComponent", component,
                                  "one: Owner FogVolumeComponent LightEnvironment PreviousLightEnvironment ShadowParent BodyInstance PhysMaterialOverride Matrix: LocalToWorld CachedParentToWorld BoxSphereBounds: Bounds Vector: Translation Scale3D Rotator: Rotation "
                                  "LightingChannelContainer: LightingChannels real: Scale BoundsScale LocalToWorldDeterminant CachedMaxDrawDistance MaxDrawDistance LastRenderTime whole: Scene TranslucencySortPriority things: DecalList DecalsToReattach byte: TickGroup "
                                  "flag: HiddenGame bEnableLineCheckWithBounds bAttached bNeedsReattach bNeedsUpdateTransform bAllowAmbientOcclusion CollideActors BlockActors BlockRigidBody BlockZeroExtent BlockNonZeroExtent AlwaysCheckCollision AbsoluteTranslation AbsoluteRotation AbsoluteScale bAcceptsLights bAcceptsDecals "
                                  "bUsePrecomputedShadows bDontForceEnableDynamicChannel bHasExplicitShadowParent CastShadow bCastDynamicShadow bWasSNFiltered CanStepUpOn bDisableAllRigidBody bNotifyRigidBodyCollision bIgnoreOwnerHidden bCastHiddenShadow bAcceptsStaticDecals bAcceptsDynamicDecals bAllowDecalAutomaticReAttach byte: RBChannel DetailMode Channels: RBCollideWithChannels",
                                  { Task{ "SetRBLinearVelocity", "Vector: NewVel flag: bAddToCurrent", "" }, Task{ "SetRBAngularVelocity", "Vector: NewAngVel flag: bAddToCurrent", "" }, Task{ "SetNotifyRigidBodyCollision", "flag: bNewNotify", "" }, Task{ "AddImpulse", "Vector: Impulse Position name: BoneName flag: bVelChange", "" },
                                    Task{ "RigidBodyIsAwake", "name: BoneName", "flag: ReturnValue" }, Task{ "SetActorCollision", "flag: NewCollideActors NewBlockActors NewAlwaysCheck", "" } });
        words.Structure("Tint", "byte: B G R A"), words.Structure("LightChannels", "flag: Dynamic");
        cls("SpotLightComponent", cls("PointLightComponent", cls("LightComponent", root, "one: Owner Function LightEnvironment whole: LightListIndex flag: bEnabled bAttached bNeedsReattach bNeedsUpdateTransform CastShadows CastDynamicShadows bForceDynamicLight bCastCompositeShadow bAffectCompositeShadowDirection bUseVolumes bHasLightEverBeenBuiltIntoLightMap Guid: LightGuid LightmapGuid LightChannels: LightingChannels whole: Scene Tint: LightColor real: Brightness byte: TickGroup"),
                                          "Vector: Translation real: Radius FalloffExponent ShadowFalloffExponent"), "Rotator: Rotation real: InnerConeAngle OuterConeAngle"), cls("LightFunction", root, "one: SourceMaterial"), cls("Light", actor, ""), cls("CameraActor", actor, "");
        cls("SceneCaptureDepthComponent", component, "one: Owner PostProcess whole: Scene FrustumSize flag: bAttached bNeedsReattach bNeedsUpdateTransform bEnabled bEnablePostProcess bForceUpdate bUpdateMatrices bUseOrthogonalProjection AbsoluteTranslation "
                                                                    "AbsoluteRotation real: FrameRate NearPlane FarPlane FieldOfView LastUpdateTime Vector: Translation Rotator: Rotation Matrix: ViewMatrix ProjMatrix");
        words.Structure("Copy", "Vector: Location XAxis YAxis ZAxis Scale CustomShaderParameter real: DistanceFactorSquared flag: bUseInstancedMeshAsBillboard bUseZRotationOnly"), words.Structure("Triple", "real: R G B");
        cls("FoliageComponent", shape, "list-Copy: LitInstances one: InstanceStaticMesh Material real: MaxDrawRadius Vector: MaxScale MinScale Triple: SimpleStaticLightingScale DirectionalStaticLightingScale flag: bSelectable bAcceptsDecalsDuringGameplay bAcceptsFoliage bForceDirectLightMap bAcceptsDynamicLights CanBlockCamera bDontUseFoliageLCI");
        cls("ParticleEmitter", root, "things: LODLevels"), cls("ParticleLODLevel", root, "flag: bEnabled things: Modules one: RequiredModule"), cls("ParticleModule", root, "one: Material"), cls("ParticleModuleMeshMaterial", root, "");
        words.Structure("Room", "Vector: Min Max byte: IsValid"), words.Structure("FlarePart", "flag: bIsEnabled things: LFMaterials"), words.Structure("ShownPart", "things: ElementMaterials");
        cls("LensFlare", root, "byte: ReflectionsDPG FlarePart: SourceElement list-FlarePart: Reflections real: OuterCone InnerCone ConeFudgeFactor Radius flag: bUseFixedRelativeBoundingBox Room: FixedRelativeBoundingBox"),
            cls("LensFlareComponent", shape, "byte: DepthPriorityGroup one: Template flag: bAutoActivate bIsActive real: OuterCone InnerCone ConeFudgeFactor Radius list-ShownPart: Materials");
        With(m, build, words, "InterpActor", actor, "one: StaticMeshComponent LightEnvironment", { Task{ "SetShadowParentOnAllAttachedComponents", "", "" } });
        cls("FogVolumeDensityInfo", actor, "one: AutomaticMeshComponent"), cls("FogVolumeConstantDensityComponent", cls("FogVolumeDensityComponent", component, "one: Owner FogMaterial DefaultFogVolumeMaterial LinearColor: SimpleLightColor things: FogVolumeActors flag: bEnabled bAttached bNeedsReattach bNeedsUpdateTransform whole: Scene byte: TickGroup"), "");
        words.Structure("Colour", "real: R G B A"), cls("DynamicLightEnvironmentComponent", cls("LightEnvironmentComponent", root, "things: AffectedComponents one: Owner flag: bEnabled bAttached bNeedsReattach bNeedsUpdateTransform whole: Scene byte: TickGroup"),
            "flag: bDynamic bRequiresNonLatentUpdates bSynthesizeSHLight bCastShadows bCompositeShadowsFromDynamicLights bSynthesizeDirectionalLight bForceAllowLightEnvSphericalHarmonicLights byte: LightShadowMode whole: ShadowFadeResolution "
            "Colour: AmbientGlow MaxModulatedShadowColor AmbientShadowColor "
            "real: InvisibleUpdateTime MinTimeBetweenFullUpdates ModShadowFadeoutTime ModShadowFadeoutExponent LightDistance ShadowDistance LightingBoundsScale MinShadowAngle LightDesaturation BouncedLightingFactor DominantShadowTransitionStartDistance "
            "DominantShadowTransitionEndDistance"),
            words.Structure("Ball", "Matrix: TM real: Radius flag: bNoRBCollision"), words.Structure("Box", "Matrix: TM real: X Y Z flag: bNoRBCollision"), words.Structure("Capsule", "Matrix: TM real: Radius Length flag: bNoRBCollision"), words.Structure("Hull", "list-Vector: VertexData"),
            words.Structure("Geometry", "list-Ball: SphereElems list-Box: BoxElems list-Capsule: SphylElems list-Hull: ConvexElems flag: bSkipCloseAndParallelChecks"), words.Structure("Pointer", "whole: Dummy"),
            cls("RB_BodySetup", root, "flag: bBlockZeroExtent bBlockNonZeroExtent name: BoneName Geometry: AggGeom Vector: COMNudge flag: bFixed bNoCollision bAlwaysFullAnimWeight bEnableContinuousCollisionDetection real: MassScale one: PhysMaterial"),
            cls("PhysicsAsset", root, "things: BodySetup ConstraintSetup one: DefaultInstance wholes: BoundsBodies"), cls("PhysicalMaterial", root, "real: Friction Restitution Density LinearDamping AngularDamping one: Parent PhysicalMaterialProperty"),
            cls("RB_BodyInstance", root, "whole: BodyIndex SceneIndex Vector: Velocity PreviousVelocity Pointer: BodyData BoneSpring BoneSpringKinActor flag: bEnableCollisionResponse bPushBody bForceUnfixed bEnableBoneSpringLinear bEnableBoneSpringAngular bInstanceAlwaysFullAnimWeight bDisableOnOverextension bTeleportOnOverextension bUseKinActorForBoneSpring bMakeSpringToBaseCollisionComponent "
                                             "real: ContactReportForceThreshold InstanceMassScale InstanceDampingScale CustomGravityFactor BoneLinearSpring BoneLinearDamping BoneAngularSpring BoneAngularDamping one: OwnerComponent PhysMaterialOverride"),
            cls("RB_ConstraintInstance", root, "whole: ConstraintIndex SceneIndex Pointer: ConstraintData DummyKinActor Quat: AngularPositionTarget flag: bTerminated bLinearXPositionDrive bLinearXVelocityDrive bLinearYPositionDrive bLinearYVelocityDrive bLinearZPositionDrive bLinearZVelocityDrive bSwingPositionDrive bSwingVelocityDrive "
                                                 "bTwistPositionDrive bTwistVelocityDrive real: AngularDriveSpring AngularDriveDamping AngularDriveForceLimit one: Owner OwnerComponent"),
            words.Structure("Freedom", "byte: bLimited real: LimitSize"), cls("RB_ConstraintSetup", root, "name: ConstraintBone1 ConstraintBone2 Vector: Pos1 PriAxis1 SecAxis1 Pos2 PriAxis2 SecAxis2 Freedom: LinearXSetup LinearYSetup LinearZSetup "
                                               "flag: bLinearLimitSoft bLinearBreakable bSwingLimited bTwistLimited bSwingLimitSoft bTwistLimitSoft bAngularBreakable bIsPulley bIsFixed real: Swing1LimitAngle Swing2LimitAngle TwistLimitAngle"),
            With(m, build, words, "PhysicsAssetInstance", root, "things: Bodies Constraints whole: RootBodyIndex flag: bInitBodies real: LinearSpringScale LinearDampingScale LinearForceLimitScale AngularSpringScale AngularDampingScale AngularForceLimitScale one: Owner", { Task{ "SetAllBodiesFixed", "flag: bNewFixed", "" } }), cls("CylinderComponent", shape, "real: CollisionRadius CollisionHeight"), cls("FluidSurfaceComponent", shape, "real: FluidWidth FluidHeight one: FluidMaterial");
        cls("SkeletalMesh", root, "flag: bEnableClothLineChecks bUseSimpleLineCollision bUseSimpleBoxCollision wholes: PerPolyCollisionBones things: Materials Sockets Guid: SkelMeshRUID Rotator: RotOrigin Vector: Origin BoxSphereBounds: Bounds one: BoundsPreviewAsset FaceFXAsset things: SkelMirrorTable PerPolyCollisionBones"
                                 " wholes: ClothToGraphicsVertMap ClothWeldingMap ClothWeldedIndices ClothIndexBuffer whole: NumFreeClothVerts ClothWeldingDomain ClothIterations real: ClothDensity ClothThickness ClothFriction ClothStretchStiffness things: ClothSpecialBones flag: bEnableClothTearing bClothMetal bEnableClothPressure bLimitClothToAnimMesh bHardStretchLimit bEnableClothOrthoBendConstraints bEnableClothSelfCollision bEnableClothTwoWayCollision bEnableClothBendConstraints bEnableClothDamping bUseClothCOMDamping bEnableValidBounds"), cls("AnimSet", root, "things: Sequences list-Linkup: LinkupCache names: TrackBoneNames"), cls("SkeletalMeshSocket", root, "name: SocketName BoneName Vector: RelativeLocation RelativeScale Rotator: RelativeRotation");
        const int32_t material = cls("MaterialInterface", root, "one: PhysMaterial PhysMaterialMask");
        cls("Material", material, "byte: LightingModel");
        const int32_t with_mesh = cls("MeshComponent", shape, "");
        cls("ModelComponent", shape, "");
        cls("MaterialInstanceConstant", cls("MaterialInstance", material, "one: Parent"), "list-Number: ScalarParameterValues list-Coloured: VectorParameterValues list-Painted: TextureParameterValues whole: Resources"), cls("StaticMesh", root, ""), cls("StaticMeshComponent", with_mesh, "one: StaticMesh things: Materials LODData");
        words.Structure("Detail", "flag: bNeedsInstanceWeightUpdate bAlwaysUseInstanceWeights byte: InstanceWeightUsage whole: InstanceWeightIdx");
        words.Structure("Attachment", "one: Component name: BoneName Vector: RelativeLocation RelativeScale Rotator: RelativeRotation");
        With(m, build, words, "SkeletalMeshComponent", with_mesh, "list-Attachment: Attachments one: PhysicsAssetInstance PhysicsAsset AnimTreeTemplate AttachedToSkelComponent ParentAnimComponent Animations SkeletalMesh wholes: ParentBoneMap things: AnimTickArray AnimAlwaysTickArray SkelControlTickArray AnimSets reals: AnimTickWeightsArray wholes: AnimTickRelevancyArray whole: TickTag InitTag FaceFXActorInstance MeshObject bForceRefpose real: GlobalAnimRateScale "
                                            "things: Materials list-BoneAtom: SpaceBases whole: bForceRawOffset byte: RootMotionMode PreviousRMM RootMotionRotationMode BoneAtom: RootMotionDelta real: PhysicsWeight BoneAtom: LocalToWorldBoneAtom whole: bTransformFromAnimParent Vector: RootMotionAccelScale flag: bRootMotionExtractedNotify bSyncActorLocationToRootRigidBody bSkelCompFixed bHasPhysicsAssetInstance bEnableClothSimulation bEnableSoftBodySimulation bPerBoneVolumeEffects bEnableFullAnimWeightBodies bNotUpdatingKinematicDueToDistance bNeedsToDeleteHitMask bPauseAnims bUseRawData bRecentlyRendered bNeedsInstanceWeightUpdate bAlwaysUseInstanceWeights bAnimTreeInitialised things: ActiveMorphs ActiveCurveMorphs bytes: SkelControlIndex PostPhysSkelControlIndex"
                                            " Pointer: ClothSim SoftBodySim Vector: RootBoneTranslation RootMotionVelocity flag: bNoSkeletonUpdate bTickAnimNodesWhenNotRendered whole: bOldForceRefPose list-BoneAtom: LocalAtoms bytes: RequiredBones ComposeOrderedRequiredBones BoneVisibility list-Detail: LODInfo wholes: InstanceVertexWeightBones byte: PendingRMM OldPendingRMM flag: bConsiderAllBodiesForBounds bUpdateComposeSkeletonPasses bUpdatedFixedClothVerts bForceMeshObjectUpdate bForceDiscardRootMotion bRootMotionModeChangeNotify bHasHadPhysicsBlendedIn bUpdateSkelWhenNotRendered bSkipAllUpdateWhenPhysicsAsleep bForceUpdateAttachmentsInTick bOverrideAttachmentOwnerVisibility bIgnoreControllersWhenNotRendered bUpdateJointsFromAnimation bUpdateKinematicBonesFromAnimation real: MinDistFactorForKinematicUpdate MaxDistanceFactor whole: bUseSingleBodyPhysics FramesPhysicsAsleep bIgnoreControllers CachedAtomsTag bRequiredBonesUpToDate LowUpdateFrameRate ForcedLodModel MinLodModel PredictedLODLevel OldPredictedLODLevel bRMMOneFrameDelay "
                                            "bDisableFaceFxTick flag: bDisableFaceFXMaterialInstanceCreation byte: FaceFXBlendMode one: CachedFaceFXAudioComp"
                                            " Vector: FrozenLocalToWorldPos ClothExternalForce ClothWind ClothBaseVelClampRange LastClothLocation MinPosDampRange MaxPosDampRange MinPosDampScale MaxPosDampScale Rotator: FrozenLocalToWorldRot real: ClothDynamicBlendWeight ClothBlendWeight ClothBlendMinDistanceFactor ClothBlendMaxDistanceFactor ClothImpulseScale ClothForceScale MinDistanceForClothReset list-Vector: ClothMeshPosData ClothMeshNormalData ClothMeshWeldedPosData ClothMeshWeldedNormalData wholes: ClothMeshIndexData ClothMeshWeldedIndexData whole: NumClothMeshVerts NumClothMeshIndices SceneIndex byte: ClothRBChannel Channels: ClothRBCollideWithChannels flag: bClothFrozen bDisableClothCollision bClothAwakeOnStartup bAutoFreezeClothWhenNotRendered bAttachClothVertsToBaseBody bIsClothOnStaticObject bClothBaseVelClamp bClothBaseVelInterp bClothPositionalDampening bClothWindRelativeToOwner",
             { Task{ "SetHasPhysicsAssetInstance", "flag: bHasInstance", "" }, Task{ "SetEnableClothSimulation", "flag: bEnable", "" }, Task{ "SetClothFrozen", "flag: bFrozen", "" }, Task{ "SetClothSleep", "flag: bSleep", "" }, Task{ "ResetClothVertsToRefPose", "", "" },
               Task{ "SetClothExternalForce", "Vector: InForce", "" }, Task{ "SetClothPosition", "Vector: Offset", "" }, Task{ "SetClothVelocity", "Vector: Offset", "" }, Task{ "SetClothThickness", "real: Thickness", "" }, Task{ "PlayFaceFXAnim", "one: Set text: Animation Group one: Cue", "flag: ReturnValue" }, Task{ "StopFaceFXAnim", "", "" }, Task{ "IsPlayingFaceFXAnim", "", "flag: ReturnValue" }, Task{ "DeclareFaceFXRegister", "text: Name", "" },
               Task{ "GetFaceFXRegister", "text: Name", "real: ReturnValue" }, Task{ "SetFaceFXRegister", "text: Name real: Value byte: How real: Seconds", "" }, Task{ "SetFaceFXRegisterEx", "text: Name byte: How real: First Seconds Second Next", "" } });
        With(m, build, words, "FaceFXAsset", root, "whole: FaceFXActor things: ReferencedSoundCues", { Task{ "MountFaceFXAnimSet", "one: Set", "" }, Task{ "UnmountFaceFXAnimSet", "one: Set", "" } }), cls("FaceFXAnimSet", root, "whole: InternalFaceFXAnimSet things: ReferencedSoundCues");
        cls("AnimSequence", root, "name: SequenceName real: SequenceLength RateScale whole: NumFrames things: MetaData CurveData list-Notice: Notifies flag: bIsAdditive byte: RotationCompressionFormat TranslationCompressionFormat KeyEncodingFormat wholes: CompressedTrackOffsets bytes: CompressedByteStream");
        const int32_t node = With(m, build, words, "AnimNode", root, "one: SkelComponent things: ParentNodes name: NodeName list-BoneAtom: CachedBoneAtoms byte: CachedNumDesiredBones real: NodeTotalWeight whole: NodeTickTag NodeInitTag TickArrayIndex SearchTag "
                                                                    "flag: bCallScriptEventOnInit bRelevant bJustBecameRelevant bTickDuringPausedAnims bCallScriptEventOnBecomeRelevant bCallScriptEventOnCeaseRelevant bDisableCaching things: CachedCurveKeys BoneAtom: CachedRootMotionDelta whole: NodeCachedAtomsTag bCachedHasRootMotion",
                                  { silent("OnBecomeRelevant", ""), silent("OnCeaseRelevant", "") });
        cls("AnimNodeSequence", node, "trio: RootBoneOption RootRotationOption one: AnimSeq CameraAnim ActiveCameraAnimInstance name: AnimSeqName SynchGroupName whole: AnimLinkupIndex real: CurrentTime PreviousTime Rate NotifyWeightThreshold SynchPosOffset "
                                      "flag: bPlaying bLooping bNoNotifies bIsIssuingNotifies bSynchronize bForceAlwaysSlave bReverseSync bForceRefposeWhenNotPlaying bCauseActorAnimEnd bCauseActorAnimPlay bLoopCameraAnim bZeroRootRotation bZeroRootTranslation");
        const int32_t blend = cls("AnimNodeBlendBase", node, "list-Child: Children byte: BlendType"), two = cls("AnimNodeBlend", blend, "real: Child2Weight Child2WeightTarget BlendTimeToGo flag: bSkipBlendWhenNotRendered");
        cls("AnimNodeAdditiveBlending", two, ""), cls("AnimNodeCrossfader", two, "");
        cls("AnimNodeBlendPerBone", two, "");
        const int32_t list = cls("AnimNodeBlendList", blend, "reals: TargetWeight real: BlendTimeToGo whole: ActiveChildIndex flag: bPlayActiveChild bForceChildFullWeightWhenBecomingRelevant bSkipBlendWhenNotRendered");
        cls("AnimNodeBlendBySpeed", list, "reals: Constraints real: Speed BlendUpTime BlendDownTime BlendDownPerc BlendUpDelay BlendDownDelay BlendDelayRemaining whole: LastChannel flag: bUseAcceleration");
        cls("AnimNodeRandom", list, "list-Chance: RandomInfo one: PlayingSeqNode whole: PendingChildIndex flag: bPickedPendingChildIndex");
        cls("AnimTree", blend, "names: ComposePrePassBoneNames ComposePostPassBoneNames list-Group: AnimGroups list-Controls: SkelControlLists things: RootMorphNodes AnimTickArray flag: bUseSavedPose bParentNodeArrayBuilt list-BoneAtom: SavedPose");
        const int32_t control = cls("SkelControlBase", root, "one: SkelComponent NextControl name: ControlName real: ControlStrength BlendInTime BlendOutTime StrengthTarget BlendTimeToGo flag: bPropagateSetActive");
        cls("SkelControlLookAt", control, "Vector: TargetLocation");
        words.Structure("Follow", "one: LinkedOp whole: InputLinkIdx"), words.Structure("InputLink", "flag: bHasImpulse bDisabled one: LinkedOp real: ActivateDelay"), words.Structure("OutputLink", "list-Follow: Links text: LinkDesc flag: bHasImpulse bDisabled");
        words.Structure("VariableLink", "one: ExpectedType things: LinkedVariables text: LinkDesc name: PropertyName flag: bModifiesLinkedObject bAllowAnyType");
        words.Structure("EventLink", "things: LinkedEvents");
        const int32_t of_steps = cls("SequenceVariable", root, "name: VarName");
        cls("SeqVar_ObjectList", cls("SeqVar_Object", of_steps, "one: ObjValue"), "things: ObjList"); cls("SeqVar_Int", of_steps, "whole: IntValue");
        const int32_t op = cls("SequenceOp", root, "one: ParentSequence list-InputLink: InputLinks list-OutputLink: OutputLinks list-VariableLink: VariableLinks list-EventLink: EventLinks things: Targets flag: bCallHandler name: HandlerName whole: PlayerIndex flag: bActive bLatentExecution bOutputObjCommentToScreen whole: ActivateCount");
        words.Structure("Queued", "one: ActivatedEvent InOriginator InInstigator wholes: ActivateIndices flag: bPushTop");
        cls("Sequence", op, "flag: bEnabled things: ActiveSequenceOps SequenceObjects NestedSequences list-Queued: QueuedActivations"), cls("SeqAct_PlaySound", op, ""), cls("SeqAct_Interp", op, "real: Position things: GroupInst LatentActors one: ReplicatedActor InterpData real: TerminationTime");
        cls("InterpGroupInst", root, "one: Group GroupActor"), cls("InterpGroupInstAI", root, "one: Group GroupActor"), cls("InterpGroup", root, "things: InterpTracks GroupAnimSets"), cls("InterpTrack", root, "");
        words.Structure("Clip", "real: StartTime AnimStartOffset AnimEndOffset AnimPlayRate name: AnimSeqName flag: bLooping bReverse"), cls("InterpTrackAnimControl", root, "list-Clip: AnimSeqs");
        cls("SoundCue", root, "one: FirstNode real: MaxAudibleDistance Duration whole: MaxConcurrentPlayCount CurrentPlayCount");
        {
            words.Structure("SoundNumber", "name: ParamName real: FloatParam one: WaveParam");
            std::vector<Member> of_sound = words("one: Owner SoundCue CueFirstNode LastOwner CurrentNotifyBufferFinishedHook whole: Scene name: TemplateName list-SoundNumber: InstanceParameters things: WaveInstances SoundNodeData Vector: Location ComponentLocation Double: LastUpdateTime "
                                                 "flag: bAttached bNeedsReattach bNeedsUpdateTransform bUseOwnerLocation bAutoPlay bAutoDestroy bStopWhenOwnerDestroyed bShouldRemainActiveIfDropped bWasPlaying bFinished bWasOccluded bIsUISound bAllowSpatialization "
                                                 "real: PlaybackTime CurrentPitchMultiplier SubtitlePriority LastOcclusionCheckTime OcclusionCheckInterval FadeInStartTime FadeInStopTime FadeInTargetVolume FadeOutStartTime FadeOutStopTime FadeOutTargetVolume AdjustVolumeStartTime AdjustVolumeStopTime "
                                                 "AdjustVolumeTargetVolume CurrAdjustVolumeTargetVolume SourceInteriorVolume SourceInteriorLPF CurrentInteriorVolume CurrentInteriorLPF PitchMultiplier VolumeMultiplier HighFrequencyGainMultiplier");
            of_sound.push_back(words("flag: bIgnoreForFlushing")[0]);
            of_sound.push_back({ "__OnAudioFinished__Delegate", "DelegateProperty" });
            t.Class("AudioComponent", root, of_sound);
        }
        words.Structure("Told", "name: Name byte: ParamType real: Scalar Vector: Vector whole: Color one: Actor Material"), words.Structure("Setting", "flag: bLit"), words.Structure("Follower", "one: PSC Base Vector: RelativeLocation Rotator: RelativeRotation flag: bInheritBaseScale");
        cls("ParticleSystemComponent", shape, std::string(kEffectVariables) + " Pointer: SceneInfo"), cls("ParticleSystem", root, kSystemVariables), cls("EmitterPool", actor, kPoolVariables);
        words.Structure("Blend", "real: X Y"), words.Structure("Receiver", "one: Component RenderData"), words.Structure("ShownMark", "one: Decal real: LifetimeRemaining");
        cls("LineBatchComponent", shape, ""), cls("FracturedStaticMeshComponent", shape, "one: StaticMesh"), cls("StaticMeshActorBase", actor, "");
        With(m, build, words, "FractureManager", actor, "whole: FSMPartPoolSize things: PartPool wholes: FreeParts", { Task{ "CreateFSMParts", "", "" }, Task{ "ReturnPartActor", "one: Part", "", false, Passes("GetsBack"), false }, Task{ "GetsBack", "one: Part", "" } });
        With(m, build, words, "FracturedStaticMeshPart", actor, "one: SkinnedComponent FracturedStaticMeshComponent BaseFracturedMeshActor flag: bHasBeenRecycled bCompositeThatExplodesOnImpact real: LifeSpan whole: PartPoolIndex", { Task{ "RecyclePart", "flag: ToStock", "" } });
        cls("DecalComponent", shape, "one: DecalMaterial HitComponent real: Width Height TileX TileY OffsetX OffsetY DecalRotation FarPlane NearPlane BackfaceAngle DepthBias Vector2D: BlendRange Vector: Location HitLocation HitNormal HitTangent HitBinormal OriginalParentRelativeLocation OriginalParentRelativeOrientationVec ParentRelativeLocation "
                                     "Rotator: Orientation ParentRelativeOrientation flag: bNoClip bStaticDecal bProjectOnBSP bProjectOnTerrain bProjectOnStaticMeshes bProjectOnSkeletalMeshes bProjectOnHidden bProjectOnBackfaces bFlipBackfaceDirection bMovableDecal bHasBeenAttached "
                                     "name: HitBone whole: HitNodeIndex HitLevelIndex FracturedStaticMeshComponentIndex SortOrder list-Plane: Planes list-Receiver: DecalReceivers things: StaticReceivers ReceiverImages Filter byte: FilterMode DecalTransform Blend: BlendRange");
        std::vector<Member> over = words("one: Finished"); // the mark that is over, as a script would hear of it
        const int32_t keeper = m.Add("Class", "MarkKeeper", 0);
        m.PutName(m.Data(build.AddClass("MarkKeeper", actor, over, {}, 0, "None", keeper).defaults), "None");
        With(m, build, words, "DecalManager", keeper, "one: DecalTemplate things: PoolDecals whole: MaxActiveDecals real: DecalDepthBias list-ShownMark: ActiveDecals", { Task{ "DecalFinished", "one: Decal", "", false, [&](Code& c, const std::vector<Member>& v) { c.Do(Op::Let).Variable(Op::InstanceVariable, over[0].object).Variable(Op::LocalVariable, v[0].object).Do(Op::Return).Do(Op::Nothing); }, false } });
        cls("AnimNotify_Kismet", cls("AnimNotify", root, ""), "name: NotifyName");
        {
            const int32_t picture = cls("PostProcessEffect", root, "flag: bShouldApplyUI"), usual = cls("DOFAndBloomEffect", picture, "real: FalloffExponent BlurKernelSize MaxNearBlurAmount MaxFarBlurAmount FocusInnerRadius FocusDistance BloomScale BloomThreshold BloomScreenBlendThreshold BlurBloomKernelSize "
                                                                                                                  "whole: ModulateBlurColor BloomTint byte: FocusType Vector: FocusPosition flag: bEnableDepthOfFieldHQ");
            cls("UberPostProcessEffect", usual, "Vector: SceneShadows SceneHighLights SceneMidTones real: SceneDesaturation flag: bEnableHDRTonemapper"), cls("FXAA3PostProcess", picture, ""), cls("RenderEffectToTexture", picture, "flag: bFirstPass"), cls("RenderPostProcessToTexture", picture, "");
            const int32_t painted = cls("MaterialEffect", picture, "one: Material name: BlendParameterName flag: bForceRenderLast");
            cls("UITexturePostProcess", painted, ""), cls("DepthSimulationPostProcess", painted, "real: MaxStereoscopy"), cls("PostProcessChain", root, "things: Effects");
            cls("Texture2D", root, "whole: SizeX");
        }
        const int32_t event = With(m, build, words, "SequenceEvent", op, "one: Originator Instigator whole: TriggerCount MaxTriggerCount flag: bEnabled bPlayerOnly bClientSideOnly real: ActivationTime ReTriggerDelay things: DuplicateEvts", { silent("Activated", "") });
        for (const char* const one : { "SeqEvent_LevelLoaded", "SeqEvent_LevelStartup", "SeqEvent_LevelBeginning" })
            cls(one, event, "");
        cls("SeqEvent_AnimNotify", event, "name: NotifyName"), cls("SeqEvent_RigidBodyCollision", event, "real: MinCollisionVelocity"), words.Structure("HeardFrom", "real: Threshold ReFireDelay");
        { // The step that makes people
            std::vector<Member> fields = words("one: Made NewActorClass");
            const Builder::Class holds = build.AddClass("KeepsFactory", root, fields);
            m.PutName(m.Data(holds.defaults), "None");
            const int32_t factory = With(m, build, words, "ActorFactory", holds.object, "", { Task{ "PostCreateActor", "one: Who", "", false, [&](Code& c, const std::vector<Member>& v) { c.Do(Op::Let).Variable(Op::InstanceVariable, fields[0].object).Variable(Op::LocalVariable, v[0].object).Do(Op::Return).Do(Op::Nothing); }, false } });
            cls("ActorFactoryAI", factory, "one: ControllerClass PawnClass text: PawnName flag: bGiveDefaultInventory things: InventoryList whole: TeamIndex");
            cls("SeqAct_ActorFactoryEx", cls("SeqAct_ActorFactory", op, "flag: bEnabled bIsSpawning bCheckSpawnCollision one: Factory byte: PointSelection things: SpawnPoints list-Vector: SpawnLocations SpawnOrientations whole: SpawnCount LastSpawnIdx SpawnedCount real: SpawnDelay RemainingDelay"), "");
        }
        cls("KActor", actor, "one: ImpactEffectComponent ImpactSoundComponent ImpactSoundComponent2 SlideEffectComponent SlideSoundComponent real: LastImpactTime LastSlideTime HeardFrom: ImpactEffectInfo SlideEffectInfo flag: bCurrentSlide bSlideActive");
        return m.Finish();
    }

    std::vector<uint8_t> Pictures() // what lies over the view
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        Words words{ t, {} };
        words.structures["Vector"] = m.Import("Engine", "Vector");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        words.Structure("Tint", "byte: A R G B");
        words.Structure("Looks", "real: Bloom_Scale Bloom_Threshold Bloom_ScreenBlendThreshold DOF_FalloffExponent DOF_BlurKernelSize DOF_BlurBloomKernelSize DOF_MaxNearBlurAmount DOF_MaxFarBlurAmount DOF_FocusInnerRadius DOF_FocusDistance Scene_Desaturation "
                                 "Tint: Bloom_Tint DOF_ModulateBlurColor byte: DOF_FocusType Vector: DOF_FocusPosition Scene_HighLights Scene_MidTones Scene_Shadows");
        words.Structure("Look", "real: BlendTime Looks: UPPSettings flag: bEnabledHDR bEnabledDOF bEnabledBloom bEnabledColorCorrections HQDOFEnabled real: BorderDarkeningStrength BorderDarkeningSize");
        words.Structure("OnView", "one: ProcessChain real: BlendTime whole: Priority flag: EffectsDuplicationRequested Persistent"), words.Structure("Drop", "Vector: Position real: Intensity SecondaryIntensity Size");
        words.Structure("Painted", "one: Effect Instance name: ParameterName real: BlendStartTime BlendDuration byte: BlendState wholes: ChainIndexes"), words.Structure("Seen", "one: Target"), cls("SeeingCamera", anything, "Seen: ViewTarget");
        {
            const std::string numbers = "Bloom_Scale Bloom_Threshold Bloom_ScreenBlendThreshold DOF_FalloffExponent DOF_BlurKernelSize DOF_BlurBloomKernelSize DOF_MaxNearBlurAmount DOF_MaxFarBlurAmount DOF_FocusInnerRadius DOF_FocusDistance Scene_Desaturation",
                              tints = "Bloom_Tint DOF_ModulateBlurColor", places = "DOF_FocusPosition Scene_HighLights Scene_MidTones Scene_Shadows";
            std::istringstream names(numbers + " " + tints + " " + places + " DOF_FocusType EnableBloom EnableDOF EnableSceneEffect");
            std::string own = "flag: bEnableBloom bEnableDOF bEnableSceneEffect";
            for (std::string one; names >> one;)
                own += " bOverride_" + one;
            words.Structure("OwnLooks", own + " real: " + numbers + " Tint: " + tints + " byte: DOF_FocusType Vector: " + places);
            cls("ShownCamera", m.Import("Engine", "CameraActor"), "real: CamOverridePostProcessAlpha OwnLooks: CamOverridePostProcess");
        }
        const int32_t in_depth = cls("Post3DPostProcessEffect", m.Import("Engine", "PostProcessEffect"), "");
        cls("OurUberPostProcessEffect", m.Import("Engine", "DOFAndBloomEffect"), "Vector: SceneShadows SceneHighLights SceneMidTones real: SceneDesaturation DarkeningStrength DarkeningSize flag: bEnableColorCorrections bEnableHDRTonemapper bEnableBloom bEnableDOF ShouldApplyWetLensTexture");
        cls("WetLensPostProcessEffect", in_depth, "one: RenderTarget TexApplyMaterial SplashTex real: LastUpdateTime LastSplashStrength DecayTime SecondaryDecayTime list-Drop: WaterSplashes whole: ComponentRefCount");
        With(m, build, words, "OurPostProcessManager", anything, "one: LocalPlayer list-OnView: DesiredState list-Painted: MaterialInstances flag: bPostProcessChanged bEngineShuttingDown bNeedsEffectDuplication byte: PprType whole: GlobalPostProcessPosition Look: LastUberPostProcessSettings CurrentUberPostProcessSettings DesiredUberPostProcessSettings real: UberPostProcessSettingsBlendStarTime MaximumStereoscopy one: KismetPostProcessChain GlobalPostProcessChain", { Task{ "ResetManager", "", "flag: ReturnValue" } });
        cls("OurEngineViewportClient", anything, "one: PostProcessManager"), cls("OurEngineUIInteraction", m.Import("Engine", "Interaction"), "one: DataStoreManager");
        words.Structure("Service", "one: Class Instance name: Identifier whole: Priority byte: TickGroup real: Delta TickLatency flag: bIsActive bIsTickable bReactivateOnMapChange"), words.Structure("Services", "list-Service: Subsystems flag: bDirty"), t.Class("SubsystemManager", anything, { { "TickGroups", "StructProperty", 0, words.structures.at("Services"), 0, 4 } });
        cls("OurEngineGameInfo", m.Import("Engine", "GameInfo"), "delegates: CleanRequesters one: LonelyObjectReferencer"), cls("LonelyObjectReferencer", anything, "things: References");
        return m.Finish();
    }

    std::vector<uint8_t> Actions()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        t.Class("ActorAction", t.anything, words("whole: m_Status"));
        words.Structure("Datum", "byte: Type whole: Value1 Value2"), words.Structure("Property", "whole: PropertyId Datum: Data"), words.Structure("OneSetting", "Property: ProfileSetting"), words.Structure("KindOfSetting", "whole: Id name: Name");
        With(m, build, words, "OurProfileSettings", t.anything, "list-KindOfSetting: ProfileMappings list-OneSetting: DefaultSettings", { Task{ "LoadDefaultsFromConfig", "text: Section", "" } });
        words.Structure("OnPicture", "real: Y V"), words.Structure("Zones", "name: SkeletalMeshResource list-OnPicture: Coordinates"), t.Class("PawnHitZoneDefinitions", t.anything, words("list-Zones: HitZones"));
        words.Structure("Stored", "name: VariableName text: StringValue real: FloatValue one: ObjectValue whole: IntValue flag: BoolValue"), t.Class("OurGameInfo", m.Import("OurEngine", "OurEngineGameInfo"), words("list-Stored: StoredKismetVariables one: SceneInfo delegates: SceneInfoAddedDelegates SceneInfoRemovingDelegates"));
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
        words.Structure("Bone", "name: BoneName whole: BoneIndex"), words.Structure("Info", "real: BlendTime byte: BlendType flag: bAdditiveBlend bClearSeqWhenNotUsed bConnectFreeInputs name: StartBoneName whole: StartBoneIndex list-Bone: BonesToBlend flag: bBlendRootMotion"), words.Structure("Active", "whole: Index LinkIndex real: BlendTime BlendWeight TargetWeight byte: BlendType");
        cls("AnimNodeBlendByBalance", blend, "real: Balance"), cls("AnimNodeBlendByDirection", blend, "Vector: InputDirection flag: bForceDirectControl"), cls("AnimSubTreeNode", blend, "list-Info: SubTreeInfos whole: ActiveChildIndex"), cls("CustomAnimTree", m.Import("Engine", "AnimTree"), "");
        cls("AnimStageNode", blend, "one: m_AnimGraph m_ActiveState m_TransitionState m_PendingState m_PreviousState m_PreviousTransition m_ActiveAction things: m_ActionQueue real: FadeOutTime list-Active: ActiveChild");
        told("AnimNodeBlendTurn", "Vector: TurnDirection flag: bBlend90and180 bProcessTurnNodeExists Quat: AccRootRotation AccBlendedRootRotation");
        told("AnimNodeProcessTurn", "BoneAtom: PreviousRootAtom Quat: AccRootRotation AccBlendedRootRotation"), told("AnimNodeOther", "");
        const int32_t state = cls("AnimState", anything, "name: m_Name one: m_AnimStageNode whole: m_TraverseTag");
        cls("AnimGraph", state, "one: m_InitialState TerminalState"), cls("AnimStateTerminal", state, "");
        const int32_t way = cls("AnimStateTransition", state, "one: m_PrevState m_NextState");
        cls("AnimStatePlay", way, "name: SubTreeName LinkName real: BlendTime flag: bSetSuccessToAction bFinishState bRejectActions bFailActions bAnimFinished byte: RootMotionMode RootMotionRotationMode CollideWorld CollideActors one: AnimSubTreeNode");
        cls("AnimStateVolatile", state, "things: m_SupportedRequest m_OutputStates wholes: m_OutputDrawY m_OutputKnotX m_OutputKnotY");
        words.Structure("Report", "one: Action whole: PCount NCount");
        words.Structure("Ignored", "whole: HashSize");
        cls("AnimSkelMeshComponent", m.Import("Engine", "SkeletalMeshComponent"),
            "Ignored: IgnoredActions one: TerminalState TerminalAction TerminalStateClass things: IgnoreBlockingActors IgnoreBlockingClasses list-Report: ReportedActions whole: StageNum flag: bStopAnimate bTerminated bTerminationRequested bActivateTerminalState bStopAnimateWhenTerminated bInUpdateTransform");
        return m.Finish();
    }

    std::vector<uint8_t> Title()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), state = m.Import("OurGameAnim", "AnimStateVolatile"), action = m.Import("OurGameFramework", "ActorAction");
        Types t{ m, build, anything };
        Words words{ t, {} };
        words.structures["Vector"] = m.Import("Engine", "Vector"), words.structures["Rotator"] = m.Import("Engine", "Rotator"), words.structures["Quat"] = m.Import("Engine", "Quat"), words.structures["Matrix"] = m.Import("Engine", "Matrix"), words.structures["BoneAtom"] = m.Import("Engine", "BoneAtom");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        words.Structure("Bits", "whole: High Low");
        words.Structure("LinkedActor", "one: m_Actor name: m_ActorNameId"), words.Structure("Fastened", "name: m_Socket m_SocketSpec one: m_WpnDef m_WpnSpec flag: m_AllowAttacks m_ForceEquip");
        std::vector<Member> of_pawn = words("flag: m_Detectable list-LinkedActor: m_AnimLinkActors list-Fastened: m_ItemsAttachement one: DissolveEffect flag: bIsDissolvableBody bUseDissolveCloud real: TimeUntilDissolvingStarts DissolveDuration things: m_NewActions m_ActiveActions real: m_MeleeAttack_SamplingAccuracy m_MeleeAttackTargetEnum_Radius Vector: m_MeleeAttackTargetEnum_Center one: LightEnvironment m_ContestCameraMode Bits: m_PawnState Vector: MoveVelocity BodyDirection LookDirection AimDirection Rotator: ViewRotation flag: bNormalizedMoveVelocity bEnableWalkingWhenBlocking bEnableRotationWhenBlocking real: AnimatedTurnAngleLimit FallingThreshold AfterHitAnimRate AfterHitAnimRateHoldTime AfterHitAnimRateRecoveryTime flag: bAfterHitInDamage m_CountIntoStatistics things: m_ActiveActions reals: MaxAllowedAttackShift MaxAllowedFinishingAttackShift AttackAnimRate real: MaxCombatStaminaAnimRate MinCombatStaminaAnimRate m_CombatStamina m_MaximalCombatStamina AcceptAttackTimeShift MaxTimeToChangeAttack flag: bAfterHitInAttack CanBeInjured m_DmgModelUsedForProjectiles one: m_DmgModel Vector: InputMove one: FallAction Contest_Enemy m_InventoryController m_InventoryManager m_DmgModelDef m_BrainTemplate things: PostBeginMaterials names: m_MyNamedVariables text: m_PrerequisityForLoad byte: m_SuperType m_PawnType flag: DefaultShadowCastSettings one: SocketDataInstances things: m_SpawnedBats flag: m_ReadyToDestroy");
        of_pawn.push_back({ "m_PawnStateData", "ObjectProperty", 0, anything, 0, 64 });
        words.Structure("Harm", "one: m_DamageType m_Instigator m_AnimSet byte: m_AttackType whole: m_Reaction m_Damage m_WearOut byte: m_WpnCharacter m_WpnMaterial real: m_PowerAttackCharge Vector: m_Velocity m_Normal one: m_Component m_Material m_PhyMaterial name: m_BoneName flag: m_Blocked m_WithoutHUDEffect m_WithoutInjurySound m_WithoutImpactSound m_WithoutParticleEffect m_DoNotStartRagdoll m_DoNotUseDefaultDeathCamera byte: m_OriginalAttackType Vector: m_Location m_Momentum name: m_Animation");
        const size_t first_told = of_pawn.size();
        for (const Member& one : words("whole: ToldAmount one: ToldBy Vector: ToldAt BoneAtom: SaidWay"))
            of_pawn.push_back(one);
        const int32_t pawn = m.Add("Class", "SHPawn", 0);
        std::vector<Member> news = words("Harm: DamageInfo");
        news[0].flags |= kParameter;
        const int32_t get_damage = build.Add(pawn, "GetDamage", 0, kDefined | kNative, news, nullptr).object;
        std::vector<std::pair<const char*, int32_t>> of_pawns{ { "GetDamage", get_damage } };
        for (const char* one : { "AttachSocketDataInstances", "OnPossess", "OnUnpossess", "AddDefaultInventory", "SetPostBeginMaterials" })
        {
            std::vector<Member> result = words(std::string_view(one).starts_with("SetPost") ? "flag: ReturnValue" : "");
            for (Member& v : result)
                v.flags |= kParameter | kResult;
            of_pawns.push_back({ one, build.Add(pawn, one, 0, kDefined | kNative, result, nullptr).object });
        }
        m.PutName(m.Data(build.AddClass("SHPawn", m.Import("Engine", "Pawn"), of_pawn, of_pawns, 0, "None", pawn).defaults), "None");
        const int32_t player = With(m, build, words, "SHPlayerPawn", pawn, "one: ClothEffect PostProcesses DitherEffect",
                                    { Task{ "TakeDamage", "whole: DamageAmount one: EventInstigator Vector: HitLocation Momentum one: DamageType", "", false, [&](Code& c, const std::vector<Member>& v) {
                                               for (size_t i = 0; i < 3; i++)
                                                   c.Do(Op::Let).Variable(Op::InstanceVariable, of_pawn[first_told + i].object).Variable(Op::LocalVariable, v[i].object);
                                               c.Do(Op::Return).Do(Op::Nothing);
                                           }, false },
                                      Task{ "RootMotionExtracted", "one: SkelComp BoneAtom: Moves", "", false, [&](Code& c, const std::vector<Member>& v) { // it goes where a test says
                                               c.Do(Op::Let).Variable(Op::InstanceVariable, of_pawn[first_told + 1].object).Variable(Op::LocalOutVariable, v[0].object);
                                               c.Do(Op::Let).Variable(Op::LocalOutVariable, v[1].object).Variable(Op::InstanceVariable, of_pawn[first_told + 3].object);
                                               c.Do(Op::Return).Do(Op::Nothing);
                                           } },
                                      Task{ "RootMotionModeChanged", "one: SkelComp", "", false, [&](Code& c, const std::vector<Member>& v) {
                                               c.Do(Op::Let).Variable(Op::InstanceVariable, of_pawn[first_told + 1].object).Variable(Op::LocalVariable, v[0].object);
                                               c.Do(Op::Return).Do(Op::Nothing);
                                           }, false } });
        cls("SHPawnCharlesBase", player, "one: HeartBeatEffect"), cls("SHFXCloth", anything, "real: ClothMaterialParameter"), cls("SHPawnDitherEffect", anything, "things: Materials");
        words.Structure("HangingPart", "one: Component name: ActorNameId");
        With(m, build, words, "SHAnimSkelMeshComponent", m.Import("OurGameAnim", "AnimSkelMeshComponent"),
            "list-HangingPart: ActionPointAttachments one: LocomotionStyle WantedLocomotionStyle WeaponAnimSetsDeathClass Matrix: InitialLocalToWorld PreviousAnimBoneTransformation PreviousBoneSpringTarget byte: AimingItemType flag: bDoNotStartRagdoll bDisableLookAtLimits bIsAiming bIsLooking bIsLeftHandIK bReverseCamera bIsLookingOld bForceDisableAiming bForceEnableAiming bStopStates bRequestedWeaponName bTranslateMesh name: ActualWeaponName RequestedWeaponName one: WeaponAnimSetsClass Vector: ItemMeshDelta PreviousPawnLocation ExternalTranslation flag: bIsTeleport real: AnimRateScale PawnSpeedZ MeshTranslateMaxInterpTime MeshTranslateMinInterpTime MeshTranslateMaxPawnSpeedZ MeshZLocation TargetMeshZLocation ForcedDeltaTime things: MeshesToTick SocketsData flag: bTickedFromOtherMeshComp SocketsDataInitialized bMeshTraslationUpdated bPhysicsAssetFixed",
            { Task{ "EnableSocketRTimeDataByClass", "one: SocketClass flag: bEnable", "" }, Task{ "StartRagdoll", "flag: bAnimated bRoot", "flag: ReturnValue" } });
        cls("SHSkeletalMeshSocket_WeaponBreakup", m.Import("Engine", "SkeletalMeshSocket"), "flag: m_Valid"), cls("SHSkeletalMeshSocket_Interaction", m.Import("Engine", "SkeletalMeshSocket"), "byte: m_Type"), cls("SHSocketRTimeData", anything, "whole: Index BoneIndex Vector: CurrPos CurrLinVel CurrAngVel Quat: CurrRot");
        words.Structure("Kind", "name: Weapon ParentWeapon one: AnimSet"), words.Structure("Swap", "name: SrcWeapon DstWeapon AnimName"), cls("WeaponSets", anything, "list-Kind: AnimSetTable list-Swap: AnimNameTable");
        words.Structure("Record", "text: m_ItemID byte: m_Priority whole: m_RefCount m_ToLoad names: m_AnimSetNames things: m_AnimSets"), words.Structure("SetRecord", "name: m_Name one: m_AnimSet byte: m_Priority whole: m_RefCount flag: m_NotFound");
        cls("Cache", anything, "list-Record: m_ItemRecords list-SetRecord: m_AnimSetRecords flag: m_Dirty m_Loading real: m_Time2Cleanup m_CleanupPeriod m_LoadTime"), words.Structure("SetRow", "name: Weapon ParentWeapon AnimSetName one: AnimSet"), cls("WeaponAnimSetsPlayer", anything, "list-SetRow: AnimSetTable"), cls("AnimNotifySHInfo", anything, "byte: Info");
        const int32_t style = cls("LocomotionStyle", anything, "flag: bLooking bFireWeaponAiming bItemAiming bIsStrafing bNoTurning bNoLeftHandIK");
        for (const char* one : { "LocomotionStyleWalk", "LocomotionStyleStrafe", "LocomotionStyleBlindFire", "LocomotionStyleBlock" })
            cls(one, style, "");
        words.Structure("Turn", "byte: TurnState Rotator: TargetRotation real: TurnTime2Go TurnAngle name: TurnTreeName TurnLinkName");
        cls("AnimStateStand", state, "one: MoveAction StandTreeNode flag: bAllowSlidingTurn bTurnEndNotify real: TurnTime PawnMovingTime Turn: StandTurnInfo"), cls("AnimStateMove", state, "real: RotationRate one: StandAction"), cls("AnimStateDeath", state, "flag: bDoNotPlayRagdoll bTerminateMachine bRotatePawn bPlayRagdoll bEnableDeathCamera bEnableRagdollAnimation bAnimateRagdollRoot bEnableAnimation bStateDisablesAnim bStateDisablesRagdoll bStateDisablesDeathCamera bDeathAnim bAllStagesCleared "
                                                                                                                                                                  "Vector: RotateDirection real: CameraBlendTime DeathAnimDuration DeathAnimTimer ImpulseMagnitude AngularDriveWeight"),
            cls("SHMonsterDissolveEffect", anything, "real: Duration StartTime flag: CloudSpawned bShouldSpawnCloud things: MatList");
        cls("AnimStateBlock", state, "Turn: BlockTurnInfo one: PrevLocomotionStyle StandTreeNode ActiveTurnAction real: RotationRate WaitTime flag: bTurnEndNotify things: TurnActions");
        cls("AnimStateFall", m.Import("OurGameAnim", "AnimStateTransition"), "flag: bTransitionFinished bFallingPhase bBeforeImpactPhase bAfterImpactPhase Vector: PreviousPawnVelocity InitialPawnLocation one: FallTreeNode real: FallAnimDistance SmallImpactHeight MiddleImpactHeight HighImpactHeight");
        const int32_t away = m.Import("OurGameAnim", "AnimStateTransition");
        cls("AnimStateWeaponChange", away, "flag: bTransitionFinished real: DelayTime2Go whole: DelayTick2Go"), cls("AnimStateDrop", away, "flag: bTransitionFinished bPlayingDrop"), cls("AnimStateGesture", away, "flag: bTransitionFinished"), cls("AnimStateHide", away, "flag: bTransitionFinished");
        cls("AnimStateReload", away, "flag: bTransitionFinished one: ItemTreeNode PlayingSeqNode whole: LoopCounter real: LoopStartTime LoopEndTime name: WeaponName"), cls("AnimStatePlayGesture", away, "name: SubTreeName LinkName real: BlendTime flag: bSetSuccessToAction bCollideWorld bCollideActors bAnimFinished byte: RootMotionMode RootMotionRotationMode one: AnimSubTreeNode"), cls("AnimStateStun", away, "flag: bStunTerminated one: StunTreeNode whole: StunLinkIdx real: MinLoopRate MaxLoopRate");
        cls("SHSkelControlLookAt", m.Import("Engine", "SkelControlLookAt"), "flag: bIgnoredByHandleLookingFunction");
        words.Structure("View", "Vector: Location Rotator: Rotation real: FOV"), words.Structure("Cache", "View: POV"), words.Structure("OfActor", "one: CameraActor"), words.Structure("Blend", "one: CameraMode real: TargetWeight BlendTime2Go BlendExponent byte: BlendType");
        words.structures["Matrix"] = m.Import("Engine", "Matrix"), words.structures["BoneAtom"] = m.Import("Engine", "BoneAtom");
        const int32_t mode = cls("CameraMode", anything, "one: Camera OtherWorldMode NormalWorldMode ZoomedMode NormalMode real: Weight BlendTime BlendExp byte: BlendFunction flag: bAnimFOV bSinusAnimFOV real: AnimFOVTime AnimFOVDuration Rotator: Rotation Vector: CameraOffset PivotLocation");
        cls("AnimStateCloseCombat", away, "flag: bTransitionFinished bIsAttacker Rotator: PrevCameraModeRotation one: OtherPawn real: InterpTime byte: InternalState"), cls("AnimStateLocomotionStyle", away, "flag: bTransitionFinished Turn: LocoTurnInfo");
        cls("PawnActionStopCloseCombat", action, "byte: Status CloseCombatEnd Vector: CloseCombatEndImpulse"), cls("CameraModeContest", mode, "flag: bEnableContestCamera real: CameraAnimRate OldNearClippingPlane Rotator: ActualRotation TargetRotation PreviousModeRotation");
        cls("CameraModeMove", mode, ""), cls("CameraModeDeath", mode, "name: BoneName Vector: BoneLocation CameraLocation Rotator: CameraRotation one: Pawn Matrix: CameraMatrix"), cls("CameraModeDoorExt", mode, "Rotator: LocalRotation CameraRotation Vector: CameraLocation real: NearClippingPlane OldNearClippingPlane");
        const int32_t entity = cls("EntityBase", m.Import("Engine", "Actor"), "flag: m_IsInited m_IsEnabled m_Valid m_Reg4Effects one: m_MapComponent");
        words.structures["Notice"] = m.Import("Engine", "Notice"), cls("SmashableActor", entity, "byte: Version State whole: NotifiesCount SmashStepsCount list-Notice: AnimNotifies things: SmashSteps one: SkeletalMeshComponent");
        cls("Door", entity, "one: SkeletalMeshComponent SoundEffectDoorPeek SoundLatch SoundClose SoundRelease SoundCheck SoundLock SoundOpen SoundSlam SoundUnlock AudioComponent AudioComponentClose AudioComponentLatch AudioComponentRelease m_CurrInteraction byte: LockState WingState flag: AllowPeek OpenToMin IsPeeking PeekingForward Autoclose real: AutocloseTimer AutocloseTimeout name: NodeName Vector: DirCenter DirNormal real: AnimationProgress LastAnimTime TimeNotifyPlayDoorLatch TimeNotifyPlayDoorClose TimeNotifyPlayDoorCheck TimeNotifyPlayDoorLock TimeNotifyPlayDoorOpen TimeNotifyPlayDoorPeek TimeNotifyPlayDoorRelease TimeNotifyPlayDoorSlam TimeNotifyPlayDoorUnlock texts: StreamingLevels "
                            "one: SoundPeek SoundPeekLoop byte: DefaultWingState DefaultLockState flag: UsedByPlayer Vector: DirOpenMin DirOpenMax name: BoneName names: BonesToFix whole: DoorBoneIndex");
        words.Structure("Speeds", "real: MaxSpeed"), cls("SfxDoorSqueakEffect", anything, "Speeds: HighSpeedDefinition byte: CurrentState DesiredState real: CurrentSpeed DesiredSpeed StopTimeInterval StopTimer one: HighSpeedSoundCue LowSpeedSoundCue Owner"), cls("SHInteraction", anything, "one: m_Target m_Instigator m_Data byte: m_ID"), cls("SHInteractionData_TrajectoryLeave", anything, "flag: m_AtTheEnd");
        cls("AnimStateDoor", away, "one: DoorTreeNode Door PreviousCameraMode flag: bFront bInterpolating bUpdatePeeking real: InterpTime2Go byte: InternalState Vector: SafeLocation");
        const int32_t visit = cls("PawnActionInteraction", action, "one: m_Desc Vector: m_StartPos m_StartDir things: m_AnimSets");
        cls("AnimStateFire", away, "real: BlendTime flag: bAttackFinished bAllowLocomotionStyleChange bAllowLeftHandIKChange bUseLocalAimDirection bReloadAvailable one: OrigLocomotionStyle LocomotionStyleWhenFire Vector: LocalAimDirection byte: ShotStatus ReloadStatus");
        cls("AnimStateActionPoint", away, "flag: bTransitionFinished bWalkToTarget bSlideToTarget bDisableRootMotion bTeleported bEnableRateChange bEnableInputCheck bAnimStarted whole: ActiveLinkId Vector: EndPos EndDir MoveDelta SlideDeltaLocation SafeLocation real: MoveTime2Go AnimRate Rotator: SlideDeltaRotation "
                                          "Turn: APTurnInfo real: PreviousCylinderHeight PreviousCylinderRadius one: ActionToFinish things: AnimSets OtherMeshes byte: AttachmentType PawnPhysics InternalState name: AttachmentBone MoveTreeName MoveLinkName StandTreeName TurnLinkName "
                                          "real: MinDistToWalkWhenStanding MinDistToWalkWhenMoving MinAngleToTurnWhenStanding MinAngleToTurnWhenMoving");
        cls("PawnActionActionPointUse", visit, "name: AnimName CustomIdle flag: bDoNotFinish SnapToTerrain InstantTeleportOnEntryPosition DisableActorCollision DisableWorldCollision bActivateRightHandAnim "
                                               "real: AnimationBlendTime AnimationIdleBlendTime ApproachSpeed NewPawnCylinderRadius StartAnimRate things: OtherMeshes");
        cls("PawnActionStartProgress", action, "name: ProgressAnim0 ProgressAnim1 ProgressIdle0 ProgressIdle1 AttachmentBone byte: AnimProgressType AttachmentType things: OtherMeshes"), cls("PawnActionStopActionPointUse", action, "");
        const int32_t old_place = cls("ActionPoint", entity, "one: m_CurrInteraction m_InteractionEntry things: m_OfferInteractions InteractionPoints m_XActors"), place = cls("ActionPoint2", entity, "one: m_CurrInteraction m_Entry things: m_CompList m_InteractionPoints m_Act4Effects m_Path whole: m_ActiveCompIndex");
        const int32_t entry = cls("ActionPoint2Entry", anything, "one: m_ActionPoint");
        cls("ActionPoint2Entry_None", entry, ""), cls("ActionPoint2Entry_Volume", entry, "one: m_Volume"), cls("ActionPoint2Entry_Line", entry, "things: m_Nodes");
        words.Structure("NeededItems", "texts: m_Items flag: m_Remove");
        const int32_t part = cls("ActionPoint2Component", anything, "one: m_Owner whole: m_Index");
        for (const char* one : { "Use", "UseItem", "CustomAction", "HideSpot", "Trajectory", "Examine" })
            cls((std::string("ActionPoint2Component_") + one).c_str(), part, std::string_view(one) == "UseItem" ? "list-NeededItems: m_ItemSets" : "");
        words.Structure("HideRecord", "byte: m_PawnType name: m_AnimEnter m_AnimIdle m_AnimLeave m_AnimTakeOut"), words.Structure("PullRecord", "byte: m_PawnType name: m_AnimTakeOut"), cls("ActionPoint2_HideSpot", place, "one: m_HiddenPawn list-HideRecord: m_DataHide list-PullRecord: m_DataPull");
        cls("Hidespot", old_place, "one: Intruder"), cls("OfferTrajectory", anything, "one: m_Trajectory"), cls("OfferExamine", anything, "one: m_ActionPoint"), cls("OfferInventoryOpen", anything, "one: m_ActionPoint"), cls("Radio", entity, "");
        words.Structure("GlassAssets", "one: m_MeshNormal m_MeshBroken m_EffectGfx m_EffectSfx"), cls("BreakableGlass", entity, "GlassAssets: m_Assets one: m_Mesh LightEnvironment whole: m_Durability");
        cls("PlaneVolumeFogActor", m.Import("Engine", "Actor"), "Vector: FogColor real: DepthBlend FogStrength MaxFogIntensity one: FogPlane"), cls("DiaryBook", anything, "name: Identifier things: Contents");
        words.Structure("Settings", "byte: m_Event whole: m_CompIndex"), cls("SeqEvent_ActionPoint2", m.Import("Engine", "SequenceEvent"), "Settings: m_Settings"), cls("SeqEvent_ActionPoint", m.Import("Engine", "SequenceEvent"), "byte: m_Event"), cls("OfferInteractionHidespot", m.Import("Engine", "Object"), "one: HSpot");
        cls("SHSkeletalMeshActor", m.Import("Engine", "SkeletalMeshActor"), "one: AnimTree AnimSeqNode name: IdleAnimName"), cls("PlayerSkeletalMeshActor", m.Import("Engine", "SkeletalMeshActor"), "one: LightEnvironment flag: bUserEvironmentSettings");
        cls("AnimStateTrajectory", away, "real: BalanceChangeMinTime BalanceChangeMaxTime FallTimeout ExpCoef BalanceDeltaSpeedMinScale BalanceDeltaSpeedMaxScale InputMoveThreshold ForwardSpeed BackwardSpeed Balance BalanceDeltaSpeed BalanceChangeTimer FallDownTimer EnterPointTime2Go PreviousCylinderHeight "
                                         "PreviousCylinderRadius byte: InternalState one: TrajectoryTreeNode Base Vector: BasePointOnTrajectory PointOnTrajectory EnterPointLocationDelta Rotator: EnterPointRotationDelta things: AnimSets flag: bDisableLeftHandIK bDisableItemAdditiveAnim");
        cls("PawnActionTrajectoryEnter", visit, "things: m_Path name: m_Enter m_Idle m_IdleLeft m_IdleRight m_Forward m_ForwardLeft m_ForwardRight m_Backward m_BackwardLeft m_BackwardRight m_FallLeft m_FallRight m_Death flag: m_FixRightHand m_SnapToTerrain m_TeleportOnEntryPosition m_CollideWithActors m_CollideWithWorld m_ShouldBalance "
                                                "real: m_NewPawnCylinderRadius m_NewPawnCylinderHeight m_BalanceChangeSpeed m_BalanceChangeMinTime m_BalanceChangeMaxTime m_FallTimeout");
        words.structures["Matrix"] = m.Import("Engine", "Matrix"), words.structures["BoneAtom"] = m.Import("Engine", "BoneAtom");
        cls("AnimStateRide", state, "flag: bLeaveTrain bEnableDodging bEnableDamage one: LastHitVolume DamageAction SeqInterp InterpGroupInst InterpActor Vector: PawnLocation PawnVelocity PreviousVelocity DeltaVelocity Matrix: InterpGroupActorTM name: TrainBoneName real: MaxDeltaVelocity DeltaVelocityInterpTime");
        cls("PawnActionRideEnter", action, "one: m_RideActor name: m_RideActorSocketName things: m_AnimSets"), cls("PawnActionRideLeave", action, "");
        {
            std::vector<Member> of_mind = words("one: m_BrainWrapper"), none;
            const Builder::Class orders = build.AddClass("SHCommonAIControllerInterface", anything, none);
            m.PutName(m.Data(orders.defaults), "None");
            // It keeps what it is told
            std::vector<Member> kept = words("one: Possessed Seen whole: Team one: PlayerReplicationInfo");
            const Builder::Class keeps = build.AddClass("KeepingController", m.Import("Engine", "AIController"), kept);
            m.PutName(m.Data(keeps.defaults), "None");
            const auto keep = [&](const char* name, const char* given, size_t where) {
                return Task{ name, given, "", false, [&, where](Code& c, const std::vector<Member>& v) { c.Do(Op::Let).Variable(Op::InstanceVariable, kept[where].object).Variable(Op::LocalVariable, v[0].object).Do(Op::Return).Do(Op::Nothing); }, false };
            };
            const int32_t told = With(m, build, words, "ToldController", keeps.object, "", { keep("Possess", "one: Who flag: Vehicle", 0), keep("SeePlayer", "one: Who", 1), keep("SetTeam", "whole: Which", 2) });
            m.PutName(m.Data(build.AddClass("SHAIController", told, of_mind, {}, 0, "None", 0, { orders.object }).defaults), "None");
            // What an ActorFactory makes, which keeps what it is told, too
            const auto keeper = [&](const char* name, int32_t parent, const char* more, std::vector<std::pair<const char*, const char*>> functions) {
                auto fields = std::make_shared<std::vector<Member>>(words(more));
                const Builder::Class holds = build.AddClass((std::string("Keeps") + name).c_str(), parent, *fields);
                m.PutName(m.Data(holds.defaults), "None");
                std::vector<Task> tasks;
                for (size_t i = 0; i < functions.size(); i++)
                    tasks.push_back({ functions[i].first, functions[i].second, "", false, [fields, i](Code& c, const std::vector<Member>& v) { c.Do(Op::Let).Variable(Op::InstanceVariable, (*fields)[i].object).Variable(Op::LocalVariable, v[0].object).Do(Op::Return).Do(Op::Nothing); }, false });
                return With(m, build, words, name, holds.object, "", tasks);
            };
            keeper("FactoryPawn", pawn, "one: Carries", { { "CreateInventory", "one: What flag: Active" } }), keeper("PlayerReplicationInfo", m.Import("Engine", "Actor"), "text: Called", { { "SetPlayerName", "text: Who" } }), keeper("FactoryGame", anything, "one: Given", { { "AddDefaultInventory", "one: Who" } });
        }
        cls("PawnActionTrajectoryLeave", action, "name: m_AnimLeave"), cls("SHPathSegment", m.Import("Engine", "Actor"), "flag: bBalancingSegmentPart");
        words.Structure("PathCamera", "Vector: m_Translation m_Target real: m_FOV m_Roll");
        for (const auto& [name, parent, cameras] : { std::tuple{ "ActionPoint2_Trajectory", place, "m_CamSettings" }, std::tuple{ "ActionPointMoveOnTrajectory", old_place, "CamSettings" } })
            t.Class(name, parent, { { cameras, "StructProperty", 0, words.structures.at("PathCamera"), 0, 3 }, Flag("m_XCamUse") });
        std::vector<Member> of_mode = words("one: Base Rotator: LocalRotation BaseRotation real: Balance TraceTime flag: bFixRotation bOnDeath");
        for (const auto& [name, type, structure] : { std::tuple{ "CameraTranslation", "StructProperty", words.structures.at("Vector") }, std::tuple{ "CameraTargetLocation", "StructProperty", words.structures.at("Vector") }, std::tuple{ "CameraRoll", "FloatProperty", 0 }, std::tuple{ "CameraFOV", "FloatProperty", 0 } })
            of_mode.push_back({ name, type, 0, structure, 0, 3 });
        t.Class("CameraModeTrajectory", mode, of_mode);
        cls("HeartBeat", anything, "flag: bDisabled bPlaySound bFadeOut bForceHeartBeat real: BeatInterval CurrentInterval CurrentVolume FadeOutTime ShockFadeOutTime MinBalanceInterval MaxBalanceInterval MinBalanceVolume MaxBalanceVolume");
        words.Structure("Picture", "one: PlayerPostProcess real: Value"), cls("SHPlayerPostProcess", anything, "list-Picture: PlayerPostProcesses");
        cls("PawnActionOpen", visit, "byte: m_OpenType"), cls("PawnActionCheck", visit, "byte: m_OpenType"), cls("PawnActionClose", visit, "byte: m_CloseType"), cls("PawnActionPeek", action, "real: m_Progress");
        words.Structure("Eye", "Vector: Location Rotator: Rotation real: FOV"), words.Structure("Eyes", "Eye: POV"), words.Structure("Seen", "one: Target"), cls("SHPlayerCamera", anything, "Eyes: CameraCache Seen: ViewTarget Vector: Location Rotator: Rotation one: PCOwner ActiveCameraMode PreviousCameraMode things: CameraModes list-Blend: CameraBlendList real: LockedFOV flag: bLockedFOV bOtherWorld bZoomEnabled bViewRotationCut bLockCamera bCameraStateFrozen Rotator: ViewRotationCut Matrix: PawnMatrix real: DistanceInterpTime list-OfActor: CameraActors things: CameraPaths Cache: CameraCache one: Shake_Light Shake_Medium Shake_Big Shake_Extra AnimCameraActor things: ActiveAnims FreeAnims");
        // A player who looks from where a test says
        std::vector<Member> sees = words("Vector: SeesFrom Rotator: SeesTo one: Heard real: FOVAngle");
        const int32_t looker = m.Add("Class", "Looker", 0);
        m.PutName(m.Data(build.AddClass("Looker", m.Import("Engine", "PlayerController"), sees, {}, 0, "None", looker).defaults), "None");
        const int32_t seer = With(m, build, words, "SHPlayerController", looker, "one: OnScreenTextManager m_GameBridge m_BrainWrapper ProfileSettings flag: bIsExternalUIOpen", { Task{ "SetPause2", "flag: On", "" }, Task{ "HearsReady", "flag: Ready", "", false, Passes("IsReady"), false }, Task{ "IsReady", "flag: Ready", "" }, Task{ "UnPossess", "", "", false, [](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Do(Op::Nothing); }, false }, Task{ "Possess", "one: Who flag: Vehicle", "", false, [&](Code& c, const std::vector<Member>& v) {
                                                                           c.Do(Op::Let).Variable(Op::InstanceVariable, sees[2].object).Variable(Op::LocalVariable, v[0].object).Do(Op::Return).Do(Op::Nothing);
                                                                       }, false }, Task{ "GetPlayerViewPoint", "Vector: Place Rotator: Turn", "", false, [&](Code& c, const std::vector<Member>& v) {
                                                                           for (size_t i = 0; i < 2; i++)
                                                                               c.Do(Op::Let).Variable(Op::LocalOutVariable, v[i].object).Variable(Op::InstanceVariable, sees[i].object);
                                                                           c.Do(Op::Return).Do(Op::Nothing);
                                                                       } } });
        With(m, build, words, "PlayerWithEars", seer, "", { Task{ "ClientHearSound", "one: Cue Source Vector: SourceLocation flag: bStops bIsOccluded", "", false, [&](Code& c, const std::vector<Member>& v) {
                                                                      c.Do(Op::Let).Variable(Op::InstanceVariable, sees[2].object).Variable(Op::LocalVariable, v[0].object), c.Do(Op::Return).Do(Op::Nothing);
                                                                  }, false } });
        cls("AnimStateAttack", away, "real: BlendTime flag: bAttackFinished bNextAttackActionRefused bWeaponLost bFromLeftLeg bToLeftLeg bAttackReleased bAttackAnimFinished bIsFinishingAttack bIsSmashAttack bAfterHit bAttackUpdatePerformed bAttackBlocked Rotator: AttackRotation PawnStartRotation TargetAttackRotation "
                                     "Vector: AttackLocalDirection real: TargetFollowRotationRate one: NextAttackAction ActiveSequenceNode whole: AttackActionCounter PrevAttackLinkIndex PrevSeqNodeIndex byte: AttackAnimDirection "
                                     "real: AccumulatedAttackShift AfterHitAnimRate AfterHitAnimRateHoldTime AfterHitAnimRateRecoveryTime AfterThrowWaitTime BlockPlayForwardTime BlockPlayForwardRate BlockPlayBackwardTime BlockPlayBackwardRate"),
            cls("AnimNotifyAttackInfo", anything, "real: MaximumChargeSpeedRate MaximumAfterChargeSpeedRate MinAllowedThrowDistance Vector: RelativeAttackTargetLocation flag: bAllowAttackAnimRateChange"), cls("SmashableActor", m.Import("Engine", "Actor"), ""), cls("CameraModeCombat", anything, "one: NormalMode flag: bEnableFinishAttackFOV real: bFinishAttackOn FinishAttackFOVTimeIn FinishAttackFOVTimeOut Vector: FinishAttackLocation"), cls("AnimStateDamage", away, "flag: bDamageFinished bRotatePawn bAfterHit bKnockdownSequence bInKnockdown bPawnKilled bDoNotCheckKnockdown one: DamageTreeNode Attacker whole: PrevLinkIndex PrevSeqNodeIndex Vector: RotateDirection real: AfterHitAnimRate AfterHitAnimRateHoldTime AfterHitAnimRateRecoveryTime");
        words.Structure("WorldKind", "byte: Current"), cls("WorldState", anything, "WorldKind: WorldType");
        words.Structure("GameStat", "byte: Type whole: Int real: Float text: String"), cls("GameStats", anything, "names: Keys list-GameStat: Values flag: bSuspended");
        std::vector<Member> of_game = words("byte: SHGameDifficulty SHAdventureDifficulty one: WorldState GameStats SHSpecialEffects");
        of_game.push_back({ "m_WeaponDurabilityMultiplier", "FloatProperty", 0, 0, 0, 3 });
        of_game.push_back(One("Given", anything)), words.structures["Zones"] = m.Import("OurGameFramework", "Zones");
        const Builder::Class any_game = build.AddClass("AnyGame", m.Import("OurGameFramework", "OurGameInfo"), of_game);
        m.PutName(m.Data(any_game.defaults), "None");
        words.Structure("ChapterStep", "text: m_Chapter whole: m_EntryID"), cls("SeqAct_ChapterTravel", cls("SeqAct_Chapter", m.Import("Engine", "SequenceOp"), "ChapterStep: m_Data"), "");
        words.Structure("ToChapter", "text: m_Chapter whole: m_EntryID one: m_EntryLevel text: m_EntryPackage flag: m_Teleport"), With(m, build, words, "SHGameInfo", any_game.object, "ToChapter: m_ChapterTransitionData list-Zones: m_PawnHitZonesData whole: TownTravel text: m_PawnHitZonesDataResourcePath m_DefaultPawnClassName m_DefaultPawnClassPackage m_SHAIConfigurationClassName one: DefaultPawnClass m_AIManager BookCase HUD Inventory m_PostAsyncTicker m_PostUpdateTicker real: LogCurrFrameTime LogCurrFramePeriod flag: bGameIsReadyToGo delegates: GameIsReadyToGoDelegates",
             { Task{ "PreChapterLoad", "text: ChapterName", "", false }, Task{ "PostChapterLoad", "text: ChapterName", "", false }, Task{ "BuildUpPawnHitZonesData", "", "" }, Task{ "SetGameIsReadyToGo", "flag: Ready", "" }, Task{ "AddDefaultInventory", "one: Who", "", false, [&](Code& c, const std::vector<Member>& v) { c.Do(Op::Let).Variable(Op::InstanceVariable, of_game.back().object).Variable(Op::LocalVariable, v[0].object).Do(Op::Return).Do(Op::Nothing); }, false } });
        cls("SHAIGameSpecificBridge", anything, "flag: m_Initialized one: m_Controller m_Input m_Pawn"), cls("PuzzleManager", anything, "things: Store text: ActivePuzzle"), cls("PuzzleSaveData", anything, ""), words.Structure("Earned", "whole: Id byte: State");
        With(m, build, words, "SHAchievements", anything, "list-Earned: Achievements", { Task{ "IsPlayerSignedIn", "whole: Which", "flag: ReturnValue" }, Task{ "UnlockUsingOnlineSubSystem", "one: Player whole: Id", "flag: ReturnValue" }, Task{ "UnregisterCallbacks", "one: Player", "" } });
        // What somebody new has, and the step that makes them
        words.Structure("Reached", "one: m_Actor flag: m_ForceUpdate");
        With(m, build, words, "SHInteractionManager", anything, "one: m_Pawn byte: m_State whole: m_FramesToEnable Reached: m_Selected flag: m_CollectOnly m_UseHighlighting m_UseAltSignalization", { { "Init", "one: Who", "" } });
        With(m, build, words, "SHInventoryController", anything, "one: m_Pawn m_InvManager flag: m_Blocking", { { "ControllerInit", "one: Who", "" } });
        With(m, build, words, "SHPawnHitEffectBase", anything, "one: RTResource flag: DataInitialized", { { "Initialize", "", "" } });
        cls("SHPawnMinerBase", pawn, "one: m_DebrisTemplate"), cls("AnimNodeBlendByLocomotion", m.Import("Engine", "AnimNodeBlendBase"), "reals: Velocities"), cls("SHPawnSaveData", anything, "whole: Version Vector: Location Rotator: Rotation real: Health flag: PlayerPawn CountIntoStatistics text: PawnClassName PawnArchetype"), words.Structure("Holder", "whole: m_ID one: m_CustomData text: m_PackageName m_ResourceName delegate: m_Delegate"), cls("LoadingSubsystem", m.Import("Engine", "Subsystem"), "list-Holder: m_CallbackHolders texts: m_ThisFrameSpawnedPawns whole: m_FrameSpawnedPawnsLimit m_IDCounter");
        cls("SeqEvent_PawnLoaded", m.Import("Engine", "SequenceEvent"), "");
        cls("SeqAct_AIPawnFactory", m.Import("Engine", "SequenceOp"), "whole: m_UniqueLoadingID one: m_SpawnPoint m_PawnArchetype text: m_PawnArchetypeName byte: m_PawnType m_EnemySetting flag: m_TurnAIOn m_SaveAutomatially m_CountIntoStatistics m_Preloaded m_Spawned");
        // The steps of game_steps.h
        words.Structure("NumberSet", "name: ParamName real: ScalarValue"), words.Structure("Shown", "one: PostProcess whole: Priority");
        words.Structure("Change", "name: PropertyName flag: bModifyProperty text: PropertyValue");
        constexpr const char* kLight = "Colour: AmbientShadowColor AmbientGlow MaxModulatedShadowColor real: LightDesaturation LightDistance ShadowDistance ModShadowFadeoutTime ModShadowFadeoutExponent MinTimeBetweenFullUpdates DominantShadowTransitionStartDistance "
                                       "DominantShadowTransitionEndDistance LightingBoundsScale BouncedLightingFactor MinShadowAngle flag: bCastShadows bCompositeShadowsFromDynamicLights bSynthesizeDirectionalLight bSynthesizeSHLight bForceAllowLightEnvSphericalHarmonicLights bRequiresNonLatentUpdates bDynamic";
        words.Structure("Colour", "real: R G B A"), words.Structure("LightSettings", kLight);
        const int32_t step = m.Import("Engine", "SequenceOp");
        cls("Step_Picture", step, "byte: CurrentState PostProcessChannel things: PostProcesses Shown: PostProcess real: GlobalBlendTime one: ActivatedPostProcess"), cls("Step_Events", step, "flag: bPreferController");
        cls("Step_Socket", step, "one: m_Target things: m_Actors name: m_Socket"), cls("Step_Camera", step, "one: CameraTarget"), cls("Step_Before", step, "one: Target Player real: DistanceFromPlayer HeightOffset");
        cls("Step_Highlight", step, "one: m_Pawn texts: m_ItemID wholes: m_Equipped names: m_Holstered byte: m_EffectType");
        cls("Step_Thing", step, "one: m_Pawn m_Target text: m_ItemID flag: m_RemoveAll things: m_Classes byte: m_ItemAPoint m_GunType whole: m_Ammo m_DamageVal m_DamagePct"), words.Structure("Given", "one: m_ItemDef m_WeaponSpec m_WeaponClass m_AmmoDef m_GadgetClass m_MedikitDef");
        const int32_t gives = cls("SeqAct_AddInventory", step, "one: m_Pawn flag: m_Notify m_Ignore");
        for (const char* what : { "Weapon", "Ammo", "Gadget", "Medikit", "Puzzle" })
            cls((std::string("SeqAct_AddInventory_") + what).c_str(), gives, "Given: m_Data");
        words.Structure("PutThere", "one: m_Proxy text: m_ItemID flag: m_Dynamic"), cls("Step_PutDown", step, "one: m_Pawn flag: m_DropCurrent list-PutThere: m_RecList");
        cls("Step_Room", step, "one: m_Volume texts: m_ItemID flag: m_CheckPlayer m_CheckMonster");
        cls("Step_Harm", step, "one: Instigator Harm: DamageInfo"), cls("Step_Numbers", step, "list-NumberSet: Parameters name: ParamName one: NewTexture"), cls("Step_Light", step, "flag: Enabled LightSettings: UserSettings");
        cls("Step_Lamp", step, "byte: LightType flag: bPlaySwitchSound bForceSwitchOn real: FlickerTime whole: FlickerFrequency");
        words.structures["LinearColor"] = m.Import("Engine", "LinearColor");
        words.Structure("ForMaterials", "LinearColor: Data whole: NumAttemptsToChange"), cls("GameEffects", anything, "list-ForMaterials: GlobalParameterValues real: DefaultWindStrength"), cls("Step_Wind", step, "real: WindStrength");
        words.Structure("Trace", "one: m_Mesh whole: m_Steps"), words.Structure("Puddle", "one: m_Decal real: m_RemainingTime Vector: m_Dim Matrix: m_Matrix whole: m_Flags"), words.Structure("PuddleAsked", "one: m_Actor real: m_ShrinkW m_ShrinkH");
        cls("Traces", m.Import("Engine", "Actor"), "list-Trace: m_FootStepRecords list-Puddle: m_Splashes"), cls("MarkOnGround", m.Import("Engine", "Actor"), "one: Decal"), cls("Step_Puddles", step, "list-PuddleAsked: m_Data");
        // Lightning and wind
        words.Structure("Times", "real: BlendInDuration Duration BlendOutDuration"), words.Structure("WindLike", "Times: Blends real: WindStrength"), words.Structure("Corners", "real: HighX HighY HighZ LowX LowY LowZ"), words.Structure("StrikesAt", "Corners: Position real: BoltAnimTime");
        words.Structure("Strikes", "real: LightningDelayDuration LightsIntensity flag: bEnabled"), words.Structure("Grade", "real: GradeValue one: SoundCue real: Volume Pitch"), words.Structure("Heard", "whole: GradeIndex one: Sound real: FinalBlendVolume RemainingBlendTime flag: bFadeOutAnhdStop");
        const int32_t weather = cls("WeatherEffects", anything, "list-ForMaterials: GlobalParameterValues real: DefaultWindStrength whole: EnabledEffectsMask one: SceneRainEffect SceneRainLightning SceneWindEffect LethalLightning things: SHRainOcclusionActors real: MaximumCharacterWatering");
        With(m, build, words, "SHFxSceneRainLightning", anything,
             "flag: bEnabled bLightningShouldStrike bLightningStrikes real: StartTime DeltaTime TickTime LightingStartTime LightsUpdateDuration one: LightningChain LC_UsingLights LC_NotUsingLights RainActor SoundFlash1 real: LightningDelayDuration LightningStrikingDuration "
             "FlashInterpolationDuration list-StrikesAt: LightningVolumes things: BoltTextures whole: LastBoltTexture ForceLightning things: Lights reals: OriginalLightIntensity",
             { Task{ "EnableLightning", "one: Effects real: Delay", "" }, Task{ "DisableLightning", "", "" }, Task{ "ForceDoLightning", "", "" }, Task{ "SetBoltTextureArray", "things: Textures", "" }, Task{ "SetAffectedLights", "things: InLights", "" }, Task{ "SetSoundCue", "one: Cue", "" } });
        With(m, build, words, "SHFxLightningBoltComponent", m.Import("Engine", "StaticMeshComponent"), "one: BoltMaterial BoltMaterialInstance BoltTexture flag: bEffectInProgress real: EffectDuration EffectStartTime",
             { Task{ "IsEffectInProgress", "", "flag: ReturnValue" }, Task{ "EnableEffect", "real: Duration", "flag: ReturnValue" }, Task{ "UpdateEffect", "", "" } });
        cls("SHLightningBoltVolume", m.Import("Engine", "Volume"), "one: BrushComponent real: BoltAnimationTime"), cls("SHFxSceneWind", anything, "WindLike: CurrentState DesiredState LastDesiredStateRequest real: CurrentTransitionStartTime TransitionBlendDuration flag: bEffectEnabled");
        cls("SHGradedAudioComponent", m.Import("Engine", "ActorComponent"), "one: Owner list-Grade: Grades real: CurrentGradeValue Heard: ActualGrade LastGrade flag: bIsPlaying bAttached bNeedsReattach bNeedsUpdateTransform whole: Scene");
        const int32_t weather_sound = With(m, build, words, "SHDynamicSoundBase", m.Import("Engine", "Actor"), "part: GradeAudioComponent flag: bImmediateMode bAutoPlay", { Task{ "OnToggle", "one: Action", "" } });
        cls("SHDynamicWindSound", weather_sound, ""), cls("SHDynamicRainSound", weather_sound, ""), cls("SHDynamicThunderSound", weather_sound, "");
        // Rain
        words.Structure("RainLike", "Times: Blends real: RainStrength Opacity Intensity OcclusionIntensity UShift VShift AnimationSpeed whole: MaxSplashCount flag: bUseWaterEffect real: CharactersMaximumWetState");
        words.Structure("RainPlane", "byte: Orientation real: RelativeFrustumPosition one: TextureParameter real: Intensity Opacity OcclusionIntensity flag: AffectedByCameraFogVolumes one: RainMaterialInstance");
        words.Structure("Curtain", "byte: Orientation real: OrientedDepthFrustumPos flag: bCameraFogSurface real: DefinedFogIntensity one: MatInst TexParam name: BuiltSurfaceName Vector: LastPosition real: Intensity Opacity OcclusionIntensity UShift VShift AnimationSpeed");
        words.Structure("FogAt", "Corners: CenterAndExtents flag: bUseRadialIntensity real: BlendSpeed MaxIntensity"), words.Structure("Overview", "real: NearPlane FarPlane FrustumSizeX FrustumSizeY Vector: Position Rotator: Rotation");
        words.Structure("OneOfMany", "Vector: Location CustomParameter XAxis YAxis ZAxis real: DistanceFactorSquared Vector: Scale flag: bUseInstancedMeshAsBillboard bUseZRotationOnly"), words.Structure("OfMany", "one: iMeshComponent OneOfMany: InstanceData whole: foliageActorIndex actorInstanceIndex flag: bChanged");
        words.Structure("LevelNow", "whole: LevelNum real: StartTime whole: LevelVariableLinkIndex NextLevelVariableLinkIndex"), words.Structure("Struck", "one: SpawnedLightning");
        With(m, build, words, "SHSceneRainActor", m.Import("Engine", "Actor"),
             "RainLike: CurrentState DesiredState real: CurrentTransitionStartTime TransitionBlendDuration part: DepthCaptureComponent RainSurfacesComponent SplashMeshComponent WetLensComponent flag: bIsInDeferredDestroyState ArrayCleanup one: SplashComponent reals: SplashData "
             "whole: ArrayCleanupSize NumSplashes real: SplashFOV TEMP_SplashScale one: TargetCamera NearCameraRainParticleSystemTemplate NearCameraRainParticleSystemComponent real: LastWetLensUpdateTime SplashInnerDistance SplashOuterDistance LifeSpan TEMP_ZOffset NearCameraEffectsOcclusionBlend LastDepthCameraUpdateTime Vector: LastDepthCameraDirection LastDepthCameraPosition whole: LastFrameActiveSplashesNum",
             { Task{ "InitSplashes", "", "whole: ReturnValue" }, Task{ "InitiateDeferredDestroy", "", "flag: ReturnValue" }, Task{ "DefineViewCamera", "one: Camera", "" }, Task{ "Tick", "real: DeltaTime", "", false, [](Code& c, const auto&) { c.Do(Op::Return).Do(Op::Nothing); }, false } });
        cls("SHFxSceneRainSurfaceComponent", m.Import("Engine", "PrimitiveComponent"), "one: RainPlane SceneRainMat SceneRainVMat list-Curtain: RainSurfaces list-FogAt: FogVolumes wholes: FogSurfacesInfo Overview: DepthCameraInfo RainLike: DesiredStateInfo CurrentStateInfo real: FullDesiredStateTime sizecoeff LastCameraFOV WORLDPLANEDISTCOEFF UVMovementShiftCoeff DepthComponentLastUpdateTime flag: bIsInitialized");
        cls("InstancedComponent", anything, "list-OfMany: geomInstances things: foliageActors one: lightEnv real: DrawRadius StaticLightingScale Vector: MaxScale MinScale flag: bNotInitialized"), cls("SHRainOcclusionActor", m.Import("Engine", "Actor"), ""), cls("SHCameraFogVolume", m.Import("Engine", "Volume"), "one: BrushComponent real: BlendSpeed MaximumRadialFogIntensity flag: UseRadialFogIntensity");
        cls("SHFxLethalLightning", anything, "list-Struck: ActiveLightnings real: RangeAroundPlayer Time_AverageLightningDuration AverageDamage Time_AverageLightningDelay flag: bGenerateRandomLightning bAlwaysVisible");
        cls("SeqVar_WeatherSystemLevelInfo", m.Import("Engine", "SequenceVariable"), "real: SceneRainBlendInTime SceneRainTime SceneRainBlendOutTime RainStrength Opacity Intensity OcclusionIntensity UShift VShift AnimationSpeed CharactersMaximumWetState WindStrength WindBlendInTimeRatio "
                                                                                       "LethalLightningDelay whole: MaxSplashCount AILevel Strikes: SceneRainLightningSettings things: SceneRainLightningTextures");
        cls("SeqAct_ToggleWeatherSystem", step, "whole: WeatherLevelsNum one: LightningSound flag: bPaused bEnablePlayerWaterEffects list-RainPlane: SceneRainPlanes LevelNow: CurrentWLInfo byte: WeatherState real: LastUpdateTime CurrentLevelStartTimeToRealTimeDiff");
        cls("SeqAct_ToggleSceneLightning", step, "Strikes: SceneRainLightningSettings things: SceneRainLightningTextures one: SceneRainLightningSound"), cls("SeqAct_ToggleSceneRain", step, "Strikes: SceneRainLightningSettings things: SceneRainLightningTextures real: SceneRainBlendInTime SceneRainBlendOutTime list-RainPlane: SceneRainPlanes one: LinkedCamera");
        cls("Step_Value", step, "name: VariableName one: ObjectData flag: BoolData whole: IntData text: StringData real: FloatData"), cls("Step_Change", step, "list-Change: Properties");
                cls("PawnActionHit", action, "one: m_Actor"), cls("PawnActionStandUp", action, ""), cls("PawnActionPushStart", visit, ""), cls("PawnActionPushStop", action, "");
        for (const char* one : { "CameraModeStrafe", "CameraModeStrafeLighter", "CameraModeReverse" })
            cls(one, anything, "");
        cls("CameraModeOrbit", mode, "real: AngleUpLimit AngleDownLimit AllowInputRotationDelay InputRotationTime InputRotationSpeed InputRotationSpeedTime CollisionTime flag: bAllowInputRotation bAllowInputRotationInStand bDoNotRotateWhenOppositeMove "
                                          "Vector: DstDirection Rotator: PrevRotation"), cls("CameraModePushObject", mode, "real: AngleRightLimit AngleLeftLimit LocalRotationZeroTimer Rotator: LocalRotation");
        words.Structure("Ways", "flag: m_Rotation m_TranslationX m_TranslationY real: m_AnimSpeed");
        words.Structure("PlaceToHold", "Vector: m_Pos m_Dir name: m_Name"), cls("EdgeActor", entity, ""), cls("PushableObject", entity, "list-PlaceToHold: m_EntryPoints one: m_SkelMesh m_AudioComponent m_Manipulator flag: m_OfferHack m_IsRolling m_WasDisabled m_InitEntryPoints m_IsMoving m_IsRotating bPhysMoveEnabled Ways: m_Movenment real: m_MaterialCheckTime m_SpeedCoef PhysDeltaRotationAngle "
                                      "Vector: ContactVelocity PhysDeltaTranslation PhysDeltaRotationAxis PrevLocation DriftFixLocation DriftFixAxis");
        words.Structure("ShownFall", "one: m_SfxEffect m_GfxEffect real: m_LifeTime whole: m_Flags"), words.Structure("Falling", "one: m_Actor real: m_TimeToNextImpact m_TimeToNextSlide whole: m_Flags list-ShownFall: m_Effects");
        cls("SHPhysEffectsManager", anything, "list-Falling: m_Records things: m_SfxPool m_GfxPool real: m_ImpactGfxVelThreshold m_ImpactSfxVelThreshold m_SlideGfxVelThreshold m_SlideSfxVelThreshold");
        cls("PushableObjectSkelComp", m.Import("Engine", "SkeletalMeshComponent"), "Matrix: OwnerToRootBodyTM ManipulatorToOwnerTM flag: bUpdatePhysActor bInUpdatePhysActor");
        cls("AnimStatePush", away, "flag: bTransitionFinished one: Object real: MoveSpeedX MoveSpeedY TurnSpeed SpeedInterpTime WaitForFullBlendTime AnimRate MaxSpeedLeft MaxSpeedRight MaxSpeedPush MaxSpeedPull ActMoveSpeedX ActMoveSpeedY byte: OldPhysics");
        cls("SHWaterVolume", m.Import("Engine", "PhysicsVolume"), "one: SemanticMaterial");
        words.structures["Pointer"] = m.Import("Engine", "Pointer");
        cls("AnimStateSlide", away, "flag: bTransitionFinished bInRagdoll bFalling bContactWithWetSurface bContactWithDrySurface bBoneLengthsSet real: ImpulseScale DelayBetweenImpulses ImpulseDelayTime one: SlideTree Pointer: RootBoneJoint1 RootBoneJoint2 DistJoint real: NoContactTimer "
                                    "Matrix: FloorMatrix one: PhysicsAsset OrigPhysicsAsset real: GlobalMass MinimalImpactVelocity MaximalImpactVelocity whole: MinimalImpactDamage MaximalImpactDamage real: IgnoreContactAngle DamageTestDelay things: IgnoredPhysicalMaterials names: IgnoredBones "
                                    "real: SlideStartVelocity MinimalSlideVelocity one: SlideParticle SlideRHParticle SlideLHParticle Slide_PSC SlideRH_PSC SlideLH_PSC real: SlideDurationTime MaxSpeedReduction AutoDestructionSpeed AutoDestructionTimer SplashGenMinDelayTime SplashGenMaxDelayTime "
                                    "SplashGenMinAmount SplashGenMaxAmount SplashGenDelay one: WetLensCameraComponent AudioComp_SlideOnWetSurface AudioComp_SlideOnDrySurface AudioComp_HitWetSurface AudioComp_HitDrySurface AudioComp_Dying WetSurfacePhysMaterial DrySurfacePhysMaterial "
                                    "reals: BoneLengths real: GenSoundMinImpactVelocity MaxImpactSounds things: ImpactSoundsFree ImpactSoundsPlaying");
        cls("WetLensCameraComponent", m.Import("Engine", "ActorComponent"), "one: Owner PPEffect whole: Scene flag: bAttached bNeedsReattach bNeedsUpdateTransform text: WetLensPostProcessName");
        cls("SeqAct_SwapModel", m.Import("Engine", "SequenceOp"), "one: SkelMesh things: AnimSets flag: ReplaceAnimSets");
        cls("SeqAct_SetSlideParams", m.Import("Engine", "SequenceOp"), "one: SlideOnWetSurface SlideOnDrySurface HitWetSurface HitDrySurface Dying WetSurfacePhysicalMaterial DrySurfacePhysicalMaterial");
        const int32_t turn = cls("PawnActionTurn", action, "Vector: m_DesiredDirection"), attack = cls("PawnActionAttack", action, "one: m_Target Vector: m_TargetPosition real: m_PredictionTime flag: m_StoppedDueToCollision");
        (void)turn;
        const int32_t blow = cls("PawnActionAttackStandard", attack, "byte: m_Type Vector: m_Direction Vector: m_ThrowProjectileVelocity real: m_FireDispersion m_PowerAttackCharge m_AnimSpeedCoef m_AnimShiftCoef m_WpnReachDiff whole: m_ChainCounter flag: m_SwingPhase m_IsBeingProcessed m_Finishing");
        cls("PawnActionAttackName", blow, "name: m_AttackName flag: m_BreakableByDamage m_BreakableByAttack real: m_AttackPlaybackSpeed"), cls("PawnActionBlockStart", action, "Vector: m_Direction");
         {
            const int32_t kinds = cls("SHDamageType", anything, "whole: HitReaction flag: CanBeBlocked UseRagdoll DisableCamera DisableRagdoll");
            cls("SHDamageType_Stalactite", kinds, "whole: Damage"), cls("SHDamageType_NoAnimReactionNoCamera", kinds, "");
        }
        cls("PawnActionPlayGesture", action, "name: m_GestureLinkName flag: m_BreakableByDamage m_BreakableByAttack"), cls("PawnActionDamage", action, "flag: bKill bPermanentKnockDown bHasBeenHandled Harm: m_PawnDamageInfo"), cls("PawnActionLookAt", action, "flag: m_Enable"), cls("PawnActionSwapModelNotify", action, ""), cls("PawnActionStartCloseCombat", action, "one: m_Enemy"), cls("PawnActionSetLocomotionStyle", action, "one: Style");
        for (const char* one : { "PawnActionMove", "PawnActionStand", "PawnActionFall", "PawnActionSpeech", "PawnActionExternalControlStart", "PawnActionExternalControlStop", "PawnActionNothing", "PawnActionBlockStop", "PawnActionLand", "PawnActionSlideStart", "PawnActionStopStun", "PawnActionAttackReleased", "PawnActionBlocked" })
            cls(one, action, "");
        // What monsters do
        for (const auto& [name, members] : { std::pair{ "BogeymanActionAttack", "byte: m_AttackType" }, std::pair{ "MinerActionAttack", "byte: m_AttackType" }, std::pair{ "MinerActionJump", "Vector: m_Destination" }, std::pair{ "FlirtActionAttack", "byte: AttackType" },
                                             std::pair{ "ScreamerActionAttack", "flag: m_CloseCombatInitPhasePossible byte: m_AttackType" } })
            cls(name, blow, members);
        cls("ScreamerActionSpecial", action, "byte: m_ActionType Vector: m_Direction list-Vector: m_DodgeRequestOffsets whole: m_DodgeIndex one: m_Target"), cls("ShadowActionSpecial", action, ""), cls("FlirtActionSpecial", action, "byte: m_ActionType"), cls("NapierActionSpecial", action, "byte: m_ActionType");
        cls("PawnActionDodge", action, "flag: bDodgeRequest whole: DodgeIndex list-Vector: DodgeRequestOffsets"), cls("AnimStateDodge", away, "flag: bTransitionFinished");
        cls("AnimStateLocomotion", state, "real: MoveRotationRate StopTurnAngle MaximumAttackDistance MoveThreshold SetRotationRate byte: PawnState TurnTargetType LocomotionState whole: ReactionBreakThreshold one: AttackAction LocomotionTreeNode Vector: InputMove InputLook flag: HasInputMove HasInputLook CanChangeState ShouldClearPawnState");
        cls("PawnActionHidespotTakeOut", action, "Vector: m_StartPos m_StartDir name: m_AnimName"), cls("PawnActionStartCloseCombat", action, "one: m_Enemy");
        cls("PawnActionAttackSpecial", attack, ""), cls("PawnActionBlindedStart", action, ""), cls("PawnActionCrouch", action, ""), cls("PawnActionStopCloseCombat", action, ""), cls("PawnActionHit", action, "one: m_Actor");
        const std::string calms = "real: AfterHitAnimRate AfterHitAnimRateHoldTime AfterHitAnimRateRecoveryTime ";
        cls("AnimStateSpecialShadow", away, "flag: bTransitionFinished bWaitForAnimationToFinish"), cls("AnimStateSpecialFlirt", away, "flag: bTransitionFinished"), cls("AnimStateSpecialNapier", away, "flag: bTransitionFinished");
        cls("AnimStateSpecialScreamer", away, "flag: bTransitionFinished real: RotInterpolationTime LookAtAngleLimit"), cls("AnimStateAttackFerryman", away, calms + "flag: bAttackFinished bAfterHit");
        cls("AnimStateAttackBogeyman", away, "real: MoveRotationRate MoveShiftRate UseTurnAttackAngle DesiredDistance whole: ReactionBreakThreshold SubTreeChildIndex Vector: AttackDirection flag: bTransitionFinished CanTurn CanShift CanBreak IsBreakFreeAttack HasIncomingAttackAction one: SubTreeNode");
        cls("AnimStateAttackMiner", away, "flag: BreakOnDamage UpsideDown bTransitionFinished IsTurning real: TurnThreshold TurnPrediction TurnBlendInTime TurnBlendOutTime Vector: AttackDirection whole: SubTreeChildIndex one: TurnBlendNode SubTreeNode");
        cls("AnimStateAttackName", away, "real: SetRotationRate MoveRotationRate MoveShiftRate DesiredDistance whole: ReactionBreakThreshold SubTreeChildIndex flag: CanTurnDefault bTransitionFinished CanTurn CanShift CanBreak IsBreakFreeAttack HasIncomingAttackAction Vector: AttackDirection one: SubTreeNode MyAction");
        cls("AnimStateAttackFlirt", away, calms + "real: RotationSpeed Vector: AttackDirection flag: bTransitionFinished bAfterHit bDamageArrived byte: InternalState");
        cls("AnimStateAttackScreamer", cls("AnimStateAttackNPC", away, calms + "flag: bAttackFinished bInterrupted bUpdatePawnRotation bChekNotifyRotation bPredictTargetLocation bAfterHit bTurnToTarget one: ActiveSequenceNode IgnoredTarget real: AccumulatedAttackShift RotationSpeed whole: PrevSeqNodeIndex Vector: AttackDirection Turn: AttackTurnInfo"), "real: BiteThreshold byte: InternalState");
        cls("AnimStateMinerJump", away, "flag: JumpUp bTransitionFinished real: MinJummpHeight MaxJummpHeight ResultingCylenderHeight MinMaxBlendValue one: JumpTreeNode byte: MinerJumpState");
        cls("AnimStateMinerCrawl", m.Import("OurGameAnim", "AnimStateVolatile"), "real: IdleBlendTime TurnBlendTime ForwardBlendTime MoveRotationRate StopTurnAngle MaximumAttackAngle flag: UpsideDown BreakOnDamage BlockRequest one: AttackAction CrawlTreeNode byte: CrawlState whole: TurnLinkIdx");
        cls("AnimStateMoveShadeMass", m.Import("OurGameAnim", "AnimStateVolatile"), "real: RotationRate");
        cls("SHPawnShadowBase", pawn, "one: m_PawnHeart LightingDecal flag: VisibilityState real: VisibilityFalloff CurrentMaterialVisibility");
        cls("PawnActionWeaponChanged", action, "one: m_Weapon m_WeaponModel byte: m_Cause flag: m_ChangeGrasp whole: m_AttachIndex"), cls("PawnActionReload", action, "flag: m_AllAtOnce whole: m_AmmoAmout m_AttachIndex"), cls("PawnActionDrop", action, "whole: m_AttachIndex"), cls("PawnActionStartStun", action, "byte: m_StunType flag: bWeaponDropped"), cls("PawnActionSetProgress", action, "real: m_Progress whole: m_Phase");
        cls("PawnActionGesture", action, "name: m_Animation things: m_AnimSets flag: bFullBodyAnim bDoNotFinish"), cls("PawnActionHidespotEnter", action, "Vector: m_StartPos m_StartDir things: m_AnimSets name: m_AnimName m_AnimNameIdle flag: m_SnapToTerrain");
        cls("PawnActionHidespotLeave", action, "name: m_AnimName"), cls("PawnActionHidespotTakenOut", action, "name: m_AnimName");
        words.Structure("Point", "one: m_Item m_Weapon m_AttackM m_AttackF name: m_Socket whole: m_Flags"), words.Structure("InHands", "one: m_Class things: m_Active m_Buffered flag: m_FullControl"), cls("Hands", anything, "one: m_Pawn m_InvManager flag: m_Blocking list-Point: m_AttachPoints list-InHands: m_Actions"), words.Structure("Piece", "Vector: m_PosA m_PosB real: m_Extent m_Time whole: m_Index"), words.Structure("PieceWay", "Vector: m_PosA m_IncA m_PosB m_IncB real: m_Extent m_Time m_TimeInc whole: m_StepsNum"), words.Structure("Target", "one: m_Actor m_Component real: m_Dist m_WearOutCoef whole: m_Flags"), words.Structure("TargetDef", "one: m_Class real: m_WearOutCoef");
        cls("SHAttack_Melee", anything, "name: m_AttachSocket one: m_Pawn m_AttackAction m_Weapon m_DmgModel m_DmgType flag: m_StuckAllowed m_TestLevel m_FirstHit m_StopOnHit m_ApplyWearOut real: m_DmgCoef m_TargetsEnumSqrRad whole: m_HitReaction m_DbgTargetsNum m_DbgSegNum m_DbgGenSegNum m_DbgLevelChecksNum m_DbgActorChecksNum "
                                        "list-Vector: m_DbgHits wholes: m_Hits list-Piece: m_Segments Vector: m_VisCheckOrigin m_HitNormalsAccum real: m_PowerAttackThreshold one: m_FFWaveform list-Target: m_Targets list-TargetDef: m_TargetsDef");
        words.Structure("Bullet", "Vector: m_P0 m_P1 m_Dir m_HitPos m_HitNormal whole: m_Flags");
        std::vector<Member> of_shot = words("one: m_Pawn m_Weapon flag: m_ValidWeapon m_EjectShell one: m_Particle m_Light real: m_LightTime one: m_Sound real: m_Time2Shooting m_ShootingDelay whole: m_ProjNum Vector: m_ProjOrigin m_ProjDirection real: m_ProjMomentum Bullet: m_ProjData one: m_FFPistol m_FFShotgun");
        for (Member& one : of_shot)
            if (std::string(one.name) == "m_ProjData")
                one.count = 8;
        t.Class("SHAttack_Fire", anything, of_shot), words.Structure("Place", "Vector: m_Pos whole: m_StepsNum"), cls("SHMeleeWeaponDamageModel", anything, "one: m_Pawn m_WeaponModel m_AnimCacheRec m_WpnCacheRec m_AnimNodeSeq name: m_SocketName m_SocketNameSpec real: m_HitAccuracy m_PrevTime m_CurrTime whole: m_CurrPart m_CurrSample flag: m_AddSpecSeg m_DbgDrawTrails list-Place: m_NData "
                                                                                                                                 "list-PieceWay: m_SData list-Vector: m_DbgTrailsN m_DbgTrailsS");
        words.Structure("FormNode", "name: m_SocketName whole: m_SocketIndex m_BoneIndex"), words.Structure("FormSegment", "whole: m_NodeA m_NodeB real: m_Extent"), words.Structure("Moment", "real: m_Time list-Vector: m_Pos Vector: m_BasePos Quat: m_BaseRot");
        words.Structure("MotionPart", "byte: m_Type real: m_STime m_ETime list-Moment: m_Samples"), words.Structure("Motion", "real: m_Rate list-MotionPart: m_Parts"), words.Structure("SegmentDef", "name: m_SocketA m_SocketB real: m_Extent");
        cls("MeleeAttackCache_AnimRecord", anything, "one: m_PawnMesh m_WpnRecord name: m_AnimName m_SocketName Motion: m_AnimData whole: m_RefCount"), cls("SHSkeletalMeshDataSocket", m.Import("Engine", "SkeletalMeshSocket"), "things: SocketData"), cls("SocketData_WeaponDamageModel", anything, "list-SegmentDef: m_Segments");
        words.Structure("Noise", "one: SoundCue real: FadeInTime FadeOutTime VolumeMultiplier PitchMultiplier HighFrequencyGainMultiplier flag: LoopingSound things: InstanceParameters");
        cls("SocketData_ParticleSoundEffect", anything, "name: DataName one: PSystem Noise: SData real: DelayMin DelayMax flag: AutoStartInstance whole: ParticleSortPriority"), words.Structure("LampTime", "real: m_Value m_PM m_TossedValue flag: m_TossOnce m_Tossed"), words.Structure("LampData", "name: ConeBoneName LampTime: OnTime OffTime FadeTime"),
            cls("SocketData_Light", anything, "name: DataName LampData: LData real: DelayMin DelayMax flag: AutoStartInstance one: SpotLightComponent SpotLightAmbient SmConeComponent LightMeshComponent FlareComponent Flare"), cls("SocketDataInstanceComponent", anything, "one: Owner SkeletalMesh");
        cls("SHPawnShadeMassBase", pawn, "flag: FadeOut"), cls("SHPawnBogeymanBase", pawn, "Pointer: m_EffectInstance");
        words.Structure("Form", "list-FormNode: m_Nodes list-FormSegment: m_Segments real: m_MinSegExtent"), cls("MeleeAttackCache", anything, "things: m_WpnRecords m_AnmRecords whole: m_OptimalCachedWeapons m_OptimalCachedAnimations"), cls("MeleeAttackCache_WpnRecord", anything, "one: m_WpnModel name: m_Socket Form: m_DmgModel whole: m_RefCount"), cls("MeleeAttackCache_AnmRecord", anything, "one: m_PawnMesh m_WpnRecord whole: m_RefCount");
        words.Structure("Basic", "one: m_Definition flag: m_Pickable m_Removable real: m_DurabilityCoef"), words.Structure("Moves", "byte: m_UseIK real: m_AttackShift m_AttackSpeed"), words.Structure("FireEffects", "one: m_ReloadSound m_EmptySound m_AttackSound m_AttackParticle"), words.Structure("Loading", "whole: m_ClipAmmo one: m_ShellMesh m_ShellPhyAsset"), words.Structure("Fire", "byte: m_GunType FireEffects: m_XEffects real: m_DamageCoef m_Dispersion one: m_DamageType Loading: m_XAmmo"), words.Structure("StrikeEffects", "one: m_Sound"), words.Structure("Strike", "flag: m_Stuck real: m_DamageCoef one: m_DamageType byte: m_WpnCharacter StrikeEffects: m_XEffects"), words.Structure("Throw", "one: m_DamageType real: m_Dispersion m_DamageCoef"), words.Structure("Broken", "one: m_Definition m_Specificator m_TmpMesh"), words.Structure("BreakEffects", "one: m_WearOutSound m_WearOutParticle m_Sound m_Particle"),
            words.Structure("DropsOut", "one: m_ItemDef m_WeaponSpec"), words.Structure("FliesOff", "one: m_Mesh m_PhyAsset"), words.Structure("Destruction", "Broken: m_BrokenVersion list-DropsOut: m_Items list-FliesOff: m_Parts BreakEffects: m_XEffects"), words.Structure("XFire", "flag: m_Allowed whole: m_ProjNum m_Range m_HitDamage m_WearOut"), words.Structure("Block", "real: m_Reduction byte: m_Quality whole: m_WearOut");
        cls("WeaponSpec", cls("SHInventoryDef_WeaponSpec", anything, ""), "Basic: m_10Basic Block: m_15Block Moves: m_20Animation Fire: m_30Fire Strike: m_30Melee Throw: m_30Throw Destruction: m_40Destruction"), words.Structure("Power", "flag: m_Allowed whole: m_HitDamage m_WearOut"), words.Structure("XMelee", "flag: m_Allowed Power: m_Attack m_PowerAttack"), cls("WeaponDefinition", anything, "XFire: m_XFire XMelee: m_XMelee Power: m_XThrow whole: m_Durability");
        words.Structure("Data", "text: m_ID whole: m_MaxAmount name: m_LinkSocket"), words.Structure("Description", "name: m_BDesc m_DDesc one: m_Picture"), words.Structure("Models", "real: m_ZDrawDist one: m_Mesh m_PhyAsset"), words.Structure("ForWhom", "flag: m_Charles m_Denise m_Enemies"), cls("ThingDefinition", cls("SHInventoryDef", anything, ""), "Data: m_Data Description: m_Desc Models: m_ModelAssets ForWhom: m_PickupPermission"), cls("AmmoDefinition", cls("SHInventoryDef_Ammo", anything, ""), "byte: m_GunType whole: m_ShellsNum");
        const int32_t item = With(m, build, words, "SHInventory", anything, "one: m_Creater m_Definition m_Owner m_Mesh byte: m_MaterialID flag: m_InHolster whole: m_AttachPointIndex m_Amount m_Flags", { Task{ "EnablePhysAsset", "flag: CCD Dynamic", "" } }), gadget = cls("SHInventory_Gadget", item, "flag: m_Enabled");
        cls("SHInventory_WeaponFlashlight", cls("SHInventory_Weapon", item, "one: m_WeaponSpec real: m_Durability whole: m_Ammo"), "flag: FlashlightOn"), cls("SHInventory_GadgetFlashUV", gadget, "flag: bInitialized GlowOn bFlicker bGlowInProgress bShouldBeOn b_CM_FlashlightWasEnabled bMaxDistReached EnableGlow SwitchOnImmediately one: SpotLightComponent SmConeComponent LightMeshComponent FlareComponent AudioComponent LF_Normal LF_Blood Flare SoundOn SoundOff GlowMaterialInstance BillboardMesh UVLight "
                                                                  "byte: LightType LightState PrevLightStateON whole: FlickerCurrentFrequency LightColor UV_LightColor BloodHealth real: FlickerRemainingTime GlowStartTime GlowDuration Brightness FalloffExponent InnerConeAngle OuterConeAngle Radius ShadowFalloffExponent UV_Brightness "
                                                                  "UV_FalloffExponent UV_InnerConeAngle UV_OuterConeAngle UV_Radius UV_ShadowFalloffExponent"),
            cls("SHInventory_GadgetLighter", gadget, "flag: bInitialized FireOn bFlicker bExtinguishOnEnd bOptimized WasFireOn one: OmniLightComponent ParticleComponent AudioComponent SparkSound LightSound CloseSound real: FlickerRemainingTime RandomFlickerRemainingTime DimValue PrevSpeed RunTime MaxSpeed Brightness Radius "
                                                     "whole: FlickerCurrentFrequency LightColor"),
            cls("SHInventory_GadgetRecorder", gadget, "one: m_Source m_BlinkMaterial m_Noise m_SndCompNoise m_SndCompSecret m_TurnOn m_TurnOff real: m_TimeToBlackout m_TimeFromLastBlink m_VolumeDirCoef flag: m_AimFlipping"),
            cls("SHInventory_GadgetWalkieTalkie", gadget, "real: m_BlinkRadius m_NoiseRadius m_TimeToBlackout m_TimeFromLastBlink m_NoiseCutOffTime m_NoiseCutOffTimeMin m_NoiseCutOffTimeMax m_NoiseCutOffDistCoef m_NoiseReplayTime m_NoiseReplayTimeMin m_NoiseReplayTimeMax m_NoiseReplayDistCoef m_NoiseVolumeMin m_NoiseVolumeMax "
                                                          "one: m_BlinkMaterial m_Noise m_SndCompNoise m_SndCompMessage m_SfxOn m_SfxOff"),
            cls("SHUVLightComponent", m.Import("Engine", "PrimitiveComponent"), "real: MaxLightDistance ConeAngle flag: bEnabled things: UVLightActors UVLightMaterialVolumes"), cls("SHInventory_Ammo", item, "one: m_AmmoDef"), cls("SHInventory_Medikit", item, "one: m_MedikitDef"), cls("SHInventory_Puzzle", item, ""), cls("MedikitDefinition", cls("SHInventoryDef_Medikit", anything, ""), "one: m_Sound m_Effect whole: m_ModHealth m_ModDamage real: m_Duration"), words.Structure("Maps", "things: m_Maps flag: m_NotifyPlayer m_OpenDiary"), words.Structure("Page", "one: m_GfxMovie whole: m_Number"), words.Structure("Film", "one: m_MoviePlayerClass m_RenderTexture"), cls("SHInventory_Map", item, "Maps: m_MapDef"), cls("SHInventory_Mystery", item, "Page: m_MysteryDef"), words.Structure("AskedFor", "texts: m_Items flag: m_Remove"), cls("SHInteractionData_OpenInventory", anything, "list-AskedFor: m_Sets whole: m_UsedSetIndex"), words.Structure("InBox", "one: m_ItemDef m_AmmoDef");
        words.Structure("InventorySlotSaveData", "one: m_Class whole: m_Flags text: m_ResCommon m_ResSpecific whole: m_ItemData flag: m_Enabled whole: m_Amount"), cls("SHInventoryManagerSaveData", anything, "list-InventorySlotSaveData: m_Slots whole: m_Hidden"), cls("SHInventoryControllerSaveData", anything, "texts: m_ItemID");
        words.Structure("Slot", "one: m_Item whole: m_Amount"), cls("Bag", anything, "one: m_Controller m_Hidden flag: m_InformController m_Sorted list-Slot: m_Slots list-InBox: m_GunTypeAmmo"), words.Structure("Switched", "name: Enabled Disabled"), cls("GadgetSwitchTable", anything, "list-Switched: GadgetNames"), cls("SHInventoryAnimNotify", anything, "byte: m_ID real: m_Time one: m_DmgType");
        words.Structure("Around", "Vector: Min Max byte: IsValid"), words.Structure("BodyPart", "one: m_RBodyDef m_PhysMaterial whole: m_RBodyIndex m_BoneIndex Matrix: m_BoneMatrix flag: m_Valid"), cls("SHPawnDamageModel", anything, "one: m_PhysAsset m_SkelMesh list-BodyPart: m_Data Vector: m_Scale Around: m_BBox");
        words.Structure("Meeting", "one: m_Sound m_Particle whole: m_Decal real: m_DecalSizeMin m_DecalSizeMax"), words.Structure("OwnMeeting", "one: m_Sound m_Particle whole: m_Decal real: m_DecalSizeMin m_DecalSizeMax byte: m_ID");
        words.Structure("Dragged", "one: m_HaulingSound m_RollingSound"), cls("SHSemanticMaterial2Def_Standard", anything, "Dragged: m_PushPull Meeting: m_Melee m_Bullet m_Slide list-OwnMeeting: m_MeleeSpec m_SlideSpec byte: m_WorldType m_ID"), cls("SHSemanticMaterial2_Standard", anything, "things: m_Definitions"), cls("SHSemanticMaterial2Manager", anything, "one: m_DefMaterialStandard");
        cls("SHPhysicalMaterialProperty", anything, "one: m_SemanticMaterial"), words.Structure("Blend", "real: X Y"), words.Structure("DecalDesc", "one: m_Material Vector: m_Location Rotator: m_Orientation real: m_Rotation m_LifeSpan m_Width m_Height m_Thickness flag: m_NoClip m_ProjectOnBSP m_ProjectOnTerrain m_ProjectOnStaticMeshes m_ProjectOnSkeletalMeshes m_ProjectOnBackfaces "
                                                                                                                      "real: m_BackfacesAngle one: m_HitComponent name: m_HitBone whole: m_HitNodeIndex m_HitLevelIndex Blend: m_BlendRange"),
            With(m, build, words, "SHDecalManager", m.Import("Engine", "DecalManager"), "things: m_DecalMaterialsMelee m_DecalMaterialsFire one: m_DecalMaterialTemplateMelee m_DecalMaterialTemplateFire", { Task{ "SpawnManagedDecal", "DecalDesc: Desc", "one: ReturnValue" } }),
            cls("SHDecalComponent", m.Import("Engine", "DecalComponent"), "flag: bKeepOriginalTransformation"), cls("SHEmitterPool", m.Import("Engine", "EmitterPool"), kTitlePoolVariables);
        // Something that remembers how it was hurt last
        words.Structure("HitInfo", "one: Material PhysMaterial whole: Item LevelIndex name: BoneName one: HitComponent");
        std::vector<Member> heard = words("whole: Damage one: By Vector: Place Speed one: Kind HitInfo: Where one: Causer");
        const int32_t hears = m.Add("Class", "Hears", 0);
        m.PutName(m.Data(build.AddClass("Hears", m.Import("Engine", "Actor"), heard, {}, 0, "None", hears).defaults), "None");
        With(m, build, words, "Vase", hears, "",
             { Task{ "TakeDamage", "whole: DamageAmount one: EventInstigator Vector: HitLocation Momentum one: DamageType HitInfo: Info one: DamageCauser", "", false,
                     [&](Code& c, const std::vector<Member>& v) {
                         for (size_t i = 0; i < heard.size(); i++)
                             c.Do(Op::Let).Variable(Op::InstanceVariable, heard[i].object).Variable(Op::LocalVariable, v[i].object);
                         c.Do(Op::Return).Do(Op::Nothing);
                     },
                     false } });
        cls("SHSoundAnimNotify", anything, "one: m_SoundCue name: m_BoneName flag: m_PlayIfHidden m_AllowOverlaps m_StopPrevious bShouldRemainActiveIfDropped real: m_FTimeOnDestroy m_FTimeOnFailure m_FTimeOnStop");
        cls("SHPawnDamageAnimNotify", anything, "flag: m_ForEnemy m_ImpactSfx name: m_Socket whole: m_DmgValue one: m_DmgType m_WpnDef byte: m_WpnChar"), cls("AnimNotifyActionPointLink", anything, "name: ActorNameId BoneName Vector: RelativeLocation Rotator: RelativeRotation flag: bUnlink bKeepTransformationOnUnlink");
        cls("AnimNotifyToggleSkelControl", anything, "byte: Operation name: SkelControlName flag: bEnableOnlyWhenAiming"), cls("SHInteractionAnimNotify", anything, "name: Id"), cls("AnimNotifyEntityBase", anything, "name: Id one: Node");
        cls("SHAnimNotify_Pawn", anything, "name: m_ID"), cls("SeqEvent_Inventory", m.Import("Engine", "SequenceEvent"), "text: m_ItemID byte: m_EventID"), cls("SeqEvent_InteractionAnimNotify", m.Import("Engine", "SequenceEvent"), "name: m_NotifyID"), cls("SHAudioComponent", m.Import("Engine", "AudioComponent"), "real: m_SrcPitchValue m_SrcPitchTime m_DstPitchValue m_DstPitchTime");
        words.Structure("SoundRecord", "one: m_Sound real: m_FTimeOnDestroy m_FTimeOnFailure m_FTimeOnStop flag: m_AllowOverlaps whole: m_Status"), words.Structure("ActorRecord", "one: m_Actor m_Action list-SoundRecord: m_Sounds whole: m_Status");
        cls("Noises", anything, "list-ActorRecord: m_Records"), cls("AnimStateTurn", state, "");
        With(m, build, words, "SHPickup", m.Import("Engine", "Actor"), "one: m_Interaction m_Creater m_Item m_DynLightEnv byte: m_State flag: m_Pickable m_Dynamic m_SpawnSplash m_LevelRemoved names: m_Targeting",
             { Task{ "EnablePhysics", "real: CCDDuration Vector: LinVelocity AngVelocity", "" }, Task{ "Save", "one: Data", "" } });
        words.Structure("Spawned", "things: m_Items whole: m_Updated"), words.Structure("ForHardness", "byte: m_BasedOn flag: m_On1Easy m_On2Normal m_On3Hard"), words.Structure("SeenAs", "real: m_DrawDist flag: m_CastShadows");
        const int32_t appears_at = With(m, build, words, "SHPickupFactory", m.Import("Engine", "Actor"),
                                  "one: m_GSprite m_BSprite m_CurrInteraction m_Model m_DynLightEnv m_Pickup m_ItemDef byte: m_State m_SpawnType m_SpawnEvent flag: m_Valid m_Enabled real: m_SpawnTime whole: m_SpawnedLimit names: m_Targeting ForHardness: m_SpawnDifficulty SeenAs: m_RenderStuff list-Spawned: m_Spawned", { Task{ "Save", "one: Data", "" } });
        cls("SHPickupFactory_Weapon", appears_at, "one: m_XWeaponSpec m_ZWeaponClass"), cls("SHPickupFactory_Ammo", appears_at, "one: m_XAmmoDef"), cls("SHPickupFactory_Puzzle", appears_at, ""), cls("SHPickupFactory_Gadget", appears_at, "one: m_ZGadgetClass flag: m_ZSpawnEnabled"), cls("SHPickupFactory_Medikit", appears_at, "one: m_XMedikitDef"),
            cls("SHPickupFactory_Map", appears_at, "Maps: m_MapDef"), cls("SHPickupFactory_Mystery", appears_at, "Page: m_MysteryDef Film: m_GfxSettings one: m_MoviePlayer");
        words.Structure("Winnable", "text: m_ID flag: m_Unlocked"), words.Structure("Later", "one: m_Factory real: m_Time"), words.Structure("Enough", "text: m_ID whole: m_OnEasy m_OnNormal m_OnHard"), cls("Supplies", anything, "list-Enough: m_Records"),
            cls("Places", anything, "one: m_SupplyTable flag: m_InCutscene things: m_SupplyRecords list-Winnable: m_UnlockableRecords list-Later: m_SpawnRecords real: m_TimeToSpawnAttempt m_TimeToGroundCheck names: m_RemovedLevels");
        words.Structure("Lies", "one: m_Def m_Spec"), cls("SHPickupStack_Weapon", cls("SHPickupStack", m.Import("Engine", "Actor"), "one: m_GSprite m_BSprite m_Model flag: m_Initialized m_Valid list-Vector: m_TarPoints things: m_IntPoints ForHardness: m_SpawnDifficulty"), "list-Spawned: m_Spawned list-Lies: m_SpawnItem whole: m_NextIndex"),
            words.Structure("PieceStart", "Vector: m_Pos Rotator: m_Rot byte: m_CollChannel Vector: m_LinVel m_AngVel real: m_LifeTime m_PhysTime m_CCDDuration flag: m_EnableEffects"),
            With(m, build, words, "SHSimplePhysObject", m.Import("Engine", "Actor"), "one: m_Mesh real: m_LifeTime m_PhysTime", { Task{ "Setup", "PieceStart: Data one: Mesh", "" } }), (words.Structure("InBagSaved", "one: m_Class whole: m_Flags text: m_ResCommon m_ResSpecific whole: m_ItemData flag: m_Enabled"), cls("SHPickupSaveData", anything, "InBagSaved: m_ItemData Vector: m_Location Rotator: m_Rotation flag: m_PhysActive real: m_MaxDrawDist")),
            cls("SHPickupFactorySaveData", anything, "whole: m_State flag: m_Enabled Vector: m_PickupLoc Rotator: m_PickupRot"), cls("SeqEvent_OnUse", m.Import("Engine", "SequenceEvent"), "");
        words.Structure("Entry", "one: Registrator Container"), cls("Saves", anything, "list-Entry: RegistredEntries"), cls("Lists", anything, "names: m_Packages things: m_Pickups m_Interactions m_HiddenSounds m_WTTargets m_Pawns real: m_TimeToUpdate");
        words.Structure("Touched", "one: m_Actor text: m_Name wholes: m_Components one: m_Effect"), words.Structure("Glowing", "one: m_Mesh things: m_Materials whole: m_Mask m_RefCounter"), cls("Glows", anything, "flag: m_Initialized list-Touched: m_Actors list-Glowing: m_Meshes things: m_Instigators");
        cls("SHInteractionEffect_EnvironmentHighlighting", anything, "one: m_PrevEffect m_Instigator flag: m_Active m_Pickable things: m_Materials");
        // What a recorder or a radio finds
        words.Structure("Sample", "real: m_DistCoef m_DefaultPitch m_NoisePitch m_SecretPitch m_SecretVolume"), cls("WalkieTalkieTarget", entity, "");
        // What begins when its level comes
        for (const char* one : { "DoorSaveData", "AIPawnFactorySaveData", "ActionPoint2SaveData", "SmashableActorSaveData", "EntityBaseSaveData", "SHDamageVolumeSaveData", "ActionPointSaveData", "BreakableGlassSaveData", "RadioSaveData" })
            cls(one, anything, "");
        cls("SHTriggerVolume", m.Import("Engine", "Volume"), "flag: m_Enabled m_OfferUse"), cls("SHDamageVolume", m.Import("Engine", "Volume"), "flag: m_Enabled"), cls("SHUVLightActor", m.Import("Engine", "Actor"), "one: Decal real: UVLightIntensity UVLightVisibility");
        words.Structure("Sight", "Vector: Location Rotator: Rotation real: FOV"), cls("SHCameraActor", m.Import("Engine", "CameraActor"), "one: ControlledActor Rotator: InitRotation LocalRotation ControlledActorRotation Vector: InputTranslation AppliedInputTranslation LocalOffsetToControlledActor Sight: CachedPOV");
        words.Structure("Task", "name: TitleId byte: State"), cls("SHObjective", entity, "Task: Record"), cls("Objectives", anything, "name: Identifier list-Task: Records things: Objectives"), cls("Shelf", anything, "things: Books one: CurrentBook");
        const int32_t hides = cls("HiddenSoundInterface", anything, "");
        // What the game itself has when it begins
        cls("SHPickupsManager", anything, "real: m_TimeToSpawnAttempt m_TimeToGroundCheck m_TimeToSupplyCheck"), cls("SHSoundAnimNotifyManager", anything, "things: m_Records"), cls("SHHUD", anything, "one: Movie"), cls("ActorLists", anything, "things: m_Packages m_Pawns m_Interactions m_HiddenSounds m_Pickups m_WTTargets flag: m_SkipStaticActors real: m_TimeToUpdate m_TimeBetweenUpdates"), cls("SHInteractionEffectManager", anything, "flag: m_Initialized");
        With(m, build, words, "RichPresenceManager", anything, "whole: m_LocationVal m_ActivityVal real: m_ActivityTime flag: m_InCombat", { { "UpdateRichPresence", "whole: Player", "" } });
        cls("SHPawnFootStepsManager", m.Import("Engine", "Actor"), "things: m_Splashes m_FootStepRecords flag: m_DebugDraw"), cls("SHPostAsyncTicker", m.Import("Engine", "Actor"), ""), cls("RichPresenceManagerSaveData", anything, ""), cls("SHMaterialModifyingVolume", m.Import("Engine", "Actor"), "");
        words.Structure("Drops", "whole: Size"), words.Structure("DropsOf", "Drops: Grid"), cls("SHFxScreenRain", anything, "DropsOf: SpriteGrid things: RainSprites"), cls("SHFxWaterCamera", anything, "flag: bEnabled"), cls("SHSpecialEffectsManagerListener", anything, "");
        With(m, build, words, "SHSpecialEffectsManager", weather, "one: ScreenRainEffect WaterCameraEffect Listener things: UVLightActors SHMaterialModifyingVolumes SHRainOcclusionActors", { Task{ "Init", "", "" }, Task{ "GetOurPostProcessManager", "", "one: ReturnValue" } });
        With(m, build, words, "SHHudWorker", anything, "one: Movie flag: bIsDirty bPendingVisibility", { Task{ "Initialize", "", "" } }), cls("SHUIInteraction", m.Import("OurEngine", "OurEngineUIInteraction"), ""), cls("SHGameEngine", m.Import("Engine", "GameEngine"), "flag: PostponedClientTravel"), words.Structure("OfLevel", "text: Path ShortPath"), cls("PartsOfGame", anything, "list-OfLevel: List"), cls("SHGameSaveMgr", anything, "flag: SaveInProgress LoadInProgress SaveIconIsShown real: SaveIconShowTime one: Templist Savelist"), cls("SeqEvent_GameIsReadyToGo", m.Import("Engine", "SequenceEvent"), ""), With(m, build, words, "SHInventoryUI", anything, "one: Screen", { Task{ "Initialize", "", "" }, Task{ "Clean", "", "", false } });
        With(m, build, words, "SHMapWorker", anything, "whole: FisrtTransientMapIndex things: CollectedMaps", { Task{ "Initialize", "", "" } });
        cls("SHTrigger", m.Import("Engine", "Actor"), "flag: m_OfferUse"), cls("LocalizationResourceReferencer", m.Import("Engine", "Actor"), "texts: mPackages");
        cls("FileWithLines", anything, "whole: mRefCount mPackageLoadingCount things: mLoadedPackages one: mLocalizationTable"), cls("LinesInGroups", anything, "flag: mGroupStringsInited");
        for (const auto& [called, parent] : { std::pair{ "HiddenSoundObject", m.Import("Engine", "Actor") }, std::pair{ "WhisperingPerson", pawn } })
        {
            std::vector<Member> of_source = words("one: m_20xSndSecret m_SndComp real: m_40xRadius list-Sample: m_HSSDef flag: m_Valid");
            m.PutName(m.Data(build.AddClass(called, parent, of_source, {}, 0, "None", 0, { hides }).defaults), "None");
        }
        cls("AnimStatePickUp", away, "one: ItemTreeNode IKTask flag: bTransitionFinished bEnableSliding bWalkToItem bFlashlightInHand bDisableLocomotionStyleChange bDisableItemAdditiveAnimChange real: IKTime TimeToRotate RotationTime TimeToMove WalkSpeed MinDistanceToWalk DistanceToStopWalk "
                                     "Rotator: TargetRotation Vector: MoveDelta byte: LocomotionUsedToWalk name: OrigItemName");
        cls("PawnActionPickUp", visit, "one: m_Item whole: m_AttachIndex flag: m_KeepInHand m_Unequip m_KeepAnimSet"), cls("PawnActionEquip", action, "text: m_ItemName whole: m_AttachIndex"), cls("PawnActionEquipInstant", action, "text: m_ItemName whole: m_AttachIndex"), cls("PawnActionUnequipInstant", action, "whole: m_AttachIndex"), cls("PawnActionOpenInventory", visit, ""), cls("PawnActionInventory", action, "name: m_ID wholes: m_Indices whole: m_ResultIndex"), cls("PawnActionLooseItem", action, "text: m_ItemID"), cls("PawnActionUseMedikit", action, ""), cls("PawnActionSwapModelNotify", action, ""), cls("PawnActionGunOutOfAmmo", action, ""), cls("PawnActionHeal", action, "one: m_Medikit"), cls("PawnActionGadgetUse", action, ""), cls("PawnActionSwitchFlashLight", action, "byte: SwitchType");
        cls("PawnActionUnequipInstant", cls("PawnActionUnequip", action, "whole: m_AttachIndex"), ""), cls("PawnActionSwapItem", action, "text: m_ItemID flag: m_Hide m_Instant whole: m_AttachIndex");
        return m.Finish();
    }

    std::vector<uint8_t> Services() // OurGameAI
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        t.Class("AIServiceLayerSimple", t.anything, words("names: m_ServiceNameBackup things: m_ServiceBackup")), t.Class("Brain", t.anything, words("one: m_Services"));
        return m.Finish();
    }

    std::vector<uint8_t> Minds() // SHGameAI
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.structures["Harm"] = m.Import("SHGame", "Harm"), words.structures["Vector"] = m.Import("Engine", "Vector");
        t.Class("SHAIDamageInfo", t.anything, words("Harm: m_PawnDamageInfo")), t.Class("SHAIServiceRequestDamage", t.anything, words("one: m_DamageInfo name: m_ServiceID byte: m_Status")), t.Class("SHAIServiceInput", t.anything, words("things: m_InputRequests m_OtherRequests"));
        words.Structure("Known", "one: m_ObjectClass m_AgentClass"), t.Class("SHAIManager", t.anything, words("one: m_Services m_Brain m_Bridge byte: m_Status flag: m_MainAIObjectConstructor things: m_PooledObjects m_ObjectPool m_ObjectAgents list-Known: m_AgentsForClasses"));
        t.Class("AIAgentPawn", t.Class("AIAgentActor", t.anything, words("one: m_WrappedObject")), words("byte: m_AgentPawnType real: m_SphereOfInfluenceRecalculationTime m_SphereOfInfluenceRecalculationDelay things: m_SpheresOfInfluence m_PotencialSpheresOfInfluence m_AllSpheresThatCoverMe Vector: m_FuturePosition")), t.Class("AIServiceScriptControl", t.anything, words("things: m_NewRequests"));
        const int32_t order = t.Class("AIServiceRequestScriptControl", t.anything, words("one: m_AffectedPawn name: m_ServiceID byte: m_Status"));
        t.Class("AIServiceRequestScriptControlSetEnemy", order, words("one: m_Enemy")), t.Class("AIServiceRequestScriptControlSetAI", order, words("flag: m_Value"));
        return m.Finish();
    }

    bool Near(float a, float b, float by = 0.001f) { return std::fabs(a - b) < by; }
    [[maybe_unused]] bool Near(const Vector& a, const Vector& b, float by = 0.001f) { return Near(a.x, b.x, by) && Near(a.y, b.y, by) && Near(a.z, b.z, by); }

    // A world with those packages, and what is made in it
    struct People
    {
        ScriptProgram& program;
        ObjectWorld world{ program };
        ScriptMachine machine{ program, world };

        auto name(const char16_t* n) { return *n ? ScriptName{ world.Names().Index(n), 0 } : ScriptName{}; }
        auto in(ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); }
        auto yes(ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); }
        auto count(ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); }
        auto real(ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); }
        auto byte(ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); }
        auto named(ScriptObject& o, const char16_t* n) -> ScriptName& { return Field<ScriptName>(machine, o, n); }
        auto vector(ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); }
        auto list(ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); }
        auto at(ScriptObject& o, const char16_t* n, int32_t i) { return InList(machine, o, n, list(o, n), i); }

        auto more(ScriptObject& o, const char16_t* n)
        {
            InsertInArray(ElementOf(machine, o, n), list(o, n), list(o, n).count, 1);
            return at(o, n, list(o, n).count - 1);
        }

        auto put(ScriptObject& o, const char16_t* n, ScriptObject* what)
        {
            ScriptArray& a = list(o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            reinterpret_cast<ScriptObject**>(a.data)[a.count - 1] = what;
        }

        int made = 0;

        auto make(const std::u16string& cls) -> ScriptObject&
        {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(cls), u"thing" + std::u16string(number.begin(), number.end()));
        }

        auto kind(const char16_t* cls) // as objects refer to it
        {
            const DefinitionId id = program.Find(cls);
            return world.Refer(id.package, id.object);
        }

        auto fails(const auto& what, const char* text)
        {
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
        }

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

        auto thing(Person& p, const char16_t* cls, const Vector& where, float radius, float height) -> ScriptObject&
        {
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
        }

        auto below(ScriptObject& parent, ScriptObject& child, const char16_t* called = u"")
        {
            const Members entry = more(parent, u"Children");
            entry.Get<ScriptObject*>(u"Anim") = &child, entry.Get<ScriptName>(u"Name") = name(called);
            put(child, u"ParentNodes", &parent);
        }

        auto node(Person& p, const char16_t* cls, const char16_t* called = u"") -> ScriptObject&
        {
            ScriptObject& o = make(cls);
            in(o, u"SkelComponent") = p.mesh, named(o, u"NodeName") = name(called);
            return o;
        }

        auto animation(Person& p, float length, const char16_t* cls = u"OurGameAnim.AnimNodeCustomSequence") -> ScriptObject&
        {
            ScriptObject &o = node(p, cls), &sequence = make(u"Engine.AnimSequence");
            real(sequence, u"SequenceLength") = length, real(sequence, u"RateScale") = 1, in(o, u"AnimSeq") = &sequence, real(o, u"Rate") = 1;
            return o;
        }

        auto control(Person& p, const char16_t* cls, const char16_t* called, const char16_t* bone) -> ScriptObject&
        {
            ScriptObject& o = make(cls);
            const Members entry = more(*p.tree, u"SkelControlLists");
            entry.Get<ScriptObject*>(u"ControlHead") = &o, entry.Get<ScriptName>(u"BoneName") = name(bone);
            named(o, u"ControlName") = name(called), real(o, u"BlendInTime") = 0.4f, real(o, u"BlendOutTime") = 0.8f;
            return o;
        }

        auto leads(ScriptObject& from, const char16_t* action, ScriptObject& to) { put(from, u"m_SupportedRequest", kind(action)), put(from, u"m_OutputStates", &to); }
        auto status(ScriptObject& action) { return ActionStatus(count(action, u"m_Status")); }

        // Whoever makes effects of particles in somebody's world, and those that it has made
        auto makes_effects(Person& p) -> ScriptObject&
        {
            ScriptObject &pool = *(in(*p.info, u"MyEmitterPool") = &make(u"SHGame.SHEmitterPool")), &pattern = *(in(pool, u"PSCTemplate") = &make(u"Engine.ParticleSystemComponent"));
            pattern.is_template = true, count(pool, u"MaxActiveEffects") = 8, yes(pattern, u"bAutoActivate") = true, real(pattern, u"Scale") = real(pattern, u"BoundsScale") = 1, vector(pattern, u"Scale3D") = { 1, 1, 1 };
            return pool;
        }
        auto effects(Person& p) -> std::vector<ScriptObject*>
        {
            std::vector<ScriptObject*> all;
            ScriptArray& active = list(*in(*p.info, u"MyEmitterPool"), u"ActiveComponents");
            for (int32_t i = 0; i < active.count; i++)
                all.push_back(ObjectIn(machine, *in(*p.info, u"MyEmitterPool"), u"ActiveComponents", i));
            return active.count = 0, all;
        }

        const char16_t* of_kind = u"SHGame.SHPlayerPawn"; // what the next one is
        auto born(bool title = true)
        {
            auto kept = std::make_unique<Person>();
            Person& p = *kept;
            ScriptObject& info = *(p.info = &make(u"Engine.WorldInfo"));
            p.state.levels.resize(1), p.state.levels[0].actors = { p.info }, p.state.playing = true;
            in(info, u"PhysicsVolume") = p.info, yes(info, u"bBegunPlay") = true, real(info, u"WorldGravityZ") = -1000, real(info, u"KillZ") = -5000, real(info, u"SoftKill") = 1000, real(info, u"TerminalVelocity") = 4000;
            yes(thing(p, u"Engine.Actor", { 0, 0, -50 }, 1000, 50), u"bWorldGeometry") = true;
            ScriptObject &man = *(p.person = &thing(p, of_kind, { 0, 0, 42.19f }, 20, 40)), &mind = *(p.mind = in(man, u"Controller") = &make(u"Engine.PlayerController")), &mesh = *(p.mesh = &make(title ? u"SHGame.SHAnimSkelMeshComponent" : u"OurGameAnim.AnimSkelMeshComponent"));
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
        }

        auto now(Person& p) { return in(*p.body, u"m_ActiveState"); }
        auto tick(Person& p, float seconds = 0.1f) { TickStates(machine, p.state, *p.mesh, seconds); }
        auto yaw(Person& p) -> int32_t& { return Field<Rotator>(machine, *p.person, u"Rotation").yaw; }
        auto turning(Person& p) { return Inside(machine, *p.stand, u"StandTurnInfo").Get<uint8_t>(u"TurnState"); }
        auto held(Person& p, int which) { return (uint32_t(Inside(machine, *p.person, u"m_PawnState").Get<int32_t>(which < 32 ? u"Low" : u"High")) >> (which & 31) & 1) != 0; }

        auto shown(Person& p) -> ScriptObject* // what plays last on the body, and which part of it
        {
            const ScriptArray& active = list(*p.body, u"ActiveChild");
            if (!active.count)
                return nullptr;
            const Members last = at(*p.body, u"ActiveChild", active.count - 1);
            ScriptObject* branch = at(*p.body, u"Children", last.Get<int32_t>(u"Index")).Get<ScriptObject*>(u"Anim");
            return at(*branch, u"Children", last.Get<int32_t>(u"LinkIndex")).Get<ScriptObject*>(u"Anim");
        }

        auto ask(Person& p, ScriptObject& action)
        {
            count(action, u"m_Status") = 0;
            DoAction(machine, p.state, *p.mesh, &action);
            return status(action);
        }

        // Somebody whose controller takes orders: what it hears of
        auto told_of_harm(Person& p) -> ScriptObject&
        {
            ScriptObject &mind = make(u"SHGame.SHAIController"), &brain = make(u"OurGameAI.Brain"), &services = make(u"OurGameAI.AIServiceLayerSimple"), &input = make(u"SHGameAI.SHAIServiceInput");
            in(*p.person, u"Controller") = p.mind = &mind, in(mind, u"Pawn") = p.person, in(mind, u"m_BrainWrapper") = &brain, in(brain, u"m_Services") = &services;
            ScriptArray& names = list(services, u"m_ServiceNameBackup");
            InsertInArray(ElementOf(machine, services, u"m_ServiceNameBackup"), names, 0, 1);
            put(services, u"m_ServiceBackup", &input); // whose name is none, as that of the requests here
            return input;
        }
        auto harm_in(ScriptObject& input, int32_t i) { return Inside(machine, *in(*reinterpret_cast<ScriptObject**>(list(input, u"m_OtherRequests").data)[i], u"m_DamageInfo"), u"m_PawnDamageInfo"); }

        auto wish(Person& p) -> Vector& { return vector(*p.person, u"MoveVelocity"); }
        ScriptObject& shape = make(u"Engine.SkeletalMesh"); // one body for all of them

        auto set_of(std::initializer_list<const char16_t*> names) -> ScriptObject& // animations of a second each
        {
            ScriptObject& set = make(u"Engine.AnimSet");
            more(set, u"LinkupCache"), more(set, u"LinkupCache").Inside(u"SkelMeshLinkupRUID").Get<int32_t>(u"A") = 7;
            for (const char16_t* one : names)
            {
                ScriptObject& sequence = make(u"Engine.AnimSequence");
                in(sequence, u"Outer") = &set, named(sequence, u"SequenceName") = name(one), real(sequence, u"SequenceLength") = 1, real(sequence, u"RateScale") = 1, put(set, u"Sequences", &sequence);
            }
            return set;
        }

        ScriptObject &own_set = set_of({ u"usual", u"other" }), &axe_set = set_of({ u"usual", u"exact" }), &bare_set = set_of({ u"bare" }), &plain_set = set_of({ u"plain" });
        ScriptObject& cache = make(u"SHGame.Cache");

        auto thing_called(const char16_t* id, const char16_t* cls = u"SHGame.SHInventory_Weapon") -> ScriptObject&
        {
            ScriptObject& one = make(cls);
            Inside(machine, *(in(one, u"m_Definition") = &make(u"SHGame.ThingDefinition")), u"m_Data").Get<std::u16string>(u"m_ID") = id;
            return one;
        }

        struct Branch
        {
            ScriptObject* node = nullptr;
            std::vector<ScriptObject*> plays;
        };

        auto grow(Person& p, ScriptObject& stage, const char16_t* called, std::initializer_list<const char16_t*> children)
        {
            Branch b{ &node(p, u"OurGameAnim.AnimSubTreeNode", called), {} };
            ScriptArray& all = list(stage, u"Children");
            const int32_t place = &stage == p.body ? all.count - 1 : all.count; // the next stage stays the last
            InsertInArray(ElementOf(machine, stage, u"Children"), all, place, 1), at(stage, u"Children", place).Get<ScriptObject*>(u"Anim") = b.node, put(*b.node, u"ParentNodes", &stage);
            count(*b.node, u"ActiveChildIndex") = -1;
            for (const char16_t* one : children)
                b.plays.push_back(&animation(p, 1)), below(*b.node, *b.plays.back(), one), real(*b.plays.back(), u"AnimEndPct") = 1, more(*b.node, u"SubTreeInfos");
            return b;
        }

        // Somebody with those animations and a way to one of these states, on the body and on the arms
        struct Actor
        {
            std::unique_ptr<Person> p;
            ScriptObject *body = nullptr, *arms = nullptr, *idle = nullptr; // the state on the body and on the arms, and what the arms do otherwise
        };

        auto able(const char16_t* cls, const char16_t* action, bool with_body = true, bool with_arms = false)
        {
            Actor a{ born() };
            Person& p = *a.p;
            ScriptObject& mesh = *p.mesh;
            in(mesh, u"SkeletalMesh") = &shape, p.state.skeletons[&shape].bones = { name(u"root") }, p.state.skeletons[&shape].parents = { 0 }, p.state.skeletons[&shape].rest = { {} };
            InsertInArray(ElementOf(machine, mesh, u"AnimTickWeightsArray"), list(mesh, u"AnimTickWeightsArray"), 0, 1);
            p.state.animations = &cache, in(mesh, u"WeaponAnimSetsClass") = kind(u"SHGame.WeaponSets"), put(mesh, u"AnimSets", &own_set), put(mesh, u"AnimSets", &axe_set), put(mesh, u"AnimSets", &bare_set);
            ScriptObject& graph = *(in(*p.arms, u"m_AnimGraph") = &make(u"OurGameAnim.AnimGraph"));
            in(*p.arms, u"m_ActiveState") = in(graph, u"m_InitialState") = a.idle = &make(u"OurGameAnim.AnimStateVolatile"), in(*a.idle, u"m_AnimStageNode") = p.arms;
            a.body = &make(cls), a.arms = &make(cls);
            in(*a.body, u"m_AnimStageNode") = p.body, in(*a.arms, u"m_AnimStageNode") = p.arms, p.state.transient = p.info;
            if (program.IsA(a.body->type->id, program.Find(u"OurGameAnim.AnimStateTransition")))
                in(*a.body, u"m_NextState") = p.rest, in(*a.arms, u"m_NextState") = a.idle;
            if (with_body)
                leads(*p.stand, action, *a.body);
            if (with_arms)
                leads(*a.idle, action, *a.arms);
            return a;
        }

        auto on_way(ScriptObject& stage) { return in(stage, u"m_TransitionState"); }
        auto ends(Person& p, ScriptObject& stage, const Branch& b, int32_t which, float seen = 0.5f) { real(*b.plays[which], u"NodeTotalWeight") = seen, StatesHearOfEnd(machine, p.state, *p.mesh, stage, *b.node, *b.plays[which]); }
        auto top(ScriptObject& stage) { return at(stage, u"ActiveChild", list(stage, u"ActiveChild").count - 1); } // what plays last on a stage

        auto plays(ScriptObject& stage, const Branch& b, int32_t which, float seconds)
        {
            return list(stage, u"ActiveChild").count && at(stage, u"Children", top(stage).Get<int32_t>(u"Index")).Get<ScriptObject*>(u"Anim") == b.node && top(stage).Get<int32_t>(u"LinkIndex") == which && Near(top(stage).Get<float>(u"BlendTime"), seconds) &&
                   top(stage).Get<float>(u"TargetWeight") == 1 && yes(*b.plays[which], u"bPlaying");
        }

        auto sets(ScriptObject& mesh)
        {
            const ScriptArray& all = list(mesh, u"AnimSets");
            return std::vector<ScriptObject*>(reinterpret_cast<ScriptObject**>(all.data), reinterpret_cast<ScriptObject**>(all.data) + all.count);
        }

        using Sets = std::vector<ScriptObject*>;

        struct Fall
        {
            ScriptObject* what = nullptr;
            float fast_for = 0;
            Vector velocity{}, spin{};
        };
        std::vector<Fall> falls; // what began to fall

        explicit People(ScriptProgram& given) : program(given)
        {
            for (const char16_t* one : { u"SHGame.LocomotionStyleWalk", u"SHGame.LocomotionStyleStrafe" })
                yes(*machine.DefaultObject(kind(one)), u"bLooking") = true;
            yes(*machine.DefaultObject(kind(u"SHGame.LocomotionStyleStrafe")), u"bIsStrafing") = true;
            Inside(machine, shape, u"SkelMeshRUID").Get<int32_t>(u"A") = 7;
            machine.Register(u"SHGame.SHPickup.EnablePhysics", [this](NativeCall& call) { falls.push_back({ call.self, call.Get<float>(0), call.Get<Vector>(1), call.Get<Vector>(2) }); });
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
            for (const auto& [id, set] : { std::pair{ u"AXE", &axe_set }, std::pair{ u"noweapon", &bare_set }, std::pair{ u"DefaultWeapon", &plain_set } })
            {
                const Members record = more(cache, u"m_ItemRecords");
                record.Get<std::u16string>(u"m_ItemID") = id;
                const ObjectVariable& sets = *record.Type().by_name.at({ world.Names().Index(u"m_AnimSets"), 0 });
                ScriptArray& all = record.Get<ScriptArray>(u"m_AnimSets");
                InsertInArray(*sets.element, all, 0, 3);
                reinterpret_cast<ScriptObject**>(all.data)[1] = &own_set, reinterpret_cast<ScriptObject**>(all.data)[2] = set;
            }
        }
    };

    // Runs all of it, and says how it went
    template <class Test>
    int RunTest()
    {
        std::setvbuf(stdout, nullptr, _IONBF, 0); // a crash shows what came before it
        std::string error;
        ScriptProgram program;
        try
        {
            for (const auto& [name, data] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurEngine", Pictures() }, std::pair{ u"OurGameFramework", Actions() }, std::pair{ u"OurGameAnim", Game() }, std::pair{ u"SHGame", Title() }, std::pair{ u"OurGameAI", Services() }, std::pair{ u"SHGameAI", Minds() } })
            {
                auto package = Package::Parse(data, error);
                if (!package || !program.Add(name, std::move(*package), error))
                {
                    std::printf("FAIL: %s\n", error.c_str());
                    return 1;
                }
            }
            Test(program).Run();
        }
        catch (const std::exception& e)
        {
            if (std::string_view(e.what()).starts_with("built without")) // solid bodies
                return std::puts(e.what()), 77;
            std::printf("FAIL: %s\n", e.what());
            return 1;
        }
        std::printf("%s\n", g_failures ? "FAILED" : "all passed");
        return g_failures ? 1 : 0;
    }
}
