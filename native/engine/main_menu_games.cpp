#include "main_menu_games.h"

#include "dialogs.h"
#include "interface_clients.h"
#include "interface_films.h"
#include "interface_screens.h"
#include "level_steps.h"
#include "loading_game.h"
#include "loading_screens.h"
#include "main_menu.h"
#include "main_menu_lists.h"
#include "saving.h"
#include "sequences.h"
#include "sounds.h"
#include "text.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr int32_t kYes = 0; // the number of the first button
        constexpr const char16_t* kQuick = u"QUICKSAVE";

        void CloseMenu(ScriptMachine& m, EngineState& state, ScriptObject& client) // function 288, 82A38780
        {
            ScriptObject* const screen = ScreenOf(m, client);
            ScriptObject* const manager = screen ? As(m, Field<ScriptObject*>(m, *screen, u"Outer"), u"OurGameGFx.OurGFxGuiManager") : nullptr;
            if (manager)
                CloseScreen(m, state, *manager, screen, true);
        }
        void CloseInGame(ScriptMachine& m, EngineState& state, ScriptObject& client)
        {
            if (!IsInMainMenu(m, state))
                CloseMenu(m, state, client);
        }
        void StopRumble(ScriptMachine& m, EngineState& state) // 82ADEA28
        {
            if (ScriptObject* const player = FirstPlayer(m, state))
                m.Tell(*player, u"ClientStopForceFeedbackWaveform", static_cast<ScriptObject*>(nullptr));
        }
        void FadeSounds(ScriptMachine& m, EngineState& state) // 82AC5008: all that is heard
        {
            constexpr float kSeconds = 0.25f;
            const std::vector<ScriptObject*> all = state.heard; // which may become fewer
            for (ScriptObject* const sound : all)
                if (sound)
                    FadeSoundOut(m, state, *sound, kSeconds, 0.0f);
        }
        bool IsSignedIn(ScriptMachine& m, EngineState& state) // 82ABECF0
        {
            ScriptObject* const who = Subsystem(m, state, u"OurGameOnlineSubsystem.OurSignInManager");
            if (!who)
                return true;
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            ScriptObject* const first = players.count > 0 ? m.Use(At(players, 0)) : nullptr;
            return first && m.AskWith(*who, u"IsPlayerSignedIn", Field<int32_t>(m, *first, u"ControllerId"));
        }

        void LoadMap(ScriptMachine& m, EngineState& state, ScriptObject& client, const std::u16string& address) // 82AB7100
        {
            ForgetChapterInAddress(m, state);
            state.game_was_loaded = false;
            ScriptObject* const screen = ScreenOf(m, client);
            ScriptObject* const manager = screen ? As(m, Field<ScriptObject*>(m, *screen, u"Outer"), u"OurGameGFx.OurGFxGuiManager") : nullptr;
            ScriptObject* const local = manager ? Field<ScriptObject*>(m, *manager, u"LocalPlayer") : nullptr;
            if (!local || !Field<ScriptObject*>(m, *local, u"Actor"))
                return;
            StopRumble(m, state);
            if (!state.saved.go_to)
                throw NotWritten("another map");
            state.saved.go_to(address); // the player's command "LocalTravel"
        }

        // 82AC42B8, 82C64DC8: the saved game that was chosen; whether it is on its way
        bool LoadChosen(ScriptMachine& m, EngineState& state, ScriptObject& client)
        {
            ShowLoadingScreen(m, state);
            const std::u16string file = state.menu_choice;
            if (file.empty())
                m.Warn("no saved game was chosen");
            EngineState::SavedGames& saved = state.saved;
            ScriptObject* const manager = file.empty() ? nullptr : SaveManager(m, state);
            ScriptObject* const details = manager ? OwnSaveNamed(m, state, file) : nullptr;
            if (!details)
                return false;
            saved.branch = Field<int32_t>(m, *details, u"branch_id"), state.chapter_was_chosen = false;
            if (!LoadTheGame(m, state, *manager, Field<std::u16string>(m, *details, u"save_path_short")))
            {
                saved.branch = 0, saved.branch_base.clear();
                m.Warn("a saved game that does not load");
                return false;
            }
            StopMenuKeys(m, state, client);
            StopRumble(m, state);
            if (IsInMainMenu(m, state))
                FadeSounds(m, state);
            StopRumble(m, state);
            CloseInGame(m, state, client);
            return true;
        }

        void Ask(ScriptMachine& m, EngineState& state, ScriptObject& client, ScriptName title, ScriptName text, const char16_t* answer)
        {
            AskPlayer(m, state, { UsualDialog(m), title, text, { &client, m.NameFrom(answer) }, std::vector<int32_t>{ 0, 1 } });
        }

        // ---- Back to the main menu ----
        void AskToLeave(ScriptMachine& m, EngineState& state, ScriptObject& client, bool at_once) // 82AC21B0
        {
            StopMenuKeys(m, state, client);
            if (at_once)
                return m.Tell(client, u"GotoMainMenuCallback", kYes);
            Ask(m, state, client, Field<ScriptName>(m, client, u"GotoMainMenuTitleID"), Field<ScriptName>(m, client, u"GotoMainMenuTextID"), u"GotoMainMenuCallback");
        }
        void Leave(ScriptMachine& m, EngineState& state, ScriptObject& client) // 82AC2288
        {
            ShowLoadingScreen(m, state);
            LoadMap(m, state, client, u"SHMenu");
            state.saved.branch = 0, state.saved.branch_base.clear();
            CloseInGame(m, state, client);
        }

        // ---- A new game, or a saved one from which the player goes another way ----
        void AskForNew(ScriptMachine& m, EngineState& state, ScriptObject& client, const std::u16string& file) // 82AC2338
        {
            StopMenuKeys(m, state, client), state.menu_choice = file;
            const auto line = [&](const char16_t* name) { return Field<ScriptName>(m, client, name); };
            if (!IsInMainMenu(m, state))
                return Ask(m, state, client, line(u"LoadGameSaveTitleID"), line(u"LoadGameSaveTextID"), u"CreateNewGameCallback");
            Ask(m, state, client, line(u"UsingAutoSaveTitleID"), NewestSave(m, state, -1) ? m.NameFrom(u"menu.main.new_game_confirm.info01") : line(u"UsingAutoSaveTextID"), u"CreateNewGameCallback");
        }
        void BeginNew(ScriptMachine& m, EngineState& state, ScriptObject& client) // 82AC2460
        {
            EngineState::SavedGames& saved = state.saved;
            saved.branch = 0, saved.branch_base.clear();
            for (ScriptObject* const one : OwnSaves(m, state))
            {
                const int32_t branch = Field<int32_t>(m, *one, u"branch_id");
                if (Folded(Field<std::u16string>(m, *one, u"save_path_short")) == Folded(state.menu_choice))
                {
                    saved.branch = branch, saved.branch_base = Field<std::u16string>(m, *one, u"save_guid");
                    break;
                }
                saved.branch = std::max(saved.branch, branch);
            }
            if (state.menu_choice.empty())
            {
                saved.branch++;
                const SettingsFiles* const files = m.World().Settings();
                const SettingsSection* const section = files ? files->Find(SettingsFiles::FileFor(u"Game"), u"MapList") : nullptr;
                const std::vector<const std::u16string*> maps = section ? section->List(u"NewGameMap") : std::vector<const std::u16string*>();
                if (IsInMainMenu(m, state))
                    FadeSounds(m, state);
                LoadMap(m, state, client, u"SHSuper?chapter=" + (maps.empty() ? std::u16string() : *maps.front()));
            }
            else if (LoadChosen(m, state, client))
                saved.branch++;
            CloseInGame(m, state, client);
        }

        void AskForSaved(ScriptMachine& m, EngineState& state, ScriptObject& client, const std::u16string& file) // 82AC2698
        {
            StopMenuKeys(m, state, client), state.menu_choice = file;
            const auto line = [&](const char16_t* name) { return Field<ScriptName>(m, client, name); };
            ScriptObject* const newest = NewestSave(m, state, -1);
            const bool in_menu = IsInMainMenu(m, state);
            if (newest && Folded(Field<std::u16string>(m, *newest, u"save_path_short")) == Folded(file))
                return in_menu ? Ask(m, state, client, line(u"UsingAutoSaveTitleID"), line(u"UsingAutoSaveTextID"), u"LoadGameCallback") : Ask(m, state, client, line(u"LoadGameSaveTitleID"), line(u"LoadGameSaveTextID"), u"LoadGameCallback");
            // What the player has done since then is lost
            Ask(m, state, client, line(u"LoadPreviousGameSaveTitleID"), in_menu ? line(u"LoadPreviousGameSaveTextID") : m.NameFrom(u"general.alert.load_previous_save2.text"), u"LoadGameCallback");
        }
        void LoadQuick(ScriptMachine& m, EngineState& state, ScriptObject& client) // 82AC4398, 82C581F8
        {
            ScriptObject* const manager = SaveManager(m, state);
            if (!manager)
                return;
            ShowLoadingScreen(m, state);
            ScriptObject* const saved = SavedAs(m, *manager, kQuick);
            if (!saved || !LoadTheGame(m, state, *manager, Field<std::u16string>(m, *saved, u"save_path_short")))
                return;
            StopMenuKeys(m, state, client), StopRumble(m, state), CloseInGame(m, state, client);
        }

        ScriptObject* KeysOfFilms(ScriptMachine& m, EngineState& state) { return As(m, FilmsOf(state).interaction, u"OurGameInput.OurInputGFxInteraction"); }
    }

    void ForgetChapterInAddress(ScriptMachine& m, EngineState& state)
    {
        const Members last = Inside(m, *state.engine, u"LastURL");
        ScriptArray& options = last.Get<ScriptArray>(u"Op");
        const std::u16string gone = u"chapter";
        for (int32_t i = options.count; i-- > 0;)
            if (const std::u16string one = Folded(reinterpret_cast<const std::u16string*>(options.data)[i]); one.starts_with(gone) && (one.size() == gone.size() || one[gone.size()] == u'='))
                RemoveFromArray(last.ElementOf(u"Op"), options, i, 1);
    }

    void RegisterMenuGames(ScriptMachine& machine, EngineState& state)
    {
        using C = NativeCall;
        using M = ScriptMachine;
        using S = EngineState;
        using O = ScriptObject;
        const auto menu = [&](const char16_t* name, auto body) {
            machine.Register(std::u16string(u"SHGame.GuiClient_Frontend.") + name, [&state, body](NativeCall& call) { body(call, call.machine, state, *call.self); });
        };
        // What the player answers to a question about the saved game that was chosen
        const auto answer = [&](const char16_t* name, auto body) {
            menu(name, [body](C& call, M& m, S& s, O& client) {
                if (IsSignedIn(m, s) && call.Get<int32_t>(0) == kYes)
                    body(m, s, client);
                s.menu_choice.clear();
            });
        };
        menu(u"GotoMainMenu", [](C& call, M& m, S& s, O& client) { AskToLeave(m, s, client, call.Get(0, false)); });
        menu(u"GotoMainMenuCallback", [](C& call, M& m, S& s, O& client) {
            if (call.Get<int32_t>(0) == kYes)
                Leave(m, s, client);
        });
        menu(u"CreateNewGame", [](C& call, M& m, S& s, O& client) { AskForNew(m, s, client, call.Get<std::u16string>(0)); });
        answer(u"CreateNewGameCallback", [](M& m, S& s, O& client) { BeginNew(m, s, client); });
        menu(u"LoadGame", [](C& call, M& m, S& s, O& client) { AskForSaved(m, s, client, call.Get<std::u16string>(0)); });
        answer(u"LoadGameCallback", [](M& m, S& s, O& client) { LoadChosen(m, s, client), CloseInGame(m, s, client); });
        menu(u"DeleteSave", [](C& call, M& m, S& s, O& client) { // 82AC28A8
            StopMenuKeys(m, s, client), s.menu_choice = call.Get<std::u16string>(0);
            Ask(m, s, client, Field<ScriptName>(m, client, u"DeleteGameSaveTitleID"), Field<ScriptName>(m, client, u"DeleteGameSaveTextID"), u"DeleteSaveCallback");
        });
        answer(u"DeleteSaveCallback", [](M& m, S& s, O& client) { // 82C64ED0: the game never came to delete one, and says so
            if (s.menu_choice.empty())
                m.Warn("no saved game was chosen");
            if (s.menu_choice.empty() || !SaveManager(m, s) || !OwnSaveNamed(m, s, s.menu_choice))
                return;
            AskPlayer(m, s, { UsualDialog(m), {}, m.NameFrom(u"general.alert.not_implemented"), {}, {} });
            if (ScriptObject* const screen = ScreenOf(m, client))
                if (ScriptObject* const movie = Field<ScriptObject*>(m, *screen, u"Movie"))
                    TellFilm(m, s, *movie, u"call", { Flash::Value(u"Initialize") });
        });
        menu(u"ContinueGame", [](C&, M& m, S& s, O& client) { // 82AC41E8
            if (ScriptObject* const newest = NewestSave(m, s, -1))
                m.Tell(client, u"LoadGame", std::u16string(Field<std::u16string>(m, *newest, u"save_path_short")));
        });
        menu(u"QuickSave", [](C&, M& m, S& s, O& client) { // 82AC4458
            if (ScriptObject* const manager = SaveManager(m, s))
                SaveTheGame(m, s, *manager, kQuick, SaveKind::Quick), CloseInGame(m, s, client);
        });
        menu(u"QuickLoad", [](C&, M& m, S& s, O& client) { LoadQuick(m, s, client); });
        menu(u"SetLanguage", [](C& call, M& m, S& s, O& client) { // 82AC1CB0
            const int32_t which = call.Get<int32_t>(0);
            if (which >= 0 && size_t(which) >= s.menu_languages.size())
                return;
            if (which < -1)
                throw ScriptError("a language before the first one");
            ScriptObject* const all = LanguagesOf(m, s);
            if (which >= 0 && (!all || Folded(Field<std::u16string>(m, *all, u"mSelectedLanguage")) != Folded(s.menu_languages[size_t(which)])))
                throw NotWritten("another language"); // 82C523D8
            m.Tell(client, u"GotoMainMenu", true);
        });
        menu(u"AllowAllGamepads", [](C& call, M& m, S& s, O&) { // 82AC44C0, 82A48150
            if (ScriptObject* const keys = KeysOfFilms(m, s))
                Field<bool>(m, *keys, u"bAllowAllControllers") = call.Get<bool>(0);
        });
        menu(u"AllowAssignGamepad", [](C&, M& m, S& s, O&) { // 82AC4540, 82A47EA0: for the first player, with the usual keys
            ScriptObject* const keys = KeysOfFilms(m, s);
            if (!keys || Field<ScriptArray>(m, *s.engine, u"GamePlayers").count == 0)
                return;
            const Members wanted = Inside(m, *keys, u"AssignData");
            wanted.Get<int32_t>(u"Player") = 0, wanted.Get<int32_t>(u"Gamepad") = -1, wanted.Get<bool>(u"bAutoFinish") = true;
            ScriptArray& all = wanted.Get<ScriptArray>(u"Keys");
            constexpr const char16_t* kUsual[] = { u"XboxTypeS_Start", u"XboxTypeS_A", u"Enter" };
            ResizeArray(wanted.ElementOf(u"Keys"), all, int32_t(std::size(kUsual)));
            for (size_t i = 0; i < std::size(kUsual); i++)
                reinterpret_cast<ScriptName*>(all.data)[i] = m.NameFrom(kUsual[i]);
        });
        menu(u"DisplayImage", [](C& call, M& m, S& s, O&) { // 82AC4EE0
            const DefinitionId kind = m.Program().Find(u"SHGame.GalleryViewer");
            if (ScriptObject* const viewer = AskPlayer(m, s, { m.World().Refer(kind.package, kind.object), {}, {}, {}, {} }))
                Field<int32_t>(m, *viewer, u"ImageIndex") = call.Get<int32_t>(0);
        });
    }
}
