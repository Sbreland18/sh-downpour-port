// The player's diary and the notices on the screen: what level scripts add to them, on small packages made here (no game data). The
// comparison with the original is native/parity/script_test.cpp.

#include "collectibles.h"
#include "diary.h"
#include "interface_films.h"
#include "notices.h"
#include "player_settings.h"
#include "sequences.h"
#include "test_words.h"
#include "text.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <map>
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
        words.Usual(), words.Structure("QWord", "whole: A B");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags", root);
        const int32_t actor = cls("Actor", root, "Vector: Location flag: bDeleteMe");
        cls("WorldInfo", actor, "one: Game ControllerList real: TimeSeconds RealTimeSeconds"), cls("GameEngine", root, "things: GamePlayers"), cls("LocalPlayer", root, "one: Actor");
        cls("PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: Player ProfileSettings");
        cls("Texture2D", cls("Texture", root, ""), ""), cls("SoundCue", root, "one: FirstNode whole: MaxConcurrentPlayCount CurrentPlayCount"), cls("AudioDevice", root, "");
        cls("AudioComponent", root, "one: SoundCue CueFirstNode Owner LastOwner things: WaveInstances real: PlaybackTime FadeInStartTime FadeInStopTime FadeInTargetVolume FadeOutStartTime FadeOutStopTime FadeOutTargetVolume CurrAdjustVolumeTargetVolume "
                                    "AdjustVolumeStartTime AdjustVolumeStopTime AdjustVolumeTargetVolume flag: bAllowSpatialization bStopWhenOwnerDestroyed bNoReverb bAutoDestroy bIgnoreForFlushing bIsUISound bWasPlaying bFinished");
        words.Structure("SeqOpInputLink", "flag: bHasImpulse"), words.Structure("SeqOpOutputLink", "flag: bHasImpulse bDisabled text: LinkDesc"), words.Structure("SeqVarLink", "one: ExpectedType text: LinkDesc things: LinkedVariables name: PropertyName flag: bModifiesLinkedObject bAllowAnyType");
        cls("SequenceOp", root, "list-SeqOpInputLink: InputLinks list-SeqOpOutputLink: OutputLinks list-SeqVarLink: VariableLinks things: Targets flag: bCallHandler bActive bLatentExecution bAutoActivateOutputLinks name: HandlerName whole: ActivateCount PlayerIndex");
        cls("SeqVar_Int", root, "whole: IntValue"), cls("SeqVar_Float", root, "real: FloatValue");
        return m.Finish();
    }

    std::vector<uint8_t> Films()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        t.Class("SwfMovie", anything, {}), t.Class("GFxMoviePlayer", anything, { One("MovieInfo", anything) });
        return m.Finish();
    }

    std::vector<uint8_t> Controls()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object");
        Types t{ m, build, anything };
        t.Class("OurPlayerController", m.Import("Engine", "PlayerController"), {});
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor"), step = m.Import("Engine", "SequenceOp");
        Types t{ m, build, anything };
        Words words{ t, {} };
        words.Usual();
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };

        cls("SHPlayerController", m.Import("OurGameFramework", "OurPlayerController"), "");
        words.Structure("GameStat", "byte: Type whole: Int real: Float text: String"), cls("GameStats", anything, "names: Keys list-GameStat: Values flag: bSuspended");
        cls("SHGameInfo", actor, "one: GameStats HUD BookCase MapWorker byte: SHAdventureDifficulty");
        words.Structure("SettingsData", "byte: Type whole: Value1 Value2"), words.Structure("SettingsProperty", "whole: PropertyId SettingsData: Data"), words.Structure("OnlineProfileSetting", "SettingsProperty: ProfileSetting");
        words.Structure("SettingsPropertyPropertyMetaData", "whole: Id name: Name byte: MappingType");
        words.Structure("LocalizedChunk", "name: Token text: Text one: Sound SoundCue names: Flags"), cls("LocalizationTable", anything, "list-LocalizedChunk: Chunks"), cls("LocalizedPackageInfo", anything, "one: mLocalizationTable");

        words.Structure("GuiSound", "name: Ident one: Sound"), words.Structure("HudInfo", "name: TextID text: Text Image flag: bIsPlainText real: Duration DisplayedFor flag: bIsDirty"), words.Structure("HudItems", "list-HudInfo: Data real: DisplayedFor flag: bIsDirty"), words.Structure("HudNotifyIcons", "texts: Icons real: DisplayedFor");
        words.Structure("HudSubtitle", "text: Text real: StartTime Duration flag: bActive bIsSpeech bTrimLeft"), words.Structure("HudSubtitleTrack", "list-HudSubtitle: Subtitles name: TextID real: Elapsed");
        std::vector<Member> tracks = words("HudSubtitleTrack: Tracks flag: bForceUpdate");
        tracks[0].count = 3, t.Class("SHHudSubtitles", anything, tracks);
        cls("SHHudWorker", anything, "one: Movie Subtitles list-HudInfo: PendingInfos HudItems: PendingItems HudNotifyIcons: PendingNotifyIcons real: NotifyAfter NotifyDelay list-GuiSound: Sounds flag: bIsDirty");

        cls("BookCase", anything, "things: Books names: ForbiddenBooks one: CurrentBook"), cls("DiaryBook", cls("BookBase", anything, "name: Identifier things: Contents"), "");
        const int32_t teller = m.Add("Class", "Teller", 0), opened = build.Add(teller, "Opened", 0, kDefined | kNative, { { "Who", "ObjectProperty", kParameter, anything } }, nullptr).object, heard = build.Add(teller, "Heard", 0, kDefined | kNative, { { "What", "NameProperty", kParameter } }, nullptr).object;
        std::vector<Member> nothing;
        m.PutName(m.Data(build.AddClass("Teller", anything, nothing, { { "Opened", opened }, { "Heard", heard } }, 0, "None", teller).defaults), "None");
        const Task open{ "OpenDiary", "one: Controller", "", false, [opened](Code& c, const std::vector<Member>& v) { c.Variable(Op::FinalFunction, opened).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); }, false };
        Task told = open;
        const Task changed{ "OnChanged", "name: Which", "", false, [heard](Code& c, const std::vector<Member>& v) { c.Variable(Op::FinalFunction, heard).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); }, false };
        told.name = "OnTold", With(m, build, words, "Witness", teller, "", { told, changed });
        Task store = open;
        store.name = "SaveProfile", store.parameters = "one: PC delegate: InOnFinished", store.result = "flag: ReturnValue";
        With(m, build, words, "Profile", teller, "list-SettingsPropertyPropertyMetaData: ProfileMappings list-OnlineProfileSetting: ProfileSettings delegate: __NotifySettingValueUpdated__Delegate", { store, changed });
        words.Structure("Collectible", "one: Resource text: TextID flag: bUnlocked"), cls("Collectibles", anything, "name: TipTextID list-Collectible: Items");
        words.Structure("UnlockableWeapon", "flag: m_Unlocked"), cls("SHPickupsManager", anything, "list-UnlockableWeapon: m_UnlockableRecords");
        cls("SeqAct_UnlockCollectibleItem", step, "byte: CollectibleItem"), cls("SeqCond_IsCollectibleItemUnlocked", step, "byte: CollectibleItem"), cls("SeqAct_SetProfileSettingsValue", step, "name: ValueName"), cls("SeqAct_GetProfileSettingsValue", step, "name: ValueName");
        const int32_t content = With(m, build, words, "DiaryContent", teller, "name: Identifier one: BookIcon whole: TimeStamp flag: bDirty", { open });
        words.Structure("TipRecord", "name: BriefTextID FullTextID"), words.Structure("MysteryRecord", "name: Identifier names: Tags one: Renderer");
        cls("Tips", content, "list-TipRecord: Records name: LastAddedRecord"), cls("Notes", content, "names: Records name: LastAddedRecord"), cls("Mysteries", content, "list-MysteryRecord: Records name: LastAddedRecord");
        words.Structure("ObjectiveRecord", "name: TitleId TextID whole: Count MaxCount flag: bEasy bNormal bHard byte: State"), words.Structure("ObjectiveStateIcon", "one: Screen Page");
        cls("Objectives", content, "list-ObjectiveRecord: Records list-ObjectiveStateIcon: StateIcons one: ObjectiveAddedSound ObjectiveCompleteSound");
        const int32_t objective = m.Add("Class", "SHObjective", 0);
        std::vector<std::pair<const char*, int32_t>> hears;
        for (const char* const one : { "OnAddObjective", "OnRemoveObjective", "OnSetObjectiveState" })
            hears.push_back({ one, build.Add(objective, one, 0, kDefined | kNative, { { "Action", "ObjectProperty", kParameter, anything } }, nullptr).object });
        std::vector<Member> its = words("one: m_MapComponent ObjectiveRecord: Record");
        m.PutName(m.Data(build.AddClass("SHObjective", actor, its, hears, 0, "None", objective).defaults), "None");
        cls("SeqAct_SetObjectiveState", step, "byte: RecordState flag: RecordNotifyPlayer RecordOpenDiary");
        words.Structure("SHMapInfo", "text: PathName"), With(m, build, words, "SHMapWorker", teller, "list-SHMapInfo: CollectedMaps flag: bForceUpdate", { open });
        cls("SeqAct_AddTip", step, "name: TipBriefText TipFullText flag: bTipNotify bTipOpenDiary"), cls("SeqAct_AddNote", step, "name: RecordID flag: bRecordNotify bRecordOpenDiary");
        cls("SeqAct_AddMystery", step, "one: RecordRenderer names: RecordTags flag: bRecordNotify bRecordOpenDiary"), cls("SeqAct_InsertMapToDiary", step, "one: Map things: Maps flag: bNotifyPlayer bOpenDiary");
        cls("SeqAct_SetDiaryEnabled", step, ""), cls("SeqAct_Subtitle", step, "name: TextID real: DisplayFor");
        return m.Finish();
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"GFxUI", Films() }, std::pair{ u"OurGameFramework", Controls() }, std::pair{ u"SHGame", Game() } })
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
        int made = 0;
        const auto make = [&](const std::u16string& kind) -> ScriptObject& { made++; return *world.Create(program.Find(kind), u"Thing" + std::u16string(1, char16_t(u'A' + made / 26)) + char16_t(u'a' + made % 26)); };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto whole = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto named = [&](ScriptObject& o, const char16_t* n) -> ScriptName& { return Field<ScriptName>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto name = [&](const char16_t* text) { return machine.NameFrom(text); };
        const auto text = [&](ScriptName n) { return world.Names().Text(n); };
        const auto one_more = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& all = list(o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            return InList(machine, o, n, all, all.count - 1);
        };
        const auto put_names = [&](const ObjectVariable& element, ScriptArray& all, std::initializer_list<const char16_t*> what) {
            ResizeArray(element, all, int32_t(what.size()));
            int32_t i = 0;
            for (const char16_t* one : what)
                reinterpret_cast<ScriptName*>(all.data)[i++] = name(one);
        };
        const auto names_of = [&](const ScriptArray& all) {
            std::u16string joined;
            for (int32_t i = 0; i < all.count; i++)
                joined += text(reinterpret_cast<const ScriptName*>(all.data)[i]) + u" ";
            return joined;
        };
        const auto refused = [&]<typename Problem>(const std::function<void()>& what, Problem*) {
            try
            {
                what();
            }
            catch (const Problem&)
            {
                return true;
            }
            return false;
        };
        NotWritten* const not_written = nullptr;
        ScriptError* const wrong = nullptr;

        // A game with a player, a diary and a screen
        ScriptObject &info = make(u"Engine.WorldInfo"), &game = make(u"SHGame.SHGameInfo"), &numbers = make(u"SHGame.GameStats"), &engine = make(u"Engine.GameEngine"), &local = make(u"Engine.LocalPlayer"), &player = make(u"SHGame.SHPlayerController");
        state.levels.emplace_back().actors = { &info }, state.engine = &engine;
        in(info, u"Game") = &game, in(info, u"ControllerList") = &player, real(info, u"RealTimeSeconds") = 72.9f, in(game, u"GameStats") = &numbers;
        Steps::Append(machine, engine, u"GamePlayers", &local), in(local, u"Actor") = &player;
        ScriptObject& profile = *(in(player, u"ProfileSettings") = &make(u"SHGame.Profile"));
        one_more(profile, u"ProfileMappings").Get<int32_t>(u"Id") = 50;
        const Members setting = one_more(profile, u"ProfileSettings").Inside(u"ProfileSetting");
        setting.Get<int32_t>(u"PropertyId") = 50, setting.Inside(u"Data").Get<uint8_t>(u"Type") = 1;
        int32_t& tips_wanted = setting.Inside(u"Data").Get<int32_t>(u"Value1");
        tips_wanted = 1;
        ScriptObject &screen = make(u"SHGame.SHHudWorker"), &film = make(u"GFxUI.GFxMoviePlayer"), &words_on_it = make(u"SHGame.SHHudSubtitles"), &cue = make(u"Engine.SoundCue"), &device = make(u"Engine.AudioDevice");
        in(game, u"HUD") = &screen, in(screen, u"Movie") = &film, in(screen, u"Subtitles") = &words_on_it;
        one_more(screen, u"PendingInfos"), one_more(screen, u"PendingInfos"), one_more(screen, u"PendingInfos");
        one_more(screen, u"Sounds").Get<ScriptName>(u"Ident") = name(u"Notify");
        const Members sound = one_more(screen, u"Sounds");
        sound.Get<ScriptName>(u"Ident") = name(u"TipDisplay"), sound.Get<ScriptObject*>(u"Sound") = &cue;
        real(screen, u"NotifyDelay") = 0.5f;
        state.audible = true, state.audio = &device, FilmsOf(state).by_player[&film] = std::make_shared<InterfaceFilm>();
        bool& shows = FilmsOf(state).by_player[&film]->shown = true;
        ScriptObject &shelf = make(u"SHGame.BookCase"), &other_book = make(u"SHGame.BookBase"), &diary = make(u"SHGame.DiaryBook"), &tips = make(u"SHGame.Tips"), &notes = make(u"SHGame.Notes"), &mysteries = make(u"SHGame.Mysteries");
        in(game, u"BookCase") = &shelf, named(other_book, u"Identifier") = name(u"Book"), named(diary, u"Identifier") = name(u"Diary");
        Steps::Append(machine, shelf, u"Books", nullptr), Steps::Append(machine, shelf, u"Books", &other_book), Steps::Append(machine, shelf, u"Books", &diary);
        for (const auto& [part, called] : { std::pair{ &tips, u"Tips" }, std::pair{ &notes, u"Notes" }, std::pair{ &mysteries, u"Mysteries" } })
            named(*part, u"Identifier") = name(called), Steps::Append(machine, diary, u"Contents", part);
        ScriptObject& picture = *world.Create(program.Find(u"Engine.Texture2D"), u"Icons.New");
        in(notes, u"BookIcon") = &picture;
        std::vector<std::pair<ScriptObject*, ScriptObject*>> opened;
        std::vector<std::pair<ScriptObject*, ScriptName>> told;
        machine.Register(u"SHGame.Teller.Heard", [&](NativeCall& c) { told.push_back({ c.self, c.Get<ScriptName>(0) }); });
        machine.Register(u"SHGame.Teller.Opened", [&](NativeCall& c) { opened.push_back({ c.self, c.Get<ScriptObject*>(0) }); });
        const auto counted = [&](const char16_t* what) {
            const ScriptArray& keys = list(numbers, u"Keys");
            for (int32_t i = 0; i < keys.count; i++)
                if (reinterpret_cast<ScriptName*>(keys.data)[i] == name(what))
                    return InList(machine, numbers, u"Values", list(numbers, u"Values"), i).Get<int32_t>(u"Int");
            return 0;
        };

        // The game's texts
        ScriptObject &package = make(u"SHGame.LocalizedPackageInfo"), &table = make(u"SHGame.LocalizationTable");
        state.texts.push_back({ u"Loc_Diary", &package }), in(package, u"mLocalizationTable") = &table;
        const auto line = [&](const char16_t* token, const char16_t* what, ScriptObject* of = nullptr, std::initializer_list<const char16_t*> flags = {}) {
            const Members one = one_more(table, u"Chunks");
            one.Get<ScriptName>(u"Token") = name(token), one.Get<std::u16string>(u"Text") = what, one.Get<ScriptObject*>(u"SoundCue") = of;
            put_names(one.ElementOf(u"Flags"), one.Get<ScriptArray>(u"Flags"), flags);
        };
        line(u"Run", u"Run!"), line(u"Hide", u"Hide."), line(u"Hide.easy", u"Hide in a cupboard."), line(u"Hide.hard", u""), line(u"Use", u"Press %input:Use% to use it."), line(u"Half", u"Half of 100%");

        // Notices
        const auto notice = [&](int32_t i = 1) { return InList(machine, screen, u"PendingInfos", list(screen, u"PendingInfos"), i); };
        const auto shown = [&](const char16_t* what) {
            notice().Get<std::u16string>(u"Text").clear(), yes(screen, u"bIsDirty") = false, notice().Get<bool>(u"bIsDirty") = false;
            ShowBriefText(machine, state, screen, name(what), 5.0f);
            return notice().Get<std::u16string>(u"Text");
        };
        uint8_t& level = Field<uint8_t>(machine, game, u"SHAdventureDifficulty");
        level = 1;
        Expect(shown(u"Diary.Run") == u"Run!" && notice().Get<bool>(u"bIsPlainText") && notice().Get<float>(u"Duration") == 5 && notice().Get<float>(u"DisplayedFor") == 5 && notice().Get<bool>(u"bIsDirty") && yes(screen, u"bIsDirty") &&
                   notice(0).Get<std::u16string>(u"Text").empty() && whole(cue, u"CurrentPlayCount") == 1, "a short text on the screen, with a sound");
        ScriptObject& heard = *state.sounds.at(0);
        Expect(in(heard, u"SoundCue") == &cue && yes(heard, u"bIsUISound") && yes(heard, u"bAutoDestroy") && yes(heard, u"bIgnoreForFlushing") && yes(heard, u"bWasPlaying") && !yes(heard, u"bAllowSpatialization") && !yes(heard, u"bNoReverb") &&
                   !yes(heard, u"bStopWhenOwnerDestroyed"), "which comes from nowhere");
        Expect(shown(u"Diary.Hide") == u"Hide.", "for whom it is neither easy nor hard");
        level = 0;
        Expect(shown(u"Diary.Hide") == u"Hide in a cupboard." && shown(u"Run") == u"Run!", "a tip for beginners");
        level = 2;
        Expect(shown(u"Diary.Hide") == u"Hide.", "an empty one doesn't count");
        level = 7;
        Expect(shown(u"Half") == u"Half of 100%" && shown(u"Diary.What") == u"?INT?Diary.What?", "one that there is not");
        Expect(refused([&] { shown(u"Use"); }, not_written), "with pictures of keys is not written, and says so");
        shows = false;
        Expect(shown(u"Run").empty() && !yes(screen, u"bIsDirty"), "nothing while the screen can't be seen");
        shows = true, in(screen, u"Movie") = nullptr;
        Expect(shown(u"Run").empty(), "or without a film for it");
        in(screen, u"Movie") = &film, tips_wanted = 0;
        Expect(shown(u"Run").empty() && !yes(screen, u"bIsDirty"), "or if the player wants no tips");
        tips_wanted = 1, state.audio = nullptr;
        Expect(shown(u"Run") == u"Run!" && whole(cue, u"CurrentPlayCount") == int32_t(state.sounds.size()), "without sound");
        state.audio = &device, sound.Get<ScriptObject*>(u"Sound") = nullptr;
        const size_t before = state.sounds.size();
        Expect(shown(u"Run") == u"Run!" && state.sounds.size() == before, "nor with a sound that is missing");
        sound.Get<ScriptObject*>(u"Sound") = &cue, ResizeArray(ElementOf(machine, screen, u"PendingInfos"), list(screen, u"PendingInfos"), 1);
        Expect(refused([&] { ShowBriefText(machine, state, screen, name(u"Run"), 1); }, wrong), "a screen without a place for it");
        one_more(screen, u"PendingInfos");
        Expect(refused([&] { ShowTask(machine, screen, name(u"Run"), u"", 1); }, wrong), "nor for what there is to do");
        one_more(screen, u"PendingInfos");

        Expect(AddressOf(machine, nullptr).empty() && AddressOf(machine, &picture) == u"img://" + [&] { std::u16string p = PathOf(machine, &picture); for (char16_t& c : p) c = c == u'.' ? u'/' : c; return p; }(), "where a picture is");
        ScriptObject& movie = make(u"GFxUI.SwfMovie");
        Expect(AddressOf(machine, &movie) == u"gfx://" + PathOf(machine, &movie) && AddressOf(machine, &film) == PathOf(machine, &film) && (in(film, u"MovieInfo") = &movie) && AddressOf(machine, &film) == u"gfx://" + PathOf(machine, &movie) &&
                   AddressOf(machine, &cue) == PathOf(machine, &cue), "or a film, or what shows one; anything else has only its name");
        const Members icons = Inside(machine, screen, u"PendingNotifyIcons");
        const ScriptArray& all_icons = icons.Get<ScriptArray>(u"Icons");
        shows = false, yes(screen, u"bIsDirty") = false;
        ShowNewIcon(machine, state, screen, u"img://A", true);
        Expect(all_icons.count == 1 && icons.Get<float>(u"DisplayedFor") == 1 && real(screen, u"NotifyAfter") == 0 && yes(screen, u"bIsDirty"), "a small picture");
        shows = true, ShowNewIcon(machine, state, screen, u"img://B", false);
        const bool silent = real(screen, u"NotifyAfter") == 0;
        ShowNewIcon(machine, state, screen, u"IMG://a", true);
        Expect(silent && all_icons.count == 2 && real(screen, u"NotifyAfter") == 0.5f && reinterpret_cast<std::u16string*>(all_icons.data)[1] == u"img://B", "each only once, and its sound a little later");

        // Steps
        const auto step = [&](const char16_t* kind) -> ScriptObject& {
            ScriptObject& op = make(std::u16string(u"SHGame.SeqAct_") + kind);
            one_more(op, u"InputLinks").Get<bool>(u"bHasImpulse") = true, one_more(op, u"InputLinks"), whole(op, u"PlayerIndex") = -1;
            return op;
        };
        const auto pressed = [&](ScriptObject& op, int32_t i) { for (int32_t k = 0; k < 2; k++) Steps::Input(machine, op, k).Get<bool>(u"bHasImpulse") = k == i; };

        // Whether each of them tells an object that the script names
        {
            ScriptObject& witness = make(u"SHGame.Witness");
            const auto tells = [&](const char16_t* kind, uint32_t function) {
                ScriptObject& op = step(kind);
                yes(op, u"bCallHandler") = true, named(op, u"HandlerName") = name(u"OnTold"), Steps::Append(machine, op, u"Targets", &witness), opened.clear();
                return (ActivateDiaryStep(machine, state, op, function) || ActivateCollectibleStep(machine, state, op, function) || ActivateSettingStep(machine, state, op, function)) && opened.size() == 1 && opened[0] == std::pair(&witness, &op);
            };
            in(game, u"BookCase") = nullptr;
            Expect(tells(u"AddTip", 0x82AD1CC8) && tells(u"AddNote", 0x82AC8948) && tells(u"AddMystery", 0x82AD42E8) && tells(u"InsertMapToDiary", 0x82ACBD38) && tells(u"Subtitle", 0x82AE07B8) && tells(u"UnlockCollectibleItem", 0x82B9E498) && tells(u"SetProfileSettingsValue", 0x82A64540), "each kind of step says that it was here");
            in(game, u"BookCase") = &shelf, opened.clear();
        }

        // Tips
        {
            ScriptObject& op = step(u"AddTip");
            const auto go = [&] { return ActivateDiaryStep(machine, state, op, 0x82AD1CC8); };
            const ScriptArray& all = list(tips, u"Records");
            named(op, u"TipBriefText") = name(u"Diary.Run");
            Expect(go() && all.count == 0 && text(named(tips, u"LastAddedRecord")) == u"Diary.Run" && counted(u"diary.collected.Tips") == 0 && !yes(tips, u"bDirty"), "a tip without more to read is not kept");
            notice().Get<std::u16string>(u"Text").clear(), yes(op, u"bTipNotify") = true, named(op, u"TipFullText") = name(u"Diary.Hide");
            go();
            Expect(all.count == 1 && notice().Get<std::u16string>(u"Text") == u"Run!" && notice().Get<float>(u"Duration") == 5 && counted(u"diary.collected.Tips") == 1 && yes(tips, u"bDirty") && whole(tips, u"TimeStamp") == 72 && opened.empty(),
                   "a tip that is kept, and shown for five seconds");
            const Members one = InList(machine, tips, u"Records", all, 0);
            Expect(text(one.Get<ScriptName>(u"BriefTextID")) == u"Diary.Run" && text(one.Get<ScriptName>(u"FullTextID")) == u"Diary.Hide", "with both of its texts");
            notice().Get<std::u16string>(u"Text").clear(), yes(op, u"bTipOpenDiary") = true, named(tips, u"LastAddedRecord") = {};
            go();
            Expect(all.count == 1 && notice().Get<std::u16string>(u"Text").empty() && opened.empty() && named(tips, u"LastAddedRecord") == ScriptName{}, "but not twice");
            named(op, u"TipBriefText") = name(u"Diary.Half"), in(game, u"HUD") = nullptr, go(), in(game, u"HUD") = &screen;
            Expect(all.count == 2 && opened.size() == 1 && opened[0] == std::pair(&tips, &player) && counted(u"diary.collected.Tips") == 2, "the diary opens there, for the player");
        }
        // Notes
        {
            ScriptObject& op = step(u"AddNote");
            const auto go = [&](const char16_t* what) { named(op, u"RecordID") = what ? name(what) : ScriptName{}; return ActivateDiaryStep(machine, state, op, 0x82AC8948); };
            go(nullptr);
            const ScriptArray& all = list(notes, u"Records");
            Expect(all.count == 0 && !yes(notes, u"bDirty"), "no note");
            go(u"Letter");
            Expect(names_of(all) == u"Letter " && all_icons.count == 2 && yes(notes, u"bDirty") && whole(notes, u"TimeStamp") == 72 && counted(u"diary.collected.Notes") == 1 && opened.size() == 1, "a note");
            yes(op, u"bRecordNotify") = yes(op, u"bRecordOpenDiary") = true, go(u"Letter");
            Expect(all.count == 1 && opened.size() == 1 && all_icons.count == 2, "only once");
            go(u"Ticket");
            Expect(names_of(all) == u"Letter Ticket " && text(named(notes, u"LastAddedRecord")) == u"Ticket" && all_icons.count == 3 && reinterpret_cast<std::u16string*>(all_icons.data)[2] == AddressOf(machine, &picture) && opened.back().first == &notes,
                   "with its picture, and the diary opens there");
        }
        // Mysteries
        {
            ScriptObject& op = step(u"AddMystery");
            const auto go = [&](ScriptObject* what, std::initializer_list<const char16_t*> tags) {
                in(op, u"RecordRenderer") = what, put_names(ElementOf(machine, op, u"RecordTags"), list(op, u"RecordTags"), tags);
                return ActivateDiaryStep(machine, state, op, 0x82AD42E8);
            };
            const ScriptArray& all = list(mysteries, u"Records");
            const auto record = [&](int32_t i) { return InList(machine, mysteries, u"Records", all, i); };
            const auto order = [&] {
                std::u16string joined;
                for (int32_t i = 0; i < all.count; i++)
                    joined += names_of(record(i).Get<ScriptArray>(u"Tags")) + u"/ ";
                return joined;
            };
            go(nullptr, {});
            Expect(all.count == 0 && counted(u"items.pickedup.mystery") == 1 && !yes(mysteries, u"bDirty"), "a mystery without a film counts, but is none");
            ScriptObject *const a = &make(u"GFxUI.SwfMovie"), *const b = &make(u"GFxUI.SwfMovie"), *const c = &make(u"GFxUI.SwfMovie"), *const d = &make(u"GFxUI.SwfMovie"), *const e = &make(u"GFxUI.SwfMovie");
            go(a, { u"Town", u"Bus" }), go(b, { u"Mine" });
            Expect(order() == u"Town Bus / Mine / " && record(0).Get<ScriptObject*>(u"Renderer") == a && text(record(0).Get<ScriptName>(u"Identifier")) == PathOf(machine, a) && counted(u"diary.collected.Mysteries") == 2 && all_icons.count == 3 && opened.size() == 2,
                   "each with its tags, at the end");
            go(c, { u"Fire", u"Bus" });
            Expect(order() == u"Town Bus / Fire Bus / Mine / ", "or behind the one that it belongs to");
            go(d, { u"Bus", u"Mine" });
            Expect(order() == u"Town Bus / Fire Bus / Bus Mine / Mine / ", "the last of them, by its first tag that any has");
            yes(op, u"bRecordNotify") = yes(op, u"bRecordOpenDiary") = true, in(mysteries, u"BookIcon") = &movie;
            whole(mysteries, u"TimeStamp") = 0, go(a, {});
            Expect(all.count == 4 && counted(u"diary.collected.Mysteries") == 4 && all_icons.count == 3 && named(mysteries, u"LastAddedRecord") == record(0).Get<ScriptName>(u"Identifier") && whole(mysteries, u"TimeStamp") == 72 && opened.size() == 3,
                   "one that is there already is only looked at again");
            go(e, { u"Mine" });
            Expect(order() == u"Town Bus / Fire Bus / Bus Mine / Mine / Mine / " && all_icons.count == 4 && opened.back() == std::pair(&mysteries, &player) && counted(u"items.pickedup.mystery") == 7, "a new one has its picture shown");
        }
        // What there is to do, as an objective passes it on from a step
        {
            ScriptObject &tasks = make(u"SHGame.Objectives"), &one = make(u"SHGame.SHObjective"), &other = make(u"SHGame.SHObjective"), &op = step(u"SetObjectiveState"), &mark = make(u"Engine.Actor"), &done = make(u"Engine.SoundCue");
            RegisterDiary(machine, state);
            const auto opened_before = opened;
            const auto go = [&](const char16_t* what, ScriptObject& to) { opened.clear(), machine.Event(to, what, &op); };
            const auto throws = [&](const char16_t* what) {
                try
                {
                    go(what, one);
                }
                catch (const ScriptError& e)
                {
                    return std::string_view(e.what()).find("without a diary") != std::string_view::npos;
                }
                return false;
            };
            Expect(throws(u"OnAddObjective") && throws(u"OnRemoveObjective") && throws(u"OnSetObjectiveState"), "an objective needs a diary");
            named(tasks, u"Identifier") = name(u"Objectives"), Steps::Append(machine, diary, u"Contents", &tasks), in(tasks, u"BookIcon") = &picture;
            for (int i = 0; i < 4; i++)
                one_more(tasks, u"StateIcons").Get<ScriptObject*>(u"Screen") = i == 1 ? &picture : nullptr;
            in(tasks, u"ObjectiveAddedSound") = &cue, in(tasks, u"ObjectiveCompleteSound") = &done;
            const Members its = Inside(machine, one, u"Record");
            its.Get<ScriptName>(u"TitleId") = name(u"Flee"), its.Get<bool>(u"bNormal") = true, its.Get<int32_t>(u"MaxCount") = 2, its.Get<uint8_t>(u"State") = 1;
            Inside(machine, other, u"Record").Get<ScriptName>(u"TitleId") = name(u"Look");
            const ScriptArray& all = list(tasks, u"Records");
            const auto kept = [&](int32_t i) { return InList(machine, tasks, u"Records", all, i); };
            const auto heard_last = [&](ScriptObject& what) {
                ScriptObject* const last = world.Made().empty() ? nullptr : &const_cast<ScriptObject&>(world.Made().back());
                return last && Steps::Is(machine, *last, u"Engine.AudioComponent") && in(*last, u"SoundCue") == &what;
            };
            const Members text_of_it = notice(2);
            Inside(machine, screen, u"PendingNotifyIcons").Get<float>(u"DisplayedFor") = 0;
            const auto flashes = [&] { return std::exchange(Inside(machine, screen, u"PendingNotifyIcons").Get<float>(u"DisplayedFor"), 0.0f) == 1; };

            level = 0, yes(op, u"RecordNotifyPlayer") = yes(op, u"RecordOpenDiary") = true;
            go(u"OnAddObjective", one);
            Expect(all.count == 1 && opened.empty() && !flashes() && text_of_it.Get<ScriptName>(u"TextID") == ScriptName{} && counted(u"diary.collected.Objectives") == 1 && yes(tasks, u"bDirty") && whole(tasks, u"TimeStamp") == 72,
                   "a task for others is kept, but not told of");
            go(u"OnRemoveObjective", one);
            Expect(all.count == 0 && !flashes(), "and goes in silence");
            level = 1, go(u"OnAddObjective", one);
            Expect(all.count == 1 && text(kept(0).Get<ScriptName>(u"TitleId")) == u"Flee" && kept(0).Get<uint8_t>(u"State") == 1 && kept(0).Get<int32_t>(u"MaxCount") == 2 && opened.size() == 1 && opened[0] == std::pair(&tasks, &player), "one for the player");
            Expect(text(text_of_it.Get<ScriptName>(u"TextID")) == u"Flee" && text_of_it.Get<std::u16string>(u"Image") == u"img://Icons/New" && text_of_it.Get<float>(u"Duration") == 5 && text_of_it.Get<float>(u"DisplayedFor") == 5 && text_of_it.Get<bool>(u"bIsDirty") && flashes() && heard_last(cue), "is on the screen for five seconds");
            go(u"OnAddObjective", one);
            Expect(all.count == 1 && opened.empty() && !flashes(), "but once only");
            yes(op, u"RecordNotifyPlayer") = false, in(other, u"m_MapComponent") = &mark, Inside(machine, other, u"Record").Get<uint8_t>(u"State") = 2;
            go(u"OnAddObjective", other);
            Expect(all.count == 2 && kept(1).Get<uint8_t>(u"State") == 0 && !flashes(), "one with a mark on the map begins anew");

            const auto put = [&](uint8_t to, ScriptObject& which) { return Field<uint8_t>(machine, op, u"RecordState") = to, go(u"OnSetObjectiveState", which); };
            yes(op, u"RecordNotifyPlayer") = true, put(2, one);
            Expect(kept(0).Get<uint8_t>(u"State") == 1 && kept(0).Get<int32_t>(u"Count") == 1 && heard_last(done) && flashes() && opened.size() == 1, "one that is to be done twice");
            put(2, one);
            Expect(kept(0).Get<uint8_t>(u"State") == 2 && kept(0).Get<int32_t>(u"Count") == 2 && its.Get<uint8_t>(u"State") == 1, "is done then");
            put(0, one);
            Expect(kept(0).Get<uint8_t>(u"State") == 0 && kept(0).Get<int32_t>(u"Count") == 0, "or from the beginning");
            put(1, other);
            Expect(kept(1).Get<uint8_t>(u"State") == 1 && Inside(machine, other, u"Record").Get<uint8_t>(u"State") == 1 && opened.empty(), "the mark hears of it");
            flashes(), whole(tasks, u"TimeStamp") = 0, go(u"OnRemoveObjective", one);
            Expect(all.count == 1 && text(kept(0).Get<ScriptName>(u"TitleId")) == u"Look" && flashes() && whole(tasks, u"TimeStamp") == 72, "a task that is taken back");
            yes(tasks, u"bDirty") = false, put(2, one);
            Expect(!yes(tasks, u"bDirty") && opened.empty() && !flashes(), "is not there any more");
            AddObjective(machine, state, tasks, nullptr, true, true), RemoveObjective(machine, state, tasks, nullptr, true), SetObjectiveState(machine, state, tasks, nullptr, 1, true, true);
            Expect(!yes(tasks, u"bDirty") && all.count == 1, "nothing to do");
            opened = opened_before;
        }
        // Maps
        {
            ScriptObject &op = step(u"InsertMapToDiary"), &maps = make(u"SHGame.SHMapWorker"), &other = make(u"Engine.Texture2D");
            const auto go = [&] { return ActivateDiaryStep(machine, state, op, 0x82ACBD38); };
            in(op, u"Map") = &picture;
            Expect(go() && in(op, u"Map") == &picture, "nobody keeps maps");
            in(game, u"MapWorker") = &maps, in(op, u"Map") = nullptr, go();
            Expect(!yes(maps, u"bForceUpdate"), "no map");
            in(op, u"Map") = &picture;
            one_more(maps, u"CollectedMaps"), one_more(maps, u"CollectedMaps").Get<std::u16string>(u"PathName") = Folded(PathOf(machine, &picture));
            yes(op, u"bOpenDiary") = true, go();
            Expect(!in(op, u"Map") && list(op, u"Maps").count == 1 && Steps::At(list(op, u"Maps"), 0) == &picture && yes(maps, u"bForceUpdate") && opened.back() == std::pair(&maps, &player) && opened.size() == 5, "a map that the player has: the diary opens there");
            Steps::Append(machine, op, u"Maps", nullptr), Steps::Append(machine, op, u"Maps", &picture), in(op, u"Map") = &other, go();
            Expect(opened.size() == 6 && in(op, u"Map") == &other, "for the first one only");
            Steps::Append(machine, op, u"Maps", &other);
            Expect(refused(go, not_written), "a new map is not written, and says so");
        }
        // Whether the diary may be opened
        {
            ScriptObject& op = step(u"SetDiaryEnabled");
            const auto go = [&](int32_t input) { pressed(op, input); return ActivateDiaryStep(machine, state, op, 0x82AC6E48) ? names_of(list(shelf, u"ForbiddenBooks")) : u"?"; };
            put_names(ElementOf(machine, shelf, u"ForbiddenBooks"), list(shelf, u"ForbiddenBooks"), { u"Book" });
            Expect(go(1) == u"Book Diary " && go(1) == u"Book Diary ", "the diary is taken away");
            put_names(ElementOf(machine, shelf, u"ForbiddenBooks"), list(shelf, u"ForbiddenBooks"), { u"Diary", u"Book", u"Diary", u"Diary" });
            Expect(go(0) == u"Book ", "and given back");
            ResizeArray(ElementOf(machine, op, u"InputLinks"), list(op, u"InputLinks"), 0);
            Expect(ActivateDiaryStep(machine, state, op, 0x82AC6E48) && names_of(list(shelf, u"ForbiddenBooks")) == u"Book Diary ", "without an input it is taken away");
        }
        // Subtitles
        {
            ScriptObject& op = step(u"Subtitle");
            const auto track = [&](int32_t i) {
                const ObjectVariable& tracks = VariableOf(machine, *words_on_it.type, u"Tracks");
                return Members(machine, *tracks.structure, words_on_it.data + tracks.offset + size_t(i) * tracks.element_size);
            };
            const auto parts = [&](int32_t i) { return track(i).Get<ScriptArray>(u"Subtitles").count; };
            const auto part = [&](int32_t i, int32_t k) { return track(i).InList(u"Subtitles", k); };
            const auto go = [&](const char16_t* what, int32_t input) {
                pressed(op, input), named(op, u"TextID") = what ? name(what) : ScriptName{}, yes(screen, u"bIsDirty") = false;
                return ActivateDiaryStep(machine, state, op, 0x82AE07B8);
            };
            real(op, u"DisplayFor") = 3.5f;
            ScriptObject& usual = *world.Create(program.Find(u"Engine.SoundCue"), u"DefaultSpeechCue");
            line(u"Cry", u"Help!", &cue), line(u"Whisper", u"Psst", &usual), line(u"Thought", u"Hm.", nullptr, { u"Title", u"speech" });
            const std::u16string timed = u"1\n00:00:00,000 --> 00:00:01,500\nFirst\nand more\n2\n00:01:02,250 --> 00:01:03,000\nSecond\n\n\n3\n01:00:00,000 --> 01:00:01,000\nLast\n";
            line(u"Tale", timed.c_str(), &cue, { u"timing" }), line(u"Untimed", u"Only one", nullptr, { u"timing" }), line(u"BadTale", u"1\n00:00 --> 00:01\nX", nullptr, { u"timing" }), line(u"EmptyTale", u"0\n1\n00:00:00,000 --> 00:00:01,500", nullptr, { u"timing" });
            Expect(go(nullptr, 0) && !yes(screen, u"bIsDirty"), "no subtitle");
            track(2).Get<float>(u"Elapsed") = 2, go(u"Diary.Run", 0);
            Expect(parts(2) == 1 && part(2, 0).Get<std::u16string>(u"Text") == u"Run!" && part(2, 0).Get<float>(u"Duration") == 3.5f && !part(2, 0).Get<bool>(u"bIsSpeech") && track(2).Get<ScriptName>(u"TextID") == name(u"Diary.Run") && track(2).Get<float>(u"Elapsed") == 0 &&
                       yes(screen, u"bIsDirty"), "a line that nobody says");
            go(u"Thought", 0);
            Expect(parts(2) == 1 && part(2, 0).Get<bool>(u"bIsSpeech") && !part(2, 0).Get<bool>(u"bTrimLeft"), "one that somebody thinks takes its place");
            go(u"Cry", 0), go(u"Whisper", 0);
            Expect(parts(0) == 1 && parts(1) == 1 && part(1, 0).Get<std::u16string>(u"Text") == u"Help!" && part(0, 0).Get<std::u16string>(u"Text") == u"Psst" && part(0, 0).Get<bool>(u"bIsSpeech"), "what is heard has places of its own");
            go(u"Nothing", 0);
            Expect(part(0, 0).Get<std::u16string>(u"Text") == u"?INT?Nothing?" && !part(0, 0).Get<bool>(u"bIsSpeech"), "a line that is missing");
            ShowSubtitle(machine, state, screen, name(u"Tale"), 1, 0);
            Expect(parts(1) == 3 && part(1, 0).Get<std::u16string>(u"Text") == u"First\nand more" && part(1, 0).Get<float>(u"StartTime") == 0 && part(1, 0).Get<float>(u"Duration") == 1.5f && part(1, 1).Get<std::u16string>(u"Text") == u"Second" &&
                       part(1, 1).Get<float>(u"StartTime") == 62.25f && part(1, 1).Get<float>(u"Duration") == 0.75f && part(1, 2).Get<float>(u"StartTime") == 3600 && !part(1, 0).Get<bool>(u"bTrimLeft") && part(1, 2).Get<bool>(u"bIsSpeech"), "a tale in parts, each with its time");
            ShowSubtitle(machine, state, screen, name(u"Tale"), 1, 1.5f);
            Expect(parts(1) == 2 && part(1, 0).Get<float>(u"StartTime") == 60.75f && part(1, 0).Get<bool>(u"bTrimLeft") && !part(1, 1).Get<bool>(u"bTrimLeft"), "from somewhere in the middle");
            ShowSubtitle(machine, state, screen, name(u"Cry"), 1, 0.5f);
            Expect(part(1, 0).Get<bool>(u"bTrimLeft") && part(1, 0).Get<float>(u"StartTime") == 0, "the same for one without times");
            go(u"Untimed", 0);
            Expect(parts(2) == 1 && part(2, 0).Get<std::u16string>(u"Text") == u"Only one", "one that should have times and has none");
            Expect(refused([&] { go(u"BadTale", 0); }, wrong) && refused([&] { go(u"EmptyTale", 0); }, wrong), "times that are none");
            go(u"Untimed", 0), go(u"Cry", 1);
            Expect(parts(0) == 1 && parts(1) == 0 && parts(2) == 1 && !yes(words_on_it, u"bForceUpdate") && yes(screen, u"bIsDirty"), "one is taken away");
            HideSubtitle(machine, screen, {});
            Expect(parts(0) == 0 && parts(2) == 0 && yes(words_on_it, u"bForceUpdate"), "all of them");
            yes(screen, u"bIsDirty") = false, ShowSubtitle(machine, state, screen, {}, 1, 0);
            const bool looked = yes(screen, u"bIsDirty");
            in(screen, u"Subtitles") = nullptr, go(u"Cry", 0), go(u"Cry", 1);
            Expect(looked && parts(1) == 0 && !yes(screen, u"bIsDirty"), "a screen without subtitles");
            in(game, u"HUD") = nullptr;
            Expect(go(u"Cry", 0) && !Notices(machine, state), "no screen");
        }
        // Things that stay found, and the player's settings
        {
            in(game, u"HUD") = &screen, in(screen, u"Subtitles") = &words_on_it;
            for (int32_t id : { 1, 27, 51, 53, 56, 60 })
            {
                one_more(profile, u"ProfileMappings").Get<int32_t>(u"Id") = id;
                one_more(profile, u"ProfileSettings").Inside(u"ProfileSetting").Get<int32_t>(u"PropertyId") = id;
            }
            const auto kind = [&](int32_t i) { return InList(machine, profile, u"ProfileMappings", list(profile, u"ProfileMappings"), i); };
            const auto value = [&](int32_t i) { return InList(machine, profile, u"ProfileSettings", list(profile, u"ProfileSettings"), i).Inside(u"ProfileSetting").Inside(u"Data"); };
            const auto numbered = [&](int32_t i) { return value(i).Get<uint8_t>(u"Type") == 1 ? value(i).Get<int32_t>(u"Value1") : -100; };
            for (const auto& [i, called] : { std::pair{ 1, u"Shake" }, std::pair{ 2, u"Times" }, std::pair{ 3, u"Text" }, std::pair{ 6, u"Shake" } })
                kind(i).Get<ScriptName>(u"Name") = name(called);
            kind(6).Get<uint8_t>(u"MappingType") = 3, value(3).Get<uint8_t>(u"Type") = 4, value(1).Get<int32_t>(u"Value2") = 7;

            Expect(ChangeSetting(machine, profile, 1, 5) && numbered(1) == 5 && value(1).Get<int32_t>(u"Value2") == 0 && PlayerSetting(machine, state, 1) == 5 && told.empty(), "a setting gets a whole number");
            Expect(ChangeSetting(machine, profile, 1, 0.5f) && value(1).Get<uint8_t>(u"Type") == 5 && value(1).Get<int32_t>(u"Value1") == 0x3F000000 && PlayerSetting(machine, state, 1) == 0, "or a fraction");
            Expect(!ChangeSetting(machine, profile, 60, 5) && numbered(6) == -100 && !ChangeSetting(machine, profile, 99, 5), "not one of another kind, or that there is not");
            Expect(refused([&] { ChangeSetting(machine, profile, 51, 5); }, not_written), "a setting that was a text is not written, and says so");
            ScriptDelegate& wanted = Field<ScriptDelegate>(machine, profile, u"__NotifySettingValueUpdated__Delegate");
            wanted.function = name(u"OnChanged"), ChangeSetting(machine, profile, 1, 6);
            Expect(told.size() == 1 && told[0] == std::pair(&profile, name(u"Shake")), "the settings hear of it");
            ScriptObject& listener = make(u"SHGame.Witness");
            wanted.object = &listener, ChangeSetting(machine, profile, 27, 1);
            Expect(told.size() == 2 && told[1] == std::pair(&listener, name(u"Times")), "or somebody else");
            listener.pending_kill = true, ChangeSetting(machine, profile, 27, 0);
            Expect(told.size() == 2 && numbered(2) == 0, "who is still there");
            wanted = {};

            ScriptObject &setter = step(u"SetProfileSettingsValue"), &number = make(u"Engine.SeqVar_Int"), &fraction = make(u"Engine.SeqVar_Float");
            whole(number, u"IntValue") = 12, real(fraction, u"FloatValue") = 0.25f;
            const auto link = [&](const char16_t* called, std::initializer_list<ScriptObject*> to) {
                const Members one = one_more(setter, u"VariableLinks");
                one.Get<std::u16string>(u"LinkDesc") = called;
                ScriptArray& all = one.Get<ScriptArray>(u"LinkedVariables");
                ResizeArray(one.ElementOf(u"LinkedVariables"), all, int32_t(to.size())), std::copy(to.begin(), to.end(), reinterpret_cast<ScriptObject**>(all.data));
            };
            const auto set = [&](const char16_t* which) { return named(setter, u"ValueName") = name(which), ActivateSettingStep(machine, state, setter, 0x82A64540); };
            Expect(set(u"Shake") && numbered(1) == 6, "a step without a value");
            link(u"Other", { &fraction }), link(u"VALUE", { &number, &fraction }), link(u"Value", { &fraction });
            Expect(set(u"Shake") && numbered(1) == 12 && set(u"Unknown") && numbered(2) == 0, "one sets what its first value says");
            reinterpret_cast<ScriptObject**>(InList(machine, setter, u"VariableLinks", list(setter, u"VariableLinks"), 1).Get<ScriptArray>(u"LinkedVariables").data)[0] = &fraction, set(u"Shake");
            Expect(value(1).Get<int32_t>(u"Value1") == 0x3E800000 && value(1).Get<uint8_t>(u"Type") == 5, "a fraction too");
            const auto get = [&](const char16_t* which) { return named(setter, u"ValueName") = name(which), whole(number, u"IntValue") = 77, real(fraction, u"FloatValue") = 77, ActivateSettingStep(machine, state, setter, 0x82A64450); };
            const auto first = [&](ScriptObject& variable) { reinterpret_cast<ScriptObject**>(InList(machine, setter, u"VariableLinks", list(setter, u"VariableLinks"), 1).Get<ScriptArray>(u"LinkedVariables").data)[0] = &variable; };
            Expect(get(u"Shake") && real(fraction, u"FloatValue") == 0.25f && whole(number, u"IntValue") == 77 && value(1).Get<int32_t>(u"Value1") == 0x3E800000, "one asks for a fraction");
            value(1).Get<uint8_t>(u"Type") = 1, get(u"Shake");
            Expect(real(fraction, u"FloatValue") == 0, "what is no fraction");
            first(number), get(u"Shake");
            Expect(whole(number, u"IntValue") == 0x3E800000 && real(fraction, u"FloatValue") == 77 && get(u"Unknown") && whole(number, u"IntValue") == 77, "one asks for a whole number");
            uint8_t& mapped = InList(machine, profile, u"ProfileMappings", list(profile, u"ProfileMappings"), 1).Get<uint8_t>(u"MappingType");
            const uint8_t was = std::exchange(mapped, uint8_t(1));
            first(fraction), get(u"Shake");
            Expect(real(fraction, u"FloatValue") == -1, "one of a few choices");
            mapped = was, value(1).Get<uint8_t>(u"Type") = 5;
            in(player, u"ProfileSettings") = nullptr;
            Expect(set(u"Shake") && value(1).Get<int32_t>(u"Value1") == 0x3E800000 && get(u"Shake") && real(fraction, u"FloatValue") == 77, "without settings nothing");
            in(player, u"ProfileSettings") = &profile;

            ScriptObject &unlock = step(u"UnlockCollectibleItem"), &ask = make(u"SHGame.SeqCond_IsCollectibleItemUnlocked"), &things = make(u"SHGame.Collectibles"), &weapons = make(u"SHGame.SHPickupsManager");
            for (const char16_t* exit : { u"True", u"False" })
                one_more(ask, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = exit;
            const auto found = [&](uint8_t which) {
                Field<uint8_t>(machine, ask, u"CollectibleItem") = which;
                for (int32_t i = 0; i < 2; i++)
                    Steps::Output(machine, ask, i).Get<bool>(u"bHasImpulse") = false;
                ActivateCollectibleStep(machine, state, ask, 0x82B9E510);
                return Steps::Output(machine, ask, 0).Get<bool>(u"bHasImpulse") && !Steps::Output(machine, ask, 1).Get<bool>(u"bHasImpulse");
            };
            const auto win = [&](uint8_t which) { return Field<uint8_t>(machine, unlock, u"CollectibleItem") = which, ActivateCollectibleStep(machine, state, unlock, 0x82B9E498); };
            const Members shown = Inside(machine, screen, u"PendingItems");
            const ScriptArray& pictures = shown.Get<ScriptArray>(u"Data");
            opened.clear();
            Expect(!found(2) && win(2) && pictures.count == 0, "nothing to collect");
            state.subsystems = { nullptr, &shelf, &things };
            Expect(refused([&] { win(2); }, wrong), "fewer things than there are");
            for (int i = 0; i < 10; i++)
                one_more(things, u"Items").Get<std::u16string>(u"TextID") = u"Diary.Gem" + std::u16string(1, char16_t(u'0' + i));
            const auto thing = [&](int32_t i) { return InList(machine, things, u"Items", list(things, u"Items"), i); };
            line(u"Gem2.label", u"A gem"), line(u"Gem2.text", u"It shines.", &cue), line(u"Gems", u"Gems are kept"), named(things, u"TipTextID") = name(u"Gems");
            thing(2).Get<ScriptObject*>(u"Resource") = &picture, thing(9).Get<bool>(u"bUnlocked") = true;
            for (int i = 0; i < 34; i++)
                one_more(weapons, u"m_UnlockableRecords").Get<bool>(u"m_Unlocked") = i == 1 || i == 4;
            yes(screen, u"bIsDirty") = false, win(10);
            Expect(!yes(screen, u"bIsDirty") && opened.empty() && !found(10) && !found(2) && found(9), "one of ten is found");
            win(9);
            Expect(!yes(screen, u"bIsDirty") && opened.empty(), "which nobody finds again");
            win(2);
            Expect(found(2) && UnlockedCollectibles(machine, things) == 0x204 && numbered(2) == 1 && numbered(4) == 0x204 && numbered(5) == -100 && opened.size() == 1 && opened[0] == std::pair(&profile, &player), "another, which the settings keep");
            const Members gem = shown.InList(u"Data", 0);
            const Members track(machine, *VariableOf(machine, *words_on_it.type, u"Tracks").structure, Inside(machine, words_on_it, u"Tracks").Data());
            const auto said = [&] {
                for (int32_t i = 0; i < 3; i++)
                    if (const Members one(machine, track.Type(), track.Data() + size_t(i) * VariableOf(machine, *words_on_it.type, u"Tracks").element_size); one.Get<ScriptArray>(u"Subtitles").count)
                        return one.InList(u"Subtitles", 0).Get<std::u16string>(u"Text") + (one.InList(u"Subtitles", 0).Get<float>(u"Duration") == 5 && !one.InList(u"Subtitles", 0).Get<bool>(u"bTrimLeft") ? u"" : u"?");
                return std::u16string();
            };
            Expect(pictures.count == 1 && gem.Get<std::u16string>(u"Text") == u"A gem\n2/10" && gem.Get<bool>(u"bIsPlainText") && gem.Get<std::u16string>(u"Image") == AddressOf(machine, &picture) && gem.Get<float>(u"Duration") == 5 &&
                       gem.Get<float>(u"DisplayedFor") == 5 && shown.Get<float>(u"DisplayedFor") == 5 && shown.Get<bool>(u"bIsDirty") && yes(screen, u"bIsDirty"),
                   "its picture, and how many there are");
            Expect(said() == u"It shines." && notice().Get<std::u16string>(u"Text") == u"Gems are kept" && notice().Get<float>(u"Duration") == 5, "what it is, and where to look at it");
            state.pickups = &weapons, shown.Get<float>(u"DisplayedFor") = 8, win(3);
            Expect(numbered(2) == 1 && numbered(4) == 0x20C && numbered(5) == 0x12 && pictures.count == 2 && shown.InList(u"Data", 1).Get<std::u16string>(u"Text") == u"?INT?Diary.Gem3.label?\n3/10" && shown.Get<float>(u"DisplayedFor") == 8, "the weapons are kept too");
            in(info, u"ControllerList") = nullptr, in(game, u"HUD") = nullptr, win(4);
            in(info, u"ControllerList") = &player, in(game, u"HUD") = &screen;
            in(info, u"Game") = nullptr, win(5), in(info, u"Game") = &game;
            in(player, u"ProfileSettings") = nullptr, win(6), in(player, u"ProfileSettings") = &profile;
            Expect(UnlockedCollectibles(machine, things) == 0x27C && opened.size() == 2 && numbered(4) == 0x20C && pictures.count == 3, "without a player, a game, settings or a screen");
            state.subsystems.erase(state.subsystems.begin() + 2), StoreSettings(machine, state);
            Expect(numbered(4) == 0x20C && opened.size() == 3, "the settings are stored without them too");

            state.pickups = nullptr, state.subsystems.clear(), opened.clear(), told.clear();
            for (int32_t i = 0; i < 3; i++)
                ResizeArray(track.ElementOf(u"Subtitles"), reinterpret_cast<ScriptArray&>(*(track.Data() + size_t(i) * VariableOf(machine, *words_on_it.type, u"Tracks").element_size + VariableOf(machine, track.Type(), u"Subtitles").offset)), 0);
        }
        // Without some of it
        {
            in(shelf, u"CurrentBook") = &diary;
            const bool open = DiaryPart(machine, state, u"Tips", u"SHGame.Tips") == &tips;
            in(shelf, u"CurrentBook") = &other_book;
            Expect(open && DiaryPart(machine, state, u"Tips", u"SHGame.Tips") == &tips && !DiaryPart(machine, state, u"Tips", u"SHGame.Notes") && !DiaryPart(machine, state, u"Objectives", u"SHGame.Tips"), "parts of the diary");
            Steps::At(list(diary, u"Contents"), 0), reinterpret_cast<ScriptObject**>(list(diary, u"Contents").data)[0] = nullptr;
            Expect(refused([&] { DiaryPart(machine, state, u"Notes", u"SHGame.Notes"); }, wrong), "one with a page torn out");
            named(diary, u"Identifier") = name(u"Else");
            Expect(!DiaryPart(machine, state, u"Tips", u"SHGame.Tips"), "no diary on the shelf");
            const size_t before_that = opened.size();
            for (const auto& [kind, function] : { std::pair{ u"AddTip", 0x82AD1CC8u }, std::pair{ u"AddNote", 0x82AC8948u }, std::pair{ u"AddMystery", 0x82AD42E8u } })
                ActivateDiaryStep(machine, state, step(kind), function);
            in(game, u"BookCase") = nullptr;
            Expect(!DiaryPart(machine, state, u"Tips", u"SHGame.Tips") && ActivateDiaryStep(machine, state, step(u"SetDiaryEnabled"), 0x82AC6E48) && opened.size() == before_that && counted(u"items.pickedup.mystery") == 7, "no shelf");
            in(info, u"Game") = nullptr;
            Expect(!GameOf(machine, state) && !Notices(machine, state) && !DiaryPart(machine, state, u"Tips", u"SHGame.Tips"), "no game");
            Expect(!ActivateDiaryStep(machine, state, step(u"AddTip"), 0x82000000), "other steps are others'");
        }
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf(g_failures ? "%d failures\n" : "all passed\n", g_failures);
    return g_failures ? 1 : 0;
}
