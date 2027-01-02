// A frame of the player's controls and body, on small packages made here (no game data): fright, health, breath, the heart, water, what
// fades, what is seen at the edges, noises, the sticks, how they turn the camera, and the numbers that the game keeps of all this.
// The comparison with the original is native/parity/script_test.cpp.

#include "crosshair.h"
#include "level_steps.h"
#include "player_camera.h"
#include "player_turn.h"
#include "sequences.h"
#include "statistics.h"
#include "test_words.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;
    using FourNumbers = std::array<float, 4>;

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
        words.Usual(), words.Structure("QWord", "whole: A B");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags", root);
        words.Structure("TimerData", "flag: bPaused bLoop real: Count TimerTimeDilation Rate one: TimerObj name: FuncName");
        const int32_t actor = With(m, build, words, "Actor", root,
                                   "Vector: Location Velocity Rotator: Rotation RelativeRotation Vector: RelativeLocation PrePivot DrawScale3D one: Owner Base Instigator CollisionComponent BaseSkelComponent PhysicsVolume WorldInfo name: BaseBoneName things: Touching Attached Components AllComponents list-TimerData: Timers flag: bDeleteMe bTicked bHidden bCollideActors bStatic bTickIsDisabled bComponentOutsideWorld bPendingDelete bCallRigidBodyWakeEvents bAlwaysEncroachCheck bMovable bCollideComplex bWorldGeometry bHardAttach bIgnoreBaseRotation bCollideWorld bCollideWhenPlacing bBlockActors bNoEncroachCheck bJustTeleported bNetDirty bShadowParented bForceOctreeSNFilter bIgnoreEncroachers bCollideAsEncroacher bProjTarget bOnlyOwnerSee "
                                   "byte: Physics Role RemoteRole TickGroup real: DrawScale CustomTimeDilation TickFrequency TickFrequencyAtEndDistance LifeSpan",
                                   { { "MakeNoise", "real: Loudness", "" },
                                     { "Tick", "real: DeltaTime", "", false },
                                     { "GetActorEyesViewPoint", "Vector: Place Rotator: Turn", "", false, [](Code& c, const std::vector<Member>& v) {
                                          c.Do(Op::Let).Variable(Op::LocalOutVariable, v[1].object).Do(Op::RotationConstant), c.bytes.U32(100), c.bytes.U32(16384), c.bytes.U32(0);
                                          c.Do(Op::Return).Do(Op::Nothing);
                                      } } });
        cls("WorldInfo", actor, "one: Game ControllerList real: TimeSeconds flag: bPlayersOnly bBegunPlay byte: NetMode");
        cls("GameEngine", root, "things: GamePlayers one: GameViewport flag: HACK_UseTickFrequency"), cls("LocalPlayer", root, "one: Actor"), cls("GameViewportClient", root, "one: GuiManager");
        words.Structure("OpenScreen", "name: Identifier one: Screen byte: CurrentState PendingState real: PendingTime flag: bNeedsInit"), cls("GuiManager", root, "list-OpenScreen: Screens");
        cls("Pawn", actor, "things: ScalarParameterInterpArray one: Controller Mesh CylinderComponent whole: Health HealthMax flag: bSimulateGravity bNeedsBaseTickedFirst bLOSHearing bMuffledHearing real: noise1time noise1loudness noise2time noise2loudness SoundDampening HearingThreshold Alertness BaseEyeHeight BreathTime Vector: noise1spot noise2spot");
        const int32_t controller = cls("Controller", actor, "one: Pawn NextController real: SightCounter SightCounterInterval MoveTimer flag: bIsPlayer bSeeFriendly bLOSflag one: Enemy");
        With(m, build, words, "Listener", controller, "", { { "HearNoise", "real: Loudness one: NoiseMaker name: NoiseType", "" } });
        With(m, build, words, "PlayerController", controller, "one: PlayerCamera Player PlayerInput ViewTarget CheatManager flag: bCinematicMode things: Interactions byte: bRun Rotator: TargetViewRotation BlendedTargetViewRotation",
             { { "PlayerTick", "real: DeltaTime", "", false }, { "InitInputSystem", "", "", false } });
        cls("Camera", actor, "one: PCOwner");
        words.Structure("BoxSphereBounds", "Vector: Origin BoxExtent real: SphereRadius"), cls("CylinderComponent", root, "real: CollisionRadius CollisionHeight");
        words.Structure("Attachment", "one: Component"), cls("SkeletalMeshComponent", root, "one: SkeletalMesh PhysicsAssetInstance things: Materials flag: CastShadow list-Attachment: Attachments BoxSphereBounds: Bounds");
        cls("SkeletalMesh", root, "things: Materials"), cls("SoundCue", root, "one: FirstNode whole: MaxConcurrentPlayCount CurrentPlayCount"), cls("AudioComponent", root, "one: SoundCue CueFirstNode Owner LastOwner things: WaveInstances real: PlaybackTime FadeInStartTime FadeInStopTime FadeInTargetVolume FadeOutStartTime FadeOutStopTime FadeOutTargetVolume flag: bWasPlaying bFinished");
        words.Structure("Number", "name: ParameterName real: ParameterValue"), words.Structure("Colour", "name: ParameterName LinearColor: ParameterValue");
        cls("MaterialInstanceConstant", cls("MaterialInstance", root, ""), "list-Number: ScalarParameterValues list-Colour: VectorParameterValues"), cls("Material", root, "");
        const int32_t listener = m.Add("Class", "Input", 0);
        std::vector<Member> heard = words("things: PressedKeys real: Stick Heard Before"), time = words("real: DeltaTime");
        heard[1].flags |= kSticks, heard[1].count = 2, time[0].flags |= kParameter;
        const int32_t turn = build.Add(listener, "Tick", 0, kDefined, time, [](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Do(Op::Nothing); }).object;
        m.PutName(m.Data(build.AddClass("Input", root, heard, { { "Tick", turn } }, 0, "None", listener).defaults), "None"), cls("UIInteraction", root, "");
        words.Structure("SeqOpInputLink", "flag: bHasImpulse"), words.Structure("SeqOpOutputLink", "flag: bHasImpulse bDisabled text: LinkDesc"), words.Structure("SeqVarLink", "text: LinkDesc things: LinkedVariables");
        cls("SequenceOp", root, "list-SeqOpInputLink: InputLinks list-SeqOpOutputLink: OutputLinks list-SeqVarLink: VariableLinks flag: bActive");
        cls("SeqVar_Bool", root, "whole: bValue"), cls("SeqVar_Int", root, "whole: IntValue"), cls("SeqVar_Float", root, "real: FloatValue"), cls("SeqVar_String", root, "text: StrValue"), cls("SeqVar_Name", root, "");
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor");
        Types t{ m, build, anything };
        Words words{ t, {} };
        words.Usual();
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };

        // The numbers that the game keeps
        words.Structure("GameStat", "byte: Type whole: Int real: Float text: String");
        const std::string what = "name: ValueName", yes = "flag: ReturnValue";
        With(m, build, words, "GameStats", anything, "names: Keys list-GameStat: Values flag: bSuspended",
             { { "Contains", what + " byte: Type", yes }, { "GetType", what, "byte: ReturnValue" }, { "GetValueInt", what, "whole: ReturnValue" }, { "GetValueFloat", what, "real: ReturnValue" }, { "GetValueString", what, "text: ReturnValue" },
               { "SetValueInt", what + " whole: Value", yes }, { "SetValueFloat", what + " real: Value", yes }, { "SetValueString", what + " text: Value", yes }, { "IncreaseValueInt", what + " whole: By", "whole: ReturnValue" },
               { "DecreaseValueInt", what + " whole: By", "whole: ReturnValue" }, { "IncreaseValueFloat", what + " real: By", "real: ReturnValue" }, { "DecreaseValueFloat", what + " real: By", "real: ReturnValue" } });
        With(m, build, words, "PsychoProfile", anything, "", { { "UpdateStats", "byte: Kind", yes }, { "ConvertCategoryToString", "byte: Kind", "text: ReturnValue" }, { "ConvertStringToCategory", "text: Kind", "byte: ReturnValue" } });
        cls("Step", m.Import("Engine", "SequenceOp"), "name: ValueName flag: bCreateIfNeeded real: Addend");
        words.Structure("WorldTypeInfo", "byte: Current"), cls("SHWorldState", anything, "WorldTypeInfo: WorldType");
        cls("SHGameInfo", actor, "delegates: CleanRequesters one: GameStats WorldState Inventory HUD SHSpecialEffects real: RealDeltaTime"), cls("Bag", anything, "one: ScreenTemplate");
        cls("SHSpecialEffects", anything, "whole: EnabledEffectsMask real: MaximumCharacterWatering");
        words.Structure("HudLayout", "whole: CurrentType"), words.Structure("HudHints", "things: Hints real: Time flag: bDisplayed bIsDirty"), cls("Hud", anything, "HudLayout: LayoutType HudHints: PendingHints flag: bIsDirty");

        // The player
        words.Structure("Scare", "real: Value Time2Go DecayTime");
        With(m, build, words, "SHPlayerController", m.Import("Engine", "PlayerController"), "list-Scare: ScareImpulses real: ScareMinLevel TargetScareMinLevel ScareMinLevelTime2Go ScareMaxLevel TargetScareMaxLevel ScareMaxLevelTime2Go",
             { { "ComputeMoveVelocity", "Vector: Stick Rotator: View", "Vector: ReturnValue" }, { "IsChangeInViewTarget", "", yes }, { "IsPlayerInputEnabled", "", yes }, { "FixInputToRoll", "Rotator: Turn", "" }, { "DebugAllwaysRun", "", yes } });
        cls("SHCheatManager", anything, "flag: bShowAudioListener");
        With(m, build, words, "SHPlayerInput", anything, "things: CurrentHints PendingHints flag: bNeedsUpdateHud", { { "UpdateHud", "", "" }, { "Update", "real: DeltaTime", "" } });
        words.Structure("PawnStateBits", "whole: High Low"), words.Structure("AutoHeal", "whole: m_HealthTreshold m_HpPerSecond");
        std::vector<Member> of_pawn = words("PawnStateBits: m_PawnState things: m_ActiveActions m_ActiveComponents one: WaterVolume ShowerEffect WaterEffect m_InventoryController m_InventoryManager HeartBeatEffect PostProcesses DissolveEffect "
                                            "SocketDataInstances LightEnvironment m_FootStepsData m_BatArchetype m_BatMaterial AutoHeal: AutoHealDef Vector: InputMove MoveVelocity m_MeleeAttackTargetEnum_Center Rotator: ViewRotation "
                                            "flag: m_DoNotTick m_StaminaUnlimited bUseDitherAndDissolveShaderChunk bKilledByShadeMass ChaseState m_WasWet DefaultShadowCastSettings "
                                            "real: ScareLevel WaterVolumeSinkRatio m_Stamina m_MaximalStamina m_CombatStamina m_CombatStaminaAttackCost m_CombatStaminaRegeneration m_MaximalCombatStamina m_StaminaModificationWhileStanding "
                                            "m_StaminaModificationWhileWalking m_StaminaModificationWhileRunning ChaseDistanceRatio m_MeleeAttackTargetEnum_Offset ZShadowFadingDistance m_BlockedSlowdownTimer m_BlockedSlowdownRecoveryTime");
        of_pawn.push_back({ "m_PawnStateData", "ObjectProperty", 0, anything, 0, 64 });
        const int32_t pawn = m.Add("Class", "SHPawn", 0);
        std::vector<std::pair<const char*, int32_t>> all;
        const auto given = [&](const std::string& text, uint64_t flags) {
            std::vector<Member> list = words(text);
            for (Member& v : list)
                v.flags |= kParameter | flags;
            return list;
        };
        all.push_back({ "CheckActiveActions", build.Add(pawn, "CheckActiveActions", 0, kDefined | kNative, {}, nullptr).object });
        all.push_back({ "PawnSpecificTick", build.Add(pawn, "PawnSpecificTick", 0, kDefined | kNative, given("real: DeltaTime", 0), nullptr).object });
        std::vector<Member> water = given("real: Ratio", kChanged), found = given("one: ReturnValue", kResult);
        water.push_back(found[0]);
        all.push_back({ "GetWaterVolume", build.Add(pawn, "GetWaterVolume", 0, kDefined | kNative, water, nullptr).object });
        m.PutName(m.Data(build.AddClass("SHPawn", m.Import("Engine", "Pawn"), of_pawn, all, 0, "None", pawn).defaults), "None");
        const std::string frame = "real: DeltaTime";
        const int32_t player = With(m, build, words, "SHPlayerPawn", pawn, "", { { "UpdateChaseMaterialInstances", frame, "" } });
        With(m, build, words, "SHPawnCharlesBase", player, "", { { "PawnSpecificTick", frame, "" } });
        cls("PawnActionAttackStandard", anything, "whole: m_Status byte: m_Type one: m_Target");
        With(m, build, words, "SHMonsterDissolveEffect", anything, "real: Duration StartTime flag: CloudSpawned bShouldSpawnCloud things: MatList one: TorchLightActor", { { "SpawnDissolveCloudEmitter", "one: Who Vector: Where Rotator: Turned", "" } });
        words.Structure("Rhythm", "real: First Later whole: Times"), cls("SHPawnMinerBase", pawn, "one: m_DebrisCaster Rhythm: m_DebrisFrequency"), cls("DebrisCaster", anything, "real: m_TimeToCast flag: m_IsEnabled m_LoopInProgress Rhythm: m_LoopData");
        cls("SHShowerVolume", actor, "real: WaterStrength LinearColor: WaterColor"), cls("SHWaterVolume", actor, "");
        With(m, build, words, "SHPawnShowerEffect", anything, "real: WaterIntensity IntensityFalloff LinearColor: CurrentWaterColor", { { "UpdateMaterialsOnAssociatedActors", frame, "" } });
        With(m, build, words, "SHPawnWaterEffect", anything,
             "real: CurrentDepth ActorHeight WaterHeight WaterHeight2 WaterBlendStrength WaterBlendStrength2 MaxWaterBlendStrength WetSpeedFactor DrySpeedFactor DeltaTimeWatering materialWaterHeight materialWaterHeight2 "
             "materialWaterBlendStrength materialWaterBlendStrength2 LinearColor: WaterColor",
             { { "UpdateWaterEffect", "real: Depth DeltaTime", yes }, { "UpdateWaterEffectAndColor", "real: Depth DeltaTime LinearColor: Color", yes }, { "SetMaterialParameters", "real: High Strong High2 Strong2", "" }, { "GetCompositeWetCoeficient", "", "real: ReturnValue" } });
        With(m, build, words, "SHPawnDitherEffect", anything, "real: DitherStrength TransitionTime TresholdDistance things: Materials flag: bIsEnabled", { { "UpdateDistanceBasedDithering", frame, yes }, { "Init", "", "" }, { "SetEnabled", "flag: On real: Strong", "" } });
        With(m, build, words, "SHPawnHitEffectBase", anything, "real: LastPlayersHealth flag: bRenderHalfFrameRateSwitch DataInitialized", { { "UpdateHitEffect", "", "" } });
        words.Structure("Two", "real: X Y"), words.Structure("Four", "real: R G B A"), words.Structure("Picture", "one: Resource");
        With(m, build, words, "Crosshair", anything, "flag: bDirty bVisible name: CrossInfoName Two: CrossLocation CrossScaleMult Four: CrossColorMult Picture: CrossInfo",
             { { "Tick", frame, "" }, { "IsVisible", "", yes }, { "Show", "", yes }, { "SetCrosshair", "name: Which", "" }, { "SetScreenPos", "Two: Where", "" }, { "SetColor", "Four: Which", "" }, { "SetScale", "Two: By", "" }, { "SetResource", "one: Which", "" } });
        cls("Heart", anything, "whole: ShockDamage PawnHealth flag: bForceHeartBeat ShockCheckStarted bShockActive bDisabled bFadeOut bPlaySound bNormalActive one: HeartBeatAudio "
                               "real: ShockAccumTime MaxShockAccumTime ShockTreshold BeatInterval ShockInterval CurrentVolume ShockVolume FadeOutTime CurrentInterval NormalTreshold NormalInterval NormalVolume NormalFadeOutTime CurrentShockDuration "
                               "ShockDuration ShockFadeOutTime");

        words.Structure("FootStepsData", "one: m_DecalL m_DecalR m_ParticleL m_ParticleR m_SoundWalkL m_SoundWalkR m_SoundRunL m_SoundRunR m_SoundLand"), cls("SHPawnFootStepsData", anything, "FootStepsData: m_Default m_Wet"),
            words.Structure("FootStepRecord", "one: m_Mesh whole: m_Flags m_Steps byte: m_MatID m_MatUsage FootStepsData: m_MatData"), cls("FootSteps", actor, "list-FootStepRecord: m_FootStepRecords things: m_WetPawns"), cls("Surroundings", anything, "flag: bCastShadows");
        cls("SHAnimSkelMeshComponent", m.Import("Engine", "SkeletalMeshComponent"), "real: AnimRateScale"), words.Structure("Instance", "one: Thing"), cls("Sockets", anything, "one: Owner SkeletalMesh"), words.Structure("Sound", "one: SoundCue"), cls("Point", anything, "name: DataName Sound: SData");

        // Hands and the bag
        words.Structure("HandAction", "things: m_Active m_Buffered"), cls("Waiting", anything, "whole: m_Status"), words.Structure("AttachPoint", "one: m_Item m_Weapon m_AttackM m_AttackF"), words.Structure("Slot", "one: m_Item");
        With(m, build, words, "SHInventoryController", anything, "list-HandAction: m_Actions list-AttachPoint: m_AttachPoints one: m_Pawn m_InvManager flag: m_Blocking", { { "PreProcessActions", frame, "" }, { "PostProcessActions", frame, "" } });
        cls("BagOfThings", anything, "list-Slot: m_Slots"), cls("Blow", anything, "one: m_AttackAction m_DmgModel"), cls("Shot", anything, "real: m_LightTime m_Time2Shooting one: m_Light m_Weapon"), cls("ShotLight", anything, "one: Owner flag: bEnabled bAttached bNeedsReattach");
        const int32_t thing = cls("SHInventory", actor, "one: m_Mesh"), gadget = cls("SHInventory_Gadget", thing, "flag: m_Enabled FireOn bFlicker GlowOn"), weapon = cls("SHInventory_Weapon", thing, "");
        for (const char* n : { "SHInventory_GadgetFlashUV", "SHInventory_GadgetLighter", "SHInventory_GadgetRecorder", "SHInventory_GadgetWalkieTalkie" })
            cls(n, gadget, "");
        cls("SHInventory_WeaponFlashlight", weapon, "");
        With(m, build, words, "SHInteractionManager", anything, "one: m_Pawn", { { "Update", frame, "" } });

        // What is seen at the edges
        words.Structure("PictureEntry", "one: PlayerPostProcess real: Value");
        With(m, build, words, "SHPlayerPostProcess", anything, "list-PictureEntry: PlayerPostProcesses", { { "Tick", frame, "" } });
        const int32_t picture = cls("PlayerPostProcess", anything, "flag: Active byte: Usage real: Duration StartTime one: MaterialInstance1 Material");
        cls("PlayerPostProcessHit", picture, "real: HitEffectStrength BloodTexStrengthFactor"), cls("PlayerPostProcessScreamer", picture, "real: ScreamerBloodTexStrengthFactor"), cls("PlayerPostProcessBleedOut", picture, "real: BleedOutEffectIntensity");
        cls("PlayerPostProcessBalancing", picture, "real: PulseIncreaseCoeff");
        for (const char* n : { "PlayerPostProcessJPTentacleHit", "PlayerPostProcessFlashlight", "PlayerPostProcessAddUber", "PlayerPostProcessDeath" })
            cls(n, picture, "");

        // The camera
        words.Structure("CameraBlend", "real: Weight TargetWeight one: CameraMode CameraActor flag: bCinematicMode"), words.Structure("TPOV", "Vector: Location Rotator: Rotation"), words.Structure("TCameraCache", "TPOV: POV");
        With(m, build, words, "SHPlayerCamera", m.Import("Engine", "Camera"),
             "flag: bViewRotationCut bDebugCamera Rotator: ViewRotationCut InputRotation whole: UpdateTag one: ActiveCameraMode CameraTarget list-CameraBlend: CameraActors CameraPaths CameraBlendList TCameraCache: CameraCache",
             { { "InternalProcessViewRotation", "real: DeltaTime Rotator: View Input", "" } });
        cls("SHCameraActor", actor, "flag: bEnablePlayerInput bRotationControlledByPlayerCamera bAttachCameraToControlledActor real: AngleUpLimit AngleDownLimit AngleRightLimit AngleLeftLimit VerticalSpeedRate HorizontalSpeedRate "
                                    "ControlledActorAngleUpLimit ControlledActorAngleDownLimit ControlledActorAngleRightLimit ControlledActorAngleLeftLimit ControlledActorVerticalSpeedRate ControlledActorHorizontalSpeedRate "
                                    "AudioComponent_FadeInTime AudioComponent_FadeOutTime one: ControlledActor AudioComponent_TurnLeft AudioComponent_TurnRight AudioComponent_TurnUp AudioComponent_TurnDown "
                                    "Rotator: LocalRotation ControlledActorRotation Vector: LocalOffsetToControlledActor");
        const int32_t mode = cls("CameraMode", anything, "Rotator: Rotation real: VerticalSpeedRate HorizontalSpeedRate one: Camera whole: UpdateTag");
        const int32_t orbit = cls("CameraModeOrbit", mode, "Rotator: PrevRotation real: AngleUpLimit AngleDownLimit InputRotationSpeed AllowInputRotationDelay InputRotationTime InputRotationSpeedTime Vector: DstDirection "
                                                           "flag: bAllowInputRotation bAllowInputRotationInStand bDoNotRotateWhenOppositeMove");
        cls("CameraModeCombat", orbit, "flag: bEnableFinishAttackFOV bDisableTargetRotation"), cls("CameraModeMove", orbit, "real: InputViewAngularSpeed"), cls("CameraModeStrafe", orbit, "real: TargetRotationTime");
        for (const char* n : { "CameraModeDeath", "CameraModeFixedEye", "CameraModeLinked", "CameraModePath", "CameraModeReverse" })
            cls(n, mode, "");
        cls("CameraModeDoorExt", mode, "real: AngleUpLimit AngleDownLimit AngleRightLimit AngleLeftLimit Rotator: LocalRotation CameraRotation");
        const int32_t fixed = cls("CameraModeFixed", mode, "real: AngleUpLimit AngleDownLimit");
        cls("CameraModePushObject", fixed, "real: AngleRightLimit AngleLeftLimit LocalRotationZeroTimer Rotator: LocalRotation");
        cls("CameraModeTrajectory", fixed, "real: AngleRightLimit AngleLeftLimit Rotator: LocalRotation");
        return m.Finish();
    }

    bool Near(float a, float b) { return std::fabs(a - b) < 0.0005f; }
    bool Near(const Vector& a, const Vector& b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z); }
    bool Near(const Rotator& a, const Rotator& b) { return std::abs(a.pitch - b.pitch) < 2 && std::abs(a.yaw - b.yaw) < 2 && std::abs(a.roll - b.roll) < 2; }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"SHGame", Game() } })
    {
        auto package = Package::Parse(bytes, error);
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
        EngineState state;
        RegisterStatistics(machine), RegisterPlayerTurns(machine, state), RegisterPlayerCamera(machine, state), RegisterCrosshair(machine, state);
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto whole = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto vector = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto turned = [&](ScriptObject& o, const char16_t* n) -> Rotator& { return Field<Rotator>(machine, o, n); };
        const auto colour = [&](ScriptObject& o, const char16_t* n) -> FourNumbers& { return Field<FourNumbers>(machine, o, n); };
        const auto numbers = [&](ScriptObject& o, std::initializer_list<std::pair<const char16_t*, float>> all) {
            for (const auto& [n, value] : all)
                real(o, n) = value;
        };
        const auto nameof = [&](const char16_t* text) { return machine.NameFrom(text); };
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
        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto put = [&](ScriptObject& o, const char16_t* list, ScriptObject* what) {
            ScriptArray& all = Field<ScriptArray>(machine, o, list);
            InsertInArray(ElementOf(machine, o, list), all, all.count, 1);
            reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = what;
        };
        const auto more = [&](ScriptObject& o, const char16_t* list) {
            ScriptArray& all = Field<ScriptArray>(machine, o, list);
            InsertInArray(ElementOf(machine, o, list), all, all.count, 1);
            return InList(machine, o, list, all, all.count - 1);
        };
        const auto at = [&](ScriptObject& o, const char16_t* list, int32_t i) { return InList(machine, o, list, Field<ScriptArray>(machine, o, list), i); };
        const auto count = [&](ScriptObject& o, const char16_t* list) { return Field<ScriptArray>(machine, o, list).count; };
        const auto clear = [&](ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(machine, o, list), Field<ScriptArray>(machine, o, list), 0); };
        // Calls a function that is written in C++; it can change what it is given
        const auto call = [&]<typename Result = bool, typename... T>(ScriptObject& o, const char16_t* name, Result, T&&... values) {
            alignas(16) std::byte block[128]{}, answer[32]{};
            const ScriptFunction& f = *machine.FindFunction(o, nameof(name));
            size_t i = 0;
            (new (block + f.parameters[i++]->offset) std::decay_t<T>(values), ...);
            Result& result = *new (answer) Result{};
            machine.Call(o, f, block, answer);
            i = 0;
            [[maybe_unused]] const auto back = [&]<typename V>(V&& value) {
                auto* const own = reinterpret_cast<std::decay_t<V>*>(block + f.parameters[i++]->offset);
                if constexpr (!std::is_const_v<std::remove_reference_t<V>> && std::is_lvalue_reference_v<V>)
                    value = *own;
                std::destroy_at(own);
            };
            (back(std::forward<T>(values)), ...);
            Result given = std::move(result);
            std::destroy_at(&result);
            return given;
        };
        const auto run = [&](ScriptObject& o, const char16_t* name, auto&&... values) { call(o, name, false, std::forward<decltype(values)>(values)...); };

        ScriptObject &info = make(u"Engine.WorldInfo"), &game = make(u"SHGame.SHGameInfo"), &numbers_kept = make(u"SHGame.GameStats"), &worlds = make(u"SHGame.SHWorldState"), &engine = make(u"Engine.GameEngine");
        state.levels.emplace_back().actors = { &info }, state.engine = &engine, state.playing = true;
        in(info, u"Game") = &game, in(game, u"GameStats") = &numbers_kept, in(game, u"WorldState") = &worlds;

        // What the game believes of whoever plays
        {
            ScriptObject& profile = make(u"SHGame.PsychoProfile");
            const auto text = [&](uint8_t kind) { return call(profile, u"ConvertCategoryToString", std::u16string(), kind); };
            const auto kind = [&](const char16_t* name) { return call(profile, u"ConvertStringToCategory", uint8_t(0), std::u16string(name)); };
            Expect(!call(profile, u"UpdateStats", false, uint8_t(0)) && call(profile, u"UpdateStats", false, uint8_t(1)) && call(profile, u"UpdateStats", false, uint8_t(6)) && !call(profile, u"UpdateStats", false, uint8_t(7)), "six things are counted of somebody who plays");
            Expect(text(0) == u"default" && text(3) == u"sanity" && text(6) == u"sexuality" && text(7) == u"invalid CategoryId", "each has a name");
            const size_t before = machine.Warnings().size();
            Expect(kind(u"Logic") == 4 && kind(u"default") == 0 && machine.Warnings().size() == before && kind(u"courage") == 0 && machine.Warnings().size() == before + 1, "by which it is found");
        }

        // The numbers that the game keeps
        {
            ScriptObject& all = numbers_kept;
            const ScriptName kills = nameof(u"enemy.kills"), time = nameof(u"enemy.time"), said = nameof(u"player.said"), none = nameof(u"player.none"), enemies = nameof(u"enemy.*"), two = nameof(u"enemy.k*|player.said"), odd = nameof(u"*.time");
            Expect(call(all, u"SetValueInt", false, kills, 3) && call(all, u"SetValueFloat", false, time, 1.256f) && call(all, u"SetValueString", false, said, std::u16string(u"2.5")) && count(all, u"Keys") == 3 && !call(all, u"SetValueInt", false, enemies, 1),
                   "numbers and words are kept by name");
            Expect(call(all, u"Contains", false, kills, uint8_t(0)) && !call(all, u"Contains", false, kills, uint8_t(1)) && call(all, u"Contains", false, kills, uint8_t(3)) && !call(all, u"Contains", false, none, uint8_t(3)) &&
                       call(all, u"Contains", false, enemies, uint8_t(1)) && call(all, u"GetType", uint8_t(0), said) == 2 && call(all, u"GetType", uint8_t(0), none) == 3, "which there are");
            Expect(call(all, u"GetValueInt", 0, kills) == 3 && call(all, u"GetValueInt", 0, time) == 1 && call(all, u"GetValueInt", 0, said) == 2 && call(all, u"GetValueInt", 0, none) == 0 && call(all, u"GetValueInt", 0, enemies) == 4, "as whole numbers");
            Expect(call(all, u"GetValueFloat", 0.0f, kills) == 3 && call(all, u"GetValueFloat", 0.0f, time) == 1.256f && call(all, u"GetValueFloat", 0.0f, said) == 2.5f && call(all, u"GetValueFloat", 0.0f, none) == 0, "as numbers");
            Expect(Near(call(all, u"GetValueFloat", 0.0f, enemies), 4.26f) && Near(call(all, u"GetValueFloat", 0.0f, two), 5.5f) && Near(call(all, u"GetValueFloat", 0.0f, odd), 1.26f), "several together, each to the hundredth");
            const auto words = [&](ScriptName name) { return call(all, u"GetValueString", std::u16string(), name); };
            Expect(words(kills) == u"3" && words(time).starts_with(u"1.256") && words(said) == u"2.5" && words(none).empty() && words(two) == u"5.500000", "as words");
            Expect(call(all, u"IncreaseValueInt", 0, kills, 4) == 7 && call(all, u"DecreaseValueInt", 0, kills, 2) == 5 && call(all, u"IncreaseValueInt", 0, time, 2) == 3 && call(all, u"IncreaseValueInt", 0, said, 1) == 0 && call(all, u"IncreaseValueInt", 0, none, 1) == 0,
                   "more of them");
            Expect(call(all, u"IncreaseValueFloat", 0.0f, kills, 1.6f) == 7 && Near(call(all, u"DecreaseValueFloat", 0.0f, time, 0.256f), 3) && call(all, u"IncreaseValueFloat", 0.0f, said, 1.0f) == 0 && call(all, u"IncreaseValueFloat", 0.0f, none, 1.0f) == 0, "or less");
            yes(all, u"bSuspended") = true;
            Expect(!call(all, u"SetValueInt", false, kills, 9) && call(all, u"IncreaseValueInt", 0, kills, 1) == 0 && call(all, u"IncreaseValueFloat", 0.0f, kills, 1.0f) == 0 && call(all, u"GetValueInt", 0, kills) == 7, "nothing is counted for a while");
            yes(all, u"bSuspended") = false;

            // The steps that use them
            ScriptObject &op = make(u"SHGame.Step"), &truth = make(u"Engine.SeqVar_Bool"), &integer = make(u"Engine.SeqVar_Int"), &number = make(u"Engine.SeqVar_Float"), &text = make(u"Engine.SeqVar_String");
            more(op, u"InputLinks"), more(op, u"InputLinks");
            more(op, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = u"Succeeded", more(op, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = u"Failed";
            more(op, u"VariableLinks").Get<std::u16string>(u"LinkDesc") = u"Other", more(op, u"VariableLinks").Get<std::u16string>(u"LinkDesc") = u"Value", more(op, u"VariableLinks").Get<std::u16string>(u"LinkDesc") = u"Addend";
            const auto link = [&](int32_t i, ScriptObject* v) {
                const Members one = at(op, u"VariableLinks", i);
                ScriptArray& list = one.Get<ScriptArray>(u"LinkedVariables");
                ResizeArray(one.ElementOf(u"LinkedVariables"), list, v ? 1 : 0);
                if (v)
                    *reinterpret_cast<ScriptObject**>(list.data) = v;
            };
            // Whether it succeeds
            const auto does = [&](uint32_t function, ScriptName name, int32_t input = 0) {
                Field<ScriptName>(machine, op, u"ValueName") = name;
                for (int32_t i = 0; i < 2; i++)
                    at(op, u"InputLinks", i).Get<bool>(u"bHasImpulse") = i == input, at(op, u"OutputLinks", i).Get<bool>(u"bHasImpulse") = false;
                Expect(ActivateStatisticStep(machine, state, op, function), "a step for the numbers");
                const bool good = at(op, u"OutputLinks", 0).Get<bool>(u"bHasImpulse"), bad = at(op, u"OutputLinks", 1).Get<bool>(u"bHasImpulse");
                Expect(good != bad, "with one way out");
                return good;
            };
            constexpr uint32_t kRead = 0x82B97A90, kWrite = 0x82B97EB0, kChange = 0x82B97CC8, kPause = 0x82B97E40;
            Expect(!does(kRead, kills), "reading without a variable");
            link(1, &truth);
            bool good = does(kRead, kills) && whole(truth, u"bValue") == 1;
            link(1, &integer), good = good && does(kRead, kills) && whole(integer, u"IntValue") == 7;
            link(1, &number), good = good && does(kRead, kills) && real(number, u"FloatValue") == 7;
            link(1, &text), good = good && does(kRead, kills) && Field<std::u16string>(machine, text, u"StrValue") == u"7";
            Expect(good && !does(kRead, none) && !does(kRead, ScriptName{}), "reading them");
            Field<std::u16string>(machine, text, u"StrValue") = u"four", good = does(kWrite, none) && words(none) == u"four";
            link(1, &number), real(number, u"FloatValue") = 1.5f, good = good && does(kWrite, none) && call(all, u"GetValueFloat", 0.0f, none) == 1.5f;
            link(1, &integer), good = good && does(kWrite, none) && call(all, u"GetType", uint8_t(9), none) == 0;
            link(1, &truth), whole(truth, u"bValue") = 8, good = good && does(kWrite, none) && call(all, u"GetValueInt", 0, none) == 1;
            link(1, &make(u"Engine.SeqVar_Name")), good = good && !does(kWrite, none) && !does(kRead, none), link(1, nullptr);
            Expect(good && !does(kWrite, none), "setting them");
            const ScriptName fresh = nameof(u"player.fresh");
            real(op, u"Addend") = 2;
            Expect(!does(kChange, fresh) && (yes(op, u"bCreateIfNeeded") = true, does(kChange, fresh)) && does(kChange, fresh) && !does(kChange, fresh, 5) && call(all, u"GetValueFloat", 0.0f, fresh) == 4 && does(kChange, fresh, 1) && call(all, u"GetValueFloat", 0.0f, fresh) == 2,
                   "adding to them, or taking away");
            real(number, u"FloatValue") = 3, link(2, &number), good = does(kChange, fresh) && call(all, u"GetValueFloat", 0.0f, fresh) == 5;
            whole(integer, u"IntValue") = 4, link(2, &integer), good = good && does(kChange, fresh) && call(all, u"GetValueFloat", 0.0f, fresh) == 9;
            Field<std::u16string>(machine, text, u"StrValue") = u"0.5", link(2, &text), good = good && does(kChange, fresh) && call(all, u"GetValueFloat", 0.0f, fresh) == 9.5f;
            Expect(good, "as much as a variable says");
            at(op, u"InputLinks", 0).Get<bool>(u"bHasImpulse") = true, ActivateStatisticStep(machine, state, op, kPause);
            const bool paused = yes(all, u"bSuspended");
            at(op, u"InputLinks", 0).Get<bool>(u"bHasImpulse") = false, ActivateStatisticStep(machine, state, op, kPause);
            Expect(paused && !yes(all, u"bSuspended") && !ActivateStatisticStep(machine, state, op, 1), "or a step stops the counting");
            in(game, u"GameStats") = nullptr;
            Expect(fails([&] { does(kRead, kills); }, "without them") && ActivateStatisticStep(machine, state, op, kPause), "but there must be some");
            in(game, u"GameStats") = &all, clear(all, u"Keys"), clear(all, u"Values");
        }
        const auto counted = [&](const char16_t* name) { return NumberOf(machine, numbers_kept, nameof(name)); };

        ScriptObject &player = make(u"SHGame.SHPlayerController"), &body = make(u"SHGame.SHPawnCharlesBase"), &mesh = make(u"Engine.SkeletalMeshComponent"), &paint = make(u"Engine.MaterialInstanceConstant"), &plain = make(u"Engine.Material");
        ScriptObject &model = make(u"Engine.SkeletalMesh"), &below = make(u"Engine.MaterialInstanceConstant"), &camera = make(u"SHGame.SHPlayerCamera"), &person = make(u"Engine.LocalPlayer"), &effects = make(u"SHGame.SHSpecialEffects");
        in(info, u"ControllerList") = &player, yes(player, u"bIsPlayer") = true, in(player, u"Pawn") = &body, in(body, u"Controller") = &player, in(body, u"Mesh") = &mesh, in(mesh, u"SkeletalMesh") = &model, in(player, u"PlayerCamera") = &camera, in(camera, u"PCOwner") = &player;
        put(mesh, u"Materials", &paint), put(mesh, u"Materials", &plain), put(mesh, u"Materials", nullptr), put(model, u"Materials", nullptr), put(model, u"Materials", nullptr), put(model, u"Materials", &below);
        put(engine, u"GamePlayers", &person), in(person, u"Actor") = &player;
        whole(body, u"Health") = 50, whole(body, u"HealthMax") = 200;
        const auto shown = [&](ScriptObject& material, const char16_t* name) {
            for (int32_t i = 0; i < count(material, u"ScalarParameterValues"); i++)
                if (const Members one = at(material, u"ScalarParameterValues", i); one.Get<ScriptName>(u"ParameterName") == nameof(name))
                    return one.Get<float>(u"ParameterValue");
            return -99.0f;
        };
        const auto shown_colour = [&](ScriptObject& material, const char16_t* name) {
            for (int32_t i = 0; i < count(material, u"VectorParameterValues"); i++)
                if (const Members one = at(material, u"VectorParameterValues", i); one.Get<ScriptName>(u"ParameterName") == nameof(name))
                    return one.Get<FourNumbers>(u"ParameterValue");
            return FourNumbers{ -1, -1, -1, -1 };
        };

        // How frightened the player is
        {
            const auto scare = [&](float value, float left, float decay) {
                const Members one = more(player, u"ScareImpulses");
                one.Get<float>(u"Value") = value, one.Get<float>(u"Time2Go") = left, one.Get<float>(u"DecayTime") = decay;
            };
            real(player, u"ScareMaxLevel") = real(player, u"TargetScareMaxLevel") = 1;
            scare(0.4f, 2, 4), scare(0.3f, 3, 1), scare(1, 0.5f, 1);
            TickFright(machine, player, 0.5f);
            Expect(Near(real(body, u"ScareLevel"), 0.5f) && count(player, u"ScareImpulses") == 2 && at(player, u"ScareImpulses", 0).Get<float>(u"Time2Go") == 1.5f, "scares add up, get less and end");
            numbers(player, { { u"TargetScareMinLevel", 0.8f }, { u"ScareMinLevelTime2Go", 1 } });
            TickFright(machine, player, 0.5f);
            Expect(Near(real(player, u"ScareMinLevel"), 0.4f) && real(player, u"ScareMinLevelTime2Go") == 0.5f && Near(real(body, u"ScareLevel"), 0.45f), "the least of it changes with time");
            TickFright(machine, player, 1);
            Expect(real(player, u"ScareMinLevel") == 0.8f && real(player, u"ScareMinLevelTime2Go") == 0 && real(body, u"ScareLevel") == 0.8f, "and counts");
            numbers(player, { { u"TargetScareMinLevel", 0 }, { u"TargetScareMaxLevel", 0.1f } }), scare(3, 9, 1);
            TickFright(machine, player, 0.1f);
            Expect(Near(real(body, u"ScareLevel"), 0.1f), "as does the most");
            numbers(player, { { u"TargetScareMaxLevel", 5 } }), TickFright(machine, player, 0.1f);
            const bool most = real(body, u"ScareLevel") == 1;
            clear(player, u"ScareImpulses"), numbers(player, { { u"TargetScareMinLevel", -5 } }), TickFright(machine, player, 0.1f);
            Expect(most && real(body, u"ScareLevel") == 0, "between nothing and all");
            in(player, u"Pawn") = nullptr, TickFright(machine, player, 0.1f), in(player, u"Pawn") = &body;
        }

        // The controls, each frame
        {
            byte(player, u"Role") = 3;
            const auto frame = [&](float seconds) { TickController(machine, state, player, seconds); };
            const auto bits = [&](uint64_t which) {
                const Members two = Inside(machine, body, u"m_PawnState");
                two.Get<int32_t>(u"High") = int32_t(which >> 32), two.Get<int32_t>(u"Low") = int32_t(which);
            };
            vector(body, u"Location") = { 7, 8, 9 }, vector(body, u"Velocity") = { 300, 0, 400 }, state.ticked = true, real(player, u"SightCounterInterval") = 2, real(player, u"SightCounter") = -0.5f;
            frame(0.5f);
            Expect(vector(player, u"Location").z == 9 && counted(u"player.health") == 25 && counted(u"player.spendtime.realworld") == 0.5f && Near(counted(u"player.distance.running"), 2.5f) && yes(player, u"bTicked") && real(player, u"SightCounter") == 1,
                   "health, time and the way are counted");
            byte(player, u"bRun") = 1, Inside(machine, worlds, u"WorldType").Get<uint8_t>(u"Current") = 1, frame(1);
            bits(1), byte(player, u"bRun") = 0, frame(1), bits(1ull << 26), frame(1), bits(0);
            Expect(counted(u"player.spendtime.otherworld") == 3 && Near(counted(u"player.distance.walking"), 10) && Near(counted(u"player.distance.sliding"), 5), "in the other world, walking and sliding");
            vector(body, u"Velocity") = { 210.3f, 0, 0 }, frame(1);
            const bool slow = Near(counted(u"player.distance.walking"), 12.103f);
            vector(body, u"Velocity") = { 0, 210.6f, 0 }, frame(1);
            Expect(slow && Near(counted(u"player.distance.running"), 4.606f), "slow running is walking");
            ScriptObject &bag = make(u"SHGame.Bag"), &screen = make(u"SHGame.Bag"), &view = make(u"Engine.GameViewportClient"), &screens = make(u"Engine.GuiManager");
            in(game, u"Inventory") = &bag, in(bag, u"ScreenTemplate") = &screen, in(engine, u"GameViewport") = &view, in(view, u"GuiManager") = &screens, more(screens, u"Screens"), frame(1);
            const bool closed = counted(u"player.spendtime.inventory") == 0;
            more(screens, u"Screens").Get<ScriptName>(u"Identifier") = machine.NameFrom(machine.NameOf(&screen)), frame(1);
            Expect(closed && counted(u"player.spendtime.inventory") == 1 && counted(u"player.spendtime.otherworld") == 6, "or looking into the bag");
            yes(player, u"bCinematicMode") = true, frame(1), yes(player, u"bCinematicMode") = false, vector(body, u"Velocity") = {};
            Inside(machine, worlds, u"WorldType").Get<uint8_t>(u"Current") = 2, frame(1);
            Expect(counted(u"player.spendtime.inventory") == 1, "films do not count");
            in(game, u"WorldState") = nullptr;
            Expect(fails([&] { frame(1); }, "two worlds"), "a game has two worlds");
            in(game, u"WorldState") = &worlds, vector(body, u"Velocity") = { 1, 0, 0 }, byte(body, u"Physics") = 2;
            frame(1);
            Expect(counted(u"player.distance.falling") == 0, "who has no body that could move does not fall");
            byte(body, u"Physics") = 0, vector(body, u"Velocity") = {};
            ScriptObject& cheats = make(u"SHGame.SHCheatManager");
            in(player, u"CheatManager") = &cheats, yes(cheats, u"bShowAudioListener") = true;
            Expect(fails([&] { frame(1); }, "cheat"), "a cheat is refused"), in(player, u"CheatManager") = nullptr;
            byte(player, u"RemoteRole") = 2;
            Expect(fails([&] { frame(1); }, "another machine"), "a player elsewhere is refused");
            in(player, u"Player") = &person, frame(1), byte(player, u"RemoteRole") = 0;

            // Its timers, and what else every actor does
            const Members timer = more(player, u"Timers");
            timer.Get<float>(u"TimerTimeDilation") = 2, timer.Get<float>(u"Rate") = 9, timer.Get<ScriptObject*>(u"TimerObj") = &player, frame(1);
            Expect(timer.Get<float>(u"Count") == 2, "the timers of the controls go on"), clear(player, u"Timers"), in(player, u"CollisionComponent") = &body;

            // What listens to the keys
            ScriptObject &listens = make(u"Engine.Input"), &screen_keys = make(u"Engine.UIInteraction");
            real(listens, u"Stick") = 1, real(listens, u"Heard") = 2, put(player, u"Interactions", nullptr), put(player, u"Interactions", &make(u"Engine.Actor")), put(player, u"Interactions", &listens), frame(1);
            Expect(real(listens, u"Stick") == 0 && real(listens, u"Heard") == 2, "what the scripts read of the sticks is for one frame"), put(listens, u"PressedKeys", &info);
            Expect(fails([&] { frame(1); }, "held down"), "keys that are held are refused"), clear(player, u"Interactions"), put(player, u"Interactions", &screen_keys);
            Expect(fails([&] { frame(1); }, "something else that listens"), "and something else that listens"), clear(player, u"Interactions");

            // Whom the player watches
            ScriptObject& seen = make(u"SHGame.SHPawn");
            in(player, u"ViewTarget") = &seen, turned(player, u"TargetViewRotation") = { 1000, -100, 30000 }, turned(player, u"BlendedTargetViewRotation") = { 0, 65500 - 65536, 0 }, yes(seen, u"bSimulateGravity") = true;
            frame(1.0f / 48);
            Expect(Near(turned(player, u"BlendedTargetViewRotation"), { 500, 65468, 0 }) && turned(player, u"TargetViewRotation").roll == 0, "the view follows whom the player watches");
            yes(seen, u"bSimulateGravity") = false, turned(player, u"TargetViewRotation") = { 9000, 100, 7 }, turned(player, u"BlendedTargetViewRotation") = { 0, 65500, 0 }, frame(1);
            Expect(Near(turned(player, u"BlendedTargetViewRotation"), { 9000, 100, 7 }), "at once if it is far"), in(player, u"ViewTarget") = nullptr;
            ScriptObject& other = make(u"Engine.Controller");
            in(player, u"NextController") = &other;
            frame(1);
            Expect(!yes(other, u"bLOSflag"), "others who do not listen do not look");
            yes(body, u"bHidden") = true, frame(1), yes(body, u"bHidden") = false, in(player, u"NextController") = nullptr;
            in(info, u"Game") = nullptr, frame(1), in(info, u"Game") = &game;
        }

        // Hints for the keys, and what somebody has in the hands
        ScriptObject &hands = make(u"SHGame.SHInventoryController"), &bag = make(u"SHGame.BagOfThings");
        {
            ScriptObject &keys = make(u"SHGame.SHPlayerInput"), &hud = make(u"SHGame.Hud");
            run(keys, u"UpdateHud"), in(game, u"HUD") = &hud;
            run(keys, u"UpdateHud");
            const bool waits = yes(keys, u"bNeedsUpdateHud");
            Inside(machine, hud, u"LayoutType").Get<int32_t>(u"CurrentType") = 2, put(keys, u"CurrentHints", &hud), run(keys, u"UpdateHud");
            const Members hints = Inside(machine, hud, u"PendingHints");
            Expect(waits && !yes(keys, u"bNeedsUpdateHud") && count(keys, u"CurrentHints") == 0 && hints.Get<float>(u"Time") == 0.15f && hints.Get<bool>(u"bIsDirty") && yes(hud, u"bIsDirty"), "hints go when there is a place for them");
            run(keys, u"Update", 599.0f);
            const float checked = state.input_checked;
            run(keys, u"Update", 1.0f);
            Expect(checked == 599 && state.input_checked == 0, "every ten minutes something is asked");

            const auto has = [&](uint32_t which) {
                const Members two = Inside(machine, body, u"m_PawnState");
                return ((uint64_t(uint32_t(two.Get<int32_t>(u"High"))) << 32 | uint32_t(two.Get<int32_t>(u"Low"))) >> which & 1) != 0;
            };
            const auto data = [&](uint32_t which) { return reinterpret_cast<ScriptObject**>(body.data + body.type->by_name.at({ world.Names().Index(u"m_PawnStateData"), 0 })->offset)[which]; };
            Expect(fails([&] { run(body, u"CheckActiveActions"); }, "without hands"), "a body has hands");
            in(body, u"m_InventoryController") = &hands, in(body, u"m_InventoryManager") = &bag, in(hands, u"m_Pawn") = &body;
            ScriptObject &weapon = make(u"SHGame.SHInventory_Weapon"), &lighter = make(u"SHGame.SHInventory_GadgetLighter");
            run(body, u"CheckActiveActions");
            const Members point = more(hands, u"m_AttachPoints");
            point.Get<ScriptObject*>(u"m_Item") = &weapon, run(body, u"CheckActiveActions");
            const bool first = has(5) && has(17) && !has(18) && data(5) == &weapon && data(17) == &weapon && !data(18);
            point.Get<ScriptObject*>(u"m_Item") = &lighter, run(body, u"CheckActiveActions");
            const bool second = !has(5) && has(17) && has(18) && !data(5) && data(18) == &lighter;
            point.Get<ScriptObject*>(u"m_Item") = &hud, run(body, u"CheckActiveActions");
            Expect(first && second && !has(17) && !has(18), "a weapon, a lighter or something else in the hand");
            ScriptObject &goes = make(u"SHGame.PawnActionAttackStandard"), &is_over = make(u"SHGame.PawnActionAttackStandard"), &failed = make(u"SHGame.PawnActionAttackStandard");
            whole(goes, u"m_Status") = 2, whole(is_over, u"m_Status") = 3, whole(failed, u"m_Status") = 4;
            put(body, u"m_ActiveActions", &is_over), put(body, u"m_ActiveActions", &goes), put(body, u"m_ActiveActions", &failed), run(body, u"CheckActiveActions");
            Expect(count(body, u"m_ActiveActions") == 1 && *reinterpret_cast<ScriptObject**>(Field<ScriptArray>(machine, body, u"m_ActiveActions").data) == &goes, "actions that are over go"), clear(body, u"m_ActiveActions");

            const auto prepare = [&](float seconds) { run(hands, u"PreProcessActions", seconds); };
            const Members kind = more(hands, u"m_Actions");
            const auto add = [&](const char16_t* list, ScriptObject* o) {
                ScriptArray& all = kind.Get<ScriptArray>(list);
                InsertInArray(kind.ElementOf(list), all, all.count, 1), reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = o;
            };
            add(u"m_Active", nullptr), add(u"m_Active", nullptr), add(u"m_Buffered", nullptr), prepare(1);
            Expect(kind.Get<ScriptArray>(u"m_Active").count == 0 && kind.Get<ScriptArray>(u"m_Buffered").count == 0, "actions that are gone leave the hands");
            add(u"m_Buffered", &make(u"SHGame.Waiting")), prepare(1);
            Expect(kind.Get<ScriptArray>(u"m_Buffered").count == 1, "others wait for the person"), ResizeArray(kind.ElementOf(u"m_Buffered"), kind.Get<ScriptArray>(u"m_Buffered"), 0);
            ScriptObject &blow = make(u"SHGame.Blow"), &shot = make(u"SHGame.Shot"), &flash = make(u"SHGame.ShotLight");
            point.Get<ScriptObject*>(u"m_AttackM") = &blow, prepare(1), in(blow, u"m_AttackAction") = &hud;
            Expect(fails([&] { prepare(1); }, "a blow without something"), "a blow goes on, if it has all that it needs"), in(blow, u"m_AttackAction") = nullptr;
            point.Get<ScriptObject*>(u"m_AttackF") = &shot, in(shot, u"m_Light") = &flash, numbers(shot, { { u"m_LightTime", 1.5f }, { u"m_Time2Shooting", 9 } }), prepare(1);
            const bool waiting = real(shot, u"m_LightTime") == 0.5f && real(shot, u"m_Time2Shooting") == 8;
            prepare(1), prepare(1);
            Expect(waiting && real(shot, u"m_LightTime") == -0.5f && real(shot, u"m_Time2Shooting") == 6, "a shot's times go by");
            real(shot, u"m_LightTime") = 0.5f, yes(flash, u"bEnabled") = true;
            Expect(fails([&] { prepare(1); }, "the component ShotLight") && !yes(flash, u"bEnabled"), "its light goes out"), real(shot, u"m_Time2Shooting") = 0.5f;
            Expect(fails([&] { prepare(1); }, "a shot without something"), "a shot needs its weapon");

            const auto finish = [&] { run(hands, u"PostProcessActions", 1.0f); };
            Expect(fails(finish, "or a bag"), "hands have a bag"), in(hands, u"m_InvManager") = &bag;
            ScriptObject& thing = make(u"SHGame.SHInventory");
            const Members slot = more(bag, u"m_Slots");
            Expect(fails(finish, "without a thing"), "with something at each place");
            slot.Get<ScriptObject*>(u"m_Item") = &thing, Inside(machine, body, u"m_PawnState").Get<int32_t>(u"Low") = 4, point.Get<ScriptObject*>(u"m_Weapon") = &weapon, finish();
            const bool blocks = yes(hands, u"m_Blocking");
            Inside(machine, body, u"m_PawnState").Get<int32_t>(u"Low") = 0, finish();
            Expect(blocks && !yes(hands, u"m_Blocking"), "somebody blocks, or no longer");
            Inside(machine, body, u"m_PawnState").Get<int32_t>(u"Low") = 4, in(weapon, u"m_Mesh") = &mesh;
            Expect(fails(finish, "Sockets") && yes(hands, u"m_Blocking"), "where a weapon that shows may break is followed"), Inside(machine, body, u"m_PawnState").Get<int32_t>(u"Low") = 0, yes(hands, u"m_Blocking") = false;
            slot.Get<ScriptObject*>(u"m_Item") = &lighter;
            Expect(fails(finish, "RandomFlickerRemainingTime"), "and a lighter in the bag does something each frame"), slot.Get<ScriptObject*>(u"m_Item") = &thing;
            point.Get<ScriptObject*>(u"m_Item") = nullptr;
            ScriptObject& reach = make(u"SHGame.SHInteractionManager");
            run(reach, u"Update", 1.0f), in(reach, u"m_Pawn") = &body;
            Expect(fails([&] { run(reach, u"Update", 1.0f); }, "m_InCombat"), "it looks for what is within reach");
        }

        // Wounds, water and rain
        ScriptObject &heart = make(u"SHGame.Heart"), &sound = make(u"Engine.AudioComponent"), &pictures = make(u"SHGame.SHPlayerPostProcess");
        {
            ScriptObject& mark = make(u"SHGame.Crosshair");
            run(mark, u"Tick", 1.0f), yes(mark, u"bDirty") = true;
            run(mark, u"Tick", 1.0f);
            Expect(yes(mark, u"bDirty") && !yes(mark, u"bVisible"), "the mark for aiming waits until something can draw it");
            const auto changes = [&](const char16_t* function, const auto& value) { // whether it is drawn again, and then not for the same
                yes(mark, u"bDirty") = false, run(mark, function, value);
                const bool first = yes(mark, u"bDirty");
                yes(mark, u"bDirty") = false, run(mark, function, value);
                return first && !yes(mark, u"bDirty");
            };
            Expect(changes(u"SetCrosshair", nameof(u"Rifle")) && changes(u"SetCrosshair", ScriptName{}) && Field<ScriptName>(machine, mark, u"CrossInfoName") == nameof(u"Normal"), "it has a usual form");
            Expect(changes(u"SetScreenPos", std::array<float, 2>{ 3, 4 }) && changes(u"SetScale", std::array<float, 2>{ 2, 2 }) && changes(u"SetColor", std::array<float, 4>{ 1, 0, 0, 1 }) && changes(u"SetResource", &info), "it is drawn again when it looks different");
            const ScriptObject* const over = state.world;
            const auto ask = [&](const char16_t* what) { return call(mark, what, false); };
            state.world = nullptr;
            const bool nowhere = !ask(u"Show") && !ask(u"IsVisible");
            state.world = &info;
            Expect(nowhere && ask(u"Show") && ask(u"IsVisible") && ask(u"Show") && count(game, u"CleanRequesters") == 1, "in a game it is shown, and goes with it");
            state.world = const_cast<ScriptObject*>(over);
            ScriptObject& wounds = make(u"SHGame.SHPawnHitEffectBase");
            in(wounds, u"Outer") = &body, real(wounds, u"LastPlayersHealth") = 50.9f, run(wounds, u"UpdateHitEffect");
            const bool once = yes(wounds, u"bRenderHalfFrameRateSwitch");
            yes(wounds, u"DataInitialized") = true, run(wounds, u"UpdateHitEffect");
            Expect(once && !yes(wounds, u"bRenderHalfFrameRateSwitch") && fails([&] { run(wounds, u"UpdateHitEffect"); }, "the picture"), "wounds are drawn every other frame");
            real(wounds, u"LastPlayersHealth") = 60;
            Expect(fails([&] { run(wounds, u"UpdateHitEffect"); }, "new wound"), "a new one is refused");

            ScriptObject& water = make(u"SHGame.SHPawnWaterEffect");
            in(water, u"Outer") = &body, numbers(water, { { u"ActorHeight", 100 }, { u"MaxWaterBlendStrength", 0.8f }, { u"WetSpeedFactor", 0.5f }, { u"DrySpeedFactor", 0.1f } });
            const auto wade = [&](float depth, float seconds) { return call(water, u"UpdateWaterEffect", false, depth, seconds); };
            Expect(wade(50, 0.5f) && real(water, u"CurrentDepth") == 0.5f && real(water, u"WaterHeight") == 0.5f && Near(real(water, u"WaterBlendStrength"), 0.2f) && shown(paint, u"WaterHeight") == 0.5f && Near(shown(paint, u"WaterBlendStrength"), 0.2f) &&
                       shown(below, u"WaterHeight") == 0.5f && real(water, u"DeltaTimeWatering") == 0.5f, "somebody gets wet in water");
            wade(50, 2); // 0.2 + 0.6 * 0.5 * 2 is all of it but for the rounding
            wade(50, 0), real(water, u"WaterBlendStrength") = 0.5f, wade(50, 0.5f);
            Expect(Near(real(water, u"WaterBlendStrength"), 0.575f), "bit by bit");
            wade(300, 9);
            Expect(real(water, u"CurrentDepth") == 1 && real(water, u"WaterHeight") == 1 && real(water, u"WaterBlendStrength") == 0.8f, "at most all over");
            wade(20, 0.5f); // 1 / 0.64 * 0.5 * 0.1 = 0.078125
            Expect(real(water, u"WaterHeight2") == 1 && Near(real(water, u"WaterBlendStrength2"), 0.721875f) && Near(real(water, u"WaterHeight"), 0.2f) && shown(paint, u"WaterHeight2") == 1 && Near(shown(paint, u"WaterBlendStrength2"), 0.721875f),
                   "a new line of wetness, while the old one dries");
            numbers(water, { { u"WaterBlendStrength", 0.4f }, { u"WaterBlendStrength2", 0.31f } }), wade(0, 0.4f); // 1 / 0.16 * 0.04 = 0.25, 1 / 0.0961 * 0.04 = 0.41623
            Expect(Near(real(water, u"WaterBlendStrength"), 0.15f) && Near(real(water, u"WaterHeight"), 0.16f) && real(water, u"WaterBlendStrength2") == 0 && real(water, u"WaterHeight2") == 0, "both dry outside");
            numbers(water, { { u"WaterBlendStrength2", 0.3f }, { u"WaterHeight2", 0.5f } }), wade(0, 0.1f); // 1 / 0.09 * 0.01 = 0.1111
            Expect(real(water, u"WaterHeight") == 0 && real(water, u"WaterBlendStrength") == 0.0f + real(water, u"materialWaterBlendStrength") && Near(real(water, u"WaterBlendStrength2"), 0.188889f) && Near(real(water, u"WaterHeight2"), 0.49f), "until nothing is left");
            real(water, u"WaterHeight") = -1, wade(0, 0.1f);
            Expect(real(water, u"WaterHeight") == 0 && call(water, u"UpdateWaterEffectAndColor", false, 0.0f, 0.1f, FourNumbers{ 1, 2, 3, 4 }) && shown_colour(paint, u"codeWaterColor") == FourNumbers{ 1, 2, 3, 4 }, "in the water's colour");
            run(water, u"SetMaterialParameters", 0.1f, 0.2f, 0.3f, 0.4f), real(water, u"WaterBlendStrength") = 0.6f, real(water, u"WaterBlendStrength2") = 0.7f;
            const float second = call(water, u"GetCompositeWetCoeficient", 0.0f);
            real(water, u"WaterBlendStrength2") = 0.5f;
            Expect(shown(paint, u"WaterHeight") == 0.1f && shown(paint, u"WaterBlendStrength") == 0.2f && shown(below, u"WaterHeight2") == 0.3f && shown(below, u"WaterBlendStrength2") == 0.4f && second == 0.7f && call(water, u"GetCompositeWetCoeficient", 0.0f) == 0.6f,
                   "and how wet somebody is where they are wettest");

            ScriptObject &shower = make(u"SHGame.SHPawnShowerEffect"), &area = make(u"SHGame.SHShowerVolume");
            const auto rain = [&](float seconds) { run(shower, u"UpdateMaterialsOnAssociatedActors", seconds); };
            rain(1), in(shower, u"Outer") = &body, real(shower, u"IntensityFalloff") = 4, real(area, u"WaterStrength") = 2, colour(area, u"WaterColor") = { 1, 0.5f, 0, 1 }, yes(area, u"bCollideActors") = true;
            put(body, u"Touching", nullptr), put(body, u"Touching", &info), put(body, u"Touching", &area), rain(1);
            Expect(real(shower, u"WaterIntensity") == 0.5f && colour(shower, u"CurrentWaterColor") == FourNumbers{ 0.5f, 0.25f, 0, 0.5f } && shown(paint, u"DryToWetRatio") == 0.5f && shown_colour(below, u"ShowerWaterColor") == FourNumbers{ 0.5f, 0.25f, 0, 0.5f }, "a shower");
            rain(1.5f);
            const bool most = real(shower, u"WaterIntensity") == 1;
            yes(area, u"bCollideActors") = false, colour(shower, u"CurrentWaterColor") = {}, rain(1);
            Expect(most && real(shower, u"WaterIntensity") == 0.75f && colour(shower, u"CurrentWaterColor")[2] == 0.25f, "after it somebody dries");
            in(game, u"SHSpecialEffects") = &effects, whole(effects, u"EnabledEffectsMask") = 1, real(effects, u"MaximumCharacterWatering") = 0.8f, real(shower, u"WaterIntensity") = 0.7f, rain(1);
            const bool wetter = Near(real(shower, u"WaterIntensity"), 0.75f) && Near(colour(shower, u"CurrentWaterColor")[2], 0.4375f);
            rain(2);
            const bool enough = real(shower, u"WaterIntensity") == 0.8f;
            whole(effects, u"EnabledEffectsMask") = 2, rain(1);
            Expect(wetter && enough && Near(real(shower, u"WaterIntensity"), 0.55f), "rain does it too"), clear(body, u"Touching");
            in(body, u"Mesh") = nullptr;
            Expect(fails([&] { rain(1); }, "without its mesh"), "a body has a mesh"), in(body, u"Mesh") = &mesh;
            ScriptObject& volume = make(u"SHGame.SHWaterVolume");
            float deep = 9;
            real(body, u"WaterVolumeSinkRatio") = 0.25f;
            const bool dry = !call(body, u"GetWaterVolume", static_cast<ScriptObject*>(nullptr), deep) && deep == 0;
            in(body, u"WaterVolume") = &volume;
            Expect(dry && call(body, u"GetWaterVolume", static_cast<ScriptObject*>(nullptr), deep) == &volume && deep == 0.25f, "which water somebody is in"), in(body, u"WaterVolume") = nullptr;
        }

        // Who is close to the camera is seen through, and who is killed by shadows fades
        {
            ScriptObject &dither = make(u"SHGame.SHPawnDitherEffect"), &own = make(u"Engine.MaterialInstanceConstant");
            const auto fade = [&] { return call(dither, u"UpdateDistanceBasedDithering", false, 77.0f); };
            const auto strength = [&]() -> float& { return real(dither, u"DitherStrength"); };
            Expect(!fade(), "only if it is on");
            yes(dither, u"bIsEnabled") = true, in(dither, u"Outer") = &body, put(dither, u"Materials", &own), numbers(dither, { { u"TransitionTime", 2 }, { u"TresholdDistance", 100 } }), real(game, u"RealDeltaTime") = 0.5f;
            Vector& eye = Inside(machine, camera, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location");
            vector(body, u"Location") = { 0, 0, 0 }, eye = { 30, 40, 120 }; // 50 + 20
            Expect(fade() && strength() == 0.25f && shown(paint, u"codeDitherStrength") == 0.25f && shown(below, u"codeDitherStrength") == 0.25f && shown(own, u"codeDitherStrength") == 0.25f, "near the camera");
            strength() = 0.9f, fade();
            const bool most = strength() == 1;
            eye = { 30, 40, -160 }, fade(); // 50 + 60
            Expect(most && strength() == 0.75f && yes(body, u"bUseDitherAndDissolveShaderChunk"), "and back again"), yes(body, u"bUseDitherAndDissolveShaderChunk") = false;
            strength() = 0.1f, fade();
            const bool none = strength() == 0;
            yes(body, u"bUseDitherAndDissolveShaderChunk") = false, strength() = -1, fade();
            Expect(none && strength() == 0 && !yes(body, u"bUseDitherAndDissolveShaderChunk"), "until all is there");
            strength() = 0.5f, yes(player, u"bCinematicMode") = true;
            Expect(!fade() && strength() == 0 && shown(own, u"codeDitherStrength") == 0, "not in films"), yes(player, u"bCinematicMode") = false;
            const auto close = [&](Vector from) { return eye = from, strength() = 0.5f, fade(), strength() == 0.75f; };
            Expect(close({ 30, 40, 149.8f }) && !close({ 30, 40, 150.2f }) && !close({ 60, 80.1f, 99.8f }) && close({ 0, 99.8f, 0 }) && close({ 99.8f, 0, 20 }) && !close({ 0, 100, 0 }), "how close that is");
            put(dither, u"Materials", nullptr);
            Expect(fails(fade, "without a material"), "all materials are there"), clear(dither, u"Materials"), put(dither, u"Materials", &own);
            run(dither, u"SetEnabled", true, 3.0f);
            const bool sets = yes(dither, u"bIsEnabled") && strength() == 1 && shown(paint, u"codeDitherStrength") == 1;
            run(dither, u"SetEnabled", false, -3.0f);
            Expect(sets && !yes(dither, u"bIsEnabled") && strength() == 0 && shown(paint, u"codeDitherStrength") == 0, "or as scripts say"), strength() = 0.5f, run(dither, u"Init");
            Expect(count(dither, u"Materials") == 0 && shown(paint, u"codeDitherStrength") == 0.5f, "it begins without materials"), run(dither, u"SetEnabled", true, 0.0f), in(game, u"SHSpecialEffects") = nullptr;
            Expect(fails(fade, "without its effects"), "and the effects"), in(game, u"SHSpecialEffects") = &effects;

            ScriptObject &hat = make(u"Engine.SkeletalMeshComponent"), &felt = make(u"Engine.MaterialInstanceConstant");
            put(hat, u"Materials", &felt), more(mesh, u"Attachments"), more(mesh, u"Attachments").Get<ScriptObject*>(u"Component") = &hat;
            const auto chase = [&] { run(body, u"UpdateChaseMaterialInstances", 77.0f); };
            float& gone = real(body, u"ChaseDistanceRatio");
            yes(body, u"bUseDitherAndDissolveShaderChunk") = false, gone = 0.5f, chase();
            const bool whole_again = gone == 0 && shown(paint, u"MaskClamp") == 0 && !yes(body, u"bUseDitherAndDissolveShaderChunk");
            yes(body, u"ChaseState") = true, gone = 0.5f, chase();
            Expect(whole_again && gone == 0.5f && shown(paint, u"codeDissolveRatio") == 0.5f && shown(paint, u"MaskClamp") == 1 && !yes(body, u"ChaseState") && yes(body, u"bUseDitherAndDissolveShaderChunk"), "shadows close to somebody");
            yes(body, u"bUseDitherAndDissolveShaderChunk") = false, gone = 0;
            yes(body, u"bKilledByShadeMass") = true, chase();
            const bool begins = Near(gone, 0.05f) && Near(shown(felt, u"codeDissolveRatio"), 0.05f) && yes(body, u"bUseDitherAndDissolveShaderChunk") && shown(paint, u"MaskClamp") == 0;
            gone = 0.99f, chase();
            const bool all_gone = gone == 1;
            gone = 0.5f, yes(body, u"bKilledByShadeMass") = false, yes(body, u"ChaseState") = true, SetMaterialNumber(machine, paint, nameof(u"MaskClamp"), 0.0f), chase();
            SetMaterialNumber(machine, paint, nameof(u"Zero"), 0.0f), SetMaterialNumber(machine, paint, nameof(u"Zero"), -0.0f), SetMaterialNumber(machine, paint, nameof(u"Below"), -0.0f);
            Expect(shown(paint, u"MaskClamp") == 1 && !std::signbit(shown(paint, u"Zero")) && std::signbit(shown(paint, u"Below")), "a material's number is only set when it is another");
            Expect(begins && all_gone, "who is killed by them fades away"), yes(body, u"bKilledByShadeMass") = false, gone = 0;
        }

        // Breath, strength, healing and the heart
        {
            const auto frame = [&](float seconds) { run(body, u"PawnSpecificTick", seconds); };
            in(body, u"HeartBeatEffect") = &heart, in(heart, u"HeartBeatAudio") = &sound, yes(sound, u"bWasPlaying") = true;
            numbers(body, { { u"m_Stamina", 50 }, { u"m_MaximalStamina", 100 }, { u"m_CombatStamina", 5 }, { u"m_CombatStaminaRegeneration", 2 }, { u"m_MaximalCombatStamina", 10 }, { u"m_StaminaModificationWhileStanding", 20 },
                            { u"m_StaminaModificationWhileWalking", 10 }, { u"m_StaminaModificationWhileRunning", -30 } });
            whole(heart, u"PawnHealth") = 100;
            const auto breath = [&]() -> float& { return real(body, u"m_Stamina"); };
            frame(0.5f);
            bool good = breath() == 60 && real(body, u"m_CombatStamina") == 6;
            vector(body, u"Velocity") = { 0, 0, 3 }, byte(player, u"bRun") = 1, frame(1), good = good && breath() == 70, byte(player, u"bRun") = 2, frame(1), good = good && breath() == 40, frame(2);
            Expect(good && breath() == 0 && real(body, u"m_CombatStamina") == 10, "breath for running, strength for blows");
            yes(body, u"m_StaminaUnlimited") = true, frame(1), good = breath() == 100;
            yes(body, u"m_StaminaUnlimited") = false, in(body, u"Controller") = nullptr, breath() = 1, real(body, u"m_CombatStamina") = 1, frame(1);
            Expect(good && breath() == 100 && real(body, u"m_CombatStamina") == 1, "without end for some"), in(body, u"Controller") = &player, vector(body, u"Velocity") = {};
            ScriptObject& blow = make(u"SHGame.PawnActionAttackStandard");
            real(body, u"m_CombatStaminaAttackCost") = 3, real(body, u"m_CombatStamina") = 8;
            const auto strikes = [&](int32_t status, uint8_t type) {
                whole(blow, u"m_Status") = status, byte(blow, u"m_Type") = type;
                real(body, u"m_CombatStamina") = 5;
                return frame(1), real(body, u"m_CombatStamina") - 5;
            };
            put(body, u"m_ActiveActions", &blow);
            Expect(strikes(2, 1) == -3 && strikes(2, 0) == 2 && strikes(1, 1) == 2, "a blow costs strength while it goes on"), clear(body, u"m_ActiveActions");
            put(body, u"m_ActiveComponents", &hands), frame(1);
            Expect(count(body, u"m_ActiveComponents") == 1, "what neither sounds nor glows stays"), clear(body, u"m_ActiveComponents");
            ScriptObject& someone = make(u"SHGame.SHPawn");
            real(someone, u"m_CombatStamina") = 1, run(someone, u"PawnSpecificTick", 1.0f);
            Expect(real(someone, u"m_CombatStamina") == 1, "others have no strength to win back");
            in(body, u"HeartBeatEffect") = nullptr;
            Expect(fails([&] { frame(1); }, "without a heart"), "a body has a heart"), in(body, u"HeartBeatEffect") = &heart, yes(body, u"m_DoNotTick") = true, breath() = 3, frame(1);
            Expect(breath() == 3, "nothing happens to who waits");

            // Healing
            const Members heals = Inside(machine, body, u"AutoHealDef");
            heals.Get<int32_t>(u"m_HealthTreshold") = 60, heals.Get<int32_t>(u"m_HpPerSecond") = 4, state.healing = 0;
            Expect((frame(0.75f), whole(body, u"Health") == 50) && fails([&] { frame(0.5f); }, "without pictures") && whole(body, u"Health") == 54, "health comes back each second");
            in(body, u"PostProcesses") = &pictures;
            Expect((frame(0.75f), true) && fails([&] { frame(0.5f); }, "all its pictures"), "that shows at the edges");
            ScriptObject& death = make(u"SHGame.PlayerPostProcessDeath");
            for (int i = 0; i < 8; i++)
                more(pictures, u"PlayerPostProcesses").Get<ScriptObject*>(u"PlayerPostProcess") = &death;
            frame(1);
            Expect(whole(body, u"Health") == 62 && Near(at(pictures, u"PlayerPostProcesses", 3).Get<float>(u"Value"), 0.69f) && whole(heart, u"PawnHealth") == 62 && state.healing == 0, "and the heart hears of it");
            frame(1);
            Expect(whole(body, u"Health") == 62, "up to a point"), whole(body, u"Health") = 50, yes(death, u"Active") = true;
            byte(death, u"Usage") = 2, frame(1);
            whole(body, u"Health") = 58, whole(body, u"HealthMax") = 59, frame(1);
            Expect(whole(body, u"Health") == 59, "never more than all"), whole(body, u"HealthMax") = 200, whole(body, u"Health") = 0, frame(1), whole(body, u"Health") = 100;

            // The heart
            const auto h = [&](const char16_t* n) -> float& { return real(heart, n); };
            const auto b = [&](const char16_t* n) -> bool& { return yes(heart, n); };
            const auto still = [&] {
                for (const char16_t* n : { u"ShockCheckStarted", u"bShockActive", u"bFadeOut", u"bPlaySound", u"bNormalActive", u"bForceHeartBeat", u"bDisabled" })
                    b(n) = false;
                whole(heart, u"ShockDamage") = 0, h(u"FadeOutTime") = h(u"CurrentInterval") = h(u"ShockAccumTime") = h(u"CurrentShockDuration") = 0;
            };
            still(), numbers(heart, { { u"NormalTreshold", 30 }, { u"NormalInterval", 1.5f }, { u"NormalVolume", 0.6f }, { u"NormalFadeOutTime", 2 }, { u"ShockInterval", 1 }, { u"ShockVolume", 0.9f }, { u"MaxShockAccumTime", 3 }, { u"ShockTreshold", 40 },
                                      { u"ShockDuration", 1.5f }, { u"ShockFadeOutTime", 4 } });
            whole(heart, u"PawnHealth") = 30, yes(sound, u"bWasPlaying") = false, state.audible = false, numbers(sound, { { u"PlaybackTime", 1 }, { u"FadeOutStopTime", 5 }, { u"FadeOutStartTime", 1 } });
            frame(0.5f);
            Expect(b(u"bNormalActive") && b(u"bPlaySound") && h(u"BeatInterval") == 1.5f && h(u"CurrentInterval") == 1.5f && h(u"CurrentVolume") == 0.6f && real(sound, u"FadeInTargetVolume") == 0.6f, "with little health the heart is heard");
            yes(sound, u"bWasPlaying") = true, real(sound, u"FadeInTargetVolume") = 0, frame(0.5f);
            Expect(h(u"CurrentInterval") == 1 && real(sound, u"FadeInTargetVolume") == 0, "beat by beat");
            whole(heart, u"PawnHealth") = 31, frame(0.5f); // 0.6 / 2 * 0.5
            Expect(!b(u"bNormalActive") && b(u"bFadeOut") && Near(h(u"CurrentVolume"), 0.45f) && h(u"FadeOutTime") == 1.5f, "it gets quiet with more");
            frame(1.5f), frame(0.5f);
            Expect(h(u"CurrentVolume") == 0 && !b(u"bFadeOut") && !b(u"bPlaySound"), "and stops");
            still(), b(u"bDisabled") = true, whole(heart, u"PawnHealth") = 3, frame(0.5f);
            Expect(b(u"bNormalActive") && !b(u"bPlaySound"), "unless it is turned off");
            still(), b(u"bShockActive") = b(u"ShockCheckStarted") = true, whole(heart, u"PawnHealth") = 100, frame(1);
            const bool lasts = b(u"bShockActive") && h(u"CurrentShockDuration") == 1 && h(u"ShockAccumTime") == 1;
            frame(0.5f);
            Expect(lasts && !b(u"bShockActive") && h(u"CurrentShockDuration") == 0 && b(u"bFadeOut") && h(u"FadeOutTime") == 3.5f, "a shock ends");
            still(), b(u"bForceHeartBeat") = true, whole(heart, u"PawnHealth") = 3, frame(1);
            Expect(!b(u"bNormalActive"), "or somebody else says when it beats");
            still(), b(u"bPlaySound") = true, in(heart, u"HeartBeatAudio") = nullptr;
            Expect(fails([&] { frame(1); }, "without its sound"), "a heart has a sound"), in(heart, u"HeartBeatAudio") = &sound, still(), yes(player, u"bCinematicMode") = true, whole(heart, u"PawnHealth") = 3, frame(1);
            Expect(!b(u"bNormalActive"), "in films it is not heard"), yes(player, u"bCinematicMode") = false;

            // What it hears of a wound: healing tells it too
            const auto wound = [&](int32_t lost) { // healing by nothing tells it of no loss; what was lost before is in the sum
                whole(heart, u"ShockDamage") = lost, whole(body, u"Health") = 50, heals.Get<int32_t>(u"m_HpPerSecond") = 0, state.healing = 1, frame(0);
            };
            still(), wound(0);
            Expect(b(u"ShockCheckStarted") && h(u"ShockAccumTime") == 0, "the first wound begins the count");
            wound(39);
            const bool calm = !b(u"bShockActive");
            wound(40);
            Expect(calm && b(u"bShockActive") && b(u"bPlaySound") && h(u"BeatInterval") == 1 && h(u"CurrentVolume") == 0.9f, "many at once are a shock");
            h(u"ShockAccumTime") = 3, wound(40);
            Expect(!b(u"ShockCheckStarted") && whole(heart, u"ShockDamage") == 0, "but not over a long time");
            still(), b(u"ShockCheckStarted") = b(u"bDisabled") = true, wound(50);
            Expect(b(u"bShockActive") && !b(u"bPlaySound"), "a heart that is turned off"), still(), b(u"bForceHeartBeat") = true, wound(50);
            Expect(!b(u"bShockActive") && !b(u"ShockCheckStarted"), "or beats anyway"), still();
        }

        // What the player sees at the edges
        {
            clear(pictures, u"PlayerPostProcesses");
            const auto show = [&] { run(pictures, u"Tick", 77.0f); };
            const auto picture = [&](const char16_t* kind, float value) -> ScriptObject& {
                ScriptObject& one = make(kind);
                clear(pictures, u"PlayerPostProcesses");
                const Members entry = more(pictures, u"PlayerPostProcesses");
                entry.Get<ScriptObject*>(u"PlayerPostProcess") = &one, entry.Get<float>(u"Value") = value, in(one, u"MaterialInstance1") = in(one, u"Material") = &make(u"Engine.MaterialInstanceConstant");
                yes(one, u"Active") = true, real(one, u"Duration") = 4, real(one, u"StartTime") = 10;
                return one;
            };
            const auto seen = [&](ScriptObject& one, const char16_t* n) { return shown(*in(one, u"Material"), n); };
            real(info, u"TimeSeconds") = 11; // a quarter of the time is over
            ScriptObject& hit = picture(u"SHGame.PlayerPostProcessHit", 0);
            real(hit, u"HitEffectStrength") = 0.5f, real(hit, u"BloodTexStrengthFactor") = 2, yes(hit, u"Active") = false, show();
            const bool off = seen(hit, u"BloodTexStrength") == -99;
            yes(hit, u"Active") = true, show();
            Expect(off && Near(seen(hit, u"BloodTexStrength"), 0.75f) && Near(seen(hit, u"SceneSaturationStrength"), 0.25f) && Near(seen(hit, u"codeFlashbackBlendStrength"), 0.375f), "a blow");
            real(info, u"TimeSeconds") = 13, show();
            const bool pale = seen(hit, u"SceneSaturationStrength") == 0;
            real(info, u"TimeSeconds") = 0, show();
            Expect(pale && seen(hit, u"BloodTexStrength") == 0, "before the first moment nothing is seen");
            real(info, u"TimeSeconds") = 13, byte(hit, u"Usage") = 1, show(), real(info, u"TimeSeconds") = 11;
            in(hit, u"MaterialInstance1") = nullptr;
            Expect(fails(show, "without its material"), "it has a material");
            ScriptObject& scream = picture(u"SHGame.PlayerPostProcessScreamer", 0);
            real(scream, u"ScreamerBloodTexStrengthFactor") = 2, show();
            Expect(Near(seen(scream, u"BloodTexStrength"), 1.5f) && Near(seen(scream, u"SceneSaturationStrength"), 0.5625f) && Near(seen(scream, u"codeFlashbackBlendStrength"), 0.75f), "a scream");
            ScriptObject& bleeds = picture(u"SHGame.PlayerPostProcessBleedOut", 0.866f);
            real(bleeds, u"BleedOutEffectIntensity") = 0.5f, show();
            const bool bleeding = Near(seen(bleeds, u"codeBleedOutStrength"), 0.3f);
            at(pictures, u"PlayerPostProcesses", 0).Get<float>(u"Value") = 0.6f, show();
            Expect(bleeding && seen(bleeds, u"codeBleedOutStrength") == 0, "little health");
            ScriptObject& balance = picture(u"SHGame.PlayerPostProcessBalancing", 0.5f);
            real(balance, u"PulseIncreaseCoeff") = 3, show();
            Expect(seen(balance, u"codePulseIntensity") == 1.5f, "balancing");
            ScriptObject& arm = picture(u"SHGame.PlayerPostProcessJPTentacleHit", 0);
            show();
            const bool late = Near(seen(arm, u"BlendBlurParameter"), 0.9375f); // 1 - 0.05 * 1.25
            real(info, u"TimeSeconds") = 10.1f, show();
            Expect(late && Near(seen(arm, u"BlendBlurParameter"), 0.5f), "an arm from the dark"), real(info, u"TimeSeconds") = 14, show();
            Expect(Near(seen(arm, u"BlendBlurParameter"), 0), "which lets go"), real(info, u"TimeSeconds") = 11;
            ScriptObject& lamp = picture(u"SHGame.PlayerPostProcessFlashlight", 0);
            ScriptObject& ultraviolet = make(u"SHGame.SHInventory_GadgetFlashUV");
            show();
            const bool dark = seen(lamp, u"codeFlashlightIntensity") == 0;
            ScriptObject*& held = at(hands, u"m_AttachPoints", 0).Get<ScriptObject*>(u"m_Item");
            held = &ultraviolet;
            yes(ultraviolet, u"m_Enabled") = true, show();
            const bool unlit = seen(lamp, u"codeFlashlightIntensity") == 0;
            yes(ultraviolet, u"GlowOn") = true;
            const bool in_hand = fails(show, "without something that it needs");
            held = nullptr, at(bag, u"m_Slots", 0).Get<ScriptObject*>(u"m_Item") = &ultraviolet;
            Expect(dark && unlit && in_hand && fails(show, "without something that it needs"), "a lamp shines into the camera"), at(bag, u"m_Slots", 0).Get<ScriptObject*>(u"m_Item") = nullptr;
            picture(u"SHGame.PlayerPostProcessDeath", 0), show(), picture(u"SHGame.PlayerPostProcess", 0);
            Expect(fails(show, "another picture"), "others are refused"), at(pictures, u"PlayerPostProcesses", 0).Get<ScriptObject*>(u"PlayerPostProcess") = nullptr;
            Expect(fails(show, "missing"), "and none");
        }

        // The body, each frame
        {
            ScriptObject &shower = make(u"SHGame.SHPawnShowerEffect"), &water = make(u"SHGame.SHPawnWaterEffect"), &light = make(u"SHGame.Surroundings"), &steps = make(u"SHGame.FootSteps"), &moves = make(u"SHGame.SHAnimSkelMeshComponent");
            const auto frame = [&](float seconds) { return TickBody(machine, state, body, seconds); };
            yes(body, u"m_DoNotTick") = true;
            const bool waits = !frame(1);
            yes(body, u"m_DoNotTick") = false, byte(body, u"Role") = 3;
            Expect(waits && fails([&] { frame(1); }, "makes it wet"), "who waits does nothing"), in(body, u"ShowerEffect") = &shower;
            Expect(fails([&] { frame(1); }, "makes it wet"), "a body can get wet"), in(body, u"WaterEffect") = &water;
            Expect(fails([&] { frame(1); }, "without its light"), "and has a light"), in(body, u"LightEnvironment") = &light, in(body, u"CylinderComponent") = &make(u"Engine.CylinderComponent");
            turned(body, u"Rotation") = { 0, 16384, 0 }, vector(body, u"Location") = { 1, 2, 3 }, real(body, u"m_MeleeAttackTargetEnum_Offset") = 50, in(body, u"WaterVolume") = &info, real(body, u"WaterVolumeSinkRatio") = 1, state.ticked = false, yes(body, u"bTicked") = true;
            Expect(frame(1) && !yes(body, u"bTicked") && Near(vector(body, u"m_MeleeAttackTargetEnum_Center"), { 1, 52, 3 }) && !in(body, u"WaterVolume") && real(body, u"WaterVolumeSinkRatio") == 0, "where blows look for somebody");

            // Wet feet
            state.foot_steps = &steps, real(shower, u"WaterIntensity") = 0.7f, frame(1);
            const bool wet = yes(body, u"m_WasWet") && count(steps, u"m_WetPawns") == 1;
            real(shower, u"WaterIntensity") = 0.6f, real(water, u"WaterBlendStrength") = 0.3f, real(water, u"WaterBlendStrength2") = 0.4f, frame(1);
            const bool still = yes(body, u"m_WasWet");
            const Members record = more(steps, u"m_FootStepRecords");
            record.Get<ScriptObject*>(u"m_Mesh") = &mesh, record.Get<int32_t>(u"m_Flags") = 7, put(steps, u"m_WetPawns", &info), put(steps, u"m_WetPawns", &body), real(water, u"WaterBlendStrength2") = 0, frame(1);
            Expect(wet && still && !yes(body, u"m_WasWet") && count(steps, u"m_WetPawns") == 1 && record.Get<int32_t>(u"m_Flags") == 6, "wet feet leave other traces");
            in(body, u"m_FootStepsData") = &info, real(water, u"WaterBlendStrength") = 1, frame(1);
            const bool known = count(steps, u"m_WetPawns") == 2;
            yes(body, u"m_WasWet") = false, record.Get<ScriptObject*>(u"m_Mesh") = nullptr;
            ScriptObject& traces = *(in(body, u"m_FootStepsData") = &make(u"SHGame.SHPawnFootStepsData"));
            Inside(machine, traces, u"m_Wet").Get<ScriptObject*>(u"m_DecalR") = &paint, frame(1);
            const Members begun = at(steps, u"m_FootStepRecords", count(steps, u"m_FootStepRecords") - 1);
            Expect(known && begun.Get<ScriptObject*>(u"m_Mesh") == &mesh && begun.Get<uint8_t>(u"m_MatID") == 255 && begun.Get<uint8_t>(u"m_MatUsage") == 1 && begun.Get<int32_t>(u"m_Flags") == 1 && begun.Inside(u"m_MatData").Get<ScriptObject*>(u"m_DecalR") == &paint, "or traces of their own"), state.foot_steps = nullptr;

            // Shadows of who is above the player
            ScriptObject &above = make(u"SHGame.SHPlayerPawn"), &shape = make(u"Engine.SkeletalMeshComponent"), &lit = make(u"SHGame.Surroundings"), &own = make(u"SHGame.SHPlayerController");
            in(above, u"Mesh") = &shape, in(above, u"LightEnvironment") = &lit, in(above, u"ShowerEffect") = &shower, in(above, u"WaterEffect") = &water, in(above, u"Controller") = &own, yes(own, u"bIsPlayer") = true, byte(above, u"Role") = 3, real(above, u"ZShadowFadingDistance") = 40;
            yes(above, u"DefaultShadowCastSettings") = true, Inside(machine, shape, u"Bounds").Get<Vector>(u"Origin").z = 100, Inside(machine, shape, u"Bounds").Get<Vector>(u"BoxExtent").z = 60;
            state.surroundings[&lit].first = false;
            TickBody(machine, state, above, 1);
            const bool casts = yes(shape, u"CastShadow") && yes(lit, u"bCastShadows") && !state.surroundings[&lit].first;
            Inside(machine, shape, u"Bounds").Get<Vector>(u"BoxExtent").z = 59, TickBody(machine, state, above, 1);
            Expect(casts && !yes(shape, u"CastShadow") && !yes(lit, u"bCastShadows") && state.surroundings[&lit].first, "somebody above the player has no shadow");
            state.surroundings[&lit].first = false, TickBody(machine, state, above, 1);
            Expect(!state.surroundings[&lit].first, "that changes once"), in(player, u"Pawn") = nullptr, yes(shape, u"CastShadow") = true, TickBody(machine, state, above, 1);
            Expect(yes(shape, u"CastShadow"), "or not without a player"), in(player, u"Pawn") = &body, in(above, u"Mesh") = nullptr;
            Expect(fails([&] { TickBody(machine, state, above, 1); }, "without its mesh"), "a body has a mesh"), in(above, u"Mesh") = &shape;

            // Somebody who was blocked
            in(above, u"Mesh") = &moves, real(moves, u"AnimRateScale") = 1, real(above, u"m_BlockedSlowdownTimer") = 1.5f, real(above, u"m_BlockedSlowdownRecoveryTime") = 2;
            const auto speed = [&](float seconds) { return TickBody(machine, state, above, seconds), real(moves, u"AnimRateScale"); };
            Expect(speed(1) == 0 && real(above, u"m_BlockedSlowdownTimer") == 0.5f && speed(1) == 0 && real(above, u"m_BlockedSlowdownTimer") == 0 && speed(0.5f) == 0.25f && speed(9) == 1 && speed(1) == 1, "who was blocked stands, then moves faster and faster");

            // What it stands on may come first
            ScriptObject& base = make(u"Engine.Actor");
            in(above, u"Base") = &base, byte(base, u"Role") = 3, yes(base, u"bTicked") = true, speed(1);
            const bool later = yes(base, u"bTicked");
            yes(above, u"bNeedsBaseTickedFirst") = true, byte(base, u"TickGroup") = 1, speed(1);
            const bool other = yes(base, u"bTicked");
            byte(base, u"TickGroup") = 0, speed(1);
            Expect(later && other && !yes(base, u"bTicked"), "what somebody stands on goes first");
            const auto refuses = [&](const char16_t* what, ScriptObject* with, const char* text) {
                in(above, what) = with;
                const bool good = fails([&] { speed(1); }, text);
                in(above, what) = nullptr;
                return good;
            };
            ScriptObject& sockets = make(u"SHGame.Sockets");
            in(above, u"SocketDataInstances") = &sockets;
            EngineState::SocketEffect effect;
            effect.what = &make(u"SHGame.Point"), effect.ticks = true, effect.delay = 5, state.socket_effects[&sockets] = { effect }, speed(1);
            Expect(state.socket_effects[&sockets][0].delay == 4, "what is at the points of a mesh goes on"), state.socket_effects.clear(), in(above, u"SocketDataInstances") = nullptr;
            ScriptObject& dissolves = *(in(above, u"DissolveEffect") = &make(u"SHGame.SHMonsterDissolveEffect"));
            real(dissolves, u"Duration") = 8, real(dissolves, u"StartTime") = 10, put(dissolves, u"MatList", &paint);
            const auto gone = [&](float when) {
                real(info, u"TimeSeconds") = when, clear(paint, u"ScalarParameterValues"), speed(1);
                return count(paint, u"ScalarParameterValues") ? at(paint, u"ScalarParameterValues", 0).Get<float>(u"ParameterValue") : 0.0f;
            };
            Expect(gone(0) == 0 && gone(10) == 0 && gone(12) == 0.25f && gone(16) == 0.75f && yes(above, u"bUseDitherAndDissolveShaderChunk"), "a dead monster dissolves");
            struct Cloud
            {
                ScriptObject* who = nullptr;
                Vector where;
                Rotator turned;
            };
            std::vector<Cloud> clouds;
            machine.Register(u"SHGame.SHMonsterDissolveEffect.SpawnDissolveCloudEmitter", [&](NativeCall& c) { clouds.push_back({ c.Get<ScriptObject*>(0), c.Get<Vector>(1), c.Get<Rotator>(2) }); });
            in(dissolves, u"Outer") = &above, yes(dissolves, u"bShouldSpawnCloud") = true, vector(above, u"Location") = { 7, 8, 9 }, turned(above, u"Rotation") = { 0, 300, 0 }, gone(10), gone(12), gone(14);
            Expect(clouds.size() == 1 && clouds[0].who == &above && clouds[0].where == Vector{ 7, 8, 9 } && clouds[0].turned == Rotator{ 0, 300, 0 } && yes(dissolves, u"CloudSpawned"), "in one cloud, where it is");
            yes(dissolves, u"CloudSpawned") = false, byte(above, u"Physics") = 10, byte(above, u"Role") = 0, gone(12); // so that only this is done with it
            const bool whole_body = clouds.size() == 2 && clouds[1].where == Vector{ 7, 8, 9 };
            yes(dissolves, u"CloudSpawned") = false, in(dissolves, u"Outer") = &info;
            Expect(whole_body && refuses(u"DissolveEffect", &dissolves, "nobody who dissolves"), "also if it lies there as a solid body without bones that move"), byte(above, u"Physics") = 0, byte(above, u"Role") = 3, yes(dissolves, u"CloudSpawned") = true;
            clear(dissolves, u"MatList"), put(dissolves, u"MatList", nullptr);
            Expect(refuses(u"DissolveEffect", &dissolves, "nothing to dissolve"), "if it has something to dissolve");

            // Bits that fall from a miner who storms ahead
            ScriptObject &miner = make(u"SHGame.SHPawnMinerBase"), &caster = make(u"SHGame.DebrisCaster");
            in(miner, u"Mesh") = &shape, in(miner, u"LightEnvironment") = &lit, in(miner, u"ShowerEffect") = &shower, in(miner, u"WaterEffect") = &water, in(miner, u"Controller") = &own, yes(miner, u"m_DoNotTick") = true;
            const Members often = Inside(machine, miner, u"m_DebrisFrequency");
            often.Get<float>(u"First") = 0.25f, often.Get<int32_t>(u"Times") = 3, real(caster, u"m_TimeToCast") = -1;
            const auto casts_in = [&](const Vector& way, bool storms) {
                vector(miner, u"MoveVelocity") = way, Inside(machine, miner, u"m_PawnState").Get<int32_t>(u"Low") = storms ? 1 << 22 : 0;
                run(miner, u"PawnSpecificTick", 0.1f);
                return real(caster, u"m_TimeToCast");
            };
            casts_in({ 100, 0, 0 }, true), in(miner, u"m_DebrisCaster") = &caster;
            const bool off = casts_in({ 100, 0, 0 }, true) == -1;
            yes(caster, u"m_IsEnabled") = true;
            Expect(off && casts_in({}, true) == -1 && casts_in({ 100, 0, 0 }, false) == -1 && !yes(caster, u"m_LoopInProgress") && casts_in({ 100, 0, 0 }, true) == 0.25f && yes(caster, u"m_LoopInProgress") && Inside(machine, caster, u"m_LoopData").Get<int32_t>(u"Times") == 3,
                   "bits fall from a miner who storms ahead");
            real(caster, u"m_TimeToCast") = 0.1f;
            const bool goes = casts_in({ 0, 50, 0 }, true) == 0.1f, stands = casts_in({}, true) == -1;
            real(caster, u"m_TimeToCast") = 0.1f;
            Expect(goes && stands && casts_in({ 0, 50, 0 }, false) == -1, "until they stand or walk");
        }

        // Noises
        {
            ScriptObject &thing = make(u"Engine.Actor"), &other = make(u"Engine.Actor");
            const auto noise = [&](ScriptObject& maker, float loud, float when, Vector place) { real(info, u"TimeSeconds") = when, vector(maker, u"Location") = place, run(maker, u"MakeNoise", loud); };
            const auto first = [&] { return std::pair{ real(body, u"noise1time"), real(body, u"noise1loudness") }; };
            const auto second = [&] { return std::pair{ real(body, u"noise2time"), real(body, u"noise2loudness") }; };
            using Two = std::pair<float, float>;
            noise(thing, 1, 5, {});
            Expect(first() == Two{}, "a noise of nobody"), in(thing, u"Instigator") = in(other, u"Instigator") = in(body, u"Instigator") = &body, real(body, u"SoundDampening") = 0.5f, in(other, u"Owner") = &body;
            noise(thing, 0.8f, 5, { 100, 0, 0 });
            Expect(first() == Two{ 5, 0.8f } && vector(body, u"noise1spot").x == 100, "a noise is kept");
            noise(other, 0.8f, 5.1f, { 300, 0, 0 });
            Expect(first() == Two{ 5, 0.8f } && second() == Two{ 5.1f, 0.4f } && vector(body, u"noise2spot").x == 300, "and a second, quieter from the body itself");
            noise(thing, 0.8f, 5.15f, { 100, 0, 49 });
            Expect(first().first == 5, "the same again is not news"), noise(thing, 0.95f, 5.15f, { 100, 0, 49 });
            Expect(first() == Two{ 5.15f, 0.95f } && second().first == 5.1f, "a louder one is");
            noise(thing, 0.3f, 5.16f, { 900, 0, 0 });
            Expect(first().first == 5.15f && second().first == 5.1f, "a quiet one far away is forgotten"), noise(thing, 0.4f, 5.17f, { 900, 0, 0 });
            Expect(first() == Two{ 5.17f, 0.4f }, "unless the second was no louder");
            byte(info, u"NetMode") = 3, noise(thing, 1, 9, {}), byte(info, u"NetMode") = 0, yes(info, u"bPlayersOnly") = true, noise(thing, 1, 9, {}), yes(info, u"bPlayersOnly") = false;
            Expect(first().first == 5.17f, "nobody hears when the world stands still");
            ScriptObject &listener = make(u"Engine.Listener"), &ears = make(u"SHGame.SHPawn");
            in(player, u"NextController") = &listener, noise(thing, 1, 9, {}), in(listener, u"Pawn") = &ears;
            real(ears, u"HearingThreshold") = 100, vector(ears, u"Location") = { 90, 0, 0 };
            float heard = 0;
            machine.Register(u"Engine.Listener.HearNoise", [&](NativeCall& c) { heard = c.Get<ScriptObject*>(1) == &thing ? c.Get<float>(0) : -1.0f; });
            const auto hears = [&](float when) { return heard = 0, noise(thing, 1, when, {}), heard; };
            const bool well = hears(19) == 1, threshold = (real(ears, u"HearingThreshold") = 80, hears(29) == 0), alert = (real(ears, u"Alertness") = 0.5f, hears(39) == 1);
            Expect(well && threshold && alert, "characters hear it if they are near enough"), in(player, u"NextController") = nullptr, in(body, u"Instigator") = nullptr;
            Expect(fails([&] { noise(other, 1, 29, {}); }, "of nobody"), "somebody makes it");
        }

        // The sticks
        {
            const auto go = [&](Vector stick, Rotator view) { return call(player, u"ComputeMoveVelocity", Vector{}, stick, view); };
            Expect(Near(go({ 0.03f, 0.03f, 0 }, {}), {}) && Near(go({ 1, 0, 0 }, {}), { 2, 0, 0 }) && Near(go({ 0, 0.475f, 0 }, { 0, 16384, 0 }), { -1.5f, 0, 0 }), "the way to go, by the stick and the view");
            const auto cut = [&] { return call(player, u"IsChangeInViewTarget", false); };
            turned(camera, u"ViewRotationCut").yaw = 100, turned(body, u"ViewRotation").yaw = 65536 - 5400;
            const bool none = !cut();
            yes(camera, u"bViewRotationCut") = true;
            const bool far_away = cut() && !yes(camera, u"bViewRotationCut");
            yes(camera, u"bViewRotationCut") = true, turned(body, u"ViewRotation").yaw = 65536 - 5300;
            Expect(none && far_away && !cut(), "a view that was cut to look another way");
            const auto may = [&] { return call(player, u"IsPlayerInputEnabled", false); };
            ScriptObject& eye = make(u"SHGame.SHCameraActor");
            const bool free = may();
            const Members blend = more(camera, u"CameraActors");
            const bool nobody = may();
            blend.Get<ScriptObject*>(u"CameraActor") = &eye;
            const bool held = !may();
            yes(eye, u"bEnablePlayerInput") = true;
            Expect(free && nobody && held && may() && (in(player, u"PlayerCamera") = nullptr, may()) && !call(player, u"DebugAllwaysRun", true), "a level's camera may stop the player"), in(player, u"PlayerCamera") = &camera, clear(camera, u"CameraActors");

            Rotator turn{ 1000, 2000, 5 };
            vector(body, u"InputMove") = { 1, 0, 0 }, run(player, u"FixInputToRoll", turn);
            const bool level = turn.roll == 5;
            turned(camera, u"Rotation").roll = 16384, run(player, u"FixInputToRoll", turn);
            Expect(level && Near(vector(body, u"InputMove"), { 0, 1, 0 }) && Near(turn, { -2000, 1000, 0 }), "a view that leans turns the sticks");
            turned(camera, u"Rotation").roll = 32768, turn = { -2000, 1000, 0 }, vector(body, u"InputMove") = { 1, 0.5f, 0.25f }, run(player, u"FixInputToRoll", turn);
            Expect(Near(vector(body, u"InputMove"), { 1, -0.5f, 0 }) && Near(turn, { 2000, -1000, 0 }), "and upside down"), turned(camera, u"Rotation").roll = 0;
        }

        // How they turn the camera
        {
            Rotator view, input;
            const auto look = [&](Rotator from, Rotator by, float seconds) { view = from, input = by, run(camera, u"InternalProcessViewRotation", seconds, view, input); };
            const auto way = [&](const char16_t* kind) -> ScriptObject& {
                ScriptObject& mode = make(kind);
                in(mode, u"Camera") = &camera, real(mode, u"VerticalSpeedRate") = 2, real(mode, u"HorizontalSpeedRate") = 3;
                return mode;
            };
            const auto only = [&](ScriptObject& mode) {
                clear(camera, u"CameraBlendList"), clear(camera, u"CameraPaths"), clear(camera, u"CameraActors");
                more(camera, u"CameraBlendList").Get<ScriptObject*>(u"CameraMode") = &mode, in(camera, u"ActiveCameraMode") = &mode;
            };
            ScriptObject& simple = way(u"SHGame.CameraMode");
            only(simple), look({ 5, 5, 5 }, { 100, 200, 3 }, 1);
            Expect(turned(simple, u"Rotation").pitch == 200 && turned(simple, u"Rotation").yaw == 600 && turned(simple, u"Rotation").roll == 3 && Near(view, { 0, 600, 0 }) && Near(input, {}) && turned(camera, u"InputRotation").yaw == 200 && whole(camera, u"UpdateTag") == 1 &&
                       whole(simple, u"UpdateTag") == 1, "the sticks turn the view");
            ScriptObject& fading = way(u"SHGame.CameraMode");
            turned(fading, u"Rotation").yaw = 65536 - 1400;
            const Members half = more(camera, u"CameraBlendList");
            half.Get<ScriptObject*>(u"CameraMode") = &fading, half.Get<float>(u"Weight") = 0.25f, look({}, { 0, 0, 0 }, 1);
            Expect(Near(view, { 0, 100, 0 }), "a blend of two ways to look, the short way around"), half.Get<float>(u"Weight") = 0, look({}, { 0, 10, 0 }, 1);
            Expect(view.yaw == 630 && turned(fading, u"Rotation").yaw == 65536 - 1400, "only the active one hears the sticks");
            ScriptObject& path = way(u"SHGame.CameraMode");
            const Members along = more(camera, u"CameraPaths");
            along.Get<ScriptObject*>(u"CameraMode") = &path, along.Get<float>(u"Weight") = 1, along.Get<float>(u"TargetWeight") = 0.2f, look({}, { 0, 10, 0 }, 1);
            Expect(view.yaw == 30 && turned(simple, u"Rotation").yaw == 630, "a path takes them");
            clear(camera, u"CameraPaths");
            const Members eye = more(camera, u"CameraActors");
            look({}, { 0, 10, 0 }, 1), eye.Get<ScriptObject*>(u"CameraActor") = &make(u"SHGame.SHCameraActor"), eye.Get<float>(u"Weight") = 1, eye.Get<float>(u"TargetWeight") = 0.2f, look({}, { 0, 10, 0 }, 1);
            const bool theirs = Near(view, { 100, 16384, 0 }) && turned(simple, u"Rotation").yaw == 660;
            eye.Get<bool>(u"bCinematicMode") = true, look({}, {}, 1);
            Expect(theirs && view.yaw == 660, "a level's camera"), yes(camera, u"bDebugCamera") = true;
            Expect(fails([&] { look({}, {}, 1); }, "makers"), "and the makers' one"), yes(camera, u"bDebugCamera") = false;
            half.Get<ScriptObject*>(u"CameraMode") = nullptr;
            Expect(fails([&] { look({}, {}, 1); }, "without a way to look"), "a blend has a way to look");

            // Around the player
            ScriptObject& orbit = way(u"SHGame.CameraModeOrbit");
            only(orbit), real(orbit, u"AngleUpLimit") = 45, real(orbit, u"AngleDownLimit") = -45, look({}, { 9000, 100, 0 }, 1);
            const bool up = turned(orbit, u"Rotation").pitch == 8192 && turned(orbit, u"Rotation").yaw == 300;
            look({}, { -9000, 0, 0 }, 1);
            Expect(up && turned(orbit, u"Rotation").pitch == -8192 && turned(orbit, u"PrevRotation").pitch == 8192, "up and down to a limit");
            yes(orbit, u"bAllowInputRotation") = yes(orbit, u"bAllowInputRotationInStand") = true, vector(body, u"InputMove") = { 0, 0.5f, 0 }, vector(body, u"Velocity") = {};
            turned(orbit, u"Rotation") = {}, numbers(orbit, { { u"InputRotationTime", 2 }, { u"InputRotationSpeedTime", 4 } }), look({}, {}, 1); // half as fast, 1 / 2 / 2 of a quarter turn
            Expect(real(orbit, u"InputRotationSpeed") == 0.5f && Near(vector(orbit, u"DstDirection"), { 0, 1, 0 }) && Near(turned(orbit, u"Rotation"), { 0, 4096, 0 }), "who walks to a side turns the view");
            vector(body, u"InputMove") = {}, turned(orbit, u"Rotation") = {}, look({}, {}, 1);
            Expect(turned(orbit, u"Rotation").yaw > 4000 && real(orbit, u"InputRotationSpeed") == 0.375f, "less and less when they stand"), real(orbit, u"AllowInputRotationDelay") = 7, look({}, { 0, 1, 0 }, 1);
            Expect(real(orbit, u"InputRotationSpeed") == 0 && real(orbit, u"AllowInputRotationDelay") == 0, "and not while the stick turns it");
            yes(orbit, u"bAllowInputRotationInStand") = false, vector(body, u"InputMove") = { 0, 1, 0 }, vector(body, u"Velocity") = { 3, 4, 0 }, look({}, {}, 1);
            const bool stands = real(orbit, u"InputRotationSpeed") == 0;
            vector(body, u"Velocity") = { 3, 5, 0 }, yes(orbit, u"bDoNotRotateWhenOppositeMove") = true, look({}, {}, 0);
            const bool side = real(orbit, u"InputRotationSpeed") == 1;
            vector(body, u"InputMove") = { 1, 0, 0 }, look({}, {}, 0);
            const bool ahead = real(orbit, u"InputRotationSpeed") == 0.5f;
            vector(body, u"InputMove") = { -0.6f, 0.8f, 0 }, look({}, {}, 0);
            const bool back = Near(real(orbit, u"InputRotationSpeed"), 0.8f);
            vector(body, u"InputMove") = { -1, 0, 0 }, look({}, {}, 0);
            Expect(stands && side && ahead && back && real(orbit, u"InputRotationSpeed") == 0, "but not backwards"), vector(body, u"InputMove") = {};

            // In a fight, walking, beside a target
            ScriptObject& fight = way(u"SHGame.CameraModeCombat");
            only(fight), numbers(fight, { { u"AngleUpLimit", 45 }, { u"AngleDownLimit", -45 } }), look({}, { 9, 0, 0 }, 1);
            const bool aims = !yes(fight, u"bDisableTargetRotation");
            look({}, { 0, 9, 0 }, 1);
            const bool turns = yes(fight, u"bDisableTargetRotation");
            yes(fight, u"bEnableFinishAttackFOV") = true, look({}, { 0, 9, 0 }, 1);
            Expect(aims && turns && turned(fight, u"Rotation").yaw == 27, "in a fight");
            ScriptObject& walk = way(u"SHGame.CameraModeMove");
            only(walk), look({}, { 0, 16384, 0 }, 0.5f);
            Expect(real(walk, u"InputViewAngularSpeed") == 180, "how fast the view turns");
            ScriptObject &beside = way(u"SHGame.CameraModeStrafe"), &target = make(u"SHGame.SHPawn");
            only(beside), real(beside, u"TargetRotationTime") = 4, vector(body, u"Location") = { 10, 0, 0 }, vector(target, u"Location") = { 10, 50, 0 }, look({}, { 0, 10, 0 }, 1);
            const bool alone = turned(beside, u"Rotation").yaw == 30;
            turned(beside, u"Rotation").yaw = 0, in(camera, u"CameraTarget") = &target, look({}, { 0, 10, 0 }, 1); // a quarter turn lasts 2
            Expect(alone && Near(turned(beside, u"Rotation"), { 0, 8192, 0 }), "it turns to the target by itself"), look({}, {}, 9);
            Expect(Near(view, { 0, 16384, 0 }), "and there it stays"), in(beside, u"Camera") = nullptr;
            Expect(fails([&] { look({}, {}, 1); }, "without its camera"), "a way to look has a camera");
            ScriptObject &linked = way(u"SHGame.CameraModeLinked"), &rail = way(u"SHGame.CameraModePath");
            only(linked), more(camera, u"CameraPaths").Get<ScriptObject*>(u"CameraMode") = &rail, at(camera, u"CameraPaths", 0).Get<float>(u"Weight") = 1, turned(rail, u"Rotation").yaw = 99, look({}, { 5, 5, 5 }, 1);
            Expect(view.yaw == 0 && turned(linked, u"Rotation").yaw == 0, "some do not turn");

            // Within limits: at a door, a pushed thing and on tracks
            const auto limits = [&](ScriptObject& o) { numbers(o, { { u"AngleUpLimit", 45 }, { u"AngleDownLimit", -22.5f }, { u"AngleRightLimit", 90 }, { u"AngleLeftLimit", -11.25f } }); };
            ScriptObject &door = way(u"SHGame.CameraModeDoorExt"), &still = way(u"SHGame.CameraModeFixed"), &push = way(u"SHGame.CameraModePushObject"), &track = way(u"SHGame.CameraModeTrajectory");
            only(door), limits(door), turned(door, u"CameraRotation") = { 10, 20, 30 }, look({}, { 100, 200, 5 }, 1);
            const bool ajar = turned(door, u"LocalRotation") == Rotator{ 100, 200, 0 } && turned(door, u"Rotation") == Rotator{ 110, 220, 30 };
            look({}, { 20000, 20000, 0 }, 1);
            const bool far = turned(door, u"LocalRotation") == Rotator{ 8192, 16384, 0 };
            look({}, { -20000, -20000, 0 }, 1);
            Expect(ajar && far && turned(door, u"LocalRotation") == Rotator{ -4096, -2048, 0 } && Near(view, { 0, -2028, 0 }), "through a door");
            only(still), numbers(still, { { u"AngleUpLimit", 45 }, { u"AngleDownLimit", -22.5f } }), look({}, { 100, 200, 5 }, 1);
            const bool free_way = turned(still, u"Rotation") == Rotator{ 200, 600, 0 };
            look({}, { 20000, 20000, 0 }, 1);
            const bool high = turned(still, u"Rotation") == Rotator{ 8192, 60600, 0 };
            look({}, { -20000, 0, 0 }, 1);
            Expect(free_way && high && turned(still, u"Rotation").pitch == -4096, "from a fixed place");
            only(push), limits(push), turned(body, u"Rotation") = { 1, 777, 3 }, look({}, { 100, 200, 5 }, 1);
            const bool pushed = turned(push, u"LocalRotation") == Rotator{ 200, 600, 0 } && turned(push, u"Rotation") == Rotator{ 0, 777, 0 } && view.yaw == 777 && real(push, u"LocalRotationZeroTimer") == 0.75f;
            look({}, {}, 0.5f);
            const bool waits = turned(push, u"LocalRotation").yaw == 600 && real(push, u"LocalRotationZeroTimer") == 0.25f;
            look({}, {}, 0.25f);
            const bool half_way = Near(turned(push, u"LocalRotation"), { 100, 300, 0 }) && real(push, u"LocalRotationZeroTimer") == 0;
            look({}, {}, 0.6f);
            const bool back_again = turned(push, u"LocalRotation") == Rotator{};
            look({}, { 20000, 20000, 0 }, 1);
            const bool most = turned(push, u"LocalRotation") == Rotator{ 8192, 16384, 0 };
            look({}, { -20000, -20000, 0 }, 1);
            const bool least = turned(push, u"LocalRotation") == Rotator{ -4096, -2048, 0 };
            real(push, u"LocalRotationZeroTimer") = 0, look({}, { 1, 0, 0 }, 1);
            const bool one_way = real(push, u"LocalRotationZeroTimer") == 0.75f;
            real(push, u"LocalRotationZeroTimer") = 0, look({}, { 0, 1, 0 }, 1);
            Expect(pushed && waits && half_way && back_again && most && least && one_way && real(push, u"LocalRotationZeroTimer") == 0.75f, "at something that they push");
            only(track), limits(track), turned(track, u"Rotation").yaw = 5, look({}, { 100, 200, 5 }, 1);
            const bool rides = turned(track, u"LocalRotation") == Rotator{ 200, 600, 0 } && turned(track, u"Rotation").yaw == 5 && view.yaw == 777;
            in(player, u"Pawn") = nullptr, look({}, { -20000, -20000, 0 }, 1);
            Expect(rides && turned(track, u"LocalRotation") == Rotator{ -4096, -2048, 0 } && view.yaw == 5, "on a track"), in(track, u"Camera") = nullptr;
            Expect(fails([&] { look({}, {}, 1); }, "without its camera"), "and that has a camera"), only(push), in(push, u"Camera") = nullptr;
            Expect(fails([&] { look({}, {}, 1); }, "without its camera"), "the other one too"), in(player, u"Pawn") = &body, turned(body, u"Rotation") = {};

            // A level's camera that they turn, with something that turns along
            ScriptObject &tower = make(u"SHGame.SHCameraActor"), &lamp = make(u"SHGame.SHCameraActor"), &floor = make(u"SHGame.SHCameraActor");
            only(simple), more(camera, u"CameraActors").Get<ScriptObject*>(u"CameraActor") = &tower, at(camera, u"CameraActors", 0).Get<bool>(u"bCinematicMode") = true;
            for (ScriptObject* o : { &tower, &lamp, &floor })
                yes(*o, u"bMovable") = true, in(*o, u"PhysicsVolume") = &info;
            in(info, u"PhysicsVolume") = &info, limits(tower), numbers(tower, { { u"VerticalSpeedRate", 2 }, { u"HorizontalSpeedRate", 3 }, { u"ControlledActorAngleUpLimit", 90 }, { u"ControlledActorAngleDownLimit", -45 }, { u"ControlledActorAngleRightLimit", 22.5f },
                                            { u"ControlledActorAngleLeftLimit", -90 }, { u"ControlledActorVerticalSpeedRate", 4 }, { u"ControlledActorHorizontalSpeedRate", 5 }, { u"AudioComponent_FadeInTime", 2 }, { u"AudioComponent_FadeOutTime", 3 } });
            turned(tower, u"Rotation") = { 1000, 1000, 0 }, look({}, { 100, 200, 5 }, 1);
            const bool asleep = turned(tower, u"Rotation") == Rotator{ 1000, 1000, 0 };
            yes(tower, u"bRotationControlledByPlayerCamera") = true, look({}, { 100, 200, 5 }, 1);
            Expect(asleep && turned(tower, u"LocalRotation") == Rotator{ 200, 600, 5 } && turned(tower, u"Rotation") == Rotator{ 1200, 1600, 5 }, "a level's camera turns with the sticks");
            look({}, { 8000, 8000, 0 }, 1);
            const bool above = turned(tower, u"LocalRotation") == Rotator{ 8192, 16384, 5 } && turned(tower, u"Rotation") == Rotator{ 9192, 17384, 5 };
            look({}, { -8000, -8000, -5 }, 1);
            Expect(above && turned(tower, u"LocalRotation") == Rotator{ -4096, -2048, 0 } && turned(tower, u"Rotation") == Rotator{ -3096, -1048, 0 }, "to its limits");
            const auto from = [&](Rotator local, Rotator now) { turned(tower, u"LocalRotation") = local, turned(tower, u"Rotation") = now; };
            in(tower, u"Base") = &floor, turned(floor, u"Rotation") = { 0, 0, 16384 }, from({}, { 0, 0, 16384 }), look({}, { 0, 1000, 0 }, 1); // to the side of a floor that stands on its edge is up or down
            Expect(std::abs(std::abs(turned(tower, u"Rotation").pitch) - 3000) < 8 && std::abs(turned(tower, u"Rotation").yaw) < 8, "on something that is turned itself");
            const Rotator same = turned(tower, u"Rotation");
            yes(tower, u"bHardAttach") = true, from({}, {}), turned(tower, u"RelativeRotation") = { 0, 65536, 0 }, look({}, { 0, 1000, 0 }, 1);
            Expect(turned(tower, u"RelativeRotation") == Rotator{ 0, 3000, 0 } && std::abs(turned(tower, u"Rotation").pitch - same.pitch) < 8, "or fixed to it"), in(tower, u"Base") = nullptr;
            in(tower, u"ControlledActor") = &lamp, from({}, {}), turned(lamp, u"Rotation") = { 0, 100, 0 }, vector(lamp, u"Location") = { 50, 60, 70 }, vector(tower, u"LocalOffsetToControlledActor") = { 10, 20, 30 }, look({}, { 100, 200, 0 }, 1);
            Expect(turned(lamp, u"Rotation") == Rotator{ 400, 1100, 0 } && turned(tower, u"ControlledActorRotation") == Rotator{ 400, 1000, 0 } && vector(tower, u"Location") == Vector{}, "something turns along");
            look({}, { 4000, 4000, 0 }, 1);
            const bool all_the_way = turned(tower, u"ControlledActorRotation") == Rotator{ 16384, 4096, 0 };
            look({}, { -8000, -6000, 0 }, 1);
            Expect(all_the_way && turned(tower, u"ControlledActorRotation") == Rotator{ -8192, -16384, 0 }, "to limits of its own"), yes(tower, u"bAttachCameraToControlledActor") = true;
            real(lamp, u"DrawScale") = 2, vector(lamp, u"DrawScale3D") = { 1, 1, 1 }, turned(tower, u"ControlledActorRotation") = {}, turned(lamp, u"Rotation") = { 0, 16384, 0 }, look({}, {}, 1); // a quarter to the right
            Expect(Near(vector(tower, u"Location"), { 50 - 40, 60 + 20, 70 + 60 }), "and carries the camera"), in(tower, u"ControlledActor") = nullptr;
            const Vector there = vector(tower, u"Location");
            look({}, { 50, 50, 0 }, 1);
            Expect(vector(tower, u"Location") == there, "if there is one"), yes(tower, u"bAttachCameraToControlledActor") = false;

            // What is heard of it
            const auto sound = [&](const char16_t* where) -> ScriptObject& {
                ScriptObject& o = make(u"Engine.AudioComponent");
                in(o, u"SoundCue") = &make(u"Engine.SoundCue"), numbers(o, { { u"PlaybackTime", 5 }, { u"FadeInStopTime", -1 }, { u"FadeOutStopTime", -1 }, { u"FadeInTargetVolume", 1 }, { u"FadeOutTargetVolume", 1 } });
                return *(in(tower, where) = &o);
            };
            ScriptObject &left = sound(u"AudioComponent_TurnLeft"), &right = sound(u"AudioComponent_TurnRight"), &higher = sound(u"AudioComponent_TurnUp"), &lower = sound(u"AudioComponent_TurnDown");
            const auto playing = [&](std::initializer_list<ScriptObject*> which) {
                for (ScriptObject* o : { &left, &right, &higher, &lower })
                    yes(*o, u"bWasPlaying") = std::ranges::find(which, o) != which.end(), numbers(*o, { { u"PlaybackTime", 5 }, { u"FadeInStopTime", -1 }, { u"FadeOutStopTime", -1 } });
            };
            const auto begins = [&](ScriptObject& o) { return real(o, u"FadeInStopTime") >= 0; };
            const auto ends = [&](ScriptObject& o) { return real(o, u"FadeOutStopTime") == 8; };
            playing({ &left, &lower }), from({}, {}), look({}, { 10, 10, 0 }, 1);
            Expect(begins(right) && begins(higher) && ends(left) && ends(lower) && !begins(left) && !ends(right), "to the right and up");
            playing({ &right, &higher }), look({}, { -10, -10, 0 }, 1);
            Expect(begins(left) && begins(lower) && ends(right) && ends(higher) && !begins(right) && !ends(left), "to the left and down");
            playing({ &right, &higher }), look({}, { 10, 10, 0 }, 1);
            Expect(!begins(right) && !begins(higher) && !ends(right) && !ends(left), "what plays goes on"), playing({ &left, &right, &higher, &lower }), look({}, {}, 1);
            Expect(ends(left) && ends(right) && ends(higher) && ends(lower), "it is silent when nothing turns"), playing({}), look({}, {}, 1);
            Expect(!ends(left) && !ends(right) && !ends(higher) && !ends(lower), "and stays so");
        }
        if (g_failures == 0)
            std::printf("all is well\n");
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    return g_failures ? 1 : 0;
}
