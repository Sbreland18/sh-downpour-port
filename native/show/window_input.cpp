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

Native::Gamepad PadOfKeys(const Bindings& bindings, const bool* keys, int key_count, SDL_MouseButtonFlags buttons, float mouse_x, float mouse_y, bool menu)
{
    const auto goes_back = [&](const Binding& b) { return std::ranges::any_of(bindings.list, [&](const Binding& c) { return c.control == Control::MenuBack && c.mouse == b.mouse && c.code == b.code; }); };
    const bool alt = key_count > SDL_SCANCODE_RALT && (keys[SDL_SCANCODE_LALT] || keys[SDL_SCANCODE_RALT]); // with Enter it is for the window
    const auto held = [&](Control control) {
        return std::ranges::any_of(bindings.list, [&](const Binding& b) {
            if (!b.mouse && alt && (b.code == SDL_SCANCODE_RETURN || b.code == SDL_SCANCODE_KP_ENTER))
                return false;
            if (menu ? control != Control::MenuBack && goes_back(b) : control == Control::MenuBack)
                return false;
            return b.control == control && (b.mouse ? (buttons & SDL_BUTTON_MASK(b.code)) != 0 : b.code < uint32_t(key_count) && keys[b.code]);
        });
    };
    const auto both = [&](Control less, Control more) { return float(held(more)) - float(held(less)); };
    Native::Gamepad pad;
    pad.there = true;
    for (const auto& [control, button] : kButtons)
        if (held(control))
            pad.buttons |= button;
    if (held(Control::MenuBack))
        pad.buttons |= Native::Gamepad::B;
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

void PressesThatStay::Go(const Bindings& bindings, Native::Gamepad& pad, bool plays, float seconds)
{
    using Native::Gamepad;
    constexpr int kMoves = 8000, kPulled = 30; // of a stick and a trigger
    constexpr float kStands = 0.3f;
    const bool run = pad.buttons & Gamepad::RightShoulder, aim = pad.triggers[0] > kPulled;
    const bool run_now = run && !std::exchange(m_run_held, run), aim_now = aim && !std::exchange(m_aim_held, aim);
    m_run_held = run, m_aim_held = aim;
    m_stands = std::abs(int(pad.left[0])) > kMoves || std::abs(int(pad.left[1])) > kMoves ? 0 : m_stands + seconds;
    m_run = plays && bindings.run_toggle && m_stands <= kStands && m_run != run_now;
    m_aim = plays && bindings.aim_toggle && m_aim != aim_now;
    if (plays && bindings.run_toggle)
        pad.buttons = uint16_t(m_run ? pad.buttons | Gamepad::RightShoulder : pad.buttons & ~Gamepad::RightShoulder);
    if (plays && bindings.aim_toggle)
        pad.triggers[0] = m_aim ? 255 : 0;
}

WindowInput::WindowInput(std::string file) : m_file(std::move(file)), m_bindings(LoadBindings(m_file))
{
    SDL_InitSubSystem(SDL_INIT_GAMEPAD); // the keyboard is enough without it
}

WindowInput::~WindowInput()
{
    for (SDL_Gamepad* const pad : m_pads)
        SDL_CloseGamepad(pad);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

std::string WindowInput::GetSetting(const char* name) const { return OptionText(m_bindings, name); }
bool WindowInput::SetSetting(const char* name, const std::string& value) { return SetOption(m_bindings, m_file, name, value); }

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

Native::Gamepad WindowInput::OfKeys(const bool* keys, int key_count, SDL_MouseButtonFlags buttons)
{
    std::vector<uint8_t> now(keys, keys + key_count); // no vector of bool, which has no array of them
    const auto down = [&](const Binding& b) { return b.mouse ? (buttons & SDL_BUTTON_MASK(b.code)) != 0 : b.code < now.size() && now[b.code]; };
    if (std::exchange(m_changed, false))
        for (const Binding& b : m_bindings.list)
            if (b.control == Control::MenuBack && down(b))
                m_still.push_back(b);
    std::erase_if(m_still, [&](const Binding& b) { return !down(b); });
    for (const Binding& b : m_still)
        if (b.mouse)
            buttons &= ~SDL_BUTTON_MASK(b.code);
        else
            now[b.code] = false;
    static_assert(sizeof(bool) == sizeof(uint8_t));
    const bool points = m_menu && m_bindings.menu_mouse;
    return PadOfKeys(m_bindings, reinterpret_cast<const bool*>(now.data()), key_count, buttons, points ? 0 : m_speed_x, points ? 0 : m_speed_y, m_menu);
}

std::array<Native::Gamepad, Native::Gamepads::kCount> WindowInput::Held(SDL_Window* window, float seconds)
{
    std::array<Native::Gamepad, Native::Gamepads::kCount> held{};
    held[0].there = true;
    const float x = std::exchange(m_moved_x, 0.0f), y = std::exchange(m_moved_y, 0.0f);
    if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS))
    {
        m_speed_x = m_speed_y = 0, m_turned = {};
        return held;
    }
    const bool direct = m_bindings.mouse_camera && m_bindings.mouse_aim_direct;
    if (direct && !m_menu)
    {
        constexpr float kDegrees = 0.066f; // for each step of the mouse
        m_turned[0] += x * kDegrees * m_bindings.mouse_sensitivity, m_turned[1] += (m_bindings.invert_y ? y : -y) * kDegrees * m_bindings.mouse_sensitivity;
    }
    if (direct)
        m_speed_x = m_speed_y = 0;
    else if (seconds > 0) // evened out over a few hundredths of a second, as the mouse tells its moves in jumps
    {
        const float part = 1 - std::exp(-seconds / 0.02f);
        m_speed_x += (x / seconds - m_speed_x) * part, m_speed_y += (y / seconds - m_speed_y) * part;
    }
    for (size_t i = 0; i < std::min(m_pads.size(), held.size()); i++)
        held[i] = PadOf(m_pads[i]);
    int count = 0;
    const bool* const keys = SDL_GetKeyboardState(&count);
    const bool points = m_menu && m_bindings.menu_mouse;
    held[0] = Together(held[0], OfKeys(keys, count, points ? 0 : SDL_GetMouseState(nullptr, nullptr)));
    m_stay.Go(m_bindings, held[0], !m_menu, seconds);
    return held;
}

void WindowInput::Shake(const std::array<Native::Gamepads::Shaking, Native::Gamepads::kCount>& how, double now)
{
    constexpr double kLasts = 10, kAgain = 5; // seconds: one that goes on is told anew before it ends
    for (size_t i = 0; i < std::min(m_pads.size(), how.size()); i++)
        if (how[i] != m_shakes[i] || (how[i] != Native::Gamepads::Shaking{} && now - m_shaken[i] > kAgain))
            SDL_RumbleGamepad(m_pads[i], how[i][0], how[i][1], Uint32(kLasts * 1000)), m_shakes[i] = how[i], m_shaken[i] = now;
}
