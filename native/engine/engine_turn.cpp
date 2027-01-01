#include "engine_turn.h"

#include "books.h"
#include "chapters.h"
#include "heard_sounds.h"
#include "interface_films.h"
#include "level_steps.h"
#include "level_streaming.h"
#include "loading_screens.h"
#include "map_changes.h"
#include "notices.h"
#include "player_animations.h"
#include "reach.h"
#include "saving.h"
#include "screen_clouds.h"
#include "sequences.h"
#include "subsystems.h"
#include "text.h"
#include "world_frame.h"
#include "world_loading.h"
#include "game_begins.h"
#include "../package/settings_files.h"

#include <algorithm>
#include <chrono>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("a turn of the engine without something that it needs"); }
        ScriptObject* Of(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return m.Use(Field<ScriptObject*>(m, o, name)); }

        const std::u16string* Setting(ScriptMachine& m, const char16_t* file, const char16_t* section, const char16_t* key)
        {
            const SettingsFiles* const settings = m.World().Settings();
            return settings ? settings->Setting(file, section, key) : nullptr;
        }

        // 8235B7C8: what the engine itself says when something goes wrong, in the player's language
        std::u16string Complaint(ScriptMachine& m, const EngineState& state, const char16_t* key)
        {
            const SettingsFiles* const texts = m.World().Settings();
            const SettingsSection* const errors = texts ? texts->Find(u"..\\..\\Engine\\Localization\\" + state.language + u"\\Engine.int", u"Errors") : nullptr;
            const std::u16string* const line = errors ? errors->Find(key) : nullptr;
            return line ? *line : u"?" + state.language + u"?Engine.Errors." + key + u"?";
        }
        std::u16string With(std::u16string line, const std::u16string& what) // 82312300: "`~" stands for it
        {
            if (const size_t at = line.find(u"`~"); at != std::u16string::npos)
                line.replace(at, 2, what);
            return line;
        }

        void RemoveOption(ScriptMachine& m, ScriptObject& engine, const std::u16string& name) // 8275E138 of the last address
        {
            const Members last = Inside(m, engine, u"LastURL");
            ScriptArray& options = last.Get<ScriptArray>(u"Op");
            for (int32_t i = options.count; i-- > 0;)
                if (Folded(reinterpret_cast<const std::u16string*>(options.data)[i].substr(0, name.size())) == Folded(name))
                    RemoveFromArray(last.ElementOf(u"Op"), options, i, 1);
        }

        // 825C4DF8
        void TravelSoon(ScriptMachine& m, EngineState& state, const std::u16string& address, Travel how)
        {
            ScriptObject& engine = Needed(state.engine);
            Field<std::u16string>(m, engine, u"TravelURL") = address, Field<uint8_t>(m, engine, u"TravelType") = uint8_t(how);
            RemoveOption(m, engine, u"Listen");
        }

        void TellWindow(ScriptMachine& m, EngineState& state, const std::u16string& title, const std::u16string& message) // function 308 with 4, 825BFFA8
        {
            ScriptObject* const window = Of(m, *state.engine, u"GameViewport");
            if (!window)
                return;
            const ScriptFunction* const f = m.FindFunction(*window, m.NameFrom(u"SetProgressMessage"));
            if (!f || f->parameters.size() < 3)
                throw ScriptError("a window that can't say what went wrong");
            m.Event(*window, *f, [&](std::byte* block) {
                *reinterpret_cast<uint8_t*>(block + f->parameters[0]->offset) = 4;
                *reinterpret_cast<std::u16string*>(block + f->parameters[1]->offset) = message;
                *reinterpret_cast<std::u16string*>(block + f->parameters[2]->offset) = title;
            });
        }

        // The game's players without those that the window has lost, and the window if it is closed. 82579BF8
        void LoseWindow(ScriptMachine& m, EngineState& state)
        {
            if (!state.turn.window_is_open || state.turn.window_is_open())
                return;
            ScriptObject& engine = *state.engine;
            ScriptArray& players = Field<ScriptArray>(m, engine, u"GamePlayers");
            for (int32_t i = players.count; i-- > 0;)
                if (ScriptObject* const player = m.Use(At(players, i)); player && Field<ScriptObject*>(m, *player, u"ViewportClient"))
                    Field<ScriptObject*>(m, *player, u"ViewportClient") = nullptr, RemoveFromArray(ElementOf(m, engine, u"GamePlayers"), players, i, 1);
            if (ScriptObject* const window = Of(m, engine, u"GameViewport"))
            {
                m.Event(*window, u"GameSessionEnded"); // function 304, 82697A10
                if (ScriptObject* const interface = Of(m, *window, u"UIController")) // and its function 304, 827C7918
                {
                    KeepObject(m, Of(m, *interface, u"DataStoreManager"), false), KeepObject(m, interface, false);
                    Field<ScriptObject*>(m, *interface, u"DataStoreManager") = nullptr;
                }
                Field<ScriptObject*>(m, *window, u"UIController") = Field<ScriptObject*>(m, *window, u"ViewportConsole") = nullptr;
                KeepObject(m, window, false), Field<ScriptObject*>(m, engine, u"GameViewport") = nullptr;
            }
        }

        // Another map that a script has asked for; whether the engine went there
        bool GoWhereAsked(ScriptMachine& m, EngineState& state, float seconds)
        {
            ScriptObject &engine = *state.engine, &info = Needed(WorldInfo(state));
            const auto go = [&](std::u16string address, Travel how) {
                if (ScriptObject* const game = Of(m, info, u"Game"))
                    m.Event(*game, u"GameEnding");
                const MapAddress before = AddressIn(Inside(m, engine, u"LastURL"));
                std::u16string error; // nobody hears of it
                GoTo(m, state, ReadAddress(&before, address, how), error);
            };
            if (!Field<std::u16string>(m, info, u"NextURL").empty() && !((Field<float>(m, info, u"NextSwitchCountdown") -= seconds) > 0.0f))
            {
                go(Field<std::u16string>(m, info, u"NextURL"), Travel(Field<uint8_t>(m, info, u"NextTravelType")));
                Field<std::u16string>(m, Needed(WorldInfo(state)), u"NextURL").clear(); // of the world that is there now
                return true;
            }
            if (Field<std::u16string>(m, engine, u"TravelURL").empty())
                return false;
            if (state.turn.still)
                state.turn.still();
            go(Field<std::u16string>(m, engine, u"TravelURL"), Travel(Field<uint8_t>(m, engine, u"TravelType")));
            return true;
        }

        // What the window writes over the picture: that the game waits, or that a player is still on their way in. Another game to join is never asked for.
        void SetTransition(ScriptMachine& m, EngineState& state)
        {
            constexpr uint8_t kNone = 0, kPaused = 1, kConnecting = 4;
            uint8_t& now = Field<uint8_t>(m, *state.engine, u"TransitionType");
            if (now == kConnecting)
            {
                now = kNone;
                const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
                for (int32_t i = 0; i < players.count; i++)
                    if (ScriptObject* const player = m.Use(At(players, i)); player && !Field<ScriptObject*>(m, *player, u"Actor"))
                        now = kConnecting;
            }
            else if (now == kNone || now == kPaused)
                now = Field<ScriptObject*>(m, *WorldInfo(state), u"Pauser") ? kPaused : kNone;
        }

        // A level that a script does not want to go on without
        void WaitForLevels(ScriptMachine& m, EngineState& state)
        {
            bool& asked = Field<bool>(m, *WorldInfo(state), u"bRequestedBlockOnAsyncLoading");
            if (!asked)
                return;
            bool waits = state.loads && state.loads();
            if (!waits)
                UpdateStreaming(m, state), waits = !state.levels_to_show.empty(); // 82764A08
            if (waits)
            {
                if (state.turn.still)
                    state.turn.still();
                // Players on other computers would hear of it here. The sign that the game loads is the renderer's.
                FinishStreaming(m, state, 1, [&] { WaitForLoading(state); });
            }
            Field<bool>(m, *WorldInfo(state), u"bRequestedBlockOnAsyncLoading") = false;
        }

        // 825C64D0
        void TickGame(ScriptMachine& m, EngineState& state, float seconds)
        {
            auto& turn = state.turn;
            if (turn.keys)
                turn.keys(seconds);
            LoseWindow(m, state);
            ScriptObject& engine = *state.engine;
            if (!Field<ScriptObject*>(m, engine, u"GameViewport"))
            {
                turn.ends = true;
                return;
            }
            SetDetail(m, state, seconds);
            if (state.load_now)
                state.load_now(0.005f);
            const auto services = [&](bool after) {
                if (turn.services)
                    turn.services(seconds, after);
                else
                    TickServices(m, state, seconds, after ? kServicesAfterWorld : kServicesBeforeWorld);
            };
            services(false);
            if (turn.world)
                turn.world(seconds);
            else
                TickWorld(m, state, seconds);
            services(true);

            if (Field<bool>(m, engine, u"bWorldWasLoadedThisTick"))
                if (const auto event = OptionOf(AddressIn(Inside(m, engine, u"LastURL")), u"causeevent="))
                    if (const ScriptArray& players = Field<ScriptArray>(m, engine, u"GamePlayers"); players.count > 0)
                        if (ScriptObject* const player = m.Use(At(players, 0)))
                            if (ScriptObject* const controller = Of(m, *player, u"Actor")) // the player's command "CAUSEEVENT"
                                m.Tell(*controller, u"CauseEvent", m.NameFrom(*event));

            if (ScriptObject* const window = Of(m, engine, u"GameViewport"))
            {
                m.Event(*window, u"Tick", seconds);
                const ScriptArray& all = Field<ScriptArray>(m, *window, u"GlobalInteractions");
                for (int32_t i = 0; i < all.count; i++)
                    TickInteraction(m, state, Needed(m.Use(At(all, i))), seconds);
                Field<bool>(m, *window, u"bUIMouseCaptureOverride") = false;
            }

            if (GoWhereAsked(m, state, seconds))
                return;
            SetTransition(m, state);
            if (ScriptObject* const window = Of(m, engine, u"GameViewport"))
            {
                m.Event(*window, u"LayoutPlayers");
                if (turn.draw)
                    turn.draw();
            }
            WaitForLevels(m, state);
            if (state.sounds_now)
                state.sounds_now(!WorldWaits(m, state));

            Field<bool>(m, engine, u"bWorldWasLoadedThisTick") = false;
            if (Field<bool>(m, engine, u"bAreConstraintsDirty"))
                throw NotWritten("joints that an editor has moved"); // 8257C510
            if (bool& soon = Field<bool>(m, engine, u"bShouldCommitPendingMapChange"))
                if (const int32_t wanted = Field<ScriptArray>(m, engine, u"LevelsToLoadForPendingMapChange").count; wanted > 0)
                {
                    if (wanted != Field<ScriptArray>(m, engine, u"LoadedLevelsForPendingMapChange").count)
                        WaitForLoading(state);
                    CommitMapChange(m, state);
                    soon = false;
                }
        }

        // 82A62190: the chapter that a script has asked for takes the place of the present one
        void ChangeChapter(ScriptMachine& m, EngineState& state)
        {
            const Members next = Inside(m, *state.engine, u"PendingChapter");
            if (!next.Get<bool>(u"bIsDirty"))
                return;
            if (state.levels.empty())
                throw ScriptError("a chapter to go to without a world");
            next.Get<bool>(u"bIsDirty") = false;
            const std::u16string chapter = next.Get<std::u16string>(u"ChapterName");
            MapAddress address = AddressIn(Inside(m, *state.engine, u"LastURL"));
            AddOption(address, u"chapter=" + chapter);
            const bool shows = next.Get<bool>(u"bShowLoadingScreen") && ShowLoadingScreen(m, state, address.map, OptionOf(address, u"chapter=").value_or(std::u16string()));
            std::u16string error; // nobody hears of it
            if (LoadChapter(m, state, chapter, error))
                KeepAddress(Inside(m, *state.engine, u"LastURL"), address);
            if (shows && state.loading_films.break_off && SettingsFiles::IsOn(Setting(m, u"Engine", u"FullScreenMovie", u"bShouldStopMovieAtEndOfLoadMap")))
                state.loading_films.break_off();
        }

        // 82B9D840: some minutes after friends in the network have heard what the player does they hear something else
        void TickPresence(ScriptMachine& m, EngineState& state, ScriptObject& presence, float seconds)
        {
            constexpr int32_t kNone = 11;
            int32_t& does = Field<int32_t>(m, presence, u"m_ActivityVal");
            float& left = Field<float>(m, presence, u"m_ActivityTime");
            if (Field<int32_t>(m, presence, u"m_LocationVal") == 0 || does == kNone || !(left > 0.0f) || (left -= seconds) > 0.0f)
                return;
            left = 300.0f, does = m.random.Next() % 10 + 1;
            if (!Field<bool>(m, presence, u"m_InCombat"))
                TellFriends(m, state, presence);
        }

        ScriptObject* PartOfGame(ScriptMachine& m, EngineState& state, const char16_t* name)
        {
            ScriptObject* const game = GameOf(m, state);
            return game ? Of(m, *game, name) : nullptr;
        }

        // 82AB8C00: the interface of this game, whose time goes with the world's
        void TickInterface(ScriptMachine& m, EngineState& state, float seconds)
        {
            seconds = Field<float>(m, *WorldInfo(state), u"TimeDilation") * seconds;
            if (ScriptObject* const shelf = PartOfGame(m, state, u"BookCase"))
                TickShelf(m, state, *shelf, seconds);
            if (ScriptObject* const bag = PartOfGame(m, state, u"Inventory")) // 82AE0570: whoever waits for it to be closed hears of that
                if (ScriptObject* const screen = Of(m, *bag, u"Screen"); screen && !(state.films && state.films->Of(screen)))
                    TellOnce(m, *bag, u"__NotifyClosed__Delegate", *bag);
            if (ScriptObject* const notices = Notices(m, state); notices && Field<bool>(m, *notices, u"bIsDirty")) // 82AE2F88
            {
                ScriptObject* const film = Of(m, *notices, u"Movie"); // 82AE3008
                if (((film && FilmShows(state, *film)) || Field<bool>(m, *notices, u"bPendingVisibility")) && state.show_notices)
                    state.show_notices(*notices, seconds);
            }
            if (ScriptObject* const player = FirstPlayer(m, state))
                if (ScriptObject* const texts = Of(m, *player, u"OnScreenTextManager"))
                    TickTexts(m, state, *texts, seconds);
        }
    }

    void TickInteraction(ScriptMachine& m, EngineState& state, ScriptObject& interaction, float seconds)
    {
        if (Is(m, interaction, u"GFxUI.GFxInteraction")) // 8298BC48
        {
            if (!state.turn.world)
                TickFilms(m, state);
            return;
        }
        if (Is(m, interaction, u"Engine.Input"))
            throw NotWritten("a player's keys among what the window has for the interface");
        m.Event(interaction, u"Tick", seconds); // 82616EB0. 827C83D0: of the engine's own interface nothing is ever shown
        if (Is(m, interaction, u"OurEngine.OurEngineUIInteraction") && state.turn.films) // 82A0E810: films over the whole screen are drawn
            state.turn.films(seconds);
        if (Is(m, interaction, u"SHGame.SHUIInteraction"))
            TickInterface(m, state, seconds);
    }

    void SetDetail(ScriptMachine& m, EngineState& state, float seconds)
    {
        float took = state.turn.work ? state.turn.work() : 0.0f; // the longer one of the game's and the renderer's work for the last frame
        if (double(seconds) > 0.034)
            took = std::max(took, seconds);
        const float rate = took > 0.0f ? 1.0f / took : 0.0f, wanted = state.turn.least_rate;
        ScriptObject& info = Needed(WorldInfo(state));
        Field<bool>(m, info, u"bDropDetail") = rate < std::clamp(wanted, 1.0f, 100.0f);
        Field<bool>(m, info, u"bAggressiveLOD") = rate < std::clamp(wanted - 5.0f, 1.0f, 100.0f);
    }

    bool LevelsAreComing(ScriptMachine& m, EngineState& state, bool loaded_is_enough)
    {
        enum : int32_t { Unloaded = 0, Loading = 2, Loaded = 3, MakingVisible = 4, Visible = 5, Preloading = 6 }; // 8269FE78
        int32_t& last = state.turn.last_level;
        ScriptObject& info = Needed(WorldInfo(state));
        const ScriptArray& parts = Field<ScriptArray>(m, info, u"StreamingLevels");
        for (int32_t i = 0; i < parts.count; i++)
        {
            ScriptObject* const part = m.Use(At(parts, i));
            if (!part || (Is(m, *part, u"Engine.LevelStreamingAlwaysLoaded") && Field<bool>(m, *part, u"bIsProceduralBuildingLODLevel")) || Field<ScriptName>(m, *part, u"PackageName") == ScriptName{})
                continue;
            const ScriptObject* const level = Field<ScriptObject*>(m, *part, u"LoadedLevel");
            if (!level || Field<bool>(m, *part, u"bHasUnloadRequestPending"))
                last = Field<bool>(m, *part, u"bHasLoadRequestPending") ? Loading : Unloaded; // the original asks how far its loader is with that file
            else if (!std::ranges::any_of(state.levels, [&](const Level& l) { return l.object == level && !l.leaving; }))
                last = Loaded;
            else
                last = state.levels_to_show.contains(level) ? MakingVisible : Visible;
            if (last == Loading || last == MakingVisible || (last == Loaded && !loaded_is_enough))
                return true;
        }
        if (Field<ScriptArray>(m, *state.engine, u"LevelsToLoadForPendingMapChange").count == 0)
            return false;
        last = Preloading;
        return true;
    }

    void WatchForReadiness(ScriptMachine& m, EngineState& state, float seconds)
    {
        auto& turn = state.turn;
        if (!turn.watches)
            turn.watches = SettingsFiles::IsOn(Setting(m, u"Engine", u"FullScreenMovie", u"bForceStopMovieAtEndOfLoadMap"));
        if (!*turn.watches || (!state.chapter.is_saved && state.chapter_was_chosen))
            return;
        const auto game = [&]() -> ScriptObject* { return state.levels.empty() ? nullptr : GameOf(m, state); };
        if (turn.ready_in > 0.0f)
        {
            const double since = state.chapter.is_saved ? ChapterClock(state) - state.chapter.since : 0.0;
            turn.ready_in -= seconds;
            if (turn.ready_in > 0.0f && since < 54.0)
                return;
            turn.ready_in = 0.0f;
            ScriptObject* const present = game();
            if (!present)
                return;
            const Level* const level = FindLevel(state, state.current); // 82B6A1E8
            ScriptObject* const player = FirstPlayer(m, state);
            const std::vector<ScriptObject*> events = level && !level->graphs.empty() && level->graphs[0] ? AllInside(m, level->graphs[0], u"SHGame.SeqEvent_GameIsReadyToGo") : std::vector<ScriptObject*>();
            for (size_t i = events.size(); i-- > 0;)
                RaiseEvent(m, state, *events[i], player, player, 0);
            SetReady(m, state, *present, true);
            return;
        }

        constexpr int32_t kLoaded = 3;
        constexpr float kPause = 0.5f;
        if (turn.last_level != kLoaded)
        {
            turn.stays_hidden = kPause;
            if ((turn.looks_in -= seconds) > 0.0f)
                return;
            turn.looks_in = kPause;
        }
        // Until the first of its levels is on its way. The original only looks twice a second, which is enough when levels come from a disc.
        // Here they can be there before it looks again, and the game would never be ready; so it also counts that one was asked for.
        if (state.chapter.comes)
            state.chapter.comes = !LevelsAreComing(m, state, false) && !state.chapter.level_was_asked_for, turn.loaded_is_enough = false;
        else if (!LevelsAreComing(m, state, turn.loaded_is_enough))
        {
            ScriptObject* const present = game();
            if (!present || Field<bool>(m, *present, u"bGameIsReadyToGo"))
                return;
            if (ScriptObject* const saves = SaveManager(m, state); saves && !Field<bool>(m, *saves, u"LoadInProgress"))
            {
                const std::u16string* const delay = Setting(m, u"Game", u"SHGame.SHGameSaveMgr", u"DelayBeforeGameIsReadyToGo");
                turn.ready_in = delay ? ParseFloat(*delay) : 2.0f;
            }
        }
        // A level that is there but that nobody wants to see yet
        if (turn.last_level == kLoaded && !((turn.stays_hidden -= seconds) > 0.0f))
            m.Warn("a level is there and is not shown"), turn.loaded_is_enough = true;
    }

    void TravelTo(ScriptMachine& m, EngineState& state, const std::u16string& address, Travel how)
    {
        if (ScriptObject* const saves = SaveManager(m, state); saves && Field<bool>(m, *saves, u"SaveInProgress"))
            Field<bool>(m, Needed(state.engine), u"PostponedClientTravel") = true, state.turn.travels_later = { address, uint8_t(how) };
        else
            TravelSoon(m, state, address, how);
    }

    bool GoTo(ScriptMachine& m, EngineState& state, MapAddress address, std::u16string& error)
    {
        ScriptObject& engine = Needed(state.engine);
        error.clear(), Field<std::u16string>(m, engine, u"TravelURL").clear();
        const auto last = [&] { return AddressIn(Inside(m, engine, u"LastURL")); };
        if (constexpr std::u16string_view kLink = u".unreal"; address.map.ends_with(kLink)) // a file that names another address
        {
            error = With(Complaint(m, state, u"InvalidLink"), address.map); // the title has none
            return false;
        }
        if (!address.valid)
        {
            error = With(Complaint(m, state, u"InvalidUrl"), AddressText(address));
            return false;
        }
        const bool failed = OptionOf(address, u"failed").has_value();
        if (failed || OptionOf(address, u"closed"))
        {
            const std::u16string* const usual = Setting(m, u"Engine", u"URL", u"LocalMap");
            std::u16string map = usual ? usual->substr(0, usual->rfind(u'.')) : std::u16string();
            if (const std::u16string* const options = Setting(m, u"Engine", u"URL", u"LocalOptions"))
                map += *options;
            LoadMap(m, state, ReadAddress(&address, map, Travel::Partial), error);
            if (state.clean)
                state.clean(true);
            if (failed)
                TellWindow(m, state, Complaint(m, state, u"ConnectionFailed_Title"), Complaint(m, state, u"ConnectionFailed"));
            RemoveOption(m, engine, u"failed"), RemoveOption(m, engine, u"closed");
            return true;
        }
        if (OptionOf(address, u"restart"))
            address = last();
        else if (OptionOf(address, u"load="))
            throw NotWritten("an address that names a saved world of the engine's own kind");
        if (Folded(address.protocol) == u"unreal" && address.host.empty()) // 8275DF38
            return LoadMap(m, state, address, error);
        throw NotWritten("a game on another computer");
    }

    void TickEngine(ScriptMachine& m, EngineState& state, float seconds)
    {
        ScriptObject& engine = Needed(state.engine);
        auto& turn = state.turn;
        turn.save_shows = turn.saves_on_their_way ? 1.0f : turn.save_shows > 0.0f ? turn.save_shows - seconds : 0.0f;
        if (bool& postponed = Field<bool>(m, engine, u"PostponedClientTravel"))
            if (ScriptObject* const saves = SaveManager(m, state); saves && !Field<bool>(m, *saves, u"SaveInProgress"))
                postponed = false, TravelSoon(m, state, turn.travels_later.first, Travel(turn.travels_later.second));
        TickGame(m, state, seconds);
        ChangeChapter(m, state);
        if (state.presence)
            TickPresence(m, state, *state.presence, seconds);
        if (state.animations)
            TickAnimations(m, state, seconds);
        WatchForReadiness(m, state, seconds);
    }

    void SeeWorld(ScriptMachine& m, EngineState& state)
    {
        const ScriptArray& players = Field<ScriptArray>(m, Needed(state.engine), u"GamePlayers");
        for (int32_t i = 0; i < players.count; i++)
        {
            ScriptObject& player = Needed(m.Use(At(players, i)));
            ScriptObject* const controller = m.Use(Field<ScriptObject*>(m, player, u"Actor"));
            if (const Members size = Inside(m, player, u"Size"); !controller || !(size.Get<float>(u"X") > 0.0f) || !(size.Get<float>(u"Y") > 0.0f))
                continue;
            const Viewpoint seen = ViewpointOf(m, *controller); // 8269E2E0
            const ScriptFunction* const wide = m.FindFunction(*controller, m.NameFrom(u"GetFOVAngle"));
            if (!wide || !wide->result)
                throw ScriptError("a player who does not know how wide they see");
            float angle = 0.0f;
            m.Event(*controller, *wide, {}, {}, reinterpret_cast<std::byte*>(&angle));
            ScriptObject* const camera = m.Use(Field<ScriptObject*>(m, *controller, u"PlayerCamera"));
            const float usual = Field<float>(m, camera ? *camera : *controller, u"DefaultFOV");
            Field<float>(m, *controller, u"LODDistanceFactor") = angle / (0.01f - usual >= 0.0f ? 0.01f : usual);
            Field<Vector>(m, player, u"LastViewLocation") = seen.at;
            if (i == 0 && state.sound_player)
                Listen(m, state, EarsOf(m, state, *controller, seen.at, seen.turn));
        }
        UpdateStreaming(m, state);
    }

    void RegisterEngineTurn(ScriptMachine& machine, EngineState& state)
    {
        state.saved.go_to = [&](const std::u16string& address) { TravelTo(machine, state, address, Travel::Relative); }; // the player's command "LocalTravel"
        machine.Register(u"Engine.PlayerController.ClientTravel", [&state](NativeCall& call) { // 826BD510. PreClientTravel has nothing in it. What another computer's players do is left out
            const std::u16string address = call.Get<std::u16string>(0);
            const uint8_t how = call.Get<uint8_t>(1);
            const bool stays = call.Given(2) && call.Get<bool>(2); // "seamless"
            if (stays && how == uint8_t(Travel::Relative))
                throw NotWritten("a map that takes the place of another one while the game goes on");
            TravelTo(call.machine, state, address, Travel(how));
        });
    }
}
