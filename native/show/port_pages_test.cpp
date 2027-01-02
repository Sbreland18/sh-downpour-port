// The port's pages over the picture: opening, moving through them, changing a setting and a key, by the keyboard, the mouse and a gamepad. Nothing is drawn.

#include "port_pages.h"

#include "achievement_list.h"
#include "film_pointer.h"
#include "menu_films.h"
#include "menu_pointer.h"
#include "pc_settings.h"
#include "port_config.h"
#include "window_input.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>

int main()
{
    namespace Settings = Port::PcSettings;
    using namespace Native::Show;
    int failures = 0;
    const auto expect = [&](bool good, const char* what) { good ? 0 : (std::printf("FAIL: %s\n", what), failures++); };
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);
    SDL_Window* const window = SDL_CreateWindow("", 200, 100, SDL_WINDOW_HIDDEN);
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "downpour_port_pages_test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "graphics.ini") << "Bloom = on\n";
    Port::LoadConfig((folder / "graphics.ini").string());
    WindowInput keys((folder / "bindings.ini").string());
    Port::AddSettingsOwner(&keys);
    OfferPages(true);

    const auto key = [&](SDL_Scancode code, bool repeat = false, SDL_Keymod with = SDL_KMOD_NONE) {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN, event.key.scancode = code, event.key.repeat = repeat, event.key.mod = with;
        return PageHears(window, event);
    };
    const auto button = [&](SDL_GamepadButton which, bool down = true) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP, event.gbutton.button = uint8_t(which), event.gbutton.down = down;
        return PageHears(window, event);
    };
    const auto stick = [&](SDL_GamepadAxis which, int16_t far) {
        SDL_Event event{};
        event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION, event.gaxis.axis = uint8_t(which), event.gaxis.value = far;
        return PageHears(window, event);
    };
    const auto click = [&](Uint8 which, float x, float y) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_BUTTON_DOWN, event.button.button = which, event.button.x = x, event.button.y = y;
        return PageHears(window, event);
    };
    const auto point = [&](float x, float y) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_MOTION, event.motion.x = x, event.motion.y = y;
        return PageHears(window, event);
    };
    const auto wheel = [&](float y) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_WHEEL, event.wheel.y = y;
        return PageHears(window, event);
    };
    const auto now = [] { return Settings::Snapshot(); };
    const auto row = [&] { return now().rows[size_t(now().selected)]; };
    const auto find = [&](const char* label) {
        const auto rows = now().rows;
        for (size_t i = 0; i < rows.size(); i++)
            if (rows[i].label == label)
                return int(i);
        return -1;
    };

    expect(!PageIsOpen() && !key(SDL_SCANCODE_UP) && !point(1, 1) && !button(SDL_GAMEPAD_BUTTON_SOUTH), "without a page everything is the game's");
    expect(key(SDL_SCANCODE_F10) && PageIsOpen() && key(SDL_SCANCODE_F10, true) && PageIsOpen() && key(SDL_SCANCODE_F10) && !PageIsOpen(), "F10 opens and closes the settings");
    Settings::RequestOpen(), PageGoesOn(0);
    expect(PageIsOpen() && now().page == 0, "a row of the game's menu opens them, too");
    expect(key(SDL_SCANCODE_F4) == false && !Port::AchievementList::IsOpen(), "one page at a time");

    // The keyboard
    const int first = now().selected;
    key(SDL_SCANCODE_DOWN), key(SDL_SCANCODE_DOWN, true);
    expect(now().selected == first + 2 && key(SDL_SCANCODE_UP) && now().selected == first + 1, "up and down, also while the key is held");
    key(SDL_SCANCODE_E), key(SDL_SCANCODE_PAGEDOWN), key(SDL_SCANCODE_TAB), key(SDL_SCANCODE_TAB, true);
    expect(now().page == 3 && key(SDL_SCANCODE_Q) && now().page == 2 && key(SDL_SCANCODE_E), "from page to page");
    Settings::Point(find("Bloom"), -1);
    expect(row().value == "On" && key(SDL_SCANCODE_RETURN) && row().value == "Off" && !Port::Config::Get().bloom, "a setting is changed");
    expect(!key(SDL_SCANCODE_RETURN, false, SDL_KMOD_ALT) && row().value == "Off" && key(SDL_SCANCODE_LEFT) && key(SDL_SCANCODE_RIGHT) && row().value == "Off", "with Alt it is for the window");
    expect(!key(SDL_SCANCODE_LSHIFT), "other keys do nothing");
    {
        std::ifstream file(folder / "graphics.ini");
        std::string line;
        std::getline(file, line);
        expect(line == "Bloom = off", "and written down");
    }
    Settings::Point(find("Motion blur"), -1);
    expect(!row().can_change && row().reason == WhyNot("MotionBlur") && key(SDL_SCANCODE_RETURN) && row().value == "On", "what cannot be done yet says so and stays");
    expect(WhyNot("Bloom").empty() && WhyNot("MoveForward").empty() && WhyNot("MenuBack").empty() && !WhyNot("RtShadows").empty() && !WhyNot("ButtonPrompts").empty(), "what can be done");
    {
        FilmPointer pointer;
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_BUTTON_DOWN, event.button.button = SDL_BUTTON_RIGHT;
        pointer.Hear(event, { 200, 100 }, 16.0f / 9);
        const uint16_t back = pointer.Buttons(1);
        expect(back == Native::Gamepad::B && pointer.Buttons(1.1) == back && pointer.Buttons(1.2) == 0, "the right button goes back");
        event = {}, event.type = SDL_EVENT_MOUSE_WHEEL, event.wheel.y = 1;
        pointer.Hear(event, { 200, 100 }, 16.0f / 9);
        const uint16_t up = pointer.Buttons(2);
        event.wheel.y = -1, pointer.Hear(event, { 200, 100 }, 16.0f / 9);
        expect(up == Native::Gamepad::Up && pointer.Buttons(2.05) == Native::Gamepad::Down, "the wheel goes up and down");
    }

    // A key for a control
    key(SDL_SCANCODE_E), key(SDL_SCANCODE_E), Settings::Point(find("Move forward"), 0);
    expect(row().value == "W" && key(SDL_SCANCODE_SPACE) && Settings::Capturing() && key(SDL_SCANCODE_ESCAPE) && !Settings::Capturing() && row().value == "W", "the player thinks better of it");
    expect(key(SDL_SCANCODE_RETURN) && key(SDL_SCANCODE_G, true) && Settings::Capturing() && !point(1, 1) && key(SDL_SCANCODE_G) && !Settings::Capturing() && row().value == "G", "another key");
    expect(keys.GetSetting("MoveForward") == "G" && keys.GetSetting("Nothing").empty() && !keys.SetSetting("Nothing", "1"), "which the game hears");
    expect(key(SDL_SCANCODE_RETURN) && click(SDL_BUTTON_MIDDLE, 0, 0) && row().value == "Mouse Middle", "or a button of the mouse");
    expect(key(SDL_SCANCODE_DELETE) && row().value.empty() && keys.GetSetting("MoveForward") == "none", "or none");
    expect(button(SDL_GAMEPAD_BUTTON_SOUTH) && Settings::Capturing() && button(SDL_GAMEPAD_BUTTON_EAST) && !Settings::Capturing() && PageIsOpen(), "a gamepad gives up waiting");

    // The gamepad
    button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER), button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    Settings::Point(find("Bloom"), -1);
    const int bloom = now().selected;
    expect(now().page == 3 && !button(SDL_GAMEPAD_BUTTON_DPAD_DOWN) && now().selected == bloom, "a direction counts with the next turn");
    PageGoesOn(1), PageGoesOn(1.1);
    expect(now().selected == bloom + 1, "once");
    PageGoesOn(1.4), PageGoesOn(1.45), PageGoesOn(1.55);
    expect(now().selected == bloom + 3, "and again while it is held");
    button(SDL_GAMEPAD_BUTTON_DPAD_DOWN, false), PageGoesOn(3), Settings::Point(bloom, -1);
    stick(SDL_GAMEPAD_AXIS_LEFTX, 20000), PageGoesOn(4);
    expect(row().value == "On", "the stick changes a value");
    stick(SDL_GAMEPAD_AXIS_LEFTX, 100), PageGoesOn(5), stick(SDL_GAMEPAD_AXIS_LEFTY, -20000), PageGoesOn(6), stick(SDL_GAMEPAD_AXIS_LEFTY, 0), PageGoesOn(7);
    expect(now().selected < bloom && button(SDL_GAMEPAD_BUTTON_EAST) && !PageIsOpen(), "and goes up; B closes the page");

    // The mouse
    key(SDL_SCANCODE_F10), Settings::ShowPage(3);
    using Kind = Port::MenuPointer::Kind;
    Port::MenuPointer::SetHits({ { 0, 0, 20, 10, Kind::Page, 4, 0 }, { 0, 20, 100, 30, Kind::Row, bloom, 0 }, { 50, 20, 60, 30, Kind::Decrease, bloom, 0 }, { 70, 20, 80, 30, Kind::Increase, bloom, 0 } }, 200, 100);
    expect(point(10, 25) && now().selected == bloom && row().value == "On" && click(SDL_BUTTON_LEFT, 55, 25) && row().value == "Off" && click(SDL_BUTTON_LEFT, 75, 25) && row().value == "On" && click(SDL_BUTTON_LEFT, 10, 25) && row().value == "Off",
        "pointing chooses a row, and a click changes it");
    expect(point(10, 5) && now().page == 3 && click(SDL_BUTTON_LEFT, 10, 5) && now().page == 4 && click(SDL_BUTTON_LEFT, 150, 90), "a click on a page's name");
    const int top = now().selected;
    expect(wheel(-1) && now().selected == top + 1 && wheel(1) && now().selected == top && wheel(0) && click(SDL_BUTTON_MIDDLE, 0, 0) && click(SDL_BUTTON_RIGHT, 0, 0) && !PageIsOpen(), "the wheel, and the right button closes the page");

    // The list of achievements
    expect(key(SDL_SCANCODE_F4) && Port::AchievementList::IsOpen() && !key(SDL_SCANCODE_F10) && !Settings::IsOpen() && key(SDL_SCANCODE_DOWN) && key(SDL_SCANCODE_PAGEUP) && key(SDL_SCANCODE_HOME) && !key(SDL_SCANCODE_A), "the list");
    expect(wheel(1) && click(SDL_BUTTON_LEFT, 0, 0) && click(SDL_BUTTON_X1, 0, 0) && !PageIsOpen() && key(SDL_SCANCODE_F4) && key(SDL_SCANCODE_ESCAPE) && !PageIsOpen(), "closes");
    expect(key(SDL_SCANCODE_F4) && button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) && !button(SDL_GAMEPAD_BUTTON_SOUTH) && button(SDL_GAMEPAD_BUTTON_EAST) && !PageIsOpen(), "by the gamepad, too");
    expect(!key(SDL_SCANCODE_F4, false, SDL_KMOD_ALT), "Alt and F4 close the window");
    OfferPages(false);
    expect(!key(SDL_SCANCODE_F4) && !PageIsOpen(), "no list without the names");

    // The rows in the game's menus
    namespace Films = Port::MenuFilms;
    expect(Films::Answer("?INT?downpour.text.pc_settings?") == u"PC Settings" && Films::Answer("downpour.text.achievements") == u"Achievements" && !Films::Answer("menu.quit"), "their names");
    expect(Films::Answer("downpour.open.pc_settings") == u"" && (PageGoesOn(9), Settings::IsOpen()), "what they open");
    Settings::Close();
    expect(Films::Answer("downpour.open.achievements") == u"" && Port::AchievementList::IsOpen(), "and the list");
    Port::AchievementList::RequestToggle();
    std::vector<uint8_t> other(17518, 7);
    expect(!Films::Known(other.data(), other.size()) && !Films::Edit(other.data(), other.size(), true) && !Films::SelectOnRollOver(other.data(), other.size()), "a film that isn't the game's stays as it is");

    SDL_DestroyWindow(window);
    SDL_Quit();
    std::filesystem::remove_all(folder);
    std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
