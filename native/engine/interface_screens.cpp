#include "interface_screens.h"

#include "books.h"
#include "interface_clients.h"
#include "input_hints.h"
#include "input_rules.h"
#include "interface_films.h"
#include "level_steps.h"
#include "main_menu.h"
#include "notices.h"
#include "playback.h"
#include "player_keys.h"
#include "scenery.h"
#include "screen_clouds.h"
#include "puzzles.h"
#include "sequences.h"
#include "sign_in.h"
#include "text.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr uint64_t kOfOneRun = uint64_t(1) << 46; // never stored

        constexpr float kUsualTime = -1.0f; // the manager's own

        ScriptName NameOf(ScriptMachine& m, ScriptObject& o) { return m.NameFrom(m.NameOf(&o)); }
        ScriptObject* OuterOf(ScriptMachine& m, ScriptObject& o) { return Field<ScriptObject*>(m, o, u"Outer"); }
        void NeedsArranging(ScriptMachine& m, ScriptObject& manager) { Field<bool>(m, manager, u"bNeedAdjustScreensStates") = true; }

        // OurGameGFx.OurGFxGuiManager.GuiScreenData: one of the pile, the last on top
        struct Entry
        {
            ScriptName& name;
            ScriptObject*& screen;
            uint8_t &state, &wanted;
            float& time; // until it is in the state that is wanted
            bool& unprepared;
        };
        ScriptArray& Pile(ScriptMachine& m, ScriptObject& manager) { return Field<ScriptArray>(m, manager, u"Screens"); }
        Entry At(ScriptMachine& m, ScriptObject& manager, int32_t i)
        {
            const Members one = InList(m, manager, u"Screens", Pile(m, manager), i);
            return { one.Get<ScriptName>(u"Identifier"), one.Get<ScriptObject*>(u"Screen"), one.Get<uint8_t>(u"CurrentState"), one.Get<uint8_t>(u"PendingState"), one.Get<float>(u"PendingTime"), one.Get<bool>(u"bNeedsInit") };
        }
        int32_t Find(ScriptMachine& m, ScriptObject& manager, ScriptName name) // 82A39548
        {
            for (int32_t i = 0; i < Pile(m, manager).count; i++)
                if (At(m, manager, i).name == name)
                    return i;
            return -1;
        }

        ScriptObject* MovieOf(ScriptMachine& m, ScriptObject& screen) { return Field<ScriptObject*>(m, screen, u"Movie"); }
        bool HasFilm(ScriptMachine& m, EngineState& state, ScriptObject& screen)
        {
            ScriptObject* const movie = MovieOf(m, screen);
            return movie && FilmsOf(state).Of(movie);
        }
        bool HasKeys(ScriptMachine& m, EngineState& state, ScriptObject& movie) // 829A67F8
        {
            const auto film = FilmsOf(state).Of(&movie);
            return film && FocusedPlayer(state, Field<int32_t>(m, movie, u"LocalPlayerOwnerIndex")) == &movie && film->takes_focus && film->takes_keys;
        }

        // The functions that a variable names; whether there is one
        bool Say(ScriptMachine& m, ScriptObject& who, const char16_t* variable, const std::function<void(const ScriptFunction&, std::byte*)>& fill = [](const ScriptFunction&, std::byte*) {})
        {
            return CallNamed(m, who, Field<ScriptDelegate>(m, who, variable), fill);
        }
        template <typename T> void Give(const ScriptFunction& f, std::byte* values, size_t i, const T& value)
        {
            if (i < f.parameters.size())
                *reinterpret_cast<T*>(values + f.parameters[i]->offset) = value;
        }
        void SayYesOrNo(ScriptMachine& m, ScriptObject& who, const char16_t* variable, bool value)
        {
            Say(m, who, variable, [&](const ScriptFunction& f, std::byte* values) { Give(f, values, 0, value); });
        }

        void LetGo(ScriptMachine& m, EngineState& state)
        {
            ScriptObject* const player = FirstPlayer(m, state);
            if (ScriptObject* const input = player ? Field<ScriptObject*>(m, *player, u"PlayerInput") : nullptr)
                LetGoOfKeys(m, state, *input);
        }

        // SetPause of the manager, and the sounds go on or not from this frame on. 82A39320
        void Pause(ScriptMachine& m, EngineState& state, ScriptObject& manager, bool paused)
        {
            m.Tell(manager, u"SetPause", paused);
            if (state.sounds_now)
                state.sounds_now(!paused);
        }

        // ---- What the kinds of screens do ----
        bool Activate(ScriptMachine& m, EngineState& state, ScriptObject& screen) // 284, 82AC51B0
        {
            if (Is(m, screen, u"SHGame.GuiScreen_Frontend") && Field<bool>(m, screen, u"bPauseBackgroundMusic"))
                state.quiet_for_screens++;
            return true;
        }

        void Deactivate(ScriptMachine& m, EngineState& state, ScriptObject& screen) // 288, 82A38FC8, 82AC5200, 82AD5548
        {
            if (Is(m, screen, u"SHGame.GuiScreen_Frontend") && Field<bool>(m, screen, u"bPauseBackgroundMusic"))
                state.quiet_for_screens--;
            if (Is(m, screen, u"SHGame.GuiScreen_Puzzle"))
                Say(m, screen, u"__NotifyClose__Delegate");
            if (Say(m, screen, u"__OnScreenClosing__Delegate", [&](const ScriptFunction& f, std::byte* values) { Give<ScriptObject*>(f, values, 0, &screen); }))
                Field<ScriptDelegate>(m, screen, u"__OnScreenClosing__Delegate") = {};
        }

        ScriptObject* MenuOf(ScriptMachine& m, ScriptObject& screen) { return As(m, Field<ScriptObject*>(m, screen, u"Client"), u"SHGame.GuiClient_Frontend"); } // 82ADAB18

        void UpdateFocus(ScriptMachine& m, EngineState& state, ScriptObject& screen) // 296, 82A39078
        {
            ScriptObject* const film = Is(m, screen, u"SHGame.GuiScreen_Puzzle") ? MovieOf(m, screen) : nullptr;
            const bool had = film && HasKeys(m, state, *film);
            if (Is(m, screen, u"SHGame.GuiScreen_Frontend"))
                if (ScriptObject* const client = MenuOf(m, screen)) // 82AC5260
                    OpenMenuPages(m, state, *client);
            const bool wants = Field<bool>(m, screen, u"bCaptureInput");
            if (wants)
                ReadFilmKeys(m, state, Field<std::u16string>(m, screen, u"KeyMappingName"));
            if (ScriptObject* const movie = MovieOf(m, screen); movie && HasKeys(m, state, *movie) != wants)
                if (const auto film = FilmsOf(state).Of(movie))
                    film->takes_focus = film->takes_keys = wants;
            FocusFilms(m, state);
            if (Is(m, screen, u"SHGame.GuiScreen_Puzzle"))
            {
                ScriptObject* const movie = MovieOf(m, screen);
                PuzzleFocusChanged(m, state, screen, had, movie && HasKeys(m, state, *movie));
            }
        }

        void TickScreen(ScriptMachine& m, EngineState& state, ScriptObject& screen, float seconds) // 316, 82A38CB0
        {
            ScriptObject* const movie = MovieOf(m, screen);
            if (bool& loaded = Field<bool>(m, screen, u"bIsLoaded"); !loaded && movie)
            {
                loaded = HasFilm(m, state, screen);
                if (loaded)
                {
                    AdvanceFilm(m, state, *movie, 0.0f);
                    if (ScriptObject* const still = MovieOf(m, screen))
                        ShowFilm(m, state, *still, true), PauseFilm(state, *still, false);
                }
            }
            if (Is(m, screen, u"SHGame.GuiScreen_Frontend"))
                if (ScriptObject* const client = MenuOf(m, screen)) // 82AC5150
                    TickMenuPages(m, state, *client, seconds);
        }

        // 82A07080, 82A07108: somebody's things that nobody else holds on to
        void HoldOn(ScriptMachine& m, EngineState& state, ScriptObject& screen, bool hold)
        {
            ScriptObject* const game = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"OurGameGFx.OurGFxGameInfo");
            if (!game)
                return;
            ScriptObject* const holder = Field<ScriptObject*>(m, *game, u"LonelyObjectReferencer");
            if (!holder)
                throw ScriptError("a game without a place for what nobody holds");
            ScriptArray& all = Field<ScriptArray>(m, *m.Use(holder), u"References");
            const auto objects = std::span(reinterpret_cast<ScriptObject**>(all.data), size_t(all.count));
            const auto at = std::ranges::find(objects, &screen);
            if (hold && at == objects.end())
            {
                InsertInArray(ElementOf(m, *holder, u"References"), all, all.count, 1);
                reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = &screen;
            }
            else if (!hold && at != objects.end())
                for (int32_t i = all.count; i-- > 0;)
                    if (reinterpret_cast<ScriptObject**>(all.data)[i] == &screen)
                        RemoveFromArray(ElementOf(m, *holder, u"References"), all, i, 1);
        }

        ScriptObject* CloudsOf(ScriptMachine& m, EngineState& state)
        {
            ScriptObject* const player = FirstPlayer(m, state);
            ScriptObject* const clouds = player ? Field<ScriptObject*>(m, *player, u"OnScreenTextManager") : nullptr;
            if (player && !clouds)
                throw ScriptError("a player without clouds over the screen");
            return clouds;
        }

        void Clean(ScriptMachine& m, EngineState& state, ScriptObject& screen) // 312, 82A38C10 and 82AC50D8
        {
            if (Is(m, screen, u"SHGame.GuiScreen_Frontend"))
                Say(m, screen, u"__NotifyClose__Delegate");
            Field<ScriptDelegate>(m, screen, u"__OnScreenClosing__Delegate") = {};
            if (ScriptObject* const client = As(m, Field<ScriptObject*>(m, screen, u"Client"), u"SHGame.GuiClientSH"); client && Is(m, *client, u"SHGame.GuiClient_Frontend"))
                CleanMenuPages(m, state, *client);
            else if (client) // 82AB6920
                if (ScriptObject* const clouds = CloudsOf(m, state))
                    ReleaseCloud(m, state, *clouds, Field<ScriptName>(m, *client, u"CloudName"));
            if (ScriptObject*& movie = Field<ScriptObject*>(m, screen, u"Movie"))
            {
                Field<ScriptObject*>(m, *m.Use(movie), u"FSCmdHandler") = nullptr;
                CloseMovie(m, state, *movie, true);
                movie = nullptr;
            }
            HoldOn(m, state, screen, false);
        }

        // 82A38D58: the player for its film, and its client
        bool MakeMovie(ScriptMachine& m, EngineState& state, ScriptObject& screen)
        {
            ScriptObject* const kind = Field<ScriptObject*>(m, screen, u"MovieTemplate");
            if (!kind)
                return false;
            const std::u16string name = m.World().Names().Text(NameOf(m, screen)) + u"_Movie";
            ScriptObject*& movie = Field<ScriptObject*>(m, screen, u"Movie");
            if (Is(m, *m.Use(kind), u"GFxUI.GFxMovie"))
                movie = m.MakeObject(kind->type->id, &screen, name, kind, kOfOneRun, nullptr, true);
            else if (ScriptObject* const cls = Field<ScriptObject*>(m, screen, u"MoviePlayerClass"))
            {
                movie = m.MakeObject(cls->stored, &screen, name, nullptr, kOfOneRun);
                if (movie)
                    Field<ScriptObject*>(m, *movie, u"MovieInfo") = As(m, kind, u"GFxUI.SwfMovie");
            }
            if (!movie || !Field<ScriptObject*>(m, *movie, u"MovieInfo"))
            {
                movie = nullptr;
                return false;
            }
            ScriptObject& made = *movie;
            Field<ScriptObject*>(m, made, u"FSCmdHandler") = &screen;
            ScriptObject*& client = Field<ScriptObject*>(m, screen, u"Client");
            if (!client) // 82A3AF48
            {
                const std::u16string wanted = m.World().Names().Text(Field<ScriptName>(m, screen, u"DefaultClientClassName"));
                const std::vector<DefinitionId> all = m.Program().Named(wanted);
                if (const auto cls = std::ranges::find_if(all, [&](DefinitionId one) { return m.Program().IsClass(one); }); cls != all.end())
                    client = m.MakeObject(*cls, &screen, {}, nullptr, kOfOneRun);
            }
            Field<ScriptObject*>(m, made, u"ExternalInterface") = client;
            Field<bool>(m, made, u"bAllowInput") = Field<bool>(m, made, u"bAllowFocus") = Field<bool>(m, screen, u"bCaptureInput");
            if (ScriptObject* const texture = Field<ScriptObject*>(m, screen, u"RenderTexture"))
                Field<uint8_t>(m, made, u"RenderTextureMode") = Field<uint8_t>(m, screen, u"RenderTextureMode"), Field<ScriptObject*>(m, made, u"RenderTexture") = texture;
            SetFilmPriority(m, state, made, uint8_t(Field<int32_t>(m, screen, u"InputPriority")));
            return true;
        }

        // How large the film is on the screen, and how much of its stage lies beside it
        void Measure(ScriptMachine& m, EngineState& state, ScriptObject& screen, ScriptObject& movie)
        {
            struct Size { int32_t width, height; };
            const auto up = [](float v) { return int32_t(float(std::ceil(double(v)))); };
            const auto size = [&](const char16_t* name) { const Members to = Inside(m, screen, name); return [to](Size s) { to.Get<int32_t>(u"X") = s.width, to.Get<int32_t>(u"Y") = s.height; return s; }; };
            const auto film = FilmsOf(state).Of(&movie);
            const auto& all = FilmsOf(state).screen;
            ScriptObject* const texture = Field<ScriptObject*>(m, movie, u"RenderTexture");
            const Size seen = size(u"ScreenSize")(texture ? Size{ up(float(Field<int32_t>(m, *texture, u"SizeX"))), up(float(Field<int32_t>(m, *texture, u"SizeY"))) }
                                                          : Size{ up((*all)[0]), up((*all)[1]) });
            const Flash::Box stage = PlaybackOf(m, state, film).Main()->bounds;
            const Size whole = size(u"MovieSize")({ int32_t((stage.right - stage.left) / Flash::kTwips), int32_t((stage.bottom - stage.top) / Flash::kTwips) });
            const bool by_width = up(float(whole.height * seen.width) / float(whole.width)) < seen.height;
            const float scale = by_width ? float(whole.width) / float(seen.width) : float(whole.height) / float(seen.height);
            const Size real = size(u"RealSize")({ up(float(seen.width) * scale), up(float(seen.height) * scale) });
            size(u"RealOffset")({ up(float(whole.width - real.width) * 0.5f), up(float(whole.height - real.height) * 0.5f) });
        }

        // ---- The manager's steps ----
        void Want(ScriptMachine& m, EngineState& state, ScriptObject& manager, int32_t which, uint8_t to, float seconds) // 82A39888
        {
            if (const Entry one = At(m, manager, which); one.wanted != to)
            {
                one.wanted = to;
                one.time = seconds < 0.0f ? Field<float>(m, manager, u"TransitionTime") : seconds;
                if (to == uint8_t(ScreenState::Open) && !Activate(m, state, *m.Use(one.screen)))
                    one.time = 0.0f, one.wanted = uint8_t(ScreenState::Closed);
            }
            LetGo(m, state);
            SayYesOrNo(m, manager, u"__OnNeedDisableInput__Delegate", true);
            NeedsArranging(m, manager);
        }

        // 82A399C0: a screen on its way from one state to another; the one of the two that is further open
        uint8_t GoOn(ScriptMachine& m, EngineState& state, ScriptObject& manager, int32_t which, float seconds)
        {
            constexpr uint8_t kAside = uint8_t(ScreenState::Aside), kOpen = uint8_t(ScreenState::Open);
            const Entry one = At(m, manager, which);
            if (one.state == one.wanted)
                return one.wanted;
            const auto prepare = [&] {
                if (one.unprepared)
                    PrepareScreen(m, state, *m.Use(one.screen)), one.unprepared = false;
            };
            one.time -= seconds;
            const uint8_t to = one.wanted;
            if (one.time > 0.0f)
            {
                const float left = one.time / Field<float>(m, manager, u"TransitionTime");
                if (to == kOpen)
                    prepare(), ScreenShows(m, state, *m.Use(one.screen), 1.0f - one.time / Field<float>(m, manager, u"TransitionTime"));
                else if (to && to <= kAside)
                    ScreenShows(m, state, *m.Use(one.screen), left);
                return std::max(one.state, one.wanted);
            }
            one.time = 0.0f, one.state = to;
            if (to == kOpen)
            {
                prepare();
                ScreenShows(m, state, *m.Use(one.screen), 1.0f);
                if (one.screen == At(m, manager, Pile(m, manager).count - 1).screen)
                    UpdateFocus(m, state, *one.screen);
                if (Field<bool>(m, *one.screen, u"bPauseGame"))
                    Pause(m, state, manager, true);
            }
            else if (to && to <= kAside)
                ScreenShows(m, state, *m.Use(one.screen), 0.0f), Deactivate(m, state, *one.screen);
            NeedsArranging(m, manager);
            return std::max(one.state, one.wanted);
        }

        void Remove(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScriptObject* screen) // 82A39740
        {
            if (!screen)
                return;
            const ScriptName name = NameOf(m, *screen);
            for (int32_t i = Pile(m, manager).count; i-- > 0;)
                if (At(m, manager, i).name == name)
                {
                    ScriptObject* const gone = At(m, manager, i).screen;
                    RemoveFromArray(ElementOf(m, manager, u"Screens"), Pile(m, manager), i, 1);
                    if (gone)
                        Clean(m, state, *m.Use(gone));
                    break;
                }
            NeedsArranging(m, manager);
        }

        // 82A39BF8
        void Arrange(ScriptMachine& m, EngineState& state, ScriptObject& manager, uint8_t to)
        {
            constexpr uint8_t kUnder = uint8_t(ScreenState::Under), kOpen = uint8_t(ScreenState::Open);
            for (int32_t i = Pile(m, manager).count; i-- > 0;)
            {
                const Entry one = At(m, manager, i);
                if (!one.screen)
                    continue;
                const uint8_t its = Field<bool>(m, *m.Use(one.screen), u"bVisibleAlways") ? kOpen : to;
                if (its >= kUnder && one.wanted >= kUnder && one.state >= kUnder && (one.state != its || one.wanted > its))
                    one.unprepared = true, Want(m, state, manager, i, its, kUsualTime);
                if (Field<bool>(m, *one.screen, u"bHideOtherScreens") && one.wanted >= kUnder)
                    to = kUnder;
            }
            bool wants_keys = false;
            if (const int32_t count = Pile(m, manager).count)
            {
                const Entry top = At(m, manager, count - 1);
                wants_keys = top.wanted == kOpen && Field<bool>(m, *m.Use(top.screen), u"bCaptureInput");
                ReadFilmKeys(m, state, wants_keys ? Field<std::u16string>(m, *top.screen, u"KeyMappingName") : std::u16string());
                FocusFilms(m, state);
            }
            LetGo(m, state);
            Say(m, manager, u"__OnNeedCaptureInput__Delegate", [&](const ScriptFunction& f, std::byte* values) { Give(f, values, 0, wants_keys), Give<ScriptObject*>(f, values, 1, &manager); });
            SayYesOrNo(m, manager, u"__OnNeedDisableInput__Delegate", false);
            Field<bool>(m, manager, u"bNeedAdjustScreensStates") = false;
        }

        // 320: what the player can do on a screen. 82C6F378, 82AE4578, 82AEADB8, 82AD5860
        std::vector<Members> ActionsOf(ScriptMachine& m, EngineState& state, ScriptObject& screen, std::optional<GuiActions>& book)
        {
            if (Is(m, screen, u"SHGame.GuiScreen_Frontend") || Is(m, screen, u"SHGame.GuiScreen_InteractiveDialogue") || Is(m, screen, u"SHGame.GuiScreen_Inventory"))
                return {};
            if (Is(m, screen, u"SHGame.GuiScreen_Book"))
            {
                ScriptObject* const its = m.Use(Field<ScriptObject*>(m, screen, u"Book"));
                ScriptObject* const client = its && Field<bool>(m, *its, u"bVisible") ? As(m, Field<ScriptObject*>(m, screen, u"Client"), u"SHGame.GuiClient_Book") : nullptr;
                return client ? book.emplace(BookActions(m, state, *client, screen)).All(m) : std::vector<Members>();
            }
            if (Is(m, screen, u"SHGame.GuiScreen_Puzzle"))
                return PuzzleActions(m, screen);
            const ScriptArray& all = Field<ScriptArray>(m, screen, u"Actions");
            std::vector<Members> found;
            for (int32_t i = 0; i < all.count; i++)
                found.push_back(InList(m, screen, u"Actions", all, i));
            return found;
        }

        // 82AB8A78, 82AB8B48, 82AB8A90: what is there while playing goes with the uppermost open screen that says how it should look
        void DressHud(ScriptMachine& m, EngineState& state, ScriptObject& manager)
        {
            enum Looks : uint8_t { kNever, kAlways, kWithKeys };
            constexpr int32_t kUsualLayout = 2;
            ScriptObject* const hud = Notices(m, state);
            ScriptObject* by = nullptr;
            for (int32_t i = Pile(m, manager).count; i-- > 0 && !by;)
            {
                const Entry one = At(m, manager, i);
                ScriptObject* const screen = one.state == uint8_t(ScreenState::Open) ? As(m, one.screen, u"SHGame.GuiScreenSH") : nullptr;
                const uint8_t looks = screen ? Field<uint8_t>(m, *screen, u"HudAppearenceUpdate") : uint8_t(kNever);
                if (looks != kNever && (looks != kWithKeys || Field<bool>(m, *screen, u"bCaptureInput")))
                    by = screen;
            }
            if (!hud)
                return;
            if (by && Field<bool>(m, *by, u"bHideHudCompletely"))
                return HideHud(m, state, *hud, Field<bool>(m, *by, u"bPauseGame"));
            SetHudLayout(m, *hud, by ? Field<uint8_t>(m, *by, u"HudLayoutType") : uint8_t(kUsualLayout));
            ClearHudActions(m, *hud);
            std::optional<GuiActions> book;
            GiveHudActions(m, *hud, by ? ActionsOf(m, state, *by, book) : std::vector<Members>());
            ShowHud(m, state, *hud);
        }
    }

    void SceneryActs(ScriptMachine& m, ScriptObject& manager, bool acts) { Field<bool>(m, manager, u"bSceneryActionInProgress") = acts, NeedsArranging(m, manager); }

    // Function 1208 of a player, 82A381E0: of the window that they play in
    ScriptObject* ScreensOf(ScriptMachine& m, ScriptObject& controller)
    {
        ScriptObject* const local = As(m, Field<ScriptObject*>(m, controller, u"Player"), u"Engine.LocalPlayer");
        ScriptObject* const window = local ? As(m, Field<ScriptObject*>(m, *local, u"ViewportClient"), u"OurGameGFx.OurGFxGameViewportClient") : nullptr;
        return window ? Field<ScriptObject*>(m, *window, u"GuiManager") : nullptr;
    }

    void TickScreens(ScriptMachine& m, EngineState& state, ScriptObject& manager, float seconds)
    {
        if (Field<bool>(m, manager, u"bNeedAdjustScreensStates"))
            ArrangeScreens(m, state, manager, ScreenState::Open);
        std::vector<ScriptObject*> closed; // 82A39E68
        for (int32_t i = 0, count = Pile(m, manager).count; i < count; i++)
        {
            if (i >= Pile(m, manager).count)
                throw ScriptError("a screen that went while the others had their turn");
            if (!At(m, manager, i).screen)
                continue;
            const uint8_t is = GoOn(m, state, manager, i, seconds);
            if (is == uint8_t(ScreenState::Closed))
                Pause(m, state, manager, false), closed.push_back(At(m, manager, i).screen);
            else if (is == uint8_t(ScreenState::Open))
                TickScreen(m, state, *m.Use(At(m, manager, i).screen), seconds);
        }
        for (; !closed.empty(); closed.pop_back())
            Remove(m, state, manager, closed.back());
    }

    bool ScreenIsOpen(ScriptMachine& m, ScriptObject& manager, ScriptName name) { return Find(m, manager, name) >= 0; }

    ScriptObject* OpenScreen(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScriptObject* kind, ScriptObject* handler)
    {
        if (!kind)
            return nullptr;
        if (!As(m, kind, u"OurGameGFx.GuiScreen"))
            throw ScriptError("a screen that is none");
        const ScriptName name = NameOf(m, *m.Use(kind));
        int32_t which = Find(m, manager, name);
        if (which < 0) // 82A395A8
        {
            ScriptObject* const made = m.MakeObject(kind->type->id, &manager, m.World().Names().Text(name), kind, kOfOneRun, nullptr, true); // as its kind is now
            if (!made || !PrepareScreen(m, state, *made))
                return nullptr;
            ScriptArray& pile = Pile(m, manager);
            InsertInArray(ElementOf(m, manager, u"Screens"), pile, which = pile.count, 1);
            const Entry one = At(m, manager, which);
            one.name = NameOf(m, *made), one.screen = made, one.state = uint8_t(ScreenState::Gone);
            NeedsArranging(m, manager);
        }
        Field<ScriptObject*>(m, *m.Use(At(m, manager, which).screen), u"ExternalCommandHandler") = handler;
        Want(m, state, manager, which, uint8_t(ScreenState::Open), kUsualTime);
        return At(m, manager, which).screen;
    }

    void CloseScreen(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScriptObject* kind, bool at_once)
    {
        if (const int32_t which = kind ? Find(m, manager, NameOf(m, *m.Use(kind))) : -1; which >= 0)
            Want(m, state, manager, which, uint8_t(ScreenState::Closed), at_once ? 0.0f : kUsualTime);
    }

    void FocusScreen(ScriptMachine& m, ScriptObject& manager, ScriptObject* kind, bool focused)
    {
        const int32_t which = kind ? Find(m, manager, NameOf(m, *m.Use(kind))) : -1;
        ScriptObject* const screen = which >= 0 ? At(m, manager, which).screen : nullptr;
        if (!screen)
            return;
        m.Tell(*m.Use(screen), u"SetFocus", focused);
        NeedsArranging(m, manager);
    }

    void CloseAllScreens(ScriptMachine& m, EngineState& state, ScriptObject& manager)
    {
        for (const char16_t* who : { u"__OnNeedCaptureInput__Delegate", u"__OnNeedDisableInput__Delegate" })
            Field<ScriptDelegate>(m, manager, who) = {};
        for (int32_t i = 0; i < Pile(m, manager).count; i++)
            if (At(m, manager, i).screen)
            {
                Deactivate(m, state, *m.Use(At(m, manager, i).screen));
                Clean(m, state, *At(m, manager, i).screen);
                At(m, manager, i).screen = nullptr;
            }
        ResizeArray(ElementOf(m, manager, u"Screens"), Pile(m, manager), 0);
    }

    bool ScreensLetTheGameGoOn(ScriptMachine& m, ScriptObject& manager)
    {
        for (int32_t i = Pile(m, manager).count; i-- > 0;)
            if (const Entry one = At(m, manager, i); one.state >= uint8_t(ScreenState::Aside) && one.screen && Field<bool>(m, *m.Use(one.screen), u"bPauseGame"))
                return false;
        return true;
    }

    void ArrangeScreens(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScreenState to)
    {
        if (!Is(m, manager, u"SHGame.GuiManagerSH"))
            return Arrange(m, state, manager, uint8_t(to));
        ScriptObject* const player = FirstPlayer(m, state);
        ScriptObject* const person = player ? As(m, Field<ScriptObject*>(m, *player, u"Pawn"), u"SHGame.SHPawn") : nullptr;
        const bool nobody = !person || Field<int32_t>(m, *person, u"Health") <= 0, asks = Field<ScriptArray>(m, manager, u"Dialogs").count > 0;
        Arrange(m, state, manager, uint8_t(asks ? ScreenState::Aside : to));
        if (!Field<bool>(m, manager, u"bSceneryActionInProgress") && !asks && !nobody)
            return DressHud(m, state, manager);
        if (ScriptObject* const hud = Notices(m, state))
            HideHud(m, state, *hud, true);
        if (asks)
            Say(m, manager, u"__OnNeedCaptureInput__Delegate", [&](const ScriptFunction& f, std::byte* values) { Give(f, values, 0, true), Give<ScriptObject*>(f, values, 1, &manager); });
    }

    bool ScreenShows(ScriptMachine& m, EngineState& state, ScriptObject& screen, float strength)
    {
        ScriptObject* const movie = MovieOf(m, screen);
        const auto film = movie ? FilmsOf(state).Of(movie) : nullptr;
        const bool can = Field<bool>(m, screen, u"bIsLoaded") && film;
        if (can)
        {
            PauseFilm(state, *movie, !(strength > 0.0f));
            ShowFilm(m, state, *movie, strength > 0.0f);
            PlaybackOf(m, state, film).SetVariable(u"_root._alpha", double(strength * 100.0f)); // SetVariableNumber of the player
        }
        if (ScriptObject* const client = Is(m, screen, u"SHGame.GuiScreenSH") ? As(m, Field<ScriptObject*>(m, screen, u"Client"), u"SHGame.GuiClientSH") : nullptr)
            if (ScriptObject* const clouds = CloudsOf(m, state)) // 82AB6E48
                ShowCloud(m, *clouds, Field<ScriptName>(m, *client, u"CloudName"), !(std::fabs(strength) < 1e-8f));
        return can;
    }

    bool PrepareScreen(ScriptMachine& m, EngineState& state, ScriptObject& screen)
    {
        const bool ready = HasFilm(m, state, screen);
        if (!ready && Is(m, screen, u"SHGame.GuiScreenSH")) // 82C6F238: the keys for what one can do there, as far as they are on a gamepad
        {
            ScriptObject* const player = FirstPlayer(m, state);
            ScriptObject* const input = player ? As(m, Field<ScriptObject*>(m, *player, u"PlayerInput"), u"OurGameInput.OurPlayerInput") : nullptr;
            ScriptArray& actions = Field<ScriptArray>(m, screen, u"Actions");
            for (int32_t i = actions.count; i-- > 0;)
            {
                const Members one = InList(m, screen, u"Actions", actions, i);
                if (one.Get<bool>(u"bIsDebug"))
                    RemoveFromArray(ElementOf(m, screen, u"Actions"), actions, i, 1);
                else if (input)
                {
                    ScriptArray& keys = one.Get<ScriptArray>(u"Keys");
                    const ScriptName* const first = reinterpret_cast<const ScriptName*>(keys.data);
                    const std::vector<ScriptName> found = GamepadKeysFor(m, state, *input, std::vector<ScriptName>(first, first + keys.count));
                    ResizeArray(one.ElementOf(u"Keys"), keys, int32_t(found.size()));
                    std::ranges::copy(found, reinterpret_cast<ScriptName*>(keys.data));
                }
            }
        }
        if (ready)
            return true;
        Field<bool>(m, screen, u"bIsLoaded") = false;
        ScriptObject* const manager = OuterOf(m, screen);
        ScriptObject* const window = manager ? As(m, OuterOf(m, *manager), u"Engine.GameViewportClient") : nullptr;
        if (!window || !FilmsOf(state).screen || !MakeMovie(m, state, screen))
            return false;
        ScriptObject& movie = *MovieOf(m, screen);
        if (!StartMovie(m, state, movie, false))
        {
            Field<ScriptObject*>(m, screen, u"Movie") = nullptr;
            return false;
        }
        if (ScriptObject* const now = MovieOf(m, screen))
            ShowFilm(m, state, *now, false), Measure(m, state, screen, *now);
        HoldOn(m, state, screen, true);
        return true;
    }

    bool ScreenCommand(ScriptMachine& m, EngineState& state, ScriptObject& screen, const ScriptObject* film, const std::u16string& command, const std::u16string& values)
    {
        if (Is(m, screen, u"SHGame.GuiScreen_Puzzle") && PuzzleCommand(m, state, screen, command, values))
            return true;
        if (MovieOf(m, screen) != film)
            return false;
        // Function 284 of who opened it. The values would come along, parted at the commas; but only things held before the camera hear it, and they do not look at them.
        if (ScriptObject* const hears = m.Use(Field<ScriptObject*>(m, screen, u"ExternalCommandHandler")); hears && m.AskWith(*hears, u"Handle", &screen, command))
            return true;
        if (!Field<bool>(m, screen, u"bUserCanCloseScreen") || Folded(command) != u"cancel")
            return false;
        ScriptObject* const manager = As(m, OuterOf(m, screen), u"OurGameGFx.OurGFxGuiManager");
        if (!manager)
            throw ScriptError("a screen that belongs to nobody");
        CloseScreen(m, state, *manager, &screen, true);
        return true;
    }

    ScriptObject* BagScreen(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const game = GameOf(m, state);
        return game ? m.Use(Field<ScriptObject*>(m, *game, u"Inventory")) : nullptr;
    }

    bool OpenBag(ScriptMachine& m, EngineState& state, ScriptObject& bag)
    {
        ScriptObject* const screens = ScreensOfPlayer(m, state);
        if (!screens)
            return false;
        ScriptObject* const screen = As(m, OpenScreen(m, state, *screens, m.Use(Field<ScriptObject*>(m, bag, u"ScreenTemplate")), nullptr), u"SHGame.GuiScreen_Inventory");
        Field<ScriptObject*>(m, bag, u"Screen") = screen;
        return screen;
    }

    void CloseBag(ScriptMachine& m, EngineState& state, ScriptObject& bag)
    {
        if (!Field<ScriptObject*>(m, bag, u"Screen"))
            return;
        if (ScriptObject* const screens = ScreensOfPlayer(m, state))
            CloseScreen(m, state, *screens, Field<ScriptObject*>(m, bag, u"Screen"), true);
        Field<ScriptObject*>(m, bag, u"Screen") = nullptr;
        TellOnce(m, bag, u"__NotifyClosed__Delegate", bag); // 82AE0728
    }

    void RegisterInterfaceScreens(ScriptMachine& machine, EngineState& state)
    {
        const auto manager = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"OurGameGFx.OurGFxGuiManager.") + name, native); };
        const auto screen = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"OurGameGFx.GuiScreen.") + name, native); };
        const auto client = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"OurGameGFx.GuiClient.") + name, native); };
        const auto ours = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"SHGame.GuiClientSH.") + name, native); };
        manager(u"Tick", [&state](NativeCall& call) { TickScreens(call.machine, state, *call.self, call.Get<float>(0)); });
        manager(u"IsScreenOpened", [](NativeCall& call) { call.Return(ScreenIsOpen(call.machine, *call.self, call.Get<ScriptName>(0))); });
        manager(u"OpenScreen", [&state](NativeCall& call) { call.Return(OpenScreen(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<ScriptObject*>(1))); });
        manager(u"CloseScreen", [&state](NativeCall& call) { CloseScreen(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get(1, false)); });
        manager(u"SetScreenFocus", [](NativeCall& call) { FocusScreen(call.machine, *call.self, call.Get<ScriptObject*>(0), call.Get<bool>(1)); });
        manager(u"Clean", [&state](NativeCall& call) { CloseAllScreens(call.machine, state, *call.self); });
        machine.Register(u"SHGame.SHInventoryUI.Clean", [&state](NativeCall& call) { // 82AE2CA8, 82AE06B8: the player's bag is closed
            CloseBag(call.machine, state, *call.self);
        });
        manager(u"CanUnpauseDelegate", [](NativeCall& call) { call.Return(ScreensLetTheGameGoOn(call.machine, *call.self)); });

        screen(u"IsLoaded", [](NativeCall& call) { call.Return(Field<bool>(call.machine, *call.self, u"bIsLoaded")); });
        screen(u"SetFocus", [&state](NativeCall& call) { // 82A39058
            Field<bool>(call.machine, *call.self, u"bCaptureInput") = call.Get<bool>(0);
            UpdateFocus(call.machine, state, *call.self);
        });
        for (const char16_t* name : { u"OurGameGFx.GuiScreen", u"SHGame.GuiScreen_Frontend", u"SHGame.GuiScreen_Puzzle" })
        {
            machine.Register(std::u16string(name) + u".Activated", [&state](NativeCall& call) { call.Return(Activate(call.machine, state, *call.self)); });
            machine.Register(std::u16string(name) + u".Deactivated", [&state](NativeCall& call) { Deactivate(call.machine, state, *call.self); });
        }
        for (const char16_t* name : { u"OurGameGFx.GuiScreen.UpdateFocus", u"SHGame.GuiScreen_Puzzle.UpdateFocus" })
            machine.Register(name, [&state](NativeCall& call) { UpdateFocus(call.machine, state, *call.self); });
        for (const char16_t* name : { u"OurGameGFx.GuiScreen.VisibilityChanged", u"SHGame.GuiScreenSH.VisibilityChanged" })
            machine.Register(name, [&state](NativeCall& call) { ScreenShows(call.machine, state, *call.self, call.Get<float>(0)); });
        for (const char16_t* name : { u"OurGameGFx.GuiScreen.FSCommand", u"SHGame.GuiScreen_Puzzle.FSCommand" })
            machine.Register(name, [&state](NativeCall& call) { call.Return(ScreenCommand(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<std::u16string>(2), call.Get<std::u16string>(3))); });

        // 82A3AC78, 82A3ADC0: the screen that a client belongs to, and its manager
        const auto its_screen = [](NativeCall& call) { return As(call.machine, OuterOf(call.machine, *call.self), u"OurGameGFx.GuiScreen"); };
        client(u"CloseScreen", [&state, its_screen](NativeCall& call) { // 82A386F8
            if (ScriptObject* const one = its_screen(call))
                ScreenCommand(call.machine, state, *one, MovieOf(call.machine, *one), u"Cancel", {});
        });
        client(u"ForceCloseScreen", [&state, its_screen](NativeCall& call) { // 82A38780
            ScriptObject* const one = its_screen(call);
            if (ScriptObject* const all = one ? As(call.machine, OuterOf(call.machine, *one), u"OurGameGFx.OurGFxGuiManager") : nullptr)
                CloseScreen(call.machine, state, *all, one, true);
        });
        for (const auto& [name, side] : { std::pair{ u"TargetWidth", u"X" }, { u"TargetHeight", u"Y" } })
            client(name, [its_screen, side](NativeCall& call) {
                ScriptObject* const one = its_screen(call);
                call.Return(one ? Inside(call.machine, *one, u"RealSize").Get<int32_t>(side) : 0);
            });
        ours(u"Quit", [&state, its_screen](NativeCall& call) { // 82AB7228
            ScriptObject* const one = its_screen(call);
            ScriptObject* const all = one ? OuterOf(call.machine, *one) : nullptr;
            if (all && As(call.machine, OuterOf(call.machine, *all), u"Engine.GameViewportClient")) // which hands the command "quit" on to the engine
                CloseGame(call.machine, state);
        });
        client(u"Translate", [&state](NativeCall& call) { // 82A38340, 82AB6968
            if (const auto& own = FilmsOf(state).own_words)
                if (const auto said = own(call.Get<std::u16string>(0)))
                    return call.Return(*said);
            const ScriptName word = call.machine.NameFrom(call.Get<std::u16string>(0));
            call.Return(Is(call.machine, *call.self, u"SHGame.GuiClientSH") ? TextOf(call.machine, state, word) : call.machine.World().Names().Text(word));
        });

        machine.Register(u"SHGame.SHMovie.Translate", [&state](NativeCall& call) { // 82ABD860
            call.Return(TextOf(call.machine, state, call.machine.NameFrom(call.Get<std::u16string>(0))));
        });

        // SHGame.GuiClientSH: the clouds behind its screen, by the client's name for them
        const auto cloud = [&state, ours](const char16_t* name, auto act) {
            ours(name, [&state, act](NativeCall& call) {
                if (ScriptObject* const clouds = CloudsOf(call.machine, state))
                    act(call, *clouds, Field<ScriptName>(call.machine, *call.self, u"CloudName"));
            });
        };
        const auto place = [&state, its_screen](NativeCall& call) {
            ScriptObject* const one = its_screen(call);
            if (!one)
                throw ScriptError("a client without a screen");
            const Members size = Inside(call.machine, *one, u"MovieSize");
            return OnScreen(call.machine, state, { call.Get<float>(0), call.Get<float>(1), call.Get<float>(2), call.Get<float>(3) }, float(size.Get<int32_t>(u"X")), float(size.Get<int32_t>(u"Y")));
        };
        cloud(u"CreateCloud", [&state, place](NativeCall& call, ScriptObject& clouds, ScriptName name) { // 82AB6BA8
            const auto [from, to] = place(call);
            AddCloud(call.machine, state, clouds, name, from, to);
        });
        cloud(u"UpdateCloud", [&state, place](NativeCall& call, ScriptObject& clouds, ScriptName name) { // 82AB6CC0
            const auto [from, to] = place(call);
            const float strength = call.Get<float>(4), time = call.Get<float>(5);
            if (!ChangeCloud(call.machine, clouds, name, from, to, strength, time))
                AddCloud(call.machine, state, clouds, name, from, to), ChangeCloud(call.machine, clouds, name, from, to, strength, time);
        });
        cloud(u"SetCloudVisible", [](NativeCall& call, ScriptObject& clouds, ScriptName name) { ShowCloud(call.machine, clouds, name, call.Get<bool>(0)); });
        ours(u"GetPlatform", [](NativeCall& call) { call.Return(std::u16string(u"Xenon")); }); // 82AB6EA0

        RegisterScreenSteps(machine), RegisterSignIn(machine, state);
        machine.Register(u"OurEngine.OurEngineViewportClient.GetPostProcessManager", [](NativeCall& call) { call.Return(Field<ScriptObject*>(call.machine, *call.self, u"PostProcessManager")); }); // 82A07CE0
        machine.Register(u"OurGameGFx.OurGFxGameViewportClient.GetGuiManager", [](NativeCall& call) { call.Return(Field<ScriptObject*>(call.machine, *call.self, u"GuiManager")); }); // 82B3C0E0
        machine.Register(u"OurGameGFx.OurGFxPlayerController.GetGuiManager", [](NativeCall& call) { call.Return(ScreensOf(call.machine, *call.self)); });
        machine.Register(u"OurGameGFx.OurGFxPlayerController.OpenGuiScreen", [&state](NativeCall& call) { // 82A381E8
            ScriptObject* const all = ScreensOf(call.machine, *call.self);
            call.Return(all ? OpenScreen(call.machine, state, *all, call.Get<ScriptObject*>(0), call.Get<ScriptObject*>(1)) : nullptr);
        });
        machine.Register(u"OurGameGFx.OurGFxPlayerController.CloseGuiScreen", [&state](NativeCall& call) { // 82A38250
            ScriptObject *const all = ScreensOf(call.machine, *call.self), *const kind = call.Get<ScriptObject*>(0);
            if (all)
                CloseScreen(call.machine, state, *all, kind ? kind : Field<ScriptObject*>(call.machine, *call.self, u"InGameMenuScreen"), false);
        });
    }
}
