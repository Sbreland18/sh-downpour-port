#include "main_menu.h"

#include "film_texts.h"
#include "input_rules.h"
#include "interface_clients.h"
#include "interface_films.h"
#include "interface_screens.h"
#include "level_steps.h"
#include "notices.h"
#include "player_keys.h"
#include "player_settings.h"
#include "reach.h"
#include "screen_clouds.h"
#include "sequences.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr const char16_t* kScreen = u"SHGame.GuiScreen_Frontend";

        ScriptName NameOf(ScriptMachine& m, ScriptObject& o) { return m.NameFrom(m.NameOf(&o)); }

        ScriptObject& ItsScreen(ScriptMachine& m, ScriptObject& client) // 82ADAB90
        {
            ScriptObject* const screen = ScreenOf(m, client, kScreen);
            return screen ? *screen : throw ScriptError("a main menu without its screen");
        }
        ScriptObject*& MovieOf(ScriptMachine& m, ScriptObject& client) { return Field<ScriptObject*>(m, ItsScreen(m, client), u"Movie"); }

        // The film of a page that is about to be shown or hidden, and how long that takes
        struct Pending { ScriptObject*& film; float& after; };
        Pending PendingOf(ScriptMachine& m, ScriptObject& client, const char16_t* which)
        {
            const Members one = Inside(m, client, which);
            return { one.Get<ScriptObject*>(u"Player"), one.Get<float>(u"Delay") };
        }

        // What the menu knows about a page
        ScriptName PageName(ScriptMachine& m, const Members& page)
        {
            const ScriptName alias = page.Get<ScriptName>(u"Alias");
            ScriptObject* const info = page.Get<ScriptObject*>(u"MovieInfo");
            return alias != ScriptName{} || !info ? alias : NameOf(m, *info);
        }
        std::optional<Members> PageNamed(ScriptMachine& m, ScriptObject& client, ScriptName name) // 82ABFF10
        {
            const ScriptArray& all = Field<ScriptArray>(m, client, u"Screens");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members page = InList(m, client, u"Screens", all, i);
                ScriptObject* const info = page.Get<ScriptObject*>(u"MovieInfo");
                if (page.Get<ScriptName>(u"Alias") == name || (info && NameOf(m, *info) == name))
                    return page;
            }
            return std::nullopt;
        }

        ScriptObject* TopPage(ScriptMachine& m, ScriptObject& client, int32_t below = 0)
        {
            const ScriptArray& pile = Field<ScriptArray>(m, client, u"Stack");
            return pile.count > below ? At(pile, pile.count - 1 - below) : nullptr;
        }

        // 82A44A88: the player's keys count for the menu, or for the game
        void TakeKeys(ScriptMachine& m, EngineState& state, ScriptObject& client, bool takes)
        {
            Field<bool>(m, client, u"bCaptureInput") = takes;
            ScriptObject* const player = FirstPlayer(m, state); // 82ADAA18
            if (ScriptObject* const input = player ? As(m, Field<ScriptObject*>(m, *player, u"PlayerInput"), u"SHGame.SHPlayerInput") : nullptr)
                Field<bool>(m, *input, u"bIgnoreInput") = !takes;
        }
        void PutPage(ScriptMachine& m, EngineState& state, ScriptObject& client, ScriptObject& film, bool shown)
        {
            MovieOf(m, client) = shown ? &film : nullptr;
            ShowFilm(m, state, film, shown);
            PauseFilm(state, film, !shown);
            if (const auto playing = FilmsOf(state).Of(&film))
                playing->takes_focus = playing->takes_keys = shown;
            constexpr uint8_t kAboveOthers = 30;
            SetFilmPriority(m, state, film, shown ? kAboveOthers : uint8_t(0));
        }
        void StartPage(ScriptMachine& m, EngineState& state, ScriptObject& client, ScriptObject& film) // 82AC0300
        {
            PutPage(m, state, client, film, true);
            TellFilm(m, state, film, u"call", { Flash::Value(u"Initialize") }); // 82ABD168
        }

        void TickPending(ScriptMachine& m, EngineState& state, ScriptObject& client, float seconds) // 82AC0148
        {
            if (const Pending hide = PendingOf(m, client, u"PendingHide"); hide.film)
            {
                if ((hide.after -= seconds) > 0.0f)
                    return;
                PutPage(m, state, client, *hide.film, false);
                hide.after = 0.0f, hide.film = nullptr;
                return;
            }
            const Pending show = PendingOf(m, client, u"PendingShow");
            if (!show.film || (show.after -= seconds) > 0.0f)
                return;
            if (!Field<bool>(m, *show.film, u"bMovieIsOpen"))
            {
                if (!StartMovie(m, state, *show.film, false))
                {
                    m.Warn("a page of the main menu has no film that runs");
                    return;
                }
                MovieOf(m, client) = show.film;
                AdvanceFilm(m, state, *show.film, 0.0f);
            }
            if (show.film)
                StartPage(m, state, client, *show.film);
            show.after = 0.0f, show.film = nullptr;
            Field<bool>(m, client, u"bPendingCaptureInput") = true;
        }

        std::u16string PageBefore(ScriptMachine& m, ScriptObject& client) // 392, 82ABFE48
        {
            ScriptObject* const before = TopPage(m, client, 1);
            return before ? m.World().Names().Text(NameOf(m, *before)) : std::u16string();
        }

        void SayToLevel(ScriptMachine& m, ScriptObject& client, ScriptName event) // 564, 82AC4F60
        {
            ScriptObject* const screen = ScreenOf(m, client, kScreen);
            if (screen)
                CallNamed(m, *screen, Field<ScriptDelegate>(m, *screen, u"__NotifyFireEvent__Delegate"), [&](const ScriptFunction& f, std::byte* values) {
                    if (!f.parameters.empty())
                        *reinterpret_cast<ScriptName*>(values + f.parameters[0]->offset) = event;
                });
        }

        void Arrive(ScriptMachine& m, ScriptObject& client, ScriptObject& film) // 82ABFFF0
        {
            const ScriptName name = NameOf(m, film);
            const auto page = PageNamed(m, client, name);
            if (!page)
                return;
            const ScriptArray& pile = Field<ScriptArray>(m, client, u"Stack");
            ScriptObject* const* const films = reinterpret_cast<ScriptObject* const*>(pile.data);
            if (page->Get<bool>(u"bAddToStack") && std::find(films, films + pile.count, &film) == films + pile.count) // 82581108
                Append(m, client, u"Stack", &film);
            const ScriptName from = m.NameFrom(PageBefore(m, client));
            const ScriptArray& all = page->Get<ScriptArray>(u"KismetEventConditions");
            const ScriptName* const names = reinterpret_cast<const ScriptName*>(all.data);
            if (std::any_of(names, names + all.count, [&](ScriptName one) { return one == from || one == ScriptName{}; }))
                SayToLevel(m, client, name);
        }

        void HidePage(ScriptMachine& m, ScriptObject& client, ScriptObject* film)
        {
            const Pending hide = PendingOf(m, client, u"PendingHide");
            hide.after = 0.0f, hide.film = film;
        }

        void MakePages(ScriptMachine& m, EngineState& state, ScriptObject& client) // 82AC0428
        {
            if (Field<ScriptArray>(m, client, u"Pool").count > 0)
                return;
            AskToBeCleaned(m, state, client);
            ScriptObject& screen = ItsScreen(m, client);
            ScriptObject* const own = Field<ScriptObject*>(m, screen, u"Movie");
            if (!own)
                throw ScriptError("a main menu without a film");
            CloseMovie(m, state, *own, true);
            Field<ScriptObject*>(m, screen, u"Movie") = nullptr;
            ScriptName first{};
            const ScriptArray& all = Field<ScriptArray>(m, client, u"Screens");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members page = InList(m, client, u"Screens", all, i);
                ScriptObject* const info = page.Get<ScriptObject*>(u"MovieInfo");
                if (!info)
                    continue;
                const ScriptName name = PageName(m, page);
                ScriptObject* const cls = Field<ScriptObject*>(m, screen, u"MoviePlayerClass");
                ScriptObject* const film = cls ? m.MakeObject(cls->stored, &client, m.World().Names().Text(name), nullptr, 0, nullptr, true) : nullptr;
                if (!film)
                    throw ScriptError("a page of the main menu that nobody can play");
                Field<ScriptObject*>(m, *film, u"MovieInfo") = info;
                for (const char16_t* flag : { u"bAllowFocus", u"bAllowInput" })
                    Field<bool>(m, *film, flag) = Field<bool>(m, *own, flag);
                for (const char16_t* thing : { u"FSCmdHandler", u"ExternalInterface", u"RenderTexture" })
                    Field<ScriptObject*>(m, *film, thing) = Field<ScriptObject*>(m, *own, thing);
                for (const char16_t* way : { u"RenderTextureMode", u"ScaleMode", u"Align", u"TimingMode" })
                    Field<uint8_t>(m, *film, way) = Field<uint8_t>(m, *own, way);
                PutPage(m, state, client, *film, false);
                Append(m, client, u"Pool", film);
                if (first == ScriptName{})
                    first = name;
            }
            if (first != ScriptName{})
                ShowMenuPage(m, state, client, first);
        }

        void DropPages(ScriptMachine& m, EngineState& state, ScriptObject& client) // Clean, 380, 82ABEFE8
        {
            ScriptArray& pool = Field<ScriptArray>(m, client, u"Pool"); // 82AC0718
            for (int32_t i = 0; i < pool.count; i++)
                if (ScriptObject* const film = At(pool, i))
                {
                    CloseMovie(m, state, *film, true);
                    for (const char16_t* thing : { u"FSCmdHandler", u"ExternalInterface", u"RenderTexture" })
                        Field<ScriptObject*>(m, *film, thing) = nullptr;
                    reinterpret_cast<ScriptObject**>(pool.data)[i] = nullptr;
                }
            ResizeArray(ElementOf(m, client, u"Pool"), pool, 0);
            for (const char16_t* which : { u"PendingHide", u"PendingShow" })
            {
                const Pending one = PendingOf(m, client, which);
                one.film = nullptr, one.after = 0.0f;
            }
            Field<bool>(m, client, u"bPendingCaptureInput") = true;
            TakeKeys(m, state, client, true);
        }
    }

    void StopMenuKeys(ScriptMachine& m, EngineState& state, ScriptObject& client)
    {
        ScriptObject* const player = FirstPlayer(m, state);
        if (ScriptObject* const input = player ? As(m, Field<ScriptObject*>(m, *player, u"PlayerInput"), u"SHGame.SHPlayerInput") : nullptr)
            LetGoOfKeys(m, state, *input);
        // The original has the films forget what the page on top captures and is still pressed, too (82986F88). After the line above nothing is.
        Field<bool>(m, client, u"bPendingCaptureInput") = false;
        TakeKeys(m, state, client, false);
    }

    void ShowMenuPage(ScriptMachine& m, EngineState& state, ScriptObject& client, ScriptName page)
    {
        const ScriptArray& pool = Field<ScriptArray>(m, client, u"Pool");
        ScriptObject** const films = reinterpret_cast<ScriptObject**>(pool.data);
        ScriptObject** const found = std::find_if(films, films + pool.count, [&](ScriptObject* one) { return one && NameOf(m, *one) == page; });
        if (found == films + pool.count)
        {
            m.Warn("the main menu has no such page");
            return;
        }
        ScriptObject& film = **found;
        StopMenuKeys(m, state, client);
        float after = 0.0f;
        if (Field<ScriptArray>(m, client, u"Stack").count > 0)
        {
            ScriptObject* const top = TopPage(m, client);
            const auto its = PageNamed(m, client, NameOf(m, top ? *top : throw ScriptError("a main menu with a page missing")));
            HidePage(m, client, top);
            after = its ? its->Get<float>(u"TransformToNextTime") : 0.0f;
        }
        const Pending show = PendingOf(m, client, u"PendingShow");
        show.after = after, show.film = &film;
        Arrive(m, client, film);
    }

    void LeaveMenuPage(ScriptMachine& m, EngineState& state, ScriptObject& client)
    {
        StopMenuKeys(m, state, client);
        ScriptArray& pile = Field<ScriptArray>(m, client, u"Stack");
        if (pile.count > 0)
        {
            ScriptObject* const top = TopPage(m, client);
            RemoveFromArray(ElementOf(m, client, u"Stack"), pile, pile.count - 1, 1);
            HidePage(m, client, top);
        }
        if (ScriptObject* const before = TopPage(m, client))
        {
            const auto its = PageNamed(m, client, NameOf(m, *before));
            const Pending show = PendingOf(m, client, u"PendingShow");
            show.after = its ? its->Get<float>(u"TransformBackTime") : 0.0f, show.film = before;
            Arrive(m, client, *before);
            return;
        }
        ScriptObject* const screen = ScreenOf(m, client); // 82A38780
        if (ScriptObject* const all = screen ? As(m, Field<ScriptObject*>(m, *screen, u"Outer"), u"OurGameGFx.OurGFxGuiManager") : nullptr)
            CloseScreen(m, state, *all, screen, true);
    }

    void OpenMenuPages(ScriptMachine& m, EngineState& state, ScriptObject& client)
    {
        const auto& films = state.loading_films;
        if (films.plays && films.plays() && films.under_menu)
            films.under_menu(true);
        MakePages(m, state, client);
    }

    void TickMenuPages(ScriptMachine& m, EngineState& state, ScriptObject& client, float seconds)
    {
        TickPending(m, state, client, seconds);
        if (const bool wanted = Field<bool>(m, client, u"bPendingCaptureInput"); wanted != Field<bool>(m, client, u"bCaptureInput"))
            TakeKeys(m, state, client, wanted);
    }

    void CleanMenuPages(ScriptMachine& m, EngineState& state, ScriptObject& client)
    {
        ForgetToClean(m, state, client);
        DropPages(m, state, client);
        if (state.loading_films.under_menu)
            state.loading_films.under_menu(false);
        ScriptObject* const player = FirstPlayer(m, state); // 82AB6920
        if (ScriptObject* const clouds = player ? Field<ScriptObject*>(m, *player, u"OnScreenTextManager") : nullptr)
            ReleaseCloud(m, state, *clouds, Field<ScriptName>(m, client, u"CloudName"));
        else if (player)
            throw ScriptError("a player without clouds over the screen");
    }

    void RegisterMainMenu(ScriptMachine& machine, EngineState& state)
    {
        const auto menu = [&](const char16_t* name, auto body) {
            machine.Register(std::u16string(u"SHGame.GuiClient_Frontend.") + name, [&state, body](NativeCall& call) { body(call, call.machine, state, *call.self); });
        };
        using C = NativeCall;
        using M = ScriptMachine;
        using S = EngineState;
        using O = ScriptObject;

        menu(u"Clean", [](C&, M& m, S& s, O& client) { DropPages(m, s, client); });
        menu(u"ShowScreen", [](C& call, M& m, S& s, O& client) { ShowMenuPage(m, s, client, m.NameFrom(call.Get<std::u16string>(0))); });
        menu(u"HideScreen", [](C&, M& m, S& s, O& client) { LeaveMenuPage(m, s, client); });
        menu(u"GetPreviousScreen", [](C& call, M& m, S&, O& client) { call.Return(PageBefore(m, client)); });
        menu(u"FireKismetEvent", [](C& call, M& m, S&, O& client) { SayToLevel(m, client, m.NameFrom(call.Get<std::u16string>(0))); });

        // ---- Settings: those of the game, which it keeps for the player ----
        const auto game = [&](const char16_t* name, auto body) {
            menu(name, [body](C& call, M& m, S& s, O&) {
                if (ScriptObject* const its = GameOf(m, s))
                    body(call, m, s, *its);
            });
        };
        for (const auto& [name, which] : { std::pair{ u"SetSubtitlesEnabled", Setting::Subtitles }, { u"SetTipsEnabled", Setting::Tips }, { u"SetHintsEnabled", Setting::Hints }, { u"SetHighlightingEnabled", Setting::Highlights } })
            game(name, [which](C& call, M& m, S& s, O& its) { SetGameSetting(m, s, its, which, int32_t(call.Get<int32_t>(0) != 0)); }); // 82AC1F30, 82AC1F98, 82AC2000, 82AC2068
        game(u"SetInvertAxis", [](C& call, M& m, S& s, O& its) { // 82AC1EB8
            SetGameSetting(m, s, its, Setting::InvertX, int32_t(call.Get<int32_t>(0) != 0));
            SetGameSetting(m, s, its, Setting::InvertY, int32_t(call.Get<int32_t>(1) != 0));
        });
        game(u"SetDifficulties", [](C& call, M& m, S& s, O& its) { // 82AC1DB8
            SetGameSetting(m, s, its, Setting::Difficulty, int32_t(uint8_t(call.Get<int32_t>(0))));
            SetGameSetting(m, s, its, Setting::PuzzleDifficulty, int32_t(uint8_t(call.Get<int32_t>(1))));
        });
        game(u"SetDisplaySettings", [](C& call, M& m, S& s, O& its) { // 82AC1E30
            const float gamma = call.Get<float>(0);
            if (ScriptObject* const settings = SettingsOfPlayer(m, s))
                ChangeSetting(m, *settings, int32_t(Setting::ScreenWasSet), 1);
            SetGameSetting(m, s, its, Setting::Gamma, gamma);
        });
        game(u"SetThreeDeeMode", [](C& call, M& m, S& s, O& its) { constexpr int32_t kOn = 2; SetGameSetting(m, s, its, Setting::Depth, call.Get<int32_t>(0) ? kOn : 0); }); // 82AC20D0
        game(u"SetEyeSeparation", [](C& call, M& m, S& s, O& its) { SetGameSetting(m, s, its, Setting::EyeSeparation, call.Get<float>(0)); });                              // 82AC2148
        game(u"SaveSettings", [](C&, M& m, S& s, O&) { StoreSettings(m, s); });                                                                                            // 82AC1668
        for (const char16_t* name : { u"SetAudioSettings", u"ResetAudioSettings", u"RestoreGame", u"OpenDebugConsoleEventUI", u"OnDebugConsoleEventUIClosed" })
            menu(name, [](C&, M&, S&, O&) {}); // VERIFIED_NOOP: 82A0BD40 is a bare return
        menu(u"CanOpenDebugConsoleEventUI", [](C& call, M&, S&, O&) { call.Return(false); }); // 82882AD0

        for (const auto& [name, which] : { std::pair{ u"GetGameDifficulties", u"act" }, { u"GetAdventureDifficulties", u"adv" } }) // 82AC1A60, 82AC1AC8 and 82ABE900
            menu(name, [which](C& call, M& m, S& s, O& client) {
                Answers texts;
                for (const char16_t* const one : { u"easy", u"normal", u"hard" })
                    texts.push_back(Flash::Value(TextOf(m, s, m.NameFrom(std::u16string(u"menu.new_game.") + which + u"_difficulty." + one))));
                Respond(m, s, client, call.Get<int32_t>(0), std::move(texts));
            });
        menu(u"LoadSettings", [](C& call, M& m, S& s, O& client) { // 82AC1348
            std::u16string all;
            const auto fraction = [&](const char16_t* name, Setting which) {
                const std::string number = std::format("{:f}", double(PlayerFraction(m, SettingsOfPlayer(m, s), int32_t(which))));
                Say(all, name, std::u16string(number.begin(), number.end()));
            };
            const auto whole = [&](Setting which) { return PlayerSetting(m, s, int32_t(which)); };
            if (ScriptObject* const its = GameOf(m, s))
            {
                Say(all, u"language", s.language);
                Say(all, u"display_initialized", whole(Setting::ScreenWasSet) > 0);
                fraction(u"gamma", Setting::Gamma);
                Say(all, u"adv_difficulty", Number(AdventureDifficulty(m, s, *its))), Say(all, u"game_difficulty", Number(GameDifficulty(m, s, *its)));
                Say(all, u"invert_look_x", whole(Setting::InvertX) > 0), Say(all, u"invert_look_y", whole(Setting::InvertY) > 0);
                Say(all, u"subtitles", whole(Setting::Subtitles) > 0), Say(all, u"tips", whole(Setting::Tips) > 0);
                Say(all, u"hints", HintsWanted(m, s, *its, true)), Say(all, u"highlighting", whole(Setting::Highlights) > 0);
                Say(all, u"threedee", uint8_t(whole(Setting::Depth)) == 2);
                fraction(u"eyeseparation", Setting::EyeSeparation);
                Say(all, u"japan_build", false);
            }
            Respond(m, s, client, call.Get<int32_t>(0), { Flash::Value(all) });
        });
        menu(u"IsInCinematicMode", [](C& call, M& m, S& s, O&) { // 82ABF088
            ScriptObject* const player = FirstPlayer(m, s);
            call.Return(player && Field<bool>(m, *player, u"bCinematicMode"));
        });
    }
}
