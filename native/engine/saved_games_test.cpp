// Saving the game: what things say about themselves, and the files that this goes into. On small packages made here (no game data). The comparison
// with the original is native/parity/saves_parity.inl; things that lie in the level are in pickups_test.cpp.

#include "player_turn.h"
#include "saved_games.h"
#include "sequences.h"
#include "test_words.h"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;
    using Texts = std::vector<std::u16string>;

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
        words.Usual(), words.Structure("QWord", "whole: A B"), words.Structure("Plane", "real: X Y Z W"), words.Structure("Matrix", "Plane: XPlane YPlane ZPlane WPlane");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer Class ObjectArchetype", root);
        const int32_t actor = cls("Actor", root, "Vector: Location Rotator: Rotation one: Owner CollisionComponent flag: bDeleteMe bCollideActors bBlockActors bWorldGeometry bCollideComplex bNoEncroachCheck bHidden bStatic bMovable bProjTarget parts: Components");
        words.Structure("Track", "one: TheSoundCue flag: bAutoPlay bPersistentAcrossLevels real: FadeInTime FadeInVolumeLevel FadeOutTime FadeOutVolumeLevel");
        cls("WorldInfo", actor, "one: Game ControllerList things: StreamingLevels Track: CurrentMusicTrack"), cls("Pawn", actor, "one: Controller Mesh CylinderComponent whole: Health");
        cls("PlayerController", cls("Controller", actor, "one: Pawn NextController"), "");
        words.Structure("Bounds", "Vector: Origin BoxExtent real: SphereRadius");
        cls("CylinderComponent", cls("PrimitiveComponent", root, "one: Owner flag: bAttached"), "real: CollisionRadius CollisionHeight flag: CollideActors BlockActors BlockZeroExtent BlockNonZeroExtent AlwaysCheckCollision Matrix: LocalToWorld Bounds: Bounds one: PhysMaterialOverride");
        cls("NavigationPoint", actor, "one: CylinderComponent"), cls("LevelStreamingVolume", actor, "flag: bDisabled"), cls("SkeletalMeshComponent", root, "one: SkeletalMesh"), cls("SoundCue", root, "name: SoundClass");
        cls("LevelStreaming", root, "name: PackageName one: LoadedLevel flag: bShouldBeVisible bShouldBeLoaded bIsVisible"), cls("GameEngine", root, "things: GamePlayers one: DefaultPhysMaterial"), cls("LocalPlayer", root, "one: ViewportClient");
        words.Structure("VariableLink", "things: LinkedVariables"), words.Structure("OutputLink", "flag: bHasImpulse bDisabled");
        const int32_t variable = cls("SequenceVariable", root, "name: VarName"), op = cls("SequenceOp", root, "one: ParentSequence list-VariableLink: VariableLinks list-OutputLink: OutputLinks");
        cls("SeqVar_Bool", variable, "whole: bValue"), cls("SeqVar_Int", variable, "whole: IntValue"), cls("SeqVar_Float", variable, "real: FloatValue"), cls("SeqVar_String", variable, "text: StrValue"), cls("SeqVar_Object", variable, "one: ObjValue");
        cls("Sequence", op, "things: SequenceObjects NestedSequences"), cls("SequenceEvent", op, "whole: TriggerCount MaxTriggerCount");
        return m.Finish();
    }

    // The classes of a package that have a function Save
    struct Savers
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        Savers()
        {
            for (const char* name : { "Vector", "Rotator", "QWord" })
                words.structures[name] = m.Import("Engine", name);
        }
        int32_t cls(const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent ? parent : t.anything, words(members)); }
        int32_t saves(const char* name, int32_t parent, const std::string& members, std::vector<Task> more = {})
        {
            more.push_back({ "Save", "one: Data", "" });
            return With(m, build, words, name, parent ? parent : t.anything, members, std::move(more));
        }
    };

    std::vector<uint8_t> Game()
    {
        Savers s;
        Words& words = s.words;
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return s.cls(name, parent, members); };
        const int32_t actor = s.m.Import("Engine", "Actor"), step = s.m.Import("Engine", "SequenceOp"), data = cls("SHGameSaveDataContainer", 0, "texts: RequiredPackages");
        // Things in the levels
        const int32_t entity = s.saves("EntityBase", actor, "flag: m_IsEnabled one: m_MapComponent", { { "BeforeSave", "", "" } }), of_entity = cls("EntityBaseSaveData", data, "flag: m_IsEnabled m_IsVisibleOnMap");
        cls("SHMapComponent", 0, "byte: Visibility flag: bIsExplored");
        for (const char* quiet : { "ActionPoint", "HiddenSoundObject", "TalkPrompt" })
            s.saves(quiet, entity, "");
        s.saves("ActionPoint2", entity, "whole: m_ActiveCompIndex"), cls("ActionPoint2SaveData", of_entity, "whole: m_ActiveCompIndex");
        s.saves("BreakableGlass", entity, "whole: m_Durability"), cls("BreakableGlassSaveData", of_entity, "whole: m_Durability");
        s.saves("PushableObject", entity, ""), cls("PushableObjectSaveData", of_entity, "Vector: m_Location Rotator: m_Rotation");
        s.saves("Radio", entity, "byte: InternalState whole: CurrentTrackIndex CurrentTrackListIndex wholes: TrackList TrackList2"), cls("RadioSaveData", of_entity, "byte: InternalState whole: CurrentTrackIndex CurrentTrackListIndex");
        s.saves("SmashableActor", entity, "real: AnimStartTime whole: CurrentSmashStep byte: State"), cls("SmashableActorSaveData", data, "real: AnimStartTime whole: CurrentSmashStep State");
        s.saves("SHDamageVolume", actor, "flag: m_Enabled whole: m_DmgAccum"), cls("SHDamageVolumeSaveData", data, "flag: m_Enabled whole: m_DmgAccum");
        s.saves("SHTriggerVolume", actor, "flag: m_Enabled"), cls("SHTriggerVolumeSaveData", data, "flag: m_Enabled");
        s.saves("SeqAct_AIPawnFactory", step, "flag: m_Spawned"), cls("AIPawnFactorySaveData", data, "flag: m_Spawned"), cls("SeqEvent_SavedVariable", s.m.Import("Engine", "SequenceEvent"), "");
        // People, and what they carry
        words.Structure("Bits", "whole: High Low");
        std::vector<Member> of_pawn = words("Bits: m_PawnState text: m_PrerequisityForLoad things: m_MyNamedVariables flag: m_ReadyToDestroy m_CountIntoStatistics");
        of_pawn.push_back({ "m_PawnStateData", "ObjectProperty", 0, s.t.anything, 0, 64 });
        const int32_t pawn = s.m.Add("Class", "SHPawn", 0);
        std::vector<Member> given = words("one: Data");
        given[0].flags |= kParameter;
        const int32_t save = s.build.Add(pawn, "Save", 0, kDefined | kNative, given, nullptr).object;
        s.m.PutName(s.m.Data(s.build.AddClass("SHPawn", s.m.Import("Engine", "Pawn"), of_pawn, { { "Save", save } }, 0, "None", pawn).defaults), "None");
        cls("SHPawnSaveData", data, "whole: Version Vector: Location Rotator: Rotation text: ModelName real: Health flag: PlayerPawn CountIntoStatistics text: PawnClassName byte: EnemySetting InitialState things: m_MyNamedVariables text: PawnArchetype");
        cls("SHAIController", s.m.Import("Engine", "Controller"), "one: m_BrainWrapper"), cls("SHPlayerController", s.m.Import("Engine", "PlayerController"), "");
        words.Structure("ItemData", "text: m_ID"), cls("Definition", 0, "ItemData: m_Data");
        const int32_t item = cls("SHInventory", 0, "one: m_Definition m_Mesh whole: m_Flags"), gadget = cls("SHInventory_Gadget", item, "flag: m_Enabled");
        cls("SHInventory_Weapon", item, "one: m_WeaponSpec whole: m_Ammo"), cls("SHInventory_Ammo", item, "one: m_AmmoDef"), cls("SHInventory_Puzzle", item, ""), cls("SHInventory_Medikit", item, "one: m_MedikitDef"), cls("SHInventory_GadgetFlashUV", gadget, "byte: LightState");
        words.Structure("Slot", "one: m_Item whole: m_Amount"), words.Structure("Point", "one: m_Item"), words.Structure("InventorySlotSaveData", "one: m_Class whole: m_Flags text: m_ResCommon m_ResSpecific whole: m_ItemData flag: m_Enabled whole: m_Amount");
        s.saves("SHInventoryManager", 0, "one: m_Controller m_Hidden list-Slot: m_Slots", { { "BeforeSave", "", "" } }), cls("SHInventoryManagerSaveData", data, "list-InventorySlotSaveData: m_Slots whole: m_Hidden");
        s.saves("SHInventoryController", 0, "one: m_Pawn list-Point: m_AttachPoints"), cls("SHInventoryControllerSaveData", data, "texts: m_ItemID");
        s.saves("SHPickup", actor, "one: m_Item", { { "BeforeSave", "", "" } }), cls("SHPickupSaveData", data, "");
        words.Structure("Record", "text: m_ItemID things: m_AnimSets"), cls("Cache", 0, "list-Record: m_ItemRecords");
        // The diary
        words.Structure("Pages", "whole: PageIdx"), words.Structure("Mystery", "name: Identifier names: Tags"), words.Structure("Tip", "name: BriefTextID FullTextID"),
            words.Structure("Task", "name: TitleId TextID byte: LifeSpan whole: Count MaxCount flag: bEasy bNormal bHard byte: State"), words.Structure("Puzzle", "text: Identifier Data"), words.Structure("Table", "reals: Profile");
        s.saves("Mysteries", 0, "Pages: VisiblePages list-Mystery: Records"), cls("MysteriesSaveData", data, "whole: FirstPage texts: Records Tags");
        s.saves("Notes", 0, "Pages: VisiblePages names: Records"), cls("NotesSaveData", data, "whole: FirstPage texts: Records");
        s.saves("Tips", 0, "Pages: VisiblePages list-Tip: Records"), cls("TipsSaveData", data, "whole: FirstPage texts: BriefTexts FullTexts");
        s.saves("Objectives", 0, "Pages: VisiblePages list-Task: Records"), cls("ObjectivesSaveData", data, "whole: FirstPage texts: Titles Texts wholes: LifeSpans Count MaxCount Easy Normal Hard States");
        s.saves("PsychoProfile", 0, "Table: TheTable"), cls("PsychoProfileSaveData", data, "reals: Profile"), s.saves("PuzzleManager", 0, "list-Puzzle: Store"), cls("PuzzleSaveData", data, "texts: Identifiers Data");
        s.saves("RichPresenceManager", 0, "whole: m_LocationVal m_ActivityVal real: m_ActivityTime"), cls("RichPresenceManagerSaveData", data, "whole: m_Location m_Activity real: m_ActivityTime");
        // The map
        words.Structure("Guid", "whole: A B C D"), words.Structure("Vector2D", "real: X Y"), words.Structure("Color", "byte: B G R A"), words.Structure("Box", "Vector: Min Max byte: IsValid");
        words.Structure("MarkInfo", "Guid: ComponentID byte: DisplayIn Vector: Location one: Resource Vector2D: Scale byte: ZOrder real: Rotation Color: Color flag: bExplored bHidden bNeedsSave"), words.Structure("Marks", "list-MarkInfo: Infos things: Registered");
        words.Structure("AreaInfo", "Guid: VolumeID flag: bIsExplored Box: Boundaries one: Map byte: MapType name: MapBoundaries byte: ExploreType real: IconScale DirectionOffset"), words.Structure("Areas", "list-AreaInfo: Infos"),
            words.Structure("Collected", "list-Guid: Volumes text: Resource PathName names: Boundaries");
        words.Structure("MarkSaved", "Guid: ComponentID whole: DisplayIn Vector: Location text: Resource Vector2D: Scale byte: ZOrder real: Rotation Color: Color flag: bExplored bHidden"),
            words.Structure("AreaSaved", "Guid: VolumeID Box: Boundaries text: MapResource whole: MapType text: MapBoundaries whole: ExploreType real: IconScale DirectionOffset list-Guid: Components"), words.Structure("MapSaved", "list-Guid: Volumes text: Resource PathName texts: Boundaries");
        s.saves("SHMapWorker", 0, "Areas: Volumes Marks: Components list-Collected: CollectedMaps whole: FisrtTransientMapIndex"), s.saves("SHMap", 0, ""), cls("SHMapSaveData", data, "list-MapSaved: Maps list-AreaSaved: Volumes list-MarkSaved: Components");
        // The game
        words.Structure("Kind", "byte: Current"), cls("SHWorldState", 0, "Kind: WorldType"), words.Structure("Music", "flag: bMusicActive text: TheSoundCue flag: bAutoPlay bPersistentAcrossLevels real: FadeInTime FadeInVolumeLevel FadeOutTime FadeOutVolumeLevel");
        s.saves("SHGameInfo", actor, "one: SHSpecialEffects WorldState MapWorker whole: TownTravel wholes: AmbientSoundInfo texts: CurrentPawnClasses"), cls("SHGameInfoSaveData", data, "texts: PostprocessReferences Music: MusicTrackInfo wholes: AmbientSoundInfo texts: CurrentPawnClasses byte: WorldType whole: TownTravel");
        // Who keeps the list of all that is saved
        words.Structure("Entry", "one: Registrator Container"), words.Structure("Needs", "one: Obj things: Targets"), cls("SHGameSaveRegistrator", 0, "list-Entry: RegistredEntries list-Needs: RegistredDependenciesData");
        words.Structure("Waiting", "text: m_Level one: m_Save"), cls("LoadingSubsystem", 0, "list-Waiting: m_SaveDataForLoad");
        // Something that hears of it, and notes that
        std::vector<Member> kept = words("flag: Before After one: Given"), told = words("one: Data");
        const Builder::Class notes = s.build.AddClass("Notes_", actor, kept); // its functions need the numbers of these
        s.m.PutName(s.m.Data(notes.defaults), "None");
        const int32_t listener = s.m.Add("Class", "Listener", 0);
        told[0].flags |= kParameter;
        std::vector<Member> own;
        std::vector<std::pair<const char*, int32_t>> hears;
        for (const auto& [name, which] : { std::pair{ "BeforeSave", size_t(0) }, std::pair{ "AfterSave", size_t(1) } })
            hears.push_back({ name, s.build.Add(listener, name, 0, kDefined, {}, [&, which = which](Code& c, const std::vector<Member>&) { c.Do(Op::LetBool).Do(Op::BoolVariable).Variable(Op::InstanceVariable, kept[which].object).Do(Op::True).Do(Op::Return).Do(Op::Nothing); }).object });
        hears.push_back({ "Save", s.build.Add(listener, "Save", 0, kDefined, told, [&](Code& c, const std::vector<Member>& v) { c.Do(Op::Let).Variable(Op::InstanceVariable, kept[2].object).Variable(Op::LocalVariable, v[0].object).Do(Op::Return).Do(Op::Nothing); }).object });
        s.m.PutName(s.m.Data(s.build.AddClass("Listener", notes.object, own, hears, 0, "None", listener).defaults), "None");
        words.Structure("Pair", "whole: A B"), cls("AllKinds", cls("AllKindsBase", data, "whole: Last"), "whole: Number flag: Yes No real: Part name: Called text: Said Unsaid Pair: Two Same wholes: Some one: Thing byte: Small four: Four");
        cls("Nothing", 0, "");
        return s.m.Finish();
    }

    std::vector<uint8_t> Minds()
    {
        Savers s;
        s.cls("SHAIServiceMemory", 0, "things: m_Enemies m_MyEnemies"), s.cls("Wrapper", 0, "one: m_Services"), s.cls("Services", 0, "names: m_ServiceNameBackup things: m_ServiceBackup");
        return s.m.Finish();
    }

    std::vector<uint8_t> Pictures()
    {
        Savers s;
        s.words.Structure("OnView", "one: ProcessChain flag: Persistent"), s.cls("OurPostProcessManager", 0, "list-OnView: DesiredState one: KismetPostProcessChain"), s.cls("OurEngineViewportClient", 0, "one: PostProcessManager");
        return s.m.Finish();
    }

    // Reads a file as somebody would who knows only what the console writes
    struct File
    {
        const std::vector<std::byte>& bytes;
        size_t at = 0;
        int32_t Int()
        {
            uint32_t value = 0;
            for (int i = 0; i < 4; i++)
                value = value << 8 | uint32_t(bytes.at(at++));
            return int32_t(value);
        }
        int Byte() { return int(bytes.at(at++)); }
        float Float() { return std::bit_cast<float>(Int()); }
        std::u16string Text()
        {
            const int32_t length = Int();
            std::u16string text;
            for (int32_t i = 0; i < std::abs(length); i++)
            {
                const int high = length < 0 ? Byte() : 0;
                text += char16_t(high << 8 | Byte());
            }
            if (length == 0)
                return text;
            if (text.back() != u'\0')
                throw ScriptError("a text without an end");
            return text.substr(0, text.size() - 1);
        }
        bool Ended() const { return at == bytes.size(); }
    };
    struct Saved
    {
        std::u16string kind, thing;
        std::vector<std::pair<std::u16string, std::u16string>> values;
        const std::u16string* Of(const std::u16string& name) const
        {
            const auto found = std::ranges::find(values, name, &std::pair<std::u16string, std::u16string>::first);
            return found == values.end() ? nullptr : &found->second;
        }
        bool Is(const std::u16string& name, const std::u16string& value) const { return Of(name) && *Of(name) == value; }
    };
    struct Things
    {
        std::vector<Saved> all;
        Texts packages;
    };
    Things ReadThings(File& f)
    {
        Things things;
        const int32_t count = f.Int(), end = f.Int();
        for (int32_t i = 0; i < count; i++)
        {
            Saved one{ f.Text(), f.Text(), {} };
            for (int32_t k = f.Int(); k > 0; k--)
            {
                const std::u16string name = f.Text();
                if (f.Byte() != 0)
                    throw ScriptError("a variable that is one of several");
                one.values.push_back({ name, f.Text() });
            }
            things.all.push_back(std::move(one));
        }
        if (f.at != size_t(end))
            throw ScriptError("the things end somewhere else");
        for (int32_t k = f.Int(); k > 0; k--)
            things.packages.push_back(f.Text());
        return things;
    }

    struct Test
    {
        ScriptProgram& program;
        ObjectWorld world{ program };
        ScriptMachine machine{ program, world };
        EngineState state;
        ScriptObject *info = nullptr, *game = nullptr, *saves = nullptr, *player = nullptr, *hero = nullptr, *town = nullptr;
        int made = 0;

        explicit Test(ScriptProgram& p) : program(p)
        {
            RegisterSavedGames(machine, state);
            info = &make(u"Engine.WorldInfo", u"Main.Info"), town = &make(u"Nothing", u"Town.Level");
            state.levels.resize(2), state.levels[0].object = &make(u"Nothing", u"Main.Level"), state.levels[0].actors = { info }, state.levels[1].object = town, state.levels[1].actors = { nullptr };
            state.saves = &make(u"SHGameSaveRegistrator"), saves = state.saves, state.playing = true;
        }

        auto make(std::u16string cls, std::u16string path = {}) -> ScriptObject&
        {
            const std::string number = std::to_string(made++);
            if (path.empty())
                path = u"Town.thing" + std::u16string(number.begin(), number.end());
            return *world.Create(program.Find(cls.find(u'.') == std::u16string::npos ? u"SHGame." + cls : cls), path);
        }
        auto in(ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); }
        auto yes(ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); }
        auto real(ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); }
        auto whole(ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); }
        auto byte(ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); }
        auto place(ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); }
        auto turn(ScriptObject& o, const char16_t* n) -> Rotator& { return Field<Rotator>(machine, o, n); }
        auto text(ScriptObject& o, const char16_t* n) -> std::u16string& { return Field<std::u16string>(machine, o, n); }
        auto name(const char16_t* n) { return machine.NameFrom(n); }
        auto class_of(const char16_t* cls) -> ScriptObject*
        {
            const DefinitionId id = program.Find(std::u16string(u"SHGame.") + cls);
            return world.Refer(id.package, id.object);
        }
        template <class T>
        static auto put(const Members& of, const char16_t* n, const T& what)
        {
            ScriptArray& all = of.Get<ScriptArray>(n);
            InsertInArray(of.ElementOf(n), all, all.count, 1);
            reinterpret_cast<T*>(all.data)[all.count - 1] = what;
        }
        auto of(ScriptObject& o) { return Members(machine, *o.type, o.data); }
        static auto more(const Members& of, const char16_t* n)
        {
            ScriptArray& all = of.Get<ScriptArray>(n);
            InsertInArray(of.ElementOf(n), all, all.count, 1);
            return of.InList(n, all.count - 1);
        }
        auto texts(const Members& of, const char16_t* n)
        {
            const ScriptArray& all = of.Get<ScriptArray>(n);
            const auto* const first = reinterpret_cast<const std::u16string*>(all.data);
            return Texts(first, first + all.count);
        }
        auto texts(ScriptObject& o, const char16_t* n) { return texts(of(o), n); }
        auto numbers(ScriptObject& o, const char16_t* n)
        {
            const ScriptArray& all = Field<ScriptArray>(machine, o, n);
            const auto* const first = reinterpret_cast<const int32_t*>(all.data);
            return std::vector<int32_t>(first, first + all.count);
        }
        auto fails(const auto& what)
        {
            try
            {
                what();
            }
            catch (const ScriptError&)
            {
                return true;
            }
            return false;
        }
        void save(ScriptObject& thing, ScriptObject& data) { machine.Tell(thing, u"Save", &data); }
        auto saved(ScriptObject& thing, const char16_t* kind) -> ScriptObject&
        {
            ScriptObject& data = make(kind);
            return save(thing, data), data;
        }

        void Files()
        {
            SaveWriter out;
            out.Int(0x01020304), out.Float(1.0f), out.Text(u"Ab"), out.Text(u""), out.Text(u"\u0416a"), out.Change(0, 0x05060708), out.Byte(9);
            const std::vector<int> expected{ 5, 6, 7, 8, 0x3F, 0x80, 0, 0, 0, 0, 0, 3, 'A', 'b', 0, 0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFD, 4, 0x16, 0, 'a', 0, 0, 9 };
            std::vector<int> bytes;
            for (const std::byte b : out.Bytes())
                bytes.push_back(int(b));
            Expect(bytes == expected && out.Place() == expected.size(), "a file is as the console writes it");
            SaveWriter narrow;
            narrow.Text(u"\u00FF");
            Expect(narrow.Bytes().size() == 6, "a letter of one byte is one");
            ScriptObject& inside = make(u"Nothing", u"SHGame.Default__Nothing.Inside");
            in(inside, u"Outer") = world.Load(u"SHGame.Default__Nothing");
            const DefinitionId f = program.FindObject(u"SHGame.EntityBase.Save");
            Expect(f && PathOf(machine, &inside) == u"SHGame.Default__Nothing:Inside" && PathOf(machine, world.Refer(f.package, f.object)) == u"SHGame.EntityBase:Save", "the names of things inside of others");
            in(inside, u"Outer") = nullptr;
            Expect(fails([&] { PathOf(machine, &inside); }), "which know where they are");
        }

        void Entities()
        {
            ScriptObject &door = make(u"EntityBase"), &mark = make(u"SHMapComponent"), &around = make(u"PushableObject");
            yes(around, u"m_IsEnabled") = true, in(around, u"m_MapComponent") = &mark, place(around, u"Location") = { 1, 2, 3 }, turn(around, u"Rotation") = { 4, 5, 6 };
            ScriptObject& data = saved(around, u"PushableObjectSaveData");
            Expect(yes(data, u"m_IsEnabled") && !yes(data, u"m_IsVisibleOnMap") && place(data, u"m_Location").x == 1 && place(data, u"m_Location").z == 3 && turn(data, u"m_Rotation").yaw == 5, "something to be pushed, and where it is");
            const auto shown = [&](uint8_t seen, bool explored) { return byte(mark, u"Visibility") = seen, yes(mark, u"bIsExplored") = explored, yes(saved(around, u"PushableObjectSaveData"), u"m_IsVisibleOnMap"); };
            Expect(shown(1, true) && !shown(0, true) && !shown(1, false), "whether the map shows it");
            ScriptObject& other = make(u"RadioSaveData");
            save(around, other);
            machine.Tell(around, u"Save", static_cast<ScriptObject*>(nullptr));
            Expect(!yes(other, u"m_IsEnabled"), "but not into data of another kind");
            machine.Tell(door, u"BeforeSave");
            for (const char16_t* quiet : { u"ActionPoint", u"HiddenSoundObject", u"TalkPrompt" })
            {
                ScriptObject &one = make(quiet), &its = make(u"EntityBaseSaveData");
                yes(one, u"m_IsEnabled") = true, save(one, its);
                Expect(!yes(its, u"m_IsEnabled"), "some have nothing to say");
            }
            ScriptObject &point = make(u"ActionPoint2"), &glass = make(u"BreakableGlass"), &radio = make(u"Radio"), &smashed = make(u"SmashableActor");
            whole(point, u"m_ActiveCompIndex") = 7, whole(glass, u"m_Durability") = 8, yes(point, u"m_IsEnabled") = yes(glass, u"m_IsEnabled") = true;
            ScriptObject &of_point = saved(point, u"ActionPoint2SaveData"), &of_glass = saved(glass, u"BreakableGlassSaveData");
            Expect(whole(of_point, u"m_ActiveCompIndex") == 7 && whole(of_glass, u"m_Durability") == 8 && yes(of_point, u"m_IsEnabled") && yes(of_glass, u"m_IsEnabled"), "a place to act at and a pane");
            for (int i = 0; i < 5; i++)
                put(of(radio), i < 2 ? u"TrackList" : u"TrackList2", i);
            byte(radio, u"InternalState") = 3, whole(radio, u"CurrentTrackIndex") = 9;
            const auto track = [&](int32_t list, bool saving) { return state.saving = saving, whole(radio, u"CurrentTrackListIndex") = list, whole(saved(radio, u"RadioSaveData"), u"CurrentTrackIndex"); };
            Expect(track(0, true) == 9 && track(0, false) == 2 && track(1, false) == 3, "a radio goes on where it was; when its level goes it has played all");
            ScriptObject& of_radio = saved(radio, u"RadioSaveData");
            Expect(byte(of_radio, u"InternalState") == 3 && whole(of_radio, u"CurrentTrackListIndex") == 1, "and which it plays");
            real(smashed, u"AnimStartTime") = 1.5f, whole(smashed, u"CurrentSmashStep") = 2, byte(smashed, u"State") = 4;
            ScriptObject& of_smashed = saved(smashed, u"SmashableActorSaveData");
            Expect(real(of_smashed, u"AnimStartTime") == 1.5f && whole(of_smashed, u"CurrentSmashStep") == 2 && whole(of_smashed, u"State") == 4 && fails([&] { save(smashed, other); }), "something that breaks");

            ScriptObject &hurts = make(u"SHDamageVolume"), &hears = make(u"SHTriggerVolume"), &brings = make(u"SeqAct_AIPawnFactory"), &says = make(u"RichPresenceManager");
            yes(hurts, u"m_Enabled") = yes(hears, u"m_Enabled") = yes(brings, u"m_Spawned") = true, whole(hurts, u"m_DmgAccum") = 5, whole(says, u"m_LocationVal") = 1, whole(says, u"m_ActivityVal") = 2, real(says, u"m_ActivityTime") = 3;
            ScriptObject &of_hurts = saved(hurts, u"SHDamageVolumeSaveData"), &of_says = saved(says, u"RichPresenceManagerSaveData");
            Expect(yes(of_hurts, u"m_Enabled") && whole(of_hurts, u"m_DmgAccum") == 5 && yes(saved(hears, u"SHTriggerVolumeSaveData"), u"m_Enabled") && yes(saved(brings, u"AIPawnFactorySaveData"), u"m_Spawned"), "areas and steps");
            Expect(whole(of_says, u"m_Location") == 1 && whole(of_says, u"m_Activity") == 2 && real(of_says, u"m_ActivityTime") == 3, "what friends are told");
        }

        void Diary()
        {
            const auto page = [&](ScriptObject& part) -> ScriptObject& { return Inside(machine, part, u"VisiblePages").Get<int32_t>(u"PageIdx") = 6, part; };
            ScriptObject &mysteries = page(make(u"Mysteries")), &notes = page(make(u"Notes")), &tips = page(make(u"Tips")), &tasks = page(make(u"Objectives"));
            const Members first = more(of(mysteries), u"Records");
            first.Get<ScriptName>(u"Identifier") = name(u"Lost"), put(first, u"Tags", name(u"One")), put(first, u"Tags", name(u"Two"));
            more(of(mysteries), u"Records").Get<ScriptName>(u"Identifier") = name(u"Found");
            ScriptObject& of_mysteries = saved(mysteries, u"MysteriesSaveData");
            save(mysteries, of_mysteries);
            Expect(texts(of_mysteries, u"Records") == Texts{ u"Lost", u"Found" } && texts(of_mysteries, u"Tags") == Texts{ u"One,Two,", u"," } && whole(of_mysteries, u"FirstPage") == 6, "mysteries and what is known of them");
            put(of(notes), u"Records", name(u"Letter")), put(of(notes), u"Records", name(u"Map"));
            ScriptObject& of_notes = saved(notes, u"NotesSaveData");
            Expect(texts(of_notes, u"Records") == Texts{ u"Letter", u"Map" } && whole(of_notes, u"FirstPage") == 6, "notes");
            const Members tip = more(of(tips), u"Records");
            tip.Get<ScriptName>(u"BriefTextID") = name(u"Short"), tip.Get<ScriptName>(u"FullTextID") = name(u"Long");
            ScriptObject& of_tips = saved(tips, u"TipsSaveData");
            Expect(texts(of_tips, u"BriefTexts") == Texts{ u"Short" } && texts(of_tips, u"FullTexts") == Texts{ u"Long" } && whole(of_tips, u"FirstPage") == 6, "tips");
            const Members task = more(of(tasks), u"Records");
            task.Get<ScriptName>(u"TitleId") = name(u"Title"), task.Get<ScriptName>(u"TextID") = name(u"Text"), task.Get<uint8_t>(u"LifeSpan") = 1, task.Get<int32_t>(u"Count") = 2, task.Get<int32_t>(u"MaxCount") = 3, task.Get<bool>(u"bNormal") = true, task.Get<uint8_t>(u"State") = 4;
            more(of(tasks), u"Records").Get<bool>(u"bEasy") = true, InListOf(tasks, u"Records", 1).Get<bool>(u"bHard") = true;
            ScriptObject& of_tasks = saved(tasks, u"ObjectivesSaveData");
            using All = std::vector<int32_t>;
            Expect(texts(of_tasks, u"Titles") == Texts{ u"Title", u"None" } && texts(of_tasks, u"Texts") == Texts{ u"Text", u"None" } && whole(of_tasks, u"FirstPage") == 6, "tasks");
            Expect(numbers(of_tasks, u"LifeSpans") == All{ 1, 0 } && numbers(of_tasks, u"Count") == All{ 2, 0 } && numbers(of_tasks, u"MaxCount") == All{ 3, 0 } && numbers(of_tasks, u"Easy") == All{ 0, 1 } && numbers(of_tasks, u"Normal") == All{ 1, 0 } &&
                       numbers(of_tasks, u"Hard") == All{ 0, 1 } && numbers(of_tasks, u"States") == All{ 4, 0 },
                   "how far they are, and on which difficulty");

            ScriptObject &profile = make(u"PsychoProfile"), &puzzles = make(u"PuzzleManager");
            put(Inside(machine, profile, u"TheTable"), u"Profile", 2.5f);
            Expect(numbers(saved(profile, u"PsychoProfileSaveData"), u"Profile") == All{ std::bit_cast<int32_t>(2.5f) }, "how somebody plays");
            for (const auto& [id, data] : { std::pair{ u"Clock", u"12" }, std::pair{ u"New", u"" }, std::pair{ u"Safe", u"8" } })
            {
                const Members one = more(of(puzzles), u"Store");
                one.Get<std::u16string>(u"Identifier") = id, one.Get<std::u16string>(u"Data") = data;
            }
            ScriptObject& of_puzzles = saved(puzzles, u"PuzzleSaveData");
            save(puzzles, of_puzzles);
            Expect(texts(of_puzzles, u"Identifiers") == Texts{ u"Clock", u"Safe" } && texts(of_puzzles, u"Data") == Texts{ u"12", u"8" }, "puzzles that somebody has begun");
        }
        auto InListOf(ScriptObject& o, const char16_t* n, int32_t i) -> Members { return of(o).InList(n, i); }

        void Maps()
        {
            using Number = EngineState::MapNumber;
            ScriptObject &maps = make(u"SHMapWorker"), &sheet = make(u"Nothing", u"Maps.Sheet"), &page = make(u"SHMap");
            const Members marks = Inside(machine, maps, u"Components"), areas = Inside(machine, maps, u"Volumes");
            for (int32_t i = 0; i < 2; i++)
            {
                const Members mark = more(marks, u"Infos"), area = more(areas, u"Infos");
                mark.Get<Number>(u"ComponentID") = { i, 1, 1, 1 }, mark.Get<bool>(u"bNeedsSave") = mark.Get<bool>(u"bHidden") = i == 1, mark.Get<ScriptObject*>(u"Resource") = i ? &sheet : nullptr, mark.Get<uint8_t>(u"DisplayIn") = 2, mark.Get<uint8_t>(u"ZOrder") = 3, mark.Get<float>(u"Rotation") = 4;
                area.Get<Number>(u"VolumeID") = { i, 2, 2, 2 }, area.Get<bool>(u"bIsExplored") = i == 1, area.Get<ScriptObject*>(u"Map") = &sheet, area.Get<uint8_t>(u"MapType") = 5, area.Get<ScriptName>(u"MapBoundaries") = name(u"Edge"), area.Get<uint8_t>(u"ExploreType") = 6, area.Get<float>(u"IconScale") = 7,
                area.Inside(u"Boundaries").Get<Vector>(u"Max") = { 8, 8, 8 };
                const Members sheets = more(of(maps), u"CollectedMaps");
                sheets.Get<std::u16string>(u"Resource") = i ? u"Second" : u"First", put(sheets, u"Boundaries", name(u"North")), put(sheets, u"Volumes", Number{ i, 3, 3, 3 });
            }
            state.map_contents[Number{ 1, 2, 2, 2 }] = { { Number{ 1, 1, 1, 1 }, 1 }, { Number{ 9, 9, 9, 9 }, 0 } };
            whole(maps, u"FisrtTransientMapIndex") = 1;
            const auto good = [&](ScriptObject& data) {
                const Members mark = InListOf(data, u"Components", 0), area = InListOf(data, u"Volumes", 0), one = InListOf(data, u"Maps", 0);
                const auto count = [&](const char16_t* n) { return Field<ScriptArray>(machine, data, n).count; };
                return count(u"Components") == 1 && count(u"Volumes") == 1 && count(u"Maps") == 1 && mark.Get<Number>(u"ComponentID")[0] == 1 && mark.Get<std::u16string>(u"Resource") == u"Maps.Sheet" && mark.Get<int32_t>(u"DisplayIn") == 2 && mark.Get<uint8_t>(u"ZOrder") == 3 && mark.Get<float>(u"Rotation") == 4 &&
                       mark.Get<bool>(u"bHidden") && !mark.Get<bool>(u"bExplored") && area.Get<Number>(u"VolumeID")[0] == 1 && area.Get<std::u16string>(u"MapResource") == u"Maps.Sheet" && area.Get<int32_t>(u"MapType") == 5 && area.Get<std::u16string>(u"MapBoundaries") == u"Edge" && area.Get<int32_t>(u"ExploreType") == 6 &&
                       area.Get<float>(u"IconScale") == 7 && area.Inside(u"Boundaries").Get<Vector>(u"Max").x == 8 && area.Get<ScriptArray>(u"Components").count == 1 && one.Get<std::u16string>(u"Resource") == u"Second" && texts(one, u"Boundaries") == Texts{ u"North" } && one.Get<ScriptArray>(u"Volumes").count == 1;
            };
            Expect(good(saved(maps, u"SHMapSaveData")), "the maps of the player: marks, areas and sheets");
            in(*info, u"Game") = nullptr;
            Expect(Field<ScriptArray>(machine, saved(page, u"SHMapSaveData"), u"Maps").count == 0, "a page without a game has none");
            in(*info, u"Game") = game = &make(u"SHGameInfo", u"Main.Game"), in(*game, u"MapWorker") = &maps;
            Expect(good(saved(page, u"SHMapSaveData")), "with one it says the same");
            whole(maps, u"FisrtTransientMapIndex") = -1;
            Expect(fails([&] { saved(maps, u"SHMapSaveData"); }), "but not from before the first");
            whole(maps, u"FisrtTransientMapIndex") = 5;
            Expect(Field<ScriptArray>(machine, saved(maps, u"SHMapSaveData"), u"Maps").count == 0, "nor what is not there");
        }

        auto person(const char16_t* path) -> ScriptObject&
        {
            ScriptObject &one = make(u"SHPawn", path), &mesh = make(u"Engine.SkeletalMeshComponent");
            in(one, u"Mesh") = &mesh, in(mesh, u"SkeletalMesh") = &make(u"Nothing", u"People.Body");
            return one;
        }

        void People()
        {
            ScriptObject &man = person(u"Town.Man"), &wrapper = make(u"SHGameAI.Wrapper"), &services = make(u"SHGameAI.Services"), &memory = make(u"SHGameAI.SHAIServiceMemory"), &mind = make(u"SHAIController");
            place(man, u"Location") = { 1, 2, 3 }, turn(man, u"Rotation") = { 1, 2, 3 }, whole(man, u"Health") = 55, text(man, u"m_PrerequisityForLoad") = u"People.Doll", yes(man, u"m_CountIntoStatistics") = true, put(of(man), u"m_MyNamedVariables", &mind);
            state.saving = true;
            ScriptObject& data = saved(man, u"SHPawnSaveData");
            Expect(whole(data, u"Version") == 4 && place(data, u"Location").z == 3 && turn(data, u"Rotation").yaw == 2 && real(data, u"Health") == 55 && yes(data, u"CountIntoStatistics") && !yes(data, u"PlayerPawn") && byte(data, u"InitialState") == 0 && !yes(man, u"m_ReadyToDestroy"), "somebody and how they are");
            Expect(text(data, u"PawnClassName") == u"SHGame.SHPawn" && text(data, u"ModelName") == u"People.Body" && text(data, u"PawnArchetype") == u"People.Doll" && numbers(data, u"m_MyNamedVariables").size() == 1, "and who");
            save(man, data);
            Expect(texts(data, u"RequiredPackages") == Texts{ u"People.Doll" }, "what they need is loaded first, once");
            state.saving = false, saved(man, u"SHPawnSaveData");
            Expect(yes(man, u"m_ReadyToDestroy"), "they can go after that, unless the game is saved");
            const auto lies = [&](uint32_t which) {
                SetPawnState(machine, man, which, true, nullptr);
                const uint8_t now = byte(saved(man, u"SHPawnSaveData"), u"InitialState");
                return SetPawnState(machine, man, which, false, nullptr), now == 2;
            };
            Expect(lies(11) && lies(12) && !lies(13), "the dead stay dead");
            in(man, u"Controller") = &mind;
            const auto mood = [&] {
                ScriptObject& to = make(u"SHPawnSaveData");
                return byte(to, u"EnemySetting") = 9, save(man, to), int(byte(to, u"EnemySetting"));
            };
            Expect(mood() == 0, "without a mind they have no enemies");
            in(mind, u"m_BrainWrapper") = &wrapper, in(wrapper, u"m_Services") = &services;
            Expect(fails(mood), "a mind remembers");
            put(of(services), u"m_ServiceNameBackup", name(u"Memory")), put(of(services), u"m_ServiceBackup", &memory);
            const int none = mood();
            put(of(memory), u"m_Enemies", &man);
            const int all = mood();
            put(of(memory), u"m_MyEnemies", &man);
            Expect(none == 0 && all == 2 && mood() == 1, "whom they are after");
            in(man, u"Controller") = &make(u"SHPlayerController");
            SetPawnState(machine, man, 11, true, nullptr);
            ScriptObject& of_player = saved(man, u"SHPawnSaveData");
            Expect(yes(of_player, u"PlayerPawn") && byte(of_player, u"InitialState") == 0, "the player is not asked for that");
            in(man, u"Mesh") = nullptr;
            Expect(fails([&] { saved(man, u"SHPawnSaveData"); }) && fails([&] { saved(man, u"RadioSaveData"); }), "everybody has a body, and data of their own");
        }

        auto thing(const char16_t* cls, const char16_t* id) -> ScriptObject&
        {
            ScriptObject &one = make(cls), &definition = make(u"Definition", std::u16string(u"Items.") + id);
            Inside(machine, definition, u"m_Data").Get<std::u16string>(u"m_ID") = id, in(one, u"m_Definition") = &definition, whole(one, u"m_Flags") = 3;
            return one;
        }
        auto needs(ScriptObject& who) -> Texts // what has to be loaded for somebody
        {
            for (int32_t i = 0; i < Field<ScriptArray>(machine, *saves, u"RegistredDependenciesData").count; i++)
                if (const Members one = InListOf(*saves, u"RegistredDependenciesData", i); one.Get<ScriptObject*>(u"Obj") == &who)
                {
                    Texts all;
                    for (int32_t k = 0; k < one.Get<ScriptArray>(u"Targets").count; k++)
                        all.push_back(PathOf(machine, Steps::At(one.Get<ScriptArray>(u"Targets"), k)));
                    return all;
                }
            return {};
        }

        void Bags()
        {
            ScriptObject &bag = make(u"SHInventoryManager"), &hands = make(u"SHInventoryController"), &man = person(u"Town.Holder");
            ScriptObject &axe = thing(u"SHInventory_Weapon", u"Axe"), &shells = thing(u"SHInventory_Ammo", u"Shells"), &help = thing(u"SHInventory_Medikit", u"Help"), &light = thing(u"SHInventory_GadgetFlashUV", u"Light"), &key = thing(u"SHInventory_Puzzle", u"Key"), &lamp = thing(u"SHInventory_Gadget", u"Lamp");
            in(axe, u"m_WeaponSpec") = &make(u"Nothing", u"Specs.Axe"), whole(axe, u"m_Ammo") = 6, in(shells, u"m_AmmoDef") = &make(u"Nothing", u"Specs.Shells"), in(help, u"m_MedikitDef") = &make(u"Nothing", u"Specs.Help"), yes(light, u"m_Enabled") = true, byte(light, u"LightState") = 2;
            int32_t amount = 1;
            for (ScriptObject* one : { &axe, &shells, &light, &help, &key, &lamp })
            {
                const Members slot = more(of(bag), u"m_Slots");
                slot.Get<ScriptObject*>(u"m_Item") = one, slot.Get<int32_t>(u"m_Amount") = amount++;
            }
            ScriptObject& data = saved(bag, u"SHInventoryManagerSaveData");
            const auto is = [&](int32_t i, const char16_t* cls, const char16_t* common, const char16_t* own, int32_t has, bool on) {
                const Members one = InListOf(data, u"m_Slots", i);
                return one.Get<ScriptObject*>(u"m_Class") == class_of(cls) && one.Get<int32_t>(u"m_Flags") == 3 && one.Get<std::u16string>(u"m_ResCommon") == common && one.Get<std::u16string>(u"m_ResSpecific") == own && one.Get<int32_t>(u"m_ItemData") == has && one.Get<bool>(u"m_Enabled") == on && one.Get<int32_t>(u"m_Amount") == i + 1;
            };
            Expect(is(0, u"SHInventory_Weapon", u"Items.Axe", u"Specs.Axe", 6, false) && is(1, u"SHInventory_Ammo", u"Items.Shells", u"Specs.Shells", 0, false) && is(3, u"SHInventory_Medikit", u"Items.Help", u"Specs.Help", 0, false), "weapons, what they shoot, and help");
            Expect(is(2, u"SHInventory_GadgetFlashUV", u"Items.Light", u"Specs.Shells", 2, true) && is(4, u"SHInventory_Puzzle", u"Items.Key", u"Specs.Help", 0, false) && is(5, u"SHInventory_Gadget", u"Items.Lamp", u"Specs.Help", 0, false), "others keep a word of the one before, as in the original");
            in(bag, u"m_Hidden") = &key;
            Expect(whole(data, u"m_Hidden") == -1 && whole(saved(bag, u"SHInventoryManagerSaveData"), u"m_Hidden") == 4, "which of them is put away for now");

            for (ScriptObject* one : { &axe, static_cast<ScriptObject*>(nullptr) })
                more(of(hands), u"m_AttachPoints").Get<ScriptObject*>(u"m_Item") = one;
            ScriptObject& held = saved(hands, u"SHInventoryControllerSaveData");
            save(hands, held);
            Expect(texts(held, u"m_ItemID") == Texts{ u"Axe", u"" }, "what the hands hold");

            // What has to be there before
            in(bag, u"m_Controller") = &hands, in(hands, u"m_Pawn") = &man, state.animations = &make(u"Cache");
            const Members record = more(of(*state.animations), u"m_ItemRecords");
            record.Get<std::u16string>(u"m_ItemID") = u"axe";
            for (const char16_t* set : { u"Moves.First", u"Moves.Second" })
                put(record, u"m_AnimSets", &make(u"Nothing", set));
            const Texts things{ u"Items.Axe", u"Specs.Axe", u"Items.Shells", u"Specs.Shells", u"Items.Light", u"Items.Help", u"Specs.Help", u"Items.Key", u"Items.Lamp" };
            machine.Tell(bag, u"BeforeSave"), machine.Tell(bag, u"BeforeSave");
            Expect(needs(bag) == things, "a bag needs all that is in it");
            in(man, u"Controller") = &make(u"SHPlayerController"), machine.Tell(bag, u"BeforeSave");
            Texts moves = things;
            moves.push_back(u"Moves.Second"), moves.push_back(u"Moves.First");
            Expect(needs(bag) == moves, "that of a player also how it is held");
            ScriptObject& lying = make(u"SHPickup");
            in(lying, u"m_Item") = &axe;
            in(*info, u"Game") = nullptr, machine.Tell(lying, u"BeforeSave");
            const bool nothing = needs(lying).empty();
            in(*info, u"Game") = game, machine.Tell(lying, u"BeforeSave");
            Expect(nothing && needs(lying) == Texts{ u"Items.Axe", u"Specs.Axe" }, "and so does what lies somewhere");
            forget();
        }
        void forget()
        {
            for (const char16_t* list : { u"RegistredDependenciesData", u"RegistredEntries" })
                ResizeArray(of(*saves).ElementOf(list), Field<ScriptArray>(machine, *saves, list), 0);
        }

        void TheGame()
        {
            ScriptObject &g = *game, &engine = make(u"Engine.GameEngine"), &local = make(u"Engine.LocalPlayer"), &view = make(u"OurEngine.OurEngineViewportClient"), &pictures = make(u"OurEngine.OurPostProcessManager"), &cue = make(u"Engine.SoundCue", u"Music.Rain"), &worlds = make(u"SHWorldState");
            whole(g, u"TownTravel") = 3, put(of(g), u"AmbientSoundInfo", 8), put(of(g), u"CurrentPawnClasses", std::u16string(u"Doll"));
            int earned = 0;
            Expect(fails([&] { saved(g, u"SHGameInfoSaveData"); }) && fails([&] { saved(g, u"RadioSaveData"); }), "a game has effects, and data of its own");
            in(g, u"SHSpecialEffects") = &make(u"Nothing"), state.give_achievements = [&] { earned++; };
            ScriptObject& little = saved(g, u"SHGameInfoSaveData");
            Expect(whole(little, u"TownTravel") == 3 && earned == 1 && numbers(little, u"AmbientSoundInfo").empty(), "without a view that is all");
            state.engine = &engine, put(of(engine), u"GamePlayers", &local), in(local, u"ViewportClient") = &view, in(view, u"PostProcessManager") = &pictures, state.transient = &make(u"Nothing", u"Transient");
            ScriptObject& quiet = saved(g, u"SHGameInfoSaveData");
            Expect(texts(quiet, u"PostprocessReferences").empty() && !Inside(machine, quiet, u"MusicTrackInfo").Get<bool>(u"bMusicActive") && numbers(quiet, u"AmbientSoundInfo") == std::vector<int32_t>{ 8 } && texts(quiet, u"CurrentPawnClasses") == Texts{ u"Doll" } && byte(quiet, u"WorldType") == 0, "sounds and people around");
            for (const auto& [chain, lasts] : { std::pair{ u"Looks.Fog", true }, std::pair{ u"Looks.Blood", false }, std::pair{ u"Transient.Made", true } })
            {
                const Members one = more(of(pictures), u"DesiredState");
                one.Get<ScriptObject*>(u"ProcessChain") = &make(u"Nothing", chain), one.Get<bool>(u"Persistent") = lasts;
            }
            more(of(pictures), u"DesiredState").Get<bool>(u"Persistent") = true;
            const Members now = Inside(machine, *info, u"CurrentMusicTrack");
            now.Get<ScriptObject*>(u"TheSoundCue") = &cue, now.Get<bool>(u"bAutoPlay") = true, now.Get<float>(u"FadeInTime") = 1, now.Get<float>(u"FadeInVolumeLevel") = 2, now.Get<float>(u"FadeOutTime") = 3, now.Get<float>(u"FadeOutVolumeLevel") = 4;
            in(g, u"WorldState") = &worlds, Inside(machine, worlds, u"WorldType").Get<uint8_t>(u"Current") = 2;
            ScriptObject& data = saved(g, u"SHGameInfoSaveData");
            const Members music = Inside(machine, data, u"MusicTrackInfo");
            Expect(texts(data, u"PostprocessReferences") == Texts{ u"Looks.Fog", u"None", u"None" } && byte(data, u"WorldType") == 2, "pictures that are to last, and which world it is");
            Expect(music.Get<bool>(u"bMusicActive") && music.Get<std::u16string>(u"TheSoundCue") == u"Music.Rain" && music.Get<bool>(u"bAutoPlay") && !music.Get<bool>(u"bPersistentAcrossLevels") && music.Get<float>(u"FadeInTime") == 1 && music.Get<float>(u"FadeInVolumeLevel") == 2 &&
                       music.Get<float>(u"FadeOutTime") == 3 && music.Get<float>(u"FadeOutVolumeLevel") == 4,
                   "the music");
            Field<ScriptName>(machine, cue, u"SoundClass") = name(u"CombatMusic");
            Expect(!Inside(machine, saved(g, u"SHGameInfoSaveData"), u"MusicTrackInfo").Get<bool>(u"bMusicActive"), "but not that of a fight");
        }

        void enter(ScriptObject* thing, const char16_t* cls)
        {
            const Members entry = more(of(*saves), u"RegistredEntries");
            entry.Get<ScriptObject*>(u"Registrator") = thing, entry.Get<ScriptObject*>(u"Container") = class_of(cls);
        }
        auto things(const std::u16string& package) -> Things
        {
            SaveWriter out;
            out.Int(77); // it need not begin the file
            WriteThings(machine, state, package, out);
            File f{ out.Bytes() };
            f.Int();
            const Things all = ReadThings(f);
            if (!f.Ended())
                throw ScriptError("more than there should be");
            return all;
        }

        void Lists()
        {
            ScriptObject &here = make(u"Listener", u"Town.Here"), &there = make(u"Listener", u"Forest.There"), &mute = make(u"Nothing", u"Town.Mute"), &gone = make(u"Listener", u"Town.Gone"), &off = make(u"SHTriggerVolume", u"town.Off");
            Expect(!HasThings(machine, state, u"") && !HasThings(machine, state, u"Town"), "nothing is there at first");
            enter(&here, u"AllKinds"), enter(nullptr, u"AllKinds"), enter(&there, u"AllKinds"), enter(&mute, u"AllKinds"), enter(&gone, u"AllKinds"), enter(&off, u"SHTriggerVolumeSaveData");
            yes(gone, u"bDeleteMe") = true, yes(off, u"m_Enabled") = true;
            Expect(HasThings(machine, state, u"") && HasThings(machine, state, u"TOWN") && HasThings(machine, state, u"Forest") && !HasThings(machine, state, u"Lake"), "which level has something");
            const Things town_ = things(u"Town");
            Expect(town_.all.size() == 2 && town_.all[0].kind == u"Class SHGame.AllKinds" && town_.all[0].thing == u"Town.Here" && town_.all[1].thing == u"Town.Off" && town_.all[1].Is(u"m_Enabled", u"1"), "the things of a level");
            Expect(yes(here, u"Before") && yes(here, u"After") && !yes(gone, u"Before") && !yes(there, u"Before") && !yes(there, u"After"), "which hear of it before and after");
            Expect(Field<ScriptArray>(machine, *saves, u"RegistredEntries").count == 5, "those who are gone are forgotten");
            const Things none = things(u"");
            Expect(none.all.size() == 3 && yes(there, u"After"), "or of all levels");
            const Saved& usual = none.all[1];
            Expect(usual.Is(u"Number", u"0") && usual.Is(u"Yes", u"0") && usual.Is(u"Called", u"None") && usual.Is(u"Some", u"") && !usual.Of(u"Said") && !usual.Of(u"Two") && !usual.Of(u"Thing") && usual.values.size() > 2 && usual.values.end()[-2].first == u"Last" && usual.values.back().first == u"RequiredPackages", "numbers are always there, texts only if they are not as usual, and objects never");
            // What somebody still waits for
            ScriptObject &loading = make(u"LoadingSubsystem"), &old = make(u"AllKinds", u"Old.Data");
            whole(old, u"Number") = -5, yes(old, u"Yes") = true, real(old, u"Part") = 0.5f, Field<ScriptName>(machine, old, u"Called") = name(u"Somebody"), text(old, u"Said") = u"a\nb", Inside(machine, old, u"Two").Get<int32_t>(u"B") = 4, put(of(old), u"Some", 7), byte(old, u"Small") = 200, whole(old, u"Last") = 1;
            in(old, u"Thing") = &here;
            state.subsystems = { nullptr, &make(u"Nothing"), &loading };
            for (const char16_t* level : { u"town", u"Forest", u"None" })
            {
                const Members one = more(of(loading), u"m_SaveDataForLoad");
                one.Get<std::u16string>(u"m_Level") = level, one.Get<ScriptObject*>(u"m_Save") = &old;
            }
            const auto waiting = [&] { return Field<ScriptArray>(machine, loading, u"m_SaveDataForLoad").count; };
            state.saving = true;
            const Things with = things(u"Town");
            Expect(with.all.size() == 3 && with.all[0].kind == u"AllKinds Old.Data" && with.all[0].thing.empty() && waiting() == 3, "who has not come yet comes first");
            const Saved& one = with.all[0];
            Expect(one.Is(u"Number", u"-5") && one.Is(u"Yes", u"1") && one.Is(u"No", u"0") && one.Is(u"Part", u"0.500000") && one.Is(u"Called", u"Somebody") && one.Is(u"Said", u"a\nb") && !one.Of(u"Unsaid") && one.Is(u"Two", u"(B=4)") && !one.Of(u"Same") && one.Is(u"Some", u"(7)") && !one.Of(u"Thing") &&
                       one.Is(u"Small", u"200") && one.Is(u"Last", u"1"),
                   "values as text");
            state.saving = false;
            Expect(things(u"").all.size() == 4 && waiting() == 2 && things(u"Forest").all.size() == 2 && waiting() == 1, "and is not waited for any more when the level goes");
            const ScriptObject* const pattern = world.Load(u"SHGame.Default__AllKinds");
            more(of(loading), u"m_SaveDataForLoad").Get<ScriptObject*>(u"m_Save") = const_cast<ScriptObject*>(pattern), InListOf(loading, u"m_SaveDataForLoad", 1).Get<std::u16string>(u"m_Level") = u"Lake";
            const Things of_pattern = things(u"Lake");
            Expect(of_pattern.all.size() == 1 && of_pattern.all[0].Is(u"Said", u"") && of_pattern.all[0].Is(u"Two", u"(A=0,B=0)"), "all of what is usual itself");
            state.subsystems.clear(), forget();

            // People
            ScriptObject &man = person(u"Forest.Man"), &floor = make(u"Listener", u"Town.Floor"), &rubble = make(u"SHPickup", u"Lake.Rubble");
            text(man, u"m_PrerequisityForLoad") = u"People.Doll", place(man, u"Location") = { 0, 0, 100 };
            const auto stands = [&](ScriptObject& what, float height) -> ScriptObject& {
                ScriptObject& c = make(u"Engine.CylinderComponent");
                in(c, u"Owner") = &what, in(what, u"CollisionComponent") = &c, yes(what, u"bCollideActors") = yes(what, u"bBlockActors") = true, place(what, u"Location") = { 0, 0, height };
                for (const char16_t* flag : { u"CollideActors", u"BlockActors", u"BlockZeroExtent", u"BlockNonZeroExtent" })
                    yes(c, flag) = true;
                real(c, u"CollisionRadius") = 50, real(c, u"CollisionHeight") = 5, Field<Matrix>(machine, c, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 0, 0, height });
                const Members bounds = Inside(machine, c, u"Bounds");
                bounds.Get<Vector>(u"Origin") = { 0, 0, height }, bounds.Get<Vector>(u"BoxExtent") = { 50, 50, 5 };
                state.tree.Add(c, { { 0, 0, height }, { 50, 50, 5 } }, false);
                return what;
            };
            ScriptObject &body = make(u"Engine.CylinderComponent"), &of_man = *class_of(u"SHPawnSaveData"), &of_pickup = *class_of(u"SHPickupSaveData");
            in(man, u"CylinderComponent") = in(man, u"CollisionComponent") = &body, real(body, u"CollisionRadius") = 20, real(body, u"CollisionHeight") = 40;
            const Members box = Inside(machine, body, u"Bounds");
            box.Get<Vector>(u"BoxExtent") = { 20, 20, 40 }, yes(body, u"CollideActors") = yes(body, u"bAttached") = true, in(body, u"Owner") = &man, put(of(man), u"Components", &body);
            const auto where = [&](ScriptObject& who, ScriptObject& kind) { return PackageOfThing(machine, state, who, kind); };
            Expect(where(man, of_man).empty() && where(floor, of_man).empty() && where(floor, of_pickup).empty(), "somebody in the air is in no level");
            stands(floor, 0), stands(rubble, 40);
            Expect(where(man, of_man) == u"Town", "they are in the level of what they stand on, and nothing that lies there counts");
            const auto from = [&](ScriptObject& who, ScriptObject& kind, const Vector& at) {
                const Vector before = std::exchange(place(who, u"Location"), at);
                const std::u16string there = where(who, kind);
                return place(who, u"Location") = before, there;
            };
            Expect(from(man, of_man, { 75, 0, 100 }) == u"Town" && from(man, of_man, { 80, 0, 100 }).empty() && from(man, of_man, { 0, 0, 505.9f }) == u"Town" && from(man, of_man, { 0, 0, 506.1f }).empty(), "as wide as they are, and not far below");
            yes(floor, u"bBlockActors") = false;
            Expect(where(man, of_man).empty(), "nor what stops nobody");
            yes(floor, u"bBlockActors") = true;
            SetPawnState(machine, man, 14, true, &rubble);
            Expect(where(man, of_man) == u"Lake", "whoever is held is where that is");
            SetPawnState(machine, man, 14, true, nullptr);
            Expect(where(man, of_man) == u"Town", "if somebody holds them");
            in(man, u"Controller") = &make(u"SHPlayerController");
            Expect(where(man, of_man) == u"Forest" && where(man, *class_of(u"PuzzleSaveData")) == u"SHSuper" && where(man, *class_of(u"RichPresenceManagerSaveData")) == u"SHSuper", "the player is where they belong");
            in(man, u"Controller") = nullptr;
            ScriptObject& lying = make(u"SHPickup", u"Forest.Lying");
            place(lying, u"Location") = { 0, 0, 30 };
            Expect(where(lying, of_pickup) == u"Town", "things are where they lie");
            place(lying, u"Location").z = 100;
            Expect(where(lying, of_pickup) == u"Lake", "also on others");
            yes(floor, u"bBlockActors") = yes(rubble, u"bBlockActors") = false;
            Expect(where(lying, of_pickup).empty(), "that stop something");
            yes(floor, u"bBlockActors") = true;
            const auto lies_on = [&](const Vector& at) { return from(lying, of_pickup, at) == u"Town"; };
            Expect(lies_on({ 59.9f, 0, 30 }) && !lies_on({ 60.1f, 0, 30 }) && lies_on({ 0, 59.9f, 30 }) && !lies_on({ 0, 60.1f, 30 }) && lies_on({ 0, 0, 2014.9f }) && !lies_on({ 0, 0, 2015.1f }) && lies_on({ 0, 0, 10.1f }) && !lies_on({ 0, 0, 9.9f }), "near it, and also far above");

            enter(&man, u"SHPawnSaveData");
            const Members needs_ = more(of(*saves), u"RegistredDependenciesData");
            needs_.Get<ScriptObject*>(u"Obj") = &man;
            for (const char16_t* one : { u"Items.One", u"ITEMS.Two", u"Moves.One" })
                put(needs_, u"Targets", &make(u"Nothing", one));
            const Things others = things(u"Town");
            Expect(others.all.size() == 1 && others.all[0].Is(u"PawnClassName", u"SHGame.SHPawn") && others.packages == Texts{ u"Items", u"Moves" } && Field<ScriptArray>(machine, *saves, u"RegistredDependenciesData").count == 0, "which packages all of it needs");
            in(man, u"Controller") = &make(u"SHPlayerController");
            Expect(things(u"Forest").packages == Texts{ u"People.Doll" }, "and the player");
            in(man, u"Controller") = nullptr, SetPawnState(machine, man, 12, true, nullptr);
            Expect(things(u"Town").all.empty(), "the dead are left out");
            SetPawnState(machine, man, 12, false, nullptr), forget();
        }

        void Values()
        {
            ScriptObject &graph = make(u"Engine.Sequence"), &below = make(u"Engine.Sequence"), &event = make(u"SeqEvent_SavedVariable"), &inner = make(u"SeqEvent_SavedVariable");
            put(of(graph), u"SequenceObjects", &event), put(of(graph), u"SequenceObjects", &below), put(of(graph), u"NestedSequences", &below), put(of(below), u"SequenceObjects", &inner);
            const auto kept = [&](const char16_t* package) { return KeptValues(machine, state, package).size(); };
            const bool none = kept(u"Town") == 0;
            state.levels[1].graphs = { &graph };
            Expect(none && kept(u"TOWN") == 2 && kept(u"Main") == 0 && kept(u"Lake") == 0, "what a level's graph keeps");
            const Members link = more(of(event), u"VariableLinks");
            ScriptObject &yes_ = make(u"Engine.SeqVar_Bool", u"Town.Yes"), &number = make(u"Engine.SeqVar_Int", u"Town.Number"), &said = make(u"Engine.SeqVar_String", u"Town.Said"), &part = make(u"Engine.SeqVar_Float", u"Town.Part"), &object = make(u"Engine.SeqVar_Object");
            whole(yes_, u"bValue") = 1, whole(number, u"IntValue") = -2, text(said, u"StrValue") = u"no", real(part, u"FloatValue") = 0.25f;
            for (ScriptObject* one : { &yes_, &number, &object, &said, &part })
                put(link, u"LinkedVariables", one);
            const auto written = [&] {
                SaveWriter out;
                out.Int(1), WriteValues(machine, { &inner, &event }, out);
                return out;
            };
            const SaveWriter out = written();
            File f{ out.Bytes(), 4 };
            Expect(f.Int() == 4 && f.Byte() == 1 && f.Text() == u"Town.Yes" && f.Int() == 1 && f.Byte() == 2 && f.Text() == u"Town.Number" && f.Int() == -2 && f.Byte() == 3 && f.Text() == u"Town.Said" && f.Text() == u"no" && f.Byte() == 4 && f.Text() == u"Town.Part" && f.Float() == 0.25f && f.Ended(), "is written with its names");
            more(of(event), u"OutputLinks");
            const auto fires = [&](int32_t most, int32_t so_far) {
                bool& impulse = InListOf(event, u"OutputLinks", 0).Get<bool>(u"bHasImpulse");
                return impulse = false, whole(event, u"MaxTriggerCount") = most, whole(event, u"TriggerCount") = so_far, written(), impulse;
            };
            Expect(fires(3, 2) && !fires(3, 3) && !fires(1, 0) && !fires(0, 0), "and goes on, if it may happen again");
        }

        void Worlds()
        {
            const auto written = [&](bool levels) {
                SaveWriter out;
                const bool ok = levels ? WriteLevels(machine, state, out) : WriteGame(machine, state, out);
                return std::pair{ ok, out };
            };
            Expect(!written(true).first && !written(false).first && written(true).second.Bytes().empty(), "without a player nothing is saved");
            player = &make(u"SHPlayerController"), hero = &person(u"Main.Hero"), in(*info, u"ControllerList") = player;
            Expect(!written(true).first, "nor without their body");
            in(*player, u"Pawn") = hero, place(*hero, u"Location") = { 1, 2, 3 }, turn(*hero, u"Rotation") = { 4, 5, 6 };
            const auto starts = [](File& f) { return f.Float() == 1 && f.Float() == 2 && f.Float() == 3 && f.Int() == 4 && f.Int() == 5 && f.Int() == 6; };
            const auto level = [&](const char16_t* called, bool seen, bool loaded, bool shown) {
                ScriptObject& one = make(u"Engine.LevelStreaming");
                Field<ScriptName>(machine, one, u"PackageName") = called ? name(called) : ScriptName{}, yes(one, u"bShouldBeVisible") = seen, yes(one, u"bShouldBeLoaded") = loaded, yes(one, u"bIsVisible") = shown, put(of(*info), u"StreamingLevels", &one);
            };
            level(u"Town", true, true, true), level(u"Forest", false, true, false), level(u"Lake", false, false, true), level(u"Main", true, true, true), level(nullptr, true, true, true), level(u"Town", false, false, false), put(of(*info), u"StreamingLevels", static_cast<ScriptObject*>(nullptr));
            for (const auto& [path, off] : { std::pair{ u"Town.On", false }, std::pair{ u"Town.Off", true } })
            {
                ScriptObject& area = make(u"Engine.LevelStreamingVolume", path);
                yes(area, u"bDisabled") = off, state.levels[1].actors.push_back(&area);
            }
            const auto [ok, out] = written(true);
            File f{ out.Bytes() };
            Expect(ok && starts(f), "where the player is");
            bool good = f.Int() == 2;
            good = good && f.Text() == u"Town" && f.Byte() == 1 && f.Byte() == 1 && f.Byte() == 1 && f.Text() == u"Forest" && f.Byte() == 1 && f.Byte() == 0 && f.Byte() == 0;
            Expect(good, "the levels around them, each once");
            Expect(f.Int() == 1 && f.Text() == u"Town.Off" && f.Byte() == 1 && f.Ended(), "and what is switched off");
            ScriptObject& puzzles = make(u"PuzzleManager");
            enter(&puzzles, u"PuzzleSaveData"), enter(&make(u"SHTriggerVolume"), u"SHTriggerVolumeSaveData");
            const auto [whole_game, all] = written(false);
            File g{ all.Bytes() };
            const bool there = starts(g);
            const Things found = ReadThings(g);
            Expect(whole_game && there && found.all.size() == 1 && found.all[0].kind == u"Class SHGame.PuzzleSaveData" && g.Ended(), "what belongs to no level");
            in(*info, u"Game") = nullptr;
            Expect(!written(false).first, "of a game");
            state.saves = nullptr;
            Expect(fails([&] { HasThings(machine, state, u""); }), "somebody has to know all of it");
        }

        void Run() { Files(), Entities(), Diary(), Maps(), People(), Bags(), TheGame(), Lists(), Values(), Worlds(); }
    };
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string error;
    ScriptProgram program;
    try
    {
        for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurEngine", Pictures() }, std::pair{ u"SHGame", Game() }, std::pair{ u"SHGameAI", Minds() } })
        {
            auto package = Package::Parse(bytes, error);
            if (!package || !program.Add(name, std::move(*package), error))
            {
                std::printf("FAIL: %s\n", error.c_str());
                return 1;
            }
        }
        Test(program).Run();
    }
    catch (const std::exception& problem)
    {
        std::printf("FAIL: %s\n", problem.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}
