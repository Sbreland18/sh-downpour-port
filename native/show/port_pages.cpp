#include "port_pages.h"

#include "achievement_list.h"
#include "bindings.h"
#include "menu_pointer.h"
#include "pc_settings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string_view>

namespace Native::Show
{
    namespace
    {
        namespace List = Port::AchievementList;
        namespace Settings = Port::PcSettings;
        using Settings::Nav;

        bool g_list = false;

        enum class Way { None, Up, Down, Left, Right };
        struct Held // what the gamepads hold
        {
            std::map<SDL_JoystickID, std::array<Way, 2>> by; // with the cross, and with the left stick
            Way way = Way::None;
            double again = 0; // when it counts once more
        } g_held;

        void TurnSettings() { Settings::IsOpen() ? Settings::Close() : Settings::Open(); }

        void Go(Way way)
        {
            if (Settings::IsOpen())
                Settings::Navigate(way == Way::Up ? Nav::Up : way == Way::Down ? Nav::Down : way == Way::Left ? Nav::Left : Nav::Right);
            else if (way == Way::Up || way == Way::Down)
                List::Move(way == Way::Up ? -1 : 1);
        }

        bool Both(const SDL_Event& event, SDL_GamepadButton a, SDL_GamepadButton b) // now both are down
        {
            const auto button = SDL_GamepadButton(event.gbutton.button);
            return event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && (button == a || button == b) && SDL_GetGamepadButton(SDL_GetGamepadFromID(event.gbutton.which), button == a ? b : a);
        }

        void Holds(const SDL_Event& event)
        {
            if (event.type == SDL_EVENT_GAMEPAD_REMOVED)
                g_held.by.erase(event.gdevice.which);
            else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP)
            {
                const auto button = SDL_GamepadButton(event.gbutton.button);
                const Way way = button == SDL_GAMEPAD_BUTTON_DPAD_UP ? Way::Up : button == SDL_GAMEPAD_BUTTON_DPAD_DOWN ? Way::Down : button == SDL_GAMEPAD_BUTTON_DPAD_LEFT ? Way::Left
                    : button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT ? Way::Right : Way::None;
                if (way == Way::None)
                    return;
                Way& held = g_held.by[event.gbutton.which][0];
                if (event.gbutton.down)
                    held = way;
                else if (held == way)
                    held = Way::None;
            }
            else if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX || event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY))
            {
                constexpr int kFar = 16000;
                const bool sideways = event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX;
                const Way less = sideways ? Way::Left : Way::Up, more = sideways ? Way::Right : Way::Down;
                Way& held = g_held.by[event.gaxis.which][1];
                if (std::abs(int(event.gaxis.value)) > kFar)
                    held = event.gaxis.value < 0 ? less : more;
                else if (held == less || held == more)
                    held = Way::None;
            }
        }

        bool ListHears(const SDL_Event& event)
        {
            constexpr int kPage = 6, kAll = 1'000'000;
            switch (event.type)
            {
            case SDL_EVENT_KEY_DOWN:
                switch (event.key.scancode)
                {
                case SDL_SCANCODE_UP: List::Move(-1); return true;
                case SDL_SCANCODE_DOWN: List::Move(1); return true;
                case SDL_SCANCODE_PAGEUP: List::Move(-kPage); return true;
                case SDL_SCANCODE_PAGEDOWN: List::Move(kPage); return true;
                case SDL_SCANCODE_HOME: List::Move(-kAll); return true;
                case SDL_SCANCODE_END: List::Move(kAll); return true;
                case SDL_SCANCODE_ESCAPE: return event.key.repeat || (List::RequestToggle(), true);
                default: return false;
                }
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                switch (event.gbutton.button)
                {
                case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: List::Move(-kPage); return true;
                case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: List::Move(kPage); return true;
                case SDL_GAMEPAD_BUTTON_EAST: List::RequestToggle(); return true;
                default: return false;
                }
            case SDL_EVENT_MOUSE_WHEEL: List::Move(event.wheel.y > 0 ? -1 : event.wheel.y < 0 ? 1 : 0); return true;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (event.button.button == SDL_BUTTON_RIGHT || event.button.button == SDL_BUTTON_X1)
                    List::RequestToggle();
                return true;
            default: return false;
            }
        }

        // While a control waits for its new key or button
        bool KeyIsChosen(const SDL_Event& event)
        {
            const auto take = [](bool mouse, uint32_t code) { Settings::Capture(mouse, code, InputName({ Control::A, mouse, code })); };
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
                event.key.scancode == SDL_SCANCODE_ESCAPE ? Settings::Navigate(Nav::Back) : take(false, uint32_t(event.key.scancode));
            else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
                take(true, event.button.button);
            else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && event.gbutton.button == SDL_GAMEPAD_BUTTON_EAST)
                Settings::Navigate(Nav::Back);
            return event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        }

        bool SettingsHear(const SDL_Event& event)
        {
            const auto go = [](Nav nav) { return Settings::Navigate(nav), true; };
            switch (event.type)
            {
            case SDL_EVENT_KEY_DOWN:
                switch (event.key.scancode)
                {
                case SDL_SCANCODE_UP: return go(Nav::Up);
                case SDL_SCANCODE_DOWN: return go(Nav::Down);
                case SDL_SCANCODE_LEFT: return go(Nav::Left);
                case SDL_SCANCODE_RIGHT: return go(Nav::Right);
                default: break;
                }
                if (event.key.repeat)
                    return true;
                switch (event.key.scancode)
                {
                case SDL_SCANCODE_RETURN: return !(event.key.mod & SDL_KMOD_ALT) && go(Nav::Accept); // with Alt: the whole screen
                case SDL_SCANCODE_KP_ENTER:
                case SDL_SCANCODE_SPACE: return go(Nav::Accept);
                case SDL_SCANCODE_BACKSPACE:
                case SDL_SCANCODE_DELETE: return go(Nav::Clear);
                case SDL_SCANCODE_PAGEUP:
                case SDL_SCANCODE_Q: return go(Nav::PrevPage);
                case SDL_SCANCODE_PAGEDOWN:
                case SDL_SCANCODE_E:
                case SDL_SCANCODE_TAB: return go(Nav::NextPage);
                case SDL_SCANCODE_ESCAPE: TurnSettings(); return true;
                default: return false;
                }
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                switch (event.gbutton.button)
                {
                case SDL_GAMEPAD_BUTTON_SOUTH: return go(Nav::Accept);
                case SDL_GAMEPAD_BUTTON_WEST: return go(Nav::Clear);
                case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return go(Nav::PrevPage);
                case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return go(Nav::NextPage);
                case SDL_GAMEPAD_BUTTON_EAST: TurnSettings(); return true;
                default: return false;
                }
            case SDL_EVENT_MOUSE_WHEEL: return event.wheel.y == 0 || go(event.wheel.y > 0 ? Nav::Up : Nav::Down);
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (event.button.button == SDL_BUTTON_RIGHT || event.button.button == SDL_BUTTON_X1)
                    TurnSettings();
                return true;
            default: return false;
            }
        }

        // Where the cursor is, which lies over the window
        void PointAt(SDL_Window* window, float x, float y, bool click)
        {
            using Kind = Port::MenuPointer::Kind;
            int width = 0, height = 0;
            SDL_GetWindowSize(window, &width, &height);
            Port::MenuPointer::Hit hit;
            if (width <= 0 || height <= 0 || !Port::MenuPointer::Find(x / float(width), y / float(height), hit))
                return;
            if (List::IsOpen() && hit.kind == Kind::ListRow)
                List::SetSelected(hit.index);
            if (!Settings::IsOpen() || hit.kind == Kind::ListRow)
                return;
            if (hit.kind == Kind::Page)
            {
                if (click)
                    Settings::ShowPage(hit.index);
                return;
            }
            Settings::Point(hit.index, hit.kind == Kind::Slot ? hit.slot : -1);
            if (click)
                Settings::Navigate(hit.kind == Kind::Decrease ? Nav::Left : hit.kind == Kind::Increase ? Nav::Right : Nav::Accept);
        }
    }

    void OfferPages(bool list)
    {
        g_list = list;
        Settings::SetCapsReason([](const char* setting) { return WhyNot(setting); });
    }

    bool PageIsOpen() { return List::IsOpen() || Settings::IsOpen(); }

    bool PageHears(SDL_Window* window, const SDL_Event& event)
    {
        Holds(event);
        if (Settings::IsOpen() && Settings::Capturing())
            return KeyIsChosen(event);
        if (g_list && !Settings::IsOpen())
        {
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_F4 && !(event.key.mod & SDL_KMOD_ALT))
                return event.key.repeat || (List::RequestToggle(), true);
            if (Both(event, SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_LEFT_STICK))
                return List::RequestToggle(), true;
        }
        if (!List::IsOpen())
        {
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_F10)
                return event.key.repeat || (TurnSettings(), true);
            if (Both(event, SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START))
                return TurnSettings(), true;
        }
        if (!PageIsOpen())
            return false;
        if (event.type == SDL_EVENT_MOUSE_MOTION)
            return PointAt(window, event.motion.x, event.motion.y, false), true;
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)
            return PointAt(window, event.button.x, event.button.y, true), true;
        return List::IsOpen() ? ListHears(event) : SettingsHear(event);
    }

    void PageGoesOn(double now)
    {
        if (Settings::TakeOpenRequest())
            Settings::Open();
        constexpr double kFirst = 0.35, kNext = 0.12;
        Way way = Way::None;
        for (const auto& [pad, ways] : g_held.by)
            for (const Way one : ways)
                if (one != Way::None)
                    way = one;
        if (!PageIsOpen() || (Settings::IsOpen() && Settings::Capturing()))
            way = Way::None;
        if (way != g_held.way)
        {
            if (g_held.way = way, g_held.again = now + kFirst; way != Way::None)
                Go(way);
        }
        else if (way != Way::None && now >= g_held.again)
            g_held.again = now + kNext, Go(way);
    }

    std::string WhyNot(const std::string& setting)
    {
        static constexpr std::string_view kCan[] = { "AspectRatio", "Borderless", "VSync", "UnlockFrameRate", "FrameRateLimit", "PauseOnFocusLoss", "BackgroundFrameRate", "PerformanceOverlay", "Backend",
            "DepthOfField", "Bloom", "LightShafts", "LensFlares", "Volume", "DynamicRange", "MuteOnFocusLoss", "MouseAim", "MouseCamera", "MouseSensitivity", "InvertY", "MenuMouse", "RunMode", "AimMode", "AchievementPopups", "AchievementPosition",
            "AchievementSound", "SubtitleSize", "PcSettingsInOptions", "AchievementsInPauseMenu" };
        if (std::ranges::find(kCan, setting) != std::end(kCan))
            return {};
        for (size_t i = 0; i < size_t(Control::Count); i++)
            if (setting == ControlName(Control(i)))
                return {};
        return "Not in the rewritten game yet.";
    }
}
