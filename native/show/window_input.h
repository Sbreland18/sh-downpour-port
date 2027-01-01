#pragma once
// What the players hold: the keyboard and the mouse, and the gamepads. The keyboard and the first gamepad are both the first player's.

#include "bindings.h"
#include "window_keys.h"

#include <SDL3/SDL.h>

#include <array>
#include <vector>

// What keys, and how far the mouse moved each second, are for the first player. `keys` by scan codes, `buttons` of the mouse as SDL counts them
Native::Gamepad PadOfKeys(const Bindings& bindings, const bool* keys, int key_count, SDL_MouseButtonFlags buttons, float mouse_x, float mouse_y);
Native::Gamepad Together(const Native::Gamepad& a, const Native::Gamepad& b); // all buttons of both, and of each stick what is farther out

class WindowInput
{
public:
    explicit WindowInput(Bindings bindings);
    ~WindowInput();
    WindowInput(const WindowInput&) = delete;
    WindowInput& operator=(const WindowInput&) = delete;

    void Hear(const SDL_Event& event);
    // `seconds` since the last time. Nothing is held while the window is not in front
    std::array<Native::Gamepad, Native::Gamepads::kCount> Held(SDL_Window* window, float seconds);

private:
    Bindings m_bindings;
    std::vector<SDL_Gamepad*> m_pads;
    float m_moved_x = 0, m_moved_y = 0; // since then
    float m_speed_x = 0, m_speed_y = 0;
};
