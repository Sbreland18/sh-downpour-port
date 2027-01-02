// Going from one chapter to the next, which of the endings the player gets, and small steps of the main menu, on small packages made here (no game
// data). The comparison with the original is RunLooseSteps in native/parity/script_test.cpp; saving and loading themselves have their own tests.

#include "chapters.h"
#include "front_end.h"
#include "loading_screens.h"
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
        words.Usual(), words.Structure("Plane", "real: X Y Z W"), words.Structure("Matrix", "Plane: XPlane YPlane ZPlane WPlane"), words.Structure("URL", "text: Map texts: Op");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer Class ObjectArchetype name: Name", root);
        const int32_t actor = cls("Actor", root, "Vector: Location one: CollisionComponent");
        cls("WorldInfo", actor, "one: Game ControllerList things: StreamingLevels"), cls("LevelStreamingVolume", actor, "one: BrushComponent Brush things: StreamingLevels flag: bEditorPreVisOnly bDisabled bTestDistanceToVolume");
        cls("Pawn", actor, "one: Controller"), cls("PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: Player");
        cls("LevelStreamingAlwaysLoaded", cls("LevelStreaming", root, "name: PackageName one: LoadedLevel flag: bIsVisible bHasUnloadRequestPending"), "flag: bIsProceduralBuildingLODLevel");
        cls("CylinderComponent", root, "one: Owner Matrix: LocalToWorld real: CollisionHeight CollisionRadius"), cls("AudioComponent", root, "flag: bIsUISound");
        cls("AudioDevice", root, ""), cls("GameEngine", root, "things: GamePlayers URL: LastURL"), cls("LocalPlayer", root, "one: Actor ViewportClient");
        cls("PostProcessChain", root, "things: Effects"), cls("DepthSimulationPostProcess", root, "real: MaxStereoscopy");
        words.Structure("SeqOpInputLink", "flag: bHasImpulse"), words.Structure("SeqOpOutputLink", "flag: bHasImpulse bDisabled text: LinkDesc");
        words.Structure("SeqVarLink", "one: ExpectedType text: LinkDesc things: LinkedVariables name: PropertyName flag: bModifiesLinkedObject bAllowAnyType");
        const int32_t op = cls("SequenceOp", root, "one: ParentSequence list-SeqOpInputLink: InputLinks list-SeqOpOutputLink: OutputLinks list-SeqVarLink: VariableLinks things: Targets flag: bCallHandler bLatentExecution name: HandlerName whole: PlayerIndex");
        cls("Sequence", op, "things: SequenceObjects NestedSequences");
        return m.Finish();
    }

    std::vector<uint8_t> Framework()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Structure("Chapter", "text: ChapterName flag: bIsDirty bShowLoadingScreen");
        t.Class("OurGameEngine", m.Import("Engine", "GameEngine"), words("Chapter: PendingChapter"));
        t.Class("SeqAct_GetURLParam", m.Import("Engine", "SequenceOp"), words("text: ParamName StringResult"));
        return m.Finish();
    }

    std::vector<uint8_t> Ours()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        t.Class("OurEngine", m.Import("OurGameFramework", "OurGameEngine"), {}), t.Class("OurEngineViewportClient", t.anything, words("one: PostProcessManager"));
        t.Class("PictureList", t.anything, words("one: GlobalPostProcessChain real: MaximumStereoscopy"));
        t.Class("SeqAct_PlayFullscreenMovie", m.Import("Engine", "SequenceOp"), words("text: MovieName byte: MovieMode whole: Loops SkipFrames real: DelayInSeconds flag: bWaitForMovie bIsSkippable"));
        return m.Finish();
    }

    std::vector<uint8_t> Online()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        t.Class("OurAchievements", t.anything, {});
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor"), op = m.Import("Engine", "SequenceOp");
        Types t{ m, build, anything };
        Words words{ t, {} };
        words.Usual();
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        With(m, build, words, "SHPlayerController", m.Import("Engine", "PlayerController"), "", { { "GetViewPointForStreamingVolume", "Vector: Place", "", false } });
        words.Structure("GameStat", "byte: Type whole: Int real: Float text: String"), cls("GameStats", anything, "names: Keys list-GameStat: Values flag: bSuspended");
        words.Structure("Transition", "text: m_Chapter whole: m_EntryID one: m_EntryLevel text: m_EntryPackage flag: m_Teleport"), cls("SHGameInfo", actor, "one: GameStats whole: TownTravel Transition: m_ChapterTransitionData");
        words.Structure("TempListEntry", "whole: save_type text: Path ShortPath whole: Size"), cls("Templist", anything, "list-TempListEntry: List"), cls("Savelist", anything, "things: List");
        cls("SHGameSaveMgr", anything, "one: Templist Savelist LastSaveDetails flag: SaveInProgress LoadInProgress");
        cls("SHGameSaveDetails", anything, "byte: save_type text: save_name save_path_short");
        words.Structure("ChapterData", "text: m_Chapter m_Entry whole: m_EntryID flag: m_Teleport");
        cls("SeqAct_ChapterTravel", cls("SeqAct_Chapter", op, "ChapterData: m_Data flag: m_Invalid"),
            "text: SaveName real: InitialUpdateDelay TravelUpdateDelay StreamUpdateDelay SaveUpdateDelay flag: bShowLoadingScreen byte: ChapterTravelState real: UpdateDelay SaveFinished");
        cls("SeqAct_ChapterEntryLocation", op, "whole: m_EntryID"), cls("SeqAct_SHLoadGame", op, "text: Filename"), cls("SeqAct_DeduceEnding", op, ""), cls("SeqAct_FrontendTransitionInfo", op, "byte: State");
        cls("SeqAct_SHMenuDynamicEffects", op, "one: FluidActor real: RaindropsIntensityLevel#2 RaindropsIntensityLevel#3 RaindropsIntensityLevel#4"), cls("SeqAct_ForceMaximumStereoscopy", op, "real: MaximumStereoscopy");
        cls("Water", anything, "real: RainDropDelay reals: WavesState"), cls("SHPickupsManager", anything, "flag: m_Unlocked"), cls("EndSelector", anything, ""), cls("SHSignInManager", anything, "byte: FrontendTransitionState");
        return m.Finish();
    }

    struct Test
    {
        ScriptProgram& program;
        ObjectWorld world{ program };
        ScriptMachine machine{ program, world };
        EngineState state;
        ScriptObject *info = nullptr, *game = nullptr, *engine = nullptr, *manager = nullptr, *player = nullptr;
        double now = 100;
        int made = 0;

        auto make(const std::u16string& cls, std::u16string path = {}) -> ScriptObject&
        {
            const std::string number = std::to_string(made++);
            if (path.empty())
                path = u"Things.thing" + std::u16string(number.begin(), number.end());
            ScriptObject& o = *world.Create(program.Find(cls.find(u'.') == cls.npos ? u"SHGame." + cls : cls), path);
            if (cls.find(u"SeqAct") != cls.npos)
                Field<int32_t>(machine, o, u"PlayerIndex") = -1;
            return o;
        }
        auto in(ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); }
        auto yes(ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); }
        auto real(ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); }
        auto whole(ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); }
        auto byte(ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); }
        auto text(ScriptObject& o, const char16_t* n) -> std::u16string& { return Field<std::u16string>(machine, o, n); }
        auto count(ScriptObject& o, const char16_t* n) { return Field<ScriptArray>(machine, o, n).count; }
        template <class T> void put(ScriptObject& o, const char16_t* n, const T& what)
        {
            ScriptArray& all = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            reinterpret_cast<T*>(all.data)[all.count - 1] = what;
        }
        auto links(ScriptObject& op, const std::vector<const char16_t*>& outputs, int32_t inputs = 1) -> ScriptObject&
        {
            ResizeArray(ElementOf(machine, op, u"InputLinks"), Field<ScriptArray>(machine, op, u"InputLinks"), inputs);
            ScriptArray& all = Field<ScriptArray>(machine, op, u"OutputLinks");
            ResizeArray(ElementOf(machine, op, u"OutputLinks"), all, int32_t(outputs.size()));
            for (size_t i = 0; i < outputs.size(); i++)
                InList(machine, op, u"OutputLinks", all, int32_t(i)).Get<std::u16string>(u"LinkDesc") = outputs[i];
            return op;
        }
        void input(ScriptObject& op, int32_t which)
        {
            const ScriptArray& all = Field<ScriptArray>(machine, op, u"InputLinks");
            for (int32_t i = 0; i < all.count; i++)
                InList(machine, op, u"InputLinks", all, i).Get<bool>(u"bHasImpulse") = i == which;
        }
        // Which output is set off, or -1; and none is any more
        int fired(ScriptObject& op)
        {
            const ScriptArray& all = Field<ScriptArray>(machine, op, u"OutputLinks");
            int which = -1;
            for (int32_t i = 0; i < all.count; i++)
                if (bool& one = InList(machine, op, u"OutputLinks", all, i).Get<bool>(u"bHasImpulse"); one)
                    which = which < 0 ? i : 99, one = false;
            return which;
        }
        bool step(ScriptObject& op, uint32_t function) { return ActivateChapterStep(machine, state, op, function) || ActivateMenuStep(machine, state, op, function) || ActivateLoadingScreenStep(machine, state, op, function); }
        auto part(const char16_t* name, bool visible) -> ScriptObject&
        {
            ScriptObject& one = make(u"Engine.LevelStreaming");
            Field<ScriptName>(machine, one, u"PackageName") = machine.NameFrom(name), yes(one, u"bIsVisible") = visible;
            put(*info, u"StreamingLevels", &one);
            return one;
        }

        explicit Test(ScriptProgram& p) : program(p)
        {
            info = &make(u"Engine.WorldInfo"), game = &make(u"SHGameInfo"), engine = &make(u"OurEngine.OurEngine"), manager = &make(u"SHGameSaveMgr");
            in(*info, u"Game") = game, in(*game, u"GameStats") = &make(u"GameStats"), in(*manager, u"Templist") = &make(u"Templist"), in(*manager, u"Savelist") = &make(u"Savelist");
            state.levels.resize(1), state.levels[0].object = &make(u"Water", u"Main.Level"), state.levels[0].actors = { info };
            state.engine = engine, state.subsystems = { nullptr, manager }, state.playing = true;
            state.chapter.clock = [this] { return now; };
            state.saved.present = { ScriptName{} };
        }

        void Chapters()
        {
            ScriptObject& op = links(make(u"SeqAct_Chapter"), {});
            const Members data = Inside(machine, op, u"m_Data"), next = Inside(machine, *game, u"m_ChapterTransitionData"), pending = Inside(machine, *engine, u"PendingChapter");
            const auto prepare = [&](const char16_t* chapter, const char16_t* entry) {
                data.Get<std::u16string>(u"m_Chapter") = chapter, data.Get<std::u16string>(u"m_Entry") = entry;
                pending.Get<bool>(u"bIsDirty") = false;
                step(op, 0x82BFF698);
                return pending.Get<bool>(u"bIsDirty");
            };
            data.Get<int32_t>(u"m_EntryID") = 6, data.Get<bool>(u"m_Teleport") = true;
            Expect(!step(op, 0x82BFF699), "other steps");
            yes(op, u"m_Invalid") = true, state.chapter.arrives = state.chapter_was_chosen = true;
            Expect(!prepare(u"T00_PE_Town", u"") && !state.chapter.arrives && !state.chapter_was_chosen && whole(*game, u"TownTravel") == 0, "a step that is not valid prepares nothing");
            yes(op, u"m_Invalid") = false;
            Expect(prepare(u"T00_PE_Town", u"") && whole(*game, u"TownTravel") == 2 && state.saved.present.empty() && pending.Get<std::u16string>(u"ChapterName") == u"T00_PE_Town", "the way to the town");
            Expect(next.Get<std::u16string>(u"m_Chapter") == u"T00_PE_Town" && next.Get<int32_t>(u"m_EntryID") == 6 && next.Get<bool>(u"m_Teleport") && !next.Get<ScriptObject*>(u"m_EntryLevel"), "the game knows where it goes on");
            state.saved.present = { ScriptName{} };
            Expect(prepare(u"00_PE_Monastery", u"") && whole(*game, u"TownTravel") == 1 && state.saved.present.size() == 1, "out of the town and back its parts are kept");
            Expect(prepare(u"01_Bus", u"") && whole(*game, u"TownTravel") == 0, "and elsewhere");

            // The level in between
            Expect(!prepare(u"01_Bus", u"Between"), "a level in between that is not there");
            ScriptObject &between = part(u"Between", false), &level = make(u"Water", u"Between.Level");
            Expect(!prepare(u"01_Bus", u"Between"), "or not loaded");
            in(between, u"LoadedLevel") = &level;
            Expect(!prepare(u"01_Bus", u"Between"), "or not shown");
            yes(between, u"bIsVisible") = true;
            ScriptObject &graph = make(u"Engine.Sequence"), &loose = make(u"Engine.Sequence"), &main = make(u"Engine.Sequence");
            in(graph, u"ParentSequence") = &main, put(main, u"SequenceObjects", &graph), put(main, u"SequenceObjects", &op), put(main, u"NestedSequences", &graph);
            state.levels.resize(2), state.levels[1].object = &level, state.levels[1].actors = { &make(u"Engine.WorldInfo") }, state.levels[1].graphs = { &graph, &loose };
            ScriptObject &here = make(u"Engine.AudioComponent", u"between.Sound"), &own = make(u"Engine.AudioComponent", u"Transient.Sound"), &other = make(u"Engine.AudioComponent", u"Elsewhere.Sound");
            state.heard = { &here, &own, &other }, part(u"Another", true);
            Expect(prepare(u"01_Bus", u"Between") && !yes(here, u"bIsUISound"), "with one that is shown; without a sound device nothing sounds");
            Expect(count(*info, u"StreamingLevels") == 1 && next.Get<ScriptObject*>(u"m_EntryLevel") == &level && next.Get<std::u16string>(u"m_EntryPackage") == u"Between", "it is nobody's part any more");
            Expect(!in(graph, u"ParentSequence") && count(main, u"SequenceObjects") == 1 && count(main, u"NestedSequences") == 0, "and neither are its event graphs");
            state.audio = &make(u"Engine.AudioDevice"), put(*info, u"StreamingLevels", &between);
            Expect(prepare(u"01_Bus", u"Between") && yes(here, u"bIsUISound") && yes(own, u"bIsUISound") && !yes(other, u"bIsUISound"), "what is heard there goes on");
            state.audio = nullptr, yes(between, u"bIsVisible") = true, state.hidden_levels = { state.levels[1] }, state.levels.resize(1);
            put(*info, u"StreamingLevels", &between);
            Expect(prepare(u"01_Bus", u"Between") && next.Get<ScriptObject*>(u"m_EntryLevel") == &level, "one that just went with another part of the world");
            state.hidden_levels.clear(), yes(between, u"bIsVisible") = true;
            put(*info, u"StreamingLevels", &between);
            level.pending_kill = true;
            Expect(!prepare(u"01_Bus", u"Between"), "but not one that is about to be cleared away");
            level.pending_kill = false, Field<ScriptArray>(machine, *info, u"StreamingLevels").count = 0;
        }

        void Entries()
        {
            ScriptObject& op = links(make(u"SeqAct_ChapterEntryLocation"), { u"Out" });
            state.chapter_was_chosen = false, state.chapter.entry = 3, step(op, 0x82C00040);
            Expect(whole(op, u"m_EntryID") == 6 && fired(op) == 0, "where the game told the player to come out");
            state.chapter_was_chosen = true, step(op, 0x82C00040);
            Expect(whole(op, u"m_EntryID") == 3, "or where they chose to");

            ScriptObject& ask = links(make(u"OurGameFramework.SeqAct_GetURLParam"), { u"Found", u"Not found" });
            const Members address = Inside(machine, *engine, u"LastURL");
            ScriptArray& options = address.Get<ScriptArray>(u"Op");
            ResizeArray(address.ElementOf(u"Op"), options, 1), *reinterpret_cast<std::u16string*>(options.data) = u"Chapter=01_Bus";
            text(ask, u"ParamName") = u"chapter", step(ask, 0x82A5A220);
            Expect(fired(ask) == 0 && text(ask, u"StringResult") == u"01_Bus", "what the address says");
            text(ask, u"ParamName") = u"team", step(ask, 0x82A5A220);
            Expect(fired(ask) == 1 && text(ask, u"StringResult") == u"01_Bus", "or does not say");
        }

        void Parts()
        {
            Expect(!WaitsForParts(machine, state), "without a player nothing is waited for");
            player = &make(u"SHPlayerController"), in(*player, u"Player") = &make(u"Engine.LocalPlayer"), in(*info, u"ControllerList") = player;
            Expect(!WaitsForParts(machine, state), "nor where no parts belong");
            ScriptObject &area = make(u"Engine.LevelStreamingVolume"), &shape = make(u"Engine.CylinderComponent"), &street = part(u"Street", false), &level = make(u"Water", u"Street.Level");
            in(shape, u"Owner") = &area, real(shape, u"CollisionHeight") = real(shape, u"CollisionRadius") = 50;
            state.levels[0].actors.push_back(&area), put(area, u"StreamingLevels", &street), put(area, u"StreamingLevels", static_cast<ScriptObject*>(nullptr));
            Expect(!WaitsForParts(machine, state), "an area without a shape");
            in(area, u"CollisionComponent") = &shape;
            Expect(WaitsForParts(machine, state), "a part of the world that belongs here");
            in(street, u"LoadedLevel") = &level;
            Expect(WaitsForParts(machine, state), "that is loaded, but not there yet");
            state.levels.resize(2), state.levels[1].object = &level, state.levels[1].leaving = true;
            Expect(WaitsForParts(machine, state), "or on its way out");
            state.levels[1].leaving = false;
            Expect(!WaitsForParts(machine, state), "until it is there");
            yes(street, u"bHasUnloadRequestPending") = true;
            Expect(WaitsForParts(machine, state), "unless it is to go");
            yes(area, u"bDisabled") = true;
            Expect(!WaitsForParts(machine, state), "areas can be switched off");
            yes(area, u"bDisabled") = false, real(shape, u"CollisionHeight") = 0;
            Expect(!WaitsForParts(machine, state), "or elsewhere");
            yes(area, u"bTestDistanceToVolume") = true, in(area, u"BrushComponent") = &shape;
            bool refused = false;
            try
            {
                WaitsForParts(machine, state);
            }
            catch (const NotWritten&)
            {
                refused = true;
            }
            Expect(refused, "how far away an area is, is not known yet");
            yes(area, u"bTestDistanceToVolume") = false, real(shape, u"CollisionHeight") = 50;
        }

        void Travels()
        {
            ScriptObject& op = links(make(u"SeqAct_ChapterTravel"), {});
            uint8_t& way = byte(op, u"ChapterTravelState");
            Inside(machine, op, u"m_Data").Get<int32_t>(u"m_EntryID") = 9, text(op, u"SaveName") = u"On the way";
            real(op, u"InitialUpdateDelay") = 1, real(op, u"TravelUpdateDelay") = 2, real(op, u"StreamUpdateDelay") = 3, real(op, u"SaveUpdateDelay") = 4, yes(op, u"bShowLoadingScreen") = true;
            int shown = 0, stopped = 0;
            state.loading_films.show = [&](const std::u16string&) { return shown++, false; };
            state.loading_films.stop = [&](float after, bool to_the_end, bool at_once) { return stopped += after == 0 && !to_the_end && at_once, false; };
            const auto goes_on = [&](float seconds) { return UpdateChapterStep(machine, state, op, 0x82C00358, seconds); };
            Expect(!UpdateChapterStep(machine, state, op, 0x82C00359, 0), "another step");
            state.chapter.is_saved = true, step(op, 0x82C002F0);
            Expect(way == 1 && yes(op, u"bLatentExecution") && state.chapter.entry == 9 && state.chapter.arrives && state.chapter_was_chosen && !state.chapter.is_saved && state.chapter.since == 100 && shown > 0, "a journey begins, with a film");
            Expect(goes_on(0.5f) == false && way == 1 && real(op, u"UpdateDelay") == 0.5f, "it takes its time");
            Expect(goes_on(0.5f) == false && way == 2 && real(op, u"UpdateDelay") == 2, "the next parts are on their way");
            Expect(goes_on(2) == false && way == 2 && real(op, u"UpdateDelay") == 3, "until they are all there");
            yes(*Steps::ActorsOf(machine, state, u"Engine.LevelStreamingVolume")[0], u"bDisabled") = true;
            goes_on(3);
            Expect(way == 0 && stopped == 1, "a game that can't be saved ends the journey");
            Expect(goes_on(9) == true, "which is then over");
            way = 1, real(op, u"UpdateDelay") = 0, goes_on(0);
            Expect(way == 1, "it only begins once something is on its way");
            state.chapter.level_was_asked_for = true, goes_on(2), state.chapter.level_was_asked_for = false;
            Expect(way == 2, "or was, and has come already");

            way = 3, real(op, u"UpdateDelay") = 0, yes(*manager, u"SaveInProgress") = true, goes_on(0);
            Expect(way == 3 && real(op, u"SaveFinished") == 0 && real(op, u"UpdateDelay") == 4, "the game is being saved");
            yes(*manager, u"SaveInProgress") = false, goes_on(4);
            Expect(way == 3 && real(op, u"SaveFinished") == 100, "then it is saved");
            now = 100.5, goes_on(4);
            Expect(way == 3, "but not loaded in the same second");
            now = 101, goes_on(4);
            Expect(way == 0 && stopped == 2, "one that is not known can't be loaded");
            ScriptObject& details = make(u"SHGameSaveDetails");
            text(details, u"save_name") = u"on the WAY", put(*in(*manager, u"Savelist"), u"List", static_cast<ScriptObject*>(nullptr)), put(*in(*manager, u"Savelist"), u"List", &details);
            way = 3, goes_on(4);
            Expect(way == 0 && stopped == 3 && !state.chapter.is_saved, "nor without somebody who does it");
            way = 7, yes(op, u"bShowLoadingScreen") = false, goes_on(4);
            Expect(way == 0 && stopped == 3, "nothing else is known");
            for (const uint8_t from : { uint8_t(2), uint8_t(3) })
            {
                state.subsystems = {}, way = from, real(op, u"UpdateDelay") = 0, goes_on(0);
                Expect(way == 0, "without saved games there is no journey");
            }

            ScriptObject& load = links(make(u"SeqAct_SHLoadGame"), { u"Succeeded", u"Failed" });
            text(load, u"Filename") = u"On the way", step(load, 0x82C65C38);
            Expect(fired(load) == 1, "nothing to load without them");
            state.subsystems = { manager }, state.chapter_was_chosen = true, state.saved.is_own = [](const std::u16string&) { return false; }, step(load, 0x82C65C38);
            Expect(fired(load) == 1 && state.chapter_was_chosen, "nor what somebody else saved");
            state.saved.is_own = {}, step(load, 0x82C65C38);
            Expect(fired(load) == 1 && !state.chapter_was_chosen, "one's own is tried");
            state.loading_films = {};
        }

        void Endings()
        {
            ScriptObject &op = links(make(u"SeqAct_DeduceEnding"), { u"0", u"1", u"2", u"3", u"4", u"5" }, 2), &all = *in(*game, u"GameStats");
            const auto stat = [&](const char16_t* name, int32_t value) {
                put(all, u"Keys", machine.NameFrom(name));
                ScriptArray& values = Field<ScriptArray>(machine, all, u"Values");
                InsertInArray(ElementOf(machine, all, u"Values"), values, values.count, 1);
                InList(machine, all, u"Values", values, values.count - 1).Get<int32_t>(u"Int") = value;
            };
            const auto ending = [&](int32_t way) { return input(op, way), step(op, 0x82B9EA18), fired(op); };
            Expect(ending(0) == 5, "without who chooses the ending there is none");
            state.subsystems = { nullptr, &make(u"EndSelector") };
            Expect(ending(0) == 1 && ending(1) == 3, "who did nothing gets the worse ones");
            stat(u"enemy.spawned.a", 8), stat(u"enemy.spawned.b", 4), stat(u"enemy.killed.a", 3), stat(u"enemy.incapacitatednotkilled.a", 5), stat(u"jp.decision", 0), stat(u"ravine.decision", 1);
            const Judgement j = JudgePlayer(machine, state);
            Expect(j.met == 12 && j.killed == 3 && j.spared == 5 && j.killed_share == 25 && j.spared_share == 42 && j.decisions == std::array{ 10, -10 } && j.Sum() == 17 && !j.played, "what counts");
            Expect(ending(0) == 0 && ending(1) == 2, "who is kind gets the better ones");
            stat(u"vatragames", 1);
            Expect(ending(0) == 0, "games are nothing without achievements");
            state.subsystems.push_back(&make(u"OurGameOnlineSubsystem.OurAchievements"));
            Expect(ending(0) == 4 && ending(1) == 4, "but with them there is an ending of their own");
            in(*game, u"GameStats") = nullptr;
            Expect(JudgePlayer(machine, state).Sum() == 0, "nothing was counted");
        }

        void Menu()
        {
            ScriptObject &info_step = make(u"SeqAct_FrontendTransitionInfo"), &who = make(u"SHSignInManager");
            byte(info_step, u"State") = 3, step(info_step, 0x82B9FDA0), state.subsystems.push_back(&who), step(info_step, 0x82B9FDA0);
            Expect(byte(who, u"FrontendTransitionState") == 3, "where the menu is");

            ScriptObject &rain = links(make(u"SeqAct_SHMenuDynamicEffects"), { u"Out" }, 4), &water = make(u"Water");
            for (int i = 0; i < 3; i++)
                Field<float>(machine, rain, machine.NameFrom(u"RaindropsIntensityLevel_" + std::u16string(1, char16_t(u'1' + i)))) = float(2 << i);
            input(rain, 1), step(rain, 0x82C0EB80);
            Expect(fired(rain) == 0, "without water it rains nowhere");
            in(rain, u"FluidActor") = &water, step(rain, 0x82C0EB80);
            Expect(real(water, u"RainDropDelay") == 0.25f, "the more rain, the less time between drops");
            input(rain, 3), step(rain, 0x82C0EB80);
            Expect(count(water, u"WavesState") == 1 && real(water, u"RainDropDelay") == 0.25f, "a wave");
            bool refused = false;
            try
            {
                Field<float>(machine, water, machine.NameFrom(u"RaindropsIntensityLevel_1"));
            }
            catch (const NotWritten&)
            {
                refused = true;
            }
            Expect(refused, "a numbered variable that is not there");

            ScriptObject &depth = make(u"SeqAct_ForceMaximumStereoscopy"), &pictures = make(u"OurEngine.PictureList"), &chain = make(u"Engine.PostProcessChain"), &effect = make(u"Engine.DepthSimulationPostProcess");
            real(depth, u"MaximumStereoscopy") = 0.75f, refused = false;
            try
            {
                step(depth, 0x82C0CDA8);
            }
            catch (const ScriptError&)
            {
                refused = true;
            }
            Expect(refused, "nobody looks");
            ScriptObject &first = make(u"Engine.LocalPlayer"), &view = make(u"OurEngine.OurEngineViewportClient");
            put(*engine, u"GamePlayers", &first), in(first, u"ViewportClient") = &view, in(view, u"PostProcessManager") = &pictures, step(depth, 0x82C0CDA8);
            Expect(real(pictures, u"MaximumStereoscopy") == 0, "nothing is drawn afterwards");
            in(pictures, u"GlobalPostProcessChain") = &chain, put(chain, u"Effects", static_cast<ScriptObject*>(nullptr)), put(chain, u"Effects", &water), put(chain, u"Effects", &effect), step(depth, 0x82C0CDA8);
            Expect(real(pictures, u"MaximumStereoscopy") == 0.75f && real(effect, u"MaxStereoscopy") == 0.75f, "how far apart what both eyes see may be");

            ScriptObject &code = links(make(u"Engine.SequenceOp"), { u"True", u"False" }), &things = make(u"SHPickupsManager");
            step(code, 0x82AEE548);
            Expect(fired(code) == 1, "no code was given");
            state.pickups = &things, yes(things, u"m_Unlocked") = true, step(code, 0x82AEE548);
            Expect(fired(code) == 0, "now one was");
        }

        void Films()
        {
            ScriptObject& op = links(make(u"OurEngine.SeqAct_PlayFullscreenMovie"), { u"Success", u"Failed", u"Finished" });
            text(op, u"MovieName") = u"Falling", whole(op, u"SkipFrames") = 2, whole(op, u"Loops") = 1, yes(op, u"bIsSkippable") = true, real(op, u"DelayInSeconds") = 1.5f;
            const auto run = [&](uint8_t mode) { return byte(op, u"MovieMode") = mode, step(op, 0x82A0AE10), fired(op); };
            Expect(run(0) == 1, "without a player for films none is shown");
            bool plays = false, stands = false;
            int right = 0;
            auto& films = state.loading_films;
            films.plays = [&] { return plays; };
            films.play = [&](const std::u16string& film, bool again, int32_t skipped, bool may_skip) { return right += film == u"Falling" && !again && skipped == 2 && may_skip, plays = true; };
            films.halt = [&] { stands = true; }, films.go_on = [&] { stands = false; };
            films.stop = [&](float after, bool to_the_end, bool at_once) { return right += after == 1.5f && to_the_end != at_once, plays = to_the_end; };
            Expect(run(0) == 0 && right == 1 && yes(op, u"bLatentExecution"), "a film over the whole screen");
            Expect(!UpdateFilmStep(machine, state, op) && fired(op) == -1, "the step waits for it");
            Expect(run(1) == 0 && stands && run(2) == 0 && !stands, "it stands still and goes on");
            Expect(run(9) == -1, "nothing else is known");
            yes(op, u"bWaitForMovie") = true;
            Expect(run(3) == 0 && right == 2, "it plays to its end");
            yes(op, u"bWaitForMovie") = false;
            Expect(run(3) == 1 && right == 3 && !yes(op, u"bLatentExecution"), "or is over at once");
            Expect(UpdateFilmStep(machine, state, op) && fired(op) == 2, "and the step with it");
        }

        void Run() { Chapters(), Entries(), Parts(), Travels(), Endings(), Menu(), Films(); }
    };
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string error;
    ScriptProgram program;
    try
    {
        for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameFramework", Framework() }, std::pair{ u"OurEngine", Ours() }, std::pair{ u"OurGameOnlineSubsystem", Online() }, std::pair{ u"SHGame", Game() } })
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
