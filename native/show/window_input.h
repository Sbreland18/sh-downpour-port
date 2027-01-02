#pragma once
// What the players hold: the keyboard and the mouse, and the gamepads. The keyboard and the first gamepad are both the first player's.

#include "bindings.h"
#include "port_config.h"
#include "window_keys.h"

#include <SDL3/SDL.h>

#include <array>
#include <string>
#include <utility>
#include <vector>

// What keys, and how far the mouse moved each second, are for the first player. `keys` by scan codes, `buttons` of the mouse as SDL counts them
Native::Gamepad PadOfKeys(const Bindings& bindings, const bool* keys, int key_count, SDL_MouseButtonFlags buttons, float mouse_x, float mouse_y, bool menu = false); // `menu`: one is open, where what is bound to MenuBack goes back and does nothing else
// With RunMode or AimMode at toggle, one press of running (RB) or aiming (LT) starts it and the next one ends it; standing still ends running, too. The playable port's rule
class PressesThatStay
{
public:
    void Go(const Bindings& bindings, Native::Gamepad& pad, bool plays, float seconds); // `plays`: no menu is open

private:
    bool m_run = false, m_aim = false, m_run_held = false, m_aim_held = false;
    float m_stands = 0; // for so long
};
Native::Gamepad Together(const Native::Gamepad& a, const Native::Gamepad& b); // all buttons of both, and of each stick what is farther out

class WindowInput : public Port::SettingsOwner // of bindings.ini
{
public:
    explicit WindowInput(std::string file); // bindings.ini, made if there is none
    ~WindowInput() override;
    WindowInput(const WindowInput&) = delete;
    WindowInput& operator=(const WindowInput&) = delete;

    void Hear(const SDL_Event& event);
    // `seconds` since the last time. Nothing is held while the window is not in front
    std::array<Native::Gamepad, Native::Gamepads::kCount> Held(SDL_Window* window, float seconds);
    // The keyboard and the buttons of the mouse that are held. Escape opens the pause menu and closes menus: what is held while one opens or closes counts only once
    // it was let go
    Native::Gamepad OfKeys(const bool* keys, int key_count, SDL_MouseButtonFlags buttons);
    void InMenu(bool menu) { m_changed |= menu != m_menu, m_menu = menu; } // where the mouse points at things, if the player wants that (PointsInMenus), instead of looking around
    std::array<float, 2> Turned() { return std::exchange(m_turned, {}); } // degrees to the right and up by the mouse, where it doesn't stand for a stick (MouseAim = direct), since the last time
    void Shake(const std::array<Native::Gamepads::Shaking, Native::Gamepads::kCount>& how, double now); // the gamepads
    bool PointsInMenus() const { return m_bindings.menu_mouse; }

    std::string GetSetting(const char* name) const override;
    bool SetSetting(const char* name, const std::string& value) override; // also in the file

private:
    std::string m_file;
    Bindings m_bindings;
    std::vector<SDL_Gamepad*> m_pads;
    bool m_menu = false, m_changed = false; // since OfKeys
    std::vector<Binding> m_still; // held since then
    std::array<float, 2> m_turned{};
    PressesThatStay m_stay;
    std::array<Native::Gamepads::Shaking, Native::Gamepads::kCount> m_shakes{};
    std::array<double, Native::Gamepads::kCount> m_shaken{}; // when they were told
    float m_moved_x = 0, m_moved_y = 0; // since then
    float m_speed_x = 0, m_speed_y = 0;
};
