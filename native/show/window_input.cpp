#include "window_input.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
    constexpr float kFullStick = 1500; // what the mouse has to move in a second for a stick that is all the way out

    int16_t Stick(float amount) { return int16_t(std::lround(std::clamp(amount, -1.0f, 1.0f) * 32767)); }
    int16_t Farther(int16_t a, int16_t b) { return std::abs(int(a)) >= std::abs(int(b)) ? a : b; }

    constexpr std::pair<Control, uint16_t> kButtons[] = { { Control::A, Native::Gamepad::A }, { Control::B, Native::Gamepad::B }, { Control::X, Native::Gamepad::X }, { Control::Y, Native::Gamepad::Y },
        { Control::LeftShoulder, Native::Gamepad::LeftShoulder }, { Control::RightShoulder, Native::Gamepad::RightShoulder }, { Control::LeftThumb, Native::Gamepad::LeftStick },
        { Control::RightThumb, Native::Gamepad::RightStick }, { Control::Start, Native::Gamepad::Start }, { Control::Back, Native::Gamepad::Back }, { Control::DpadUp, Native::Gamepad::Up },
        { Control::DpadDown, Native::Gamepad::Down }, { Control::DpadLeft, Native::Gamepad::Left }, { Control::DpadRight, Native::Gamepad::Right } };

    Native::Gamepad PadOf(SDL_Gamepad* from)
    {
        using G = Native::Gamepad;
        constexpr std::pair<SDL_GamepadButton, uint16_t> kOf[] = { { SDL_GAMEPAD_BUTTON_SOUTH, G::A }, { SDL_GAMEPAD_BUTTON_EAST, G::B }, { SDL_GAMEPAD_BUTTON_WEST, G::X }, { SDL_GAMEPAD_BUTTON_NORTH, G::Y },
            { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, G::LeftShoulder }, { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, G::RightShoulder }, { SDL_GAMEPAD_BUTTON_LEFT_STICK, G::LeftStick },
            { SDL_GAMEPAD_BUTTON_RIGHT_STICK, G::RightStick }, { SDL_GAMEPAD_BUTTON_START, G::Start }, { SDL_GAMEPAD_BUTTON_BACK, G::Back }, { SDL_GAMEPAD_BUTTON_DPAD_UP, G::Up },
            { SDL_GAMEPAD_BUTTON_DPAD_DOWN, G::Down }, { SDL_GAMEPAD_BUTTON_DPAD_LEFT, G::Left }, { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, G::Right } };
        G pad;
        pad.there = true;
        for (const auto& [button, ours] : kOf)
            if (SDL_GetGamepadButton(from, button))
                pad.buttons |= ours;
        const auto trigger = [&](SDL_GamepadAxis axis) { return uint8_t(std::max<int>(SDL_GetGamepadAxis(from, axis), 0) >> 7); };
        const auto up = [&](SDL_GamepadAxis axis) { return int16_t(-std::max<int>(SDL_GetGamepadAxis(from, axis), -32767)); }; // SDL counts downwards
        pad.triggers = { trigger(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), trigger(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) };
        pad.left = { SDL_GetGamepadAxis(from, SDL_GAMEPAD_AXIS_LEFTX), up(SDL_GAMEPAD_AXIS_LEFTY) };
        pad.right = { SDL_GetGamepadAxis(from, SDL_GAMEPAD_AXIS_RIGHTX), up(SDL_GAMEPAD_AXIS_RIGHTY) };
        return pad;
    }
}

Native::Gamepad PadOfKeys(const Bindings& bindings, const bool* keys, int key_count, SDL_MouseButtonFlags buttons, float mouse_x, float mouse_y)
{
    const auto held = [&](Control control) {
        return std::ranges::any_of(bindings.list, [&](const Binding& b) {
            return b.control == control && (b.mouse ? (buttons & SDL_BUTTON_MASK(b.code)) != 0 : b.code < uint32_t(key_count) && keys[b.code]);
        });
    };
    const auto both = [&](Control less, Control more) { return float(held(more)) - float(held(less)); };
    Native::Gamepad pad;
    pad.there = true;
    for (const auto& [control, button] : kButtons)
        if (held(control))
            pad.buttons |= button;
    pad.triggers = { uint8_t(held(Control::LeftTrigger) ? 255 : 0), uint8_t(held(Control::RightTrigger) ? 255 : 0) };
    float x = both(Control::MoveLeft, Control::MoveRight), y = both(Control::MoveBack, Control::MoveForward);
    if (x != 0 && y != 0) // no farther out than a stick goes
        x *= 0.7071068f, y *= 0.7071068f;
    const float part = held(Control::Walk) ? 0.5f : 1.0f;
    pad.left = { Stick(x * part), Stick(y * part) };
    const float full = bindings.mouse_camera ? kFullStick / std::max(bindings.mouse_sensitivity, 0.01f) : 0;
    const float side = full > 0 ? mouse_x / full : 0, up = full > 0 ? (bindings.invert_y ? mouse_y : -mouse_y) / full : 0;
    pad.right = { Stick(both(Control::LookLeft, Control::LookRight) + side), Stick(both(Control::LookDown, Control::LookUp) + up) };
    return pad;
}

Native::Gamepad Together(const Native::Gamepad& a, const Native::Gamepad& b)
{
    Native::Gamepad both = a;
    both.there |= b.there, both.buttons |= b.buttons;
    for (size_t i = 0; i < 2; i++)
        both.triggers[i] = std::max(a.triggers[i], b.triggers[i]), both.left[i] = Farther(a.left[i], b.left[i]), both.right[i] = Farther(a.right[i], b.right[i]);
    return both;
}

WindowInput::WindowInput(Bindings bindings) : m_bindings(std::move(bindings))
{
    SDL_InitSubSystem(SDL_INIT_GAMEPAD); // the keyboard is enough without it
}

WindowInput::~WindowInput()
{
    for (SDL_Gamepad* const pad : m_pads)
        SDL_CloseGamepad(pad);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

void WindowInput::Hear(const SDL_Event& event)
{
    if (event.type == SDL_EVENT_MOUSE_MOTION)
        m_moved_x += event.motion.xrel, m_moved_y += event.motion.yrel;
    else if (event.type == SDL_EVENT_GAMEPAD_ADDED)
    {
        if (SDL_Gamepad* const pad = SDL_OpenGamepad(event.gdevice.which))
            m_pads.push_back(pad);
    }
    else if (event.type == SDL_EVENT_GAMEPAD_REMOVED)
    {
        SDL_Gamepad* const gone = SDL_GetGamepadFromID(event.gdevice.which);
        if (gone && std::erase(m_pads, gone))
            SDL_CloseGamepad(gone);
    }
}

std::array<Native::Gamepad, Native::Gamepads::kCount> WindowInput::Held(SDL_Window* window, float seconds)
{
    std::array<Native::Gamepad, Native::Gamepads::kCount> held{};
    held[0].there = true;
    const float x = std::exchange(m_moved_x, 0.0f), y = std::exchange(m_moved_y, 0.0f);
    if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS))
    {
        m_speed_x = m_speed_y = 0;
        return held;
    }
    if (seconds > 0) // evened out over a few hundredths of a second, as the mouse tells its moves in jumps
    {
        const float part = 1 - std::exp(-seconds / 0.02f);
        m_speed_x += (x / seconds - m_speed_x) * part, m_speed_y += (y / seconds - m_speed_y) * part;
    }
    for (size_t i = 0; i < std::min(m_pads.size(), held.size()); i++)
        held[i] = PadOf(m_pads[i]);
    int count = 0;
    const bool* const keys = SDL_GetKeyboardState(&count);
    held[0] = Together(held[0], PadOfKeys(m_bindings, keys, count, SDL_GetMouseState(nullptr, nullptr), m_speed_x, m_speed_y));
    return held;
}
