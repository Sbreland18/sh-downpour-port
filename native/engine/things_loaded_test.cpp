// What each kind of thing does right after it was loaded, on small packages made here (no game data). The comparison with the original is
// native/parity/loaded_parity.inl; places where things appear are looked at in pickup_places_test.cpp.

#include "things_loaded.h"

#include "sequences.h"
#include "test_words.h"

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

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
        words.Usual(), words.Structure("Picture", "real: Scene_Desaturation"), words.Structure("Channels", "flag: BSP Static Dynamic CompositeDynamic"), words.Structure("Flags", "whole: A B");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer Class ObjectArchetype name: Name Flags: ObjectFlags", root);
        const int32_t actor = cls("Actor", root, "things: Components flag: bMovable bStatic bHardAttach bBlockActors");
        cls("WorldInfo", actor, "one: Game things: StreamingLevels Picture: DefaultPostProcessSettings");
        cls("LevelStreamingAlwaysLoaded", cls("LevelStreaming", root, ""), "");
        cls("PostProcessVolume", actor, "Picture: Settings"), cls("CameraActor", actor, "flag: bCamOverridePostProcess real: CamOverridePostProcessAlpha");
        words.Structure("Way", "one: SplineComponent ConnectTo"), cls("SplineActor", actor, "list-Way: Connections");
        const char* const kShared = "flag: CastShadow bCastDynamicShadow bForceDirectLightMap BlockRigidBody bAcceptsDynamicLights Channels: LightingChannels one: PhysMaterialOverride";
        cls("TerrainComponent", root, kShared + std::string(" whole: SectionBaseX SectionBaseY SectionSizeX SectionSizeY"));
        cls("Terrain", actor, "things: TerrainComponents bytes: InfoData flag: bCastShadow bCastDynamicShadow bForceDirectLightMap bBlockRigidBody bAcceptsDynamicLights Channels: LightingChannels "
                              "one: TerrainPhysMaterialOverride whole: MaxTesselationLevel CollisionTesselationLevel NumVerticesX NumVerticesY");
        cls("SceneCaptureReflectActor", actor, "one: SceneCapture StaticMesh ReflectMaterialInst"), cls("SceneCaptureReflectComponent", root, "one: TextureTarget"), cls("StaticMeshComponent", root, "things: Materials");
        words.Structure("Painted", "name: ParameterName one: ParameterValue"), cls("MaterialInstanceConstant", root, "one: Parent list-Painted: TextureParameterValues");
        cls("GameEngine", root, "one: SceneCaptureReflectActorMaterial");
        cls("SeqAct_Gate", cls("SequenceObject", root, "text: ObjName"), "whole: AutoCloseCount CurrentCloseCount");
        const int32_t track = cls("InterpTrack", root, "");
        words.Structure("Point", "real: InVal Vector: OutVal ArriveTangent LeaveTangent byte: InterpMode"), words.Structure("Curve", "list-Point: Points byte: InterpMethod"), cls("InterpTrackSound", track, "Curve: VectorTrack");
        words.Structure("Played", "real: AnimPlayRate"), cls("InterpTrackAnimControl", track, "list-Played: AnimSeqs things: AnimSets");
        words.Structure("Meant", "one: TargetMaterial things: AffectedMaterialRefs"), cls("InterpTrackFloatMaterialParam", track, "one: Material list-Meant: Materials");
        cls("LensFlare", root, "byte: SourceDPG"), cls("ParticleSystemComponent", root, "flag: bIsViewRelevanceDirty");
        words.Structure("Space", "byte: IsValid"), words.Structure("Lit", "flag: bLit"), cls("ParticleSystem", root, "flag: bHasPhysics things: Emitters list-Lit: LODSettings reals: LODDistances Space: FixedRelativeBoundingBox");
        cls("ParticleSpriteEmitter", cls("ParticleEmitter", root, "flag: ConvertedModules bCookedOut things: LODLevels"), "");
        cls("ParticleLODLevel", root, "flag: bEnabled one: RequiredModule SpawnModule TypeDataModule EventGenerator things: Modules SpawningModules SpawnModules UpdateModules OrbitModules EventReceiverModules");
        const int32_t rule = cls("ParticleModule", root, "flag: bEnabled bSpawnModule bUpdateModule bFinalUpdateModule");
        cls("ParticleModuleRequired", rule, "one: Material whole: SubImages_Horizontal SubImages_Vertical"), cls("ParticleModuleSpawnPerUnit", cls("ParticleModuleSpawnBase", rule, ""), ""), cls("ParticleModuleOrbit", rule, "");
        cls("ParticleModuleEventGenerator", rule, ""), cls("ParticleModuleEventReceiverSpawn", cls("ParticleModuleEventReceiverBase", rule, ""), ""), cls("ParticleModuleCollision", rule, "flag: bApplyPhysics");
        cls("StaticMesh", root, ""), cls("ParticleModuleTypeDataMesh", cls("ParticleModuleTypeDataBase", rule, ""), "one: Mesh flag: bOverrideMaterial"), cls("FogVolumeDensityInfo", actor, "one: AutomaticMeshComponent");
        cls("InterpGroup", root, "things: InterpTracks GroupAnimSets");
        cls("DynamicLightEnvironmentComponent", root, "whole: NumVolumeVisibilitySamples"), cls("SkelControlBase", root, "flag: bEnableEaseInOut byte: BlendType");
        cls("Light", actor, "one: LightComponent"), cls("UberPostProcessEffect", root, "byte: SceneDPG real: SceneDesaturation");
        const int32_t lamp = cls("LightComponent", root, "flag: CastShadows CastStaticShadows CastDynamicShadows bForceDynamicLight UseDirectLightMap Channels: LightingChannels byte: LightAffectsClassification");
        cls("PointLightComponent", lamp, ""), cls("DominantPointLightComponent", lamp, "");
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor"), step = m.Import("Engine", "SequenceObject");
        Types t{ m, build, anything };
        Words words{ t, {} };
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        const char* const kSigns = " one: m_GSprite m_BSprite flag: m_Valid";
        cls("Sign", anything, "flag: HiddenEditor");
        cls("SHPickupStack", actor, kSigns), cls("SmashableActor", actor, "byte: Version"), cls("ActionPoint2", actor, "whole: m_Version");
        words.Structure("Glass", "one: m_MeshNormal m_EffectGfx m_EffectSfx"), words.Structure("Hard", "whole: m_Durability"), cls("BreakableGlass", actor, "Glass: m_Assets Hard: m_Settings whole: m_Durability" + std::string(kSigns));
        cls("SHUVLightActor", actor, ""), cls("SHMaterialModifyingVolume", actor, "");
        cls("SHGameInfo", actor, "one: SHSpecialEffects"), cls("SHSpecialEffectsManager", anything, "things: UVLightActors SHRainOcclusionActors SHMaterialModifyingVolumes one: SceneRainEffect");
        cls("SeqEvent_PawnDead", step, "flag: m_AlreadyUpdated m_PermanentKnockDown byte: m_DesiredPawnStatus"), cls("SeqAct_AIPawnFactory", step, "flag: m_AlreadyUpdated one: m_PawnClass byte: m_PawnType");
        cls("SeqAct_RemoteCamera", cls("SeqAct_StaticCamera", step, "byte: State PendingState"), "things: RemoteCameras real: AutoCycleDelayElapsed"), cls("Watching", anything, "flag: bIsActive");
        words.Structure("Before", "real: Near Far Low High"), words.Structure("Now", "real: Near Angle Far High Low"), cls("SeqCond_PlayerInRange", step, "whole: VersionNum Before: Range Now: RangeNew byte: DirectionSpecifier flag: IgnoreFlashlight");
        words.Structure("Seen", "real: m_DistToActor"), cls("SeqEvent_LineOfSight", step, "Seen: m_Data real: m_SqrDistToActor");
        words.Structure("Given", "one: m_ItemDef"), cls("SeqAct_AddInventory_Weapon", cls("SeqAct_AddInventory", step, "Given: m_Data"), "");
        cls("InstancedComponent", anything, "flag: bNotInitialized");
        words.Structure("Segment", "real: m_Extent"), cls("SocketData_WeaponDamageModel", anything, "whole: m_Version list-Segment: m_Segments");
        return m.Finish();
    }

    struct Test
    {
        ScriptProgram& program;
        ObjectWorld world{ program };
        ScriptMachine machine{ program, world };
        EngineState state{};
        int made = 0;

        auto make(const std::u16string& cls) -> ScriptObject&
        {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(cls.find(u'.') == cls.npos ? u"Engine." + cls : cls), u"Things.thing" + std::u16string(number.begin(), number.end()));
        }
        template <class T> auto of(ScriptObject& o, const char16_t* n) -> T& { return Field<T>(machine, o, n); }
        auto in(ScriptObject& o, const char16_t* n) -> ScriptObject*& { return of<ScriptObject*>(o, n); }
        auto yes(ScriptObject& o, const char16_t* n) -> bool& { return of<bool>(o, n); }
        auto real(ScriptObject& o, const char16_t* n) -> float& { return of<float>(o, n); }
        auto whole(ScriptObject& o, const char16_t* n) -> int32_t& { return of<int32_t>(o, n); }
        auto byte(ScriptObject& o, const char16_t* n) -> uint8_t& { return of<uint8_t>(o, n); }
        auto list(ScriptObject& o, const char16_t* n) -> ScriptArray& { return of<ScriptArray>(o, n); }
        auto things(ScriptObject& o, const char16_t* n) -> std::vector<ScriptObject*>
        {
            const ScriptArray& all = list(o, n);
            return { reinterpret_cast<ScriptObject**>(all.data), reinterpret_cast<ScriptObject**>(all.data) + all.count };
        }
        auto more(ScriptObject& o, const char16_t* n) -> Members // one more entry of a list of structures
        {
            ScriptArray& all = list(o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            return InList(machine, o, n, all, all.count - 1);
        }
        template <class T> void put(ScriptObject& o, const char16_t* n, const T& what)
        {
            ScriptArray& all = list(o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            reinterpret_cast<T*>(all.data)[all.count - 1] = what;
        }
        auto loaded(ScriptObject& o) -> ScriptObject& { return ThingLoaded(machine, o, &state), o; }
        using All = std::vector<ScriptObject*>;

        void Actors()
        {
            ScriptObject &info = make(u"WorldInfo"), &first = make(u"LevelStreaming"), &always = make(u"LevelStreamingAlwaysLoaded"), &last = make(u"LevelStreaming"), &too = make(u"LevelStreamingAlwaysLoaded");
            for (ScriptObject* o : { &first, &always, &last, &too })
                put(info, u"StreamingLevels", o);
            const auto less = [&](ScriptObject& o, const char16_t* n) -> float& { return Inside(machine, o, n).Get<float>(u"Scene_Desaturation"); };
            less(info, u"DefaultPostProcessSettings") = 3;
            Expect(things(loaded(info), u"StreamingLevels") == All{ &always, &too, &first, &last } && less(info, u"DefaultPostProcessSettings") == 1, "parts of a level that are always there come first");
            Expect(yes(info, u"bBlockActors"), "the world is solid");
            ScriptObject &fog = make(u"FogVolumeDensityInfo"), &density = make(u"Object"), &body = make(u"StaticMeshComponent"), &second = make(u"StaticMeshComponent");
            for (ScriptObject* o : { static_cast<ScriptObject*>(nullptr), &density, &body, &second })
                put(fog, u"Components", o);
            in(fog, u"AutomaticMeshComponent") = &body;
            Expect(things(loaded(fog), u"Components").size() == 4, "fog with a body");
            in(fog, u"AutomaticMeshComponent") = nullptr;
            Expect(things(loaded(fog), u"Components") == All{ nullptr, &density, &second }, "one mesh is taken from fog that has none of its own");
            ScriptObject &flare = make(u"LensFlare"), &effect = make(u"ParticleSystemComponent");
            byte(flare, u"SourceDPG") = 3;
            Expect(byte(loaded(flare), u"SourceDPG") == 1 && yes(loaded(effect), u"bIsViewRelevanceDirty"), "a flare is drawn with the world, and the materials of an effect are looked at anew");
            ScriptObject &grey = make(u"PostProcessVolume"), &camera = make(u"CameraActor");
            less(grey, u"Settings") = -1, yes(camera, u"bCamOverridePostProcess") = true;
            Expect(less(loaded(grey), u"Settings") == 0 && real(loaded(camera), u"CamOverridePostProcessAlpha") == 1 && !yes(camera, u"bCamOverridePostProcess"), "how grey a picture is");
            real(camera, u"CamOverridePostProcessAlpha") = 0.5f;
            Expect(real(loaded(camera), u"CamOverridePostProcessAlpha") == 0.5f, "a camera is only changed once");
            ScriptObject &way = make(u"SplineActor"), &line = make(u"Object");
            more(way, u"Connections").Get<ScriptObject*>(u"SplineComponent") = &line, more(way, u"Connections");
            Expect(things(loaded(way), u"Components") == All{ &line }, "the lines of a way");

            ScriptObject &old = make(u"SHGame.SmashableActor"), &point = make(u"SHGame.ActionPoint2"), &pane = make(u"SHGame.BreakableGlass"), &good = make(u"SHGame.Sign"), &bad = make(u"SHGame.Sign");
            byte(loaded(old), u"Version")++, loaded(old), loaded(point);
            Expect(byte(old, u"Version") == 2 && whole(point, u"m_Version") == 2, "old things become new ones");
            in(pane, u"m_GSprite") = &good, in(pane, u"m_BSprite") = &bad, Inside(machine, pane, u"m_Settings").Get<int32_t>(u"m_Durability") = 7;
            Expect(!yes(loaded(pane), u"m_Valid") && yes(good, u"HiddenEditor") && !yes(bad, u"HiddenEditor") && whole(pane, u"m_Durability") == 7, "glass that is made of nothing");
            for (const char16_t* n : { u"m_MeshNormal", u"m_EffectGfx", u"m_EffectSfx" })
                Inside(machine, pane, u"m_Assets").Get<ScriptObject*>(n) = &line;
            Expect(yes(loaded(pane), u"m_Valid") && !yes(good, u"HiddenEditor") && yes(bad, u"HiddenEditor"), "and of something");
            ScriptObject& heap = make(u"SHGame.SHPickupStack");
            yes(heap, u"m_Valid") = true;
            Expect(!yes(loaded(heap), u"m_Valid"), "a stack of nothing");
        }

        void Ground()
        {
            ScriptObject &ground = make(u"Terrain"), &seen = make(u"TerrainComponent"), &hole = make(u"TerrainComponent"), &other = make(u"Object"), &made_of = make(u"Object");
            for (ScriptObject* o : { &seen, &other, &hole })
                put(ground, u"Components", o);
            put(ground, u"TerrainComponents", &seen), put(ground, u"TerrainComponents", static_cast<ScriptObject*>(nullptr)), put(ground, u"TerrainComponents", &hole);
            whole(ground, u"NumVerticesX") = 5, whole(ground, u"NumVerticesY") = 3, whole(ground, u"MaxTesselationLevel") = 2;
            for (int32_t i = 0; i < 15; i++)
                put(ground, u"InfoData", uint8_t(i % 5 >= 2 || i == 1));
            for (ScriptObject* o : { &seen, &hole })
                whole(*o, u"SectionSizeX") = whole(*o, u"SectionSizeY") = 1;
            whole(hole, u"SectionBaseX") = 2, whole(hole, u"SectionBaseY") = 1;
            yes(ground, u"bCastShadow") = yes(ground, u"bBlockRigidBody") = yes(hole, u"bCastDynamicShadow") = true, in(ground, u"TerrainPhysMaterialOverride") = &made_of;
            Inside(machine, ground, u"LightingChannels").Get<bool>(u"Static") = true;
            loaded(ground);
            Expect(things(ground, u"Components") == All{ &other } && things(ground, u"TerrainComponents") == All{ &seen, nullptr, nullptr } && whole(ground, u"CollisionTesselationLevel") == 2, "ground without its holes");
            Expect(yes(seen, u"CastShadow") && yes(seen, u"BlockRigidBody") && !yes(hole, u"bCastDynamicShadow") && in(seen, u"PhysMaterialOverride") == &made_of && Inside(machine, seen, u"LightingChannels").Get<bool>(u"Static"), "its pieces are like it");
            whole(seen, u"SectionBaseX") = 90, ResizeArray(ElementOf(machine, ground, u"InfoData"), list(ground, u"InfoData"), 3);
            bool refused = false;
            try { loaded(ground); } catch (const ScriptError&) { refused = true; }
            Expect(refused, "a piece outside of the ground");
        }

        void Effects()
        {
            ScriptObject &lamp = make(u"SHGame.SHUVLightActor"), &volume = make(u"SHGame.SHMaterialModifyingVolume"), &level = make(u"Object"), &info = make(u"WorldInfo"), &game = make(u"SHGame.SHGameInfo"), &effects = make(u"SHGame.SHSpecialEffectsManager");
            in(lamp, u"Outer") = in(volume, u"Outer") = &level;
            Expect((loaded(lamp), true), "a lamp while nobody plays");
            state.playing = true, state.levels.emplace_back().actors = { &info };
            Expect((loaded(lamp), true), "or before the game's own object is there");
            in(info, u"Game") = &game, in(game, u"SHSpecialEffects") = &effects;
            loaded(lamp), loaded(volume), in(lamp, u"Outer") = nullptr, loaded(lamp);
            Expect(things(effects, u"UVLightActors") == All{ &lamp } && things(effects, u"SHMaterialModifyingVolumes") == All{ &volume } && list(effects, u"SHRainOcclusionActors").count == 0, "the effects know their lamps and places");

            ScriptObject &mirror = make(u"SceneCaptureReflectActor"), &capture = make(u"SceneCaptureReflectComponent"), &glass = make(u"StaticMeshComponent"), &picture = make(u"Object"), &usual = make(u"Object");
            in(mirror, u"SceneCapture") = &capture, in(mirror, u"StaticMesh") = &glass, in(capture, u"TextureTarget") = &picture, state.transient = &level;
            Expect(!in(loaded(mirror), u"ReflectMaterialInst"), "a mirror without an engine");
            in(*(state.engine = &make(u"GameEngine")), u"SceneCaptureReflectActorMaterial") = &usual;
            ScriptObject* const shows = in(loaded(mirror), u"ReflectMaterialInst");
            Expect(shows && in(*shows, u"Parent") == &usual && things(glass, u"Materials") == All{ shows }, "a mirror has a material of its own");
            const ScriptArray& values = list(*shows, u"TextureParameterValues");
            Expect(values.count == 1 && InList(machine, *shows, u"TextureParameterValues", values, 0).Get<ScriptObject*>(u"ParameterValue") == &picture, "with what it sees");
            Expect(in(loaded(mirror), u"ReflectMaterialInst") == shows && list(glass, u"Materials").count == 1, "and only one");
            ScriptObject& effect = make(u"UberPostProcessEffect");
            real(effect, u"SceneDesaturation") = 0.25f;
            Expect(real(loaded(effect), u"SceneDesaturation") == 0.25f && byte(effect, u"SceneDPG") == 4, "a step of the picture");
        }

        void Films()
        {
            ScriptObject &sound = make(u"InterpTrackSound"), &moves = make(u"InterpTrackAnimControl"), &paints = make(u"InterpTrackFloatMaterialParam"), &group = make(u"InterpGroup"), &paint = make(u"Object"), &walk = make(u"Object"), &run = make(u"Object");
            loaded(loaded(sound));
            const Members curve = Inside(machine, sound, u"VectorTrack");
            Expect(curve.Get<ScriptArray>(u"Points").count == 1 && curve.InList(u"Points", 0).Get<Vector>(u"OutVal").y == 1, "a sound is as loud as it is");
            more(moves, u"AnimSeqs"), more(moves, u"AnimSeqs").Get<float>(u"AnimPlayRate") = 0.5f, loaded(moves);
            Expect(InList(machine, moves, u"AnimSeqs", list(moves, u"AnimSeqs"), 0).Get<float>(u"AnimPlayRate") == 1 && InList(machine, moves, u"AnimSeqs", list(moves, u"AnimSeqs"), 1).Get<float>(u"AnimPlayRate") == 0.5f, "nothing plays without a speed");
            Expect(list(loaded(paints), u"Materials").count == 0, "a track without a material");
            in(paints, u"Material") = &paint;
            Expect(list(loaded(paints), u"Materials").count == 1 && InList(machine, paints, u"Materials", list(paints, u"Materials"), 0).Get<ScriptObject*>(u"TargetMaterial") == &paint, "one with it");
            put(group, u"GroupAnimSets", &walk), put(moves, u"AnimSets", &walk), put(moves, u"AnimSets", &run);
            for (ScriptObject* o : { static_cast<ScriptObject*>(nullptr), &sound, &moves })
                put(group, u"InterpTracks", o);
            Expect(things(loaded(group), u"InterpTracks") == All{ &sound, &moves } && things(group, u"GroupAnimSets") == All{ &walk, &run } && list(moves, u"AnimSets").count == 0, "animations belong to the whole group");
        }

        void Lamps()
        {
            ScriptObject &actor = make(u"Light"), &lamp = make(u"PointLightComponent"), &sun = make(u"DominantPointLightComponent");
            yes(lamp, u"bForceDynamicLight") = yes(sun, u"bForceDynamicLight") = true, byte(lamp, u"LightAffectsClassification") = 9;
            Expect(yes(loaded(lamp), u"bForceDynamicLight") && !yes(loaded(sun), u"bForceDynamicLight") && byte(lamp, u"LightAffectsClassification") == 9, "which lamps may be made to move");
            in(lamp, u"Outer") = &actor, in(actor, u"LightComponent") = &lamp;
            Expect(byte(loaded(lamp), u"LightAffectsClassification") == 0, "a lamp of no kind");
            const Members channels = Inside(machine, lamp, u"LightingChannels");
            const auto kind = [&](bool stored, bool moving, bool both, bool level, bool people) {
                yes(lamp, u"CastShadows") = true, yes(lamp, u"bForceDynamicLight") = false, yes(lamp, u"CastStaticShadows") = stored, yes(lamp, u"CastDynamicShadows") = moving, yes(lamp, u"UseDirectLightMap") = both;
                channels.Get<bool>(u"BSP") = channels.Get<bool>(u"Static") = level, channels.Get<bool>(u"Dynamic") = people;
                return byte(loaded(lamp), u"LightAffectsClassification");
            };
            Expect(kind(false, true, false, false, true) == 1 && kind(true, false, true, true, false) == 2 && kind(true, true, false, true, true) == 3 && kind(true, false, false, true, false) == 0, "for people, for the level, for both");
            yes(actor, u"bHardAttach") = true;
            Expect(kind(true, false, false, true, false) == 2 && kind(true, false, true, true, false) == 0, "one that is held");
            ScriptObject &around = make(u"DynamicLightEnvironmentComponent"), &bends = make(u"SkelControlBase");
            whole(around, u"NumVolumeVisibilitySamples") = 9, yes(bends, u"bEnableEaseInOut") = true;
            Expect(whole(loaded(around), u"NumVolumeVisibilitySamples") == 4 && byte(loaded(bends), u"BlendType") == 1 && !yes(bends, u"bEnableEaseInOut"), "light around things, and how a bone starts to bend");
        }

        void Steps()
        {
            ScriptObject &gate = make(u"SeqAct_Gate"), &dead = make(u"SHGame.SeqEvent_PawnDead"), &enemy = make(u"SHGame.SeqAct_AIPawnFactory"), &camera = make(u"SHGame.SeqAct_RemoteCamera"), &watching = make(u"SHGame.Watching");
            whole(gate, u"AutoCloseCount") = 3, yes(dead, u"m_PermanentKnockDown") = true;
            Expect(whole(loaded(gate), u"CurrentCloseCount") == 3, "how often a gate may be passed");
            Expect(byte(loaded(dead), u"m_DesiredPawnStatus") == 2 && yes(dead, u"m_AlreadyUpdated") && of<std::u16string>(dead, u"ObjName").starts_with(u"Pawn"), "who is dead");
            byte(dead, u"m_DesiredPawnStatus") = 1;
            Expect(byte(loaded(dead), u"m_DesiredPawnStatus") == 1, "only once");
            byte(enemy, u"m_PawnType") = 5;
            Expect(byte(loaded(enemy), u"m_PawnType") == 0 && yes(enemy, u"m_AlreadyUpdated"), "an enemy of no kind");
            yes(enemy, u"m_AlreadyUpdated") = false, in(enemy, u"m_PawnClass") = &gate;
            bool refused = false;
            try { loaded(enemy); } catch (const NotWritten&) { refused = true; }
            Expect(refused, "an old one that has a kind");
            byte(camera, u"State") = 4, yes(watching, u"bIsActive") = true, put(camera, u"RemoteCameras", static_cast<ScriptObject*>(nullptr)), put(camera, u"RemoteCameras", &watching), real(camera, u"AutoCycleDelayElapsed") = 2;
            Expect(byte(loaded(camera), u"State") == 0 && !yes(watching, u"bIsActive") && real(camera, u"AutoCycleDelayElapsed") == 0, "no camera watches yet");

            ScriptObject &near_by = make(u"SHGame.SeqCond_PlayerInRange"), &sight = make(u"SHGame.SeqEvent_LineOfSight"), &gives = make(u"SHGame.SeqAct_AddInventory_Weapon"), &part = make(u"SHGame.InstancedComponent"), &wears = make(u"SHGame.SocketData_WeaponDamageModel");
            const Members before = Inside(machine, near_by, u"Range"), now = Inside(machine, near_by, u"RangeNew");
            before.Get<float>(u"Near") = 1, before.Get<float>(u"Far") = 2, before.Get<float>(u"Low") = 3, before.Get<float>(u"High") = 4, yes(near_by, u"IgnoreFlashlight") = true;
            Expect(whole(loaded(near_by), u"VersionNum") == 2 && byte(near_by, u"DirectionSpecifier") == 1 && now.Get<float>(u"Angle") == 360 && now.Get<float>(u"Far") == 2 && now.Get<float>(u"High") == 4 && now.Get<float>(u"Low") == 3, "how near is near");
            Inside(machine, sight, u"m_Data").Get<float>(u"m_DistToActor") = 5;
            Expect(real(loaded(sight), u"m_SqrDistToActor") == 25 && yes(loaded(part), u"bNotInitialized") && (loaded(gives), true), "how far one sees");
            for (const float extent : { 0.5f, 5.0f, 5000.0f })
                more(wears, u"m_Segments").Get<float>(u"m_Extent") = extent;
            const auto extent = [&](int32_t i) { return InList(machine, wears, u"m_Segments", list(wears, u"m_Segments"), i).Get<float>(u"m_Extent"); };
            Expect(whole(loaded(wears), u"m_Version") == 1 && extent(0) == 1 && extent(1) == 5 && extent(2) == 1000, "how a weapon wears off");
        }

        void Particles()
        {
            const auto rule = [&](const char16_t* kind, bool at_start, bool in_time) -> ScriptObject& {
                ScriptObject& r = make(u"ParticleModule" + std::u16string(kind));
                return yes(r, u"bSpawnModule") = at_start, yes(r, u"bUpdateModule") = in_time, r;
            };
            ScriptObject &emitter = make(u"ParticleSpriteEmitter"), &level = make(u"ParticleLODLevel"), &needs = rule(u"Required", false, false), &spawn = rule(u"", false, false);
            ScriptObject &first = rule(u"", true, false), &both = rule(u"Orbit", true, true), &last = rule(u"", false, false), &more = rule(u"SpawnPerUnit", false, false), &tells = rule(u"EventGenerator", true, false);
            ScriptObject &hears = rule(u"EventReceiverSpawn", false, false), &kind = rule(u"TypeDataMesh", false, false), &hits = rule(u"Collision", false, false);
            yes(last, u"bFinalUpdateModule") = true, yes(hits, u"bApplyPhysics") = true;
            in(level, u"Outer") = &emitter, in(level, u"RequiredModule") = &needs, in(level, u"SpawnModule") = &spawn, yes(level, u"bEnabled") = true;
            for (ScriptObject* o : { &first, static_cast<ScriptObject*>(nullptr), &both, &last, &more, &tells, &hears, &kind, &hits })
                put(level, u"Modules", o);
            put(level, u"SpawnModules", &last), put(emitter, u"LODLevels", &level), put(emitter, u"LODLevels", static_cast<ScriptObject*>(nullptr));
            loaded(emitter);
            Expect(things(level, u"SpawnModules") == All{ &first, &both, &tells } && things(level, u"UpdateModules") == All{ &both, &last } && things(level, u"OrbitModules") == All{ &both }, "what the rules of particles are for");
            Expect(things(level, u"SpawningModules") == All{ &more } && things(level, u"EventReceiverModules") == All{ &hears } && in(level, u"EventGenerator") == &tells && in(level, u"TypeDataModule") == &kind, "rules of their own kind");
            Expect(things(level, u"Modules") == All{ &tells, &first, &both, &last, &more, &hears, &hits } && yes(emitter, u"ConvertedModules"), "who tells comes first, and nothing is there in vain");

            ScriptObject &mesh = make(u"StaticMesh"), &look = make(u"Object");
            in(kind, u"Mesh") = &mesh;
            bool refused = false;
            try { loaded(emitter); } catch (const NotWritten&) { refused = true; }
            state.meshes[&mesh].parts.resize(1), state.meshes[&mesh].parts[0].material = &look;
            loaded(emitter);
            Expect(refused && in(needs, u"Material") == &look, "particles that are meshes look like them");

            ScriptObject &system = make(u"ParticleSystem"), &empty = make(u"ParticleSystem"), &old = make(u"ParticleEmitter"), &before = make(u"ParticleLODLevel");
            put(system, u"Emitters", &emitter), loaded(system), loaded(empty);
            const ScriptArray& away = list(system, u"LODDistances");
            Expect(away.count == 2 && reinterpret_cast<float*>(away.data)[1] == 2500 && list(system, u"LODSettings").count == 2 && list(empty, u"LODSettings").count == 1 && yes(system, u"bHasPhysics"), "how far away an effect is simpler");
            put(old, u"LODLevels", &before), refused = false;
            try { loaded(old); } catch (const NotWritten&) { refused = true; }
            Expect(refused, "particles of an old editor");
            yes(needs, u"bEnabled") = false, loaded(level), whole(needs, u"SubImages_Horizontal") = 0, whole(needs, u"SubImages_Vertical") = 3, loaded(needs);
            Expect(yes(needs, u"bEnabled") && whole(needs, u"SubImages_Horizontal") == 1 && whole(needs, u"SubImages_Vertical") == 3, "at least one part of a picture");
        }

        void Run() { Actors(), Ground(), Particles(), Effects(), Films(), Lamps(), Steps(); }
    };
}

int main()
{
    try
    {
        ScriptProgram program;
        std::string error;
        for (const auto& [name, data] : { std::pair{ u"Engine", Engine() }, std::pair{ u"SHGame", Game() } })
            if (auto package = Package::Parse(data, error); !package || !program.Add(name, std::move(*package), error))
                throw ScriptError(error);
        Test(program).Run();
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
