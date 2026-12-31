// Orders of event graphs to characters, speech, and the sounds that scripts play, on small packages made here (no game data). The
// comparison with the original is native/parity/script_test.cpp.

#include "ai_orders.h"
#include "level_steps.h"
#include "sequences.h"
#include "small_steps.h"
#include "sounds.h"
#include "speech.h"
#include "test_types.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <deque>
#include <tuple>
#include <utility>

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
    Member Of(const char* name, int32_t kind) { return { name, "StructProperty", 0, kind }; }
    Member Text(const char* name) { return { name, "StrProperty" }; }
    Member Given(Member v) { return v.flags |= kParameter, v; }
    Member Result(Member v) { return v.flags |= kParameter | kResult, v; }

    void SetFadesFor(ScriptMachine& m, ScriptObject& sound, std::u16string which, float start, float stop, float volume)
    {
        Field<float>(m, sound, (which + u"StartTime").c_str()) = start, Field<float>(m, sound, (which + u"StopTime").c_str()) = stop, Field<float>(m, sound, (which + u"TargetVolume").c_str()) = volume;
    }

    struct Functions
    {
        Builder& build;
        int32_t owner;
        std::vector<std::pair<const char*, int32_t>> all;
        // An event of the scripts, which passes one of its parameters on
        void Tell(const char* name, std::vector<Member> parameters, size_t which, int32_t to)
        {
            all.push_back({ name, build.Add(owner, name, 0, kDefined, std::move(parameters), [&](Code& c, const std::vector<Member>& v) { c.Variable(Op::FinalFunction, to).Variable(Op::LocalVariable, v[which].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); }).object });
        }
        void Add(const char* name, std::vector<Member> parameters) { all.push_back({ name, build.Add(owner, name, 0, kDefined | kNative, std::move(parameters), nullptr).object }); }
    };

    // Only the variables that the functions here look at
    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") });
        std::vector<Member> outer{ One("Outer", root), Named("Name"), One("ObjectArchetype", root), Of("ObjectFlags", t.Structure("QWord", { Whole("A"), Whole("B") })) };
        Functions notes{ build, root, {} };
        notes.Add("Heard", { Given(Of("Place", place)) }), notes.Add("Asked", { Given(One("Sound", root)) });
        const int32_t heard = notes.all[0].second, asked = notes.all[1].second;
        m.PutName(m.Data(build.AddClass("Object", 0, outer, notes.all, 0, "None", root).defaults), "None");
        const int32_t turns = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") }), number = t.Structure("Double", { Whole("A"), Whole("B") });
        const auto add = [&](const char* name, int32_t parent, std::vector<Member> variables, const std::function<void(Functions&)>& functions) {
            const int32_t object = m.Add("Class", name, 0);
            Functions f{ build, object, {} };
            functions(f);
            m.PutName(m.Data(build.AddClass(name, parent, variables, f.all, 0, "None", object).defaults), "None");
            return object;
        };
        const int32_t actor = add("Actor", root, { Of("Location", place), Of("DrawScale3D", place), Of("PrePivot", place), Of("Rotation", turns), Real("DrawScale"), Flag("bDeleteMe"), Flag("bStatic"), One("Owner", root), t.Things("Components"), t.Things("AllComponents") }, [&](Functions& f) {
            f.Add("CreateAudioComponent", { Given(One("Cue", root)), Given(Flag("bPlay")), Given(Flag("bStops")), Given(Flag("bUseLocation")), Given(Of("SourceLocation", place)), Given(Flag("bAttachToOwner")), Result(One("ReturnValue", root)) });
            f.Add("PlaySound", { Given(One("Cue", root)), Given(Flag("bNotReplicated")), Given(Flag("bNoRepToOwner")), Given(Flag("bStops")), Given(Of("SoundLocation", place)), Given(Flag("bNoRepToRelevant")) });
            f.Tell("ModifyHearSoundComponent", { Given(One("Sound", root)) }, 0, asked);
        });
        const int32_t track = t.Structure("MusicTrackStruct", { One("TheSoundCue", root), Flag("bAutoPlay"), Flag("bPersistentAcrossLevels"), Real("FadeInTime"), Real("FadeInVolumeLevel"), Real("FadeOutTime"), Real("FadeOutVolumeLevel") });
        t.Class("WorldInfo", actor, { Of("CurrentMusicTrack", track), Of("ReplicatedMusicTrack", track), One("MusicComp", root), Flag("bNetDirty"), Byte("NetMode"), t.Things("PortalVolumes"), One("ControllerList", root) });
        t.Class("Pawn", actor, { One("Controller", root) });
        const int32_t controller = t.Class("Controller", actor, { One("Pawn", root), One("NextController", root), Flag("bIsPlayer") });
        add("PlayerController", controller, { One("ViewTarget", root), Flag("bCheckSoundOcclusion"), Flag("bCinematicMode"), t.Things("HearSoundPoolComponents"), t.Things("HearSoundActiveComponents"), Whole("MaxConcurrentHearSounds") }, [&](Functions& f) {
            f.Add("GetPooledAudioComponent", { Given(One("Cue", root)), Given(One("Source", root)), Given(Flag("bStops")), Given(Flag("bUseLocation")), Given(Of("SourceLocation", place)), Result(One("ReturnValue", root)) });
            f.Tell("ClientHearSound", { Given(One("Cue", root)), Given(One("Source", root)), Given(Of("SourceLocation", place)), Given(Flag("bStops")), Given(Flag("bIsOccluded")) }, 2, heard);
        });
        add("AudioDevice", root, { { "SoundModeSlots", "ObjectProperty", 0, root, 0, 10 }, One("CurrentMode", root), Named("BaseSoundModeName"), Flag("bIsOtherWorld"), Flag("bTimeDependentSoundModeAdjuster"), Of("SoundModeStartTime", number),
            Of("SoundModeFadeInStartTime", number), Of("SoundModeFadeInEndTime", number), Of("SoundModeEndTime", number) }, [&](Functions& f) {
            for (const char* n : { "SetSoundMode", "ClearSoundMode" })
                f.Add(n, { Given(Named("Mode")), Result(Flag("ReturnValue")) });
            f.Add("SetIsOtherWorld", { Given(Flag("bThere")), Result(Flag("ReturnValue")) }), f.Add("UpdateSoundModeSlots", { Result(Flag("ReturnValue")) });
            f.Add("FindSoundClass", { Given(Named("Class")), Result(One("ReturnValue", root)) });
        });
        const int32_t tones = t.Structure("AudioEQEffect", { Real("HFFrequency"), Real("HFGain"), Real("MFCutoffFrequency"), Real("MFBandwidth"), Real("MFGain"), Real("LFFrequency"), Real("LFGain") });
        const int32_t change = t.Structure("SoundClassAdjuster", { Named("SoundClass"), Real("VolumeAdjuster"), Real("PitchAdjuster"), Flag("bApplyToChildren"), Real("VoiceCenterChannelVolumeAdjuster"), t.Things("SpecialEffects") });
        t.Class("SoundMode", root, { Flag("bApplyEQ"), Of("EQSettings", tones), t.List("SoundClassEffects", "StructProperty", change), Real("InitialDelay"), Real("FadeInTime"), Real("Duration"), Real("FadeOutTime"), Byte("SoundModeSlot") });
        const int32_t played = t.Structure("SoundClassProperties", { Real("Volume"), Real("Pitch"), Real("StereoBleed"), Real("LFEBleed"), Real("VoiceCenterChannelVolume"), Real("VoiceRadioVolume"), Flag("bApplyEffects"), Flag("bAlwaysPlay"),
            Flag("bIsUISound"), Flag("bIsMusic"), Flag("bReverb"), Flag("bApplyAmbientZone") });
        t.Class("SoundClass", root, { Of("Properties", played), t.List("ChildClassNames", "NameProperty"), Flag("bIsChild") });
        t.Class("SoundModeSpecialEffect", root, { Flag("bIsTimeDependant"), Real("PitchAdd"), Real("LoopTime") });
        const int32_t node = t.Class("SoundNode", root, { t.Things("ChildNodes") });
        t.Class("SoundNodeWave", node, { Real("Duration") }), t.Class("SoundNodeLooping", node, {}), t.Class("SoundNodeMixer", node, {}), t.Class("SoundNodeAttenuation", node, { Real("RadiusMax") });
        t.Class("SoundNodeAmbient", node, { Real("RadiusMax"), t.List("SoundSlots", "StructProperty", t.Structure("AmbientSoundSlot", { One("Wave", root) })) });
        t.Class("SoundNodeDistanceCrossFade", node, { t.List("CrossFadeInput", "StructProperty", t.Structure("DistanceDatum", { Real("FadeInDistanceEnd"), Real("FadeOutDistanceEnd") })) });
        for (const char* n : { "SoundNodeConcatenator", "SoundNodeMature", "SoundNodeRandom" })
            t.Class(n, node, {});
        add("Engine", root, { t.Things("GamePlayers"), Flag("bUseSound"), Flag("bOnScreenKismetWarnings") }, [&](Functions& f) { f.Add("GetAudioDevice", { Result(One("ReturnValue", root)) }); });
        t.Class("LocalPlayer", root, { One("Actor", root), Whole("ControllerId") });
        t.Class("SoundCue", root, { Named("SoundClass"), One("FirstNode", root), Real("MaxAudibleDistance"), Real("Duration"), Whole("MaxConcurrentPlayCount"), Whole("CurrentPlayCount") });
        const int32_t plane = t.Structure("Plane", { Real("X"), Real("Y"), Real("Z"), Real("W") }), setting = t.Structure("AudioComponentParam", { Named("ParamName"), Real("FloatParam"), One("WaveParam", root) });
        (void)plane;
        const int32_t component = t.Class("ActorComponent", root, { One("Owner", root), { "Scene", "IntProperty", 0x1000 }, Flag("bAttached"), Flag("bNeedsReattach"), Flag("bNeedsUpdateTransform"), Byte("TickGroup") });
        std::vector<Member> own{ One("SoundCue", root), One("CueFirstNode", root), One("LastOwner", root), One("CurrentNotifyBufferFinishedHook", root), t.List("InstanceParameters", "StructProperty", setting), t.Things("WaveInstances"), t.Things("SoundNodeData"),
            Of("Location", place), Of("ComponentLocation", place), Of("LastUpdateTime", number), { "__OnAudioFinished__Delegate", "DelegateProperty" } };
        for (const char* n : { "bUseOwnerLocation", "bAutoPlay", "bAutoDestroy", "bStopWhenOwnerDestroyed", "bWasOccluded", "bWasPlaying", "bFinished", "bIsUISound", "bAllowSpatialization", "bShouldRemainActiveIfDropped", "bIsMusic", "bIgnoreForFlushing" })
            own.push_back(Flag(n));
        for (const char* n : { "PlaybackTime", "FadeInStartTime", "FadeInStopTime", "FadeInTargetVolume", "FadeOutStartTime", "FadeOutStopTime", "FadeOutTargetVolume", "AdjustVolumeStartTime", "AdjustVolumeStopTime", "AdjustVolumeTargetVolume", "CurrAdjustVolumeTargetVolume",
                               "SourceInteriorVolume", "SourceInteriorLPF", "CurrentInteriorVolume", "CurrentInteriorLPF", "OcclusionCheckInterval", "LastOcclusionCheckTime" })
            own.push_back(Real(n));
        add("AudioComponent", component, own, [&](Functions& f) {
            for (const char* n : { "Play", "Stop", "ResetToDefaults" })
                f.Add(n, {});
            for (const char* n : { "FadeIn", "FadeOut", "AdjustVolume" })
                f.Add(n, { Given(Real("Seconds")), Given(Real("Volume")) });
            f.Add("IsPlaying", { Result(Flag("ReturnValue")) });
            f.Add("SetFloatParameter", { Given(Named("Parameter")), Given(Real("Value")) }), f.Add("SetWaveParameter", { Given(Named("Parameter")), Given(One("Value", root)) });
        });
        const int32_t link = t.Structure("SeqVarLink", { t.Things("LinkedVariables"), Text("LinkDesc"), Named("PropertyName"), Flag("bModifiesLinkedObject") });
        const int32_t input = t.Structure("SeqOpInputLink", { Text("LinkDesc"), Flag("bHasImpulse"), Flag("bDisabled") }), output = t.Structure("SeqOpOutputLink", { Text("LinkDesc"), Flag("bHasImpulse"), Flag("bDisabled") });
        t.Class("SequenceOp", root, { t.List("InputLinks", "StructProperty", input), t.List("OutputLinks", "StructProperty", output), t.List("VariableLinks", "StructProperty", link), t.Things("Targets"), Flag("bCallHandler"), Named("HandlerName"), Whole("PlayerIndex"), Byte("GamepadID"), Flag("bOutputObjCommentToScreen") });
        t.Class("SeqAct_PlayMusicTrack", root, { Of("MusicTrack", track) });
        return m.Finish();
    }

    std::vector<uint8_t> Minds()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        const int32_t base = t.Class("AIBase", anything, { Whole("m_ReferencersNumber"), Flag("m_ReferenceCountingEnabled") });
        const int32_t held = t.Structure("TAICommand", { One("m_AICommand", anything), Byte("m_Status"), Flag("m_ReferenceCountingEnabled") }), one = t.Structure("SCommandAndFlags", { Of("m_Command", held), Flag("m_Master") });
        const int32_t command = t.Class("AICommand", base, { Real("m_MaxTime") });
        t.Class("AICommandParallel", command, { t.List("m_InputCommands", "StructProperty", one), Byte("m_ParallelType") });
        t.Class("AIBehaviourEmpty", t.Class("AIBaseLivingObject", base, { Byte("m_Status") }), { Real("m_Time") });
        t.Class("AIServiceLayerSimple", base, { t.List("m_ServiceNameBackup", "NameProperty"), t.Things("m_ServiceBackup") });
        const int32_t controller = m.Add("Class", "AIControllerBase", 0);
        Functions f{ build, controller, {} };
        f.Add("Saw", { Given(One("Seen", anything)) });
        f.Tell("SeePlayer", { Given(One("Seen", anything)) }, 0, f.all[0].second);
        std::vector<Member> none;
        m.PutName(m.Data(build.AddClass("AIControllerBase", m.Import("Engine", "Controller"), none, f.all, 0, "None", controller).defaults), "None");
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor");
        Types t{ m, build, anything };
        const int32_t controls = t.Class("SHCommonAIControllerInterface", anything, {}), does = t.Class("SHInteractionInterface", anything, {});
        t.Class("SHPawnShadowBase", t.Class("SHPawn", m.Import("Engine", "Pawn"), { Real("ReadSpeed") }), { One("m_PawnHeart", anything) }), t.Class("SHAIServiceRequestInput", anything, { Named("m_ServiceID"), Byte("m_Status") });
        std::vector<Member> of_player{ One("m_BrainWrapper", anything) }, none;
        const int32_t steered = m.Add("Class", "SHPlayerController", 0);
        Functions asks{ build, steered, {} };
        asks.Add("AddRequest", { Given(One("Request", anything)) });
        const Builder::Class player = build.AddClass("SHPlayerController", m.Import("Engine", "PlayerController"), of_player, asks.all, 0, "None", steered, { controls });
        m.PutName(m.Data(player.defaults), "None");
        m.PutName(m.Data(build.AddClass("Bench", actor, none, {}, 0, "None", 0, { does }).defaults), "None");
        const int32_t line = t.Structure("LocalizedChunk", { Named("Token"), Text("Text"), One("Sound", anything), One("SoundCue", anything) });
        t.Class("SoundModeSpecialEffect_OtherWorld", m.Import("Engine", "SoundModeSpecialEffect"), {});
        t.Class("LocalizationTable", anything, { t.List("Chunks", "StructProperty", line) });
        t.Class("LocalizedPackageInfo", anything, { One("mLocalizationTable", anything) });
        t.Class("SeqAct_LinkPawnHealthToAnotherPawn", m.Import("Engine", "SequenceOp"), { One("m_Slave", anything), One("m_Master", anything) });
        t.Class("SeqAct_PlaySpeech", m.Import("Engine", "SequenceOp"), { Text("Id"), Flag("IsGenericSpeech"), Flag("ForceInCM"), Flag("CountSubtitleLength"), Real("PlayTimer"), Real("SpeechEndTime"), Real("VODuckingStartTime"), Real("VODuckingEndTime") });
        return m.Finish();
    }

    std::vector<uint8_t> GameMinds()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), base = m.Import("OurGameAI", "AIBase"), command = m.Import("OurGameAI", "AICommand"), step = m.Import("Engine", "SequenceOp");
        Types t{ m, build, anything };
        std::vector<Member> of_mind{ One("m_BrainWrapper", anything) };
        m.PutName(m.Data(build.AddClass("SHAIController", m.Import("OurGameAI", "AIControllerBase"), of_mind, {}, 0, "None", 0, { m.Import("SHGame", "SHCommonAIControllerInterface") }).defaults), "None");
        t.Class("SHAIManager", anything, { One("m_Services", anything), Flag("m_MainAIObjectConstructor"), t.Things("m_PooledObjects"), t.Things("m_ObjectPool"), t.Things("m_ObjectAgents") });
        t.Class("AIBrainWrapper", base, { One("m_Services", anything) });
        const int32_t service = t.Class("Service", base, {});
        t.Class("AIServiceScriptControl", service, { t.Things("m_NewRequests") });
        t.Class("SHAIServiceMemoryBase", service, { t.Things("m_NewRequests") }), t.Class("SHAIServiceState", service, { t.Things("m_NewRequests"), One("m_ScriptedInputNew", anything) });
        t.Class("SHAIServiceInput", service, { t.Things("m_InputRequests"), t.Things("m_OtherRequests") });
        for (const auto& [name, list] : { std::pair{ "SHAIServiceExternalCommunication", "m_NewRequests" }, std::pair{ "SHAIServiceCollectLocalInformation", "m_Requests" }, std::pair{ "SHAIGlobalServiceNavigation", "m_Requests" }, std::pair{ "SHAIServiceNavigation", "m_NewRequests" } })
            t.Class(name, service, { t.Things(list) });
        const int32_t agent = t.Class("AIAgentActor", base, { One("m_WrappedObject", anything) });
        t.Class("AIAgentPawn", agent, { Byte("m_AgentPawnType") });
        t.Class("UtilArrayOfAgents", base, { t.Things("m_Array") });
        t.Class("SHAIHolderFloat", base, { Real("m_Value") });
        const int32_t held = t.Structure("Held", { One("m_AICommand", anything), Byte("m_Status"), Flag("m_ReferenceCountingEnabled") });
        const int32_t request = t.Class("AIServiceRequest", base, { Named("m_ServiceID"), Byte("m_Status") });
        t.Class("SHAIServiceRequestMemoryInsert", request, { Named("m_IndexToInsert"), One("m_ObjectToInsert", anything) });
        for (const char* name : { "SHAIServiceRequestExternal", "SHAIServiceRequestInformation", "AIRequestPath" })
            t.Class(name, request, {});
        const int32_t control = t.Class("AIServiceRequestScriptControl", request, {});
        t.Class("SHAIServiceRequestScriptedInput", request, {}), t.Class("SHAIServiceRequestScriptedInputBlend", request, {});
        t.Class("AIServiceRequestScriptControlCommand", control, { Of("m_ScriptCommand", held), Byte("m_CommandPriority") });
        const int32_t set = t.Class("AIServiceRequestScriptControlSet", control, { One("m_AffectedPawn", anything) });
        t.Class("AIServiceRequestScriptControlSetAI", set, { Flag("m_Value") });
        t.Class("AIServiceRequestScriptControlSetEnemy", set, { One("m_Enemy", anything) }), t.Class("AIServiceRequestScriptControlSetFriend", set, { One("m_Friend", anything) }), t.Class("AIServiceRequestScriptControlSetLeader", set, { One("m_Leader", anything) });
        t.Class("AIServiceRequestScriptControlSetHearRange", set, { Real("m_Range") }), t.Class("AIServiceRequestScriptControlSetSightRange", set, { Real("m_Range") });
        t.Class("SHAICommandRequest", command, { One("m_ServiceRequest", anything), Byte("m_TargetType") });
        t.Class("SHAICommandSpeech", command, { Named("m_ID"), Whole("m_Priority"), Flag("m_Generic") });

        const int32_t order = t.Class("ScriptControl_Base", step, { Byte("m_Status"), Byte("m_Behaviour"), t.Things("m_Requests") });
        std::deque<std::string> names;
        const auto kind = [&](const char* name, std::vector<Member> more) { t.Class(names.emplace_back(std::string("ScriptControl_") + name).c_str(), order, std::move(more)); };
        kind("TurnAIOff", {}), kind("TurnAIOn", {}), kind("LookAway", {});
        kind("SetEnemy", { One("m_Enemy", anything), Flag("m_VisibleImmediatelly") }), kind("SetFriend", { One("m_Friend", anything) }), kind("SetLeader", { One("m_Leader", anything) });
        kind("SetHearRange", { Real("m_Range") }), kind("SetSightRange", { Real("m_Range") }), kind("SetMaximalSpeed", { Real("m_Range") });
        kind("SetPatrolPoints", { t.Things("m_Points") }), kind("SetLeavePoints", { t.Things("m_Points") }), kind("SetPoints", { t.Things("m_Points"), Byte("m_PointsFunction") });
        kind("SetState", { Named("m_MemTag"), Byte("m_MemOperation") }), kind("Reset", { Flag("m_ResetKnowledgeAboutAllPawns") });
        std::vector<Member> human;
        for (const char* n : { "m_FireAttacks", "m_BarehandAttacks", "m_ThrowAttacks", "m_MeleeAttacks", "m_AlwaysRun", "m_StaminaUnlimited", "m_AlwaysWalk", "m_Strafe", "m_DrainingProhibited", "m_Block", "m_DropProhibited", "m_JournalProhibited", "m_InventoryProhibited" })
            human.push_back(Byte(n));
        kind("SetHumanAbilities", human);
        kind("SetMinerAbilities", { Byte("m_CeilingProhibited"), Byte("m_FloorProhibited"), Byte("m_BatsSpawningProhibited"), Byte("m_FrequentJumperProhibited") }), kind("SetGeneralAbilities", { Byte("m_TemporaryFallProhibited") });
        return m.Finish();
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameAI", Minds() }, std::pair{ u"SHGame", Game() }, std::pair{ u"SHGameAI", GameMinds() } })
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
        RegisterEngineFunctions(machine, state);
        std::vector<ScriptObject*> seen, asked, heard_by;
        Vector heard_at;
        machine.Register(u"OurGameAI.AIControllerBase.Saw", [&](NativeCall& call) { seen.push_back(call.Get<ScriptObject*>(0)); });
        machine.Register(u"Engine.Object.Asked", [&](NativeCall& call) { asked.push_back(call.Get<ScriptObject*>(0)); });
        machine.Register(u"Engine.Object.Heard", [&](NativeCall& call) { heard_by.push_back(call.self), heard_at = call.Get<Vector>(0); });

        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto text = [&](ScriptObject& o, const char16_t* n) -> std::u16string& { return Field<std::u16string>(machine, o, n); };
        const auto named = [&](ScriptObject& o, const char16_t* n) { return world.Names().Text(Field<ScriptName>(machine, o, n)); };
        const auto cls = [&](ScriptObject* o) { return o ? program.Path(o->type->id) : u""; };
        int made = 0;
        const auto make = [&](const std::u16string& kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto one_more = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& a = list(o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            return InList(machine, o, n, a, a.count - 1);
        };
        const auto refused = [](const auto& what) {
            try
            {
                what();
            }
            catch (const std::exception&) // NotWritten or ScriptError
            {
                return true;
            }
            return false;
        };
        const auto step = [&](const std::u16string& kind, std::initializer_list<const char16_t*> outputs) -> ScriptObject& {
            ScriptObject& op = make(kind);
            one_more(op, u"InputLinks"), one_more(op, u"InputLinks");
            Steps::Input(machine, op, 0).Get<bool>(u"bHasImpulse") = true;
            for (const char16_t* name : outputs)
                one_more(op, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = name;
            return op;
        };
        const auto fired = [&](ScriptObject& op, int32_t i) {
            bool& it = Steps::Output(machine, op, i).Get<bool>(u"bHasImpulse");
            return std::exchange(it, false);
        };

        // The world: a player and a monster with minds, a monster without, a table and a bench.
        ScriptObject &info = make(u"Engine.WorldInfo"), &engine = make(u"Engine.Engine"), &local = make(u"Engine.LocalPlayer");
        state.levels.push_back({}), state.levels[0].actors.push_back(&info), state.engine = &engine, state.transient = &make(u"Engine.Object"), state.scene = 5;
        yes(engine, u"bUseSound") = true;
        const auto person = [&](const char16_t* controls) -> std::pair<ScriptObject*, ScriptObject*> {
            ScriptObject &pawn = make(u"SHGame.SHPawn"), &controller = make(controls);
            in(pawn, u"Controller") = &controller, in(controller, u"Pawn") = &pawn;
            return { &pawn, &controller };
        };
        const auto [hero, player] = person(u"SHGame.SHPlayerController");
        const auto [monster, mind] = person(u"SHGameAI.SHAIController");
        const auto [dummy, empty] = person(u"SHGameAI.SHAIController");
        yes(*player, u"bIsPlayer") = true, in(local, u"Actor") = player, Steps::Append(machine, engine, u"GamePlayers", &local);
        ScriptObject &service = make(u"SHGameAI.AIServiceScriptControl"), &other_service = make(u"SHGameAI.Service"), &services = make(u"OurGameAI.AIServiceLayerSimple"), &brain = make(u"SHGameAI.AIBrainWrapper");
        in(brain, u"m_Services") = &services;
        const auto offer = [&](const char16_t* name, ScriptObject& what) {
            ScriptArray& names = list(services, u"m_ServiceNameBackup");
            InsertInArray(ElementOf(machine, services, u"m_ServiceNameBackup"), names, names.count, 1);
            reinterpret_cast<ScriptName*>(names.data)[names.count - 1] = machine.NameFrom(name);
            Steps::Append(machine, services, u"m_ServiceBackup", &what);
        };
        offer(u"Other", other_service), offer(u"None", service);
        in(*player, u"m_BrainWrapper") = in(*mind, u"m_BrainWrapper") = &brain;
        const auto has_one = [&](ScriptObject& o, const char16_t* name, ScriptObject* what) { return list(o, name).count == 1 && Steps::At(list(o, name), 0) == what; };
        const auto received = [&]() -> ScriptObject* { ScriptArray& a = list(service, u"m_NewRequests"); return a.count ? Steps::At(a, a.count - 1) : nullptr; };

        ScriptObject& manager = make(u"SHGameAI.SHAIManager");
        Expect(refused([&] { AgentOf(machine, state, hero); }), "no agents without a manager");
        state.thoughts = &manager;
        const auto knows = [&](const char16_t* kind, ScriptObject* what) -> ScriptObject* {
            ScriptObject& agent = make(kind);
            in(agent, u"m_WrappedObject") = what;
            Steps::Append(machine, manager, u"m_ObjectAgents", &agent);
            return &agent;
        };
        ScriptObject &table = make(u"Engine.Actor"), &bench = make(u"SHGame.Bench");
        ScriptObject *of_table = knows(u"SHGameAI.AIAgentActor", &table), *of_monster = knows(u"SHGameAI.AIAgentPawn", monster), *of_player = knows(u"SHGameAI.AIAgentPawn", nullptr);
        byte(*of_player, u"m_AgentPawnType") = 1;
        Expect(AgentOf(machine, state, monster) == of_monster && Steps::At(list(manager, u"m_ObjectAgents"), 0) == of_monster, "an agent comes one place further to the front when it is asked for");
        Expect(AgentOf(machine, state, monster) == of_monster && Steps::At(list(manager, u"m_ObjectAgents"), 0) == of_monster && AgentOf(machine, state, &table) == of_table, "the first stays the first");
        Expect(AgentOf(machine, state, hero) == of_player && !AgentOf(machine, state, nullptr) && refused([&] { AgentOf(machine, state, dummy); }), "the player's is for whoever the player is; a new one is not written");
        in(*of_player, u"m_WrappedObject") = dummy;
        Expect(refused([&] { AgentOf(machine, state, dummy); }), "and not for who they were");

        // Orders
        const auto order = [&](const char16_t* kind) -> ScriptObject& { return step(std::u16string(u"SHGameAI.ScriptControl_") + kind, { u"Failed", u"Completed" }); };
        const auto give = [&](ScriptObject& op, ScriptObject* to) {
            Steps::Append(machine, op, u"Targets", to);
            StartOrders(machine, state, op);
            ScriptArray& requests = list(op, u"m_Requests");
            return requests.count ? Steps::At(requests, requests.count - 1) : nullptr;
        };
        {
            ScriptObject& op = order(u"TurnAIOff");
            Steps::Input(machine, op, 0).Get<bool>(u"bHasImpulse") = false;
            Expect(!give(op, monster) && byte(op, u"m_Status") == 0, "no order without an impulse");
            Steps::Input(machine, op, 0).Get<bool>(u"bHasImpulse") = true;
            StartOrders(machine, state, op);
            ScriptObject* off = received();
            Expect(off && cls(off) == u"SHGameAI.AIServiceRequestScriptControlSetAI" && !yes(*off, u"m_Value") && Steps::At(list(op, u"m_Requests"), 0) == off && byte(op, u"m_Status") == 1, "a monster stops thinking");
            Expect(!FollowOrders(machine, op), "the step waits");
            byte(*off, u"m_Status") = 1;
            Expect(FollowOrders(machine, op) && byte(op, u"m_Status") == 2 && list(op, u"m_Requests").count == 0, "until it is done");
            EndOrders(machine, op);
            Expect(!fired(op, 0) && fired(op, 1) && byte(op, u"m_Status") == 0, "and says so");
        }
        {
            ScriptObject& op = order(u"TurnAIOn");
            ScriptObject* on = give(op, mind);
            Expect(on == received() && yes(*on, u"m_Value"), "a controller stands for its person");
            Steps::Input(machine, op, 1).Get<bool>(u"bHasImpulse") = true;
            Expect(FollowOrders(machine, op) && byte(*on, u"m_Status") == 2 && byte(op, u"m_Status") == 3, "an order that is called off has failed");
            EndOrders(machine, op);
            Expect(fired(op, 0) && !fired(op, 1), "and the step says so");
            byte(op, u"m_Status") = 3, byte(op, u"m_Behaviour") = 1;
            EndOrders(machine, op);
            Expect(!fired(op, 0) && fired(op, 1), "unless nobody cares");
        }
        {
            ScriptObject& op = order(u"TurnAIOn");
            ScriptObject* nobody = give(op, &table);
            Expect(cls(nobody) == u"SHGameAI.AIServiceRequestScriptControlCommand" && byte(*nobody, u"m_Status") == 2, "a table takes no orders");
            ScriptObject& to_dummy = order(u"TurnAIOn");
            Expect(byte(*give(to_dummy, dummy), u"m_Status") == 2, "nor does a person without a mind");
            ScriptObject& alone = order(u"TurnAIOn");
            StartOrders(machine, state, alone);
            Expect(byte(alone, u"m_Status") == 2 && FollowOrders(machine, alone), "an order to nobody is done at once");
            Expect(refused([&] { give(order(u"LookAway"), monster); }), "other orders are not written, and say so");
        }
        {
            ScriptObject& op = order(u"SetEnemy");
            in(op, u"m_Enemy") = player, yes(op, u"m_VisibleImmediatelly") = true;
            ScriptObject* it = give(op, monster);
            Expect(it == received() && in(*it, u"m_Enemy") == of_player && seen == std::vector{ hero }, "an enemy that the monster sees at once");
            ScriptObject& none = order(u"SetEnemy");
            Expect(cls(give(none, monster)) == u"SHGameAI.AIServiceRequestScriptControlCommand", "no enemy, no order");
            ScriptObject &with = order(u"SetFriend"), &after = order(u"SetLeader"), &lonely = order(u"SetLeader");
            in(with, u"m_Friend") = monster, in(after, u"m_Leader") = hero;
            ScriptObject *a = give(with, hero), *b = give(after, monster);
            Expect(cls(a) == u"SHGameAI.AIServiceRequestScriptControlSetFriend" && in(*a, u"m_Friend") == of_monster && in(*b, u"m_Leader") == of_player && byte(*give(lonely, monster), u"m_Status") == 2, "friends and leaders");
        }
        {
            ScriptObject &op = make(u"SHGame.SeqAct_LinkPawnHealthToAnotherPawn"), &shadow = make(u"SHGame.SHPawnShadowBase");
            in(op, u"m_Slave") = &shadow, in(op, u"m_Master") = monster, in(shadow, u"m_PawnHeart") = hero;
            const auto link = [&] { return Steps::UpdateStep(machine, state, op, 0x82C01E28, 0.1f); };
            const int32_t had = list(service, u"m_NewRequests").count;
            Expect(link() && in(shadow, u"m_PawnHeart") == monster && list(service, u"m_NewRequests").count == had, "a shadow without a mind lives as long as somebody else");
            in(shadow, u"Controller") = mind, in(op, u"m_Master") = player;
            Expect(link() && in(shadow, u"m_PawnHeart") == hero && list(service, u"m_NewRequests").count == had + 1 && cls(received()) == u"SHGameAI.AIServiceRequestScriptControlSetFriend" && in(*received(), u"m_Friend") == of_player && !in(*received(), u"m_AffectedPawn"), "one with a mind is their friend");
            in(op, u"m_Slave") = monster, in(op, u"m_Master") = nullptr;
            Expect(link() && in(shadow, u"m_PawnHeart") == hero, "only a shadow");
            in(op, u"m_Slave") = &shadow;
            Expect(link() && !in(shadow, u"m_PawnHeart") && list(service, u"m_NewRequests").count == had + 1, "a life of its own again");

            ScriptObject* request = received(); // a script asks the player's mind for something
            const ScriptFunction& ask = *machine.FindFunction(*player, machine.NameFrom(u"AddRequest"));
            machine.Call(*player, ask, reinterpret_cast<std::byte*>(&request), nullptr);
            Expect(list(service, u"m_NewRequests").count == had + 2 && received() == request, "a request of a script");
            request = nullptr;
            Expect(refused([&] { machine.Call(*player, ask, reinterpret_cast<std::byte*>(&request), nullptr); }), "no request");
        }
        {
            ScriptObject &hears = order(u"SetHearRange"), &sees = order(u"SetSightRange"), &runs = order(u"SetMaximalSpeed");
            real(hears, u"m_Range") = 10, real(sees, u"m_Range") = 20, real(runs, u"m_Range") = 0.5f;
            ScriptObject *a = give(hears, monster), *b = give(sees, monster);
            Expect(cls(a) == u"SHGameAI.AIServiceRequestScriptControlSetHearRange" && real(*a, u"m_Range") == 10 && cls(b) == u"SHGameAI.AIServiceRequestScriptControlSetSightRange" && real(*b, u"m_Range") == 20, "how far it hears and sees");
            Expect(byte(*give(order(u"SetMaximalSpeed"), monster), u"m_Status") == 2, "nobody answers for what a mind does not have");
            offer(u"Memory", other_service);
            Expect(byte(*give(runs, monster), u"m_Status") == 2, "nor does a service that takes no requests");
            const ScriptArray& all = list(runs, u"m_Requests");
            ScriptObject& speed = *Steps::At(all, 0);
            Expect(named(speed, u"m_IndexToInsert") == u"AI_MaximalRelativeSpeed" && real(*in(speed, u"m_ObjectToInsert"), u"m_Value") == 0.5f, "and how fast it is");
            ScriptArray& offered = list(services, u"m_ServiceBackup");
            const auto serves = [&](const char16_t* kind) -> ScriptObject& {
                ScriptObject& one = make(kind);
                reinterpret_cast<ScriptObject**>(offered.data)[offered.count - 1] = &one;
                return one;
            };
            for (const auto& [kind, good, where] : { std::tuple{ u"SHAIServiceExternalCommunication", u"SHAIServiceRequestExternal", u"m_NewRequests" }, std::tuple{ u"SHAIServiceCollectLocalInformation", u"SHAIServiceRequestInformation", u"m_Requests" },
                     std::tuple{ u"SHAIGlobalServiceNavigation", u"AIRequestPath", u"m_Requests" }, std::tuple{ u"SHAIServiceNavigation", u"SHAIServiceRequestMemoryInsert", u"m_NewRequests" } })
            {
                ScriptObject &takes = serves((std::u16string(u"SHGameAI.") + kind).c_str()), &right = make((std::u16string(u"SHGameAI.") + good).c_str()), &odd = make(u"SHGameAI.AIServiceRequest");
                Field<ScriptName>(machine, right, u"m_ServiceID") = Field<ScriptName>(machine, odd, u"m_ServiceID") = machine.NameFrom(u"Memory");
                GiveOrder(machine, *monster, right), GiveOrder(machine, *monster, right), GiveOrder(machine, *monster, odd);
                const bool any = kind == std::u16string(u"SHAIServiceNavigation");
                Expect(list(takes, where).count == (any ? 3 : 2) && Steps::At(list(takes, where), 1) == &right && byte(right, u"m_Status") == 0 && byte(odd, u"m_Status") == (any ? 0 : 2), "other services take what is meant for them");
            }
            ScriptObject &memory = serves(u"SHGameAI.SHAIServiceMemoryBase"), *noted = give(order(u"SetMaximalSpeed"), monster);
            GiveOrder(machine, *monster, *noted);
            Expect(list(memory, u"m_NewRequests").count == 2 && Steps::At(list(memory, u"m_NewRequests"), 1) == noted && byte(*noted, u"m_Status") == 0, "what is to be remembered goes to the memory, as often as it is given");
            Expect(refused([&] { RememberForAll(machine, state, u"AI_WeatherLevel", 3); }), "a manager without services");
            in(manager, u"m_Services") = &services, RememberForAll(machine, state, u"AI_WeatherLevel", 3);
            const ScriptArray& known = list(memory, u"m_NewRequests");
            Expect(known.count == 3 && named(*Steps::At(known, 2), u"m_IndexToInsert") == u"AI_WeatherLevel" && real(*in(*Steps::At(known, 2), u"m_ObjectToInsert"), u"m_Value") == 3, "what all characters are to know goes to the memory that they share");
            state.thoughts = nullptr, RememberForAll(machine, state, u"AI_WeatherLevel", 4), state.thoughts = &manager;
            Expect(known.count == 3, "without a manager nobody knows it");
            ScriptObject &mood = serves(u"SHGameAI.SHAIServiceState"), *felt = give(order(u"SetMaximalSpeed"), monster);
            Expect(list(mood, u"m_NewRequests").count == 1 && Steps::At(list(mood, u"m_NewRequests"), 0) == felt && !in(mood, u"m_ScriptedInputNew"), "a state takes requests too");
            ScriptObject &first = make(u"SHGameAI.SHAIServiceRequestScriptedInput"), &second = make(u"SHGameAI.SHAIServiceRequestScriptedInputBlend");
            for (ScriptObject* one : { &first, &second })
                Field<ScriptName>(machine, *one, u"m_ServiceID") = machine.NameFrom(u"Memory"), GiveOrder(machine, *monster, *one);
            Expect(in(mood, u"m_ScriptedInputNew") == &second && byte(first, u"m_Status") == 2 && byte(second, u"m_Status") == 0 && list(mood, u"m_NewRequests").count == 1, "but of what a script presses only the last");
            ScriptObject &presses = serves(u"SHGameAI.SHAIServiceInput"), *asked = give(order(u"SetMaximalSpeed"), monster), &input = make(u"SHGame.SHAIServiceRequestInput");
            Field<ScriptName>(machine, input, u"m_ServiceID") = machine.NameFrom(u"Memory"), GiveOrder(machine, *monster, input);
            Expect(has_one(presses, u"m_OtherRequests", asked) && has_one(presses, u"m_InputRequests", &input), "and what they are to do goes to another list than the rest");
            reinterpret_cast<ScriptObject**>(offered.data)[offered.count - 1] = &service;
        }
        {
            for (const auto& [kind, use, name] : { std::tuple{ u"SetPatrolPoints", 0, u"PatrolPoints" }, std::tuple{ u"SetLeavePoints", 0, u"AI_LeavePoints" }, std::tuple{ u"SetPoints", 2, u"SpawnPoints" }, std::tuple{ u"SetPoints", 3, u"HoldPoints" }, std::tuple{ u"SetPoints", 4, u"HoldPointsWatchEnemy" } })
            {
                ScriptObject& op = order(kind);
                Steps::Append(machine, op, u"m_Points", &table), Steps::Append(machine, op, u"m_Points", nullptr);
                if (use)
                    byte(op, u"m_PointsFunction") = uint8_t(use);
                ScriptObject* it = give(op, monster);
                // The service for scripts does not take what is meant for the memory.
                Expect(named(*it, u"m_IndexToInsert") == name && named(*it, u"m_ServiceID") == u"Memory" && byte(*it, u"m_Status") == 2, "places for a purpose");
                const ScriptArray& points = list(*in(*it, u"m_ObjectToInsert"), u"m_Array");
                Expect(points.count == 2 && Steps::At(points, 0) == of_table && !Steps::At(points, 1), "each by its agent");
            }
            ScriptObject &none = order(u"SetPatrolPoints"), &strange = order(u"SetPoints"), &sits = order(u"SetPoints");
            Expect(!in(*give(none, monster), u"m_ObjectToInsert"), "no places any more");
            byte(strange, u"m_PointsFunction") = 5;
            Expect(cls(give(strange, monster)) == u"SHGameAI.AIServiceRequestScriptControlCommand", "places for nothing");
            Steps::Append(machine, sits, u"m_Points", &bench);
            Expect(refused([&] { give(sits, monster); }), "places to do something at are not written, and say so");
        }
        {
            ScriptObject &sets = order(u"SetState"), &ends = order(u"SetState"), &nothing = order(u"SetState"), &forgets = order(u"Reset"), &keeps = order(u"Reset");
            Field<ScriptName>(machine, sets, u"m_MemTag") = Field<ScriptName>(machine, ends, u"m_MemTag") = machine.NameFrom(u"Angry");
            byte(ends, u"m_MemOperation") = 1, yes(forgets, u"m_ResetKnowledgeAboutAllPawns") = true;
            ScriptObject *a = give(sets, monster), *b = give(ends, monster), *c = give(forgets, monster);
            Expect(named(*a, u"m_IndexToInsert") == u"Angry" && in(*a, u"m_ObjectToInsert") == of_monster && !in(*b, u"m_ObjectToInsert"), "a state begins and ends");
            Expect(named(*c, u"m_IndexToInsert") == u"ResetPawnKnowledge" && in(*c, u"m_ObjectToInsert") == of_monster, "it forgets who it knows");
            Expect(cls(give(nothing, monster)) == u"SHGameAI.AIServiceRequestScriptControlCommand" && cls(give(keeps, monster)) == u"SHGameAI.AIServiceRequestScriptControlCommand", "nothing to remember or forget");
        }

        // Abilities; from here on the manager keeps commands.
        yes(manager, u"m_MainAIObjectConstructor") = true;
        Steps::Append(machine, manager, u"m_PooledObjects", world.Refer(program.Find(u"OurGameAI.AICommand").package, program.Find(u"OurGameAI.AICommand").object));
        {
            ScriptObject& op = order(u"SetMinerAbilities");
            byte(op, u"m_CeilingProhibited") = 1, byte(op, u"m_FloorProhibited") = 2;
            ScriptObject* it = give(op, monster);
            const Members held = Inside(machine, *it, u"m_ScriptCommand");
            ScriptObject& together = *held.Get<ScriptObject*>(u"m_AICommand");
            Expect(it == received() && byte(*it, u"m_CommandPriority") == 3 && held.Get<bool>(u"m_ReferenceCountingEnabled") && Field<int32_t>(machine, together, u"m_ReferencersNumber") == 1 && byte(together, u"m_ParallelType") == 1, "abilities are one command");
            const ScriptArray& parts = list(together, u"m_InputCommands");
            Expect(parts.count == 3 && list(manager, u"m_ObjectPool").count == 4, "with a part for each that is not left as it is");
            const auto part = [&](int32_t i) -> ScriptObject& { return *in(*InList(machine, together, u"m_InputCommands", parts, i).Inside(u"m_Command").Get<ScriptObject*>(u"m_AICommand"), u"m_ServiceRequest"); };
            Expect(named(part(0), u"m_IndexToInsert") == u"AI_CeilingProhibited" && in(part(0), u"m_ObjectToInsert") == of_monster && named(part(1), u"m_IndexToInsert") == u"AI_BatsSpawningProhibited" && !in(part(1), u"m_ObjectToInsert") && named(part(2), u"m_IndexToInsert") == u"FrequentJumperProhibited",
                "taken away or given back");
            // One that nobody uses any more
            real(together, u"m_MaxTime") = 5, Field<int32_t>(machine, together, u"m_ReferencersNumber") = 0;
            ScriptObject& general = order(u"SetGeneralAbilities");
            ScriptObject* next = give(general, monster);
            Expect(Inside(machine, *next, u"m_ScriptCommand").Get<ScriptObject*>(u"m_AICommand") == &together && real(together, u"m_MaxTime") == 0 && parts.count == 1 && list(manager, u"m_ObjectPool").count == 5 && yes(together, u"m_ReferenceCountingEnabled"), "a used command is as good as new");
            Expect(named(part(0), u"m_IndexToInsert") == u"TemporaryFallDisabled", "for another order");
            ScriptObject& human = order(u"SetHumanAbilities");
            const ScriptObject* of_human = Inside(machine, *give(human, monster), u"m_ScriptCommand").Get<ScriptObject*>(u"m_AICommand");
            Expect(of_human != &together && list(*const_cast<ScriptObject*>(of_human), u"m_InputCommands").count == 13, "a person has thirteen abilities");
            const int32_t kept = list(manager, u"m_ObjectPool").count;
            const auto behaves = [&] { return &MakeThought(machine, state, u"OurGameAI.AIBehaviourEmpty"); };
            Expect(behaves() && list(manager, u"m_ObjectPool").count == kept, "other thoughts are not kept");
            const Native::DefinitionId living = program.Find(u"OurGameAI.AIBaseLivingObject");
            Steps::Append(machine, manager, u"m_PooledObjects", world.Refer(living.package, living.object));
            ScriptObject* once = behaves();
            Expect(list(manager, u"m_ObjectPool").count == kept + 1 && behaves() != once, "until they are");
            real(*once, u"m_Time") = 7, byte(*once, u"m_Status") = 4;
            Expect(behaves() == once && real(*once, u"m_Time") == 0 && byte(*once, u"m_Status") == 0, "one that is gone is used again");
            yes(manager, u"m_MainAIObjectConstructor") = false, byte(*once, u"m_Status") = 4;
            Expect(behaves() != once && list(manager, u"m_ObjectPool").count == kept + 2, "if the manager makes them");
            in(*empty, u"Pawn") = nullptr;
            Expect(byte(*give(order(u"SetHumanAbilities"), empty), u"m_Status") == 2, "nobody has none");
        }

        // Speech
        ScriptObject &wave = make(u"Engine.SoundNodeWave"), &cue = make(u"Engine.SoundCue");
        real(wave, u"Duration") = 3;
        const auto texts = [&](const char16_t* name, bool filled) -> ScriptObject* {
            ScriptObject& package = make(u"SHGame.LocalizedPackageInfo");
            state.texts.push_back({ name, &package });
            return filled ? in(package, u"mLocalizationTable") = &make(u"SHGame.LocalizationTable") : nullptr;
        };
        const auto line = [&](ScriptObject& table_, const char16_t* name, const char16_t* what, ScriptObject* sound, ScriptObject* of) {
            const Members m = one_more(table_, u"Chunks");
            m.Get<ScriptName>(u"Token") = machine.NameFrom(name), m.Get<std::u16string>(u"Text") = what, m.Get<ScriptObject*>(u"Sound") = sound, m.Get<ScriptObject*>(u"SoundCue") = of;
        };
        texts(u"Loc_Empty", false);
        ScriptObject &street = *texts(u"Loc_Street", true), &diner = *texts(u"Loc_Diner", true);
        line(street, u"Hello", u"Hello!", nullptr, nullptr), line(diner, u"Hello", u"Hi", &wave, &cue), line(diner, u"Hello", u"Hi there", &wave, &cue), line(diner, u"Bye", u"Farewell to you", nullptr, &cue);
        const auto says = [&](const char16_t* what) { const auto l = LineNamed(machine, state, machine.NameFrom(what)); return l ? l->Get<std::u16string>(u"Text") : u"-"; };
        Expect(says(u"Hello") == u"Hello!" && says(u"Diner.Hello") == u"Hi there" && says(u"DINER.Bye") == u"Farewell to you" && says(u"Bye") == u"Farewell to you", "lines of any package, or of one; the last of a name");
        Expect(says(u"Street.Bye") == u"-" && says(u"Empty.Bye") == u"-" && says(u"Moon.Bye") == u"-" && says(u"What") == u"-", "lines that are not there");
        real(*monster, u"ReadSpeed") = 0.5f;
        Expect(LengthOfSpeech(machine, state, *monster, u"Diner.Hello", false) == 3 && LengthOfSpeech(machine, state, *monster, u"Diner.Hello", true) == 4.5f, "as long as the sound, or as reading takes");
        Expect(LengthOfSpeech(machine, state, *monster, u"Bye", false) == 0 && LengthOfSpeech(machine, state, *monster, u"", true) == 0, "without a sound, and without a line");

        const auto speech = [&](const char16_t* what, ScriptObject* who) -> ScriptObject& {
            ScriptObject& op = step(u"SHGame.SeqAct_PlaySpeech", { u"Out", u"Finished" });
            text(op, u"Id") = what;
            if (who)
                Steps::Append(machine, op, u"Targets", who);
            return op;
        };
        {
            ScriptObject& op = speech(u"Diner.Hello", mind);
            yes(op, u"IsGenericSpeech") = true, real(op, u"PlayTimer") = 9;
            StartSpeech(machine, state, op);
            Expect(fired(op, 0) && !fired(op, 1) && real(op, u"SpeechEndTime") == 3 && real(op, u"PlayTimer") == 0, "someone begins to speak");
            const int32_t before = list(service, u"m_NewRequests").count;
            Expect(!GoOnSpeaking(machine, state, op, 1) && list(service, u"m_NewRequests").count == before + 1, "their mind is told");
            const Members held = Inside(machine, *received(), u"m_ScriptCommand");
            ScriptObject& command = *held.Get<ScriptObject*>(u"m_AICommand");
            Expect(cls(&command) == u"SHGameAI.SHAICommandSpeech" && named(command, u"m_ID") == u"Diner.Hello" && Field<int32_t>(machine, command, u"m_Priority") == 2 && yes(command, u"m_Generic") && byte(*received(), u"m_CommandPriority") == 3, "what to say");
            Expect(!GoOnSpeaking(machine, state, op, 1.5f) && !fired(op, 1) && list(service, u"m_NewRequests").count == before + 1, "only once");
            Expect(GoOnSpeaking(machine, state, op, 1) && fired(op, 1), "until the line is over");

            ScriptObject& stopped = speech(u"Diner.Hello", monster);
            StartSpeech(machine, state, stopped), GoOnSpeaking(machine, state, stopped, 1);
            Steps::Input(machine, stopped, 1).Get<bool>(u"bHasImpulse") = true;
            Expect(GoOnSpeaking(machine, state, stopped, 0) && fired(stopped, 1) && named(*Inside(machine, *received(), u"m_ScriptCommand").Get<ScriptObject*>(u"m_AICommand"), u"m_ID") == u"!stop_speech!", "or they are told to stop");
        }
        {
            ScriptObject &nobody = speech(u"Hello", nullptr), &of_table_ = speech(u"Hello", &table), &silent = speech(u"Hello", dummy), &in_film = speech(u"Diner.Hello", player);
            StartSpeech(machine, state, nobody);
            Expect(fired(nobody, 0) && GoOnSpeaking(machine, state, nobody, 1) && !fired(nobody, 1), "nobody speaks");
            StartSpeech(machine, state, of_table_);
            Expect(refused([&] { GoOnSpeaking(machine, state, of_table_, 1); }), "speech of a table is not written, and says so");
            StartSpeech(machine, state, silent);
            Expect(GoOnSpeaking(machine, state, silent, 1) && fired(silent, 1), "someone without a mind says nothing");
            yes(*player, u"bCinematicMode") = true;
            StartSpeech(machine, state, in_film);
            Expect(fired(in_film, 0) && real(in_film, u"SpeechEndTime") == 0, "the player does not speak in a film");
            yes(in_film, u"ForceInCM") = true;
            StartSpeech(machine, state, in_film);
            Expect(real(in_film, u"SpeechEndTime") == 3, "unless they have to");
        }

        // Ways of hearing. All sounds, below them effects and music, and steps below the effects.
        ScriptObject& device = make(u"Engine.AudioDevice");
        SoundMixer& mixer = state.mixer;
        const auto nameof = [&](const char16_t* n) { return machine.NameFrom(n); };
        const auto class_of = [&](const char16_t* n, float volume, float pitch, std::initializer_list<const char16_t*> below) -> ScriptObject& {
            ScriptObject& c = make(u"Engine.SoundClass");
            const Members p = Inside(machine, c, u"Properties");
            p.Get<float>(u"Volume") = volume, p.Get<float>(u"Pitch") = pitch, p.Get<float>(u"VoiceCenterChannelVolume") = 0.5f, p.Get<float>(u"StereoBleed") = 0.25f, p.Get<float>(u"LFEBleed") = 0.125f, p.Get<float>(u"VoiceRadioVolume") = 0.75f;
            for (const char16_t* b : below)
            {
                ScriptArray& names = list(c, u"ChildClassNames");
                InsertInArray(ElementOf(machine, c, u"ChildClassNames"), names, names.count, 1);
                reinterpret_cast<ScriptName*>(names.data)[names.count - 1] = nameof(b);
            }
            mixer.classes[nameof(n)] = &c;
            return c;
        };
        ScriptObject &all_ = class_of(u"Master", 0.5f, 2, { u"Effects", u"Music", u"Nothing" }), &effects_ = class_of(u"Effects", 0.5f, 1, { u"Steps" }), &music = class_of(u"Music", 1, 1, {}), &steps_ = class_of(u"Steps", 0.25f, 3, {});
        class_of(u"Alone", 0.5f, 1, {});
        Inside(machine, all_, u"Properties").Get<bool>(u"bIsUISound") = true, Inside(machine, effects_, u"Properties").Get<bool>(u"bIsMusic") = true, Inside(machine, steps_, u"Properties").Get<bool>(u"bReverb") = true;
        const auto mode_of = [&](const char16_t* n, uint8_t slot, float fades_in, float fades_out, float lasts) -> ScriptObject& {
            ScriptObject& mode = make(u"Engine.SoundMode");
            Field<ScriptName>(machine, mode, u"Name") = nameof(n), byte(mode, u"SoundModeSlot") = slot, real(mode, u"FadeInTime") = fades_in, real(mode, u"FadeOutTime") = fades_out, real(mode, u"Duration") = lasts;
            mixer.modes[nameof(n)] = &mode;
            return mode;
        };
        const auto changes = [&](ScriptObject& mode, const char16_t* what, float volume, float pitch, bool below) {
            const Members c = one_more(mode, u"SoundClassEffects");
            c.Get<ScriptName>(u"SoundClass") = nameof(what), c.Get<float>(u"VolumeAdjuster") = volume, c.Get<float>(u"PitchAdjuster") = pitch, c.Get<float>(u"VoiceCenterChannelVolumeAdjuster") = 0.5f, c.Get<bool>(u"bApplyToChildren") = below;
            return c;
        };
        const auto moment = [&](const char16_t* n) {
            const Members at = Inside(machine, device, n);
            return std::bit_cast<double>(uint64_t(at.Get<uint32_t>(u"A")) << 32 | at.Get<uint32_t>(u"B"));
        };
        const auto moments = [&] { return std::array{ moment(u"SoundModeStartTime"), moment(u"SoundModeFadeInStartTime"), moment(u"SoundModeFadeInEndTime"), moment(u"SoundModeEndTime") }; };
        using Four = std::array<double, 4>;
        const auto loud = [&](const char16_t* n) { return std::pair{ mixer.aimed[nameof(n)].volume, mixer.aimed[nameof(n)].pitch }; };
        using Two = std::pair<float, float>;
        const auto sets = [&](const char16_t* n) { return SetSoundMode(machine, state, nameof(n)); };
        const auto clears = [&](const char16_t* n) { return ClearSoundMode(machine, state, nameof(n)); };
        state.audio = &device, mixer.clock = 100;
        Expect(refused([&] { sets(u"Default"); }), "sounds without an ordinary mode are not written, and say so");
        ScriptObject &usual = mode_of(u"Default", 4, 1, 1, -1), &ducking = mode_of(u"VODucking", 2, 0.5f, 2, -1), &loudly = mode_of(u"Loud", 1, 3, 4, 5);
        changes(ducking, u"Effects", 0.5f, 1, true), changes(ducking, u"Alone", 0.5f, 2, true), changes(ducking, u"Nowhere", 0, 0, true), changes(ducking, u"Nowhere", 0, 0, false);
        changes(loudly, u"Effects", 2, 0.5f, false), real(loudly, u"InitialDelay") = 1;
        mixer.now[nameof(u"Steps")].volume = 0.75f;
        Expect(sets(u"Default") && in(device, u"CurrentMode") == &usual && Field<ScriptName>(machine, device, u"BaseSoundModeName") == nameof(u"Default") && moments() == Four{ 100, 100, 101, -1 }, "the ordinary mode");
        Expect(loud(u"Master") == Two{ 0.5f, 2 } && loud(u"Effects") == Two{ 0.25f, 2 } && loud(u"Steps") == Two{ 0.0625f, 6 } && loud(u"Alone") == Two{ 0.5f, 1 }, "a class is as loud as those above it let it be");
        const ClassSound& step_ = mixer.aimed[nameof(u"Steps")];
        Expect(step_.interface && step_.music && step_.reverb && !step_.effects && !step_.always && !step_.zone && !mixer.aimed[nameof(u"Music")].music && step_.stereo == 0.25f && step_.bass == 0.125f && step_.voice_centre == 0.5f && step_.voice_radio == 0.75f, "and of their kinds");
        Expect(yes(steps_, u"bIsChild") && yes(music, u"bIsChild") && !yes(all_, u"bIsChild") && mixer.before == mixer.now && mixer.before.size() == 1 && mixer.plain == mixer.aimed && !sets(u"Default"), "which they know; the same mode again changes nothing");
        Expect(mixer.eq_aimed.settings == std::array{ 2000.0f, 1.0f, 1000.0f, 1.0f, 1.0f, 600.0f, 1.0f } && mixer.eq_aimed.time == 101 && mixer.eq_before.time == 100 && mixer.eq_mode == &usual, "the equaliser rests");
        mixer.clock = 110;
        Expect(sets(u"VODucking") && loud(u"Effects") == Two{ 0.125f, 2 } && loud(u"Steps") == Two{ 0.03125f, 6 } && loud(u"Alone") == Two{ 0.25f, 2 } && loud(u"Master") == Two{ 0.5f, 2 }, "a mode that changes classes and all below");
        Expect(mixer.aimed[nameof(u"Steps")].voice_centre == 0.25f && mixer.plain[nameof(u"Steps")].volume == 0.0625f && moments() == Four{ 110, 110, 110.5, -1 } && Field<ScriptName>(machine, device, u"BaseSoundModeName") == nameof(u"VODucking"), "from where it was");
        Expect(sets(u"Loud") && in(device, u"CurrentMode") == &loudly && moments() == Four{ 110, 111, 114, 119 } && loud(u"Effects") == Two{ 0.5f, 1 } && loud(u"Steps") == Two{ 0.0625f, 6 }, "a mode in a better slot, for a while and for one class");
        Expect(!sets(u"Nothing") && !clears(u"Nothing") && clears(u"Loud") && in(device, u"CurrentMode") == &ducking && moments() == Four{ 110, 110, 114, 114 }, "back to the one before");
        Expect(clears(u"VODucking") && in(device, u"CurrentMode") == &usual && !clears(u"Default") && !clears(u"Default_OW"), "and to the ordinary one");
        yes(loudly, u"bApplyEQ") = true;
        {
            const Members eq = Inside(machine, loudly, u"EQSettings");
            eq.Get<float>(u"HFFrequency") = 1, eq.Get<float>(u"HFGain") = 100, eq.Get<float>(u"MFCutoffFrequency") = 30000, eq.Get<float>(u"MFBandwidth") = 0, eq.Get<float>(u"MFGain") = 0, eq.Get<float>(u"LFFrequency") = 500, eq.Get<float>(u"LFGain") = 2;
        }
        sets(u"Loud");
        Expect(mixer.eq_aimed.settings == std::array{ 20.0f, 0x1.fc28f6p+2f, 20000.0f, 0.1f, 0x1.020c4ap-3f, 500.0f, 2.0f } && mixer.eq_aimed.time == 113, "an equaliser within its limits");
        ScriptObject &usual_there = mode_of(u"Default_OW", 4, 1, 1, -1), &loud_there = mode_of(u"Loud_OW", 1, 1, 1, -1), &sway = make(u"SHGame.SoundModeSpecialEffect_OtherWorld"), &other = make(u"Engine.SoundModeSpecialEffect");
        Expect(sets(u"Default_OW") && yes(device, u"bIsOtherWorld") && in(device, u"CurrentMode") == &usual_there && sets(u"Loud") && in(device, u"CurrentMode") == &loud_there && sets(u"VODucking") == false && sets(u"Default") && !yes(device, u"bIsOtherWorld"), "the other world has modes of its own");
        real(sway, u"PitchAdd") = 0.5f, real(sway, u"LoopTime") = 4, yes(sway, u"bIsTimeDependant") = true;
        {
            const Members change = changes(loud_there, u"Alone", 1, 1, false);
            InsertInArray(*change.Type().by_name.at({ world.Names().Index(u"SpecialEffects"), 0 })->element, change.Get<ScriptArray>(u"SpecialEffects"), 0, 1);
            reinterpret_cast<ScriptObject**>(change.Get<ScriptArray>(u"SpecialEffects").data)[0] = &sway;
        }
        const auto sways = [&](double at) { return mixer.clock = at, sets(u"Default_OW"), sets(u"Loud"), loud(u"Alone").second; };
        Expect(sways(101) == 1.5f && yes(device, u"bTimeDependentSoundModeAdjuster") && std::abs(sways(103) - 1 / 1.5f) < 1e-6f && sways(100) == 1, "where the pitch goes up and down");
        Expect(std::abs(sways(100003.3) - 1 / (1 - 0.5 * std::sin(0.825 * 2 * 3.14159265358979))) < 1e-5, "after hours too");
        real(sway, u"LoopTime") = 0;
        Expect(sways(101) == 1, "or not");
        reinterpret_cast<ScriptObject**>(InList(machine, loud_there, u"SoundClassEffects", list(loud_there, u"SoundClassEffects"), 0).Get<ScriptArray>(u"SpecialEffects").data)[0] = &other;
        Expect(refused([&] { sways(101); }), "another effect is not written, and says so");
        mixer.modes.erase(nameof(u"Loud_OW")), mixer.clock = 200;
        sets(u"Default");

        // Thoughts, for which everything else gets quieter
        {
            Field<ScriptName>(machine, cue, u"SoundClass") = machine.NameFrom(u"SelfTalksDucking");
            ScriptObject& thinks = speech(u"Diner.Hello", monster);
            StartSpeech(machine, state, thinks);
            Expect(in(device, u"CurrentMode") == &ducking && real(thinks, u"VODuckingStartTime") == 0.5f && real(thinks, u"VODuckingEndTime") == 3.5f && real(thinks, u"SpeechEndTime") == 3.5f, "thoughts begin when all else is quiet");
            const int32_t before = list(service, u"m_NewRequests").count;
            Expect(!GoOnSpeaking(machine, state, thinks, 0.5f) && list(service, u"m_NewRequests").count == before && !GoOnSpeaking(machine, state, thinks, 1) && list(service, u"m_NewRequests").count == before + 1, "and not before");
            Expect(GoOnSpeaking(machine, state, thinks, 2.5f) && in(device, u"CurrentMode") == &usual, "then all is as loud as before");
            ScriptObject& short_ = speech(u"Bye", monster);
            real(cue, u"Duration") = 7;
            StartSpeech(machine, state, short_);
            Expect(real(short_, u"VODuckingEndTime") == 7.5f && real(short_, u"SpeechEndTime") == 0.5f, "a line that only has a cue");
            ScriptObject& off = speech(u"Diner.Hello", monster);
            Steps::Input(machine, off, 1).Get<bool>(u"bHasImpulse") = true;
            StartSpeech(machine, state, off);
            Expect(real(off, u"VODuckingEndTime") == 0, "nothing gets quiet for silence");
            sets(u"Default"), mixer.modes.erase(nameof(u"VODucking"));
            StartSpeech(machine, state, thinks);
            Expect(real(thinks, u"VODuckingStartTime") == 0 && real(thinks, u"VODuckingEndTime") == 3, "without such a mode they begin at once");
            Field<ScriptName>(machine, cue, u"SoundClass") = {}, real(cue, u"Duration") = 0;
        }

        // Sounds that scripts play
        const auto call = [&]<typename... T>(ScriptObject& o, const char16_t* name, T... values) {
            alignas(8) std::byte block[96]{};
            const ScriptFunction& f = *machine.FindFunction(o, machine.NameFrom(name));
            size_t i = 0;
            ((*reinterpret_cast<T*>(block + f.parameters[i++]->offset) = values), ...);
            alignas(8) std::byte answer[16]{};
            machine.Call(o, f, block, answer);
            return *reinterpret_cast<ScriptObject**>(answer);
        };
        const auto fades = [&](ScriptObject& o, const char16_t* which) {
            const std::u16string name(which);
            return std::array{ real(o, (name + u"StartTime").c_str()), real(o, (name + u"StopTime").c_str()), real(o, (name + u"TargetVolume").c_str()) };
        };
        using Three = std::array<float, 3>;
        constexpr Three kNone{ 0, -1, 1 };
        state.audible = true;
        Expect(call(engine, u"GetAudioDevice") == state.audio, "what plays the sounds");
        const auto agrees = [&]<typename T>(ScriptObject& o, const char16_t* name, T value) {
            alignas(8) std::byte block[16]{}, answer[8]{};
            *reinterpret_cast<T*>(block) = value;
            machine.Call(o, *machine.FindFunction(o, machine.NameFrom(name)), block, answer);
            return *reinterpret_cast<bool*>(answer);
        };
        Expect(agrees(device, u"SetSoundMode", nameof(u"Loud")) && in(device, u"CurrentMode") == &loudly && agrees(device, u"ClearSoundMode", nameof(u"Loud")) && in(device, u"CurrentMode") == &usual, "scripts choose the modes");
        Expect(agrees(device, u"SetIsOtherWorld", true) && in(device, u"CurrentMode") == &usual_there && !agrees(device, u"SetIsOtherWorld", true) && agrees(device, u"SetIsOtherWorld", false) && !agrees(device, u"UpdateSoundModeSlots", 0), "and the world");
        ScriptObject*& better = *reinterpret_cast<ScriptObject**>(device.data + device.type->by_name.at({ world.Names().Index(u"SoundModeSlots"), 0 })->offset + sizeof(ScriptObject*));
        better = &loudly;
        Expect(!agrees(device, u"SetIsOtherWorld", false) && in(device, u"CurrentMode") == &usual && agrees(device, u"UpdateSoundModeSlots", 0) && in(device, u"CurrentMode") == &loudly, "a world that stays the same changes nothing");
        sets(u"Default");
        Expect(call(device, u"FindSoundClass", nameof(u"Music")) == &music && !call(device, u"FindSoundClass", nameof(u"What")), "and find classes");
        Expect(refused([&] { agrees(make(u"Engine.AudioDevice"), u"UpdateSoundModeSlots", 0); }), "of what plays");
        ScriptObject* sound = call(table, u"CreateAudioComponent", &cue, true, true, false, Vector{}, true);
        Expect(sound && in(*sound, u"Owner") == &table && yes(*sound, u"bUseOwnerLocation") && yes(*sound, u"bAutoDestroy") && yes(*sound, u"bStopWhenOwnerDestroyed") && yes(*sound, u"bWasPlaying") && state.sounds == std::vector{ sound }, "a sound of a table");
        const auto plays = [&](ScriptObject& o) { std::byte none[8]{}, answer[8]{}; machine.Call(o, *machine.FindFunction(o, machine.NameFrom(u"IsPlaying")), none, answer); return *reinterpret_cast<bool*>(answer); };
        Expect(plays(*sound), "it plays");
        call(*sound, u"Stop");
        Expect(!plays(*sound) && sound->pending_kill && state.sounds.empty(), "and stops, and is gone");
        sound = call(table, u"CreateAudioComponent", &cue, false, false, false, Vector{}, true);
        yes(*sound, u"bAutoDestroy") = false;
        call(*sound, u"Play");
        Expect(plays(*sound) && !sound->pending_kill, "one that waits to be played");
        real(*sound, u"PlaybackTime") = 10, SetFadesFor(machine, *sound, u"FadeIn", 0, -1, 1);
        call(*sound, u"FadeOut", 4.0f, 0.0f);
        Expect(fades(*sound, u"FadeOut") == Three{ 10, 14, 0 } && fades(*sound, u"FadeIn") == kNone, "a sound fades");
        real(*sound, u"PlaybackTime") = 11;
        call(*sound, u"FadeIn", 8.0f, 1.0f);
        Expect(fades(*sound, u"FadeIn") == Three{ 5, 13, 1 } && fades(*sound, u"FadeOut") == kNone, "and comes back from where it was");
        real(*sound, u"PlaybackTime") = 7;
        call(*sound, u"FadeOut", 2.0f, 0.5f);
        Expect(fades(*sound, u"FadeOut") == Three{ 5.5f, 7.5f, 0.5f } && fades(*sound, u"FadeIn") == kNone, "and fades again");
        real(*sound, u"PlaybackTime") = 6.5f;
        call(*sound, u"FadeIn", 4.0f, 1.0f);
        Expect(fades(*sound, u"FadeIn") == Three{ 3.5f, 7.5f, 1 }, "from half the way to half as loud");
        SetFadesFor(machine, *sound, u"FadeOut", 0, 10, 3), SetFadesFor(machine, *sound, u"FadeIn", 0, -1, 1);
        real(*sound, u"PlaybackTime") = 1;
        call(*sound, u"FadeIn", 10.0f, 1.0f);
        Expect(std::abs(fades(*sound, u"FadeIn")[0] - -11.0f) < 1e-5f, "a fade that makes it louder");
        SetFadesFor(machine, *sound, u"FadeOut", 0, 10, 1), SetFadesFor(machine, *sound, u"FadeIn", 0, -1, 1);
        call(*sound, u"FadeIn", 10.0f, 1.0f);
        Expect(fades(*sound, u"FadeIn") == Three{ -9, 1, 1 }, "a fade that changes nothing");
        SetFadesFor(machine, *sound, u"FadeOut", 0, -1, 1), SetFadesFor(machine, *sound, u"FadeIn", 5, 10, 0.5f), real(*sound, u"PlaybackTime") = 3;
        call(*sound, u"FadeOut", 2.0f, 0.0f);
        Expect(fades(*sound, u"FadeOut")[0] == 1, "a fade that has not begun is silent");
        SetFadesFor(machine, *sound, u"FadeOut", 0, 10, 0.5f), SetFadesFor(machine, *sound, u"FadeIn", 0, -1, 1);
        call(*sound, u"FadeIn", -1.0f, 1.0f);
        Expect(fades(*sound, u"FadeIn") == kNone && fades(*sound, u"FadeOut") == kNone, "no fade any more");
        SetFadesFor(machine, *sound, u"FadeIn", 0, 10, 0.5f);
        call(*sound, u"FadeOut", -1.0f, 1.0f);
        Expect(!plays(*sound) && fades(*sound, u"FadeIn") == kNone && fades(*sound, u"FadeOut") == kNone, "a fade without time ends it");
        call(*sound, u"FadeIn", 2.0f, 0.5f);
        Expect(plays(*sound) && fades(*sound, u"FadeIn") == Three{ 0, 2, 0.5f }, "a fade begins it");
        call(*sound, u"FadeOut", -1.0f, 1.0f), call(*sound, u"FadeIn", -1.0f, 1.0f);
        Expect(plays(*sound) && fades(*sound, u"FadeIn") == kNone, "or it begins at once");
        real(*sound, u"PlaybackTime") = 3;
        call(*sound, u"FadeOut", -1.0f, 1.0f);
        Expect(!plays(*sound), "or ends at once");
        real(*sound, u"PlaybackTime") = 3;
        call(*sound, u"AdjustVolume", 2.0f, 0.25f), call(*sound, u"AdjustVolume", -1.0f, 0.5f);
        Expect(fades(*sound, u"AdjustVolume") == Three{ 3, 5, 0.25f }, "another volume");
        const ScriptArray& settings = list(*sound, u"InstanceParameters");
        call(*sound, u"SetFloatParameter", machine.NameFrom(u"Speed"), 2.0f), call(*sound, u"SetWaveParameter", machine.NameFrom(u"Voice"), &wave), call(*sound, u"SetFloatParameter", machine.NameFrom(u"Speed"), 3.0f), call(*sound, u"SetFloatParameter", ScriptName{}, 3.0f);
        Expect(settings.count == 2 && InList(machine, *sound, u"InstanceParameters", settings, 0).Get<float>(u"FloatParam") == 3 && InList(machine, *sound, u"InstanceParameters", settings, 1).Get<ScriptObject*>(u"WaveParam") == &wave, "settings by name");
        ScriptObject* free = call(table, u"CreateAudioComponent", &cue, false, false, false, Vector{}, false);
        Expect(free && !in(*free, u"Owner") && !yes(*free, u"bUseOwnerLocation"), "a sound that is nowhere");
        Expect(refused([&] { call(table, u"CreateAudioComponent", &cue, false, false, true); }), "a sound at a place is not written, and says so");

        // Sounds for players
        real(cue, u"MaxAudibleDistance") = 100;
        Field<Vector>(machine, table, u"Location") = { 3, 4, 0 };
        call(table, u"PlaySound", &cue, false, false, false, Vector{ 3, 4, 0 });
        Expect(heard_by == std::vector{ player } && heard_at.x == 0 && heard_at.y == 0, "a player hears the table");
        call(table, u"PlaySound", &cue, false, false, false, Vector{ 0, 60, 81 });
        Expect(heard_by.size() == 1, "but not from too far away");
        in(*player, u"ViewTarget") = &bench, Field<Vector>(machine, bench, u"Location") = { 0, 60, 0 };
        call(table, u"PlaySound", &cue, false, false, false, Vector{ 0, 60, 81 });
        Expect(heard_by.size() == 2 && heard_at.z == 81, "except where they look");
        call(*player, u"PlaySound", &cue, false, false, false, Vector{ 0, 600, 0 });
        Expect(heard_by.size() == 3, "and their own sounds always");
        call(table, u"PlaySound", static_cast<ScriptObject*>(nullptr));
        Expect(heard_by.size() == 3, "silence");
        yes(*player, u"bCheckSoundOcclusion") = true;
        Expect(refused([&] { call(table, u"PlaySound", &cue); }), "walls are not written, and say so");
        real(cue, u"MaxAudibleDistance") = 524288;
        call(table, u"PlaySound", &cue);
        Expect(heard_by.size() == 4, "what is heard everywhere is heard through walls");
        yes(*player, u"bCheckSoundOcclusion") = false;
        const auto reach = [&](ScriptObject* first) {
            real(cue, u"MaxAudibleDistance") = 0, in(cue, u"FirstNode") = first;
            const size_t before = heard_by.size();
            call(table, u"PlaySound", &cue, false, false, false, Vector{ 0, 60, 90 });
            Expect(heard_by.size() == before + (real(cue, u"MaxAudibleDistance") >= 90), "as far as the cue goes");
            return real(cue, u"MaxAudibleDistance");
        };
        const auto node = [&](const char16_t* kind, float radius, std::initializer_list<ScriptObject*> below) -> ScriptObject* {
            ScriptObject& n = make(std::u16string(u"Engine.SoundNode") + kind);
            if (radius)
                real(n, u"RadiusMax") = radius;
            for (ScriptObject* b : below)
                Steps::Append(machine, n, u"ChildNodes", b);
            return &n;
        };
        ScriptObject *near = node(u"Attenuation", 50, {}), *far = node(u"Attenuation", 95, { &wave, node(u"Attenuation", 500, {}) }), *mixes = node(u"Mixer", 0, { near, nullptr, far, near });
        Expect(reach(nullptr) == 0 && reach(near) == 50 && reach(mixes) == 95 && reach(&wave) == 524288, "how far a sound is heard; without a limit everywhere");
        Expect(reach(node(u"Mixer", 0, { far, node(u"Looping", 0, { near }) })) == 524288, "as is one without an end");
        ScriptObject *fades_ = node(u"DistanceCrossFade", 0, {}), *around = node(u"Ambient", 70, {});
        for (const auto& [a, b] : { std::pair{ 10.0f, 91.0f }, std::pair{ 80.0f, 20.0f } })
        {
            const Members one = one_more(*fades_, u"CrossFadeInput");
            one.Get<float>(u"FadeInDistanceEnd") = a, one.Get<float>(u"FadeOutDistanceEnd") = b;
        }
        one_more(*around, u"SoundSlots").Get<ScriptObject*>(u"Wave") = node(u"Attenuation", 92, {});
        Expect(reach(node(u"Mixer", 0, { far, fades_ })) == 91 && reach(node(u"Mixer", 0, { fades_, far })) == 95 && reach(around) == 92, "sounds that change with the distance, and those around");
        in(cue, u"FirstNode") = nullptr;
        heard_by.resize(4);
        byte(info, u"NetMode") = 1, real(cue, u"MaxAudibleDistance") = 524288;
        call(table, u"PlaySound", &cue, true);
        Expect(heard_by.size() == 5, "in a game with others, a sound for this one only");
        byte(info, u"NetMode") = 0;
        real(cue, u"MaxAudibleDistance") = 100, Steps::Append(machine, info, u"PortalVolumes", &table);
        Expect(refused([&] { call(table, u"PlaySound", &cue); }), "nor are portals");
        list(info, u"PortalVolumes").count = 0, byte(info, u"NetMode") = 1, yes(*player, u"bCheckSoundOcclusion") = false;
        Expect(refused([&] { call(table, u"PlaySound", &cue); }), "nor players elsewhere");

        const auto take = [&](ScriptObject* source, bool stops, bool elsewhere, Vector place) { return call(*player, u"GetPooledAudioComponent", &cue, source, stops, elsewhere, place); };
        ScriptObject* first = take(&table, true, false, {});
        const auto& ended = Field<ScriptDelegate>(machine, *first, u"__OnAudioFinished__Delegate");
        Expect(first && in(*first, u"Owner") == &table && asked == std::vector{ first } && yes(*first, u"bUseOwnerLocation") && yes(*first, u"bStopWhenOwnerDestroyed") && ended.object == player && world.Names().Text(ended.function) == u"HearSoundFinished", "a sound for a player");
        ScriptArray &busy = list(*player, u"HearSoundActiveComponents"), &resting = list(*player, u"HearSoundPoolComponents");
        ScriptObject &gone = make(u"Engine.AudioComponent"), &old = make(u"Engine.AudioComponent");
        gone.pending_kill = true;
        Steps::Append(machine, *player, u"HearSoundPoolComponents", &old), Steps::Append(machine, *player, u"HearSoundPoolComponents", &gone);
        ScriptObject* second = take(nullptr, false, true, { 1, 2, 3 });
        Expect(second == &old && resting.count == 0 && busy.count == 2 && in(old, u"Owner") == player && Field<Vector>(machine, old, u"Location").z == 3 && !yes(old, u"bUseOwnerLocation") && in(old, u"SoundCue") == &cue, "a used one, at a place");
        first->pending_kill = true, yes(table, u"bDeleteMe") = true;
        ScriptObject* third = take(&table, false, false, {});
        Expect(third && busy.count == 2 && Steps::At(busy, 0) == second && Steps::At(busy, 1) == third && in(*third, u"Owner") == player && Field<Vector>(machine, *third, u"Location").y == 4 && asked.size() == 1, "of something that is leaving; those that are gone are forgotten");
        Field<int32_t>(machine, *player, u"MaxConcurrentHearSounds") = 2;
        Expect(refused([&] { take(nullptr, false, false, {}); }), "more than a player can hear is not written, and says so");
        Field<int32_t>(machine, cue, u"MaxConcurrentPlayCount") = 1, Field<int32_t>(machine, cue, u"CurrentPlayCount") = 2;
        Expect(!take(nullptr, false, false, {}), "a cue that plays too often already");

        // Music
        {
            ScriptObject &op = make(u"Engine.SeqAct_PlayMusicTrack"), &song = make(u"Engine.SoundCue"), &next = make(u"Engine.SoundCue");
            in(song, u"FirstNode") = in(next, u"FirstNode") = in(cue, u"FirstNode"), real(song, u"Duration") = real(next, u"Duration") = 100;
            const Members track = Inside(machine, op, u"MusicTrack");
            const auto play = [&](ScriptObject* what) { track.Get<ScriptObject*>(u"TheSoundCue") = what, ActivateLevelStep(machine, state, op, 0x826EF820); return in(info, u"MusicComp"); };
            track.Get<float>(u"FadeInTime") = 2, track.Get<float>(u"FadeInVolumeLevel") = 0.5f, track.Get<float>(u"FadeOutTime") = 3, track.Get<float>(u"FadeOutVolumeLevel") = 0.25f, track.Get<bool>(u"bAutoPlay") = true;
            ScriptObject* first = play(&song);
            Expect(first && in(*first, u"SoundCue") == &song && yes(*first, u"bIsMusic") && yes(*first, u"bAutoDestroy") && yes(*first, u"bAutoPlay") && yes(*first, u"bAttached") && !yes(*first, u"bIsUISound") && !yes(*first, u"bAllowSpatialization") && !yes(*first, u"bIgnoreForFlushing") && fades(*first, u"FadeIn") == Three{ 0, 2, 0.5f } && std::ranges::count(state.sounds, first) == 1, "music begins");
            Expect(yes(info, u"bNetDirty") && Inside(machine, info, u"CurrentMusicTrack").Get<ScriptObject*>(u"TheSoundCue") == &song && Inside(machine, info, u"ReplicatedMusicTrack").Get<float>(u"FadeOutTime") == 3, "and the world knows it");
            Expect(play(&song) == first, "the same music goes on");
            SetFadesFor(machine, *first, u"FadeIn", 0, -1, 1), real(*first, u"PlaybackTime") = 10;
            track.Get<float>(u"FadeOutTime") = 9, track.Get<bool>(u"bPersistentAcrossLevels") = true;
            ScriptObject* second = play(&next);
            Expect(second && second != first && fades(*first, u"FadeOut") == Three{ 10, 13, 0.25f } && in(*second, u"SoundCue") == &next && yes(*second, u"bIgnoreForFlushing") && !yes(*second, u"bAttached"), "other music takes its place, and stays from level to level");
            track.Get<bool>(u"bPersistentAcrossLevels") = false, real(*second, u"PlaybackTime") = 50;
            Expect(!play(nullptr) && fades(*second, u"FadeOut") == Three{ 50, 59, 0.25f }, "and silence");
        }

        // Back to how it began
        ScriptObject& like = make(u"Engine.AudioComponent");
        real(like, u"PlaybackTime") = 0, yes(like, u"bStopWhenOwnerDestroyed") = true;
        in(*third, u"ObjectArchetype") = nullptr;
        Expect(refused([&] { call(*third, u"ResetToDefaults"); }), "without a template it is not written, and says so");
        in(old, u"ObjectArchetype") = &like;
        Field<int32_t>(machine, cue, u"CurrentPlayCount") = 0;
        Field<ScriptDelegate>(machine, old, u"__OnAudioFinished__Delegate") = {};
        call(old, u"Play");
        Expect(std::ranges::count(state.sounds, &old) == 1 && Field<int32_t>(machine, old, u"Scene") == 5, "it plays in the world");
        call(old, u"ResetToDefaults");
        Expect(!in(old, u"SoundCue") && Field<int32_t>(machine, old, u"Scene") == 0 && std::ranges::count(state.sounds, &old) == 0 && yes(old, u"bStopWhenOwnerDestroyed") && !yes(old, u"bAttached"), "a sound that is as in the beginning");
        old.is_template = true, in(old, u"SoundCue") = &cue;
        call(old, u"ResetToDefaults");
        Expect(in(old, u"SoundCue") == &cue, "templates stay as they are");
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}
