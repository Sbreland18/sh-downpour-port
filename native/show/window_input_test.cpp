// What the keyboard and the mouse are as a gamepad, and two gamepads together.

#include "window_input.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>

using Native::Gamepad;

int main()
{
    int failures = 0;
    const auto expect = [&](bool good, const char* what) { good ? 0 : (std::printf("FAIL: %s\n", what), failures++); };
    Bindings bindings;
    bindings.list = { { Control::A, false, 5 }, { Control::A, true, 1 }, { Control::Start, false, 6 }, { Control::LeftTrigger, true, 3 }, { Control::MoveForward, false, 7 }, { Control::MoveBack, false, 8 },
        { Control::MoveRight, false, 9 }, { Control::Walk, false, 10 }, { Control::LookLeft, false, 11 }, { Control::LookUp, false, 12 }, { Control::B, false, 1000 } };
    std::array<bool, 16> keys{};
    const auto pad = [&](std::initializer_list<int> held, SDL_MouseButtonFlags buttons = 0, float x = 0, float y = 0) {
        keys = {};
        for (const int key : held)
            keys[size_t(key)] = true;
        return PadOfKeys(bindings, keys.data(), int(keys.size()), buttons, x, y);
    };
    Gamepad none;
    none.there = true;
    expect(pad({}) == none, "nothing is held, and a key that the keyboard does not have");
    expect(pad({ 5, 6 }).buttons == (Gamepad::A | Gamepad::Start) && pad({}, SDL_BUTTON_MASK(1)).buttons == Gamepad::A, "buttons, also of the mouse");
    expect(pad({}, SDL_BUTTON_MASK(3)).triggers == std::array<uint8_t, 2>{ 255, 0 }, "a trigger");
    expect(pad({ 7 }).left == std::array<int16_t, 2>{ 0, 32767 } && pad({ 8 }).left[1] == -32767 && pad({ 7, 8 }).left[1] == 0, "forward, back, and both");
    expect(pad({ 7, 9 }).left == std::array<int16_t, 2>{ 23170, 23170 } && pad({ 7, 10 }).left[1] == 16384, "no farther askew, and half of it for walking");
    expect(pad({ 11, 12 }).right == std::array<int16_t, 2>{ -32767, 32767 }, "looking around by keys");

    expect(pad({}, 0, 750, 300).right == std::array<int16_t, 2>{ 16384, -6553 } && pad({}, 0, -9999, 0).right[0] == -32767, "looking around by the mouse");
    bindings.invert_y = true, bindings.mouse_sensitivity = 2;
    expect(pad({}, 0, 375, 150).right == std::array<int16_t, 2>{ 16384, 6553 }, "upside down and twice as fast");
    bindings.mouse_camera = false;
    expect(pad({}, 0, 375, 150).right == std::array<int16_t, 2>{}, "the mouse does not look around");

    // In a menu a key that goes back does nothing else, and outside of one it does not go back
    bindings.list.push_back({ Control::MenuBack, false, 6 }), bindings.list.push_back({ Control::A, false, SDL_SCANCODE_RETURN });
    std::array<bool, SDL_SCANCODE_COUNT> all{};
    const auto menu = [&](std::initializer_list<int> held, bool open) {
        all = {};
        for (const int key : held)
            all[size_t(key)] = true;
        return PadOfKeys(bindings, all.data(), int(all.size()), 0, 0, 0, open).buttons;
    };
    expect(menu({ 6 }, true) == Gamepad::B && menu({ 6 }, false) == Gamepad::Start && menu({ 5 }, true) == Gamepad::A, "the key that goes back");
    expect(menu({ SDL_SCANCODE_RETURN }, true) == Gamepad::A && menu({ SDL_SCANCODE_RETURN, SDL_SCANCODE_LALT }, true) == 0, "Alt and Enter is for the window");

    {
        WindowInput input((std::filesystem::temp_directory_path() / "downpour_window_input_test.ini").string()); // as they are at first
        const auto escape = [&](bool held) { return all = {}, all[SDL_SCANCODE_ESCAPE] = held, input.OfKeys(all.data(), int(all.size()), 0).buttons; };
        const uint16_t opens = escape(true);
        input.InMenu(true);
        const uint16_t on = escape(true), off = escape(false), back = escape(true);
        input.InMenu(false);
        expect(opens == Gamepad::Start && on == 0 && off == 0 && back == Gamepad::B && escape(true) == 0 && escape(false) == 0 && escape(true) == Gamepad::Start, "Escape opens a menu and closes it, once for each press");
    }

    {
        PressesThatStay stay;
        Bindings how;
        const auto go = [&](bool run, int aim, int16_t moves = 20000, float seconds = 0.1f, bool plays = true) {
            Gamepad one;
            one.buttons = run ? Gamepad::RightShoulder : 0, one.triggers[0] = uint8_t(aim), one.left[1] = moves;
            stay.Go(how, one, plays, seconds);
            return std::pair((one.buttons & Gamepad::RightShoulder) != 0, int(one.triggers[0]));
        };
        expect(go(true, 200) == std::pair(true, 200) && go(false, 0) == std::pair(false, 0), "held");
        how.run_toggle = how.aim_toggle = true;
        expect(go(true, 200) == std::pair(true, 255) && go(true, 200) == std::pair(true, 255) && go(false, 0) == std::pair(true, 255), "one press each");
        expect(go(false, 90) == std::pair(true, 0) && go(true, 0) == std::pair(false, 0) && go(false, 0) == std::pair(false, 0), "and one that ends it");
        go(true, 0), go(false, 0);
        expect(go(false, 0, 0, 0.2f).first && !go(false, 0, 0, 0.2f).first && !go(false, 0).first, "who stands still runs no longer");
        go(false, 90), go(false, 0);
        expect(go(true, 20, 0, 0.1f, false) == std::pair(true, 20) && go(false, 0) == std::pair(false, 0), "a menu ends both");
    }

    Gamepad a, b;
    a.buttons = Gamepad::A, a.triggers = { 3, 200 }, a.left = { -300, 20 }, a.right = { -32768, 0 };
    b.there = true, b.buttons = Gamepad::B, b.triggers = { 9, 100 }, b.left = { 200, -40 }, b.right = { 32767, 1 };
    const Gamepad both = Together(a, b);
    expect(both.there && both.buttons == (Gamepad::A | Gamepad::B) && both.triggers == std::array<uint8_t, 2>{ 9, 200 } && both.left == std::array<int16_t, 2>{ -300, -40 } &&
               both.right == std::array<int16_t, 2>{ -32768, 1 }, "two together");
    std::printf("window_input_test %d\n", failures);
    return failures != 0;
}
