// What the player's camera shows in each frame: its ways to look, paths, the level's cameras, films that shake it, and walls in its way. On
// small packages made here (no game data). The comparison with the original is RunViews in native/parity/script_test.cpp.

#include "world_checks.h"
#include "camera_parts.h"
#include "components.h"
#include "puzzles.h"
#include "sequences.h"
#include "test_words.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;
    using namespace CameraParts;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    void Shapes(Words& words) // structures that both packages use
    {
        words.Usual();
        words.Structure("Plane", "real: X Y Z W"), words.Structure("Matrix", "Plane: XPlane YPlane ZPlane WPlane"), words.Structure("Quat", "real: X Y Z W");
        words.Structure("Vector2D", "real: X Y"), words.Structure("Picture", "real: Bloom"), words.Structure("TPOV", "Vector: Location Rotator: Rotation real: FOV");
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        Shapes(words);
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer Class ObjectArchetype name: Name", root);
        words.Structure("BoxSphereBounds", "Vector: Origin BoxExtent real: SphereRadius"), words.Structure("LightingChannelContainer", "flag: bInitialized Static Dynamic CompositeDynamic");
        const auto from_there = [](Code& c, const std::vector<Member>& v) { // where the plain camera of this test is
            c.Do(Op::Let).Variable(Op::LocalOutVariable, v[0].object).Do(Op::VectorConstant), c.bytes.U32(0x43FA0000), c.bytes.U32(0), c.bytes.U32(0);
            c.Do(Op::Return).Do(Op::Nothing);
        };
        const int32_t actor = With(m, build, words, "Actor", root, "one: Owner Base BaseSkelComponent CollisionComponent PhysicsVolume PendingTouch WorldInfo Instigator things: Attached Components AllComponents Touching Children GeneratedEvents LatentActions "
            "Vector: Location RelativeLocation Velocity Acceleration AngularVelocity Floor DrawScale3D PrePivot flag: bStatic bHidden bDeleteMe bNoDelete bNetDirty bMovable bWorldGeometry bHardAttach bIgnoreBaseRotation bCollideActors "
            "bCollideWorld bCollideWhenPlacing bBlockActors bNoEncroachCheck bCollideAsEncroacher bIgnoreEncroachers bPushedByEncroachers bJustTeleported bPendingDelete bIsMoving bTickIsDisabled bShadowParented bAlwaysEncroachCheck "
            "bForceNetUpdate bStationary bProjTarget bCollideComplex bMoveIgnoresDestruction bForceOctreeSNFilter bComponentOutsideWorld bIgnoreRigidBodyPawns bTearOff bBlocksTeleport bBlocksNavigation BlockRigidBody name: BaseBoneName "
            "Rotator: Rotation RelativeRotation byte: Physics RemoteRole Role CollisionType ReplicatedCollisionType real: DrawScale LastRenderTime", {
            { "GetActorEyesViewPoint", "Vector: Place Rotator: Turn", "", false, from_there }, { "PhysicsVolumeChange", "one: Other", "", false }, { "Touch", "one: Other OtherComp Vector: HitLocation HitNormal", "", false },
            { "UnTouch", "one: Other", "", false }, { "Bump", "one: Other OtherComp Vector: HitNormal", "", false }, { "EncroachingOn", "one: Other", "flag: ReturnValue", false }, { "EncroachedBy", "one: Other", "", false } });
        cls("WorldInfo", actor, "one: Pauser Game ControllerList byte: NetMode real: TimeSeconds PauseDelay flag: bBegunPlay bRequestedBlockOnAsyncLoading");
        With(m, build, words, "Pawn", actor, "one: Controller Mesh CylinderComponent HeadVolume PhysicsPushBody flag: bForceFloorCheck bCrawler whole: Health real: MaxStepHeight BaseEyeHeight", { { "HeadVolumeChange", "one: Other", "", false } });
        const int32_t controller = With(m, build, words, "Controller", actor, "one: Pawn NextController", { { "NotifyHeadVolumeChange", "one: Other", "flag: ReturnValue", false }, { "NotifyPhysicsVolumeChange", "one: Other", "", false },
            { "NotifyBump", "one: Other Vector: HitNormal", "flag: ReturnValue", false } });
        cls("PlayerController", controller, "one: PlayerCamera PlayerInput"), cls("PlayerInput", root, "real: RawJoyUp RawJoyRight");
        const int32_t brush = cls("Brush", actor, ""), volume = cls("Volume", brush, "");
        cls("BlockingVolume", volume, "flag: bBlockCamera");
        const int32_t of_primitive = cls("PrimitiveComponent", root, "one: Owner FogVolumeComponent LightEnvironment PreviousLightEnvironment ShadowParent BodyInstance PhysMaterialOverride Matrix: LocalToWorld CachedParentToWorld "
            "BoxSphereBounds: Bounds Vector: Translation Scale3D Rotator: Rotation LightingChannelContainer: LightingChannels real: Scale BoundsScale LocalToWorldDeterminant CachedMaxDrawDistance MaxDrawDistance LastRenderTime whole: Scene "
            "things: DecalList DecalsToReattach byte: TickGroup flag: bAttached bNeedsReattach bNeedsUpdateTransform CollideActors BlockActors BlockRigidBody BlockZeroExtent BlockNonZeroExtent AlwaysCheckCollision AbsoluteTranslation "
            "AbsoluteRotation AbsoluteScale bAcceptsLights bUsePrecomputedShadows bDontForceEnableDynamicChannel bHasExplicitShadowParent CastShadow bCastDynamicShadow bWasSNFiltered CanBlockCamera");
        cls("CylinderComponent", of_primitive, "real: CollisionRadius CollisionHeight");
        cls("SkeletalMeshComponent", of_primitive, "one: Animations SkeletalMesh");
        words.Structure("AnimGroup", "name: GroupName real: SynchPctPosition"), words.Structure("AnimBlendChild", "one: Anim");
        cls("AnimTree", root, "list-AnimGroup: AnimGroups list-AnimBlendChild: Children");

        words.Structure("TCameraCache", "real: TimeStamp TPOV: POV"), words.Structure("TViewTarget", "one: Target Controller TPOV: POV real: AspectRatio one: PRI");
        cls("Camera", actor, "one: PCOwner AnimCameraActor TCameraCache: CameraCache TViewTarget: ViewTarget things: ModifierList ActiveAnims FreeAnims flag: bConstrainAspectRatio real: CamOverridePostProcessAlpha Picture: CamPostProcessSettings");
        cls("CameraActor", actor, "one: DrawFrustum flag: bConstrainAspectRatio real: AspectRatio FOVAngle CamOverridePostProcessAlpha Picture: CamOverridePostProcess");
        cls("CameraAnim", root, "one: CameraInterpGroup real: AnimLength BaseFOV BasePPSettingsAlpha Picture: BasePPSettings");
        cls("CameraAnimInst", root, "one: CamAnim InterpGroupInst MoveTrack MoveInst SourceAnimNode real: CurTime BlendInTime BlendOutTime CurBlendInTime CurBlendOutTime PlayRate BasePlayScale TransientScaleModifier CurrentBlendWeight RemainingTime "
            "LastPPSettingsAlpha Picture: LastPPSettings flag: bLooping bFinished bAutoReleaseWhenFinished bBlendingIn bBlendingOut byte: PlaySpace Matrix: UserPlaySpaceMatrix");
        words.Structure("WaveformSample", "byte: LeftAmplitude RightAmplitude LeftFunction RightFunction real: Duration");
        cls("ForceFeedbackWaveform", root, "list-WaveformSample: Samples");
        const int32_t modifier = With(m, build, words, "CameraModifier", root, "real: Alpha TargetAlpha AlphaInTime AlphaOutTime flag: bDisabled bPendingDisable", {
            { "DisableModifier", "flag: bImmediate", "", false } });
        words.Structure("FOscillator", "real: Amplitude Frequency"), words.Structure("VOscillator", "FOscillator: X Y Z"), words.Structure("ROscillator", "FOscillator: Pitch Yaw Roll");
        words.Structure("CameraShakeInstance", "one: SourceShake AnimInst real: OscillatorTimeRemaining CurrentBlendInTime CurrentBlendOutTime Scale FOVSinOffset flag: bBlendingIn bBlendingOut Vector: LocSinOffset RotSinOffset byte: PlaySpace Matrix: UserPlaySpaceMatrix");
        cls("CameraModifier_CameraShake", modifier, "list-CameraShakeInstance: ActiveShakes");
        cls("CameraShake", root, "real: OscillationBlendInTime OscillationBlendOutTime VOscillator: LocOscillation ROscillator: RotOscillation FOscillator: FOVOscillation");

        words.Structure("InterpCurvePointVector", "real: InVal Vector: OutVal ArriveTangent LeaveTangent byte: InterpMode"), words.Structure("InterpCurveVector", "list-InterpCurvePointVector: Points byte: InterpMethod");
        words.Structure("InterpCurvePointFloat", "real: InVal OutVal ArriveTangent LeaveTangent byte: InterpMode"), words.Structure("InterpCurveFloat", "list-InterpCurvePointFloat: Points byte: InterpMethod");
        words.Structure("InterpLookupPoint", "name: GroupName real: Time"), words.Structure("InterpLookupTrack", "list-InterpLookupPoint: Points"), words.Structure("EventTrackKey", "real: Time name: EventName");
        const int32_t track = cls("InterpTrack", root, "flag: bDisableTrack bIsRecording bIsAnimControlTrack byte: ActiveCondition one: TrackInstClass");
        cls("InterpTrackMove", track, "InterpCurveVector: PosTrack EulerTrack InterpLookupTrack: LookupTrack flag: bUseQuatInterpolation byte: MoveFrame RotMode name: LookAtGroupName"), cls("InterpTrackEvent", track, "list-EventTrackKey: EventTrack");
        cls("InterpTrackFloatProp", track, "name: PropertyName InterpCurveFloat: FloatTrack");
        cls("InterpGroup", root, "things: InterpTracks"), cls("InterpGroupInst", root, "one: Group GroupActor things: TrackInst");
        const int32_t inst = cls("InterpTrackInst", root, "");
        cls("InterpTrackInstMove", inst, "Matrix: InitialTM Quat: InitialQuat");
        // Level scripts
        words.Structure("SeqOpInputLink", "text: LinkDesc flag: bHasImpulse"), words.Structure("SeqOpOutputLink", "text: LinkDesc flag: bHasImpulse bDisabled");
        cls("SequenceAction", cls("SequenceOp", root, "one: ParentSequence flag: bActive bLatentExecution bAutoActivateOutputLinks list-SeqOpInputLink: InputLinks list-SeqOpOutputLink: OutputLinks"), "things: Targets");
        return m.Finish();
    }

    std::vector<uint8_t> Nodes()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        t.Class("CustomAnimTree", m.Import("Engine", "AnimTree"), {});
        t.Class("AnimStageNode", t.anything, words("one: m_ActiveState m_TransitionState m_ActiveAction"));
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        Shapes(words);
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        const auto from = [&](const char* name) { return m.Import("Engine", name); };
        words.Structure("Blend", "real: Weight TargetWeight BlendTime2Go BlendExponent one: CameraMode CameraActor byte: BlendType real: HoldTime flag: bCinematicMode bBlended Rotator: SrcRotation DstRotation");
        With(m, build, words, "SHPlayerCamera", from("Camera"), "whole: UpdateTag flag: bDebugCamera bLockCamera bCameraStateFrozen bZoomEnabled bOtherWorld bViewRotationCut bCamActorBlendRotSet things: CameraModes CameraModeInstancePool CameraOffsetModifierClasses "
            "CameraFOVModifierClasses one: ActiveCameraMode PreviousCameraMode ShakeCameraAnimInst ShakeCameraTarget ShakeForceFeedbackWaveform list-Blend: CameraBlendList CameraActors CameraPaths real: CameraOffsetModifier TargetCameraOffsetModifier "
            "CameraOffsetModifierInterpTime2Go CameraFOVModifier TargetCameraFOVModifier CameraFOVModifierInterpTime2Go SwitchWorldBlendTime CameraRadius MinFOV MaxFOV PreviousDistance DistanceInterpTime ShakeDuration ShakeMinDistance "
            "ShakeMaxDistance ShakeMinDistanceScale ShakeMaxDistanceScale ShakeMinDistanceRate ShakeMaxDistanceRate ShakeBlendOut ShakeBlendWeight ShakeBlendTargetWeight ShakeBlendTime2Go RollAngle TargetRollAngle Time2TargetRollAngle MeshShift "
            "MeshShiftTestDistance MeshShiftMaxDistance MeshShiftInterpTime byte: ShakeMinLeftAmplitude ShakeMaxLeftAmplitude ShakeMinRightAmplitude ShakeMaxRightAmplitude Rotator: ViewRotationCut CameraActorViewRotation CamActorBlendSrcRot "
            "CamActorBlendDstRot Matrix: PawnMatrix",
            { { "StopShakeForceFeedbackWaveform", "", "", false }, { "InitCameraModes", "", "", true } });
        const int32_t mode = cls("CameraMode", t.anything, "one: Camera ZoomedMode NormalMode OtherWorldMode NormalWorldMode real: Weight BlendExp BlendTime FOV HorizontalSpeedRate VerticalSpeedRate AnimFOVDuration AnimFOVTime AnimFOVMin AnimFOVMax "
            "byte: BlendFunction Vector: PivotLocation CameraOffset CameraTarget SafeLocation Rotator: Rotation Matrix: CameraMatrix whole: UpdateTag flag: bAnimFOV bSinusAnimFOV bSphericalBlend");
        const int32_t orbit = cls("CameraModeOrbit", mode, "real: AngleUpLimit AngleDownLimit AllowInputRotationDelay InputRotationSpeed CollisionTime Vector: DstDirection Rotator: PrevRotation");
        cls("CameraModeOrbitOTW", orbit, "");
        cls("CameraModeMove", orbit, "real: MoveYawRatio InputViewAngularSpeed SpeedRatio TargetSpeedRatio SpeedRatioInterpTime MaxSpeedFOV BobAmplitude MaxMoveYaw flag: bAffectedByPawnSpeed Vector: MaxSpeedCameraOffset");
        cls("CameraModeCombat", orbit, "Rotator: AttackRotation TargetRotation real: CurrentCollDistRatio CollisionDistanceRatio TargetRotationInterpTime ViewAngle ViewAngleBias FocusPointSwitchTime FocusPointInterpTime FinishAttackFOV bFinishAttackOn "
            "FinishAttackFOVTimeIn FinishAttackFOVTimeOut flag: bPrevTickAttackFound bPrevTickBlockFound bDisableTargetRotation bEnableFinishAttackFOV bEnableAttack bEnableBlock bForceBlockDirection bUseFocusPoint "
            "Vector: CurrentFocusPoint TargetFocusPoint FocusPoint FinishAttackLocation");
        cls("CameraModeReverse", mode, ""), cls("CameraModeStrafe", mode, "");
        cls("CameraModeLinked", mode, "one: Actor Vector: ActorLocation RelativeTranslation Rotator: ActorRotation RelativeRotation flag: bUpdateLocation bUpdateRotation");
        const int32_t fixed = cls("CameraModeFixed", mode, "");
        cls("CameraModePushObject", fixed, "Rotator: LocalRotation real: LocalRotationZeroTimer");
        std::vector<Member> balance = words("Rotator: LocalRotation BaseRotation LastRotation flag: bFixRotation bOnDeath one: Base real: Balance TraceTime");
        for (const char* name : { "CameraTranslation", "CameraTargetLocation" })
            balance.push_back({ name, "StructProperty", 0, words.structures.at("Vector"), 0, 3 });
        for (const char* name : { "CameraRoll", "CameraFOV" })
            balance.push_back({ name, "FloatProperty", 0, 0, 0, 3 });
        t.Class("CameraModeTrajectory", fixed, balance);
        cls("CameraModeDeath", mode, "name: BoneName Vector: BoneLocation CameraLocation Rotator: CameraRotation one: Pawn real: BoneLocationInterpTime ApproachSpeed MinDistanceToBone RotationSpeed");
        cls("CameraModeDoorExt", mode, "Rotator: LocalRotation CameraRotation Vector: CameraLocation real: NearClippingPlane OldNearClippingPlane");
        const int32_t eye = cls("CameraModeFixedEye", mode, "Rotator: PreviousModeRotation real: OldNearClippingPlane PanY PanZ");
        const int32_t contest = cls("CameraModeContest", eye, "real: CameraAnimRate CameraAnimTime RollAngle Rotator: ActualRotation TargetRotation one: CameraAnim flag: bCheckCollision");
        cls("CameraModeContestShade", contest, "");
        const int32_t path = cls("CameraModePath", mode, "one: CameraPath ReferenceActor Vector: LineLocation TargetPointOffset whole: LinePointIdx real: BlendInTime BlendOutTime BlendExponent RotationUpLimit RotationDownLimit RotationLeftLimit "
            "RotationRightLimit TranslationInterpTime RotationInterpTime MaxVelocity CameraFOV TargetMinDistance TargetMaxDistance TargetMinDistanceFOVMultiplier TargetMaxDistanceFOVMultiplier flag: bUseRotationFromAnim bSetPlayerCameraRotation "
            "bLimitCameraRotation Matrix: RefMatrix Quat: RefQuat");
        cls("CameraModePathCurve", path, "real: HoldDistance"), cls("CameraModePathPoints", path, "real: HoldDistance CurrentTime"), cls("CameraModePathTrajectory", path, "real: CurrentTime");
        cls("CameraPath", t.anything, "one: CameraPathInterpGroup CameraTargetInterpGroup"), cls("InterpTrackCameraPath", from("InterpTrackMove"), "");
        cls("SHCameraModifier_CameraShake", from("CameraModifier_CameraShake"), "");

        words.Structure("WorldType", "byte: Current"), cls("SHWorldState", t.anything, "WorldType: WorldType"), cls("SHGameInfo", from("Actor"), "one: WorldState");
        cls("SHPlayerController", from("PlayerController"), "flag: bCinematicMode"), cls("SHAnimSkelMeshComponent", from("SkeletalMeshComponent"), "one: LocomotionStyle Vector: ExternalTranslation");
        const int32_t person = cls("SHPawn", from("Pawn"), "flag: bNormalizedMoveVelocity Vector: MoveVelocity InputMove BodyDirection");
        cls("SHPlayerPawn", person, "one: DitherEffect m_InventoryManager m_InventoryController");
        const int32_t action = cls("PawnAction", t.anything, "whole: m_Status"), attack = cls("PawnActionAttack", action, "one: m_Target Vector: m_TargetPosition byte: m_Type real: m_PredictionTime");
        cls("PawnActionAttackStandard", attack, ""), cls("AnimStateMove", t.anything, ""), cls("LocomotionStyleBlock", t.anything, "");
        cls("SHCameraActor", from("CameraActor"), "TPOV: CachedPOV flag: bEnableZoom bTracePlayer bEnableTranslation bMatineeAnimated bRotationControlledByPlayerCamera real: ZoomSpeedRatio MinZoomAngle MaxZoomAngle AngleUpLimit AngleDownLimit "
            "AngleLeftLimit AngleRightLimit TranslationTime Vector: PlayerTracePointOffset InputTranslation AppliedInputTranslation Rotator: LocalRotation InitRotation Vector2D: MinTranslation MaxTranslation one: AudioComponent_TurnRight "
            "AudioComponent_TurnLeft AudioComponent_TurnUp AudioComponent_TurnDown AudioComponent_ZoomIn AudioComponent_ZoomOut");
        // A puzzle that has the camera, and its screen, which has no film here
        cls("Fades", t.anything, "flag: bIsEnabled real: DitherStrength things: Materials");
        cls("PuzzleManager", t.anything, "text: ActivePuzzle flag: bCountTime"), cls("GuiScreen_Puzzle", t.anything, "one: Client flag: bIsFocused bCountIntoStats bAutoReset bIsLoaded texts: ActionLinks"), cls("SeqAct_RedeemCode", t.anything, "");
        words.Structure("Group", "text: m_Name whole: m_ILinkFirst m_ILinksNum m_OLinkFirst m_OLinksNum"), words.Structure("CameraAnimData", "one: CameraAnim real: Duration BlendInTime BlendOutTime");
        words.Structure("Observer", "real: BlendInTime BlendOutTime Vector: LocationOffset Rotator: RotationOffset one: OldCameraModeClass CameraMode flag: bDeactivating one: CameraActor"), words.Structure("Effects", "one: PostProcess real: GlobalBlendTime");
        words.Structure("PuzzleFilms", "text: Group Name list-CameraAnimData: Stack one: Inst");
        With(m, build, words, "SeqAct_Puzzle", from("SequenceAction"),
             "list-Group: Groups one: Puzzle Screen Observer: PuzzleObserver Effects: PuzzlePostProcess list-CameraAnimData: PuzzleEntryCameraAnims PuzzleLeaveCameraAnims PuzzleSuccessCameraAnims real: SuccessDelay byte: PuzzleState RequestedFocus "
             "flag: bSuccessful PuzzleFilms: AnimData text: Settings Result texts: PendingActions",
             { { "NotifyFocusChanged", "flag: Focused", "" }, { "NotifyClose", "", "" } });
        return m.Finish();
    }

    bool Near(float a, float b, float by = 0.05f) { return std::fabs(a - b) < by; }
    bool Near(const Vector& a, const Vector& b, float by = 0.05f) { return Near(a.x, b.x, by) && Near(a.y, b.y, by) && Near(a.z, b.z, by); }
    bool Near(const Rotator& a, const Rotator& b, int32_t by = 6)
    {
        const auto one = [&](int32_t x, int32_t y) { return std::abs(int32_t(int16_t(uint16_t(x - y)))) <= by; };
        return one(a.pitch, b.pitch) && one(a.yaw, b.yaw) && one(a.roll, b.roll);
    }

    struct Test
    {
        ScriptProgram& program;
        ObjectWorld world{ program };
        ScriptMachine machine{ program, world };
        EngineState state;
        ScriptObject *info = nullptr, *player = nullptr, *person = nullptr, *camera = nullptr, *orbit = nullptr, *films = nullptr;
        int made = 0;

        auto class_of(const std::u16string& path) -> ScriptObject*
        {
            const DefinitionId id = program.Find(path);
            return world.Refer(id.package, id.object);
        }
        auto make(const std::u16string& cls) -> ScriptObject&
        {
            const std::string number = std::to_string(made++);
            ScriptObject& o = *world.Create(program.Find(cls), u"Town.thing" + std::u16string(number.begin(), number.end()));
            in(o, u"Class") = class_of(cls);
            return o;
        }
        template <typename T> T& the(ScriptObject& o, const char16_t* n) { return Field<T>(machine, o, n); }
        ScriptObject*& in(ScriptObject& o, const char16_t* n) { return the<ScriptObject*>(o, n); }
        float& real(ScriptObject& o, const char16_t* n) { return the<float>(o, n); }
        bool& yes(ScriptObject& o, const char16_t* n) { return the<bool>(o, n); }
        Vector& vector(ScriptObject& o, const char16_t* n) { return the<Vector>(o, n); }
        Rotator& turned(ScriptObject& o, const char16_t* n) { return the<Rotator>(o, n); }
        Members add(ScriptObject& o, const char16_t* n)
        {
            ScriptArray& all = the<ScriptArray>(o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            return InList(machine, o, n, all, all.count - 1);
        }
        void clear(ScriptObject& o, const char16_t* n) { ResizeArray(ElementOf(machine, o, n), the<ScriptArray>(o, n), 0); }
        int32_t count(ScriptObject& o, const char16_t* n) { return the<ScriptArray>(o, n).count; }

        auto thing(const char16_t* cls, const Vector& at) -> ScriptObject&
        {
            ScriptObject& o = make(cls);
            vector(o, u"Location") = at, vector(o, u"DrawScale3D") = { 1, 1, 1 }, real(o, u"DrawScale") = 1, in(o, u"WorldInfo") = in(o, u"PhysicsVolume") = info, yes(o, u"bMovable") = true;
            return o;
        }
        // Something that others run into
        auto body(const char16_t* cls, const Vector& at, float radius, float height) -> ScriptObject&
        {
            ScriptObject &o = thing(cls, at), &part = make(u"Engine.CylinderComponent");
            in(o, u"CollisionComponent") = &part, Steps::Append(machine, o, u"Components", &part);
            vector(part, u"Scale3D") = { 1, 1, 1 }, real(part, u"Scale") = real(part, u"BoundsScale") = 1, real(part, u"CollisionRadius") = radius, real(part, u"CollisionHeight") = height;
            for (const char16_t* flag : { u"CollideActors", u"BlockActors", u"BlockNonZeroExtent", u"BlockZeroExtent", u"CanBlockCamera" })
                yes(part, flag) = true;
            for (const char16_t* flag : { u"bCollideActors", u"bBlockActors", u"bCollideWorld", u"bMovable" })
                yes(o, flag) = true;
            AttachComponent(machine, state, part, &o, ActorToWorld(machine, o));
            return o;
        }
        auto mode(const std::u16string& cls, const Vector& eye = { -100, 0, 0 }) -> ScriptObject&
        {
            ScriptObject& o = make(u"SHGame.CameraMode" + cls);
            in(o, u"Camera") = camera, real(o, u"FOV") = 60, vector(o, u"PivotLocation") = vector(o, u"SafeLocation") = { 0, 0, 50 }, the<Matrix>(o, u"CameraMatrix") = Matrix::FromRotationAndOrigin({}, eye), the<int32_t>(o, u"UpdateTag") = -5;
            if (cls == u"Orbit" || cls == u"Move" || cls == u"Combat" || cls == u"OrbitOTW")
                real(o, u"CollisionTime") = 1;
            Steps::Append(machine, *camera, u"CameraModes", &o);
            return o;
        }
        void show(const char16_t* list, ScriptObject* what, float weight, float target = 1, float time = 0, bool of_level = false)
        {
            const Members one = add(*camera, list);
            one.Get<ScriptObject*>(of_level ? u"CameraActor" : u"CameraMode") = what, one.Get<float>(u"Weight") = weight, one.Get<float>(u"TargetWeight") = target, one.Get<float>(u"BlendTime2Go") = time, one.Get<float>(u"BlendExponent") = 1;
        }
        // Only this way to look, or this one after another
        void only(ScriptObject& one, ScriptObject* before = nullptr, float time = 0)
        {
            for (const char16_t* list : { u"CameraBlendList", u"CameraActors", u"CameraPaths" })
                clear(*camera, list);
            if (before)
                show(u"CameraBlendList", before, 1);
            show(u"CameraBlendList", &one, before ? 0.0f : 1.0f, 1, time);
            in(*camera, u"ActiveCameraMode") = &one;
        }
        View see(float seconds = 0.5f)
        {
            const Members out = Inside(machine, *camera, u"ViewTarget"), pov = out.Inside(u"POV");
            UpdateView(machine, state, *camera, out, seconds);
            const View view{ pov.Get<Vector>(u"Location"), pov.Get<Rotator>(u"Rotation"), pov.Get<float>(u"FOV") };
            const Members known = Inside(machine, *camera, u"CameraCache").Inside(u"POV");
            known.Get<Vector>(u"Location") = view.at, known.Get<Rotator>(u"Rotation") = view.turned, known.Get<float>(u"FOV") = view.fov;
            return view;
        }
        static bool Same(const View& v, const Vector& at, const Rotator& turned, float fov) { return Near(v.at, at) && Near(v.turned, turned) && Near(v.fov, fov); }

        struct Point
        {
            float time;
            Vector at;
        };
        auto track(const char16_t* cls, std::initializer_list<Point> points, const char16_t* curve = u"PosTrack") -> ScriptObject&
        {
            ScriptObject& o = make(cls);
            for (const char16_t* one : { u"PosTrack", u"EulerTrack" })
            {
                const Members c = Inside(machine, o, one);
                ScriptArray& all = c.Get<ScriptArray>(u"Points");
                ResizeArray(c.ElementOf(u"Points"), all, int32_t(points.size()));
                int32_t i = 0;
                for (const Point& p : points)
                {
                    const Members key(machine, *c.ElementOf(u"Points").structure, all.data + size_t(i++) * c.ElementOf(u"Points").element_size);
                    key.Get<float>(u"InVal") = p.time, key.Get<Vector>(u"OutVal") = std::u16string(one) == curve ? p.at : Vector{};
                }
            }
            return o;
        }
        auto path(ScriptObject& mode, std::initializer_list<Point> points) -> ScriptObject&
        {
            ScriptObject &way = make(u"SHGame.CameraPath"), &group = make(u"Engine.InterpGroup");
            in(mode, u"CameraPath") = &way, in(way, u"CameraPathInterpGroup") = &group, the<int32_t>(mode, u"LinePointIdx") = -1, real(mode, u"CameraFOV") = 70, the<Matrix>(mode, u"RefMatrix") = Identity();
            Steps::Append(machine, group, u"InterpTracks", &track(u"SHGame.InterpTrackCameraPath", points));
            return group;
        }
        auto film(float lasts, const Vector& from, const Vector& to) -> ScriptObject&
        {
            ScriptObject &one = make(u"Engine.CameraAnimInst"), &anim = make(u"Engine.CameraAnim"), &group = make(u"Engine.InterpGroup"), &inst = make(u"Engine.InterpGroupInst"), &way = track(u"Engine.InterpTrackMove", { { 0, from }, { lasts, to } }),
                         &way_inst = make(u"Engine.InterpTrackInstMove");
            Steps::Append(machine, group, u"InterpTracks", &way), Steps::Append(machine, inst, u"TrackInst", &way_inst), in(way, u"Outer") = &group, in(way_inst, u"Outer") = &inst, in(inst, u"Group") = &group, in(inst, u"GroupActor") = films, in(anim, u"CameraInterpGroup") = &group;
            real(anim, u"AnimLength") = lasts, real(anim, u"BaseFOV") = 90, in(one, u"CamAnim") = &anim, in(one, u"InterpGroupInst") = &inst, in(one, u"MoveTrack") = &way, in(one, u"MoveInst") = &way_inst;
            the<uint8_t>(way, u"MoveFrame") = 1, the<Matrix>(way_inst, u"InitialTM") = Identity(), Inside(machine, way_inst, u"InitialQuat").Get<float>(u"W") = 1;
            real(one, u"PlayRate") = real(one, u"BasePlayScale") = real(one, u"TransientScaleModifier") = 1;
            return one;
        }

        explicit Test(ScriptProgram& p) : program(p)
        {
            RegisterPlayerCamera(machine, state);
            info = &make(u"Engine.WorldInfo"), player = &thing(u"SHGame.SHPlayerController", {}), camera = &thing(u"SHGame.SHPlayerCamera", {});
            state.levels.resize(1), state.levels[0].actors = { info }, state.playing = true, in(*info, u"PhysicsVolume") = info, yes(*info, u"bBegunPlay") = true;
            in(*info, u"ControllerList") = player, in(*player, u"PlayerCamera") = camera, in(*camera, u"PCOwner") = player, in(*player, u"PlayerInput") = &make(u"Engine.PlayerInput");
            films = &thing(u"Engine.CameraActor", {}), in(*camera, u"AnimCameraActor") = films;
            ScriptObject& usual = *machine.DefaultObject(class_of(u"Engine.CameraActor"));
            real(usual, u"FOVAngle") = 90, real(usual, u"DrawScale") = 1, vector(usual, u"DrawScale3D") = { 1, 1, 1 };
            for (const char16_t* one : { u"CameraOffsetModifier", u"CameraFOVModifier" })
                real(*camera, one) = 1;
            real(*camera, u"MinFOV") = 10, real(*camera, u"MaxFOV") = 120, real(*camera, u"CameraRadius") = 5;
            person = &body(u"SHGame.SHPlayerPawn", {}, 20, 50), in(*person, u"CylinderComponent") = in(*person, u"CollisionComponent"), in(*player, u"Pawn") = person, in(*person, u"Controller") = player, the<int32_t>(*person, u"Health") = 100;
            real(*person, u"MaxStepHeight") = 20;
            orbit = &mode(u"Orbit"), only(*orbit);
        }

        void Player()
        {
            View v = see();
            Expect(Same(v, { -100, 0, 50 }, {}, 60) && Near(vector(*camera, u"Location"), { -100, 0, 50 }) && the<int32_t>(*camera, u"UpdateTag") == 1 && Near(real(*camera, u"PreviousDistance"), 100), "behind the player");
            turned(*orbit, u"Rotation").yaw = 16384, turned(*orbit, u"PrevRotation").yaw = 16384, v = see();
            Expect(Same(v, { 0, -100, 50 }, { 0, 16384, 0 }, 60) && Near(turned(*camera, u"Rotation"), { 0, 16384, 0 }), "turned to a side");
            turned(*orbit, u"Rotation") = turned(*orbit, u"PrevRotation") = {};
            PutActor(machine, state, *person, { 0, 0, 100 }, true, false), v = see(0.03f);
            const bool slowly = v.at.z > 100 && v.at.z < 149;
            v = see();
            Expect(slowly && Near(v.at.z, 150), "it goes up a little later than the player"), PutActor(machine, state, *person, {}, true, false), see();
            const float up = see().at.z;
            real(*orbit, u"FOV") = 200, v = see();
            const bool most = v.fov == 120;
            real(*orbit, u"FOV") = 60, Steps::Append(machine, *camera, u"CameraFOVModifierClasses", class_of(u"SHGame.CameraModeOrbit")), real(*camera, u"TargetCameraFOVModifier") = 0.5f, real(*camera, u"CameraFOVModifierInterpTime2Go") = 1;
            real(*camera, u"TargetRollAngle") = 90, real(*camera, u"Time2TargetRollAngle") = 1, v = see();
            Expect(up == 50 && most && Near(v.fov, 45) && Near(v.turned.roll, 8192.0f, 3), "how wide it sees, and how it leans, change bit by bit"), v = see();
            Expect(Near(v.fov, 30) && Near(v.turned.roll, 16384.0f, 3), "until they are as wanted");
            clear(*camera, u"CameraFOVModifierClasses"), real(*camera, u"CameraFOVModifier") = 1, real(*camera, u"RollAngle") = 0;
            yes(*orbit, u"bAnimFOV") = true, real(*orbit, u"AnimFOVDuration") = 4, real(*orbit, u"AnimFOVMin") = 40, real(*orbit, u"AnimFOVMax") = 80, v = see();
            const float first = v.fov;
            yes(*orbit, u"bSinusAnimFOV") = true, v = see();
            Expect(Near(first, 50) && Near(v.fov, 80), "or go up and down"), yes(*orbit, u"bAnimFOV") = false;
            in(*player, u"Pawn") = nullptr, v = see();
            Expect(Near(v.fov, 80), "without a person nothing changes"), in(*player, u"Pawn") = person;

            ScriptObject& mesh = make(u"SHGame.SHAnimSkelMeshComponent");
            in(*person, u"Mesh") = &mesh, real(*camera, u"MeshShiftTestDistance") = 130, real(*camera, u"MeshShiftMaxDistance") = 20, see();
            Expect(Near(vector(mesh, u"ExternalTranslation"), { 20, 0, 0 }), "a body close to the eye is drawn farther away"), real(*camera, u"MeshShiftTestDistance") = 0, see();
            Expect(Near(vector(mesh, u"ExternalTranslation"), {}), "and back");
        }

        void Fading()
        {
            ScriptObject &strafe = mode(u"Strafe", { -50, 0, 0 }), &reverse = mode(u"Reverse", { -80, 0, 0 });
            only(strafe, orbit, 1);
            View v = see();
            Expect(Near(v.at, { -75, 0, 50 }) && count(*camera, u"CameraBlendList") == 2 && real(strafe, u"Weight") == 0.5f, "half way from one way to look to another");
            v = see();
            Expect(Near(v.at, { -50, 0, 50 }) && count(*camera, u"CameraBlendList") == 1, "and then only that");
            real(*camera, u"DistanceInterpTime") = 1, only(*orbit), v = see();
            Expect(Near(v.at, { -75, 0, 50 }), "farther away only slowly"), real(*camera, u"DistanceInterpTime") = 0;
            turned(*person, u"Rotation").yaw = 32768, only(reverse), v = see();
            Expect(Near(v.at, { 80, 0, 50 }) && Near(v.turned, { 0, 32768, 0 }), "with the player's own turns");
            turned(*person, u"Rotation").yaw = 0, turned(strafe, u"Rotation").yaw = 16384, yes(strafe, u"bSphericalBlend") = true, the<Matrix>(strafe, u"CameraMatrix") = the<Matrix>(*orbit, u"CameraMatrix"), only(strafe, orbit, 1), v = see();
            Expect(Near(v.at, { -70.71f, -70.71f, 50 }) && Near(v.turned, { 0, 8192, 0 }), "around the player");
            turned(strafe, u"Rotation") = {};
            ScriptObject& closer = mode(u"Strafe", { -50, 0, 0 });
            constexpr float kModes[] = { 0.25f, 0.15625f, 0.0625f, 0.5f, 0.125f }; // a quarter of the way, as each kind shows it
            for (uint8_t kind = 0; kind < 5; kind++)
            {
                only(closer, orbit, 4);
                const Members second = InList(machine, *camera, u"CameraBlendList", the<ScriptArray>(*camera, u"CameraBlendList"), 1);
                second.Get<uint8_t>(u"BlendType") = kind, second.Get<float>(u"BlendExponent") = 2, v = see(1);
                Expect(Near(v.at.x, MulAdd(50.0f, kModes[kind], -100.0f), 0.01f), "each kind of fading from one way to look to another");
            }

            ScriptObject &game = thing(u"SHGame.SHGameInfo", {}), &now = make(u"SHGame.SHWorldState"), &far = mode(u"OrbitOTW", { -30, 0, 0 });
            in(*info, u"Game") = &game, in(game, u"WorldState") = &now, Inside(machine, now, u"WorldType").Get<uint8_t>(u"Current") = 1, in(*orbit, u"OtherWorldMode") = class_of(u"SHGame.CameraModeOrbitOTW"), only(*orbit), v = see();
            Expect(yes(*camera, u"bOtherWorld") && in(*camera, u"ActiveCameraMode") == &far && Near(v.at, { -30, 0, 50 }), "another view in the Otherworld");
            in(*info, u"Game") = nullptr, yes(*camera, u"bOtherWorld") = false, in(*orbit, u"OtherWorldMode") = nullptr, only(*orbit), see();
        }

        // One way to look of each class: the classes of a class behind it, in the order of the alphabet
        void Kinds()
        {
            ScriptObject& old = *orbit;
            show(u"CameraActors", films, 1, 1, 0, true), Steps::Append(machine, *camera, u"CameraModeInstancePool", &old), real(*camera, u"CameraFOVModifierInterpTime2Go") = 3;
            alignas(8) std::byte block[16]{};
            machine.Call(*camera, *machine.FindFunction(*camera, machine.NameFrom(u"InitCameraModes")), block, nullptr);
            const ScriptArray& modes = the<ScriptArray>(*camera, u"CameraModes");
            std::vector<std::u16string> names;
            bool known = true;
            for (int32_t i = 0; i < modes.count; i++)
            {
                ScriptObject& one = *reinterpret_cast<ScriptObject**>(modes.data)[i];
                names.push_back(program.Name(one.type->id)), known &= in(one, u"Camera") == camera && real(one, u"HorizontalSpeedRate") == 1;
            }
            const auto at = [&](const char16_t* name) { return std::find(names.begin(), names.end(), name) - names.begin(); };
            Expect(known && at(u"CameraMode") == 0 && at(u"CameraModeOrbit") < modes.count && at(u"CameraModeCombat") == at(u"CameraModeOrbit") + 1 && at(u"CameraModeMove") == at(u"CameraModeOrbit") + 2 && at(u"CameraModeOrbitOTW") == at(u"CameraModeOrbit") + 3 &&
                       at(u"CameraModePushObject") == at(u"CameraModeFixed") + 1,
                   "a way to look of each class");
            ScriptObject* const active = in(*camera, u"ActiveCameraMode");
            Expect(active && active != &old && program.Name(active->type->id) == u"CameraModeOrbit" && count(*camera, u"CameraModeInstancePool") == 0 && count(*camera, u"CameraActors") == 0 && count(*camera, u"CameraBlendList") == 1 &&
                       real(*camera, u"CameraFOVModifierInterpTime2Go") == 0,
                   "and it begins with the one around the player");
        }

        void Walls()
        {
            ScriptObject& pillar = body(u"Engine.Actor", { -60, 0, 50 }, 10, 60);
            View v = see();
            Expect(v.at.x < -40 && v.at.x > -46, "in front of what is in the way");
            yes(*in(pillar, u"CollisionComponent"), u"CanBlockCamera") = false, real(*orbit, u"CollisionTime") = 1, v = see();
            Expect(Near(v.at.x, -100), "some things are not in its way"), yes(*in(pillar, u"CollisionComponent"), u"CanBlockCamera") = true;
            PutActor(machine, state, pillar, { -60, 60, 50 }, true, false), v = see();
            const bool beside = Near(v.at.x, -100);
            vector(*person, u"Velocity") = { 0, 200, 0 }, v = see(0.1f);
            Expect(beside && v.at.x > -99 && real(*orbit, u"CollisionTime") < 1, "it comes closer before something is in the way");
            vector(*person, u"Velocity") = {}, turned(*orbit, u"PrevRotation").yaw = 1000, v = see(0.1f);
            Expect(real(*orbit, u"CollisionTime") < 1, "also when it turns"), turned(*orbit, u"PrevRotation") = {}, PutActor(machine, state, pillar, { 5000, 0, 0 }, true, false);
            ScriptObject& other = body(u"SHGame.SHPawn", { -50, 0, 50 }, 10, 60);
            real(*orbit, u"CollisionTime") = 1, v = see();
            Expect(Near(v.at.x, -100), "behind somebody there is room"), PutActor(machine, state, other, { -90, 0, 50 }, true, false), real(*orbit, u"CollisionTime") = 1, v = see();
            Expect(v.at.x > -78, "but not in them"), PutActor(machine, state, other, { 5000, 500, 0 }, true, false), real(*orbit, u"CollisionTime") = 1;
            // SafeLocation beside the player: on the side of the camera
            vector(*orbit, u"SafeLocation") = { 20, 0, 50 }, PutActor(machine, state, pillar, { 0, 0, 5000 }, true, false), v = see();
            Expect(Near(v.at.x, -100), "from a safe place"), vector(*orbit, u"SafeLocation") = { 0, 0, 50 };
        }

        void Own()
        {
            ScriptObject &linked = mode(u"Linked"), &door = mode(u"DoorExt"), &push = mode(u"PushObject"), &eye = mode(u"FixedEye", { -10, 0, 0 }), &shade = mode(u"ContestShade", { 7, 8, 9 }), &contest = mode(u"Contest");
            ScriptObject& lamp = thing(u"Engine.Actor", { 300, 0, 0 });
            turned(lamp, u"Rotation").yaw = 16384, vector(*camera, u"Location") = { 1, 2, 3 }, only(linked);
            View v = see();
            Expect(Near(v.at, { 1, 2, 3 }), "tied to nothing it stays"), in(linked, u"Actor") = &lamp, yes(linked, u"bUpdateLocation") = yes(linked, u"bUpdateRotation") = true, vector(linked, u"RelativeTranslation") = { 10, 0, 0 }, v = see();
            Expect(Same(v, { 300, 10, 0 }, { 0, 16384, 0 }, 60), "tied to a thing");
            vector(door, u"CameraLocation") = { 4, 5, 6 }, turned(door, u"Rotation").yaw = 77, only(door), v = see();
            Expect(Same(v, { 4, 5, 6 }, { 0, 77, 0 }, 60), "at a door");
            turned(push, u"LocalRotation").yaw = 16384, only(push), v = see();
            Expect(Same(v, { 0, -100, 50 }, { 0, 16384, 0 }, 60) && turned(push, u"Rotation").yaw == 0, "around something that is pushed");
            real(eye, u"PanY") = 3, real(eye, u"PanZ") = 4, only(eye), v = see();
            Expect(Same(v, { -10, 3, 54 }, {}, 60), "moved a little"), real(shade, u"RollAngle") = 90, only(shade), v = see();
            Expect(Same(v, { 7, 8, 9 }, { 0, 0, 16384 }, 60), "a fixed place in a struggle");

            ScriptObject& moves = film(2, {}, { 0, 40, 0 });
            in(contest, u"CameraAnim") = in(moves, u"CamAnim"), real(contest, u"CameraAnimRate") = 1, real(contest, u"CameraAnimTime") = 1, only(contest), v = see();
            const bool half = Near(v.at, { -100, 20, 50 }) && real(contest, u"CameraAnimTime") == 1.5f;
            real(contest, u"CameraAnimTime") = 1.75f, v = see();
            Expect(half && Near(real(contest, u"CameraAnimTime"), 0.25f), "two who hold on to each other, with a film that begins again");
            in(contest, u"CameraAnim") = nullptr, yes(contest, u"bCheckCollision") = true;
            ScriptObject& wall = body(u"Engine.Actor", { -60, 0, 50 }, 10, 60);
            v = see(1);
            Expect(Near(turned(contest, u"TargetRotation"), { 0, 10923, 0 }) && Near(v.turned, { 0, 10923, 0 }), "from a side where nothing is in the way"), PutActor(machine, state, wall, { 5000, 0, 500 }, true, false);
        }

        void Walking()
        {
            ScriptObject &move = mode(u"Move"), &mesh = *in(*person, u"Mesh"), &tree = make(u"Engine.AnimTree");
            ScriptObject& usual = *machine.DefaultObject(class_of(u"SHGame.CameraModeMove"));
            in(mesh, u"Animations") = &tree;
            const Members group = add(tree, u"AnimGroups");
            group.Get<ScriptName>(u"GroupName") = machine.NameFrom(u"Locomotion"), group.Get<float>(u"SynchPctPosition") = 0.25f;
            vector(usual, u"CameraOffset") = vector(move, u"CameraOffset") = { -100, 0, 0 }, vector(move, u"MaxSpeedCameraOffset") = { -200, 0, 0 }, real(move, u"MaxSpeedFOV") = 80, real(move, u"BobAmplitude") = 2, yes(move, u"bAffectedByPawnSpeed") = true;
            yes(*person, u"bNormalizedMoveVelocity") = true, vector(*person, u"MoveVelocity") = { 2, 0, 0 }, only(move);
            View v = see(0.15f);
            Expect(Near(v.fov, 70) && Near(real(move, u"SpeedRatio"), 0.5f) && Near(vector(move, u"CameraOffset"), { -150, 0, 0 }) && Near(v.turned.roll, 182.0f, 3), "somebody who runs is seen from farther away, and the camera sways");
            v = see();
            Expect(Near(v.fov, 80) && Near(v.at.x, -200, 0.5f), "farthest at full speed");
            yes(move, u"bAffectedByPawnSpeed") = false, vector(*person, u"InputMove") = { 1, 0, 0 }, real(move, u"InputViewAngularSpeed") = 90, real(move, u"MaxMoveYaw") = 10, v = see();
            Expect(Near(v.turned.yaw, 1820.0f, 4) && real(move, u"MoveYawRatio") == 1, "and it looks to where they turn"), vector(*person, u"InputMove") = {};
        }

        void Fights()
        {
            ScriptObject &fight = mode(u"Combat"), &mesh = *in(*person, u"Mesh"), &tree = make(u"OurGameAnim.CustomAnimTree"), &node = make(u"OurGameAnim.AnimStageNode"), &attack = make(u"SHGame.PawnActionAttackStandard");
            in(mesh, u"Animations") = &tree, add(tree, u"Children").Get<ScriptObject*>(u"Anim") = &node, in(node, u"m_ActiveAction") = &attack, vector(attack, u"m_TargetPosition") = { 0, 300, 0 }, the<int32_t>(attack, u"m_Status") = 1;
            ScriptObject& usual = *machine.DefaultObject(class_of(u"SHGame.CameraModeCombat"));
            real(usual, u"TargetRotationInterpTime") = 1, real(usual, u"FocusPointSwitchTime") = 1, real(usual, u"FinishAttackFOVTimeIn") = real(usual, u"FinishAttackFOVTimeOut") = 1;
            yes(fight, u"bEnableAttack") = yes(fight, u"bEnableBlock") = true, real(fight, u"ViewAngle") = 30, real(fight, u"ViewAngleBias") = 10, real(fight, u"CollisionDistanceRatio") = 0.5f, only(fight);
            see();
            Expect(Near(turned(fight, u"AttackRotation"), { 0, 16384, 0 }) && Near(turned(fight, u"TargetRotation"), { 0, 10923, 0 }, 10) && Near(real(fight, u"TargetRotationInterpTime"), 0.3333f, 0.01f) && yes(fight, u"bPrevTickAttackFound") &&
                       Near(turned(fight, u"Rotation"), { 0, 10923, 0 }, 10), "it turns to whom the player attacks, to one side of them");
            ScriptObject& wall = body(u"Engine.Actor", { -25, -43.3f, 50 }, 8, 60);
            see();
            Expect(!Near(turned(fight, u"TargetRotation"), { 0, 10923, 0 }, 100) && real(fight, u"CurrentCollDistRatio") > 0.9f, "to another side if something is in the way there"), PutActor(machine, state, wall, { 5000, 0, 900 }, true, false);
            the<int32_t>(attack, u"m_Status") = 100, in(node, u"m_ActiveAction") = nullptr;
            in(mesh, u"LocomotionStyle") = &make(u"SHGame.LocomotionStyleBlock");
            bool refuses = false;
            try
            {
                see();
            }
            catch (const NotWritten&)
            {
                refuses = true;
            }
            in(mesh, u"LocomotionStyle") = class_of(u"SHGame.LocomotionStyleBlock"), vector(*person, u"BodyDirection") = { -1, 0, 0 }, yes(fight, u"bForceBlockDirection") = true, see();
            Expect(refuses && yes(fight, u"bPrevTickBlockFound") && !yes(fight, u"bPrevTickAttackFound") && Near(turned(fight, u"AttackRotation"), { 0, 32768, 0 }), "or to where they keep something off");
            in(mesh, u"LocomotionStyle") = nullptr, yes(fight, u"bUseFocusPoint") = true, vector(fight, u"FocusPoint") = { 50, 0, 0 }, turned(fight, u"AttackRotation") = turned(fight, u"TargetRotation") = turned(fight, u"Rotation") = {};
            see();
            Expect(real(fight, u"FocusPointSwitchTime") == 0.5f && Near(vector(fight, u"CurrentFocusPoint"), { 50, 0, 0 }), "it looks at a point in front of them");
            in(node, u"m_ActiveState") = &make(u"SHGame.AnimStateMove"), vector(*person, u"Velocity") = { 100, 0, 0 }, see();
            Expect(real(fight, u"FocusPointSwitchTime") == 0, "unless they run"), vector(*person, u"Velocity") = {}, yes(fight, u"bUseFocusPoint") = false;
            yes(fight, u"bEnableFinishAttackFOV") = true, real(fight, u"bFinishAttackOn") = 1, real(fight, u"FinishAttackFOV") = 30, real(fight, u"FinishAttackFOVTimeIn") = real(fight, u"FinishAttackFOVTimeOut") = 1, vector(fight, u"FinishAttackLocation") = { 0, 0, 50 };
            View v = see();
            const float closer = v.fov;
            real(fight, u"bFinishAttackOn") = 0, v = see();
            const bool goes = yes(fight, u"bEnableFinishAttackFOV") && Near(v.fov, 45);
            see();
            Expect(Near(closer, 45) && goes && !yes(fight, u"bEnableFinishAttackFOV"), "the last blow is seen from close by");
        }

        void Paths()
        {
            ScriptObject &curve = mode(u"PathCurve"), &points = mode(u"PathPoints"), &by_target = mode(u"PathTrajectory");
            path(curve, { { 0, { -100, 100, 0 } }, { 1, { 0, 100, 0 } }, { 2, { 100, 100, 0 } }, { 3, { 200, 100, 0 } } });
            real(curve, u"HoldDistance") = 0, real(curve, u"MaxVelocity") = 1000, vector(curve, u"LineLocation") = { -100, 100, 0 }, only(*orbit), show(u"CameraPaths", &curve, 1);
            View v = see();
            Expect(Near(v.at, { 0, 100, 0 }) && Near(v.turned, { 0, -16384, 0 }) && Near(v.fov, 70), "at the place of a path closest to the player");
            PutActor(machine, state, *person, { 180, 0, 0 }, true, false), v = see();
            const bool forwards = Near(v.at, { 180, 100, 0 }) && the<int32_t>(curve, u"LinePointIdx") == 2;
            PutActor(machine, state, *person, { -80, 0, 0 }, true, false), v = see();
            Expect(forwards && Near(v.at, { -80, 100, 0 }) && the<int32_t>(curve, u"LinePointIdx") == 0, "along several points and back");
            real(curve, u"MaxVelocity") = 100, PutActor(machine, state, *person, {}, true, false), v = see();
            Expect(Near(v.at, { -30, 100, 0 }), "not too fast");

            ScriptObject &group = path(points, { { 0, { -100, 100, 0 } }, { 1, { 0, 100, 0 } }, { 2, { 100, 100, 0 } } }), &moments = make(u"Engine.InterpTrackEvent"), &widths = make(u"Engine.InterpTrackFloatProp");
            Steps::Append(machine, group, u"InterpTracks", &moments), Steps::Append(machine, group, u"InterpTracks", &widths);
            the<ScriptName>(widths, u"PropertyName") = machine.NameFrom(u"FOVAngle"), real(points, u"HoldDistance") = 120;
            add(moments, u"EventTrack").Get<float>(u"Time") = 0, add(moments, u"EventTrack").Get<float>(u"Time") = 1, add(moments, u"EventTrack").Get<float>(u"Time") = 2;
            const Members width = Inside(machine, widths, u"FloatTrack");
            ScriptArray& all = width.Get<ScriptArray>(u"Points");
            ResizeArray(width.ElementOf(u"Points"), all, 2);
            for (int32_t i = 0; i < 2; i++)
            {
                const Members key(machine, *width.ElementOf(u"Points").structure, all.data + size_t(i) * width.ElementOf(u"Points").element_size);
                key.Get<float>(u"InVal") = float(i) * 2, key.Get<float>(u"OutVal") = 40 + 40 * float(i);
            }
            PutActor(machine, state, *person, { 50, 0, 0 }, true, false), only(*orbit), show(u"CameraPaths", &points, 1), v = see();
            Expect(the<int32_t>(points, u"LinePointIdx") == 0 && Near(v.at, { -100, 100, 0 }) && Near(v.fov, 40), "at a point of a path that is far enough away");
            PutActor(machine, state, *person, { -50, 0, 0 }, true, false), v = see();
            Expect(the<int32_t>(points, u"LinePointIdx") == 2 && Near(v.at.x, -50) && Near(v.fov, 50), "on the way to another one, and how wide it is there");

            ScriptObject &targets = make(u"Engine.InterpGroup");
            path(by_target, { { 0, { 0, 100, 0 } }, { 2, { 0, 300, 0 } } }), in(*in(by_target, u"CameraPath"), u"CameraTargetInterpGroup") = &targets;
            Steps::Append(machine, targets, u"InterpTracks", &track(u"SHGame.InterpTrackCameraPath", { { 0, { -100, 0, 0 } }, { 2, { 100, 0, 0 } } }));
            PutActor(machine, state, *person, {}, true, false), only(*orbit), show(u"CameraPaths", &by_target, 1), v = see();
            Expect(Near(v.at, { 0, 200, 0 }, 3), "as far along a path as the player along another");
            real(by_target, u"TargetMinDistance") = 100, real(by_target, u"TargetMaxDistance") = 200, real(by_target, u"TargetMinDistanceFOVMultiplier") = 1, real(by_target, u"TargetMaxDistanceFOVMultiplier") = 0.5f, yes(by_target, u"bUseRotationFromAnim") = true, v = see();
            Expect(Near(v.fov, 35, 1) && Near(v.turned, {}), "narrower from far away, and turned as the path says");
            clear(*camera, u"CameraPaths"), show(u"CameraPaths", &by_target, 1, 0, 1), v = see();
            const bool half = count(*camera, u"CameraPaths") == 1 && v.at.x < -20 && v.at.x > -80;
            v = see();
            Expect(half && count(*camera, u"CameraPaths") == 0 && Near(v.at, { -100, 0, 50 }), "until it leaves the path");
        }

        void Level()
        {
            ScriptObject &plain = thing(u"Engine.CameraActor", { 500, 0, 0 }), &own = thing(u"SHGame.SHCameraActor", { 700, 0, 0 });
            real(plain, u"FOVAngle") = 50, real(plain, u"AspectRatio") = 1.5f, Inside(machine, plain, u"CamOverridePostProcess").Get<float>(u"Bloom") = 3, real(own, u"FOVAngle") = 40, only(*orbit), show(u"CameraActors", &plain, 0, 1, 1, true);
            const Members seen = Inside(machine, *camera, u"ViewTarget");
            View v = see();
            Expect(Near(v.at.x, 200) && Near(v.fov, 55) && seen.Get<ScriptObject*>(u"Target") == &plain && seen.Get<float>(u"AspectRatio") == 1.5f && Inside(machine, *camera, u"CamPostProcessSettings").Get<float>(u"Bloom") == 3 &&
                       yes(*camera, u"bCamActorBlendRotSet"), "half way to a camera of the level");
            v = see();
            Expect(Near(v.at.x, 500) && !yes(*camera, u"bCamActorBlendRotSet"), "then only through that");
            constexpr float kKinds[] = { 0.25f, 0.15625f, 0.1464466f, 0.125f, 0.0625f, 0.03125f, 0.015625f, 0.0625f };
            for (uint8_t kind = 0; kind < 8; kind++)
            {
                clear(*camera, u"CameraActors"), show(u"CameraActors", &plain, 0, 1, 4, true);
                const Members one = InList(machine, *camera, u"CameraActors", the<ScriptArray>(*camera, u"CameraActors"), 0);
                one.Get<uint8_t>(u"BlendType") = kind, one.Get<float>(u"BlendExponent") = 2, v = see(1);
                Expect(Near(one.Get<float>(u"Weight"), kKinds[kind], 0.0001f) && one.Get<float>(u"BlendTime2Go") == 3, "each kind of fading to a camera of the level");
                see(2);
                const bool on_its_way = one.Get<float>(u"Weight") < 1;
                see(1);
                Expect(on_its_way && one.Get<float>(u"Weight") == 1, "which all come to their end");
            }
            clear(*camera, u"CameraActors"), show(u"CameraActors", &plain, 1, 0, 0, true), show(u"CameraActors", &own, 0, 1, 0, true), v = see();
            Expect(count(*camera, u"CameraActors") == 1 && Near(v.at.x, 700), "another one hides it");
            ScriptObject& input = *in(*player, u"PlayerInput");
            yes(own, u"bEnableZoom") = true, real(own, u"ZoomSpeedRatio") = 5, real(own, u"MinZoomAngle") = 20, real(own, u"MaxZoomAngle") = 43, real(input, u"RawJoyUp") = 1, v = see();
            Expect(Near(v.fov, 43), "the player may look closer"), yes(own, u"bEnableZoom") = false;
            yes(own, u"bEnableTranslation") = true, the<Vector2>(own, u"MaxTranslation") = { 10, 20 }, real(input, u"RawJoyRight") = 0.5f, v = see();
            Expect(Near(v.at, { 710, 10, 0 }), "or move it"), yes(own, u"bEnableTranslation") = false, vector(own, u"Location") = { 700, 0, 0 };
            yes(own, u"bTracePlayer") = true, turned(own, u"InitRotation").yaw = 32768, real(own, u"AngleLeftLimit") = -10, real(own, u"AngleRightLimit") = 10, PutActor(machine, state, *person, { 0, 700, 0 }, true, false), v = see();
            Expect(Near(v.turned, { 0, 32768 - 1820, 0 }), "it follows the player as far as it can"), yes(own, u"bTracePlayer") = false;
            yes(own, u"bRotationControlledByPlayerCamera") = yes(own, u"bMatineeAnimated") = true, turned(own, u"Rotation") = { 0, 100, 0 }, turned(own, u"LocalRotation") = { 0, 50, 0 }, v = see();
            Expect(v.turned.yaw == 150, "or turns in a film"), PutActor(machine, state, *person, {}, true, false);
            clear(*camera, u"CameraActors"), show(u"CameraActors", &own, 1, 0, 0, true), yes(*camera, u"bViewRotationCut") = false, InList(machine, *camera, u"CameraActors", the<ScriptArray>(*camera, u"CameraActors"), 0).Get<float>(u"HoldTime") = 0.6f, v = see();
            const bool holds = count(*camera, u"CameraActors") == 1;
            v = see();
            Expect(holds && !count(*camera, u"CameraActors") && seen.Get<ScriptObject*>(u"Target") == player && yes(*camera, u"bViewRotationCut") && Near(v.at, { -100, 0, 50 }), "it stays a while, then the player's own view is back");
        }

        // A puzzle that the player looks at from another place, with films that move the camera
        void Puzzles()
        {
            RegisterPuzzles(machine, state);
            ScriptObject &keeper = make(u"SHGame.PuzzleManager"), &screen = make(u"SHGame.GuiScreen_Puzzle"), &op = make(u"SHGame.SeqAct_Puzzle"), &through = thing(u"Engine.CameraActor", { 500, 0, 0 }), &box = thing(u"Engine.Brush", { 300, 0, 0 });
            state.subsystems.push_back(&keeper), in(*person, u"DitherEffect") = &make(u"SHGame.Fades"), in(op, u"Puzzle") = in(op, u"Screen") = &screen;
            uint8_t& now = the<uint8_t>(op, u"PuzzleState");
            constexpr uint32_t kGoOn = 0x82AD65F0;
            enum { kShows = 0, kClosed = 2, kPutAside = 5, kNothing = 4 };
            for (const char16_t* const entry : { u"Show", u"Hide", u"Gain Focus", u"Lose Focus" })
                add(op, u"InputLinks").Get<std::u16string>(u"LinkDesc") = entry;
            std::vector<ScriptObject*> films_there;
            for (int i = 0; i < 3; i++)
                films_there.push_back(in(film(1, { 10, 0, 0 }, { 10, 0, 0 }), u"CamAnim"));
            for (const char16_t* const exit : { u"Visible", u"Gone", u"Closed", u"Succeed" })
                add(op, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = exit;
            for (ScriptObject* const one : films_there)
                for (const char16_t* const exit : { u" Start", u" Stop" })
                    add(op, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = std::u16string(machine.NameOf(one)) + exit;
            for (const auto& [name, start, count] : { std::tuple{ u"", 0, 4 }, std::tuple{ u"Entry Anims", 4, 4 }, std::tuple{ u"Leave Anims", 8, 2 } })
            {
                const Members group = add(op, u"Groups");
                group.Get<std::u16string>(u"m_Name") = name, group.Get<int32_t>(u"m_OLinkFirst") = start, group.Get<int32_t>(u"m_OLinksNum") = count;
            }
            const auto fired = [&](int32_t i) { return std::exchange(InList(machine, op, u"OutputLinks", the<ScriptArray>(op, u"OutputLinks"), i).Get<bool>(u"bHasImpulse"), false); };
            const auto go_on = [&](int32_t input = -1) {
                if (input >= 0)
                    InList(machine, op, u"InputLinks", the<ScriptArray>(op, u"InputLinks"), input).Get<bool>(u"bHasImpulse") = true;
                const bool done = *UpdatePuzzleStep(machine, state, op, kGoOn, 0.1f);
                if (input >= 0)
                    InList(machine, op, u"InputLinks", the<ScriptArray>(op, u"InputLinks"), input).Get<bool>(u"bHasImpulse") = false;
                return done;
            };
            const auto focus = [&](bool has) { yes(screen, u"bIsFocused") = has, machine.Tell(op, u"NotifyFocusChanged", has); };
            const auto observer = [&](const char16_t* n) -> ScriptObject*& { return Inside(machine, op, u"PuzzleObserver").Get<ScriptObject*>(n); };
            const auto leaving = [&]() -> bool& { return Inside(machine, op, u"PuzzleObserver").Get<bool>(u"bDeactivating"); };
            const auto playing = [&]() -> ScriptObject* { return Inside(machine, op, u"AnimData").Get<ScriptObject*>(u"Inst"); };
            only(*orbit), mode(u"Linked"), the<uint8_t>(op, u"RequestedFocus") = kNothing;

            // From where a camera of the level is
            focus(true);
            Expect(!observer(u"CameraActor") && !observer(u"CameraMode"), "a puzzle that is nowhere leaves the camera alone");
            Steps::Append(machine, op, u"Targets", &make(u"SHGame.Fades")), focus(true);
            Expect(!observer(u"CameraActor") && !observer(u"CameraMode"), "so does one of a thing without a place");
            ScriptObject*& target = *reinterpret_cast<ScriptObject**>(the<ScriptArray>(op, u"Targets").data);
            target = &through, focus(true);
            Expect(observer(u"CameraActor") == &through && yes(*person, u"bHidden") && count(*camera, u"CameraActors") == 1, "the player looks through its camera, and does not see themself");
            focus(true);
            Expect(count(*camera, u"CameraActors") == 1, "once");
            now = kClosed, focus(false);
            Expect(leaving() && !yes(*person, u"bHidden"), "they look back when they leave it");
            InList(machine, *camera, u"CameraActors", the<ScriptArray>(*camera, u"CameraActors"), 0).Get<float>(u"Weight") = 0.5f;
            Expect(!go_on() && leaving(), "which takes a while");
            clear(*camera, u"CameraActors"), go_on();
            Expect(!leaving() && !observer(u"CameraActor") && !yes(*camera, u"bCameraStateFrozen"), "then all is as before");

            // From where a thing is
            now = kShows, target = &box, yes(*camera, u"bCameraStateFrozen") = true, focus(true);
            Expect(!observer(u"CameraMode"), "a camera that stands still stays");
            yes(*camera, u"bCameraStateFrozen") = false, focus(true);
            Expect(observer(u"CameraMode") && in(*observer(u"CameraMode"), u"Actor") == &box && yes(*camera, u"bCameraStateFrozen") && yes(*person, u"bHidden") && observer(u"OldCameraModeClass") == in(*orbit, u"Class"), "or it is bound to a thing");
            now = kClosed, focus(false);
            Expect(leaving() && !yes(*person, u"bHidden") && in(*in(*camera, u"ActiveCameraMode"), u"Class") == in(*orbit, u"Class"), "and goes back to how it was");
            real(*in(*camera, u"ActiveCameraMode"), u"Weight") = 0.5f;
            Expect(!go_on() && leaving(), "step by step");
            real(*in(*camera, u"ActiveCameraMode"), u"Weight") = 1, go_on();
            Expect(!leaving() && !observer(u"CameraMode") && !yes(*camera, u"bCameraStateFrozen"), "until it is there");

            // With films
            for (ScriptObject* const one : films_there)
                in(*Steps::At(the<ScriptArray>(*in(*one, u"CameraInterpGroup"), u"InterpTracks"), 0), u"TrackInstClass") = class_of(u"Engine.InterpTrackInstMove");
            const auto film_for = [&](const char16_t* list, ScriptObject* what) { const Members one = add(op, list); one.Get<ScriptObject*>(u"CameraAnim") = what, one.Get<float>(u"Duration") = 1; };
            film_for(u"PuzzleEntryCameraAnims", films_there[0]), film_for(u"PuzzleEntryCameraAnims", nullptr), film_for(u"PuzzleEntryCameraAnims", films_there[1]), film_for(u"PuzzleLeaveCameraAnims", films_there[2]);
            for (int i = 0; i < 3; i++)
                Steps::Append(machine, *camera, u"FreeAnims", &film(1, { 10, 0, 0 }, { 10, 0, 0 }));
            now = kPutAside, target = &through, yes(screen, u"bIsFocused") = true;
            Expect(!go_on(0) && now == kShows && playing() && in(*playing(), u"CamAnim") == films_there[0] && fired(4) && !yes(*playing(), u"bLooping"), "a film moves the camera there");
            go_on();
            Expect(playing() && !fired(5), "it plays");
            yes(*playing(), u"bFinished") = true, go_on();
            Expect(fired(5), "and ends");
            now = kClosed, focus(false);
            Expect(playing() && in(*playing(), u"CamAnim") == films_there[2] && fired(8), "another one goes back");
            focus(false);
            Expect(playing() && fired(9) && fired(8), "from the beginning, if it is asked for again");
        }

        void Shakes()
        {
            ScriptObject &shake = film(2, { 0, 0, 10 }, { 0, 0, 10 }), &pad = make(u"Engine.ForceFeedbackWaveform");
            only(*orbit), add(pad, u"Samples"), in(*camera, u"ShakeForceFeedbackWaveform") = &pad, in(*camera, u"ShakeCameraAnimInst") = &shake, real(*camera, u"ShakeBlendWeight") = real(*camera, u"ShakeBlendTargetWeight") = 1, real(*camera, u"ShakeDuration") = 1;
            real(*camera, u"ShakeMinDistanceScale") = real(*camera, u"ShakeMaxDistanceScale") = real(*camera, u"ShakeMinDistanceRate") = real(*camera, u"ShakeMaxDistanceRate") = 1, the<uint8_t>(*camera, u"ShakeMinLeftAmplitude") = 80;
            yes(shake, u"bLooping") = true;
            View v = see();
            Expect(Near(v.at, { -100, 0, 60 }) && real(*camera, u"ShakeDuration") == 0.5f && InList(machine, pad, u"Samples", the<ScriptArray>(pad, u"Samples"), 0).Get<uint8_t>(u"LeftAmplitude") == 80, "a film shakes the camera, and the pad with it");
            real(*camera, u"ShakeBlendOut") = 1, see();
            Expect(real(*camera, u"ShakeDuration") == 0 && real(*camera, u"ShakeBlendTargetWeight") == 0 && real(*camera, u"ShakeBlendTime2Go") == 1, "it fades");
            see(), v = see();
            Expect(!in(*camera, u"ShakeCameraAnimInst") && count(*camera, u"FreeAnims") == 1 && Near(v.at, { -100, 0, 55 }), "and is over"), clear(*camera, u"FreeAnims");

            ScriptObject& one = film(2, { 10, 0, 0 }, { 10, 0, 0 });
            real(*in(one, u"CamAnim"), u"BaseFOV") = 100, real(one, u"BlendInTime") = 1, yes(one, u"bBlendingIn") = yes(one, u"bAutoReleaseWhenFinished") = true, real(one, u"BlendOutTime") = 0.5f, Steps::Append(machine, *camera, u"ActiveAnims", &one), v = see();
            const bool begins = Near(v.at, { -95, 0, 50 }) && Near(v.fov, 65);
            see(), v = see();
            const bool whole = Near(v.at, { -90, 0, 50 });
            see(), see();
            Expect(begins && whole && !count(*camera, u"ActiveAnims") && count(*camera, u"FreeAnims") == 1, "films of its own come, stay and go");
            for (uint8_t space = 1; space < 3; space++)
            {
                ScriptObject& other = film(2, { 0, 10, 0 }, { 0, 10, 0 });
                turned(*orbit, u"Rotation").yaw = turned(*orbit, u"PrevRotation").yaw = 16384, the<uint8_t>(other, u"PlaySpace") = space, the<Matrix>(other, u"UserPlaySpaceMatrix") = Matrix::FromRotationAndOrigin({ 0, 16384, 0 }, {}), clear(*camera, u"ActiveAnims");
                Steps::Append(machine, *camera, u"ActiveAnims", &other), v = see();
                Expect(Near(v.at, space == 1 ? Vector{ 0, -90, 50 } : Vector{ -10, -100, 50 }), "in the world's directions, or others");
            }
            turned(*orbit, u"Rotation").yaw = turned(*orbit, u"PrevRotation").yaw = 0, clear(*camera, u"ActiveAnims");
            ScriptObject& again = film(2, {}, {});
            yes(again, u"bLooping") = true, real(again, u"PlayRate") = 5, real(again, u"RemainingTime") = 0.5f, real(again, u"BlendOutTime") = 1, UpdateFilm(machine, state, again, 0.5f, false);
            Expect(Near(real(again, u"CurTime"), 0.5f) && real(again, u"RemainingTime") == 0 && yes(again, u"bBlendingOut"), "a film that begins again ends after a time");

            ScriptObject &modifier = make(u"SHGame.SHCameraModifier_CameraShake"), &source = make(u"Engine.CameraShake");
            Steps::Append(machine, *camera, u"ModifierList", &modifier);
            const Members trembles = add(modifier, u"ActiveShakes"), way = Inside(machine, source, u"LocOscillation").Inside(u"X");
            trembles.Get<ScriptObject*>(u"SourceShake") = &source, trembles.Get<float>(u"Scale") = 1, trembles.Get<float>(u"OscillatorTimeRemaining") = 1, trembles.Get<ScriptObject*>(u"AnimInst") = &one, real(one, u"TransientScaleModifier") = 1;
            way.Get<float>(u"Amplitude") = 10, way.Get<float>(u"Frequency") = 3.1415927f, real(modifier, u"AlphaInTime") = 1, yes(one, u"bFinished") = true, v = see();
            Expect(Near(v.at, { -95, 0, 50 }) && real(modifier, u"Alpha") == 0.5f && Near(real(one, u"TransientScaleModifier"), 0.5f), "it trembles");
            see();
            Expect(count(modifier, u"ActiveShakes") == 0 && real(modifier, u"Alpha") == 1, "for a time"), yes(modifier, u"bPendingDisable") = true, real(modifier, u"AlphaOutTime") = 2, see();
            Expect(real(modifier, u"Alpha") == 0.75f, "and less and less");
            const Members slow = add(modifier, u"ActiveShakes");
            slow.Get<ScriptObject*>(u"SourceShake") = &source, slow.Get<float>(u"Scale") = 1, slow.Get<float>(u"OscillatorTimeRemaining") = 4, slow.Get<bool>(u"bBlendingIn") = true, yes(modifier, u"bPendingDisable") = false, real(modifier, u"AlphaInTime") = real(modifier, u"AlphaOutTime") = 0;
            real(source, u"OscillationBlendInTime") = real(source, u"OscillationBlendOutTime") = 2, way.Get<float>(u"Frequency") = 3.1415927f * 2;
            const auto trembles_by = [&](float seconds) { return slow.Get<Vector>(u"LocSinOffset").x = 3.1415927f * (0.5f - 2 * seconds), see(seconds).at.x + 100; }; // always at the end of its way
            const float quarter = trembles_by(0.5f), half = trembles_by(0.5f);
            Expect(Near(quarter, 2.5f, 0.01f) && Near(half, 5, 0.01f) && slow.Get<bool>(u"bBlendingIn") && slow.Get<float>(u"CurrentBlendInTime") == 1, "one that comes bit by bit");
            const float all = trembles_by(1), later = trembles_by(0.5f);
            Expect(Near(all, 10, 0.01f) && Near(later, 7.5f, 0.01f) && !slow.Get<bool>(u"bBlendingIn") && slow.Get<bool>(u"bBlendingOut"), "and goes so");
            Expect(Near(trembles_by(1), 2.5f, 0.01f) && Near(trembles_by(0.5f), 0) && count(modifier, u"ActiveShakes") == 0, "until it is over"), clear(*camera, u"ModifierList");
        }

        void Falls()
        {
            ScriptObject &beam = mode(u"Trajectory"), &death = mode(u"Death"), &log = thing(u"Engine.Actor", {});
            for (int i = 0; i < 3; i++)
                (&vector(beam, u"CameraTranslation"))[i] = { -100, i == 1 ? 20.0f : i == 2 ? -20.0f : 0.0f, 0 }, (&vector(beam, u"CameraTargetLocation"))[i] = { 0, i == 1 ? 20.0f : i == 2 ? -20.0f : 0.0f, 0 },
                (&real(beam, u"CameraRoll"))[i] = i == 1 ? 10.0f : i == 2 ? -10.0f : 0.0f, (&real(beam, u"CameraFOV"))[i] = 60;
            only(beam);
            View v = see();
            Expect(Same(v, { -100, 0, 50 }, {}, 60), "on a beam"), real(beam, u"Balance") = 1, v = see();
            const bool one = Same(v, { -100, 20, 50 }, { 0, 0, 1820 }, 60);
            real(beam, u"Balance") = -0.5f, v = see();
            Expect(one && Near(v.at.y, -10) && Near(v.turned.roll, -910.0f, 4), "it leans with the player's balance");
            in(*person, u"Base") = &log, turned(log, u"Rotation").yaw = 100, see(), turned(log, u"Rotation").yaw = 300, turned(*person, u"Rotation").yaw = 300, see();
            Expect(in(beam, u"Base") == &log && turned(beam, u"BaseRotation").yaw == 300 && turned(beam, u"Rotation").yaw == 300, "and turns with the beam"), in(*person, u"Base") = nullptr, turned(*person, u"Rotation").yaw = 0;
            yes(beam, u"bOnDeath") = true, real(beam, u"TraceTime") = 1;
            const View before = v = see();
            PutActor(machine, state, *person, { 0, 0, -500 }, true, false), v = see();
            Expect(Near(v.at, before.at) && Near(v.turned, before.turned) && real(beam, u"TraceTime") == 0, "once they fall it stays where it is"), PutActor(machine, state, *person, {}, true, false);

            the<int32_t>(*person, u"Health") = 0, in(death, u"Pawn") = person, vector(death, u"BoneLocation") = { 50, 0, 0 }, vector(death, u"CameraLocation") = { -100, 0, 100 }, real(death, u"BoneLocationInterpTime") = 1, real(death, u"ApproachSpeed") = 100, real(death, u"MinDistanceToBone") = 50;
            only(death), v = see();
            Expect(Near(vector(death, u"BoneLocation"), { 25, 0, 0 }) && Near(v.at, { -50, 0, 100 }) && v.turned.pitch < -8000, "somebody dead is seen from closer and closer");
            real(death, u"BoneLocationInterpTime") = 0, real(death, u"RotationSpeed") = 180, v = see();
            Expect(Near(v.at, { 0, -50, 100 }) && Near(v.turned.yaw, 16384.0f, 5), "and from all around");
            only(*orbit), show(u"CameraPaths", orbit, 1);
            const View still = see();
            Expect(Near(still.at, v.at) && count(*camera, u"CameraPaths") == 0, "other views stay as they were");
            the<int32_t>(*person, u"Health") = 100;
        }

        void Refusals()
        {
            const auto refuses = [&]() {
                try
                {
                    see();
                }
                catch (const ScriptError&)
                {
                    return true;
                }
                catch (const NotWritten&)
                {
                    return true;
                }
                return false;
            };
            yes(*camera, u"bDebugCamera") = true;
            const bool flies = refuses();
            yes(*camera, u"bDebugCamera") = false, clear(*camera, u"CameraBlendList"), show(u"CameraBlendList", nullptr, 1);
            Expect(flies && refuses(), "a camera that flies around, and one without a way to look");
        }

        struct Vector2
        {
            float x, y;
        };
    };
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameAnim", Nodes() }, std::pair{ u"SHGame", Game() } })
    {
        auto package = Package::Parse(bytes, error);
        if (!package || !program.Add(name, std::move(*package), error))
        {
            std::printf("FAIL: %s\n", error.c_str());
            return 1;
        }
    }
    for (const auto part : { &Test::Player, &Test::Kinds, &Test::Fading, &Test::Walls, &Test::Own, &Test::Walking, &Test::Fights, &Test::Paths, &Test::Level, &Test::Shakes, &Test::Puzzles, &Test::Falls, &Test::Refusals })
        try
        {
            Test test(program);
            test.in(*test.person, u"Mesh") = &test.make(u"SHGame.SHAnimSkelMeshComponent");
            (test.*part)();
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n", e.what());
            g_failures++;
        }
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}
