#include "interface_screens.h"

#include "interface_films.h"
#include "screen_clouds.h"
#include "sequences.h"
#include "static_cameras.h"

#include <string>

// Steps of level scripts that open screens of the interface: any screen, the main menu, and windows in which the player chooses what to say.
namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr const char16_t* kMenuScreen = u"SHGame.GuiScreen_Frontend";

        ScriptObject* ManagerOf(ScriptMachine& m, ScriptObject* window)
        {
            ScriptObject* const ours = As(m, window, u"OurGameGFx.OurGFxGameViewportClient");
            return ours ? Field<ScriptObject*>(m, *ours, u"GuiManager") : nullptr; // its function 352
        }

        ScriptObject* TheScreens(ScriptMachine& m, const EngineState& state) { return state.engine ? ManagerOf(m, Field<ScriptObject*>(m, *state.engine, u"GameViewport")) : nullptr; }

        // 82A35C18: the manager of a player's screens, by them, their body, their input or their window
        ScriptObject* ScreensAbout(ScriptMachine& m, ScriptObject* about)
        {
            if (!about)
                return nullptr;
            const auto is = [&](const char16_t* cls) { return Is(m, *about, cls); };
            ScriptObject* const who = is(u"Engine.Pawn") ? Field<ScriptObject*>(m, *about, u"Controller") : is(u"Engine.LocalPlayer") ? Field<ScriptObject*>(m, *about, u"Actor") : is(u"Engine.PlayerInput") ? Field<ScriptObject*>(m, *about, u"Outer") : about; // 82A12CF0
            ScriptObject* const player = As(m, who, u"Engine.PlayerController");
            ScriptObject* const local = As(m, player ? Field<ScriptObject*>(m, *player, u"Player") : about, u"Engine.LocalPlayer");
            return ManagerOf(m, local ? Field<ScriptObject*>(m, *local, u"ViewportClient") : about);
        }

        bool Pressed(ScriptMachine& m, ScriptObject& op, int32_t input) { return Links(m, op, u"InputLinks").count > input && HasImpulse(m, op, input); }
        ScriptObject* FirstTarget(ScriptMachine& m, ScriptObject& op)
        {
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            return targets.count > 0 ? At(targets, 0) : nullptr;
        }

        // ---- The main menu ----
        void OpenMenu(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AC52B0
        {
            // The original goes through the step's groups of links first (82BFA390), where this class does nothing (function 444: 82A0BD40).
            ScriptObject *const kind = Field<ScriptObject*>(m, op, u"Frontend"), *const screens = TheScreens(m, state);
            if (!kind || !screens)
                return;
            if (Pressed(m, op, 0))
            {
                ScriptObject* const opened = OpenScreen(m, state, *screens, kind, nullptr);
                ScriptObject* const menu = Field<ScriptObject*>(m, op, u"Screen") = As(m, opened, kMenuScreen);
                if (!menu)
                    return CloseScreen(m, state, *screens, opened, false);
                Field<ScriptDelegate>(m, *menu, u"__NotifyClose__Delegate") = { &op, m.NameFrom(u"NotifyClose") };
                Field<ScriptDelegate>(m, *menu, u"__NotifyFireEvent__Delegate") = { &op, m.NameFrom(u"NotifyFireEvent") };
            }
            Field<bool>(m, op, u"bLatentExecution") = true;
            FireNamedOf(m, op, u"", u"Visible");
        }

        bool MenuEnds(ScriptMachine& m, ScriptObject& op) // 82AC5568
        {
            bool& goes_on = Field<bool>(m, op, u"bLatentExecution");
            if (HasImpulseIn(m, op, u"", u"Hide"))
                goes_on = false;
            return !goes_on;
        }

        void CloseMenu(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AC5458
        {
            FireNamedOf(m, op, u"", u"Hidden");
            ScriptObject*& menu = Field<ScriptObject*>(m, op, u"Screen");
            if (ScriptObject* const screen = m.Use(menu))
                Field<ScriptDelegate>(m, *screen, u"__NotifyFireEvent__Delegate") = Field<ScriptDelegate>(m, *screen, u"__NotifyClose__Delegate") = {};
            if (ScriptObject* const screens = TheScreens(m, state))
                CloseScreen(m, state, *screens, menu, true), menu = nullptr;
            Field<ScriptName>(m, op, u"CurrentEvent") = {};
            FireAll(m, op);
        }

        // 82AC5AA0: the menu goes from one of its pages to another
        void MenuGoesTo(ScriptMachine& m, ScriptObject& op, ScriptName page)
        {
            ScriptName& now = Field<ScriptName>(m, op, u"CurrentEvent");
            if (now == page)
                return;
            const auto text = [&](ScriptName name) { return m.World().Names().Text(name); };
            if (now != ScriptName{})
                FireNamedOf(m, op, u"Events", text(now) + u" Out");
            now = page;
            if (page != ScriptName{})
                FireNamedOf(m, op, u"Events", text(page) + u" In");
        }

        // ---- What to say ----
        constexpr int32_t kFailed = 5;

        void OpenChoice(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AE4888
        {
            CallTargets(m, state, op);
            if (!Pressed(m, op, 0))
                return FireIf(m, op, kFailed);
            ScriptObject* const player = As(m, FirstTarget(m, op), u"OurGameGFx.OurGFxPlayerController");
            if (!player)
                return FireIf(m, op, kFailed);
            ScriptObject* const screens = ScreensOf(m, *player);
            if (screens) // 82A38250
                CloseScreen(m, state, *screens, Field<ScriptObject*>(m, *player, u"InGameMenuScreen"), false);
            ScriptObject* const opened = screens ? OpenScreen(m, state, *screens, Field<ScriptObject*>(m, op, u"ScreenTemplate"), nullptr) : nullptr; // 82A381E8
            ScriptObject* const screen = Field<ScriptObject*>(m, op, u"Screen") = As(m, opened, u"SHGame.GuiScreen_InteractiveDialogue");
            if (!screen)
                return FireIf(m, op, kFailed);
            const ScriptArray& actions = Field<ScriptArray>(m, *screen, u"Actions");
            bool any = false;
            int32_t i = 0;
            for (const char16_t* const which : { u"SelectionA", u"SelectionB", u"SelectionC", u"SelectionD" })
                if (i < actions.count)
                {
                    const ScriptName said = InList(m, *screen, u"Actions", actions, i++).Get<ScriptName>(u"TextID") = Field<ScriptName>(m, op, which);
                    any |= said != ScriptName{};
                }
            if (!any)
                return FireIf(m, op, kFailed);
            ScriptObject* const movie = m.Use(Field<ScriptObject*>(m, *screen, u"Movie"));
            SetFilmPriority(m, state, movie ? *movie : throw ScriptError("a choice of what to say without a film"), 40);
            Field<float>(m, op, u"ElapsedTime") = 0.0f;
            FireIf(m, op, 0);
            Field<bool>(m, op, u"bLatentExecution") = true;
        }

        bool ChoiceIsMade(ScriptMachine& m, ScriptObject& op, float seconds) // 82AE4B38
        {
            ScriptObject* const screen = m.Use(Field<ScriptObject*>(m, op, u"Screen"));
            if (!screen)
                return true;
            if (!Field<bool>(m, *screen, u"bIsLoaded"))
                return false;
            Field<float>(m, op, u"ElapsedTime") += seconds;
            const int32_t choice = Field<int32_t>(m, *screen, u"Decision");
            if (choice < 0)
                return false;
            FireIf(m, op, choice + 1);
            return true;
        }

        void CloseChoice(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AE4AB8
        {
            FireAll(m, op);
            ScriptObject* const player = As(m, FirstTarget(m, op), u"OurGameGFx.OurGFxPlayerController");
            if (!player)
                return;
            ScriptObject*& screen = Field<ScriptObject*>(m, op, u"Screen");
            if (ScriptObject* const screens = ScreensOf(m, *player))
                CloseScreen(m, state, *screens, screen ? screen : Field<ScriptObject*>(m, *player, u"InGameMenuScreen"), false);
            screen = nullptr, Field<bool>(m, op, u"bLatentExecution") = false;
        }
    }

    bool ActivateScreenStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82A3A3F8: // GuiScreen
            if (ScriptObject* const screen = Field<ScriptObject*>(m, op, u"Screen"))
                if (ScriptObject* const screens = ScreensAbout(m, FirstTarget(m, op)))
                {
                    if (Pressed(m, op, 0))
                        OpenScreen(m, state, *screens, screen, nullptr);
                    else if (Pressed(m, op, 1))
                        CloseScreen(m, state, *screens, screen, false);
                    CallTargets(m, state, op);
                }
            return true;
        case 0x82A3A4B8: // IsGuiScreenOpen
        {
            ScriptObject *const screen = Field<ScriptObject*>(m, op, u"Screen"), *const screens = screen ? TheScreens(m, state) : nullptr;
            FireIf(m, op, screens && ScreenIsOpen(m, *screens, m.NameFrom(m.NameOf(screen))) ? 0 : 1);
            return true;
        }
        case 0x82AEDDD0: // GuiCloud
        {
            CallTargets(m, state, op);
            ScriptObject* const player = As(m, FirstTarget(m, op), u"SHGame.SHPlayerController");
            // The first input is to show a cloud, but the original looks for the window with the step in place of a player (82A52F28), finds none and shows nothing.
            if (!player || Pressed(m, op, 0) || !Pressed(m, op, 1))
                return true;
            ScriptObject* const clouds = m.Use(Field<ScriptObject*>(m, *player, u"OnScreenTextManager"));
            ReleaseCloud(m, state, clouds ? *clouds : throw ScriptError("a player without clouds"), Field<ScriptName>(m, op, u"Identifier"));
            return true;
        }
        case 0x82AC52B0: OpenMenu(m, state, op); return true;   // Frontend
        case 0x82AE4888: OpenChoice(m, state, op); return true; // InteractiveDialogue
        default: return false;
        }
    }

    std::optional<bool> UpdateScreenStep(ScriptMachine& m, ScriptObject& op, uint32_t function, float seconds)
    {
        switch (function)
        {
        case 0x82AC5568: return MenuEnds(m, op);
        case 0x82AE4B38: return ChoiceIsMade(m, op, seconds);
        default: return std::nullopt;
        }
    }

    bool DeactivateScreenStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82AC5458: CloseMenu(m, state, op); return true;
        case 0x82AE4AB8: CloseChoice(m, state, op); return true;
        default: return false;
        }
    }

    void RegisterScreenSteps(ScriptMachine& machine)
    {
        machine.Register(u"SHGame.SeqAct_Frontend.NotifyClose", [](NativeCall& call) { Field<bool>(call.machine, *call.self, u"bLatentExecution") = false; }); // 82AC5A90
        machine.Register(u"SHGame.SeqAct_Frontend.NotifyFireEvent", [](NativeCall& call) { MenuGoesTo(call.machine, *call.self, call.Get<ScriptName>(0)); });
    }
}
