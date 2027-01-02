// Particles, from their numbers to whole effects and the pool that hands them out, on small packages made here (no game data). The comparison
// with the original is native/parity/script_test.cpp.

#include "bone_meshes.h"
#include "components.h"
#include "drawn_beams.h"
#include "drawn_copies.h"
#include "drawn_flares.h"
#include "haze.h"
#include "light_shafts.h"
#include "mirrors.h"
#include "drawn_particles.h"
#include "effect_words.h"
#include "particles.h"
#include "sounds.h"
#include "special_ticks.h"
#include "scalar_math.h"
#include "test_words.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <numbers>
#include <set>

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
    bool Same(float a, float b, float within = 0.001f)
    {
        const bool ok = std::fabs(a - b) < within;
        if (!ok)
            std::printf("      %g, not %g\n", double(a), double(b));
        return ok;
    }
    bool Near(const Vector& a, const Vector& b, float within = 0.001f)
    {
        const bool ok = std::fabs(a.x - b.x) < within && std::fabs(a.y - b.y) < within && std::fabs(a.z - b.z) < within;
        if (!ok)
            std::printf("      at %g %g %g, not %g %g %g\n", double(a.x), double(a.y), double(a.z), double(b.x), double(b.y), double(b.z));
        return ok;
    }
    Vector By(const Vector& v, float f) { return { v.x * f, v.y * f, v.z * f }; }
    using Four = std::array<float, 4>;
    bool Near(const Four& a, const Four& b) { return Near(Vector{ a[0], a[1], a[2] }, Vector{ b[0], b[1], b[2] }) && Same(a[3], b[3]); }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual();
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer ObjectArchetype Class name: Name", root);
        words.Structure("Plane", "real: X Y Z W"), words.Structure("Matrix", "Plane: XPlane YPlane ZPlane WPlane"), words.Structure("BoxSphereBounds", "Vector: Origin BoxExtent real: SphereRadius");
        words.Structure("LightingChannelContainer", "flag: bInitialized Static Dynamic CompositeDynamic"), words.Structure("Pointer", "whole: Dummy"), words.Structure("Box", "Vector: Min Max byte: IsValid");
        words.Structure("Quat", "real: X Y Z W"), words.Structure("BoneAtom", "Quat: Rotation Vector: Translation real: Scale");
        words.Structure("RawFloat", "byte: Type Op LookupTableNumElements LookupTableChunkSize real: LookupTableTimeScale LookupTableStartTime reals: LookupTable one: Distribution"), words.structures["RawVector"] = words.structures["RawFloat"];
        words.Structure("Two", "real: X Y"), words.Structure("TwoVectors", "Vector: v1 v2");
        for (const char* of : { "Vector", "Two", "TwoVectors" })
        {
            const std::string name = of, point = "Point" + name, curve = "Curve" + name;
            words.Structure(point.c_str(), "real: InVal " + name + ": OutVal ArriveTangent LeaveTangent byte: InterpMode"), words.Structure(curve.c_str(), "list-" + point + ": Points byte: InterpMethod");
        }
        words.Structure("PointFloat", "real: InVal OutVal ArriveTangent LeaveTangent byte: InterpMode"), words.Structure("CurveFloat", "list-PointFloat: Points byte: InterpMethod");
        words.Structure("Colour", "byte: B G R A"), words.Structure("Burst", "whole: Count CountLow real: Time"), words.Structure("Setting", "flag: bLit");
        words.Structure("Told", "name: Name byte: ParamType real: Scalar Vector: Vector Colour: Color one: Actor Material");
        words.Structure("Given", "name: ParamName flag: bUseEmitterTime bSpawnTimeOnly byte: ValueMethod flag: bScaleVelocityByParamValue RawFloat: ParamValue"), words.Structure("Options", "flag: bProcessDuringSpawn bProcessDuringUpdate bUseEmitterTime");
        words.Structure("View", "Vector: Location"), words.Structure("Cache", "View: POV"), words.Structure("Follower", "one: PSC Base Vector: RelativeLocation Rotator: RelativeRotation flag: bInheritBaseScale");

        // Numbers
        cls("DistributionFloatConstant", root, "real: Constant"), cls("DistributionFloatUniform", root, "real: Min Max"), cls("DistributionFloatConstantCurve", root, "CurveFloat: ConstantCurve"), cls("DistributionFloatUniformCurve", root, "CurveTwo: ConstantCurve");
        cls("DistributionFloatParticleParameter", root, "real: Constant name: ParameterName real: MinInput MaxInput MinOutput MaxOutput byte: ParamMode"), cls("DistributionOther", root, "");
        cls("DistributionVectorConstant", root, "Vector: Constant byte: LockedAxes"), cls("DistributionVectorUniform", root, "Vector: Max Min flag: bUseExtremes byte: LockedAxes trio: MirrorFlags"), cls("DistributionVectorConstantCurve", root, "CurveVector: ConstantCurve byte: LockedAxes");
        cls("DistributionVectorUniformCurve", root, "CurveTwoVectors: ConstantCurve flag: bUseExtremes byte: LockedAxes trio: MirrorFlags"), cls("DistributionVectorParticleParameter", root, "Vector: Constant name: ParameterName Vector: MinInput MaxInput MinOutput MaxOutput trio: ParamModes");

        // Things in the world
        const int32_t actor = cls("Actor", root, "Vector: Velocity Location DrawScale3D PrePivot Rotator: Rotation real: DrawScale CustomTimeDilation one: Base BaseSkelComponent things: Components AllComponents Attached Touching "
                                                 "flag: bDeleteMe bStatic bTickIsDisabled bMovable bHidden bCollideActors bShadowParented bForceOctreeSNFilter bComponentOutsideWorld byte: TickGroup Physics");
        { const int32_t brush = cls("Brush", actor, ""); cls("Volume", brush, ""), cls("BrushShape", brush, ""); }
        cls("WorldInfo", actor, "real: TimeSeconds one: ControllerList MyEmitterPool byte: NetMode flag: bBegunPlay"), cls("Player", root, ""), cls("LocalPlayer", root, "one: Actor"), cls("GameEngine", root, "things: GamePlayers whole: MaxParticleResize MaxParticleVertexMemory MaxParticleSubUVCount MaxParticleSpriteCount real: MaxTrackedOcclusionIncrement TrackedOcclusionStepSize");
        cls("PlayerController", cls("Controller", actor, "one: NextController Pawn"), "one: Player PlayerCamera"), cls("Camera", actor, "Cache: LastFrameCameraCache");
        const int32_t emitter = With(m, build, words, "Emitter", actor, "one: ParticleSystemComponent LightEnvironment flag: bDestroyOnSystemFinish bPostUpdateTickGroup bCurrentlyActive", { Task{ "SetTemplate", "one: NewTemplate flag: bDestroyOnFinish", "" }, Task{ "ForceNetRelevant", "", "", false } });
        words.Structure("Pair", "whole: A B");
        cls("EmitterSound", emitter, "one: Sound flag: bEmitterSoundON bRestartParticle bSoundPlaying real: LoopInterval CurrentTime byte: LoopType");
        const int32_t component = cls("ActorComponent", root, "one: Owner whole: Scene flag: bAttached bNeedsReattach bNeedsUpdateTransform byte: TickGroup");
        const int32_t shape = cls("PrimitiveComponent", component, "one: FogVolumeComponent LightEnvironment PreviousLightEnvironment ShadowParent BodyInstance Matrix: LocalToWorld CachedParentToWorld BoxSphereBounds: Bounds Vector: Translation Scale3D Rotator: Rotation "
                                                                  "LightingChannelContainer: LightingChannels real: Scale BoundsScale LocalToWorldDeterminant CachedMaxDrawDistance MaxDrawDistance LastRenderTime things: DecalList DecalsToReattach byte: DetailMode "
                                                                  "flag: HiddenGame CollideActors BlockActors BlockRigidBody AbsoluteTranslation AbsoluteRotation AbsoluteScale bAcceptsLights bUsePrecomputedShadows bDontForceEnableDynamicChannel bHasExplicitShadowParent CastShadow "
                                                                  "bCastDynamicShadow bWasSNFiltered bIgnoreOwnerHidden bCastHiddenShadow Pointer: SceneInfo");
        cls("AudioComponent", component, "one: SoundCue CueFirstNode LastOwner CurrentNotifyBufferFinishedHook things: WaveInstances SoundNodeData InstanceParameters delegate: __OnAudioFinished__Delegate Pair: LastUpdateTime "
                                         "real: PlaybackTime FadeInStartTime FadeInStopTime FadeInTargetVolume FadeOutStartTime FadeOutStopTime FadeOutTargetVolume AdjustVolumeStartTime AdjustVolumeStopTime AdjustVolumeTargetVolume CurrAdjustVolumeTargetVolume "
                                         "SourceInteriorVolume SourceInteriorLPF CurrentInteriorVolume CurrentInteriorLPF LastOcclusionCheckTime OcclusionCheckInterval flag: bWasPlaying bFinished bWasOccluded bIsUISound bAutoDestroy");
        const int32_t light = cls("LightEnvironmentComponent", component, "flag: bEnabled things: AffectedComponents");
        cls("ParticleLightEnvironmentComponent", cls("DynamicLightEnvironmentComponent", light, ""), "whole: ReferenceCount flag: bAllowDLESharing");
        words.Structure("Attachment", "one: Component name: BoneName Vector: RelativeLocation RelativeScale Rotator: RelativeRotation");
        cls("SkeletalMesh", root, "things: Sockets"), cls("SkeletalMeshSocket", root, "name: SocketName BoneName Vector: RelativeLocation RelativeScale Rotator: RelativeRotation");
        cls("SkeletalMeshComponent", shape, "one: SkeletalMesh ParentAnimComponent AttachedToSkelComponent list-Attachment: Attachments list-BoneAtom: SpaceBases wholes: ParentBoneMap flag: bOverrideAttachmentOwnerVisibility bForceUpdateAttachmentsInTick");

        // The glow of a lamp
        words.Structure("Linear", "real: R G B A"), words.Structure("FlareNumbers", "things: ElementMaterials");
        words.Structure("FlarePart", "real: RayDistance flag: bIsEnabled bUseSourceDistance bNormalizeRadialDistance bModulateColorBySource Vector: Size things: LFMaterials RawFloat: LFMaterialIndex Scaling RawVector: AxisScaling RawFloat: Rotation "
                                     "RawVector: Color RawFloat: Alpha RawVector: Offset DistMap_Scale DistMap_Color RawFloat: DistMap_Alpha");
        cls("LensFlare", root, "FlarePart: SourceElement byte: SourceDPG ReflectionsDPG list-FlarePart: Reflections RawFloat: ScreenPercentageMap");
        cls("LensFlareComponent", shape, "one: Template flag: bIsActive real: OuterCone InnerCone ConeFudgeFactor Radius Linear: SourceColor list-FlareNumbers: Materials");

        // Many copies of one mesh
        words.Structure("CopyOfMesh", "Vector: Location XAxis YAxis ZAxis Scale CustomShaderParameter real: DistanceFactorSquared flag: bUseInstancedMeshAsBillboard bUseZRotationOnly");
        cls("FoliageComponent", shape, "list-CopyOfMesh: LitInstances real: MaxDrawRadius MinTransitionRadius SwayScale Vector: MaxScale");

        // Fog that fills a shape
        words.Structure("Flat", "real: X Y Z W");
        cls("SceneCaptureReflectComponent", component, "one: Owner byte: ViewMode real: FrameRate MaxUpdateDist flag: bEnableFog bEnablePostProcess bSkipUpdateIfOwnerOccluded");
        cls("SceneCapture2DComponent", component, "Matrix: ViewMatrix ProjMatrix"), cls("Mirror", actor, "real: LastRenderTime");
        const int32_t lamp = cls("LightComponent", component, "Matrix: WorldToLight LightToWorld flag: bRenderLightShafts Colour: BloomTint real: OcclusionDepthRange BloomScale BloomThreshold BloomScreenBlendThreshold RadialBlurPercent OcclusionMaskDarkness");
        cls("SkyLightComponent", lamp, ""), cls("SphericalHarmonicLightComponent", lamp, ""), cls("DirectionalLightComponent", lamp, "real: TraceDistance"), cls("PointLightComponent", lamp, "real: Radius");
        const int32_t haze = cls("FogVolumeDensityComponent", component, "real: StartDistance");
        cls("FogVolumeConstantDensityComponent", haze, "real: Density"), cls("FogVolumeLinearHalfspaceDensityComponent", haze, "real: PlaneDistanceFactor Flat: HalfspacePlane");
        cls("FogVolumeSphericalDensityComponent", haze, "real: MaxDensity Vector: SphereCenter real: SphereRadius"), cls("FogVolumeConeDensityComponent", haze, "");

        // Effects
        const std::string from = "name: ParameterName", number = from + " real: Value", three = from + " Vector: Value", colour = from + " Colour: Value", one = from + " one: Value", yes = "flag: ReturnValue";
        With(m, build, words, "ParticleSystemComponent", shape,
            kEffectVariables,
            { Task{ "ActivateSystem", "flag: bFlagAsJustAttached", "" }, Task{ "DeactivateSystem", "", "" }, Task{ "SetTemplate", "one: NewTemplate", "" }, Task{ "SetActive", "flag: bNowActive", "" }, Task{ "ResetToDefaults", "", "" }, Task{ "KillParticlesForced", "", "" },
              Task{ "KillParticlesInEmitter", "name: InEmitterName", "" }, Task{ "SetSkipUpdateDynamicDataDuringTick", "flag: b", "" }, Task{ "GetSkipUpdateDynamicDataDuringTick", "", yes }, Task{ "SetKillOnDeactivate", "whole: EmitterIndex flag: bKill", "" },
              Task{ "SetKillOnCompleted", "whole: EmitterIndex flag: bKill", "" }, Task{ "RewindEmitterInstance", "whole: EmitterIndex", "" }, Task{ "RewindEmitterInstances", "", "" }, Task{ "SetStopSpawning", "whole: InEmitterIndex flag: bInStopSpawning", "" },
              Task{ "DetermineLODLevelForLocation", "Vector: EffectLocation", "whole: ReturnValue" }, Task{ "SetLODLevel", "whole: InLODLevel", "" }, Task{ "SetEditorLODLevel", "whole: InLODLevel", "" }, Task{ "GetLODLevel", "", "whole: ReturnValue" }, Task{ "GetEditorLODLevel", "", "whole: ReturnValue" },
              Task{ "SetFloatParameter", number, "" }, Task{ "SetVectorParameter", three, "" }, Task{ "SetColorParameter", colour, "" }, Task{ "SetActorParameter", one, "" }, Task{ "SetMaterialParameter", one, "" }, Task{ "GetFloatParameter", number, yes }, Task{ "GetVectorParameter", three, yes },
              Task{ "GetColorParameter", colour, yes }, Task{ "GetActorParameter", one, yes }, Task{ "GetMaterialParameter", one, yes }, Task{ "ClearParameter", "name: ParameterName byte: ParameterType", "" }, Task{ "SetBeamType", "whole: EmitterIndex NewMethod", "" }, Task{ "SetBeamTessellationFactor", "whole: EmitterIndex real: NewFactor", "" },
              Task{ "SetBeamDistance", "whole: EmitterIndex real: Distance", "" }, Task{ "SetBeamEndPoint", "whole: EmitterIndex Vector: NewEndPoint", "" }, Task{ "SetBeamSourcePoint", "whole: EmitterIndex Vector: NewSourcePoint whole: SourceIndex", "" },
              Task{ "SetBeamSourceTangent", "whole: EmitterIndex Vector: NewTangentPoint whole: SourceIndex", "" }, Task{ "SetBeamSourceStrength", "whole: EmitterIndex real: NewSourceStrength whole: SourceIndex", "" },
              Task{ "SetBeamTargetPoint", "whole: EmitterIndex Vector: NewTargetPoint whole: TargetIndex", "" }, Task{ "SetBeamTargetTangent", "whole: EmitterIndex Vector: NewTangentPoint whole: TargetIndex", "" },
              Task{ "SetBeamTargetStrength", "whole: EmitterIndex real: NewTargetStrength whole: TargetIndex", "" } });
        cls("ParticleSystem", root, kSystemVariables);
        cls("ParticleSpriteEmitter", cls("ParticleEmitter", root, "name: EmitterName things: LODLevels whole: InitialAllocationCount"), "");
        cls("ParticleLODLevel", root, "whole: Level PeakActiveParticles flag: bEnabled one: RequiredModule SpawnModule TypeDataModule EventGenerator things: Modules SpawnModules UpdateModules OrbitModules SpawningModules EventReceiverModules");
        const int32_t rule = cls("ParticleModule", root, "flag: bEnabled bSpawnModule bUpdateModule bFinalUpdateModule");
        const auto kind = [&](const char* name, const std::string& members) { cls(("ParticleModule" + std::string(name)).c_str(), rule, members); };
        kind("Required", "one: Material byte: ScreenAlignment InterpolationMethod SortMode flag: bUseLocalSpace bKillOnDeactivate bKillOnCompleted bUseLegacyEmitterTime bDelayFirstLoopOnly bDurationRecalcEachLoop bEmitterDelayUseRange bEmitterDurationUseRange bDirectUV bScaleUV bUseMaxDrawCount byte: EmitterNormalsMode Vector: NormalsSphereCenter NormalsCylinderDirection "
                         "whole: MaxDrawCount EmitterLoops RandomImageChanges SubImages_Horizontal SubImages_Vertical real: EmitterDelay EmitterDelayLow EmitterDuration EmitterDurationLow RandomImageTime");
        kind("Spawn", "RawFloat: Rate RateScale list-Burst: BurstList"), kind("Acceleration", "RawVector: Acceleration flag: bApplyOwnerScale bAlwaysInWorldSpace"), kind("AccelerationOverLifetime", "RawVector: AccelOverLife flag: bAlwaysInWorldSpace");
        kind("AttractorPoint", "RawVector: Position RawFloat: Range Strength flag: StrengthByDistance bAffectBaseVelocity bUseWorldSpacePosition"), kind("Color", "RawVector: StartColor RawFloat: StartAlpha"), kind("ColorByParameter", "name: ColorParam Colour: DefaultColor");
        kind("ColorOverLife", "RawVector: ColorOverLife RawFloat: AlphaOverLife"), kind("ColorScaleOverLife", "RawVector: ColorScaleOverLife RawFloat: AlphaScaleOverLife flag: bEmitterTime"), kind("KillBox", "RawVector: LowerLeftCorner UpperRightCorner flag: bAbsolute bKillInside");
        kind("Lifetime", "RawFloat: Lifetime"), kind("Location", "RawVector: StartLocation"), kind("LocationEmitter", "name: EmitterName byte: SelectionMethod flag: InheritSourceVelocity bInheritSourceRotation real: InheritSourceVelocityScale InheritSourceRotationScale");
        const std::string solid = "flag: Positive_X Positive_Y Positive_Z Negative_X Negative_Y Negative_Z SurfaceOnly Velocity RawFloat: VelocityScale StartRadius RawVector: StartLocation";
        kind("LocationPrimitiveSphere", solid), kind("LocationPrimitiveCylinder", solid + " flag: RadialVelocity RawFloat: StartHeight byte: HeightAxis"), kind("MeshMaterial", "things: MeshMaterials"), kind("MeshRotation", "RawVector: StartRotation flag: bInheritParent");
        kind("MeshRotationRate", "RawVector: StartRotationRate"), kind("MeshRotationRateMultiplyLife", "RawVector: LifeMultiplier"), kind("Orbit", "byte: ChainMode RawVector: OffsetAmount RotationAmount RotationRateAmount Options: OffsetOptions RotationOptions RotationRateOptions");
        kind("OrientationAxisLock", "byte: LockAxisFlags"), kind("ParameterDynamic", "list-Given: DynamicParams"), kind("Rotation", "RawFloat: StartRotation"), kind("RotationRate", "RawFloat: StartRotationRate"), kind("Size", "RawVector: StartSize");
        kind("SizeMultiplyLife", "RawVector: LifeMultiplier flag: MultiplyX MultiplyY MultiplyZ"), kind("SizeScaleByTime", "RawVector: SizeScaleByTime flag: bEnableX bEnableY bEnableZ"), kind("SubUV", "RawFloat: SubImageIndex");
        kind("SubUVMovie", "RawFloat: SubImageIndex FrameRate whole: StartingFrame flag: bUseEmitterTime"), kind("TypeDataMesh", "one: Mesh flag: bAllowMotionBlur bOverrideMaterial bCameraFacing byte: MeshAlignment AxisLockOption real: Pitch Roll Yaw"), kind("TypeDataAnimTrail", ""), kind("TypeDataBeam2", "byte: BeamMethod TaperMethod whole: TextureTile MaxBeamCount InterpolationPoints Sheets UpVectorStepSize real: Speed TextureTileDistance flag: bAlwaysOn RenderGeometry RawFloat: Distance TaperFactor TaperScale");
        kind("BeamSource", "byte: SourceMethod SourceTangentMethod name: SourceName flag: bSourceAbsolute bLockSource bLockSourceTangent bLockSourceStength RawVector: Source SourceTangent RawFloat: SourceStrength");
        kind("TypeDataTrail2", "whole: TessellationFactor Sheets MaxTrailCount MaxParticleInTrailCount real: TessellationStrength flag: bClipSourceSegement bClearTangents");
        kind("TypeDataRibbon", "whole: SheetsPerTrail MaxTrailCount MaxParticleInTrailCount flag: bDeadTrailsOnDeactivate bEnablePreviousTangentRecalculation bTangentRecalculationEveryFrame bRenderGeometry byte: RenderAxis real: TilingDistance DistanceTessellationStepSize TangentTessellationScalar");
        kind("TrailSource", "byte: SourceMethod SelectionMethod name: SourceName whole: SourceOffsetCount list-Vector: SourceOffsetDefaults");
        kind("SpawnPerUnit", "");
        kind("BeamTarget", "byte: TargetMethod TargetTangentMethod name: TargetName flag: bTargetAbsolute bLockTarget bLockTargetTangent bLockTargetStength RawVector: Target TargetTangent RawFloat: TargetStrength real: LockRadius");
        kind("BeamNoise", "flag: bLowFreq_Enabled bSmooth bApplyNoiseScale whole: Frequency Frequency_LowRange NoiseTessellation flag: bTargetNoise RawVector: NoiseRange NoiseSpeed RawFloat: NoiseScale NoiseRangeScale NoiseTangentStrength real: NoiseLockTime FrequencyDistance NoiseLockRadius NoiseTension");
        words.Structure("BeamOptions", "flag: bModify bScale bLockCaseFix");
        kind("BeamModifier", "byte: ModifierType BeamOptions: PositionOptions TangentOptions StrengthOptions RawVector: Position Tangent RawFloat: Strength flag: bAbsoluteTangent");
        kind("Velocity", "RawVector: StartVelocity RawFloat: StartVelocityRadial flag: bInWorldSpace bApplyOwnerScale");
        kind("VelocityInheritParent", "RawVector: Scale"), kind("VelocityOverLifetime", "RawVector: VelOverLife flag: Absolute bInWorldSpace bApplyOwnerScale"), kind("Unheard", "");
        With(m, build, words, "EmitterPool", actor, kPoolVariables,
            { Task{ "GetPooledComponent", "one: EmitterTemplate flag: bAutoActivate", "one: ReturnValue" }, Task{ "ReturnToPool", "one: PSC", "" }, Task{ "ClearPoolComponents", "", "" }, Task{ "OnParticleSystemFinished", "part: PSC", "" } });
        return m.Finish();
    }
    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        Words words{ t, {} };
        words.structures["Vector"] = m.Import("Engine", "Vector"), words.structures["Rotator"] = m.Import("Engine", "Rotator");
        const std::string where = "one: EmitterTemplate Vector: SpawnLocation Rotator: SpawnRotation";
        With(m, build, words, "SHEmitterPool", m.Import("Engine", "EmitterPool"), kTitlePoolVariables,
            { Task{ "SpawnEffect", where, "one: ReturnValue" }, Task{ "SpawnAttachedEffect", where + " one: AttachToActor flag: bRelative", "one: ReturnValue" }, Task{ "SpawnAttachedEffectExt", where + " one: Mesh name: BoneName flag: bSocket", "one: ReturnValue" } });
        return m.Finish();
    }

    // A world with an engine, and short ways to make effects in it
    struct Stage
    {
        ScriptProgram& program;
        ObjectWorld world{ program };
        ScriptMachine machine{ program, world };
        EngineState state;
        int made = 0;
        ScriptObject *info = nullptr, *cart = nullptr, *pattern = nullptr;

        ScriptName name(const char16_t* n) { return *n ? ScriptName{ world.Names().Index(n), 0 } : ScriptName{}; }
        ScriptObject*& in(ScriptObject& o, const char16_t* n) { return Field<ScriptObject*>(machine, o, n); }
        bool& yes(ScriptObject& o, const char16_t* n) { return Field<bool>(machine, o, n); }
        int32_t& whole(ScriptObject& o, const char16_t* n) { return Field<int32_t>(machine, o, n); }
        float& real(ScriptObject& o, const char16_t* n) { return Field<float>(machine, o, n); }
        uint8_t& byte(ScriptObject& o, const char16_t* n) { return Field<uint8_t>(machine, o, n); }
        Vector& at(ScriptObject& o, const char16_t* n) { return Field<Vector>(machine, o, n); }
        Rotator& turn(ScriptObject& o, const char16_t* n) { return Field<Rotator>(machine, o, n); }
        ScriptName& named(ScriptObject& o, const char16_t* n) { return Field<ScriptName>(machine, o, n); }
        ScriptArray& list(ScriptObject& o, const char16_t* n) { return Field<ScriptArray>(machine, o, n); }
        ScriptObject* of(ScriptObject& o, const char16_t* n, int32_t i) { return ObjectIn(machine, o, n, i); }
        template <typename T> void put(ScriptObject& o, const char16_t* n, T what)
        {
            ScriptArray& a = list(o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            reinterpret_cast<T*>(a.data)[a.count - 1] = what;
        }
        void put(ScriptObject& o, const char16_t* n, ScriptObject& what) { put(o, n, &what); }
        Members more(ScriptObject& o, const char16_t* n)
        {
            InsertInArray(ElementOf(machine, o, n), list(o, n), list(o, n).count, 1);
            return InList(machine, o, n, list(o, n), list(o, n).count - 1);
        }
        ScriptObject& make(const std::u16string& cls, ScriptObject* outer = nullptr)
        {
            const std::string number = std::to_string(made++);
            ScriptObject& o = *world.Create(program.Find(cls.find(u'.') == cls.npos ? u"Engine." + cls : cls), u"thing" + std::u16string(number.begin(), number.end()));
            in(o, u"Outer") = outer;
            return o;
        }
        ScriptObject& actor(const char16_t* cls = u"Actor", const Vector& where = {})
        {
            ScriptObject& o = make(cls);
            at(o, u"DrawScale3D") = { 1, 1, 1 }, real(o, u"DrawScale") = real(o, u"CustomTimeDilation") = 1, at(o, u"Location") = where, yes(o, u"bMovable") = true;
            return o;
        }
        ScriptObject& component(const char16_t* cls = u"ParticleSystemComponent")
        {
            ScriptObject& c = make(cls);
            at(c, u"Scale3D") = { 1, 1, 1 }, real(c, u"Scale") = real(c, u"BoundsScale") = 1;
            if (std::u16string_view(cls) == u"ParticleSystemComponent")
                real(c, u"CustomTimeDilation") = 1, real(c, u"MaxTimeBeforeForceUpdateTransform") = 5, yes(c, u"bAutoActivate") = true, in(c, u"LightEnvironmentClass") = world.Refer(program.Find(u"Engine.ParticleLightEnvironmentComponent"), u"Engine.ParticleLightEnvironmentComponent");
            return c;
        }

        // Numbers that rules use: always the same, or as many times the first one as the time is
        Members raw(ScriptObject& o, const char16_t* n) { return Inside(machine, o, n); }
        ScriptObject& from(ScriptObject& o, const char16_t* n, const char16_t* cls) { return *(raw(o, n).Get<ScriptObject*>(u"Distribution") = &make(std::u16string(u"Distribution") + cls)); }
        void fixed(ScriptObject& o, const char16_t* n, float v) { real(from(o, n, u"FloatConstant"), u"Constant") = v; }
        void fixed(ScriptObject& o, const char16_t* n, const Vector& v) { at(from(o, n, u"VectorConstant"), u"Constant") = v; }
        template <typename T> void points(ScriptObject& d, const std::vector<std::pair<float, T>>& all, uint8_t mode = 0)
        {
            const Members curve = raw(d, u"ConstantCurve");
            const ObjectVariable& v = *curve.Type().by_name.at(name(u"Points"));
            ScriptArray& a = *reinterpret_cast<ScriptArray*>(curve.Data() + v.offset);
            for (const auto& [time, value] : all)
            {
                InsertInArray(*v.element, a, a.count, 1);
                const Members p(machine, *v.element->structure, a.data + size_t(a.count - 1) * v.element->element_size);
                p.Get<float>(u"InVal") = time, p.Get<uint8_t>(u"InterpMode") = mode;
                std::memcpy(p.Data() + p.Type().by_name.at(name(u"OutVal"))->offset, &value, sizeof(T));
            }
        }
        void timed(ScriptObject& o, const char16_t* n, float v) { points<float>(from(o, n, u"FloatConstantCurve"), { { 0.0f, 0.0f }, { 100.0f, v * 100.0f } }); }
        void timed(ScriptObject& o, const char16_t* n, const Vector& v) { points<Vector>(from(o, n, u"VectorConstantCurve"), { { 0.0f, Vector{} }, { 100.0f, By(v, 100) } }); }

        template <typename F> std::string stopped(const F& what) // why something is refused; "" if it is not
        {
            try
            {
                what();
            }
            catch (const NotWritten& e)
            {
                return std::string("not written: ") + e.what();
            }
            catch (const ScriptError& e)
            {
                return std::string("wrong: ") + e.what();
            }
            return {};
        }
        template <typename F> bool refused(const F& what) { return stopped(what).starts_with("not written"); }
        template <typename F> bool wrong(const F& what) { return stopped(what).starts_with("wrong"); }

        // A rule of an emitter that is switched on
        ScriptObject& rule(const char16_t* kind)
        {
            ScriptObject& r = make(std::u16string(u"ParticleModule") + kind);
            yes(r, u"bEnabled") = yes(r, u"bUpdateModule") = yes(r, u"bSpawnModule") = true;
            return r;
        }
        // A level of detail with some rules, and an emitter with some levels
        ScriptObject& detail(const std::vector<ScriptObject*>& rules = {}, float rate = 0)
        {
            ScriptObject &d = make(u"ParticleLODLevel"), &spawn = rule(u"Spawn");
            yes(d, u"bEnabled") = true, in(d, u"RequiredModule") = &rule(u"Required"), in(d, u"SpawnModule") = &spawn;
            fixed(spawn, u"Rate", rate), fixed(spawn, u"RateScale", 1.0f);
            for (ScriptObject* r : rules)
            {
                for (const char16_t* where : { u"Modules", u"SpawnModules", u"UpdateModules" })
                    put(d, where, *r);
                if (r->type->id == program.Find(u"Engine.ParticleModuleOrbit"))
                    put(d, u"OrbitModules", *r);
            }
            return d;
        }
        ScriptObject& needs(ScriptObject& rules, int32_t level = 0) { return *in(*of(rules, u"LODLevels", level), u"RequiredModule"); }
        ScriptObject& spawns(ScriptObject& rules, int32_t level = 0) { return *in(*of(rules, u"LODLevels", level), u"SpawnModule"); }
        ScriptObject& emitter(const std::vector<ScriptObject*>& details, const char16_t* called = u"")
        {
            ScriptObject& e = make(u"ParticleSpriteEmitter");
            named(e, u"EmitterName") = name(called);
            for (size_t i = 0; i < details.size(); i++)
                put(e, u"LODLevels", *details[i]), whole(*details[i], u"Level") = int32_t(i);
            return e;
        }
        ScriptObject& system(const std::vector<ScriptObject*>& emitters)
        {
            ScriptObject& s = make(u"ParticleSystem");
            for (ScriptObject* e : emitters)
                put(s, u"Emitters", *e);
            return s;
        }
        // What throws out particles that live for `life`
        ScriptObject& usual(float rate, float life, const Vector& velocity = {}, float size = 0)
        {
            ScriptObject &lives = rule(u"Lifetime"), &flies = rule(u"Velocity"), &is = rule(u"Size");
            fixed(lives, u"Lifetime", life), fixed(flies, u"StartVelocity", velocity), fixed(flies, u"StartVelocityRadial", 0.0f), fixed(is, u"StartSize", Vector{ size, size, size });
            return emitter({ &detail({ &lives, &flies, &is }, rate) });
        }
        void burst(ScriptObject& rules, float time, int32_t count, int32_t low = -1, int32_t level = 0)
        {
            const Members b = more(spawns(rules, level), u"BurstList");
            b.Get<float>(u"Time") = time, b.Get<int32_t>(u"Count") = count, b.Get<int32_t>(u"CountLow") = low;
        }

        // An emitter by itself, of an effect that is nowhere in particular
        Emitter begun(ScriptObject& rules, ScriptObject& effect)
        {
            Emitter e;
            MakeEmitter(machine, state, e, rules, effect);
            e.detail = of(rules, u"LODLevels", 0);
            BeginEmitter(machine, state, e);
            return e;
        }
        Particle particle(const Emitter& e)
        {
            Particle p;
            p.orbits.resize(e.orbits), p.pushes.resize(e.pushes), p.clocks.resize(e.clocks), p.movies.resize(e.movies);
            return p;
        }

        explicit Stage(ScriptProgram& p) : program(p)
        {
            RegisterParticles(machine, state);
            info = &actor(u"WorldInfo"), cart = &actor(u"Actor", { 100, 0, 0 });
            state.levels.push_back({ nullptr, { info, cart } });
            state.playing = true, state.scene = 1, state.engine = &make(u"GameEngine"), real(*info, u"TimeSeconds") = 50;
            state.light_seed = 77;
        }

        // Calls one of the engine's own functions with values for its parameters; gives them back.
        struct Answer
        {
            alignas(16) std::byte block[128] = {}, result[16] = {};
            const ScriptFunction* f = nullptr;
            template <typename T> T Get() const { T v; return std::memcpy(&v, result, sizeof(T)), v; }
            template <typename T> T Given(size_t i) const { T v; return std::memcpy(&v, block + f->parameters[i]->offset, sizeof(T)), v; }
        };
        template <typename... T> Answer call(ScriptObject& o, const char16_t* function, const T&... values)
        {
            Answer a;
            a.f = machine.FindFunction(o, name(function));
            size_t i = 0;
            (std::memcpy(a.block + a.f->parameters[i++]->offset, &values, sizeof(T)), ...);
            machine.Call(o, *a.f, a.block, a.f->result ? a.result : nullptr);
            return a;
        }
    };

    void Numbers(Stage& s)
    {
        ScriptObject &r = s.rule(u"Velocity"), &effect = s.component();
        const auto number = [&](float time = 0) { return NumberAt(s.machine, s.state, s.raw(r, u"StartVelocityRadial"), time, &effect); };
        const auto vector = [&](float time = 0) { return VectorAt(s.machine, s.state, s.raw(r, u"StartVelocity"), time, &effect); };
        const auto of_number = [&](const char16_t* cls) -> ScriptObject& { return s.from(r, u"StartVelocityRadial", cls); };
        const auto of_vector = [&](const char16_t* cls) -> ScriptObject& { return s.from(r, u"StartVelocity", cls); };
        uint32_t seed = s.state.light_seed;
        const auto draw = [&] { return NextFraction(seed); };
        const auto begin = [&] { seed = s.state.light_seed; };

        s.fixed(r, u"StartVelocityRadial", 7.0f);
        Expect(number() == 7, "a number that never changes");
        ScriptObject& between = of_number(u"FloatUniform");
        s.real(between, u"Min") = 10, s.real(between, u"Max") = 30;
        begin();
        const float first = 30 - 20 * draw(), second = 30 - 20 * draw();
        Expect(Same(number(), first) && Same(number(), second) && first != second, "a random one between two");
        s.points<float>(of_number(u"FloatConstantCurve"), { { 1, 10 }, { 3, 20 } });
        Expect(number(0) == 10 && Same(number(1.5f), 12.5f) && number(4) == 20, "one along a curve");
        s.points<std::array<float, 2>>(of_number(u"FloatUniformCurve"), { { 0, { 0, 10 } }, { 1, { 10, 40 } } });
        begin();
        const float part = draw();
        Expect(Same(number(0.5f), 5 + 20 * part), "between two curves");
        Expect(s.refused([&] { of_number(u"Other"), number(); }) && s.refused([&] { of_vector(u"Other"), vector(); }), "other numbers are not written, and say so");

        ScriptObject& asked = of_number(u"FloatParticleParameter");
        s.named(asked, u"ParameterName") = s.name(u"Heat"), s.real(asked, u"Constant") = -4, s.real(asked, u"MinInput") = 2, s.real(asked, u"MaxInput") = 10, s.real(asked, u"MinOutput") = 100, s.real(asked, u"MaxOutput") = 180;
        const auto mode = [&](uint8_t m) { return s.byte(asked, u"ParamMode") = m, number(); };
        Expect(mode(2) == -4 && mode(0) == 100 && mode(1) == 120, "a number that nobody has told the effect is the usual one, as it is, on a scale, or its size on a scale");
        s.call(effect, u"SetFloatParameter", s.name(u"Heat"), 7.0f);
        const bool told = mode(2) == 7 && mode(0) == 150;
        s.call(effect, u"SetFloatParameter", s.name(u"Heat"), 70.0f);
        const bool most = mode(0) == 180;
        s.real(asked, u"MaxInput") = 2;
        const bool narrow = mode(0) == 100;
        s.real(asked, u"MaxInput") = 1;
        Expect(narrow && mode(0) == 100, "a scale that goes backwards has one value");
        s.points<float>(of_number(u"FloatConstantCurve"), {});
        Expect(number(1) == 0, "a curve without points is nothing");
        s.raw(r, u"StartVelocityRadial").Get<ScriptObject*>(u"Distribution") = &asked, s.real(asked, u"MaxInput") = 2;
        Expect(told && most && mode(0) == 100 && NumberAt(s.machine, s.state, s.raw(r, u"StartVelocityRadial"), 0, nullptr) == 100, "and one that somebody told it");

        // Vectors
        s.fixed(r, u"StartVelocity", Vector{ 1, 2, 3 });
        ScriptObject& fixed = *s.raw(r, u"StartVelocity").Get<ScriptObject*>(u"Distribution");
        const auto locked = [&](ScriptObject& d, uint8_t lock, float time = 0) { return s.byte(d, u"LockedAxes") = lock, vector(time); };
        Expect(Near(locked(fixed, 0), { 1, 2, 3 }) && Near(locked(fixed, 1), { 1, 1, 3 }) && Near(locked(fixed, 2), { 1, 2, 1 }) && Near(locked(fixed, 3), { 1, 2, 2 }) && Near(locked(fixed, 4), { 1, 1, 1 }), "a vector whose numbers may be the same");
        ScriptObject& any = of_vector(u"VectorUniform");
        s.at(any, u"Max") = { 10, 20, 30 }, s.at(any, u"Min") = { 1, 2, 3 };
        uint8_t* const mirror = &Field<uint8_t>(s.machine, any, u"MirrorFlags");
        std::fill_n(mirror, 3, uint8_t(1));
        const auto low_part = [](const Vector& p) { return Vector{ 10 - 9 * p.x, 20 - 18 * p.y, 30 - 27 * p.z }; };
        begin();
        const float a = draw(), b = draw(), c = draw();
        const bool free = Near(locked(any, 0), low_part({ a, b, c }));
        begin();
        const float d = draw(), e = draw();
        const Vector wanted = low_part({ d, d, e });
        const bool xy = Near(locked(any, 1), { wanted.x, wanted.x, wanted.z }) && s.state.light_seed == seed;
        begin();
        const float f = draw(), g = draw();
        const bool xz = Near(locked(any, 2), { low_part({ f, g, f }).x, low_part({ f, g, f }).y, low_part({ f, g, f }).x }) && s.state.light_seed == seed;
        begin();
        const float h = draw(), i = draw();
        const bool yz = Near(locked(any, 3), { low_part({ h, i, i }).x, low_part({ h, i, i }).y, low_part({ h, i, i }).y }) && s.state.light_seed == seed;
        begin();
        const float j = low_part({ draw(), 0, 0 }).x;
        Expect(free && xy && xz && yz && Near(locked(any, 4), { j, j, j }) && s.state.light_seed == seed, "a random vector between two, with no more draws than it needs");
        mirror[0] = 0, mirror[2] = 2, s.yes(any, u"bUseExtremes") = true;
        bool ends = true, high_seen = false, low_seen = false;
        for (int n = 0; n < 40; n++)
        {
            begin();
            const bool high = draw() > 0.5f;
            (high ? high_seen : low_seen) = true;
            ends = ends && Near(locked(any, 0), high ? Vector{ 10, 20, 30 } : Vector{ 10, 2, -30 });
        }
        Expect(ends && high_seen && low_seen && locked(any, 4).y == 10, "or one of the two, which may mirror each other");
        s.points<Vector>(of_vector(u"VectorConstantCurve"), { { 0, { 0, 0, 0 } }, { 2, { 2, 4, 6 } } });
        Expect(Near(locked(*s.raw(r, u"StartVelocity").Get<ScriptObject*>(u"Distribution"), 1, 1), { 1, 1, 3 }), "a vector along a curve");

        ScriptObject& two = of_vector(u"VectorUniformCurve");
        using Both = std::array<Vector, 2>;
        s.points<Both>(two, { { 0, Both{ Vector{ 1, 2, 3 }, Vector{ 11, 22, 33 } } }, { 1, Both{ Vector{ 3, 4, 5 }, Vector{ 13, 24, 35 } } } });
        uint8_t* const other = &Field<uint8_t>(s.machine, two, u"MirrorFlags");
        std::fill_n(other, 3, uint8_t(1));
        begin();
        const float z = draw(), y = draw(), x = draw();
        Expect(Near(locked(two, 0, 0.5f), { 2 + 10 * x, 3 + 20 * y, 4 + 30 * z }), "between two such curves");
        other[1] = 0, other[2] = 2, s.yes(two, u"bUseExtremes") = true, high_seen = low_seen = false, ends = true;
        for (int n = 0; n < 40; n++)
        {
            begin();
            const bool low = draw() > 0.5f;
            (low ? low_seen : high_seen) = true;
            ends = ends && Near(locked(two, 0, 0), low ? Vector{ 1, 2, 3 } : Vector{ 11, 2, -3 }) && s.state.light_seed == seed;
        }
        const Vector locked_two = locked(two, 4, 0);
        Expect(ends && high_seen && low_seen && locked_two.x == locked_two.y && locked_two.x == locked_two.z, "or on one of the two");

        ScriptObject& wish = of_vector(u"VectorParticleParameter");
        s.named(wish, u"ParameterName") = s.name(u"Way"), s.at(wish, u"Constant") = { 1, -2, 3 }, s.at(wish, u"MinInput") = { 0, 0, 0 }, s.at(wish, u"MaxInput") = { 4, 4, 4 }, s.at(wish, u"MinOutput") = { 0, 10, 20 }, s.at(wish, u"MaxOutput") = { 8, 18, 28 };
        for (int n = 0; n < 3; n++)
            (&Field<uint8_t>(s.machine, wish, u"ParamModes"))[n] = uint8_t(n);
        const bool usual = Near(vector(), { 2, 14, 3 });
        s.call(effect, u"SetFloatParameter", s.name(u"Way"), 2.0f);
        const bool one = Near(vector(), { 4, 14, 2 });
        s.call(effect, u"SetVectorParameter", s.name(u"Way"), Vector{ 3, 1, 9 });
        Expect(usual && one && Near(vector(), { 6, 12, 9 }), "a vector that somebody told the effect, or a number for all three");

        // What a curve was turned into
        const Members table = s.raw(r, u"StartVelocityRadial"), three = s.raw(r, u"StartVelocity");
        table.Get<ScriptObject*>(u"Distribution") = three.Get<ScriptObject*>(u"Distribution") = nullptr;
        const auto fill = [&](const Members& to, uint8_t op, uint8_t each, const std::vector<float>& numbers) {
            to.Get<uint8_t>(u"Op") = op, to.Get<uint8_t>(u"LookupTableChunkSize") = each, to.Get<float>(u"LookupTableTimeScale") = 2, to.Get<float>(u"LookupTableStartTime") = 1;
            const ObjectVariable& v = *to.Type().by_name.at(s.name(u"LookupTable"));
            ScriptArray& list = *reinterpret_cast<ScriptArray*>(to.Data() + v.offset);
            ResizeArray(*v.element, list, int32_t(numbers.size()));
            std::copy(numbers.begin(), numbers.end(), reinterpret_cast<float*>(list.data));
        };
        Expect(number() == 0 && Near(vector(), {}), "nothing at all");
        fill(table, 1, 1, { 0, 9, 10, 20, 50 });
        const bool steps = number(0) == 10 && Same(number(1.25f), 15) && Same(number(1.75f), 35) && number(9) == 50;
        fill(table, 2, 2, { 0, 9, 10, 20, 30, 60 });
        begin();
        const float how = draw();
        const bool mixed = Same(number(1.25f), 20 + 20 * how);
        fill(table, 3, 2, { 0, 9, 10, 20 });
        ends = true, high_seen = low_seen = false;
        for (int n = 0; n < 40; n++)
        {
            begin();
            const bool high = draw() > 0.5f;
            (high ? high_seen : low_seen) = true;
            ends = ends && number() == (high ? 20 : 10);
        }
        Expect(steps && mixed && ends && high_seen && low_seen, "tables of numbers");
        fill(table, 1, 0, { 0, 0, 1 });
        const bool none = s.wrong([&] { number(); });
        fill(table, 1, 1, {});
        Expect(none && s.wrong([&] { number(); }), "tables without numbers are noticed");
        fill(three, 1, 3, { 0, 9, 1, 2, 3, 5, 6, 7 });
        const bool row = Near(vector(1.25f), { 3, 4, 5 });
        fill(three, 2, 6, { 0, 9, 1, 2, 3, 11, 22, 33 });
        const auto type = [&](uint8_t t) { three.Get<uint8_t>(u"Type") = t; };
        const auto among = [](const Vector& p) { return Vector{ 1 + 10 * p.x, 2 + 20 * p.y, 3 + 30 * p.z }; };
        type(0), begin();
        const float k = draw(), l = draw(), m = draw();
        const bool each = Near(vector(), among({ k, l, m }));
        type(1), begin();
        const float n = draw(), o = draw();
        const Vector p = among({ n, n, o });
        const bool fastened = Near(vector(), { p.x, p.x, p.z });
        type(0x84), begin();
        const float q = draw(), t = draw(), u = draw();
        const bool low_fastened = Near(vector(), { 1 + 10 * q, 1 + 21 * t, 1 + 32 * u });
        type(0), fill(three, 3, 6, { 0, 9, 1, 2, 3, 11, 22, 33 });
        ends = true, high_seen = low_seen = false;
        for (int w = 0; w < 40; w++)
        {
            begin();
            const bool high = draw() > 0.5f;
            (high ? high_seen : low_seen) = true;
            ends = ends && Near(vector(), high ? Vector{ 11, 22, 33 } : Vector{ 1, 2, 3 });
        }
        Expect(row && each && fastened && low_fastened && ends && high_seen && low_seen, "tables of vectors");
    }

    void Rules(Stage& s)
    {
        ScriptObject& effect = s.component();
        const auto world = [&](const Rotator& turn, const Vector& place) { Field<Matrix>(s.machine, effect, u"LocalToWorld") = Matrix::FromRotationAndOrigin(turn, place); };
        const Rotator quarter{ 0, 16384, 0 }; // ahead is to the side then: (x, y) is at (-y, x)
        // One rule by itself, for an emitter that is a quarter of a second old and a particle in the middle of its life
        struct One
        {
            Stage& s;
            ScriptObject &effect, &rule, &rules;
            Emitter e;
            Particle p;
            One(Stage& stage, ScriptObject& c, ScriptObject& r, ScriptObject* mesh = nullptr) : s(stage), effect(c), rule(r), rules(s.emitter({ &s.detail({ &r }) }))
            {
                s.in(*s.of(rules, u"LODLevels", 0), u"TypeDataModule") = mesh;
                again();
            }
            void again() { e = s.begun(rules, effect), e.time = 0.25f, p = s.particle(e), p.age = 0.5f; }
            ScriptObject& needs() { return s.needs(rules); }
            void local(bool yes) { s.yes(needs(), u"bUseLocalSpace") = yes; }
            Particle& starts(float time = 0.5f) { return ApplyAtStart(s.machine, s.state, e, rule, &rule, p, time), p; }
            Particle& goes_on(float seconds = 0.5f, bool frozen = false)
            {
                e.particles = { p, p };
                e.particles[0].flags = frozen ? uint32_t(Particle::kFrozen) : 0;
                ApplyInTime(s.machine, s.state, e, rule, &rule, seconds);
                return p = e.particles.back();
            }
            bool leaves_frozen(const Particle& before) const { return e.particles[0].velocity == before.velocity && e.particles[0].size == before.size && e.particles[0].colour == before.colour && e.particles[0].images == before.images; }
        };
        s.at(effect, u"Scale3D") = { 1, 2, 3 }, s.real(effect, u"Scale") = 2;
        ScriptObject& owner = s.actor();
        s.real(owner, u"DrawScale") = 3, s.at(owner, u"DrawScale3D") = { 1, 1, 2 };
        // The effect is as large as { 6, 12, 36 } with its owner, and as { 2, 4, 6 } without.
        uint32_t seed = 0;
        const auto begin = [&] { seed = s.state.light_seed; };
        const auto draw = [&] { return NextFraction(seed); };

        {
            ScriptObject& r = s.rule(u"Acceleration");
            s.timed(r, u"Acceleration", { 4, 8, 12 });
            One o(s, effect, r);
            const bool plain = Near(o.starts().velocity, { 0.5f, 1, 1.5f }) && Near(o.p.start_velocity, o.p.velocity) && Near(o.p.pushes[0], { 1, 2, 3 });
            const bool more = Near(o.goes_on(1).velocity, { 1.5f, 3, 4.5f }) && Near(o.p.start_velocity, o.p.velocity) && Near(o.e.particles[0].velocity, o.p.velocity);
            Expect(plain && more, "what pulls evenly");
            o.goes_on(1, true);
            Expect(Near(o.e.particles[0].velocity, { 1.5f, 3, 4.5f }) && Near(o.p.velocity, { 2.5f, 5, 7.5f }), "but not on one that is frozen");
            s.yes(r, u"bApplyOwnerScale") = true, o.again();
            const bool small = Near(o.starts().pushes[0], { 2, 8, 18 });
            s.in(effect, u"Owner") = &owner, o.again();
            const bool large = Near(o.starts().pushes[0], { 6, 24, 108 });
            s.yes(effect, u"AbsoluteScale") = true, o.again();
            Expect(small && large && Near(o.starts().pushes[0], { 2, 8, 18 }), "as strong as the effect is large, with whoever it hangs on or by itself");
            s.yes(effect, u"AbsoluteScale") = false, s.yes(r, u"bApplyOwnerScale") = false;
            s.yes(r, u"bAlwaysInWorldSpace") = true, o.local(true), world(quarter, { 50, 0, 0 }), o.again();
            const bool turned = Near(o.starts().velocity, { 1, -0.5f, 1.5f });
            const bool goes = Near(o.goes_on(1).velocity, { 3, -1.5f, 4.5f });
            s.yes(r, u"bAlwaysInWorldSpace") = false, o.again();
            const bool with_it = Near(o.starts().velocity, { 0.5f, 1, 1.5f }) && Near(o.goes_on(1).velocity, { 1.5f, 3, 4.5f });
            s.yes(r, u"bAlwaysInWorldSpace") = true, o.local(false), o.again();
            Expect(turned && goes && with_it && Near(o.starts().velocity, { 0.5f, 1, 1.5f }) && Near(o.goes_on(1).velocity, { 1.5f, 3, 4.5f }), "in the world's directions, for an emitter with its own");
            Expect(s.wrong([&] { ApplyAtStart(s.machine, s.state, o.e, r, nullptr, o.p, 0); }), "a rule that the finest level does not have");
        }
        {
            ScriptObject& r = s.rule(u"AccelerationOverLifetime");
            s.timed(r, u"AccelOverLife", { 2, 4, 6 });
            One o(s, effect, r);
            const bool nothing = Near(o.starts().velocity, {});
            const bool plain = Near(o.goes_on().velocity, { 0.5f, 1, 1.5f }) && Near(o.p.start_velocity, o.p.velocity);
            s.yes(r, u"bAlwaysInWorldSpace") = true, o.local(true), o.again();
            const bool turned = Near(o.goes_on().velocity, { 1, -0.5f, 1.5f });
            o.local(false), o.again();
            Expect(nothing && plain && turned && Near(o.goes_on().velocity, { 0.5f, 1, 1.5f }), "a pull that changes with age");
        }
        {
            ScriptObject& r = s.rule(u"AttractorPoint");
            s.timed(r, u"Position", { 40, 0, 0 }), s.timed(r, u"Range", 80), s.timed(r, u"Strength", 24);
            s.yes(r, u"bUseWorldSpacePosition") = true;
            One o(s, effect, r);
            const bool plain = Near(o.goes_on().velocity, { 3, 0, 0 }) && Near(o.p.start_velocity, {});
            s.yes(r, u"bAffectBaseVelocity") = true, o.again();
            const bool both = Near(o.goes_on().velocity, { 3, 0, 0 }) && Near(o.p.start_velocity, { 3, 0, 0 });
            o.again(), o.p.place = { -25, 0, 0 }; // a range is longer than it says, by the root of three
            const bool too_far = Near(o.goes_on().velocity, {});
            o.again(), o.p.place = { -24, 0, 0 };
            const bool near_enough = Near(o.goes_on().velocity, { 3, 0, 0 });
            s.yes(r, u"StrengthByDistance") = true, o.again(), o.p.place = { 10, 15, 0 };
            const float range = 20 * std::sqrt(3.0f);
            Expect(plain && both && too_far && near_enough && Near(o.goes_on().velocity, { 0, -12 * (range - 15) / range, 0 }), "a point that draws particles near it");
            s.timed(r, u"Range", 0), o.again(), o.p.place = { 10, 0, 0 };
            const bool none = Near(o.goes_on().velocity, {});
            o.again(), o.p.place = {}, s.fixed(r, u"Position", Vector{});
            Expect(none && Near(o.goes_on().velocity, {}), "one without any range"), s.timed(r, u"Position", { 40, 0, 0 });
            s.timed(r, u"Range", 80), s.yes(r, u"StrengthByDistance") = false, s.yes(r, u"bUseWorldSpacePosition") = false, o.again(), o.p.place = { 50, 0, 0 };
            const float size = std::sqrt(36.0f + 144 + 1296);
            const bool in_world = Near(o.goes_on().velocity, { 0, 3 * size, 0 }, 0.01f);
            o.again(), o.p.place = { 50, 10 + 20 * size - 1, 0 };
            const bool still = Near(o.goes_on().velocity, { 0, -3 * size, 0 }, 0.01f);
            o.again(), o.p.place = { 50, 10 + 20 * size + 1, 0 };
            const bool no_more = Near(o.goes_on().velocity, {});
            o.local(true), o.again();
            Expect(in_world && still && no_more && Near(o.goes_on().velocity, { 3, 0, 0 }), "one that moves with the effect, and is as large");
        }
        {
            ScriptObject &c = s.rule(u"Color"), &over = s.rule(u"ColorOverLife"), &by = s.rule(u"ColorScaleOverLife");
            s.timed(c, u"StartColor", { 4, 8, 12 }), s.timed(c, u"StartAlpha", 2), s.timed(over, u"ColorOverLife", { 4, 8, 12 }), s.timed(over, u"AlphaOverLife", 2), s.timed(by, u"ColorScaleOverLife", { 4, 8, 12 }), s.timed(by, u"AlphaScaleOverLife", 2);
            One one(s, effect, c), two(s, effect, over), three(s, effect, by);
            const bool start = Near(one.starts().colour, { 1, 2, 3, 0.5f }) && Near(one.p.start_colour, { 1, 2, 3, 0.5f }) && Near(one.goes_on().colour, { 1, 2, 3, 0.5f });
            const bool life = Near(two.starts().colour, { 2, 4, 6, 1 }) && Near(two.p.start_colour, { 2, 4, 6, 1 });
            two.p.age = 1;
            const bool later = Near(two.goes_on().colour, { 4, 8, 12, 2 }) && Near(two.p.start_colour, { 2, 4, 6, 1 });
            Expect(start && life && later, "colours, at the start and with age");
            three.p.colour = three.p.start_colour = { 1, 1, 1, 1 };
            const bool scaled = Near(three.starts().colour, { 2, 4, 6, 1 }) && Near(three.p.start_colour, { 1, 1, 1, 1 });
            const bool twice = Near(three.goes_on().colour, { 4, 16, 36, 1 });
            s.yes(by, u"bEmitterTime") = true, three.p.colour = { 1, 1, 1, 1 };
            const bool whole_one = Near(three.starts().colour, { 1, 2, 3, 0.5f });
            Expect(scaled && twice && whole_one && Near(three.goes_on().colour, { 1, 4, 9, 0.25f }), "and multiplied");
        }
        {
            ScriptObject& r = s.rule(u"ColorByParameter");
            s.named(r, u"ColorParam") = s.name(u"Blood");
            Field<std::array<uint8_t, 4>>(s.machine, r, u"DefaultColor") = { 0, 255, 128, 51 };
            One o(s, effect, r);
            const bool usual = Near(o.starts().colour, { float(std::pow(128 / 255.0, 2.2)), 1, 0, 0.2f }) && o.p.start_colour == o.p.colour;
            s.call(effect, u"SetColorParameter", s.name(u"Blood"), std::array<uint8_t, 4>{ 51, 102, 255, 0 });
            Expect(usual && Near(o.starts().colour, { 255 / 255.9f, 102 / 255.9f, 51 / 255.9f, 0 }), "a colour that a script gave the effect, or the usual one");
        }
        {
            ScriptObject& r = s.rule(u"KillBox");
            s.timed(r, u"LowerLeftCorner", { -40, -40, -40 }), s.timed(r, u"UpperRightCorner", { 40, 80, 120 });
            One o(s, effect, r);
            const std::vector<Vector> places{ { 0, 0, 0 }, { 11, 0, 0 }, { -11, 0, 0 }, { 0, 21, 0 }, { 0, -11, 0 }, { 0, 0, 31 }, { 0, 0, -11 }, { 9, 19, 29 }, { 50, 0, 0 }, { 50, 19, 0 }, { 61, 0, 0 } };
            const auto left = [&] {
                o.e.particles.clear();
                for (const Vector& v : places)
                    o.p.place = v, o.e.particles.push_back(o.p);
                o.e.particles[1].flags = Particle::kFrozen;
                ApplyInTime(s.machine, s.state, o.e, r, &r, 1);
                std::string all;
                for (const Particle& p : o.e.particles)
                    all += char('a' + (std::find(places.begin(), places.end(), p.place) - places.begin()));
                return all;
            };
            s.yes(r, u"bAbsolute") = true;
            const bool outside = left() == "abh";
            s.yes(r, u"bKillInside") = true;
            const bool inside = left() == "bcdefgijk";
            s.yes(r, u"bAbsolute") = false;
            const bool around = left() == "abcdefghk";
            o.local(true), s.yes(r, u"bAbsolute") = true;
            const std::string of_its_own = left();
            Expect(outside && inside && around, "a box out of which, or in which, nothing lives");
            Expect(of_its_own == "bcdefghijk", "of particles in their emitter's own space, whose place does not count");
        }
        {
            ScriptObject& r = s.rule(u"Lifetime");
            s.timed(r, u"Lifetime", 8);
            One o(s, effect, r);
            const bool once = Same(o.starts().over_life, 0.5f) && Same(o.p.age, 0.25f);
            const bool twice = Same(o.starts().over_life, 0.25f) && Same(o.p.age, 0.125f);
            s.fixed(r, u"Lifetime", 0.0f), o.again();
            Expect(once && twice && o.starts().over_life == 0 && o.p.age == 0, "how long they live");
        }
        {
            ScriptObject& r = s.rule(u"Location");
            s.timed(r, u"StartLocation", { 4, 8, 12 });
            One o(s, effect, r);
            o.p.place = { 100, 0, 0 };
            const bool turned = Near(o.starts().place, { 98, 1, 3 });
            o.local(true), o.again();
            Expect(turned && Near(o.starts().place, { 1, 2, 3 }), "where they begin");
        }
        {
            ScriptObject& r = s.rule(u"LocationEmitter");
            One o(s, effect, r);
            auto& all = ParticlesOf(s.state).emitters[&effect];
            const auto begins = [&](const Vector& where) { return Near(o.starts().place, where); };
            o.p.place = { 1, 1, 1 };
            const bool nobody = begins({ 1, 1, 1 });
            s.named(r, u"EmitterName") = s.name(u"Sparks");
            all.push_back(nullptr);
            const bool none = begins({ 1, 1, 1 });
            for (const char16_t* called : { u"Smoke", u"Sparks" })
                all.push_back(std::make_unique<Emitter>(s.begun(s.emitter({ &s.detail() }, called), effect)));
            Emitter& from = *all[2];
            const bool empty = begins({ 1, 1, 1 });
            Particle p;
            for (int i = 1; i <= 3; i++)
                p.place = { float(i), 0, 0 }, p.velocity = { 0, float(i), 0 }, p.turned = float(i), p.age = 0.5f, from.particles.push_back(p);
            begin();
            const bool any = begins({ float(1 + int(draw() * 3)), 0, 0 }) && begins({ float(1 + int(draw() * 3)), 0, 0 }) && begins({ float(1 + int(draw() * 3)), 0, 0 });
            Expect(nobody && none && empty && any && Near(o.p.velocity, {}) && o.p.turned == 0, "where a particle of another emitter is");
            s.byte(r, u"SelectionMethod") = 1;
            const bool in_turn = begins({ 2, 0, 0 }) && begins({ 3, 0, 0 }) && begins({ 1, 0, 0 }) && begins({ 2, 0, 0 });
            s.yes(r, u"InheritSourceVelocity") = s.yes(r, u"bInheritSourceRotation") = true, s.real(r, u"InheritSourceVelocityScale") = 10, s.real(r, u"InheritSourceRotationScale") = 0.5f, o.p.turned = 1;
            const bool like_it = begins({ 3, 0, 0 }) && Near(o.p.velocity, { 0, 30, 0 }) && Near(o.p.start_velocity, { 0, 30, 0 }) && o.p.turned == 2.5f;
            from.particles[0].place = {};
            const bool old = begins({});
            from.particles[1].place = {}, from.particles[1].age = 0;
            const bool fresh = begins({ 50, 0, 0 });
            s.byte(r, u"SelectionMethod") = 2;
            Expect(in_turn && like_it && old && fresh && begins({}), "one after the other, and as fast and turned; one that has just begun is where the emitter is");
            all.clear();
        }
        const auto shape = [&](const char16_t* kind) -> ScriptObject& {
            ScriptObject& r = s.rule(kind);
            for (const char16_t* way : { u"Positive_X", u"Positive_Y", u"Positive_Z" })
                s.yes(r, way) = true;
            s.timed(r, u"StartRadius", 16), s.timed(r, u"StartLocation", { 40, 0, 0 }), s.timed(r, u"VelocityScale", 8);
            return r;
        };
        {
            ScriptObject& r = shape(u"LocationPrimitiveSphere");
            One o(s, effect, r);
            o.local(true);
            const auto draws = [&] {
                begin();
                const float x = draw(), y = draw(), z = draw();
                return Vector{ x, y, z };
            };
            const auto within = [](const Vector& way) {
                Vector unit = way;
                unit.Normalize(1.0e-8f);
                return Vector{ std::min(way.x, unit.x) * 4 + 10, std::min(way.y, unit.y) * 4, std::min(way.z, unit.z) * 4 };
            };
            bool all = true, sides = true, surface = true;
            for (int i = 0; i < 20; i++)
            {
                const Vector way = draws();
                o.p.place = {}, all = all && Near(o.starts().place, within(way));
            }
            Expect(all && Near(o.p.velocity, {}), "in a ball");
            s.yes(r, u"SurfaceOnly") = s.yes(r, u"Velocity") = true, o.again();
            for (int i = 0; i < 20; i++)
            {
                o.p = s.particle(o.e), o.starts();
                const Vector from = o.p.place + Vector{ -10, 0, 0 };
                surface = surface && Same(std::sqrt(from.x * from.x + from.y * from.y + from.z * from.z), 4) && Near(o.p.velocity, By(from, 2)) && Near(o.p.start_velocity, o.p.velocity);
            }
            Expect(surface, "on its surface, and away from its middle");
            s.yes(r, u"SurfaceOnly") = false, s.yes(r, u"Positive_X") = false, s.yes(r, u"Negative_X") = s.yes(r, u"Negative_Y") = true, s.yes(r, u"Positive_Z") = false;
            for (int i = 0; i < 20; i++)
            {
                const Vector way = draws(), to{ -way.x, way.y * 2 - 1, 0 };
                Vector unit = to;
                unit.Normalize(1.0e-8f);
                const auto less = [](float a, float b) { return std::fabs(a) < std::fabs(b) ? a : b; };
                o.p.place = {}, sides = sides && Near(o.starts().place, { less(to.x, unit.x) * 4 + 10, less(to.y, unit.y) * 4, 0 });
            }
            const Vector ahead = draws();
            o.local(false), o.p = s.particle(o.e), o.starts();
            const float ways = std::sqrt(ahead.x * ahead.x + (ahead.y * 2 - 1) * (ahead.y * 2 - 1)), by = 4 * (ways > 1 ? 1 / ways : 1);
            Expect(sides && Near(o.p.place, { (1 - ahead.y * 2) * by, 10 - ahead.x * by, 0 }) && Near(o.p.velocity, By(o.p.place + Vector{ -10, 0, 0 }, 2)), "on some sides of it only, in the world");
        }
        {
            ScriptObject& r = shape(u"LocationPrimitiveCylinder");
            s.timed(r, u"StartHeight", 400), s.byte(r, u"HeightAxis") = 2;
            One o(s, effect, r);
            o.local(true);
            const auto once = [&] { return o.p = s.particle(o.e), o.starts(), o.p.place + Vector{ -10, 0, 0 }; };
            const auto wide = [](float a, float b) { return std::sqrt(a * a + b * b); };
            bool all = true, surface = true, x_axis = true, y_axis = true, high = false;
            for (int i = 0; i < 20; i++)
            {
                begin();
                const float x = draw(), y = draw(), z = draw(), far = std::max(wide(x, y), 1.0f);
                all = all && Near(once(), { x / far * 4, y / far * 4, z * 50 }, 0.01f);
            }
            Expect(all && Near(o.p.velocity, {}), "in a cylinder");
            s.yes(r, u"SurfaceOnly") = s.yes(r, u"Velocity") = true, o.again();
            for (int i = 0; i < 20; i++)
            {
                const Vector v = once();
                surface = surface && Same(wide(v.x, v.y), 4) && Near(o.p.velocity, By(v, 2), 0.01f) && Near(o.p.start_velocity, o.p.velocity), high = high || v.z > 25;
            }
            s.yes(r, u"RadialVelocity") = true;
            const Vector flat = once();
            Expect(surface && high && Near(o.p.velocity, { flat.x * 2, flat.y * 2, 0 }), "on its side, and away from its middle or its axis");
            float most_x = 0, most_y = 0;
            s.byte(r, u"HeightAxis") = 0;
            for (int i = 0; i < 20; i++)
            {
                const Vector v = once();
                x_axis = x_axis && Same(wide(v.y, v.z), 4) && v.x >= 0 && v.x < 50 && o.p.velocity.x == 0 && Same(o.p.velocity.y, 2 * v.y), most_x = std::max(most_x, v.x);
            }
            s.byte(r, u"HeightAxis") = 1;
            for (int i = 0; i < 20; i++)
            {
                const Vector v = once();
                y_axis = y_axis && Same(wide(v.x, v.z), 4) && v.y >= 0 && v.y < 50 && o.p.velocity.y == 0 && Same(o.p.velocity.z, 2 * v.z), most_y = std::max(most_y, v.y);
            }
            Expect(x_axis && y_axis && most_x > 25 && most_y > 25, "one that lies along another axis");
            s.yes(r, u"Velocity") = s.yes(r, u"SurfaceOnly") = false, s.byte(r, u"HeightAxis") = 2, o.local(false);
            begin();
            const float x = draw(), y = draw(), z = draw(), far = std::max(wide(x, y), 1.0f);
            o.p = s.particle(o.e), o.starts();
            const bool in_world = Near(o.p.place, { -y / far * 4, 10 + x / far * 4, z * 50 }, 0.01f);
            for (const char16_t* way : { u"Positive_X", u"Positive_Y", u"Positive_Z" })
                s.yes(r, way) = false;
            o.p = s.particle(o.e), o.starts();
            Expect(in_world && Near(o.p.place, { 0, 10, 0 }), "one in the world, and one that goes no way at all");
            s.yes(r, u"SurfaceOnly") = s.yes(r, u"Positive_Z") = s.yes(r, u"Positive_X") = true, s.fixed(r, u"StartHeight", 0.0f), o.local(true);
            begin();
            const float inside = draw();
            Expect(Near(once(), { inside * 4, 0, 0 }), "at its ends they may be anywhere");
        }

        // Meshes
        ScriptObject &mesh = s.rule(u"TypeDataMesh"), &form = s.make(u"Object");
        s.in(mesh, u"Mesh") = &form, s.state.meshes[&form].bounds = { { {}, { 1, 1, 1 } }, 2 };
        {
            ScriptObject& r = s.rule(u"MeshRotation");
            s.timed(r, u"StartRotation", { 1, 2, 4 });
            One o(s, effect, r, &mesh), flat(s, effect, r);
            o.p.mesh_turned = { 1, 2, 3 };
            const bool turned = Near(o.starts().mesh_turned, { 91, 182, 363 }) && Near(flat.starts().mesh_turned, {});
            s.yes(r, u"bInheritParent") = true, world({ 8192, 16384, 0 }, { 50, 0, 0 }), o.again();
            Expect(turned && o.e.mesh_turns && Near(o.starts().mesh_turned, { 90, 225, 450 }, 0.1f), "how a mesh is turned at first");
            world(quarter, { 50, 0, 0 });
        }
        {
            ScriptObject &r = s.rule(u"MeshRotationRate"), &by = s.rule(u"MeshRotationRateMultiplyLife");
            s.timed(r, u"StartRotationRate", { 1, 2, 4 }), s.timed(by, u"LifeMultiplier", { 2, 4, 6 });
            One o(s, effect, r, &mesh), times(s, effect, by, &mesh), flat(s, effect, r), flat_times(s, effect, by);
            o.p.mesh_spin = o.p.mesh_start_spin = { 1, 1, 1 };
            const bool spins = Near(o.starts().mesh_spin, { 91, 181, 361 }) && Near(o.p.mesh_start_spin, o.p.mesh_spin) && o.e.mesh_turns && !times.e.mesh_turns;
            times.p.mesh_spin = flat_times.p.mesh_spin = { 1, 1, 1 };
            const bool starts = Near(times.starts().mesh_spin, { 1, 2, 3 }), goes_on = Near(times.goes_on().mesh_spin, { 1, 4, 9 });
            Expect(spins && starts && goes_on && Near(flat.starts().mesh_spin, {}) && Near(flat_times.starts().mesh_spin, { 1, 1, 1 }) && Near(flat_times.goes_on().mesh_spin, { 1, 1, 1 }), "how fast it turns");
        }
        {
            ScriptObject &r = s.rule(u"MeshMaterial"), &paint = s.make(u"Object");
            s.put(r, u"MeshMaterials", nullptr), s.put(r, u"MeshMaterials", paint);
            One o(s, effect, r, &mesh), flat(s, effect, r);
            const bool two = o.e.mesh_materials == std::vector<ScriptObject*>{ nullptr, &paint };
            o.again();
            const bool still = o.e.mesh_materials.size() == 2;
            s.yes(r, u"bEnabled") = false, o.again();
            Expect(two && still && flat.e.mesh_materials.empty() && o.e.mesh_materials.empty(), "what it is made of");
            Particle p;
            ApplyAtStart(s.machine, s.state, o.e, mesh, nullptr, p, 0);
            const bool uncounted = o.e.meshes == 0;
            s.yes(mesh, u"bAllowMotionBlur") = true;
            ApplyAtStart(s.machine, s.state, o.e, mesh, nullptr, p, 0), ApplyAtStart(s.machine, s.state, o.e, mesh, nullptr, p, 0);
            Expect(uncounted && o.e.meshes == 2 && p.mesh_number == 1, "meshes that blur have numbers");
        }
        {
            ScriptObject& r = s.rule(u"Orbit");
            const std::pair<const char16_t*, const char16_t*> all[] = { { u"OffsetAmount", u"OffsetOptions" }, { u"RotationAmount", u"RotationOptions" }, { u"RotationRateAmount", u"RotationRateOptions" } };
            for (float f = 4; const auto& [amount, options] : all)
                s.timed(r, amount, { f, 0, 0 }), f *= 2;
            One o(s, effect, r);
            const auto set = [&](const char16_t* what) {
                for (const auto& [amount, options] : all)
                    s.raw(r, options).Get<bool>(what) = true;
            };
            const bool nothing = Near(o.starts().orbits[0].offset, {}) && Near(o.goes_on().orbits[0].offset, {});
            set(u"bProcessDuringSpawn");
            const ParticleOrbit first = o.starts().orbits[0];
            const bool start = Near(first.start, { 2, 0, 0 }) && Near(first.offset, { 2, 0, 0 }) && Near(first.turned, { 4, 0, 0 }) && Near(first.start_rate, { 8, 0, 0 }) && Near(first.rate, { 8, 0, 0 });
            set(u"bUseEmitterTime"), o.again();
            const ParticleOrbit second = o.starts().orbits[0];
            const bool by_emitter = Near(second.start, { 1, 0, 0 }) && Near(second.turned, { 2, 0, 0 }) && Near(second.rate, { 4, 0, 0 });
            set(u"bProcessDuringUpdate");
            const ParticleOrbit third = o.goes_on().orbits[0];
            for (const auto& [amount, options] : all)
                s.raw(r, options).Get<bool>(u"bUseEmitterTime") = false;
            const ParticleOrbit fourth = o.goes_on().orbits[0];
            Expect(nothing && start && by_emitter && Near(third.offset, { 2, 0, 0 }) && Near(third.start, { 1, 0, 0 }) && Near(third.turned, { 4, 0, 0 }) && Near(third.rate, { 8, 0, 0 }) && Near(third.start_rate, { 4, 0, 0 }) && Near(fourth.offset, { 4, 0, 0 }) &&
                       Near(fourth.turned, { 8, 0, 0 }) && Near(fourth.rate, { 16, 0, 0 }),
                "circles: how far away, how turned and how fast");
        }
        {
            ScriptObject& r = s.rule(u"ParameterDynamic");
            const auto given = [&](uint8_t way) {
                const Members g = s.more(r, u"DynamicParams");
                g.Get<uint8_t>(u"ValueMethod") = way;
                ScriptObject& d = *(g.Inside(u"ParamValue").Get<ScriptObject*>(u"Distribution") = &s.make(u"DistributionFloatConstantCurve"));
                s.points<float>(d, { { 0.0f, 0.0f }, { 1.0f, 4.0f } });
                return g;
            };
            for (const int way : { 0, 1, 2, 3, 4 })
                given(uint8_t(way));
            One o(s, effect, r);
            o.p.velocity = { 2, 3, 6 };
            const bool ways = o.starts().parameters == Four{ 2, 2, 3, 6 } && o.e.has_parameters;
            const auto at = [&](int32_t i) { return InList(s.machine, r, u"DynamicParams", s.list(r, u"DynamicParams"), i); };
            at(0).Get<uint8_t>(u"ValueMethod") = 4, at(1).Get<bool>(u"bScaleVelocityByParamValue") = at(2).Get<bool>(u"bSpawnTimeOnly") = true, at(3).Get<bool>(u"bScaleVelocityByParamValue") = at(3).Get<bool>(u"bUseEmitterTime") = true;
            o.p.velocity = { 2, 3, 6 }, o.p.parameters = {};
            const bool later = Near(o.goes_on().parameters, { 7, 4, 0, 6 });
            at(0).Get<bool>(u"bScaleVelocityByParamValue") = true, at(3).Get<bool>(u"bUseEmitterTime") = false;
            o.p.velocity = { 4, 6, 12 };
            Expect(ways && later && Near(o.starts().parameters, { 28, 8, 6, 24 }) && Near(o.goes_on().parameters, { 28, 8, 6, 24 }), "numbers for its material, also from how fast it is");
        }
        {
            ScriptObject &turn = s.rule(u"Rotation"), &rate = s.rule(u"RotationRate"), &size = s.rule(u"Size");
            s.timed(turn, u"StartRotation", 1), s.timed(rate, u"StartRotationRate", 2), s.timed(size, u"StartSize", { 4, 8, 12 });
            One one(s, effect, turn), two(s, effect, rate), three(s, effect, size);
            one.p.turned = two.p.spin = two.p.start_spin = 1, three.p.size = three.p.start_size = { 1, 1, 1 };
            Expect(Same(one.starts().turned, 1 + 1.5707963f) && Same(two.starts().spin, 1 + 3.1415927f) && Same(two.p.start_spin, 1 + 3.1415927f) && Near(three.starts().size, { 2, 3, 4 }) && Near(three.p.start_size, { 2, 3, 4 }), "how they are turned, how fast they turn, and how large they are");
        }
        {
            ScriptObject &life = s.rule(u"SizeMultiplyLife"), &time = s.rule(u"SizeScaleByTime");
            s.timed(life, u"LifeMultiplier", { 4, 6, 8 }), s.timed(time, u"SizeScaleByTime", { 2, 3, 4 });
            One one(s, effect, life), two(s, effect, time);
            one.p.size = two.p.size = { 1, 1, 1 };
            const bool none = Near(one.starts().size, { 1, 1, 1 });
            s.yes(life, u"MultiplyX") = s.yes(life, u"MultiplyZ") = true;
            const bool some = Near(one.starts().size, { 2, 1, 4 });
            s.yes(life, u"MultiplyX") = s.yes(life, u"MultiplyZ") = false, s.yes(life, u"MultiplyY") = true;
            Expect(none && some && Near(one.goes_on().size, { 2, 3, 4 }), "larger or smaller with age");
            s.yes(time, u"bEnableX") = s.yes(time, u"bEnableZ") = true;
            two.starts(0.5f);
            const bool first = Near(two.p.size, { 1, 1, 1 }) && Near(two.goes_on(0.5f).size, { 2, 1, 4 });
            two.p.size = { 1, 1, 1 }, s.yes(time, u"bEnableX") = s.yes(time, u"bEnableZ") = false, s.yes(time, u"bEnableY") = true;
            Expect(first && Near(two.goes_on(1).size, { 1, 6, 1 }), "and with time");
        }
        {
            // A picture with two rows of four images
            const auto picture = [&](ScriptObject& needs, uint8_t way, int32_t changes = 1) {
                s.byte(needs, u"InterpolationMethod") = way, s.whole(needs, u"SubImages_Horizontal") = 4, s.whole(needs, u"SubImages_Vertical") = 2, s.whole(needs, u"RandomImageChanges") = changes, s.yes(needs, u"bDirectUV") = true;
            };
            const auto shows = [](const Particle& p, float across, float down, float next_across, float next_down, float blend) {
                const bool ok = Near(Four{ p.images.across, p.images.down, p.images.next_across, p.images.next_down }, { across, down, next_across, next_down }) && Same(p.images.blend, blend);
                return ok;
            };
            ScriptObject& r = s.rule(u"SubUV");
            s.timed(r, u"SubImageIndex", 10.5f);
            One o(s, effect, r);
            const bool none = shows(o.starts(), 0, 0, 0, 0, 0) && shows(o.goes_on(), 0, 0, 0, 0, 0);
            picture(o.needs(), 1), o.again();
            const bool start = shows(o.starts(), 1, 1, 0, 0, 0), on = shows(o.goes_on(), 1, 1, 2, 1, 0) && !s.yes(o.needs(), u"bDirectUV");
            picture(o.needs(), 2);
            const bool blend = shows(o.goes_on(), 1, 1, 2, 1, 0.25f);
            o.p.age = 3.5f / 10.5f;
            const bool row = shows(o.goes_on(), 3, 0, 0, 1, 0.5f);
            o.p.age = 0.9f;
            const bool last = shows(o.goes_on(), 3, 1, 0, 0, 0.45f + 2);
            o.p.age = 1.1f;
            const bool over = shows(o.goes_on(), 3, 1, 0, 0, 0.45f + 2);
            o.p.age = 0.5f, o.goes_on(0.5f, true);
            Expect(none && start && on && blend && row && last && over && shows(o.e.particles[0], 3, 1, 0, 0, 0.45f + 2), "the images of a picture in turn");
            picture(o.needs(), 3), o.again();
            begin();
            const float first = draw();
            const int one = int(first * 8);
            const bool chance = shows(o.starts(), float(one % 4), float(one / 4), 0, 0, 0) && o.p.images.changed == 0.5f;
            const float each = s.real(o.needs(), u"RandomImageTime");
            o.p.age = 0.5f + each - 0.01f;
            const bool waits = shows(o.goes_on(), float(one % 4), float(one / 4), float(one % 4), float(one / 4), 0) && Same(each, 0.99f / 2);
            o.p.age = 0.5f + each + 0.004f;
            begin();
            const int two = int(draw() * 8);
            const bool changes = o.p.age <= 1 && shows(o.goes_on(), float(two % 4), float(two / 4), float((two + 1) % 4), float((two + 1) % 8 / 4), 0) && o.p.images.changed == o.p.age;
            picture(o.needs(), 4), o.p.images.changed = 0, begin();
            const float third = draw();
            const bool mixed = Same(o.goes_on().images.blend, third) && o.p.images.across == float(int(third * 8) % 4);
            picture(o.needs(), 4, 0), o.p.images.changed = 0;
            const ParticleImages before = o.p.images;
            Expect(chance && waits && changes && mixed && o.goes_on().images == before, "or by chance");
            picture(o.needs(), 5), o.again();
            Expect(shows(o.starts(), 0, 0, 0, 0, 0) && shows(o.goes_on(), 0, 0, 1, 0, 0), "another way shows the first");
            One on_mesh(s, effect, r, &mesh);
            picture(on_mesh.needs(), 1), on_mesh.again();
            Expect(shows(on_mesh.starts(), 0.25f, 0.5f, 0, 0, 0) && shows(on_mesh.goes_on(), 0.25f, 0.5f, 0.5f, 0.5f, 0), "a mesh has them in parts of the whole");
            s.whole(on_mesh.needs(), u"SubImages_Horizontal") = 0;
            Expect(s.wrong([&] { on_mesh.starts(); }), "a picture must have images");

            ScriptObject& film = s.rule(u"SubUVMovie");
            s.timed(film, u"FrameRate", 8), s.whole(film, u"StartingFrame") = 6;
            One m(s, effect, film);
            picture(m.needs(), 2), m.again();
            const bool begun = shows(m.starts(), 2, 1, 2, 1, 0) && m.p.movies[0].image == 6;
            const bool half = shows(m.goes_on(0.125f), 2, 1, 3, 1, 0.5f), next = shows(m.goes_on(0.25f), 3, 1, 0, 0, 0.5f), round = shows(m.goes_on(0.25f), 0, 0, 1, 0, 0.5f);
            m.p.movies[0].image = 6, m.p.movies[0].time = 0;
            Expect(shows(m.goes_on(9), 3, 1, 0, 0, 1), "at most the whole next image");
            m.p.movies[0].image = 0, m.p.movies[0].time = 0.25f;
            picture(m.needs(), 1), s.yes(film, u"bUseEmitterTime") = true;
            const bool slow = shows(m.goes_on(0.25f), 0, 0, 1, 0, 0) && shows(m.goes_on(0.25f), 1, 0, 2, 0, 0);
            Expect(begun && half && next && round && slow, "a film in a picture");
            s.whole(film, u"StartingFrame") = 20;
            const bool end = shows(m.starts(), 3, 1, 3, 1, 0);
            s.whole(film, u"StartingFrame") = 1;
            const bool head = shows(m.starts(), 0, 0, 0, 0, 0);
            s.whole(film, u"StartingFrame") = 0, m.p.movies[0].time = 9, begin();
            const int any = int(draw() * 7);
            const bool anywhere = shows(m.starts(), float(any % 4), float(any / 4), float(any % 4), float(any / 4), 0) && m.p.movies[0].time == 0;
            picture(m.needs(), 3), m.again(), m.p.movies[0].image = 5;
            Expect(end && head && anywhere && shows(m.starts(0.75f), 2, 1, 0, 0, 0) && Same(m.p.movies[0].time, 0.25f), "that begins with an image of its own, or any");
        }
        {
            ScriptObject& r = s.rule(u"Velocity");
            s.timed(r, u"StartVelocity", { 4, 8, 12 }), s.timed(r, u"StartVelocityRadial", 20);
            One o(s, effect, r);
            o.local(true), o.p.place = { 0, 0, 3 };
            const bool own_space = Near(o.starts().velocity, { 1, 2, 8 }) && Near(o.p.start_velocity, o.p.velocity);
            s.yes(r, u"bApplyOwnerScale") = true, o.again(), o.p.place = { 0, 4, 0 };
            const bool scaled = Near(o.starts().velocity, { 6, 24 + 60, 108 });
            s.yes(r, u"bApplyOwnerScale") = false, s.yes(r, u"bInWorldSpace") = true, o.again();
            const bool as_in_world = Near(o.starts().velocity, { 2, -1, 3 });
            o.local(false), o.again(), o.p.place = { 50, 0, -7 };
            const bool in_world = Near(o.starts().velocity, { 1, 2, 3 - 5 });
            s.yes(r, u"bInWorldSpace") = false, o.again(), o.p.place = { 51, 0, 0 };
            Expect(own_space && scaled && as_in_world && in_world && Near(o.starts().velocity, { -2 + 5, 1, 3 }), "how they fly, also away from the middle");
        }
        {
            ScriptObject& r = s.rule(u"VelocityInheritParent");
            s.timed(r, u"Scale", { 4, 8, 12 }), s.at(effect, u"PartSysVelocity") = { 1, 10, 100 };
            One o(s, effect, r);
            const bool in_world = Near(o.starts().velocity, { 1, 20, 300 }) && Near(o.p.start_velocity, o.p.velocity);
            o.local(true), o.again();
            Expect(in_world && Near(o.starts().velocity, { 10, -2, 300 }), "as fast as the effect");
        }
        {
            ScriptObject& r = s.rule(u"VelocityOverLifetime");
            s.timed(r, u"VelOverLife", { 2, 4, 6 });
            One o(s, effect, r);
            const Vector usual{ 1, 1, 1 };
            const auto on = [&](bool absolute, bool local, bool in_world, bool scaled) {
                s.yes(r, u"Absolute") = absolute, s.yes(r, u"bInWorldSpace") = in_world, s.yes(r, u"bApplyOwnerScale") = scaled, o.local(local), o.again(), o.p.velocity = o.p.start_velocity = usual;
                return o.goes_on().velocity;
            };
            Expect(Near(on(false, true, false, false), { 1, 2, 3 }) && Near(on(false, false, true, false), { 1, 2, 3 }) && Near(on(true, false, false, false), { -2, 1, 3 }) && Near(on(false, false, false, false), { -2, 1, 3 }) && Near(on(true, true, true, false), { 2, -1, 3 }) &&
                       Near(on(true, true, false, true), { 6, 24, 108 }) && Near(o.p.start_velocity, usual),
                "as fast as their age says, or so many times");
            const bool start = Near(o.starts().velocity, { 6, 24, 108 }) && Near(o.p.start_velocity, { 6, 24, 108 });
            s.yes(r, u"Absolute") = false, o.p.velocity = usual;
            Expect(start && Near(o.starts().velocity, usual), "at the start only in the first case");
        }
        {
            ScriptObject &lock = s.rule(u"OrientationAxisLock"), &strange = s.rule(u"Unheard");
            One o(s, effect, lock);
            const bool locked = o.e.axis_lock == &lock && Near(o.starts().velocity, {}) && Near(o.goes_on().velocity, {});
            Expect(locked && !s.begun(s.emitter({ &s.detail() }), effect).axis_lock, "one that only the picture needs");
            Expect(s.refused([&] { s.begun(s.emitter({ &s.detail({ &strange }) }), effect); }) && s.refused([&] { ApplyAtStart(s.machine, s.state, o.e, strange, nullptr, o.p, 0); }) && s.refused([&] { ApplyInTime(s.machine, s.state, o.e, strange, nullptr, 0); }),
                "other rules are not written, and say so");
            s.state.playing = false;
            const bool editor = s.refused([&] { DetailOf(s.machine, s.state, o.e); });
            s.state.playing = true, o.e.detail = nullptr;
            Expect(editor && s.wrong([&] { DetailOf(s.machine, s.state, o.e); }), "nor is the editor");
        }
        // Several of a kind have their own numbers.
        {
            std::vector<ScriptObject*> all;
            for (const char16_t* kind : { u"Acceleration", u"Orbit", u"SizeScaleByTime", u"SubUVMovie", u"Acceleration", u"Orbit", u"SizeScaleByTime", u"SubUVMovie" })
                all.push_back(&s.rule(kind));
            Emitter e = s.begun(s.emitter({ &s.detail(all) }), effect);
            bool ok = e.pushes == 2 && e.orbits == 2 && e.clocks == 2 && e.movies == 2 && !e.has_parameters;
            for (size_t i = 0; i < all.size(); i++)
                ok = ok && e.places.at(all[i]) == int32_t(i / 4);
            Expect(ok, "each rule has its own numbers in a particle");
        }
    }

    void Emitters(Stage& s)
    {
        ScriptObject& effect = s.component();
        Matrix& where = Field<Matrix>(s.machine, effect, u"LocalToWorld");
        const auto place = [&](const Vector& v, const Rotator& turn = {}) { where = Matrix::FromRotationAndOrigin(turn, v); };
        place({ 10, 0, 0 });
        const auto tick = [&](Emitter& e, float seconds, bool stop = false) { TickEmitter(s.machine, s.state, e, seconds, stop); };
        const auto count = [](const Emitter& e) { return int(e.particles.size()); };
        ScriptObject& engine = *s.state.engine;

        {
            ScriptObject& rules = s.usual(8, 1, { 0, 0, 16 }, 2);
            Emitter e = s.begun(rules, effect);
            const bool fresh = e.room == 10 && e.rounds == 0 && Near(e.place, { 10, 0, 0 }) && e.changed && !e.bounds.any && !e.halted && !e.mesh && s.whole(*s.of(rules, u"LODLevels", 0), u"PeakActiveParticles") == 10;
            e.changed = false;
            tick(e, 0.3125f); // two and a half
            Expect(fresh && count(e) == 2 && Same(e.unspawned, 0.5f) && e.changed && Same(e.seconds, 0.3125f) && Same(e.time, 0.3125f), "as many particles as its rate says, and what is left over");
            // The first began 0.1875 s ago, the second 0.0625 s; both fly for the whole frame after that.
            Expect(Near(e.particles[0].place, { 10, 0, 16 * 0.5f }) && Near(e.particles[0].old_place, { 10, 0, 16 * 0.1875f }) && Near(e.particles[1].place, { 10, 0, 16 * 0.375f }) && Same(e.particles[0].age, 0.5f) && Same(e.particles[1].age, 0.375f), "each since it is due");
            Expect(Near(e.bounds.low, { 9, -1, 5 }) && Near(e.bounds.high, { 11, 1, 9 }), "the space that they take");
            tick(e, 0.3125f);
            Expect(count(e) == 5 && Same(e.unspawned, 0) && Same(e.particles[2].old_place.z, 16 * 0.25f) && Same(e.particles[4].old_place.z, 0), "with what was left over");
            tick(e, 0.25f);
            Expect(count(e) == 7 && e.particles[0].age > 1, "they are still there when their time is over");
            tick(e, 0.125f);
            Expect(count(e) == 7 && Same(e.particles[0].age, 0.375f) && Same(e.particles[6].old_place.z, 0), "and gone in the next frame, where the last one takes their place");
            tick(e, 0.25f, true);
            const int left = count(e);
            e.halted = true, tick(e, 0.25f);
            Expect(left == 6 && count(e) == 4, "nothing new if it is stopped");
        }
        {
            // While it moves, the particles of a frame begin along its way.
            ScriptObject& rules = s.usual(4, 9);
            Emitter e = s.begun(rules, effect);
            place({ 18, 0, 0 });
            tick(e, 1);
            const bool along = count(e) == 4 && Near(e.particles[0].place, { 12, 0, 0 }) && Near(e.particles[1].place, { 14, 0, 0 }) && Near(e.particles[3].place, { 18, 0, 0 });
            place({ 18.5f, 0, 0 }), tick(e, 1);
            const bool near_by = count(e) == 8 && Near(e.particles[4].place, { 18.5f, 0, 0 });
            s.yes(effect, u"bJustAttached") = true, place({ 40, 0, 0 }), tick(e, 1);
            const bool jumped = Near(e.particles[8].place, { 40, 0, 0 }) && Near(e.old_place, { 40, 0, 0 });
            s.yes(effect, u"bJustAttached") = false, s.yes(s.needs(rules), u"bUseLocalSpace") = true, place({ 60, 5, 0 }, { 0, 16384, 0 }), tick(e, 1);
            Expect(along && near_by && jumped && Near(e.particles[12].place, {}), "an emitter that moves");
            e.particles.resize(1), e.particles[0].place = { 2, 0, 0 }, e.particles[0].size = e.particles[0].start_size = { 2, 4, -6 };
            tick(e, 0);
            Expect(Near(e.bounds.low, { 57, 4, -3 }) && Near(e.bounds.high, { 63, 10, 3 }), "the space of particles in its own space");
            place({ 10, 0, 0 });
        }
        {
            Particle frozen, stays, straight;
            for (Particle* p : { &frozen, &stays, &straight })
                p->start_velocity = { 1, 0, 0 }, p->start_spin = 2, p->turned = 6;
            frozen.flags = Particle::kFrozen, stays.flags = Particle::kStaysThere, straight.flags = Particle::kDoesNotTurn;
            Emitter e = s.begun(s.usual(0, 1), effect);
            e.particles = { frozen, stays, straight };
            tick(e, 1);
            Expect(Near(e.particles[0].place, {}) && Same(e.particles[0].turned, 6) && Near(e.particles[1].place, {}) && Same(e.particles[1].turned, 8 - 6.2831853f) && Near(e.particles[2].place, { 1, 0, 0 }) && Same(e.particles[2].turned, 6), "particles that stand still or do not turn");
        }
        {
            // How many there may be
            ScriptObject& rules = s.usual(0, 9);
            s.burst(rules, 0, 20);
            s.whole(rules, u"InitialAllocationCount") = 200;
            const bool most = s.begun(rules, effect).room == 100;
            s.whole(rules, u"InitialAllocationCount") = 7;
            Emitter e = s.begun(rules, effect);
            const bool given = e.room == 7;
            s.whole(rules, u"InitialAllocationCount") = 0;
            const bool as_before = s.begun(rules, effect).room == 100;
            int32_t& peak = s.whole(*s.of(rules, u"LODLevels", 0), u"PeakActiveParticles");
            peak = 12;
            const bool usual = s.begun(rules, effect).room == 12;
            tick(e, 0.01f);
            const bool grown = count(e) == 20 && e.room == 23 && peak == 23;
            peak = 0, e = s.begun(rules, effect), tick(e, 1);
            Expect(most && given && as_before && usual && grown && e.room == 23 && peak == 10, "room for more; a quick frame remembers how much");
            s.whole(engine, u"MaxParticleResize") = 22, e = s.begun(rules, effect), tick(e, 1);
            const bool too_many = count(e) == 0;
            s.whole(engine, u"MaxParticleResize") = 23, e = s.begun(rules, effect), tick(e, 1);
            const bool enough = count(e) == 20;
            s.whole(engine, u"MaxParticleResize") = 0;

            s.whole(engine, u"MaxParticleVertexMemory") = 1, s.whole(engine, u"MaxParticleSpriteCount") = 25, s.whole(engine, u"MaxParticleSubUVCount") = 15;
            s.fixed(s.spawns(rules), u"Rate", 10.0f), e = s.begun(rules, effect), tick(e, 1);
            const bool few = count(e) == 25;
            tick(e, 1);
            const bool full = count(e) == 25;
            s.byte(s.needs(rules), u"InterpolationMethod") = 1, e = s.begun(rules, effect), tick(e, 1);
            const bool fewer = count(e) == 15 && e.has_images;
            s.yes(effect, u"bSkipSpawnCountCheck") = true, e = s.begun(rules, effect), tick(e, 1);
            s.whole(engine, u"MaxParticleVertexMemory") = 0, s.yes(effect, u"bSkipSpawnCountCheck") = false;
            Expect(too_many && enough && few && full && fewer && count(e) == 30, "no more than the engine allows");
        }
        {
            ScriptObject& rules = s.usual(0, 9);
            s.burst(rules, 0.5f, 3), s.burst(rules, 1.5f, 40, 10);
            Emitter e = s.begun(rules, effect);
            tick(e, 0.25f);
            const bool early = count(e) == 0;
            tick(e, 0.25f), tick(e, 0.25f);
            const bool once = count(e) == 3;
            uint32_t seed = s.state.light_seed;
            const int32_t some = 10 + int32_t(std::floor(NextFraction(seed) * 30 + 0.5f));
            tick(e, 1);
            Expect(early && once && count(e) == 3 + some && some > 10, "many at once, or a number by chance");
            RewindEmitter(e), e.particles.clear(), tick(e, 0.5f);
            Expect(count(e) == 3 && Same(e.time, 0.5f) && Same(e.seconds, 0.5f), "and again from the start");
        }
        {
            // Rounds
            ScriptObject &rules = s.usual(0, 9), &needs = s.needs(rules);
            s.burst(rules, 0.25f, 1);
            s.real(needs, u"EmitterDuration") = 1, s.whole(needs, u"EmitterLoops") = 2;
            Emitter e = s.begun(rules, effect);
            tick(e, 0.75f);
            const bool first = count(e) == 1 && e.rounds == 0 && !IsDone(s.machine, s.state, e);
            tick(e, 0.75f);
            const bool second = count(e) == 2 && e.rounds == 1 && Same(e.time, 0.5f);
            tick(e, 0.75f), tick(e, 1);
            const bool over = count(e) == 2 && !IsDone(s.machine, s.state, e);
            e.particles.clear();
            const bool done = IsDone(s.machine, s.state, e);
            s.whole(needs, u"EmitterLoops") = 0;
            Expect(first && second && over && done && !IsDone(s.machine, s.state, e) && Same(e.duration, 1), "two rounds, or no end");
            Emitter rests;
            Expect(IsDone(s.machine, s.state, rests), "one that rests is done");

            s.yes(needs, u"bUseLegacyEmitterTime") = true, e = s.begun(rules, effect);
            tick(e, 0.75f), tick(e, 0.75f);
            const bool old_way = Same(e.time, 0.5f) && e.rounds == 1 && count(e) == 2;
            tick(e, 0.25f);
            const bool goes_on = Same(e.time, 0.75f) && e.rounds == 1;
            tick(e, 0.25f);
            Expect(old_way && goes_on && Same(e.time, 0) && e.rounds == 2, "the older way of counting time");
            s.yes(needs, u"bUseLegacyEmitterTime") = false;

            // A wait before each round, or before the first
            s.real(needs, u"EmitterDelay") = 0.5f, s.real(effect, u"EmitterDelay") = 0.25f, e = s.begun(rules, effect);
            const bool longer = Same(e.delay, 0.75f) && Same(e.duration, 1.75f);
            tick(e, 0.5f);
            const bool waits = count(e) == 0 && Same(e.time, 0.5f);
            tick(e, 0.5f);
            const bool comes = count(e) == 1;
            tick(e, 1);
            const bool again = count(e) == 1 && e.rounds == 1 && Same(e.time, 0.25f) && Same(e.duration, 1.75f);
            Expect(longer && waits && comes && again, "a wait before each round");
            s.yes(needs, u"bDelayFirstLoopOnly") = true, e = s.begun(rules, effect);
            tick(e, 1), tick(e, 1);
            const bool only_first = count(e) == 2 && e.rounds == 1 && Same(e.duration, 1) && Same(e.time, 0.25f);
            s.whole(needs, u"EmitterLoops") = 1, e = s.begun(rules, effect), tick(e, 1), tick(e, 1);
            Expect(only_first && Same(e.duration, 1.75f), "or only before the first");
            s.whole(needs, u"EmitterLoops") = 0;

            s.yes(needs, u"bDelayFirstLoopOnly") = false, s.yes(needs, u"bEmitterDelayUseRange") = s.yes(needs, u"bEmitterDurationUseRange") = true, s.real(needs, u"EmitterDelayLow") = 0.125f, s.real(needs, u"EmitterDurationLow") = 0.75f, s.real(effect, u"EmitterDelay") = 1;
            bool within = true;
            float least = 9, most = 0, short_one = 9, long_one = 0;
            for (int i = 0; i < 100; i++)
            {
                e = s.begun(rules, effect);
                const float own = e.duration - e.delay;
                within = within && e.delay >= 1.125f && e.delay < 1.51f && own >= 0.7499f && own < 1.01f;
                least = std::min(least, e.delay), most = std::max(most, e.delay), short_one = std::min(short_one, own), long_one = std::max(long_one, own);
            }
            Expect(within && least < 1.2f && most > 1.4f && short_one < 0.8f && long_one > 0.95f, "waits and rounds of a random length");
            const float was = e.duration;
            tick(e, 3);
            const bool same = e.duration == was;
            s.yes(needs, u"bDurationRecalcEachLoop") = true, tick(e, 3);
            Expect(same && e.duration != was, "which may be drawn anew for each");
            s.real(effect, u"EmitterDelay") = 0;
        }
        {
            // Levels of detail
            ScriptObject &fine = s.detail({}, 0), &coarse = s.detail({}, 0), &rules = s.emitter({ &fine, &coarse });
            s.burst(rules, 0.25f, 5), s.burst(rules, 0.25f, 2, -1, 1), s.burst(rules, 2, 1, -1, 1);
            s.real(s.needs(rules, 1), u"EmitterDuration") = 8, s.real(s.needs(rules, 0), u"EmitterDuration") = 6, s.yes(s.needs(rules, 1), u"bKillOnCompleted") = s.yes(s.needs(rules, 1), u"bKillOnDeactivate") = true;
            Emitter e = s.begun(rules, effect);
            const bool first = e.duration == 6 && !e.ends_when_done && !e.ends_when_stopped && e.durations == std::vector<float>{ 6, 8 } && e.burst.size() == 2 && e.burst[1].size() == 2;
            SetDetail(s.machine, e, 1, false);
            const bool quick = e.detail == &coarse && e.detail_level == 1 && e.duration == 8 && !e.ends_when_done;
            e.time = 1, SetDetail(s.machine, e, 1, true);
            const bool whole = e.ends_when_done && e.ends_when_stopped && e.burst[1] == std::vector<bool>{ true, false };
            SetDetail(s.machine, e, 2, true);
            const bool back = e.detail == &fine && e.detail_level == 0 && e.burst[0] == std::vector<bool>{ true };
            Emitter rests;
            SetDetail(s.machine, rests, 1, true);
            Expect(first && quick && whole && back && !rests.detail, "another level of detail does not throw out what has been");
            s.byte(s.needs(rules, 1), u"InterpolationMethod") = 2, s.byte(s.needs(rules), u"SortMode") = 3, s.in(s.needs(rules), u"Material") = &rules, s.whole(s.needs(rules), u"RandomImageChanges") = 0;
            e = s.begun(rules, effect);
            Expect(e.has_images && e.sort_mode == 3 && e.material == &rules && s.real(s.needs(rules), u"RandomImageTime") == 1, "what the picture needs to know");
        }
        {
            // Rules that are switched off, or work only at one time
            ScriptObject &pull = s.rule(u"Acceleration"), &age = s.rule(u"SizeMultiplyLife"), &last = s.rule(u"SubUV");
            s.fixed(pull, u"Acceleration", Vector{ 1, 0, 0 }), s.fixed(age, u"LifeMultiplier", Vector{ 2, 2, 2 }), s.yes(age, u"MultiplyX") = true;
            ScriptObject& rules = s.emitter({ &s.detail({ &pull, &age, &last }) });
            Emitter e = s.begun(rules, effect);
            const auto after = [&](ScriptObject& off, const char16_t* what) {
                s.yes(off, what) = false;
                e.particles = { s.particle(e) }, e.particles[0].size = e.particles[0].start_size = { 1, 1, 1 }, e.particles[0].pushes[0] = { 1, 0, 0 };
                tick(e, 1);
                s.yes(off, what) = true;
                return Vector{ e.particles[0].velocity.x, e.particles[0].size.x, 0 };
            };
            const bool each = Near(after(pull, u"bEnabled"), { 0, 2, 0 }) && Near(after(age, u"bUpdateModule"), { 1, 1, 0 });
            s.yes(last, u"bFinalUpdateModule") = true;
            Expect(each && s.refused([&] { tick(e, 1); }), "rules that are switched off; one that comes last is not written");
            s.yes(last, u"bFinalUpdateModule") = s.yes(pull, u"bEnabled") = false;
            ForceSpawn(s.machine, s.state, e, 1, 1, 0, {}, {});
            Expect(Near(e.particles.back().velocity, {}) && Near(e.particles.back().size, {}), "nor do they count at the start");
        }
        {
            ScriptObject& rules = s.usual(0, 9, { 0, 0, 8 });
            Emitter e = s.begun(rules, effect);
            ForceSpawn(s.machine, s.state, e, 1, 0, 0, { 1, 2, 3 }, {});
            const bool none = count(e) == 0;
            ForceSpawn(s.machine, s.state, e, 1, 2, 1, { 1, 2, 3 }, { 4, 0, 0 });
            Expect(none && count(e) == 3 && Near(e.particles[0].old_place, { 1, 2, 3 }) && Near(e.particles[0].velocity, { 4, 0, 8 }) && Near(e.particles[0].place, { 5, 2, 11 }) && Near(e.particles[1].place, { 3, 2, 7 }) && Near(e.particles[2].place, { 1, 2, 3 }), "particles that somebody asks for");
            s.whole(engine, u"MaxParticleResize") = 1;
            ForceSpawn(s.machine, s.state, e, 1, 20, 0, {}, {});
            const bool no_room = count(e) == 3;
            s.whole(engine, u"MaxParticleResize") = 0, place({ 20, 0, 0 }), tick(e, 0), ForceSpawn(s.machine, s.state, e, 1, 2, 0, { 100, 0, 0 }, {});
            Expect(no_room && Near(e.particles[3].old_place, { 95, 0, 0 }) && Near(e.particles[4].old_place, { 100, 0, 0 }), "on its way too, if there is room");
            place({ 10, 0, 0 });
        }
        {
            // Circles
            ScriptObject &one = s.rule(u"Orbit"), &two = s.rule(u"Orbit"), &rules = s.emitter({ &s.detail({ &one, &two }) });
            Emitter e = s.begun(rules, effect);
            const auto runs = [&](uint8_t first, uint8_t second, const ParticleOrbit& a, const ParticleOrbit& b, float seconds = 1) {
                s.byte(one, u"ChainMode") = first, s.byte(two, u"ChainMode") = second;
                e.particles = { s.particle(e), s.particle(e) }, e.particles[0].orbits = e.particles[1].orbits = { a, b }, e.particles[1].flags = Particle::kFrozen;
                tick(e, seconds);
                return e.particles[0].orbits[1];
            };
            const auto orbit = [](const Vector& offset, const Vector& turned, const Vector& rate = {}) { return ParticleOrbit{ offset, {}, turned, rate, {}, {} }; };
            const ParticleOrbit sum = runs(0, 0, orbit({ 1, 0, 0 }, {}), orbit({ 2, 0, 0 }, { 0, 0, 0.125f }, { 0, 0, 0.125f }));
            Expect(Near(sum.offset, { 0, 3, 0 }) && Near(sum.turned, { 0, 0, 0.25f }) && Near(e.bounds.low, { -3, -3, -3 }) && Near(e.bounds.high, { 3, 3, 3 }), "circles that add up, and their space");
            Expect(Near(e.particles[1].orbits[1].offset, { 2, 0, 0 }), "not of a frozen particle");
            const ParticleOrbit product = runs(0, 1, orbit({ 2, 0, 0 }, { 0, 0, 0.5f }), orbit({ 3, 1, 1 }, { 1, 1, 0.5f }));
            Expect(Near(product.offset, { 0, 6, 0 }) && Near(product.turned, { 0, 0, 0.25f }), "that multiply");
            const ParticleOrbit chain = runs(2, 2, orbit({ 5, 0, 0 }, { 0, 0, 0.25f }), orbit({ 1, 0, 0 }, { 0, 0, 0.25f }));
            Expect(Near(chain.offset, { -1, 5, 0 }), "one around the other");
            const ParticleOrbit still = runs(2, 2, orbit({ 5, 0, 0 }, {}), orbit({ 1, 0, 0 }, { 0, 0, 0 }));
            Expect(Near(still.offset, { 6, 0, 0 }), "that do not turn");
            const ParticleOrbit both = runs(0, 2, orbit({ 5, 0, 0 }, { 0, 0, 0.25f }), orbit({ 1, 0, 0 }, { 0, 0, 0.5f }));
            Expect(Near(both.offset, { -1, 0, 0 }), "a chain that starts anew");
            s.yes(two, u"bEnabled") = false;
            const ParticleOrbit off = runs(0, 0, orbit({ 1, 0, 0 }, {}), orbit({ 2, 0, 0 }, {}));
            const ParticleOrbit off_chain = runs(2, 2, orbit({ 5, 0, 0 }, {}), orbit({ 1, 0, 0 }, {}));
            s.yes(two, u"bEnabled") = true;
            const ParticleOrbit tilted = runs(0, 0, orbit({ 0, 1, 2 }, { 0.25f, 0, 0 }), orbit({}, {}));
            Expect(Near(off.offset, { 1, 0, 0 }) && Near(off_chain.offset, { 5, 0, 0 }) && std::fabs(tilted.offset.x) < 0.001f && Same(std::fabs(tilted.offset.y), 2) && Same(std::fabs(tilted.offset.z), 1), "one that is switched off, and one about another axis");
            Expect(Near(e.particles[0].orbits[0].before, {}), "what was drawn last is kept");
            tick(e, 1);
            Expect(Near(e.particles[0].orbits[0].before, { 0, 1, 2 }), "for each circle but the last");
        }
        {
            // Meshes
            ScriptObject &mesh = s.rule(u"TypeDataMesh"), &form = s.make(u"Object"), &rate = s.rule(u"MeshRotationRate"), &flies = s.rule(u"Velocity"), &size = s.rule(u"Size");
            s.in(mesh, u"Mesh") = &form, s.yes(mesh, u"bAllowMotionBlur") = true;
            s.fixed(rate, u"StartRotationRate", Vector{ 0, 0, 0.25f }), s.fixed(flies, u"StartVelocity", Vector{ 0, 10, 0 }), s.fixed(flies, u"StartVelocityRadial", 0.0f), s.fixed(size, u"StartSize", Vector{ 2, 2, 2 });
            ScriptObject &detail = s.detail({ &rate, &flies, &size }, 1), &rules = s.emitter({ &detail });
            s.in(detail, u"TypeDataModule") = &mesh;
            Emitter e = s.begun(rules, effect);
            Expect(e.mesh == &mesh && e.mesh_turns && s.refused([&] { tick(e, 1); }), "a mesh whose form nobody knows");
            s.state.meshes[&form].bounds = { { { 5, 0, 0 }, { 1, 2, 3 } }, 4 };
            e = s.begun(rules, effect), tick(e, 1), tick(e, 1);
            Expect(count(e) == 2 && e.meshes == 2 && e.particles[1].mesh_number == 1 && Near(e.particles[0].mesh_turned, { 0, 0, 180 }) && Near(e.particles[0].mesh_spin, { 0, 0, 90 }) && Near(e.particles[1].mesh_turned, { 0, 0, 90 }), "meshes that turn");
            Expect(Near(e.bounds.low, { 8, 10 - 4, -6 }) && Near(e.bounds.high, { 12, 20 + 4, 6 }), "and their space");
            e.particles[0].flags = Particle::kDoesNotTurn, s.yes(effect, u"bWarmingUp") = true, tick(e, 1);
            Expect(Near(e.particles[0].mesh_turned, { 0, 0, 180 }) && Near(e.particles[1].mesh_turned, { 0, 0, 180 }) && !e.bounds.any, "nobody needs their space while the effect warms up");
            s.yes(effect, u"bWarmingUp") = false;
            const auto nose = [&](const Vector& v) {
                s.byte(s.needs(rules), u"ScreenAlignment") = 2, s.fixed(flies, u"StartVelocity", v), s.fixed(rate, u"StartRotationRate", Vector{}), e = s.begun(rules, effect);
                ForceSpawn(s.machine, s.state, e, 1, 1, 0, {}, {});
                return e.particles[0].mesh_turned;
            };
            Expect(Near(nose({ 0, 5, 0 }), { 0, 0, 90 }, 0.1f) && Near(nose({ 0, 0, 5 }), { 0, 90, 0 }, 0.1f) && Near(nose({ 3, 0, 0 }), {}) && Near(nose({ 1, 1, 0 }), { 0, 0, 45 }, 0.1f) && Near(nose({ 0, 0, 0 }), {}) && Near(nose({ -1, 1, 0 }), { 0, 0, 135 }, 0.1f), "with their noses first");
            const Vector back = nose({ -4, 0, 0 });
            const Matrix m = Matrix::FromRotationAndOrigin({ int32_t(back.y * 65536 / 360), int32_t(back.z * 65536 / 360), int32_t(back.x * 65536 / 360) }, {});
            Expect(Near(Vector{ m.m[0][0], m.m[0][1], m.m[0][2] }, { -1, 0, 0 }), "also straight back");
            e.particles[0].start_velocity = { 0, 5, 0 }, e.particles[0].velocity = { 0, 5, 0 }, tick(e, 1);
            const bool follows = Near(e.particles[0].mesh_turned, { 0, 0, 90 }, 0.1f);
            s.byte(s.needs(rules), u"ScreenAlignment") = 0, s.yes(rate, u"bEnabled") = true;
            ScriptObject& plain = s.detail({ &flies });
            s.in(plain, u"TypeDataModule") = &mesh;
            Expect(follows && !s.begun(s.emitter({ &plain }), effect).mesh_turns, "in every frame");
        }
        {
            ScriptObject &beam = s.detail(), &tells = s.detail(), &hears = s.detail(), &comes = s.detail(), &empty = s.detail();
            s.in(beam, u"TypeDataModule") = &s.rule(u"TypeDataAnimTrail"), s.in(tells, u"EventGenerator") = &empty, s.put(hears, u"EventReceiverModules", empty), s.put(comes, u"SpawningModules", empty), s.in(empty, u"RequiredModule") = nullptr;
            for (ScriptObject* d : { &beam, &tells, &hears, &comes })
                Expect(s.refused([&] { s.begun(s.emitter({ d }), effect); }), "what is not written says so");
            Expect(s.wrong([&] { s.begun(s.emitter({ &empty }), effect); }), "an emitter needs its rules");
            Emitter e;
            ScriptObject* const was = std::exchange(s.state.engine, nullptr);
            const bool none = s.wrong([&] { s.begun(s.usual(1, 1), effect); });
            s.state.engine = was;
            Expect(none, "and an engine");
        }
        {
            Extremes a, b;
            a.Add(b);
            const bool nothing = !a.any && !a.In(where).any;
            b.Add(Vector{ 1, 5, -3 }), b.Add(Vector{ 4, 2, 3 }), a.Add(b), a.Add(Extremes{});
            const bool first = a.any && Near(a.low, { 1, 2, -3 }) && Near(a.high, { 4, 5, 3 });
            Extremes c;
            c.Add(Vector{ -1, 3, 9 }), a.Add(c);
            const bool two = Near(a.low, { -1, 2, -3 }) && Near(a.high, { 4, 5, 9 });
            const auto holds = [&](float x, float y, float z) { return a.Holds({ x, y, z }); };
            Expect(nothing && first && two && holds(0, 3, 0) && !holds(-1, 3, 0) && !holds(4, 3, 0) && !holds(0, 2, 0) && !holds(0, 5, 0) && !holds(0, 3, -3) && !holds(0, 3, 9), "the space of several");
        }
    }

    void Effects(Stage& s)
    {
        ScriptObject &cart = *s.cart, &info = *s.info;
        const auto emitters = [&](ScriptObject& c) -> std::vector<std::unique_ptr<Emitter>>& { return ParticlesOf(s.state).emitters[&c]; };
        const auto count = [&](ScriptObject& c, size_t i = 0) { return i < emitters(c).size() && emitters(c)[i] ? int(emitters(c)[i]->particles.size()) : -1; };
        const auto tick = [&](ScriptObject& c, float seconds) { TickEffect(s.machine, s.state, c, seconds); };
        const auto drawn = [&](ScriptObject& c) { return s.raw(c, u"SceneInfo").Get<int32_t>(u"Dummy") != 0; };
        const auto around = [&](ScriptObject& c) { return Field<MeshBounds>(s.machine, c, u"Bounds"); };
        // An effect on an actor
        const auto on = [&](ScriptObject& actor, ScriptObject* system) -> ScriptObject& {
            ScriptObject& c = s.component();
            s.in(c, u"Template") = system;
            AttachToActor(s.machine, s.state, actor, &c);
            return c;
        };
        std::vector<ScriptObject*> ended;
        s.machine.Register(u"Engine.EmitterPool.OnParticleSystemFinished", [&](NativeCall& call) { ended.push_back(call.Get<ScriptObject*>(0)); });
        ScriptObject& listener = s.actor(u"EmitterPool");
        const auto listen = [&](ScriptObject& c) { Field<ScriptDelegate>(s.machine, c, u"__OnSystemFinished__Delegate") = { &listener, s.name(u"OnParticleSystemFinished") }; };

        {
            ScriptObject &system = s.system({ &s.usual(8, 1, { 0, 0, 16 }, 2), &s.emitter({}), &s.usual(4, 1) }), &c = s.component();
            s.real(system, u"SecondsBeforeInactive") = 0, s.whole(c, u"LODLevel") = -1;
            s.in(c, u"Template") = &system, s.yes(c, u"bWasCompleted") = true;
            AttachToActor(s.machine, s.state, cart, &c);
            Expect(s.yes(c, u"bAttached") && s.yes(c, u"bIsActive") && emitters(c).size() == 3 && emitters(c)[0] && !emitters(c)[1] && emitters(c)[2] && s.whole(c, u"LODLevel") == 0 && s.yes(c, u"bJustAttached") && !s.yes(c, u"bWasCompleted") && drawn(c),
                "an effect that begins when it enters the world");
            Expect(s.yes(c, u"bLODUpdatePending") && s.real(c, u"LastRenderTime") == 50 && Near(around(c).box.centre, { 100, 0, 0 }), "and is where its actor is");
            tick(c, 0.25f);
            const bool two = count(c) == 2 && count(c, 2) == 1 && !s.yes(c, u"bJustAttached") && Same(s.real(c, u"AccumTickTime"), 0.25f) && !s.yes(c, u"bLODUpdatePending");
            Expect(two && Near(s.at(c, u"PartSysVelocity"), { 400, 0, 0 }) && Near(s.at(c, u"OldPosition"), { 100, 0, 0 }), "it throws out particles, and knows how fast it is");
            // From the one that stands still at 100, 0, 0 to the highest at 6, with half of 2 around it, and a tenth more
            Expect(Near(around(c).box.centre, { 100, 0, 3.5f }) && Near(around(c).box.extent, { 1.1f, 1.1f, 3.85f }) && Same(around(c).radius, std::sqrt(2 * 1.21f + 3.85f * 3.85f)), "the space around it grows with them");
            s.real(cart, u"CustomTimeDilation") = 0.5f, s.real(c, u"CustomTimeDilation") = 4, tick(c, 0.125f);
            const bool faster = count(c) == 4 && Same(s.real(c, u"AccumTickTime"), 0.5f);
            s.real(cart, u"CustomTimeDilation") = s.real(c, u"CustomTimeDilation") = 1;
            Expect(faster, "time may run differently for it");
            s.call(c, u"SetStopSpawning", int32_t(0), true), tick(c, 0.125f);
            const bool one = count(c) == 4 && count(c, 2) == 2;
            s.call(c, u"SetStopSpawning", int32_t(-1), true), tick(c, 0.125f);
            const bool none = count(c) == 4 && count(c, 2) == 2;
            s.call(c, u"SetStopSpawning", int32_t(-1), false), tick(c, 0.125f);
            Expect(one && none && count(c) == 5 && count(c, 2) == 3, "a script stops one of its emitters, or all");
            s.named(*s.of(system, u"Emitters", 2), u"EmitterName") = s.name(u"Smoke");
            s.call(c, u"KillParticlesInEmitter", s.name(u"Smoke"));
            const bool smoke = count(c) == 5 && count(c, 2) == 0;
            s.call(c, u"KillParticlesForced");
            Expect(smoke && count(c) == 0, "or takes its particles away");
            s.call(c, u"RewindEmitterInstance", int32_t(0)), s.call(c, u"RewindEmitterInstance", int32_t(1)), s.call(c, u"RewindEmitterInstance", int32_t(9));
            const bool first = emitters(c)[0]->seconds == 0 && emitters(c)[2]->seconds > 0;
            s.call(c, u"RewindEmitterInstances");
            Expect(first && emitters(c)[2]->seconds == 0, "or starts them again");

            // It stops, and is over with its last particle.
            listen(c), tick(c, 0.25f), s.call(c, u"DeactivateSystem");
            const bool stops = s.yes(c, u"bSuppressSpawning") && s.yes(c, u"bWasDeactivated") && s.yes(c, u"bIsActive");
            tick(c, 0.5f);
            const bool still = count(c) == 2 && ended.empty() && !s.yes(c, u"bWasCompleted");
            tick(c, 0.5f), tick(c, 0.1f);
            Expect(stops && still && ended == std::vector<ScriptObject*>{ &c } && s.yes(c, u"bWasCompleted") && !s.yes(c, u"bIsActive") && emitters(c)[0]->rules == nullptr && emitters(c)[0]->effect == nullptr, "it stops, ends with its last particle, and says so");
            tick(c, 0.1f);
            Expect(ended.size() == 1 && count(c) == 0, "once");
            s.call(c, u"SetActive", true);
            const bool again = s.yes(c, u"bIsActive") && emitters(c)[0]->rules && !s.yes(c, u"bWasDeactivated") && !s.yes(c, u"bSuppressSpawning") && !s.yes(c, u"bWasCompleted");
            tick(c, 0.25f);
            Expect(again && count(c) == 2, "it begins again");
            s.call(c, u"SetActive", true);
            const bool goes_on = count(c) == 2 && emitters(c)[0]->seconds > 0;
            s.call(c, u"SetActive", false);
            const bool off = s.yes(c, u"bWasDeactivated");
            s.real(c, u"LastRenderTime") = 0, s.call(c, u"SetActive", false);
            Expect(goes_on && off && s.real(c, u"LastRenderTime") == 0, "nothing happens if it is as wanted");
            s.yes(c, u"bResetOnDetach") = true, DetachFromAny(s.machine, s.state, c);
            Expect(!s.yes(c, u"bAttached") && !drawn(c) && !s.yes(c, u"bIsActive") && !emitters(c)[0]->rules, "it leaves the world, and what goes on begins anew then");
        }
        {
            // An end of its own, for each emitter
            ScriptObject &one = s.usual(0, 0.5f), &two = s.usual(0, 1);
            for (ScriptObject* e : { &one, &two })
                s.burst(*e, 0, 1), s.whole(s.needs(*e), u"EmitterLoops") = 1;
            ScriptObject &system = s.system({ &one, &two }), &c = on(cart, &system);
            s.call(c, u"SetKillOnCompleted", int32_t(0), true), s.call(c, u"SetKillOnCompleted", int32_t(7), true), listen(c), ended.clear();
            tick(c, 0.25f), tick(c, 0.5f), tick(c, 0.125f);
            const bool first = emitters(c).size() == 2 && !emitters(c)[0] && emitters(c)[1] && ended.empty();
            tick(c, 0.5f), tick(c, 0.25f);
            Expect(first && ended.size() == 1 && emitters(c)[1], "emitters that end by themselves");
            s.yes(c, u"bIsCachedInPool") = true, ActivateEffect(s.machine, s.state, c, false);
            const bool back = emitters(c)[0] && emitters(c)[1];
            tick(c, 0.25f), tick(c, 2), tick(c, 0.25f);
            Expect(back && ended.size() == 2 && !s.yes(c, u"bAttached") && s.yes(c, u"HiddenGame") && s.yes(c, u"bIsActive"), "one of a pool leaves the world instead");
            ScriptObject& d = on(cart, &system);
            s.call(d, u"SetKillOnDeactivate", int32_t(1), true), s.call(d, u"DeactivateSystem");
            const bool gone = emitters(d)[0] && !emitters(d)[1];
            s.byte(d, u"ReplayState") = 1, tick(d, 0.25f), tick(d, 1), tick(d, 0.25f);
            const bool replayed = !s.yes(d, u"bWasCompleted");
            s.byte(d, u"ReplayState") = 0, tick(d, 0.25f);
            Expect(gone && replayed && s.yes(d, u"bWasCompleted"), "emitters that go when it stops; one that is played back does not end");
            listener.pending_kill = true, Field<ScriptDelegate>(s.machine, d, u"__OnSystemFinished__Delegate") = { &listener, s.name(u"OnParticleSystemFinished") };
            ActivateEffect(s.machine, s.state, d, false), tick(d, 0.25f), tick(d, 2), tick(d, 0.25f);
            listener.pending_kill = false;
            Expect(s.yes(d, u"bWasCompleted") && ended.size() == 2, "nobody is told who is gone");
        }
        {
            // Who is not there, and what cannot be seen
            ScriptObject &system = s.system({ &s.usual(8, 1) }), &c = s.component();
            ActivateEffect(s.machine, s.state, c, true);
            const bool empty = s.yes(c, u"bIsActive") && s.yes(c, u"bJustAttached") && emitters(c).empty() && s.yes(c, u"bNeedsUpdateTransform");
            tick(c, 1);
            Expect(empty && s.real(c, u"AccumTickTime") == 0, "without a template nothing happens");
            ScriptObject& fine = s.component();
            s.in(fine, u"Template") = &system, s.byte(fine, u"DetailMode") = 3;
            AttachToActor(s.machine, s.state, cart, &fine);
            const bool too_fine = !s.yes(fine, u"bIsActive") && emitters(fine).empty() && !drawn(fine);
            s.byte(fine, u"DetailMode") = 2, ActivateEffect(s.machine, s.state, fine, false);
            const bool shown = emitters(fine).size() == 1 && drawn(fine);
            s.byte(fine, u"DetailMode") = 3, tick(fine, 1);
            const bool stopped = s.yes(fine, u"bWasDeactivated") && s.real(fine, u"AccumTickTime") == 0;
            s.real(fine, u"LastRenderTime") = 0, s.yes(fine, u"bIsActive") = false, tick(fine, 1);
            Expect(too_fine && shown && stopped && s.real(fine, u"LastRenderTime") == 0, "too fine a detail is left out");
            ScriptObject& hidden = s.actor();
            s.yes(hidden, u"bHidden") = true;
            ScriptObject &a = on(hidden, &system), &b = s.component();
            const bool unseen = emitters(a).empty() && !drawn(a);
            s.in(b, u"Template") = &system, s.yes(b, u"bIgnoreOwnerHidden") = true, AttachToActor(s.machine, s.state, hidden, &b);
            ScriptObject& shadow = s.component();
            s.in(shadow, u"Template") = &system, s.yes(shadow, u"bCastHiddenShadow") = true, AttachToActor(s.machine, s.state, hidden, &shadow);
            ScriptObject& off = s.component();
            s.in(off, u"Template") = &system, s.yes(off, u"HiddenGame") = true, AttachToActor(s.machine, s.state, cart, &off);
            Expect(unseen && emitters(b).size() == 1 && drawn(b) && emitters(shadow).size() == 1 && emitters(off).empty() && !drawn(off), "nobody sees those of a hidden actor, unless they say otherwise");
            ScriptObject& like = s.component();
            s.in(like, u"Template") = &system, like.is_template = true;
            ActivateEffect(s.machine, s.state, like, false), DeactivateEffect(s.machine, s.state, like), ResetEffect(s.machine, s.state, like);
            const bool pattern = !s.yes(like, u"bIsActive") && !s.yes(like, u"bWasDeactivated") && s.in(like, u"Template") == &system;
            ScriptObject& inside = s.component();
            s.in(inside, u"Outer") = &like, SetEffectTemplate(s.machine, s.state, inside, &system);
            Expect(pattern && s.in(inside, u"Template") == &system && emitters(inside).empty() && !s.yes(inside, u"bIsActive"), "one that is only there to be copied does nothing");

            s.byte(info, u"NetMode") = 1;
            ScriptObject& d = on(cart, &system);
            tick(d, 1);
            const bool serves = count(d) == 0;
            s.yes(d, u"bUpdateOnDedicatedServer") = true, tick(d, 1);
            s.byte(info, u"NetMode") = 0;
            Expect(serves && count(d) == 8, "a server without a picture needs none");
            s.yes(d, u"bIsActive") = s.yes(d, u"bAutoActivate") = false, tick(d, 1);
            const bool rests = count(d) == 8;
            s.yes(d, u"bAutoActivate") = true, tick(d, 0.5f);
            Expect(rests && s.real(d, u"AccumTickTime") == 1.5f, "one that rests does not go on");

            // Unseen for a while
            ScriptObject& e = on(cart, &system);
            s.real(e, u"SecondsBeforeInactive") = 1, s.real(e, u"LastRenderTime") = 48.5f, s.real(system, u"SecondsBeforeInactive") = 0.5f, s.put(e, u"SpawnEvents", int32_t(1)), s.put(e, u"KismetEvents", int32_t(1));
            tick(e, 0.75f);
            const bool young = !s.yes(e, u"bForcedInActive") && s.list(e, u"SpawnEvents").count == 0 && s.list(e, u"KismetEvents").count == 0;
            tick(e, 0.75f), s.put(e, u"DeathEvents", int32_t(1)), s.put(e, u"CollisionEvents", int32_t(1)), s.put(e, u"KismetEvents", int32_t(1));
            tick(e, 0.75f);
            const bool sleeps = s.yes(e, u"bForcedInActive") && Same(s.real(e, u"AccumTickTime"), 1.5f) && s.list(e, u"DeathEvents").count == 0 && s.list(e, u"CollisionEvents").count == 0 && s.list(e, u"KismetEvents").count == 0;
            s.real(system, u"SecondsBeforeInactive") = 2, tick(e, 0.25f);
            const bool longer = !s.yes(e, u"bForcedInActive") && Same(s.real(e, u"AccumTickTime"), 1.75f);
            s.real(system, u"SecondsBeforeInactive") = 0, s.real(e, u"LastRenderTime") = 49.5f, tick(e, 0.25f);
            Expect(young && sleeps && longer && !s.yes(e, u"bForcedInActive"), "one that nobody has seen for a while sleeps");
        }
        {
            // A wait, and time that has passed before anybody sees it
            ScriptObject &system = s.system({ &s.usual(8, 9) }), &c = s.component();
            s.real(system, u"Delay") = 0.5f, s.in(c, u"Template") = &system;
            AttachToActor(s.machine, s.state, cart, &c), tick(c, 0.25f);
            const bool waits = s.real(c, u"EmitterDelay") == 0.5f && Same(emitters(c)[0]->delay, 0.5f);
            s.yes(system, u"bUseDelayRange") = true, s.real(system, u"DelayLow") = 0.25f;
            float least = 9, most = 0;
            for (int i = 0; i < 100; i++)
                ActivateEffect(s.machine, s.state, c, false), least = std::min(least, s.real(c, u"EmitterDelay")), most = std::max(most, s.real(c, u"EmitterDelay"));
            Expect(waits && least >= 0.25f && least < 0.3f && most > 0.45f && most <= 0.501f, "a wait, also by chance");
            ScriptObject &warm = s.system({ &s.usual(10, 9) }), &d = s.component();
            s.real(warm, u"WarmupTime") = 1, s.yes(warm, u"bSkipSpawnCountCheck") = true, s.in(d, u"Template") = &warm;
            AttachToActor(s.machine, s.state, cart, &d);
            // Steps of 0.032: 32 of them until a second has passed
            Expect(count(d) == 10 && Same(emitters(d)[0]->seconds, 1.024f) && s.real(d, u"WarmupTime") == 0 && !s.yes(d, u"bWarmingUp") && !s.yes(d, u"bSkipUpdateDynamicDataDuringTick") && s.yes(d, u"bSkipSpawnCountCheck") && s.real(d, u"AccumTickTime") == 0 && s.real(d, u"AccumLODDistanceCheckTime") == 0,
                "one that has been running for a while when it begins");
        }
        {
            // Another template
            ScriptObject &system = s.system({ &s.usual(8, 9) }), &other = s.system({ &s.usual(2, 9), &s.usual(4, 9) }), &c = on(cart, &system);
            tick(c, 0.5f);
            s.put(c, u"SMComponents", cart);
            s.call(c, u"SetTemplate", &other);
            const bool two = emitters(c).size() == 2 && s.in(c, u"Template") == &other && s.yes(c, u"bIsActive") && count(c) == 0 && s.list(c, u"SMComponents").count == 0;
            tick(c, 0.5f);
            const bool runs = count(c) == 1 && count(c, 1) == 2;
            s.call(c, u"SetTemplate", &other);
            const bool same = emitters(c).size() == 2 && emitters(c)[0]->rules == s.of(other, u"Emitters", 0) && emitters(c)[0]->seconds == 0;
            s.call(c, u"SetTemplate", static_cast<ScriptObject*>(nullptr));
            Expect(two && runs && same && emitters(c).empty() && !s.in(c, u"Template") && !s.yes(c, u"bIsActive") && !s.yes(c, u"bAcceptsLights"), "another template");
            s.yes(c, u"bAutoActivate") = false;
            s.call(c, u"SetTemplate", &system);
            Expect(!s.yes(c, u"bIsActive") && emitters(c).size() == 1, "one that does not begin by itself is only prepared");
            // The template changes while it plays.
            s.yes(c, u"bAutoActivate") = true, ActivateEffect(s.machine, s.state, c, false), tick(c, 0.5f);
            Emitter* const before = emitters(c)[0].get();
            before->halted = true, s.put(system, u"Emitters", s.usual(3, 1)), s.put(system, u"Emitters", nullptr), ActivateEffect(s.machine, s.state, c, false);
            const bool more = emitters(c).size() == 3 && emitters(c)[0].get() == before && !before->halted && before->seconds == 0 && emitters(c)[1] && !emitters(c)[2];
            s.list(system, u"Emitters").count = 1, ActivateEffect(s.machine, s.state, c, false);
            Expect(more && emitters(c).size() == 3 && emitters(c)[0] && !emitters(c)[1], "emitters that are added to it or taken away");

            ScriptObject &like = s.component(), &copy = s.component();
            s.real(like, u"SecondsBeforeInactive") = 7, s.in(like, u"Template") = &other, s.yes(like, u"bAutoActivate") = false;
            s.in(copy, u"ObjectArchetype") = &like, s.in(copy, u"Template") = &system, AttachToActor(s.machine, s.state, cart, &copy);
            s.call(copy, u"ResetToDefaults");
            Expect(!s.yes(copy, u"bAttached") && s.real(copy, u"SecondsBeforeInactive") == 7 && s.in(copy, u"Template") == &other && !s.yes(copy, u"bAutoActivate") && emitters(copy).empty(), "as it was made");
            s.in(copy, u"ObjectArchetype") = nullptr;
            const bool none = s.refused([&] { ResetEffect(s.machine, s.state, copy); });
            s.in(copy, u"ObjectArchetype") = &cart;
            Expect(none && s.refused([&] { ResetEffect(s.machine, s.state, copy); }), "which it must know");
        }
        {
            // Levels of detail
            ScriptObject &a = s.detail({}, 8), &b = s.detail({}, 4), &c0 = s.detail({}, 2), &coarse = s.detail({}, 8);
            ScriptObject &system = s.system({ &s.emitter({ &a, &b, &c0 }), &s.emitter({ &coarse }) }), &far = s.actor(u"PlayerController"), &near_by = s.actor(u"PlayerController"), &machine_only = s.actor(u"Controller"), &camera = s.actor(u"Camera");
            for (const float d : { 0.0f, 100.0f, 400.0f })
                s.put(system, u"LODDistances", d);
            ScriptObject& c = s.component();
            s.in(c, u"Template") = &system;
            const auto level = [&](const Vector& v) { return s.call(c, u"DetermineLODLevelForLocation", v).Get<int32_t>(); };
            const bool nobody = level({}) == 2;
            s.in(info, u"ControllerList") = &machine_only, s.in(machine_only, u"NextController") = &far, s.in(far, u"NextController") = &near_by;
            s.in(far, u"Player") = s.in(near_by, u"Player") = &s.make(u"LocalPlayer"), s.at(far, u"Location") = { 1000, 0, 0 }, s.at(near_by, u"Location") = { 0, 300, 0 };
            const bool own = level({}) == 1;
            s.in(near_by, u"PlayerCamera") = &camera, s.raw(camera, u"LastFrameCameraCache").Inside(u"POV").Get<Vector>(u"Location") = { 0, 0, 50 };
            const bool by_camera = level({}) == 0 && level({ 0, 0, 150 }) == 1 && level({ 0, 0, 449 }) == 1 && level({ 0, 0, 450 }) == 2;
            s.in(near_by, u"Player") = &s.make(u"Player");
            const bool elsewhere = level({}) == 2;
            s.in(near_by, u"Player") = s.in(far, u"Player");
            Expect(nobody && own && by_camera && elsewhere, "how fine it is for the nearest player");
            AttachToActor(s.machine, s.state, cart, &c); // at 100, 0, 0: 111 from the camera
            const bool chosen = s.call(c, u"GetLODLevel").Get<int32_t>() == 1 && emitters(c)[0]->detail == &b && emitters(c)[1]->detail == &coarse && emitters(c)[1]->detail_level == 0;
            s.call(c, u"SetLODLevel", int32_t(9));
            const bool last = s.whole(c, u"LODLevel") == 2 && emitters(c)[0]->detail == &c0 && s.yes(c, u"bRecacheViewRelevance");
            s.call(c, u"SetLODLevel", int32_t(-5));
            const bool first = s.whole(c, u"LODLevel") == 0;
            s.yes(c, u"bRecacheViewRelevance") = false, s.call(c, u"SetLODLevel", int32_t(0));
            Expect(chosen && last && first && !s.yes(c, u"bRecacheViewRelevance"), "it begins with that, and a script may choose");
            auto& seen = ParticlesOf(s.state).seen_from;
            const auto sees = [&](float distance) { return s.yes(c, u"bLODUpdatePending") = true, seen[&c] = distance, tick(c, 0.01f), s.whole(c, u"LODLevel"); };
            const bool by_sight = sees(99) == 0 && sees(100) == 1 && sees(401) == 2 && sees(0) == 2;
            s.byte(system, u"LODMethod") = 1;
            const bool fixed = sees(50) == 2;
            s.yes(c, u"bOverrideLODMethod") = true;
            const bool its_own = sees(50) == 0;
            s.byte(c, u"LODMethod") = 1;
            const bool kept = sees(500) == 0;
            s.whole(c, u"LODLevel") = 2, ActivateEffect(s.machine, s.state, c, false);
            const bool by_script = s.whole(c, u"LODLevel") == 0; // as many levels as the coarsest of its emitters has
            s.yes(c, u"bOverrideLODMethod") = false, s.byte(system, u"LODMethod") = 0;
            Expect(by_sight && fixed && its_own && kept && by_script, "later it goes by where it was seen from, unless somebody chooses");
            DetachFromAny(s.machine, s.state, c);
            Expect(!seen.contains(&c), "which nobody knows any more when it has left");
            s.call(c, u"SetEditorLODLevel", int32_t(-3));
            const bool zero = s.call(c, u"GetEditorLODLevel").Get<int32_t>() == 0;
            s.call(c, u"SetEditorLODLevel", int32_t(3));
            Expect(zero && s.call(c, u"GetEditorLODLevel").Get<int32_t>() == 3, "the editor's");
            ScriptObject& nothing = s.component();
            SetEffectDetail(s.machine, s.state, nothing, 1);
            Expect(s.whole(nothing, u"LODLevel") == 0 && s.call(nothing, u"DetermineLODLevelForLocation", Vector{}).Get<int32_t>() == 0, "none without a template");

            // Light, and meshes that blur, make it enter again.
            for (const bool lit : { true, true, false })
                s.more(system, u"LODSettings").Get<bool>(u"bLit") = lit;
            ScriptObject& d = s.component();
            s.in(d, u"Template") = &system, s.at(cart, u"Location") = { 0, 0, 50 }, AttachToActor(s.machine, s.state, cart, &d);
            ScriptObject* const light = s.in(d, u"LightEnvironment");
            const bool shines = light && s.yes(*light, u"bAttached") && s.in(*light, u"Outer") == &cart && s.yes(d, u"bAcceptsLights") && s.whole(d, u"LODLevel") == 0;
            const auto again = [&](int32_t to) { return s.yes(d, u"bNeedsReattach") = false, SetEffectDetail(s.machine, s.state, d, to), s.yes(d, u"bNeedsReattach"); };
            const bool alike = !again(1), dark = again(2);
            ScriptObject& blurred = s.rule(u"TypeDataMesh");
            s.yes(blurred, u"bAllowMotionBlur") = true;
            const bool light_again = again(1);
            s.in(a, u"TypeDataModule") = &blurred;
            const bool blurs = again(0);
            s.in(b, u"TypeDataModule") = &blurred;
            const bool both_blur = !again(1);
            s.list(system, u"LODSettings").count = 1;
            const bool unknown = !again(0) && !again(2);
            Expect(shines && alike && dark && light_again && blurs && both_blur && unknown, "light and blur need it to enter anew");
            s.in(info, u"ControllerList") = nullptr, s.at(cart, u"Location") = { 100, 0, 0 };
        }
        {
            // Its light
            ScriptObject &system = s.system({ &s.usual(1, 1) }), &lamp_post = s.actor(u"Emitter"), &c = s.component();
            s.more(system, u"LODSettings").Get<bool>(u"bLit") = true;
            s.in(c, u"Template") = &system, AttachToActor(s.machine, s.state, lamp_post, &c);
            ScriptObject* const light = s.in(c, u"LightEnvironment");
            const bool made = light && s.in(lamp_post, u"LightEnvironment") == light && s.yes(*light, u"bAttached") && s.list(lamp_post, u"Components").count == 2;
            ScriptObject& d = s.component();
            s.in(d, u"Template") = &system, AttachToActor(s.machine, s.state, lamp_post, &d);
            const bool not_shared = s.in(d, u"LightEnvironment") && s.in(d, u"LightEnvironment") != light;
            s.yes(*light, u"bAllowDLESharing") = true;
            ScriptObject& e = s.component();
            s.in(e, u"Template") = &system, AttachToActor(s.machine, s.state, lamp_post, &e);
            Expect(made && not_shared && s.in(e, u"LightEnvironment") == light && s.whole(*light, u"ReferenceCount") == 1, "it makes light for itself, or takes what is there");
            DetachComponent(s.machine, s.state, *light), DetachFromAny(s.machine, s.state, e), AttachToActor(s.machine, s.state, lamp_post, &e);
            const bool returns = s.yes(*light, u"bAttached") && s.whole(*light, u"ReferenceCount") == 1;
            DetachFromAny(s.machine, s.state, e), InList(s.machine, system, u"LODSettings", s.list(system, u"LODSettings"), 0).Get<bool>(u"bLit") = false;
            AttachToActor(s.machine, s.state, lamp_post, &e);
            Expect(returns && !s.in(e, u"LightEnvironment") && s.whole(*light, u"ReferenceCount") == 0 && !s.in(lamp_post, u"LightEnvironment") && !s.yes(e, u"bAcceptsLights"), "and gives it back when it needs none");
            InList(s.machine, system, u"LODSettings", s.list(system, u"LODSettings"), 0).Get<bool>(u"bLit") = true;
            ScriptObject& f = s.component();
            s.in(f, u"Template") = &system, s.in(f, u"LightEnvironmentClass") = nullptr;
            Expect(s.wrong([&] { AttachToActor(s.machine, s.state, s.actor(), &f); }), "it must know what kind of light");
            ScriptObject &solid = s.system({ &s.usual(1, 1) }), &g = s.component();
            s.yes(solid, u"bHasPhysics") = true, s.in(g, u"Template") = &solid, s.byte(g, u"TickGroup") = s.byte(lamp_post, u"TickGroup") = 2, AttachToActor(s.machine, s.state, lamp_post, &g);
            Expect(s.byte(g, u"TickGroup") == 0 && s.byte(lamp_post, u"TickGroup") == 0, "solid ones go before the physics");
        }
        {
            // The space around it, and how it follows
            ScriptObject &system = s.system({ &s.usual(8, 9, { 0, 0, 16 }, 2) }), &c = on(cart, &system);
            tick(c, 0.5f);
            s.at(c, u"Translation") = { 0, 7, 0 }, s.yes(c, u"bNeedsUpdateTransform") = true, tick(c, 0.01f);
            const bool by_others = Field<Matrix>(s.machine, c, u"LocalToWorld").m[3][1] == 0;
            s.yes(c, u"bUpdateComponentInTick") = true, tick(c, 0.01f);
            const bool by_itself = Field<Matrix>(s.machine, c, u"LocalToWorld").m[3][1] == 7 && !s.yes(c, u"bNeedsUpdateTransform");
            s.list(cart, u"Components").count = 0, s.at(c, u"Translation") = { 0, 9, 0 }, s.yes(c, u"bNeedsUpdateTransform") = true, tick(c, 0.01f);
            Expect(by_others && by_itself && Field<Matrix>(s.machine, c, u"LocalToWorld").m[3][1] == 7, "it follows its actor in its own time, if it wants to");

            s.yes(system, u"bUseFixedRelativeBoundingBox") = true;
            const Members box = s.raw(system, u"FixedRelativeBoundingBox");
            box.Get<Vector>(u"Min") = { -1, -2, -3 }, box.Get<Vector>(u"Max") = { 3, 2, 5 }, box.Get<uint8_t>(u"IsValid") = 1;
            const MeshBounds fixed = MeasureEffect(s.machine, s.state, c);
            Expect(Near(fixed.box.centre, { 101, 7, 1 }) && Near(fixed.box.extent, { 2, 2, 4 }) && Same(fixed.radius, std::sqrt(24.0f)), "a space of its own");
            const Vector was = around(c).box.extent;
            tick(c, 1);
            const bool never = Near(around(c).box.extent, was);
            s.yes(system, u"bUseFixedRelativeBoundingBox") = false, tick(c, 0.1f);
            const bool now = around(c).box.extent.z > was.z;
            KillParticles(s.machine, s.state, c), s.yes(c, u"bSuppressSpawning") = true;
            s.real(c, u"MaxTimeBeforeForceUpdateTransform") = 1, s.real(c, u"TimeSinceLastForceUpdateTransform") = 0;
            const Vector wide = around(c).box.extent;
            emitters(c)[0]->particles.push_back({}), emitters(c)[0]->particles[0].place = around(c).box.centre;
            tick(c, 0.5f);
            const bool inside = Near(around(c).box.extent, wide) && s.real(c, u"TimeSinceLastForceUpdateTransform") == 0.5f;
            tick(c, 0.75f);
            Expect(never && now && inside && around(c).box.extent.z < wide.z && s.real(c, u"TimeSinceLastForceUpdateTransform") == 0, "it is measured again when a particle leaves it, or after a while");
            ParticlesOf(s.state).emitters.erase(&c);
            const MeshBounds point = MeasureEffect(s.machine, s.state, c);
            Expect(Near(point.box.centre, { 100, 9, 0 }) && Near(point.box.extent, {}) && point.radius == 0, "without particles it is a point");
        }
        {
            // Turned to the camera; its own steps
            ScriptObject &system = s.system({ &s.usual(8, 9) }), &c = on(cart, &system), &player = s.make(u"LocalPlayer"), &controller = s.actor(u"PlayerController"), &camera = s.actor(u"Camera", { 100, 50, 0 });
            s.yes(system, u"bOrientZAxisTowardCamera") = true, tick(c, 0.01f);
            const bool nobody = s.turn(c, u"Rotation").roll == 0;
            s.put(*s.state.engine, u"GamePlayers", nullptr), s.put(*s.state.engine, u"GamePlayers", player), tick(c, 0.01f);
            s.in(player, u"Actor") = &controller, tick(c, 0.01f);
            const bool no_camera = s.turn(c, u"Rotation").roll == 0;
            s.in(controller, u"PlayerCamera") = &camera, tick(c, 0.01f);
            const bool side = std::abs(std::abs(s.turn(c, u"Rotation").roll) - 16384) < 3;
            const auto sees = [&](const Vector& from) { return s.turn(c, u"Rotation") = {}, MoveComponent(s.machine, s.state, c), s.at(camera, u"Location") = from, tick(c, 0.01f), s.turn(c, u"Rotation").roll; };
            Expect(nobody && no_camera && side && sees({ 100, 0, 50 }) == 0 && std::abs(sees({ 170, 30, 30 }) - 8192) < 3, "one that turns to the camera");
            s.byte(system, u"SystemUpdateMode") = 1, s.real(system, u"UpdateTime_Delta") = 1, s.yes(system, u"bOrientZAxisTowardCamera") = false, KillParticles(s.machine, s.state, c), RewindEffect(s.machine, s.state, c);
            emitters(c)[0]->unspawned = 0, tick(c, 0.01f);
            Expect(count(c) == 8, "one with steps of its own");
        }
        {
            // What scripts tell it
            ScriptObject& c = s.component();
            const auto told = [&] { return s.list(c, u"InstanceParameters").count; };
            const ScriptName a = s.name(u"One"), b = s.name(u"Two");
            const auto material = [&](ScriptObject* what) { return s.yes(c, u"bIsViewRelevanceDirty") = false, s.call(c, u"SetMaterialParameter", a, what), s.yes(c, u"bIsViewRelevanceDirty"); };
            s.call(c, u"SetFloatParameter", ScriptName{}, 1.0f);
            const bool no_name = told() == 0;
            s.call(c, u"SetFloatParameter", a, 1.0f), s.call(c, u"SetFloatParameter", a, 2.0f), s.call(c, u"SetFloatParameter", b, 3.0f), s.call(c, u"SetVectorParameter", a, Vector{ 1, 2, 3 }), s.call(c, u"SetColorParameter", a, std::array<uint8_t, 4>{ 1, 2, 3, 4 });
            s.call(c, u"SetActorParameter", a, &cart);
            const bool other = material(&info), same = !material(&info);
            const auto number = s.call(c, u"GetFloatParameter", a, 9.0f), second = s.call(c, u"GetFloatParameter", b, 9.0f), nobody = s.call(c, u"GetFloatParameter", s.name(u"Three"), 9.0f);
            Expect(no_name && told() == 6 && number.Get<bool>() && number.Given<float>(1) == 2 && second.Given<float>(1) == 3 && !nobody.Get<bool>() && nobody.Given<float>(1) == 9 && other && same, "numbers by name");
            const auto vector = s.call(c, u"GetVectorParameter", a, Vector{}), colour = s.call(c, u"GetColorParameter", a, uint32_t(0)), actor = s.call(c, u"GetActorParameter", a, static_cast<ScriptObject*>(nullptr)), skin = s.call(c, u"GetMaterialParameter", a, static_cast<ScriptObject*>(nullptr));
            Expect(vector.Get<bool>() && Near(vector.Given<Vector>(1), { 1, 2, 3 }) && colour.Given<std::array<uint8_t, 4>>(1) == std::array<uint8_t, 4>{ 1, 2, 3, 4 } && actor.Given<ScriptObject*>(1) == &cart && skin.Given<ScriptObject*>(1) == &info &&
                       !s.call(c, u"GetVectorParameter", b, Vector{}).Get<bool>() && !s.call(c, u"GetFloatParameter", ScriptName{}, 0.0f).Get<bool>(),
                "and other things");
            s.call(c, u"ClearParameter", a, uint8_t(2));
            const bool one = told() == 5 && !s.call(c, u"GetVectorParameter", a, Vector{}).Get<bool>();
            s.call(c, u"ClearParameter", a, uint8_t(0));
            Expect(one && told() == 1 && s.call(c, u"GetFloatParameter", b, 0.0f).Get<bool>(), "which it may forget");
            s.call(c, u"SetSkipUpdateDynamicDataDuringTick", true);
            const bool skips = s.call(c, u"GetSkipUpdateDynamicDataDuringTick").Get<bool>();
            s.call(c, u"SetSkipUpdateDynamicDataDuringTick", false);
            Expect(skips && !s.call(c, u"GetSkipUpdateDynamicDataDuringTick").Get<bool>(), "whether it is drawn anew");
            s.yes(c, u"bIsViewRelevanceDirty") = true, s.yes(c, u"bRecacheViewRelevance") = false, s.in(c, u"Template") = &s.system({ &s.usual(1, 1) }), AttachToActor(s.machine, s.state, cart, &c);
            Expect(!s.yes(c, u"bIsViewRelevanceDirty") && s.yes(c, u"bRecacheViewRelevance"), "whoever draws it looks at its materials again");
        }
        {
            // An actor for an effect
            ScriptObject &system = s.system({ &s.usual(8, 9) }), &emitter = s.actor(u"Emitter"), &c = s.component();
            s.call(emitter, u"SetTemplate", &system, true);
            const bool none = s.yes(emitter, u"bDestroyOnSystemFinish");
            s.in(emitter, u"ParticleSystemComponent") = &c, AttachToActor(s.machine, s.state, emitter, &c);
            s.call(emitter, u"SetTemplate", &system, false);
            const bool given = s.in(c, u"Template") == &system && !s.yes(emitter, u"bDestroyOnSystemFinish") && s.yes(c, u"bAttached") && s.byte(c, u"TickGroup") == 0;
            s.yes(emitter, u"bPostUpdateTickGroup") = true, s.call(emitter, u"SetTemplate", &system, false);
            Expect(none && given && s.byte(c, u"TickGroup") == 3, "an actor that is only there for its effect");
        }
        {
            // At the end of a frame the renderer gets what has changed, and how far away that is counts again
            ScriptObject &system = s.system({ &s.usual(8, 9) }), &c = s.component(), &unseen = s.component(), &empty = s.component();
            s.real(system, u"LODDistanceCheckTime") = 0.25f, s.in(c, u"Template") = &system;
            AttachToActor(s.machine, s.state, cart, &c), ActivateEffect(s.machine, s.state, c, false);
            int32_t& shown = Inside(s.machine, c, u"SceneInfo").Get<int32_t>(u"Dummy");
            shown = 1;
            const auto after = [&](float since) {
                s.real(c, u"AccumLODDistanceCheckTime") = since, s.yes(c, u"bLODUpdatePending") = false, s.yes(c, u"bRecacheViewRelevance") = true;
                s.state.effects_to_show = { &c, &unseen, &c };
                ShowEffects(s.machine, s.state);
                return s.yes(c, u"bLODUpdatePending");
            };
            const bool soon = after(0.2f), kept = s.real(c, u"AccumLODDistanceCheckTime") == 0.2f, late = after(0.3f);
            Expect(!soon && kept && late && s.real(c, u"AccumLODDistanceCheckTime") == 0 && !s.yes(c, u"bRecacheViewRelevance") && s.state.effects_to_show.empty(), "after a while how far away an effect is counts again");
            s.yes(c, u"bIsActive") = false;
            Expect(!after(0.3f) && !s.yes(c, u"bRecacheViewRelevance"), "but not of one that has stopped");
            shown = 0, s.yes(c, u"bIsActive") = true;
            Expect(!after(0.3f) && s.yes(c, u"bRecacheViewRelevance"), "nor of one that nobody sees");
            Inside(s.machine, empty, u"SceneInfo").Get<int32_t>(u"Dummy") = 1, s.yes(empty, u"bIsActive") = true, s.state.effects_to_show = { &empty };
            bool wrong = false;
            try
            {
                ShowEffects(s.machine, s.state);
            }
            catch (const ScriptError&)
            {
                wrong = true;
            }
            Expect(wrong, "an effect without its template");
            s.state.effects_to_show.clear();
        }
        {
            // Particles with a sound
            ScriptObject &system = s.system({ &s.usual(8, 9) }), &emitter = s.actor(u"EmitterSound"), &c = s.component(), &sound = *s.world.Create(s.program.Find(u"Engine.AudioComponent"), u"Things.itssound");
            s.in(c, u"Template") = &system, s.in(emitter, u"ParticleSystemComponent") = &c, AttachToActor(s.machine, s.state, emitter, &c);
            const auto turn = [&](float seconds) { TickNoisyEffect(s.machine, s.state, emitter, seconds); };
            const auto heard = [&] { return s.yes(sound, u"bWasPlaying"); };
            s.yes(emitter, u"bRestartParticle") = true;
            turn(0.1f);
            const bool without = s.yes(emitter, u"bRestartParticle");
            s.in(emitter, u"Sound") = &sound, turn(0.1f);
            Expect(without && s.yes(emitter, u"bRestartParticle") && !heard(), "nothing is done without a sound, or with one that is off");
            s.byte(emitter, u"LoopType") = 2; // with the particles
            s.yes(emitter, u"bEmitterSoundON") = true, s.real(*s.info, u"TimeSeconds") = 50, turn(0.1f);
            Expect(heard() && s.yes(emitter, u"bSoundPlaying") && !s.yes(emitter, u"bRestartParticle") && s.yes(emitter, u"bCurrentlyActive") && s.yes(c, u"bIsActive") && s.real(c, u"LastRenderTime") == 50, "both begin together");
            s.real(emitter, u"LoopInterval") = 1, s.real(emitter, u"CurrentTime") = 0.25f, s.real(sound, u"PlaybackTime") = 5;
            turn(0.2f);
            const bool goes_on = s.real(sound, u"PlaybackTime") == 5;
            turn(0.2f);
            Expect(goes_on && s.real(sound, u"PlaybackTime") == 0 && s.real(emitter, u"CurrentTime") == 1 && heard(), "and again each time");
            s.byte(emitter, u"LoopType") = 1, HaltSound(s.machine, s.state, sound), turn(0.1f);
            const bool quiet = !heard();
            s.yes(emitter, u"bRestartParticle") = true, turn(0.1f);
            Expect(quiet && heard(), "or only when the particles begin again");
            s.byte(emitter, u"LoopType") = 0, HaltSound(s.machine, s.state, sound), turn(0.1f);
            Expect(heard(), "or always");
            s.byte(emitter, u"LoopType") = 2, s.real(emitter, u"LoopInterval") = 0, DeactivateEffect(s.machine, s.state, c), KillParticles(s.machine, s.state, c);
            turn(0.1f);
            Expect(EffectHasEnded(s.machine, s.state, c) && !heard() && !s.yes(emitter, u"bSoundPlaying"), "it ends with them");
            s.in(emitter, u"ParticleSystemComponent") = nullptr;
            int missing = 0;
            for (const uint8_t way : { uint8_t(2), uint8_t(1) })
                try
                {
                    s.byte(emitter, u"LoopType") = way, s.yes(emitter, u"bRestartParticle") = true, turn(0.1f);
                }
                catch (const ScriptError&)
                {
                    missing++;
                }
            Expect(missing == 2, "particles that are not there");
        }
    }

    void Pools(Stage& s)
    {
        ScriptObject &cart = *s.cart, &like = s.component(), &one = s.system({ &s.usual(8, 9) }), &two = s.system({ &s.usual(4, 9) });
        std::vector<ScriptObject*> ended;
        s.machine.Register(u"Engine.EmitterPool.OnParticleSystemFinished", [&](NativeCall& call) { ended.push_back(call.Get<ScriptObject*>(0)); });
        const auto new_pool = [&](const char16_t* cls, int32_t most) -> ScriptObject& {
            ScriptObject& p = s.actor(cls);
            s.in(p, u"PSCTemplate") = &like, s.whole(p, u"MaxActiveEffects") = most;
            return p;
        };
        const auto resting = [&](ScriptObject& p) { return s.list(p, u"PoolComponents").count; };
        const auto active = [&](ScriptObject& p) { return s.list(p, u"ActiveComponents").count; };
        const auto hears = [&](ScriptObject& c) -> ScriptDelegate& { return Field<ScriptDelegate>(s.machine, c, u"__OnSystemFinished__Delegate"); };
        const auto first = [&](ScriptObject& c) { return ParticlesOf(s.state).emitters[&c].empty() ? nullptr : ParticlesOf(s.state).emitters[&c][0].get(); };
        const auto place = [&](ScriptObject& c) {
            const Matrix& m = Field<Matrix>(s.machine, c, u"LocalToWorld");
            return Vector{ m.m[3][0], m.m[3][1], m.m[3][2] };
        };
        {
            // The engine's
            ScriptObject& pool = new_pool(u"EmitterPool", 2);
            const auto take = [&](ScriptObject* system, bool starts) { return s.call(pool, u"GetPooledComponent", system, starts).Get<ScriptObject*>(); };
            ScriptObject* const a = take(&one, true);
            Expect(a && a != &like && s.in(*a, u"Outer") == &pool && s.in(*a, u"Template") == &one && s.yes(*a, u"bIsActive") && active(pool) == 1, "a new effect from a pool");
            s.yes(*a, u"bOverrideLODMethod") = true, hears(*a) = { &cart, s.name(u"Nobody") }, AttachToActor(s.machine, s.state, cart, a);
            s.call(pool, u"ReturnToPool", static_cast<ScriptObject*>(nullptr)), s.call(pool, u"ReturnToPool", a);
            const bool back = resting(pool) == 1 && !s.yes(*a, u"bAttached") && hears(*a).function == ScriptName{};
            s.list(pool, u"ActiveComponents").count = 0;
            first(*a)->particles.resize(3), first(*a)->seconds = 1, DeactivateEffect(s.machine, s.state, *a);
            const bool again = take(&one, false) == a && first(*a)->particles.empty() && first(*a)->seconds == 0 && s.yes(*a, u"bWasDeactivated") && s.yes(*a, u"bJustAttached") && s.yes(*a, u"bOverrideLODMethod") && resting(pool) == 0;
            s.call(pool, u"ReturnToPool", a), s.list(pool, u"ActiveComponents").count = 0;
            const bool started = take(&one, true) == a && !s.yes(*a, u"bWasDeactivated");
            s.call(pool, u"ReturnToPool", a), s.list(pool, u"ActiveComponents").count = 0;
            Expect(back && again && started && take(&two, false) == a && s.in(*a, u"Template") == &two && !s.yes(*a, u"bOverrideLODMethod"), "one that is there is used again");
            ScriptObject* const b = take(&one, true);
            hears(*a) = { &s.actor(u"EmitterPool"), s.name(u"OnParticleSystemFinished") };
            const bool other = b && b != a && active(pool) == 2;
            Expect(other && take(&one, true) == a && ended == std::vector<ScriptObject*>{ a } && s.of(pool, u"ActiveComponents", 0) == b && s.of(pool, u"ActiveComponents", 1) == a && hears(*a).function == ScriptName{}, "the oldest if there may be no more, and whoever wants to know hears that it is over");
            ended.clear(), hears(*b) = { &pool, s.name(u"OnParticleSystemFinished") };
            Expect(take(&one, true) == b && ended.empty(), "but not the pool itself");
            a->pending_kill = true;
            ScriptObject* const c = take(&one, true);
            Expect(c != a && c != b && active(pool) == 2, "those that are gone do not count");
            a->pending_kill = false, s.call(pool, u"ReturnToPool", b), s.call(pool, u"ReturnToPool", a), a->pending_kill = true, s.list(pool, u"ActiveComponents").count = 0;
            const bool skips = take(&one, true) == b && resting(pool) == 0;
            s.call(pool, u"ReturnToPool", a);
            const bool not_back = resting(pool) == 0;
            b->pending_kill = true, s.put(pool, u"PoolComponents", *b), s.list(pool, u"ActiveComponents").count = 0;
            ScriptObject* const fresh = take(&one, true);
            Expect(skips && not_back && fresh && fresh != b, "nor are they given out");
            s.whole(pool, u"MaxActiveEffects") = 0;
            for (int i = 0; i < 3; i++)
                take(&one, true);
            const bool many = active(pool) == 4;
            s.in(pool, u"PSCTemplate") = nullptr;
            Expect(many && !take(&one, true), "as many as wanted without a limit; none without a pattern");
            s.put(pool, u"PoolComponents", *fresh), s.call(pool, u"ClearPoolComponents");
            Expect(resting(pool) == 0, "a pool that is emptied");
            ScriptObject &light = s.make(u"ParticleLightEnvironmentComponent"), &c1 = s.component(), &c2 = s.component();
            AttachToActor(s.machine, s.state, cart, &light), s.in(c1, u"LightEnvironment") = s.in(c2, u"LightEnvironment") = &light, s.whole(light, u"ReferenceCount") = 2;
            s.call(pool, u"ReturnToPool", &c1);
            const bool shared = s.yes(light, u"bAttached") && !s.in(c1, u"LightEnvironment");
            s.call(pool, u"ReturnToPool", &c2);
            Expect(shared && !s.yes(light, u"bAttached"), "with the last effect its light goes too");
        }
        {
            // The title's
            ScriptObject& pool = new_pool(u"SHGame.SHEmitterPool", 2);
            const auto spawn = [&](ScriptObject* system, const Vector& v = {}, const Rotator& r = {}) { return s.call(pool, u"SpawnEffect", system, v, r).Get<ScriptObject*>(); };
            ScriptObject* const a = spawn(&one, { 1, 2, 3 }, { 0, 16384, 0 });
            Expect(a && Near(place(*a), { 1, 2, 3 }) && Same(Field<Matrix>(s.machine, *a, u"LocalToWorld").m[0][1], 1) && s.yes(*a, u"bIsActive") && s.in(*a, u"Owner") == &pool && s.yes(*a, u"AbsoluteTranslation") && s.yes(*a, u"AbsoluteRotation") && hears(*a).object == &pool &&
                       hears(*a).function == s.name(u"OnParticleSystemFinished") && !spawn(nullptr),
                "an effect at a place");
            ScriptObject* const b = spawn(&two);
            ended.clear();
            hears(*a) = { &s.actor(u"EmitterPool"), s.name(u"OnParticleSystemFinished") };
            const bool oldest = spawn(&two) == a && ended.size() == 1 && s.in(*a, u"Template") == &two && s.of(pool, u"ActiveComponents", 1) == a;
            Expect(oldest && spawn(&two) == b && ended.size() == 1, "the oldest if there are too many");
            // Two at rest: one of them has the same template, and is taken as it is.
            s.list(pool, u"ActiveComponents").count = 0;
            ScriptObject* const c = spawn(&one);
            for (ScriptObject* o : { c, a, b })
                s.call(pool, u"ReturnToPool", o);
            s.list(pool, u"ActiveComponents").count = 0, first(*c)->particles.resize(2), first(*c)->seconds = 1;
            const bool same = spawn(&one) == c && resting(pool) == 2 && first(*c)->particles.empty();
            const bool found = spawn(&two) == b && resting(pool) == 1;
            a->pending_kill = true, s.put(pool, u"PoolComponents", nullptr);
            ScriptObject* const d = spawn(&one);
            Expect(same && found && d == c && resting(pool) == 0, "one with the same template if there is one");
            a->pending_kill = false, s.list(pool, u"ActiveComponents").count = 0, s.byte(pool, u"m_SpawnStrategy") = 1;
            const bool nothing = !spawn(&one);
            s.call(pool, u"ReturnToPool", a);
            Expect(nothing && spawn(&one) == a, "or only what is at rest");
            s.byte(pool, u"m_SpawnStrategy") = 0, s.list(pool, u"ActiveComponents").count = s.whole(pool, u"MaxActiveEffects") = 0;
            Expect(s.wrong([&] { spawn(&one); }), "it must be allowed some");
            s.whole(pool, u"MaxActiveEffects") = 19;

            // On an actor
            const auto on = [&](ScriptObject* system, ScriptObject* actor, bool relative) { return s.call(pool, u"SpawnAttachedEffect", system, Vector{ 110, 5, 0 }, Rotator{ 0, 16384, 0 }, actor, relative).Get<ScriptObject*>(); };
            s.turn(cart, u"Rotation") = { 0, 16384, 0 };
            ScriptObject* const e = on(&one, &cart, true);
            const bool with_it = e && s.in(*e, u"Owner") == &cart && Near(s.at(*e, u"Translation"), { 5, -10, 0 }) && std::abs(s.turn(*e, u"Rotation").yaw) < 3 && !s.yes(*e, u"AbsoluteTranslation") && Near(place(*e), { 110, 5, 0 });
            ScriptObject* const f = on(&one, &cart, false);
            const bool stays = f && s.in(*f, u"Owner") == &cart && s.yes(*f, u"AbsoluteTranslation") && Near(s.at(*f, u"Translation"), { 110, 5, 0 }) && Near(place(*f), { 110, 5, 0 }) && s.yes(*f, u"bIsActive") && s.yes(*e, u"bIsActive");
            s.yes(cart, u"bMovable") = false;
            ScriptObject* const g = on(&one, &cart, true);
            s.yes(cart, u"bMovable") = true, s.turn(cart, u"Rotation") = {};
            Expect(with_it && stays && g && s.in(*g, u"Owner") == &pool && !on(nullptr, &cart, true) && !on(&one, nullptr, true), "an effect on an actor, which follows it or stays; in the world for one that never moves");
            const auto on_building = [&](const char16_t* cls, bool fixed) { // whether it hangs on it
                ScriptObject& block = s.actor(cls, { 100, 0, 0 });
                s.yes(block, u"bMovable") = true, s.yes(block, u"bStatic") = fixed;
                ScriptObject* const c = on(&one, &block, true);
                return c && s.in(*c, u"Owner") == &block;
            };
            Expect(!on_building(u"Brush", true) && on_building(u"Brush", false) && on_building(u"Volume", true) && on_building(u"BrushShape", true) && on_building(u"Actor", true), "and in the world for a piece of the level itself");

            // On a mesh
            ScriptObject &mesh = s.component(u"SkeletalMeshComponent"), &skin = s.make(u"SkeletalMesh"), &socket = s.make(u"SkeletalMeshSocket"), &person = s.actor(u"Actor", { 100, 0, 0 });
            const auto on_mesh = [&](ScriptObject* system, ScriptObject* m, const char16_t* bone, bool by_socket) { return s.call(pool, u"SpawnAttachedEffectExt", system, Vector{ 100, 0, 9 }, Rotator{}, m, s.name(bone), by_socket).Get<ScriptObject*>(); };
            const bool no_skin = !on_mesh(&one, &mesh, u"Hand", false) && !on_mesh(&one, &mesh, u"Muzzle", true) && !on_mesh(&one, nullptr, u"Hand", false);
            s.in(mesh, u"SkeletalMesh") = &skin, s.in(mesh, u"Owner") = &person, s.state.skeletons[&skin].bones = { s.name(u"Root"), s.name(u"Hand") }, s.put(skin, u"Sockets", nullptr), s.put(skin, u"Sockets", s.make(u"SkeletalMeshSocket")), s.put(skin, u"Sockets", socket);
            for (const float z : { 0.0f, 5.0f })
            {
                const Members bone = s.more(mesh, u"SpaceBases");
                bone.Get<Quaternion>(u"Rotation") = { 0, 0, 0, 1 }, bone.Get<Vector>(u"Translation") = { 0, 0, z }, bone.Get<float>(u"Scale") = 1;
            }
            Field<Matrix>(s.machine, mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 100, 0, 0 });
            const auto hangs = [&](int32_t i) { return InList(s.machine, mesh, u"Attachments", s.list(mesh, u"Attachments"), i); };
            ScriptObject* const h = on_mesh(&one, &mesh, u"Hand", false);
            const bool at_bone = h && s.list(mesh, u"Attachments").count == 1 && hangs(0).Get<ScriptObject*>(u"Component") == h && hangs(0).Get<ScriptName>(u"BoneName") == s.name(u"Hand") && Near(hangs(0).Get<Vector>(u"RelativeLocation"), { 0, 0, 4 }) &&
                                 Near(hangs(0).Get<Vector>(u"RelativeScale"), { 1, 1, 1 }) && s.yes(*h, u"bIsActive") && !s.yes(*h, u"AbsoluteTranslation");
            s.named(socket, u"SocketName") = s.name(u"Muzzle"), s.named(socket, u"BoneName") = s.name(u"Hand"), s.at(socket, u"RelativeLocation") = { 1, 2, 3 }, s.at(socket, u"RelativeScale") = { 2, 2, 2 }, s.turn(socket, u"RelativeRotation") = { 0, 5, 0 };
            ScriptObject* const i = on_mesh(&one, &mesh, u"Muzzle", true);
            const bool at_socket = i && s.list(mesh, u"Attachments").count == 2 && hangs(1).Get<ScriptName>(u"BoneName") == s.name(u"Muzzle") && Near(hangs(1).Get<Vector>(u"RelativeLocation"), { 1, 2, 3 }) && Near(hangs(1).Get<Vector>(u"RelativeScale"), { 2, 2, 2 }) &&
                                   hangs(1).Get<Rotator>(u"RelativeRotation").yaw == 5;
            Expect(no_skin && at_bone && at_socket && !on_mesh(&one, &mesh, u"Foot", false) && !on_mesh(&one, &mesh, u"Foot", true) && s.wrong([&] { on_mesh(nullptr, &mesh, u"Hand", false); }), "an effect on a bone or a socket of a mesh");
            s.in(pool, u"PSCTemplate") = nullptr;
            Expect(!spawn(&one) && !on(&one, &cart, true) && !on_mesh(&one, &mesh, u"Hand", false), "nothing without a pattern");
            s.in(pool, u"PSCTemplate") = &like;
        }
        {
            // What a pool does with time
            ScriptObject &pool = new_pool(u"SHGame.SHEmitterPool", 2), &base = s.actor(u"Actor", { 10, 0, 0 }), &gone = s.actor(), &c = s.component(), &lost = s.component();
            const auto follow = [&](ScriptObject* what, ScriptObject* whom, bool scale) {
                const Members f = s.more(pool, u"RelativePSCs");
                f.Get<ScriptObject*>(u"PSC") = what, f.Get<ScriptObject*>(u"Base") = whom, f.Get<Vector>(u"RelativeLocation") = { 1, 2, 3 }, f.Get<Rotator>(u"RelativeRotation") = { 10, 20, 30 }, f.Get<bool>(u"bInheritBaseScale") = scale;
                return f;
            };
            const auto tick = [&](float seconds) { TickEffectPool(s.machine, s.state, pool, seconds); };
            s.yes(gone, u"bDeleteMe") = true, s.turn(base, u"Rotation") = { 1, 2, 3 }, s.real(pool, u"m_TimeToShrink") = 1, s.byte(pool, u"m_SpawnStrategy") = 1;
            follow(&lost, &gone, false), follow(nullptr, &base, false), follow(&lost, nullptr, false), follow(&c, &base, false);
            s.real(base, u"DrawScale") = 2, s.at(base, u"DrawScale3D") = { 1, 2, 3 };
            tick(0.25f);
            const Rotator& r = s.turn(c, u"Rotation");
            const bool follows = s.list(pool, u"RelativePSCs").count == 1 && Near(s.at(c, u"Translation"), { 11, 2, 3 }) && r.pitch == 11 && r.yaw == 22 && r.roll == 33 && s.yes(c, u"bNeedsUpdateTransform") && s.real(c, u"Scale") == 1;
            s.yes(c, u"bNeedsUpdateTransform") = false, tick(0.25f);
            const bool quiet = !s.yes(c, u"bNeedsUpdateTransform");
            const auto notices = [&](int32_t Rotator::* axis) {
                s.turn(base, u"Rotation").*axis += 1, s.yes(c, u"bNeedsUpdateTransform") = false, tick(0);
                return s.yes(c, u"bNeedsUpdateTransform");
            };
            Expect(follows && quiet && notices(&Rotator::pitch) && notices(&Rotator::yaw) && notices(&Rotator::roll), "effects that follow an actor");
            InList(s.machine, pool, u"RelativePSCs", s.list(pool, u"RelativePSCs"), 0).Get<bool>(u"bInheritBaseScale") = true, s.yes(c, u"bNeedsUpdateTransform") = false, tick(0);
            const bool large = s.real(c, u"Scale") == 2 && Near(s.at(c, u"Scale3D"), { 1, 2, 3 }) && s.yes(c, u"bNeedsUpdateTransform");
            const auto grows = [&](float Vector::* axis) {
                s.at(base, u"DrawScale3D").*axis += 1, s.yes(c, u"bNeedsUpdateTransform") = false, tick(0);
                return s.yes(c, u"bNeedsUpdateTransform") && s.at(c, u"Scale3D").*axis == s.at(base, u"DrawScale3D").*axis;
            };
            s.yes(c, u"bNeedsUpdateTransform") = false, tick(0);
            Expect(large && !s.yes(c, u"bNeedsUpdateTransform") && grows(&Vector::x) && grows(&Vector::y) && grows(&Vector::z), "and are as large");
            const bool strategy = s.byte(pool, u"m_SpawnStrategy") == 0 && Same(s.real(pool, u"m_TimeToShrink"), 0.5f);
            for (int i = 0; i < 4; i++)
                s.put(pool, u"PoolComponents", s.component());
            tick(0.25f);
            const bool kept = resting(pool) == 4;
            tick(0.25f);
            const bool fewer = resting(pool) == 2 && s.real(pool, u"m_TimeToShrink") == 30;
            tick(31);
            Expect(strategy && kept && fewer && resting(pool) == 2 && s.real(pool, u"m_TimeToShrink") == 30, "after a while it keeps only as many as it needs");

            ScriptObject& plain = new_pool(u"EmitterPool", 2);
            const auto passes = [&](float seconds) { return TickEffectPool(s.machine, s.state, plain, seconds), s.real(plain, u"SMC_MIC_CurrentReductionTime"); };
            s.real(plain, u"SMC_MIC_ReductionTime") = 1;
            const bool none = passes(5) == 0;
            s.whole(plain, u"IdealStaticMeshComponents") = 1;
            const bool meshes = passes(0.75f) == 0.75f && passes(0.75f) == 0;
            s.whole(plain, u"IdealStaticMeshComponents") = 0, s.whole(plain, u"IdealMaterialInstanceConstants") = 1;
            const bool materials = passes(0.5f) == 0.5f;
            s.put(plain, u"FreeSMComponents", cart);
            const bool says_so = s.refused([&] { passes(1); });
            s.list(plain, u"FreeSMComponents").count = 0, s.put(plain, u"FreeMatInstConsts", cart);
            Expect(none && meshes && materials && says_so && s.refused([&] { passes(1); }), "meshes for the picture that nobody needs are not written, and say so");
        }
    }
    // What only shows when effects are not as usual: they do not begin by themselves, or somebody has changed them.
    void Seldom(Stage& s)
    {
        ScriptObject& cart = *s.cart;
        const auto first = [&](ScriptObject& c) { return ParticlesOf(s.state).emitters[&c][0].get(); };
        ScriptObject &one = s.system({ &s.usual(8, 9), &s.usual(8, 9) }), &two = s.system({ &s.usual(4, 9) });
        std::vector<bool> stopped;
        s.machine.Register(u"Engine.EmitterPool.OnParticleSystemFinished", [&](NativeCall& call) { stopped.push_back(s.yes(*call.Get<ScriptObject*>(0), u"bWasDeactivated")); });
        ScriptObject& listener = s.actor(u"EmitterPool");
        const auto listen = [&](ScriptObject& c) { Field<ScriptDelegate>(s.machine, c, u"__OnSystemFinished__Delegate") = { &listener, s.name(u"OnParticleSystemFinished") }; };
        for (const char16_t* cls : { u"EmitterPool", u"SHGame.SHEmitterPool" })
        {
            const bool title = cls[0] == u'S';
            ScriptObject &pool = s.actor(cls), &like = s.component();
            s.yes(like, u"bAutoActivate") = false, s.real(like, u"SecondsBeforeInactive") = 7, s.in(pool, u"PSCTemplate") = &like, s.whole(pool, u"MaxActiveEffects") = 2;
            const auto take = [&](ScriptObject& system) {
                return (title ? s.call(pool, u"SpawnEffect", &system, Vector{}, Rotator{}) : s.call(pool, u"GetPooledComponent", &system, true)).Get<ScriptObject*>();
            };
            ScriptObject *const a = take(one), *const b = take(one);
            Expect(a && b && a != b && s.yes(*a, u"bIsActive") == title, "a pool's effect that does not begin by itself");
            // The oldest is stopped before somebody hears of it, and is as it was made for another template.
            listen(*a), stopped.clear(), s.real(*a, u"SecondsBeforeInactive") = 3;
            Expect(take(two) == a && stopped == std::vector<bool>{ true } && s.real(*a, u"SecondsBeforeInactive") == 7, "is stopped first, and made as it was");
            b->pending_kill = true;
            Expect(take(two) != a, "one that is gone makes room");
            b->pending_kill = false;
            if (!title)
                continue;
            s.whole(pool, u"MaxActiveEffects") = 9;
            ScriptObject* const on = s.call(pool, u"SpawnAttachedEffect", &one, Vector{}, Rotator{}, &cart, true).Get<ScriptObject*>();
            ScriptObject &mesh = s.component(u"SkeletalMeshComponent"), &skin = s.make(u"SkeletalMesh"), &socket = s.make(u"SkeletalMeshSocket");
            s.in(mesh, u"SkeletalMesh") = &skin, s.in(mesh, u"Owner") = &cart, s.state.skeletons[&skin].bones = { s.name(u"Root") }, s.put(skin, u"Sockets", socket), s.named(socket, u"SocketName") = s.name(u"Muzzle"), s.named(socket, u"BoneName") = s.name(u"Root");
            s.list(pool, u"ActiveComponents").count = 0, s.call(pool, u"ReturnToPool", a);
            ScriptObject* const hangs = s.call(pool, u"SpawnAttachedEffectExt", &two, Vector{}, Rotator{}, &mesh, s.name(u"Muzzle"), true).Get<ScriptObject*>();
            Expect(on && s.yes(*on, u"bIsActive") && hangs == a && s.yes(*a, u"bIsActive") && !s.yes(*a, u"AbsoluteTranslation") && !s.yes(*a, u"AbsoluteRotation"), "one that was in the world before hangs on a mesh now");
        }
        {
            // While nobody plays, one that begins anew only starts its clocks.
            ScriptObject& c = s.component();
            s.in(c, u"Template") = &one;
            AttachToActor(s.machine, s.state, cart, &c), TickEffect(s.machine, s.state, c, 0.5f);
            first(c)->halted = true, ParticlesOf(s.state).emitters[&c][1] = nullptr, s.state.playing = false;
            ActivateEffect(s.machine, s.state, c, false);
            s.state.playing = true;
            Expect(first(c)->seconds == 0 && !first(c)->halted && first(c)->particles.size() == 4 && !ParticlesOf(s.state).emitters[&c][1], "one that begins anew while nobody plays");
        }
        {
            // One of nobody that was stopped finds its place again.
            ScriptObject& c = s.component();
            s.in(c, u"Template") = &one, ActivateEffect(s.machine, s.state, c, false);
            const auto x = [&]() -> float& { return Field<Matrix>(s.machine, c, u"LocalToWorld").m[3][0]; };
            s.at(c, u"Translation") = { 5, 0, 0 }, s.yes(c, u"bAttached") = true, s.raw(c, u"SceneInfo").Get<int32_t>(u"Dummy") = 1;
            const float before = x() = 1;
            ActivateEffect(s.machine, s.state, c, false);
            const bool stays = x() == before;
            DeactivateEffect(s.machine, s.state, c), ActivateEffect(s.machine, s.state, c, false);
            Expect(stays && x() != before && s.yes(c, u"bIsActive"), "one of nobody that was stopped");
            s.yes(c, u"bAttached") = false, s.raw(c, u"SceneInfo").Get<int32_t>(u"Dummy") = 0;
            // The same for one of an actor
            ScriptObject& d = s.component();
            s.in(d, u"Template") = &one, AttachToActor(s.machine, s.state, cart, &d);
            const auto place = [&]() -> float& { return Field<Matrix>(s.machine, d, u"LocalToWorld").m[3][0]; };
            s.at(d, u"Translation") = { 5, 0, 0 }, ActivateEffect(s.machine, s.state, d, false);
            const bool as_before = place() == 100;
            DeactivateEffect(s.machine, s.state, d), ActivateEffect(s.machine, s.state, d, false);
            const bool moved = place() == 105;
            s.at(d, u"Translation") = { 7, 0, 0 }, s.yes(d, u"bNeedsUpdateTransform") = true, SetEffectTemplate(s.machine, s.state, d, &two);
            Expect(as_before && moved && place() == 107, "and one of an actor goes where that is");
            s.yes(d, u"bNeedsReattach") = false, SetEffectTemplate(s.machine, s.state, d, &two);
            const bool same = !s.yes(d, u"bNeedsReattach");
            SetEffectTemplate(s.machine, s.state, d, &one);
            Expect(same && s.yes(d, u"bNeedsReattach"), "it is drawn anew with another template");
            s.yes(d, u"bIsViewRelevanceDirty") = false, s.yes(d, u"bRecacheViewRelevance") = false, s.call(d, u"SetTemplate", &two), TickEffect(s.machine, s.state, d, 0.1f);
            Expect(!s.yes(d, u"bIsViewRelevanceDirty") && s.yes(d, u"bRecacheViewRelevance"), "with other materials");

            // Its actor puts all of its parts in place, but not beside the physics.
            s.yes(d, u"bUpdateComponentInTick") = true, s.list(cart, u"Components").count = 0;
            ScriptObject& other = s.component();
            s.in(other, u"Template") = &one, AttachToActor(s.machine, s.state, cart, &other);
            const auto follows = [&] { return s.yes(d, u"bNeedsUpdateTransform") = s.yes(other, u"bNeedsUpdateTransform") = true, TickEffect(s.machine, s.state, d, 0.1f), !s.yes(other, u"bNeedsUpdateTransform"); };
            s.put(cart, u"Components", other);
            const bool all = follows();
            s.state.tick_group = 1;
            const bool beside = follows();
            s.state.tick_group = 0, s.yes(cart, u"bDeleteMe") = true;
            const bool gone = follows();
            s.yes(cart, u"bDeleteMe") = false;
            Expect(all && !beside && !gone, "all parts of an actor go with it");

            // As it was made, with what it needs
            ScriptObject& like = s.component();
            s.in(d, u"ObjectArchetype") = &like, s.yes(d, u"bAcceptsLights") = true, s.yes(d, u"bWasDeactivated") = false, s.real(d, u"LastRenderTime") = 0, s.yes(d, u"bIsViewRelevanceDirty") = false;
            ResetEffect(s.machine, s.state, d);
            Expect(!s.yes(d, u"bAttached") && !s.yes(d, u"bAcceptsLights"), "as it was made");
        }
    }

    // What an emitter gives to who draws it
    void Drawn(Stage& s)
    {
        using namespace Scene;
        const ParticleEye eye{ { -100, 0, 0 }, { 1, 0, 0 } };
        ScriptObject &effect = s.component(), &owner = s.actor();
        Matrix& place = Field<Matrix>(s.machine, effect, u"LocalToWorld");
        place = {}, place.m[0][1] = 1, place.m[1][0] = -1, place.m[2][2] = place.m[3][3] = 1, place.m[3][0] = 10; // turned by a quarter
        s.real(effect, u"Scale") = 2, s.at(effect, u"Scale3D") = { 1, 2, 3 }, s.in(effect, u"Owner") = &owner, s.real(owner, u"DrawScale") = 5;
        {
            ScriptObject &circle = s.rule(u"Orbit"), &rules = s.emitter({ &s.detail({ &circle }) }), &needs = s.needs(rules);
            Emitter e = s.begun(rules, effect);
            Expect(ReadDrawnParticles(s.machine, e, eye, true).corners.empty(), "nothing to see");
            for (const float x : { 5.0f, 50.0f, 20.0f })
            {
                Particle p = s.particle(e);
                p.place = { x, 0, 0 }, p.size = { 1, 2, 3 }, p.age = x / 100, p.colour = { x, 0, 0, 1 }, p.orbits[0].offset = { 1, 0, 0 }, p.orbits[0].before = { 0, 0, 7 };
                e.particles.push_back(p);
            }
            const auto shown = [&](bool mixes = true) { return ReadDrawnParticles(s.machine, e, eye, mixes); };
            const auto colors = [](const DrawnParticles& d) {
                std::vector<float> all;
                for (size_t i = 0; i < d.corners.size(); i += 4)
                    all.push_back(d.corners[i].color[0]);
                return all;
            };
            using Floats = std::vector<float>;
            const DrawnParticles plain = shown();
            Expect(colors(plain) == Floats{ 5, 50, 20 } && plain.order == std::vector<uint16_t>{ 0, 2, 3, 0, 1, 2, 4, 6, 7, 4, 5, 6, 8, 10, 11, 8, 9, 10 }, "as they are, two triangles each");
            Expect(Near(plain.corners[0].size, { 10, 10, 90 }) && Near(plain.corners[0].place, { 5, 1, 0 }) && Near(plain.corners[0].old_place, { 0, 0, 7 }), "a square, where it circles");
            Expect(plain.corners[2].on_picture == std::array<float, 8>{ 1, 1 } && plain.corners[3].on_picture == std::array<float, 8>{ 1, 0 }, "its corners on the picture");
            Expect(Near(shown().corners[0].old_place, { 0, 1, 0 }) && shown().world.m[0][0] == 1, "where it circled before");
            e.sort_mode = 1;
            Expect(colors(shown()) == Floats{ 50, 20, 5 } && colors(shown(false)) == Floats{ 5, 50, 20 }, "the far ones first, where that matters");
            e.sort_mode = 2;
            Expect(colors(shown()) == Floats{ 50, 20, 5 }, "or by how far they are");
            e.sort_mode = 3;
            const bool old = colors(shown(false)) == Floats{ 50, 20, 5 };
            e.sort_mode = 4;
            Expect(old && colors(shown(false)) == Floats{ 5, 20, 50 }, "by age");
            s.yes(needs, u"bUseMaxDrawCount") = true, s.whole(needs, u"MaxDrawCount") = -1;
            const size_t all = shown().corners.size();
            s.whole(needs, u"MaxDrawCount") = 2, s.yes(effect, u"AbsoluteScale") = true, s.byte(needs, u"ScreenAlignment") = ParticleStand::Rectangle, e.sort_mode = 0;
            s.yes(needs, u"bUseLocalSpace") = true;
            const DrawnParticles own = shown();
            Expect(all == 12 && own.corners.size() == 8 && Near(own.corners[0].size, { 2, 8, 18 }) && own.world.m == place.m && Near(own.corners[0].place, { 6, 0, 0 }), "some of them, in their effect's space");
            e.sort_mode = 1;
            Expect(colors(shown()) == Floats{ 5, 50 }, "all equally far there");

            // How they stand
            e.sort_mode = 0;
            s.byte(needs, u"EmitterNormalsMode") = 2, s.at(needs, u"NormalsSphereCenter") = { 1, 0, 0 }, s.at(needs, u"NormalsCylinderDirection") = { 0, 0, 2 };
            ScriptObject& lock = s.rule(u"OrientationAxisLock");
            s.byte(lock, u"LockAxisFlags") = 5, e.axis_lock = &lock;
            const ParticleStand stand = shown().stand;
            Expect(stand.lock == 5 && Near(stand.up, { 0, 0, 1 }) && Near(stand.right, { 0, 1, 0 }) && Near(stand.centre, { 10, 1, 0 }) && Near(stand.axis, { 0, 0, 2 }), "locked to an axis of their effect");

            // Parts of pictures
            e.has_images = e.has_parameters = true, s.whole(needs, u"SubImages_Horizontal") = 4, s.whole(needs, u"SubImages_Vertical") = 2;
            e.particles.resize(1), e.particles[0].images = { 0, 1.75f, 1, 0.25f, 2, 0 }, e.particles[0].parameters = { 1, 2, 3, 4 };
            const DrawnParticles parts = shown();
            Expect(parts.parts_of_picture && parts.corners[2].on_picture == std::array<float, 8>{ 0.5f, 1, 0.75f, 0.5f, 0.25f, 0, 1, 1 } && parts.corners[2].parameters[3] == 4 && Near(parts.stand.centre, { 1, 0, 0 }), "two parts of a picture");
            s.yes(needs, u"bDirectUV") = true;
            Expect(s.refused([&] { shown(); }), "parts given in dots");
            s.yes(*e.detail, u"bEnabled") = false;
            Expect(shown().corners.empty(), "a level of detail that is switched off");
        }
        {
            // All locks: up, and to the right
            const Vector x{ 0, 1, 0 }, y{ -1, 0, 0 }, z{ 0, 0, 1 }, none{};
            const auto against = [](const Vector& v) { return By(v, -1); };
            const std::pair<Vector, Vector> all[] = { { z, y }, { z, against(x) }, { x, against(y) }, { z, against(y) }, { z, x }, { x, y }, { x, none }, { y, none }, { none, z } };
            bool good = true;
            for (uint8_t i = 1; i <= 9; i++)
            {
                ParticleStand stand;
                stand.lock = i, LockParticles(stand, place, true);
                good = Near(stand.up, all[i - 1].first) && Near(stand.right, all[i - 1].second) && good;
            }
            ParticleStand around;
            around.lock = 9, LockParticles(around, place, false);
            Matrix flat{};
            ParticleStand nowhere;
            nowhere.lock = 7, LockParticles(nowhere, flat, true);
            Expect(good && Near(around.right, { 0, 0, -1 }) && Near(nowhere.up, {}), "all axes");
        }
        {
            // Whole meshes, the last one first
            ScriptObject &form = s.rule(u"TypeDataMesh"), &rules = s.emitter({ &s.detail({}) }), &needs = s.needs(rules);
            Emitter e = s.begun(rules, effect);
            Expect(ReadMeshParticles(s.machine, e, eye.place).empty(), "no meshes");
            e.mesh = &form;
            for (const float x : { 5.0f, 50.0f, 20.0f })
            {
                Particle p = s.particle(e);
                p.place = { x, 0, 0 }, p.size = { 1, 1, 1 }, p.turned = float(std::numbers::pi) / 2, p.mesh_turned = { 0, 0, 90 }, p.age = x == 50 ? 1.0f : 0.5f, p.colour = { x, 0, 0, 1 }, p.parameters = { 1, 2, 3, 4 };
                p.images = { 0, 0.25f, 0.5f, 0.75f, 0.5f, 0 }, p.orbits.resize(1), p.orbits[0].offset = { 0, 4, 0 };
                e.particles.push_back(p);
            }
            s.byte(needs, u"ScreenAlignment") = ParticleStand::Square, s.yes(needs, u"bUseLocalSpace") = false, s.yes(effect, u"AbsoluteScale") = true;
            e.mesh_turns = e.has_images = e.has_parameters = false;
            const auto shown = [&] { return ReadMeshParticles(s.machine, e, eye.place); };
            const auto row = [](const MeshParticle& p, size_t i, const Vector& v) { return std::fabs(p.place.m[i][0] - v.x) + std::fabs(p.place.m[i][1] - v.y) + std::fabs(p.place.m[i][2] - v.z) < 0.01f; };
            const auto plain = shown();
            Expect(plain.size() == 2 && plain[0].color[0] == 20 && plain[1].color[0] == 5 && row(plain[1], 3, { 5, 0, 0 }) && plain[0].part_size == Color{} && plain[0].parameters == Color{ 1, 1, 1, 1 }, "those that still live");
            e.mesh_turns = e.has_images = e.has_parameters = true;
            const auto turned = shown();
            Expect(row(turned[1], 0, { 0, 2, 0 }) && row(turned[1], 1, { -4, 0, 0 }) && row(turned[1], 2, { 0, 0, 6 }) && turned[1].parameters[3] == 4, "turned by their own angles, as large as their effect");
            Expect(turned[0].part == Color{ 0.25f, 0.5f, 0.75f, 0 } && turned[0].next_part == Color{ 0.5f, 0, 0, 0 } && turned[0].part_size == Color{ 1, 1, 0, 0 }, "a part of a picture");
            s.yes(needs, u"bScaleUV") = true, s.whole(needs, u"SubImages_Horizontal") = 4, s.whole(needs, u"SubImages_Vertical") = 2, s.yes(needs, u"bUseLocalSpace") = true;
            const auto own = shown();
            Expect(row(own[1], 0, { -2, 0, 0 }) && row(own[1], 3, { 10, 5, 0 }) && own[0].part_size == Color{ 0.25f, 0.5f, 0, 0 }, "in their effect's space");
            s.byte(needs, u"ScreenAlignment") = ParticleStand::FacingAxis;
            const auto faces = ReadMeshParticles(s.machine, e, { 10, 105, 0 }), there = ReadMeshParticles(s.machine, e, { 10, 5, 0 });
            Expect(row(faces[1], 0, { 0, 2, 0 }) && row(faces[1], 3, { 10, 5, 0 }) && std::fabs(std::fabs(faces[1].place.m[1][2]) - 4) < 0.01f, "their front to the eye, turned around that");
            Expect(row(there[1], 0, { 2, 0, 0 }), "an eye in their middle");
            s.byte(needs, u"ScreenAlignment") = ParticleStand::Square;
            MeshParticleLook look;
            look.scale = { 1, 1, 1 }, look.place = place, look.circles = 0, look.turns = true;
            Expect(row(PlacesOfMeshes(e.particles, 1, look, {})[0], 3, { 1, 0, 0 }) && (look.own = true, row(PlacesOfMeshes(e.particles, 1, look, {})[0], 3, { 6, 5, 0 })), "where they circle");
            s.byte(form, u"MeshAlignment") = 1;
            const bool no_wind = !s.refused([&] { shown(); }) && (s.byte(needs, u"ScreenAlignment") = ParticleStand::FacingAxis, s.refused([&] { shown(); }));
            s.byte(form, u"MeshAlignment") = 0, s.byte(form, u"AxisLockOption") = 2;
            const bool no_lock = s.refused([&] { shown(); });
            s.real(form, u"Yaw") = 3;
            Expect(no_wind && no_lock && s.refused([&] { shown(); }), "what no effect of the game asks for");
            s.yes(*e.detail, u"bEnabled") = false;
            Expect(shown().empty(), "meshes of a level of detail that is switched off");
        }
        {
            // What their shader is told
            CompiledShader shader;
            uint16_t at = 0;
            for (const auto& [name, count] : std::initializer_list<std::pair<std::string_view, uint16_t>>{ { "CameraWorldPosition", 1 }, { "CameraRight", 1 }, { "CameraUp", 1 }, { "LocalToWorld", 4 }, { "AxisRotationVectors", 2 }, { "AxisRotationVectorSourceIndex", 1 },
                     { "ParticleUpRightResultScalars", 1 }, { "NormalsType", 1 }, { "NormalsSphereCenter", 1 }, { "NormalsCylinderUnitDirection", 1 } })
                shader.shape_places.push_back({ name, { at, uint16_t(count * 16), 0 } }), at = uint16_t(at + count * 16);
            const auto told = [&](const ParticleStand& stand) {
                Constants values;
                FillParticles(shader, values, stand, place, { 1, 2, 3 }, { 0, 1, 0 }, { 0, 0, 1 });
                return values.values;
            };
            ParticleStand stand;
            const auto usual = told(stand);
            Expect(Near(usual[0], Four{}) && Near(usual[1], Four{ 0, 0, -1, 0 }) && Near(usual[2], Four{ 0, -1, 0, 0 }) && Near(usual[3], Four{ 0, 1, 0, 0 }) && Near(usual[10], Four{ 1, 0, 0, 0 }), "towards the eye");
            stand.shape = ParticleStand::AlongTheWay;
            Expect(Near(told(stand)[10], Four{ 0, 1, 0, 0 }), "along their way");
            stand.lock = 1, stand.up = { 0, 0, 1 }, stand.right = { 1, 0, 0 };
            const auto locked = told(stand);
            Expect(Near(locked[1], Four{ 1, 0, 0, 0 }) && Near(locked[2], Four{ 0, 0, 1, 0 }) && Near(locked[10], Four{ 1, 0, 0, 0 }), "locked");
            stand.lock = 7, stand.normals = 2, stand.centre = { 4, 5, 6 }, stand.axis = { 0, 2, 0 };
            const auto upright = told(stand);
            stand.lock = 9;
            const auto other = told(stand);
            Expect(Near(upright[7], Four{ 0, 0, 1, 1 }) && Near(upright[9], Four{}) && Near(upright[10], Four{ 0, 0, 1, 0 }) && Near(other[8], Four{ 1, 0, 0, -1 }) && Near(other[9], Four{ 1, 0, 0, 0 }), "around an axis");
            Expect(upright[11][0] == 2 && Near(upright[12], Four{ 3, 3, 3, 0 }) && Near(upright[13], Four{ 0, 1, 0, 0 }), "light as on a tube");
        }
    }

    // The glow of a lamp that stands at 100, 0, 0 and looks back to the eye in the middle of the world. The eye looks along X, and its picture is as wide as high
    void Flares(Stage& s)
    {
        using namespace Scene;
        ScriptObject &flare = s.component(u"LensFlareComponent"), &pattern = s.make(u"LensFlare"), &a = s.make(u"Object"), &b = s.make(u"Object");
        Matrix& stands = Field<Matrix>(s.machine, flare, u"LocalToWorld");
        stands = {}, stands.m[0][0] = stands.m[1][1] = -1, stands.m[2][2] = stands.m[3][3] = 1, stands.m[3][0] = 100;
        FlareEye eye{ {}, {}, {}, { 1, 0, 0 } };
        eye.onto_screen.m = { { { 0, 0, 1, 1 }, { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, -1, 0 } } }, eye.back = eye.onto_screen.Inverse();

        // From where it can be seen
        const auto strength = [&] { return StrengthOfFlare(s.machine, flare, eye); };
        const auto cone = [&](float inner, float outer, float radius) { s.real(flare, u"InnerCone") = inner, s.real(flare, u"OuterCone") = outer, s.real(flare, u"Radius") = radius; };
        const auto lamp_at = [&](float x, float y) { stands.m[3][0] = x, stands.m[3][1] = y; };
        s.real(flare, u"ConeFudgeFactor") = 1;
        Expect(strength() == 1.0f, "a lamp without a cone glows everywhere");
        cone(0, 0, 99);
        const bool far_away = !strength();
        cone(0, 0, 101);
        Expect(far_away && strength() == 1.0f, "or as far as it is to");
        lamp_at(-100, 0);
        Expect(!strength(), "not behind the eye");
        lamp_at(100, 100), cone(10, 110, 0), eye.ahead = { 0, 1, 0 };
        Expect(strength() == 1.0f, "an angle at the lamp and one at the eye can make up for each other");
        eye.ahead = { 1, 1, 0 };
        Expect(Same(strength().value_or(-1), 1 - (45 - 10) / (89.991f - 10)), "to the side it is weaker");
        cone(10, 40, 0);
        const bool outside = !strength();
        cone(50, 40, 0);
        Expect(outside && strength() == 1.0f, "outside of the cone there is none, and the inner one counts first");
        stands.m[0][0] = 1;
        Expect(!strength(), "and none behind the lamp");
        stands.m[0][0] = -1, eye.ahead = { 1, 0, 0 }, lamp_at(100, 50);

        // Its squares
        const auto materials = [&](std::initializer_list<ScriptObject*> all) {
            ScriptArray& to = s.more(flare, u"Materials").Get<ScriptArray>(u"ElementMaterials");
            ResizeArray(InList(s.machine, flare, u"Materials", s.list(flare, u"Materials"), 0).ElementOf(u"ElementMaterials"), to, int32_t(all.size()));
            std::copy(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(to.data));
        };
        const auto part = [&](const Members& one, float along) {
            const auto number = [&](const char16_t* n, float v) { s.real(*(one.Inside(n).Get<ScriptObject*>(u"Distribution") = &s.make(u"DistributionFloatConstant")), u"Constant") = v; };
            const auto three = [&](const char16_t* n, const Vector& v) { s.at(*(one.Inside(n).Get<ScriptObject*>(u"Distribution") = &s.make(u"DistributionVectorConstant")), u"Constant") = v; };
            one.Get<float>(u"RayDistance") = along, one.Get<bool>(u"bIsEnabled") = true, one.Get<Vector>(u"Size") = { 4, 6, 0 };
            number(u"Scaling", 2), number(u"Rotation", 0.5f), number(u"Alpha", 0.5f), number(u"DistMap_Alpha", 0.5f);
            three(u"AxisScaling", { 1, 2, 3 }), three(u"Color", { 1, 2, 3 }), three(u"DistMap_Scale", { 2, 2, 2 }), three(u"DistMap_Color", { 1, 0.5f, 1 });
        };
        const auto squares = [&] { return SquaresOfFlare(s.machine, s.state, flare, eye, 0.75f); };
        Expect(squares().empty(), "without a pattern there is nothing");
        s.in(flare, u"Template") = &pattern, Field<Color>(s.machine, flare, u"SourceColor") = { 2, 1, 1, 0.5f }, s.byte(pattern, u"SourceDPG") = 1, s.byte(pattern, u"ReflectionsDPG") = 2;
        part(Inside(s.machine, pattern, u"SourceElement"), 0), materials({ &a, &b });
        for (const float along : { 1.0f, 0.5f, 0.25f })
            part(s.more(pattern, u"Reflections"), along), materials({ &b });
        s.more(pattern, u"Reflections").Get<bool>(u"bIsEnabled") = true, materials({});
        const auto reflection = [&](int32_t i) { return InList(s.machine, pattern, u"Reflections", s.list(pattern, u"Reflections"), i); };
        auto all = squares();
        Expect(all.size() == 4 && all[0].material == &a && !all[0].in_front && all[0].world.m[3][0] == 100, "first the lamp, in its own space");
        if (all.size() != 4)
            return;
        const FlareCorner& lamp = all[0].corners[3];
        Expect(lamp.place == Color{ 0, 0, 0, 1 } && lamp.size == Color{ 8, 12, 2, 4 } && lamp.turned == 0.5f && lamp.color == Color{ 1, 1, 3, 0.25f } && lamp.on_picture == std::array{ 1.0f, 1.0f }, "how large it is and its color");
        Expect(Same(lamp.distances[0], 0.5f) && lamp.distances[1] == 0 && lamp.distances[2] == 0 && lamp.distances[3] == 0.75f, "and where in the picture");
        Expect(all[1].corners[0].distances[2] == 0.25f && all[2].corners[0].distances[2] == 0.5f && all[3].corners[0].distances[2] == 1 && all[1].in_front && all[1].material == &b && all[1].world.m[3][0] == 0, "then the others, the nearest first");
        const FlareCorner& last = all[3].corners[0];
        // 0.1 deep in this picture is where X is 1 / 0.9
        Expect(Near(Vector{ last.place[0], last.place[1], last.place[2] }, Vector{ 1 / 0.9f, -0.5f / 0.9f, 0 }) && Same(last.size[0], 8 / 0.9f) && last.size[2] == 2, "the last one on the other side of the middle");
        Expect(Same(last.distances[0], 0.5f) && Same(last.distances[1], 0.5f), "as far from there as the lamp");

        // Other ways to count
        lamp_at(100, 50), stands.m[3][2] = 50;
        reflection(0).Get<bool>(u"bNormalizeRadialDistance") = reflection(0).Get<bool>(u"bModulateColorBySource") = true, reflection(1).Get<bool>(u"bNormalizeRadialDistance") = true;
        ScriptObject& index = *(reflection(0).Inside(u"LFMaterialIndex").Get<ScriptObject*>(u"Distribution") = &s.make(u"DistributionFloatConstant"));
        s.real(index, u"Constant") = 7;
        all = squares();
        Expect(all.size() == 4 && Same(all[3].corners[0].distances[0], 0.5f) && all[3].corners[0].color == Color{ 2, 1, 3, 0.125f }, "the edge can count as far away in every direction, and the lamp can color it");
        Expect(all.size() == 4 && all[3].material == &b, "a number without a material means the first");
        lamp_at(100, 20), stands.m[3][2] = 10;
        all = squares();
        Expect(all.size() == 4 && Same(all[3].corners[0].distances[0], 0.2f), "the wider way counts");
        reflection(0).Get<bool>(u"bUseSourceDistance") = true;
        s.points<float>(*(reflection(0).Inside(u"Scaling").Get<ScriptObject*>(u"Distribution") = &s.make(u"DistributionFloatConstantCurve")), { { 0.0f, 0.0f }, { 1.0f, 1.0f } });
        all = squares();
        Expect(all.size() == 4 && Same(all[3].corners[0].size[0], 4 * all[3].corners[0].distances[1] / 0.9f), "and it can go by how far the lamp is away");

        // How much of it nothing covers
        ScriptObject& engine = *s.state.engine;
        s.real(engine, u"MaxTrackedOcclusionIncrement") = s.real(engine, u"TrackedOcclusionStepSize") = 0.1f;
        const Members bounds = Inside(s.machine, flare, u"Bounds");
        bounds.Get<Vector>(u"Origin") = { 100, 0, 0 }, bounds.Get<Vector>(u"BoxExtent") = { 9, 9, 9 };
        const FlareBox box = BoxOfFlare(s.machine, flare);
        Expect(Near(box.half, { 11, 11, 11 }) && box.Holds({ 90, 1, 1 }) && !box.Holds({ 88, 1, 1 }) && Near(box.Corners()[5], { 111, -11, 11 }), "a box a little larger than the glow");
        const auto uncovered = [&](float before, float counted, const FlareBox& of) { return Uncovered(s.machine, s.state, before, counted, of, eye.onto_screen, 100, 100); };
        const float whole = 12 * 12 / 10000.0f; // 11 of 89 to each side, in pixels
        Expect(Same(uncovered(0, whole, box), 0.1f) && Same(uncovered(0.95f, whole, box), 1) && Same(uncovered(1, 0, box), 0.9f) && Same(uncovered(0.45f, whole / 2, box), 0.5f), "it changes in small steps");
        Expect(Same(uncovered(0.05f, 1, { { -100, 0, 0 }, { 1, 1, 1 } }), 0), "nothing of what is behind the eye");

        // What its shaders hear
        CompiledShader shader;
        shader.shape_places = { { "CameraRight", { 0, 16, 0 } }, { "CameraUp", { 16, 16, 0 } }, { "LocalToWorld", { 32, 64, 0 } } };
        Constants heard;
        Scene::FillFlare(shader, heard, stands, eye.back);
        Expect(heard.values[0] == Color{ 0, 0, -1, 0 } && heard.values[1] == Color{ 0, -1, 0, 0 } && heard.values[5][0] == 100, "how the squares stand");
    }

    // Fog that fills a shape, as its shaders hear of it from an eye at 10, 20, 30
    void Copies(Stage& s)
    {
        using namespace Scene;
        ScriptObject& many = s.component(u"FoliageComponent");
        s.real(many, u"MaxDrawRadius") = 100, s.real(many, u"MinTransitionRadius") = 50, s.at(many, u"MaxScale") = { 1, 3, 2 };
        const auto add = [&](const Vector& at) {
            const Members one = s.more(many, u"LitInstances");
            one.Get<Vector>(u"Location") = at, one.Get<Vector>(u"Scale") = { 2, 3, 4 }, one.Get<Vector>(u"CustomShaderParameter") = { at.x, 0, 0 }, one.Get<float>(u"DistanceFactorSquared") = 1;
            one.Get<Vector>(u"XAxis") = { 1, 0, 0 }, one.Get<Vector>(u"YAxis") = { 0, 2, 0 }, one.Get<Vector>(u"ZAxis") = { 0, 0, 3 };
            return one;
        };
        const auto of = [&](int32_t i) { return InList(s.machine, many, u"LitInstances", s.list(many, u"LitInstances"), i); };
        std::vector<float> asked;
        const auto read = [&] {
            asked.clear();
            return ReadCopies(s.machine, many, { 3, 0, 4 }, 5, { 10, 0, 0 }, [&](const Vector& at, float radius) { return asked.push_back(radius), at.y < 90; });
        };
        add({ 40, 0, 0 });
        Expect(read().empty() && asked == std::vector{ 30.0f }, "one copy alone is not drawn; a copy counts as large as the largest may be");
        add({ 85, 0, 0 }), add({ 110, 0, 0 }), add({ 10, 95, 0 });
        auto all = read();
        Expect(all.size() == 2 && asked.size() == 3, "neither what is too far away nor what is not in view");
        if (all.size() != 2)
            return;
        Expect(all[0].at == Vector{ 30, 0, 0 } && all[0].own.x == 40 && all[0].x == Vector{ 1, 0, 0 } && all[0].y == Vector{ 0, 2, 0 } && all[0].z == Vector{ 0, 0, 3 }, "near by, a copy is as large as it was made");
        Expect(Same(all[1].x.x, 0.5f) && Same(all[1].y.y, 1) && Same(all[1].z.z, 1.5f), "and gets smaller towards the end");
        of(1).Get<float>(u"DistanceFactorSquared") = 4;
        Expect(read().empty(), "some go sooner than others");
        of(1).Get<float>(u"DistanceFactorSquared") = 1;

        // Those that turn to the eye
        of(0).Get<bool>(u"bUseInstancedMeshAsBillboard") = of(1).Get<bool>(u"bUseInstancedMeshAsBillboard") = of(1).Get<bool>(u"bUseZRotationOnly") = true;
        of(0).Get<Vector>(u"Location") = { 40, 0, 30 }, of(1).Get<Vector>(u"Location") = { 10, 60, 30 };
        all = read();
        const float slope = std::sqrt(0.5f);
        Expect(all.size() == 2 && Near(all[0].x, Vector{ 2 * slope, 0, 2 * slope }) && Near(all[0].y, Vector{ 0, 3, 0 }) && Near(all[0].z, Vector{ -4 * slope, 0, 4 * slope }), "one turns to the eye");
        Expect(all.size() == 2 && Near(all[1].x, Vector{ 0, 2, 0 }) && Near(all[1].y, Vector{ -3, 0, 0 }) && Near(all[1].z, Vector{ 0, 0, 4 }), "one stays upright");

        // Their corners
        DrawnLevel mesh;
        mesh.corners = 30000, mesh.places.resize(30000), mesh.along.resize(30000), mesh.away.resize(30000), mesh.picture_sets = 2, mesh.picture_places.resize(60000);
        mesh.places[1] = { 1, 2, 3 }, mesh.along[1] = { 1, 2, 3, 4 }, mesh.away[1] = { 5, 6, 7, 8 }, mesh.picture_places[2] = { 0.25f, 0.5f }, mesh.picture_places[3] = { 0.75f, 1 }, mesh.order = { 0, 1, 2 };
        all.push_back(all[0]);
        const DrawnCopies first = CornersOfCopies(mesh, all, 0), rest = CornersOfCopies(mesh, all, first.next);
        Expect(first.next == 2 && first.corners.size() == 60000 && first.order == std::vector<uint16_t>{ 0, 1, 2, 30000, 30001, 30002 }, "as many at once as 16 bits can count");
        Expect(rest.next == 3 && rest.corners.size() == 30000 && rest.order == mesh.order, "then the others");
        const CopyCorner& corner = first.corners[30001];
        Expect(corner.place == Vector{ 1, 2, 3 } && corner.along == Color{ 1, 2, 3, 4 } && corner.away == Color{ 5, 6, 7, 8 } && corner.at == all[1].at && corner.z == all[1].z, "a corner knows its copy");
        Expect(corner.on_picture[0][1] == 0.5f && corner.on_picture[1][0] == 0.75f && corner.on_picture[3][0] == 0.75f, "and its places on pictures, the last one for all that are missing");
        Expect(CornersOfCopies({}, all, 0).next == 3, "a mesh without corners is done at once");

        s.real(many, u"SwayScale") = 1;
        bool refused = false;
        try
        {
            read();
        }
        catch (const NotWritten&)
        {
            refused = true;
        }
        Expect(refused, "no level has any that sway");
    }

    void Hazes(Stage& s)
    {
        using namespace Scene;
        ScriptObject &shape = s.component(u"PrimitiveComponent"), &even = s.make(u"FogVolumeConstantDensityComponent"), &under = s.make(u"FogVolumeLinearHalfspaceDensityComponent"),
                     &ball = s.make(u"FogVolumeSphericalDensityComponent");
        const auto seen = [&](ScriptObject* fog) {
            s.in(shape, u"FogVolumeComponent") = fog;
            return HazeOf(s.machine, shape, { 10, 20, 30 });
        };
        Expect(!seen(nullptr) && !seen(&even), "a shape without fog, and fog that is not dense at all");
        s.real(even, u"Density") = 0.5f, s.real(even, u"StartDistance") = 7;
        const auto first = seen(&even);
        Expect(first && first->first == Color{ 0.5f, 0, 0, 0 } && first->second == Color{} && first->most == 500000 && first->start == 7 && first->Policy() == "FConstantDensityPolicy", "as dense everywhere");
        s.real(under, u"PlaneDistanceFactor") = 2;
        const Members plane = Inside(s.machine, under, u"HalfspacePlane");
        plane.Get<float>(u"Z") = 1, plane.Get<float>(u"W") = 100;
        const auto second = seen(&under);
        Expect(second && second->second == Color{ 0, 0, 1, 130 } && second->most == 200000 && second->Policy() == "FLinearHalfspaceDensityPolicy", "denser under a plane");
        s.real(ball, u"MaxDensity") = 1, s.at(ball, u"SphereCenter") = { 110, 20, 0 }, s.real(ball, u"SphereRadius") = 9;
        const auto third = seen(&ball);
        Expect(third && third->second == Color{ 100, 0, -30, 9 } && third->most == 250000 && third->Policy() == "FSphereDensityPolicy", "in a ball");
        bool refused = false;
        try
        {
            seen(&s.make(u"FogVolumeConeDensityComponent"));
        }
        catch (const NotWritten&)
        {
            refused = true;
        }
        Expect(refused, "no level has it in a cone");
        if (!third)
            return;
        CompiledShader shader;
        shader.places = { { "FirstDensityFunctionParameters", { 0, 16, 0 } }, { "SecondDensityFunctionParameters", { 16, 16, 0 } }, { "InvMaxIntegral", { 32, 4, 0 } }, { "ScreenToWorld", { 48, 64, 0 } }, { "MaxIntegral", { 112, 4, 0 } } };
        Constants heard;
        third->Fill(shader, heard, Matrix::FromRotationAndOrigin({}, { 1, 2, 3 }));
        Expect(heard.values[0][0] == 1 && heard.values[1] == Color{ 100, 0, -30, 9 } && heard.values[2][0] == 1 / 250000.0f && heard.values[6] == Color{ 1, 2, 3, 1 } && heard.values[7][0] == 250000, "what its shaders hear");
    }

    void Mirrors(Stage& s)
    {
        using namespace Scene;
        const auto near_to = [](const Vector& a, const Vector& b) { return std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z) < 0.01f; };
        ScriptObject &mirror = s.make(u"SceneCaptureReflectComponent"), &wall = s.actor(u"Mirror", { 100, 0, 0 });
        Expect(FlatOf(s.machine, mirror) == Color{ 0, 0, 1, 0 }, "the glass of a mirror that is nobody's lies flat");
        s.in(mirror, u"Owner") = &wall, Field<Rotator>(s.machine, wall, u"Rotation") = { 0, 32768, 0 };
        const Color flat = FlatOf(s.machine, mirror);
        Expect(std::fabs(flat[0] + 1) < 1e-6f && std::fabs(flat[3] + 100) < 1e-4f, "its glass looks where it looks");

        // An eye before it that looks along x, and sees as far aside as ahead
        Seeing eye;
        eye.eye = { 40, 10, 5 };
        eye.axes.m = { { { 0, 0, 1, 0 }, { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 0, 1 } } };
        eye.lens.m = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 0.999f, 1 }, { 0, 0, -9.99f, 0 } } };
        const Seeing other = InMirror(eye, flat);
        Expect(near_to(other.eye, { 160, 10, 5 }) && other.turned && InMirror(other, flat).turned == false && near_to(InMirror(other, flat).eye, eye.eye), "behind the glass, as far as before it");
        const auto seen = [&](const Vector& at) { // where it is on the screen, and how deep
            const Matrix there = Matrix::FromRotationAndOrigin({}, at) * other.FromWorld() * other.lens;
            return Vector{ there.m[3][0] / there.m[3][3], there.m[3][1] / there.m[3][3], there.m[3][2] / there.m[3][3] };
        };
        const Matrix straight = Matrix::FromRotationAndOrigin({}, { 100, 30, 15 }) * eye.FromWorld() * eye.lens;
        const Vector glass = seen({ 100, 30, 15 });
        Expect(std::fabs(glass.x - straight.m[3][0] / straight.m[3][3]) < 1e-4f && std::fabs(glass.y - straight.m[3][1] / straight.m[3][3]) < 1e-4f && std::fabs(glass.z) < 1e-4f, "what is on the glass is where one sees it, and is nearest");
        Expect(seen({ 50, 20, 9 }).z > 0 && seen({ 130, 20, 9 }).z < 0, "what is behind the glass is not in it");

        // When
        s.real(mirror, u"FrameRate") = 30;
        Expect(!IsDue(s.machine, mirror, 1, 1.01f, eye.eye) && IsDue(s.machine, mirror, 1, 1.05f, eye.eye) && !IsDue(s.machine, mirror, 5, 1, eye.eye), "31 times a second");
        s.real(mirror, u"MaxUpdateDist") = 50;
        Expect(!IsDue(s.machine, mirror, 1, 2, eye.eye), "nobody is near");
        s.real(mirror, u"MaxUpdateDist") = 70;
        Expect(IsDue(s.machine, mirror, 1, 2, eye.eye), "somebody is near");
        s.yes(mirror, u"bSkipUpdateIfOwnerOccluded") = true, s.real(wall, u"LastRenderTime") = 0.5f;
        Expect(!IsDue(s.machine, mirror, 1, 2, eye.eye), "nobody has seen it for long");
        s.yes(mirror, u"bSkipUpdateIfOwnerOccluded") = false, s.real(mirror, u"FrameRate") = -1;
        Expect(IsDue(s.machine, mirror, 0, 2, eye.eye) && !IsDue(s.machine, mirror, 1, 2, eye.eye), "only once");

        // What
        const auto shows = [&](uint8_t mode) { return s.byte(mirror, u"ViewMode") = mode, ShownIn(s.machine, mirror); };
        Expect(shows(0).lights && shows(0).shadows && !shows(0).fog && !shows(0).effects && !shows(1).lights && shows(2).lights && !shows(2).shadows && !shows(3).lights, "as its kind of view says");
        s.yes(mirror, u"bEnableFog") = s.yes(mirror, u"bEnablePostProcess") = true;
        Expect(shows(2).fog && shows(2).effects && !shows(3).effects, "fog and effects when it wants them");

        ScriptObject& camera = s.make(u"SceneCapture2DComponent");
        Field<Matrix>(s.machine, camera, u"ViewMatrix") = eye.FromWorld(), Field<Matrix>(s.machine, camera, u"ProjMatrix") = eye.lens;
        const Seeing through = ThroughCamera(s.machine, camera);
        Expect(near_to(through.eye, eye.eye) && through.axes.m == eye.axes.m && through.lens.m == eye.lens.m && !through.turned, "what a camera in the level sees");
    }

    // Shafts of light: where they come from on the picture, and how much of them is seen from there
    void Shafts(Stage& s)
    {
        using namespace Scene;
        // An eye in the middle that looks along x and sees as far aside as ahead
        Matrix onto_screen;
        onto_screen.m = { { { 0, 0, 0.999f, 1 }, { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, -9.99f, 0 } } };
        ScriptObject& lamp = s.make(u"PointLightComponent");
        Field<Matrix>(s.machine, lamp, u"LightToWorld") = Matrix::FromRotationAndOrigin({}, { 300, 150, 0 });
        s.real(lamp, u"Radius") = 200, s.real(lamp, u"BloomScale") = 2, s.real(lamp, u"OcclusionDepthRange") = 400, s.real(lamp, u"RadialBlurPercent") = 50, s.real(lamp, u"OcclusionMaskDarkness") = 0.25f;
        s.real(lamp, u"BloomThreshold") = 0.125f, s.real(lamp, u"BloomScreenBlendThreshold") = 3;
        Inside(s.machine, lamp, u"BloomTint").Get<uint8_t>(u"R") = 255;
        const auto of = [&](ScriptObject& light) { return ShaftsOf(s.machine, light, {}, onto_screen, 1280, 720); };
        Expect(!of(lamp), "only lamps that want them have shafts of light");
        s.yes(lamp, u"bRenderLightShafts") = true;
        const std::optional<LightShafts> shafts = of(lamp);
        Expect(shafts && shafts->has_place, "a lamp before the eye has them");
        if (!shafts)
            return;
        const auto near_to = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
        Expect(near_to(shafts->shape[1], 16 / 9.0f) && near_to(shafts->middle[0], 0.75f) && near_to(shafts->middle[1], 0.5f * 9 / 16), "where the lamp is, on a picture as high as it is wide");
        const float away = std::sqrt(300.0f * 300 + 150 * 150) + 200;
        Expect(shafts->place == Color{ 300, 150, 0, 200 } && near_to(shafts->eye[3], away) && near_to(shafts->faded, away / 1000), "the farther away, the less is seen");
        Expect(near_to(shafts->inside[2], 319 / 320.0f) && near_to(shafts->inside[3], 179 / 180.0f), "what is beside the picture does not count");
        Expect(shafts->how == Color{ 1 / 400.0f, 2, 0.5f, 0.25f } && shafts->tint == Color{ 1, 0, 0, 0.125f } && shafts->least == 3, "as its settings say");

        CompiledShader pixels;
        pixels.places = { { "DistanceFade", { 16, 16, 0 } }, { "BloomTintAndThreshold", { 32, 16, 0 } } };
        Constants values;
        shafts->Fill(pixels, values);
        Expect(values.values[1][0] == shafts->faded && values.values[2] == shafts->tint && values.values[0] == Color{}, "the shader hears what it asks for");

        s.real(lamp, u"Radius") = 100;
        Expect(!of(lamp), "too far away");
        s.real(lamp, u"Radius") = 200, s.real(lamp, u"BloomScale") = 0;
        Expect(of(lamp).has_value(), "one that only darkens");
        s.real(lamp, u"OcclusionMaskDarkness") = 1;
        Expect(!of(lamp), "one that does neither");
        s.real(lamp, u"BloomScale") = 2, Field<Matrix>(s.machine, lamp, u"LightToWorld") = Matrix::FromRotationAndOrigin({}, { -300, 0, 0 });
        Expect(!of(lamp), "behind the eye");

        ScriptObject& sun = s.make(u"DirectionalLightComponent");
        s.yes(sun, u"bRenderLightShafts") = true, s.real(sun, u"BloomScale") = 1, s.real(sun, u"TraceDistance") = 100000, s.real(sun, u"OcclusionDepthRange") = 1;
        Matrix to_light{};
        to_light.m[0][2] = -1; // it shines against x
        Field<Matrix>(s.machine, sun, u"WorldToLight") = to_light;
        const std::optional<LightShafts> far_away = of(sun);
        Expect(far_away && !far_away->has_place && far_away->faded == 0 && near_to(far_away->middle[0], 0.5f) && far_away->place[0] == 100000, "the sun is never too far away");
        ScriptObject& sky = s.make(u"SkyLightComponent");
        s.yes(sky, u"bRenderLightShafts") = true, s.real(sky, u"BloomScale") = 1;
        Expect(!of(sky), "the sky comes from nowhere");
    }

    // Beams: lines from one place to another
    void Beams(Stage& s)
    {
        ScriptObject& effect = s.component();
        Field<Matrix>(s.machine, effect, u"LocalToWorld") = Matrix::FromRotationAndOrigin({ 0, 16384, 0 }, { 100, 0, 0 }); // ahead is y
        struct Parts
        {
            ScriptObject *type, *source, *target, *noise, *change, *detail, *rules;
        };
        const auto ends_of = [&](ScriptObject& noise) { // the table that says how far it may tremble
            const Members range = s.raw(noise, u"NoiseRange");
            ScriptArray& table = range.Get<ScriptArray>(u"LookupTable");
            if (!table.count)
                InsertInArray(*range.Type().by_name.at(s.name(u"LookupTable"))->element, table, 0, 2);
            return reinterpret_cast<float*>(table.data);
        };
        // A beam that is always there, from the effect to 200 units in front of it, in four parts
        const auto line = [&](bool with_rules) {
            Parts p{};
            std::vector<ScriptObject*> all;
            if (with_rules)
            {
                p.source = &s.rule(u"BeamSource"), p.target = &s.rule(u"BeamTarget"), p.noise = &s.rule(u"BeamNoise"), p.change = &s.rule(u"BeamModifier");
                s.byte(*p.source, u"SourceMethod") = 2, s.byte(*p.source, u"SourceTangentMethod") = 2, s.byte(*p.target, u"TargetTangentMethod") = 2;
                s.fixed(*p.source, u"Source", Vector{ 1, 0, 0 }), s.fixed(*p.source, u"SourceTangent", Vector{ 0, 1, 0 }), s.fixed(*p.source, u"SourceStrength", 1.0f);
                s.fixed(*p.target, u"Target", Vector{ 200, 0, 0 }), s.fixed(*p.target, u"TargetTangent", Vector{ 0, 1, 0 }), s.fixed(*p.target, u"TargetStrength", 1.0f);
                s.fixed(*p.noise, u"NoiseRange", Vector{ 0, 0, 0 }), s.fixed(*p.noise, u"NoiseScale", 0.5f);
                s.fixed(*p.change, u"Position", Vector{ 0, 0, 5 }), s.fixed(*p.change, u"Tangent", Vector{ 2, 0, 0 }), s.fixed(*p.change, u"Strength", 3.0f);
                ends_of(*p.noise);
                all = { p.source, p.target, p.noise, p.change };
            }
            ScriptObject& lives = s.rule(u"Lifetime");
            s.fixed(lives, u"Lifetime", 100.0f), all.push_back(&lives);
            p.type = &s.rule(u"TypeDataBeam2"), s.byte(*p.type, u"BeamMethod") = with_rules ? 1 : 0, s.whole(*p.type, u"InterpolationPoints") = 4, s.yes(*p.type, u"bAlwaysOn") = true;
            s.fixed(*p.type, u"Distance", 200.0f), s.fixed(*p.type, u"TaperFactor", 2.0f), s.timed(*p.type, u"TaperScale", 1.0f);
            p.detail = &s.detail(all), s.in(*p.detail, u"TypeDataModule") = p.type;
            s.real(s.needs(*(p.rules = &s.emitter({ p.detail }))), u"EmitterDuration") = 1000;
            return p;
        };
        const auto tick = [&](Emitter& e, float seconds) { TickEmitter(s.machine, s.state, e, seconds, false); };
        {
            const Parts p = line(false);
            s.yes(s.needs(*p.rules), u"bUseLocalSpace") = true;
            Emitter e = s.begun(*p.rules, effect);
            Expect(e.beams.most == 1 && !s.yes(s.needs(*p.rules), u"bUseLocalSpace") && s.whole(*p.type, u"MaxBeamCount") == 1, "at least one beam, and in the world's space");
            tick(e, 0.1f);
            Expect(e.particles.size() == 1 && e.particles[0].beam, "it is there at once");
            const ParticleBeam& b = *e.particles[0].beam;
            Expect(Near(b.source, { 100, 0, 0 }) && Near(b.target, { 100, 200, 0 }) && Near(b.way, { 0, 1, 0 }) && b.arrived, "without rules it goes ahead as far as it says");
            Expect(b.steps == 4 && Same(b.step, 50) && b.bends == 4 && b.triangles == 8, "in parts");
            Expect(b.points.size() == 4 && Near(b.points[3], b.target) && b.points[0].y < b.points[1].y, "to its end");
            Expect(e.bounds.any && Near(e.bounds.low, { 99, -1, -1 }) && Near(e.bounds.high, { 101, 201, 1 }), "and it knows its space");
            tick(e, 0.1f);
            Expect(e.particles.size() == 1, "never more than are allowed");
        }
        {
            const Parts p = line(false);
            s.real(*p.type, u"Speed") = 100, s.byte(*p.type, u"TaperMethod") = 1;
            Emitter e = s.begun(*p.rules, effect);
            tick(e, 0.5f);
            const ParticleBeam& b = *e.particles[0].beam;
            Expect(b.taper.size() == 5 && Same(b.taper[0], 0) && Same(b.taper[2], 1) && Same(b.taper[4], 2), "it grows wider from end to end");
            Field<Matrix>(s.machine, effect, u"LocalToWorld") = Field<Matrix>(s.machine, effect, u"LocalToWorld");
            const float at = e.particles[0].place.y;
            Expect(!b.arrived && at < 200, "its front flies");
            tick(e, 0.25f);
            Expect(Same(e.particles[0].place.y, at + 25) && b.steps == int32_t((at + 25) / 50), "at its speed");
            tick(e, 10);
            tick(e, 0.1f);
            Expect(b.steps == 4 && b.arrived && Near(e.particles[0].place, b.target), "until it is there");
        }
        {
            const Parts p = line(true);
            Emitter e = s.begun(*p.rules, effect);
            Expect(s.of(*p.detail, u"SpawnModules", 0)->type->id == s.program.Find(u"Engine.ParticleModuleBeamModifier") || e.beams.source == p.source, "the rules of beams are found");
            Expect(e.beams.target == p.target && e.beams.noise == p.noise && !e.beams.source_change, "a modifier that changes nothing is none");
            tick(e, 0.1f);
            const ParticleBeam& b = *e.particles[0].beam;
            Expect(Near(b.source, { 100, 0, 0 }) && Near(b.target, { 100, 200, 0 }) && Near(b.source_way, { 0, 1, 0 }) && b.source_strength == 1 && b.target_strength == 1, "from the effect to a place in its space");
            s.yes(*p.target, u"bTargetAbsolute") = true, tick(e, 0.1f);
            Expect(Near(b.target, { 200, 0, 0 }), "or in the world's");
            s.yes(*p.target, u"bLockTarget") = true, s.yes(*p.target, u"bTargetAbsolute") = false, tick(e, 0.1f);
            Expect(Near(b.target, { 200, 0, 0 }), "a locked end stays");
            s.byte(*p.source, u"SourceMethod") = 0, tick(e, 0.1f);
            Expect(Near(b.source, { 100, 1, 0 }), "a beginning beside the effect");
            e.particles[0].flags |= Particle::kFrozen, s.byte(*p.source, u"SourceMethod") = 2, tick(e, 0.1f);
            Expect(Near(b.source, { 100, 1, 0 }), "a frozen one does nothing");
        }
        {
            const Parts p = line(true);
            s.byte(*p.source, u"SourceMethod") = 4, s.named(*p.source, u"SourceName") = s.name(u"From"), s.byte(*p.target, u"TargetMethod") = 4, s.named(*p.target, u"TargetName") = s.name(u"To");
            s.call(effect, u"SetActorParameter", s.name(u"From"), s.cart);
            Emitter e = s.begun(*p.rules, effect);
            s.at(*s.cart, u"Location") = { 7, 8, 9 }, tick(e, 0.1f);
            const ParticleBeam& b = *e.particles[0].beam;
            Expect(Near(b.source, { 7, 8, 9 }) && e.beams.source_actor == s.cart, "from an actor");
            Expect(Near(b.target, { 100, 200, 0 }), "one that nobody has told of is not used");
            s.byte(*p.type, u"BeamMethod") = 2, s.byte(*p.source, u"SourceMethod") = 3;
            Emitter branch = s.begun(*p.rules, effect);
            Expect(s.refused([&] { tick(branch, 0.1f); }), "branches are not written, and say so");
        }
        {
            const Parts p = line(true);
            const auto options = [&](const char16_t* name, bool scales) { s.raw(*p.change, name).Get<bool>(u"bModify") = true, s.raw(*p.change, name).Get<bool>(u"bScale") = scales; };
            options(u"PositionOptions", false), options(u"TangentOptions", false), options(u"StrengthOptions", true);
            Emitter e = s.begun(*p.rules, effect);
            tick(e, 0.1f);
            const ParticleBeam& b = *e.particles[0].beam;
            Expect(e.beams.source_change == p.change && Near(b.source, { 100, 0, 5 }) && Same(b.source_strength, 3), "the source is changed");
            Expect(Near(b.source_way, { 0, 3, 0 }), "its way too, turned as it goes");
            s.yes(*p.source, u"bLockSource") = true, tick(e, 0.1f);
            Expect(Near(b.source, { 100, 0, 10 }), "one that is locked is changed again in every frame, as in the original");
            s.byte(*p.change, u"ModifierType") = 1, s.yes(*p.change, u"bAbsoluteTangent") = true;
            Emitter other = s.begun(*p.rules, effect);
            tick(other, 0.1f);
            Expect(other.beams.target_change == p.change && Near(other.particles[0].beam->target, { 100, 200, 5 }) && Near(other.particles[0].beam->target_way, { 2, 1, 0 }), "or the target, in a direction of its own");
        }
        {
            const Parts p = line(true);
            s.yes(*p.noise, u"bLowFreq_Enabled") = true, s.whole(*p.noise, u"Frequency") = 4, s.whole(*p.noise, u"NoiseTessellation") = 3, s.yes(*p.noise, u"bSmooth") = true, s.real(*p.noise, u"NoiseLockTime") = 0.25f;
            s.timed(*p.noise, u"NoiseRange", Vector{ 10, 0, 0 });
            float* const ends = ends_of(*p.noise);
            ends[0] = -20, ends[1] = 30;
            Emitter f = s.begun(*p.rules, effect);
            tick(f, 0.1f);
            const ParticleBeam& b = *f.particles[0].beam;
            Expect(b.most_noise == 4 && b.noise.size() == 5 && b.next_noise.size() == 5 && Same(b.noise[2].x, 4), "places that tremble");
            Expect(b.steps == 4 && Same(b.step, 40) && b.triangles == 4 * 3 * 2 + 6, "and parts between them");
            Expect(Near(f.bounds.low, { 79, -21, -21 }) && Near(f.bounds.high, { 131, 231, 31 }), "with room for it");
            s.timed(*p.noise, u"NoiseRange", Vector{ 20, 0, 0 }), ends[0] = -20;
            tick(f, 0.1f);
            const float before = b.next_noise[2].x;
            tick(f, 0.2f);
            Expect(Same(before, 4) && Same(b.next_noise[2].x, 8) && Same(b.noise[2].x, 4) && b.noise_time == 0, "new ones after a while");
        }
        {
            const Parts p = line(true);

            ScriptObject& told = s.component();
            s.in(told, u"Template") = &s.system({ p.rules });
            s.byte(*p.source, u"SourceMethod") = 1, s.byte(*p.source, u"SourceTangentMethod") = 1, s.byte(*p.target, u"TargetMethod") = 1, s.byte(*p.target, u"TargetTangentMethod") = 1;
            auto& all = ParticlesOf(s.state).emitters[&told];
            all.push_back(std::make_unique<Emitter>(s.begun(*p.rules, told)));
            EmitterBeams& b = all[0]->beams;
            s.call(told, u"SetBeamType", 0, 1), s.call(told, u"SetBeamTessellationFactor", 0, 2.0f), s.call(told, u"SetBeamDistance", 0, 3.0f);
            s.call(told, u"SetBeamEndPoint", 0, Vector{ 1, 2, 3 });
            Expect(b.targets.size() == 1 && Near(b.targets[0], { 1, 2, 3 }), "scripts set the end");
            s.call(told, u"SetBeamTargetPoint", 0, Vector{ 4, 5, 6 }, 2), s.call(told, u"SetBeamSourcePoint", 0, Vector{ 7, 8, 9 }, 0), s.call(told, u"SetBeamSourceTangent", 0, Vector{ 0, 0, 1 }, 0), s.call(told, u"SetBeamSourceStrength", 0, 11.0f, 0);
            s.call(told, u"SetBeamTargetTangent", 0, Vector{ 0, 0, -1 }, 0), s.call(told, u"SetBeamTargetStrength", 0, 12.0f, 0), s.call(told, u"SetBeamTargetPoint", 0, Vector{}, -1), s.call(told, u"SetBeamTargetPoint", 5, Vector{}, 0);
            Expect(b.targets.size() == 3 && Near(b.targets[2], { 4, 5, 6 }), "of any beam, but not of one that can't be");
            tick(*all[0], 0.1f);
            const ParticleBeam& q = *all[0]->particles.at(0).beam;
            Expect(Near(q.source, { 7, 8, 9 }) && Near(q.source_way, { 0, 0, 1 }) && q.source_strength == 11 && Near(q.target, { 1, 2, 3 }) && Near(q.target_way, { 0, 0, -1 }) && q.target_strength == 12, "and the beam follows");
            all.clear();
        }
    }
    // Trails: ribbons behind something that moves
    void Trails(Stage& s)
    {
        ScriptObject& effect = s.component();
        Matrix& place = Field<Matrix>(s.machine, effect, u"LocalToWorld");
        const auto go = [&](float x) { place = Matrix::FromRotationAndOrigin({ 0, 16384, 0 }, { x, 0, 0 }); };
        go(0);
        s.at(effect, u"PartSysVelocity") = { 3, 0, 4 };
        struct Parts
        {
            ScriptObject *type, *source, *detail, *rules;
        };
        const auto ribbon = [&](float rate, float life, bool with_source) {
            Parts p{};
            ScriptObject &lives = s.rule(u"Lifetime"), &size = s.rule(u"Size");
            s.fixed(lives, u"Lifetime", life), s.fixed(size, u"StartSize", Vector{ 2, 2, 2 });
            std::vector<ScriptObject*> all{ &lives, &size };
            if (with_source)
                p.source = &s.rule(u"TrailSource"), all.push_back(p.source);
            p.type = &s.rule(u"TypeDataRibbon"), s.byte(*p.type, u"RenderAxis") = 1;
            s.yes(*p.type, u"bDeadTrailsOnDeactivate") = s.yes(*p.type, u"bEnablePreviousTangentRecalculation") = true;
            p.detail = &s.detail(all, rate), s.in(*p.detail, u"TypeDataModule") = p.type;
            s.real(s.needs(*(p.rules = &s.emitter({ p.detail }))), u"EmitterDuration") = 1000;
            return p;
        };
        const auto tick = [&](Emitter& e, float seconds) { TickEmitter(s.machine, s.state, e, seconds, false); };
        const auto of = [](Emitter& e, ParticleTrail::Part part) {
            return int(std::count_if(e.particles.begin(), e.particles.end(), [&](const Particle& p) { return p.trail->part == part; }));
        };
        using T = ParticleTrail;
        {
            // From afar the points still follow the rules for near by, unless they are forced
            const Parts fine = ribbon(8, 100, true), coarse = ribbon(0, 4, true);
            s.in(*coarse.detail, u"TypeDataModule") = fine.type;
            ScriptObject& rules = s.emitter({ fine.detail, coarse.detail });
            s.real(s.needs(rules, 0), u"EmitterDuration") = s.real(s.needs(rules, 1), u"EmitterDuration") = 1000;
            Emitter e = s.begun(rules, effect);
            SetDetail(s.machine, e, 1, true);
            tick(e, 0.125f);
            Expect(e.detail == coarse.detail && e.particles.size() == 1 && Same(e.particles[0].over_life, 0.01f), "a distant trail has the points of a near one");
            ForceSpawn(s.machine, s.state, e, 0, 0, 1, {}, {});
            Expect(e.particles.size() == 2 && Same(e.particles[1].over_life, 0.25f), "a forced point follows its own level");
        }
        {
            const Parts p = ribbon(10, 100, true);
            s.real(*p.type, u"TilingDistance") = 5;
            Emitter e = s.begun(*p.rules, effect);
            Expect(s.whole(*p.type, u"MaxTrailCount") == 1 && e.trail.source == p.source, "a single trail, and what draws it");
            Expect(s.list(*p.detail, u"SpawnModules").count == 2 && s.list(*p.detail, u"Modules").count == 3, "that rule is none for particles");
            tick(e, 0.125f);
            Expect(e.particles.size() == 1 && e.particles[0].trail->part == T::Start && e.particles[0].trail->next == -1, "the first point");
            Expect(Same(e.trail.now.strength, 25) && Near(e.trail.now.up, { 0, 0, 1 }) && Near(e.particles[0].trail->up, { 0, 0, 1 }), "the effect draws it");
            go(10), tick(e, 0.125f);
            Expect(e.particles.size() == 2 && e.particles[0].trail->part == T::End && e.particles[1].trail->part == T::Start, "a newer point becomes the start");
            Expect(e.particles[1].trail->next == e.particles[0].trail->number && e.particles[0].trail->previous == e.particles[1].trail->number, "they know each other");
            Expect(e.particles[1].trail->slope.x > 0 && Near(e.particles[0].trail->slope, e.particles[1].trail->slope), "a slope along the way");
            Expect(Same(e.particles[1].trail->tile, (e.particles[1].place.x - e.particles[0].place.x) / 5), "the picture repeats with the distance");
            go(20), tick(e, 0.125f);
            Expect(e.particles.size() == 3 && of(e, T::Middle) == 1 && of(e, T::End) == 1 && of(e, T::Start) == 1, "one in the middle");
            Expect(e.bounds.any && e.bounds.low.x <= -2 && e.bounds.high.x >= 20, "it knows its space");
            Expect(Near(e.trail.now.way, { 80, 0, 0 }), "how fast its source has gone since the beginning");

            Emitter copy = e;
            copy.particles[2].age = 2, KillTrail(s.machine, s.state, copy);
            Expect(copy.particles.size() == 2 && copy.particles[1].trail->part == T::Start && copy.particles[1].trail->previous == -1, "without its start the next one is it");
            copy = e, copy.particles[1].age = 2, KillTrail(s.machine, s.state, copy);
            Expect(copy.particles.size() == 2 && of(copy, T::Start) == 1 && of(copy, T::Loose) == 1 && copy.particles[1].trail->next == -1, "without its middle the rest is loose");
            copy = e, copy.particles[0].age = 2, KillTrail(s.machine, s.state, copy);
            Expect(copy.particles.size() == 2 && of(copy, T::End) == 1 && of(copy, T::Start) == 1, "without its end the one before is it");
            copy = e, KillOldest(copy, 2);
            Expect(copy.particles.size() < 3 && of(copy, T::Start) == 1, "the oldest go first");

            EndTrail(s.machine, e);
            Expect(of(e, T::Dead) == 1 && of(e, T::Start) == 0, "a trail that is given up");
            tick(e, 0.125f);
            Expect(of(e, T::Start) == 1 && of(e, T::Dead) == 1, "what comes later begins another one");
            for (Particle& one : e.particles)
                if (one.trail->part == T::Dead)
                    one.age = 2;
            KillTrail(s.machine, s.state, e);
            Expect(of(e, T::Dead) == 1 && e.particles.size() == 4, "the next point of a dead one is as dead");
            s.yes(*p.type, u"bDeadTrailsOnDeactivate") = false, EndTrail(s.machine, e);
            Expect(of(e, T::Start) == 1, "or it is not given up");
        }
        {
            const Parts p = ribbon(40, 100, false);
            s.whole(*p.type, u"MaxParticleInTrailCount") = 3;
            go(0);
            Emitter e = s.begun(*p.rules, effect);
            for (int i = 0; i < 8; i++)
                go(float(i) * 10), tick(e, 0.025f);
            Expect(e.particles.size() == 3 && of(e, T::Start) == 1 && of(e, T::End) == 1, "no more points than it may have");
            s.yes(*p.type, u"bTangentRecalculationEveryFrame") = true;
            bool refused = false;
            try { Emitter other = s.begun(*p.rules, effect); }
            catch (const NotWritten&) { refused = true; }
            Expect(refused, "slopes that are found in every frame are not written");
        }
        {
            // Behind a particle of another emitter
            auto& all = ParticlesOf(s.state).emitters[&effect];
            ScriptObject& still = s.detail({}, 0);
            ScriptObject& named = s.emitter({ &still }, u"Trail");
            go(0);
            all.push_back(std::make_unique<Emitter>(s.begun(named, effect)));
            Emitter& source = *all.back();
            Particle dot;
            dot.place = { 7, 8, 9 }, dot.old_place = { 6, 8, 9 }, dot.age = 0.5f;
            source.particles = { dot };
            const Parts p = ribbon(40, 100, true);
            s.byte(*p.source, u"SourceMethod") = 1, s.byte(*p.source, u"SelectionMethod") = 1, s.named(*p.source, u"SourceName") = s.name(u"Trail");
            Emitter e = s.begun(*p.rules, effect);
            tick(e, 0.025f);
            Expect(e.trail.source_emitter == &source && Near(e.trail.now.place, { 7, 8, 9 }) && Same(e.trail.now.strength, 1) && Same(e.trail.source_age, 0.5f), "a particle draws it");
            tick(e, 0.025f);
            const int before = of(e, T::Dead);
            e.trail.source_age_before = 0.75f, tick(e, 0.025f);
            Expect(before == 0 && of(e, T::Dead) == 1 && of(e, T::Start) == 1 && Same(e.trail.source_age_before, 0.5f), "a new particle draws a new trail");
            source.particles.clear(), tick(e, 0.025f);
            Expect(Near(e.trail.now.place, { 0, 0, 0 }) && Same(e.trail.now.strength, 25), "without a particle it is where the emitter is");
            all.clear(), tick(e, 0.025f);
            Expect(!e.trail.source_emitter && Near(e.trail.now.up, { 0, 0, 1 }), "without the emitter where the effect is");
            // Any particle, and the same one until it is gone
            all.push_back(std::make_unique<Emitter>(s.begun(named, effect)));
            Emitter& another = *all.back();
            s.byte(*p.source, u"SelectionMethod") = 0, another.particles.assign(3, dot);
            for (size_t i = 0; i < 3; i++)
                another.particles[i].place.x = float(i) * 100;
            std::set<int> chosen;
            for (int i = 0; i < 40; i++)
            {
                Emitter one = s.begun(*p.rules, effect);
                tick(one, 0.025f);
                const float x = one.trail.now.place.x;
                tick(one, 0.025f);
                chosen.insert(one.trail.now.place.x == x ? int(x) : -1);
            }
            Expect(chosen == std::set<int>{ 0, 100, 200 }, "or any particle draws it");
            all.clear();
        }
        {
            // From beside the effect, which is turned by a quarter
            const Parts p = ribbon(40, 100, true);
            s.whole(*p.source, u"SourceOffsetCount") = 1, s.put(*p.source, u"SourceOffsetDefaults", Vector{ 5, 0, 1 });
            go(10);
            Emitter e = s.begun(*p.rules, effect);
            tick(e, 0.025f);
            Expect(Near(e.trail.now.place, { 10, 5, 1 }), "it can begin beside the effect");
            s.yes(s.needs(*p.rules), u"bUseLocalSpace") = true, tick(e, 0.025f);
            Expect(Near(e.trail.now.place, { 15, 0, 1 }), "not turned when it counts in its own space");
            Expect(e.bounds.any && e.bounds.high.y > e.bounds.low.y, "and its space is the world's all the same");
        }
        {
            const auto up = [&](uint8_t axis) {
                const Parts p = ribbon(40, 100, true);
                s.byte(*p.type, u"RenderAxis") = axis;
                place = Matrix::FromRotationAndOrigin({ 0, 0, 16384 }, {});
                Emitter e = s.begun(*p.rules, effect);
                tick(e, 0.025f);
                return e.particles.at(0).trail->up;
            };
            Expect(Near(up(1), { 0, 1, 0 }) || Near(up(1), { 0, -1, 0 }), "a ribbon that stands as its effect does");
            Expect(Near(up(2), { 0, 0, 1 }) && Near(up(0), {}), "as the world does, or towards the eye");
            go(0);
        }
        {
            const Parts p = ribbon(40, 100, true);
            Emitter e = s.begun(*p.rules, effect);
            for (int i = 0; i < 3; i++)
                go(float(i) * 10), tick(e, 0.025f);
            Emitter copy = e;
            copy.particles[1].trail->between = true, go(30), tick(copy, 0.025f);
            Expect(copy.particles.size() == 4 && Same(copy.particles[2].trail->slope.x / e.particles[2].trail->slope.x, 1, 0.5f), "a point between two others has no part in their slopes");
            copy = e, copy.particles[2].trail->next = 77;
            Expect(s.wrong([&] { tick(copy, 0.025f); }), "a point that is not there is an error");
            s.put(*p.detail, u"Modules", s.rule(u"SpawnPerUnit"));
            Expect(s.refused([&] { Emitter other = s.begun(*p.rules, effect); }), "points at even distances are not written");
        }
        {
            // Behind an actor that a script names
            const Parts p = ribbon(40, 100, true);
            ScriptObject& who = s.actor(u"Actor", { 50, 60, 70 });
            s.at(who, u"Velocity") = { 0, 2, 0 };
            s.byte(*p.source, u"SourceMethod") = 2, s.named(*p.source, u"SourceName") = s.name(u"Who");
            const Members given = s.more(effect, u"InstanceParameters");
            given.Get<ScriptName>(u"Name") = s.name(u"Who"), given.Get<ScriptObject*>(u"Actor") = &who;
            Emitter e = s.begun(*p.rules, effect);
            tick(e, 0.025f);
            Expect(e.trail.source_actor == &who && Near(e.trail.now.place, { 50, 60, 70 }) && Same(e.trail.now.strength, 4), "an actor draws it");
        }
    }

    // Beams and trails as they are drawn
    void AsStrips(Stage& s)
    {
        using namespace Scene;
        const Onlooker eye{ { 50, 0, 100 }, { 0, 1, 0 } }; // above the middle of a beam along x
        const auto beam = [](const Vector& from, const Vector& to) {
            Particle p;
            p.size = { 2, 2, 2 }, p.colour = { 1, 0.5f, 0.25f, 1 }, p.place = to;
            ParticleBeam& b = p.beam.emplace();
            b.source = from, b.target = to, b.way = b.source_way = b.target_way = { 1, 0, 0 }, b.step = to.x - from.x, b.arrived = true, b.triangles = 2;
            return p;
        };
        BeamLook look;
        look.place = Matrix::FromRotationAndOrigin({}, {});
        {
            std::vector<Particle> all{ beam({ 0, 0, 0 }, { 100, 0, 0 }) };
            Strips strips = CornersOfBeams(all, look, eye);
            Expect(strips.corners.size() == 4 && strips.ends == std::vector<size_t>{ 4 }, "a straight beam has four corners");
            Expect(Same(std::fabs(strips.corners[0].place.y), 2) && Same(strips.corners[0].place.y, -strips.corners[1].place.y) && Same(strips.corners[0].place.z, 0), "flat before the eye, its particle's size to each side");
            Expect(Same(strips.corners[2].place.x, 100) && Same(strips.corners[0].on_picture[0], 0) && Same(strips.corners[2].on_picture[0], 1) && strips.corners[0].on_picture[1] != strips.corners[1].on_picture[1], "the picture goes along it");
            const std::vector<uint16_t> order = TrianglesOf(strips);
            Expect(order.size() == 6 && std::set<uint16_t>(order.begin(), order.end()).size() == 4, "two triangles");
            look.sheets = 2, look.tile_distance = 25, strips = CornersOfBeams(all, look, eye);
            Expect(strips.corners.size() == 8 && strips.ends.size() == 2 && TrianglesOf(strips).size() == 12 && Same(std::fabs(strips.corners[4].place.z), 2), "a second sheet stands across the first");
            Expect(Same(strips.corners[2].on_picture[0], 4), "its picture again and again");
            all[0].beam->part = 0.5f, strips = CornersOfBeams(all, look, eye);
            Expect(Same(strips.corners[2].on_picture[0], 2), "half as often when it is half way");
            all[0].beam->part = 0;
            look.sheets = 1, look.tile_distance = 0, look.tapers = true, all[0].beam->taper = { 1, 0.5f };
            strips = CornersOfBeams(all, look, eye);
            Expect(Same(std::fabs(strips.corners[2].place.y), 1), "narrower at its end");
            look.tapers = false, look.up_step = 1, all.push_back(all[0]), all[1].beam->source.z = all[1].beam->target.z = 7;
            strips = CornersOfBeams(all, look, eye);
            Expect(strips.corners.size() == 8 && Same(strips.corners[4].place.y, strips.corners[0].place.y) && Same(strips.corners[4].place.z, 7), "one side for all beams");
            look.up_step = 0, all.resize(1), all[0].beam->triangles = 0;
            Expect(CornersOfBeams(all, look, eye).corners.empty() && TrianglesOf({}).empty(), "one without triangles is not there");
        }
        {
            look = {}, look.place = Matrix::FromRotationAndOrigin({}, {}), look.points = 4;
            std::vector<Particle> all{ beam({ 0, 0, 0 }, { 100, 0, 0 }) };
            ParticleBeam& b = *all[0].beam;
            b.bends = b.steps = 4, b.step = 25, b.points = { { 25, 10, 0 }, { 50, 20, 0 }, { 75, 10, 0 }, { 100, 0, 0 } }, b.triangles = 8;
            Strips strips = CornersOfBeams(all, look, eye);
            Expect(strips.corners.size() == 10 && Same((strips.corners[4].place.y + strips.corners[5].place.y) / 2, 20), "a bent one goes through its places");
            look.up_step = 1;
            Expect(s.refused([&] { CornersOfBeams(all, look, eye); }), "with one side for all it is not written, and says so");
            look.up_step = 0, b.arrived = false, b.steps = 2, b.part = 0.5f, all[0].place = { 60, 15, 0 };
            strips = CornersOfBeams(all, look, eye);
            Expect(!strips.corners.empty() && strips.corners.back().place.x < 75, "one on its way ends before");
            b.arrived = true, b.steps = 9;
            Expect(s.wrong([&] { CornersOfBeams(all, look, eye); }), "one that is longer than its places is an error");
        }
        {
            look = {}, look.place = Matrix::FromRotationAndOrigin({}, {}), look.trembles = look.glides = true, look.frequency = 4, look.strength = 5, look.speed = { 1, 1, 1 }, look.lock_time = 1, look.lock_radius = 0.1f;
            std::vector<Particle> all{ beam({ 0, 0, 0 }, { 100, 0, 0 }) };
            ParticleBeam& b = *all[0].beam;
            b.steps = 4, b.step = 20, b.noise.assign(5, { 0, 4, 0 }), b.next_noise.assign(5, { 0, 8, 0 }), b.noise_time = 0.5f, b.triangles = 10;
            Strips strips = CornersOfBeams(all, look, eye);
            const float once = b.noise[1].y;
            Expect(strips.corners.size() == 12 && once > 4 && once < 8, "what trembles moves on while it is drawn");
            const float middle = (strips.corners[4].place.y + strips.corners[5].place.y) / 2;
            Expect(middle > 3 && middle < 8 && Same((strips.corners[10].place.y + strips.corners[11].place.y) / 2, 0), "away from the line, but not at its end");
            look.scales = true, b.noise_scale = 0, strips = CornersOfBeams(all, look, eye);
            Expect(Same((strips.corners[4].place.y + strips.corners[5].place.y) / 2, 0), "unless its scale is nothing");
            look.scales = false, look.sections = 3, look.source_known = look.target_known = look.end_trembles = true, b.target_strength = 2, b.triangles = 30;
            Expect(CornersOfBeams(all, look, eye).corners.size() > 12, "with more corners between them");
            look.points = 4, b.bends = 4, b.points = { { 25, 10, 0 }, { 50, 20, 0 }, { 75, 10, 0 }, { 100, 0, 0 } };
            strips = CornersOfBeams(all, look, eye);
            Expect(strips.corners.size() > 12 && std::any_of(strips.corners.begin(), strips.corners.end(), [](const ParticleCorner& c) { return c.place.y > 15; }), "along its bend");
            const ParticleBeam kept = b;
            b.points.resize(3);
            Expect(!CornersOfBeams(all, look, eye).corners.empty(), "behind its last place it takes what the original finds there");
            b = kept, b.points.clear();
            Expect(s.wrong([&] { CornersOfBeams(all, look, eye); }), "but not more than that");
            b = kept, b.noise.clear();
            Expect(CornersOfBeams(all, look, eye).corners.empty(), "one that has not begun to tremble is not there");
        }
        {
            std::vector<Particle> points(3);
            for (int i = 0; i < 3; i++)
            {
                points[size_t(i)].place = { float(i) * 50, 0, 0 }, points[size_t(i)].size = { 2, 2, 2 };
                ParticleTrail& t = points[size_t(i)].trail.emplace();
                t.number = i, t.previous = i - 1, t.next = i < 2 ? i + 1 : -1, t.slope = { 50, 0, 0 }, t.up = { 0, 0, 1 }, t.tile = float(i);
                t.part = i == 0 ? ParticleTrail::Start : i == 2 ? ParticleTrail::End : ParticleTrail::Middle;
            }
            TrailLook trail;
            trail.step = 25, trail.tiles = true;
            Expect(CountTrail(points, trail) && points[0].trail->pictured >= 1, "places between its points");
            Strips strips = CornersOfTrail(points, trail, eye);
            Expect(strips.ends.size() == 1 && strips.corners.size() >= 6 && strips.corners.size() % 2 == 0 && Same(std::fabs(strips.corners[0].place.y), 2 * 100 / std::sqrt(12500.0f)), "flat before the eye, narrower where it is seen from the side");
            Expect(Same(strips.corners.back().place.x, 100) && Same(strips.corners.back().on_picture[4] + strips.corners.back().on_picture[0], 2, 2.01f), "to its end");
            trail.faces = false, strips = CornersOfTrail(points, trail, eye);
            Expect(Same(std::fabs(strips.corners[0].place.y) + std::fabs(strips.corners[0].place.z), 2), "or as the points stand");
            trail.has_parameters = true;
            for (size_t i = 0; i < 3; i++)
                points[i].parameters = { float(i), 0, 0, 7 };
            points.emplace_back(); // one that belongs to no trail
            Expect(CountTrail(points, trail), "what belongs to no trail is passed over");
            strips = CornersOfTrail(points, trail, eye);
            Expect(strips.corners.front().parameters[3] == 7 && Same(strips.corners[0].parameters[0] + strips.corners.back().parameters[0], 2) && std::any_of(strips.corners.begin(), strips.corners.end(), [](const ParticleCorner& c) { return std::fabs(c.parameters[0] - 0.5f) < 1e-4f; }), "the numbers of its points, mixed between them");
            points.pop_back();
            std::vector<Particle> hole = points;
            hole[1].trail->number = 9;
            Expect(s.wrong([&] { CountTrail(hole, trail); }) && s.wrong([&] { CornersOfTrail(hole, trail, eye); }), "a trail with a hole");
            strips.corners.resize(65537);
            Expect(s.refused([&] { TrianglesOf(strips); }), "too many corners");
            points.resize(1), points[0].trail->next = -1;
            Expect(!CountTrail(points, trail), "a single point is nothing to see");
        }
        {
            // With the rules of an effect
            ScriptObject &effect = s.component(), &lives = s.rule(u"Lifetime"), &size = s.rule(u"Size"), &noise = s.rule(u"BeamNoise"), &type = s.rule(u"TypeDataBeam2");
            Field<Matrix>(s.machine, effect, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 10, 0, 0 });
            s.fixed(lives, u"Lifetime", 100.0f), s.fixed(size, u"StartSize", Vector{ 2, 2, 2 }), s.fixed(noise, u"NoiseRange", Vector{ 3, 3, 3 }), s.fixed(noise, u"NoiseRangeScale", 1.0f), s.fixed(noise, u"NoiseTangentStrength", 1.0f), s.fixed(noise, u"NoiseSpeed", Vector{});
            s.fixed(type, u"Distance", 200.0f), s.yes(type, u"bAlwaysOn") = s.yes(type, u"RenderGeometry") = true;
            ScriptObject &detail = s.detail({ &lives, &size }), &rules = s.emitter({ &detail });
            s.in(detail, u"TypeDataModule") = &type, s.real(s.needs(rules), u"EmitterDuration") = 1000, s.byte(s.needs(rules), u"ScreenAlignment") = 2;
            Emitter e = s.begun(rules, effect);
            Expect(IsBeamOrTrail(e) && ReadDrawnBeams(s.machine, s.state, e, eye).corners.empty(), "nothing to see");
            TickEmitter(s.machine, s.state, e, 0.1f, false);
            DrawnParticles drawn = ReadDrawnBeams(s.machine, s.state, e, eye);
            Expect(drawn.strips && drawn.corners.size() == 4 && drawn.order.size() == 6 && drawn.stand.shape == 2 && drawn.world.m[3][0] == 0 && Same(drawn.corners[2].place.x, 210), "a beam of an effect");
            s.yes(s.needs(rules), u"bUseLocalSpace") = true;
            Expect(ReadDrawnBeams(s.machine, s.state, e, eye).world.m[3][0] == 10, "in its space");
            s.yes(effect, u"bDeferredBeamUpdate") = true;
            Expect(s.refused([&] { ReadDrawnBeams(s.machine, s.state, e, eye); }), "ends that change when it is drawn are not written, and say so");
            s.yes(effect, u"bDeferredBeamUpdate") = false, s.yes(type, u"RenderGeometry") = false;
            Expect(ReadDrawnBeams(s.machine, s.state, e, eye).corners.empty(), "one that shall not be seen");
            s.yes(type, u"RenderGeometry") = s.yes(noise, u"bLowFreq_Enabled") = true, s.whole(noise, u"Frequency") = 3;
            const Members range = s.raw(noise, u"NoiseRange");
            ScriptArray& table = range.Get<ScriptArray>(u"LookupTable"); // how far it may tremble
            if (!table.count)
                InsertInArray(*range.Type().by_name.at(s.name(u"LookupTable"))->element, table, 0, 2);
            ScriptObject &other = s.detail({ &lives, &size, &noise }), &shaking = s.emitter({ &other });
            s.in(other, u"TypeDataModule") = &type, s.real(s.needs(shaking), u"EmitterDuration") = 1000;
            Emitter f = s.begun(shaking, effect);
            TickEmitter(s.machine, s.state, f, 0.1f, false);
            Expect(ReadDrawnBeams(s.machine, s.state, f, eye).corners.size() > 4, "one that trembles");

            ScriptObject &ribbon = s.rule(u"TypeDataRibbon"), &many = s.detail({ &lives, &size }, 10), &trail = s.emitter({ &many });
            s.yes(ribbon, u"bRenderGeometry") = true, s.real(ribbon, u"DistanceTessellationStepSize") = 15, s.in(many, u"TypeDataModule") = &ribbon, s.real(s.needs(trail), u"EmitterDuration") = 1000;
            Emitter g = s.begun(trail, effect);
            TickEmitter(s.machine, s.state, g, 0.125f, false);
            Expect(ReadDrawnBeams(s.machine, s.state, g, eye).corners.empty(), "too short a trail");
            for (const float x : { 60.0f, 90.0f })
                Field<Matrix>(s.machine, effect, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { x, 0, 0 }), TickEmitter(s.machine, s.state, g, 0.125f, false);
            drawn = ReadDrawnBeams(s.machine, s.state, g, eye);
            Expect(drawn.strips && drawn.corners.size() >= 6 && drawn.world.m[3][0] == 0, "a trail of an effect");
            s.yes(ribbon, u"bRenderGeometry") = false;
            Expect(ReadDrawnBeams(s.machine, s.state, g, eye).corners.empty(), "a trail that shall not be seen");

            // The older kind: nothing comes as long as the effect stands still
            ScriptObject &old_kind = s.rule(u"TypeDataTrail2"), &few = s.detail({ &lives, &size }, 10), &streak = s.emitter({ &few });
            s.whole(old_kind, u"MaxParticleInTrailCount") = 5, s.real(old_kind, u"TessellationStrength") = 25, s.in(few, u"TypeDataModule") = &old_kind, s.real(s.needs(streak), u"EmitterDuration") = 1000;
            const auto move = [&](Emitter& e, float x) { Field<Matrix>(s.machine, effect, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { x, 0, 0 }), TickEmitter(s.machine, s.state, e, 0.125f, false); };
            move(g, 0);
            Emitter h = s.begun(streak, effect);
            move(h, 0), move(h, 0), move(h, 0);
            Expect(h.trail.older && h.particles.size() == 1 && h.particles[0].trail->part == ParticleTrail::Start, "one point while nothing moves");
            for (const float x : { 20.0f, 50.0f, 90.0f })
                move(h, x);
            Expect(h.particles.size() > 2 && h.particles.size() < 5 && std::ranges::count_if(h.particles, [](const Particle& q) { return q.trail->part == ParticleTrail::Start; }) == 1, "more when it does, and not too many");
            drawn = ReadDrawnBeams(s.machine, s.state, h, eye);
            Expect(drawn.strips && drawn.corners.size() == 2 * (h.particles.size() + 1), "drawn from the effect to the oldest");
            s.yes(old_kind, u"bClipSourceSegement") = true;
            Expect(ReadDrawnBeams(s.machine, s.state, h, eye).corners.size() == 2 * (h.particles.size() - 1), "or only between the points");
            EndTrail(s.machine, h);
            Expect(std::ranges::any_of(h.particles, [](const Particle& q) { return q.trail->part == ParticleTrail::Start; }), "it has no end of its own");
        }
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, data] : { std::pair{ u"Engine", Engine() }, std::pair{ u"SHGame", Game() } })
    {
        auto package = Package::Parse(data, error);
        if (!package || !program.Add(name, std::move(*package), error))
        {
            std::printf("FAIL: %s\n", error.c_str());
            return 1;
        }
    }
    for (const auto& [name, part] : { std::pair<const char*, void (*)(Stage&)>{ "numbers", Numbers }, { "rules", Rules }, { "emitters", Emitters }, { "effects", Effects }, { "pools", Pools }, { "seldom", Seldom }, { "drawn", Drawn }, { "flares", Flares }, { "copies", Copies }, { "hazes", Hazes }, { "mirrors", Mirrors }, { "shafts", Shafts }, { "beams", Beams }, { "trails", Trails }, { "strips", AsStrips } })
    {
        std::printf("-- %s\n", name);
        try
        {
            Stage stage(program);
            part(stage);
        }
        catch (const std::exception& e)
        {
            Expect(false, e.what());
        }
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
