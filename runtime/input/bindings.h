#pragma once
// Keyboard and mouse bindings for user 0, and gamepad options (host_input.cpp), read from a text file the player can
// edit (bindings.ini next to the executable, written with the defaults when missing).

#include <cstdint>
#include <string>
#include <vector>

enum class Control : uint8_t
{
    A, B, X, Y, LeftShoulder, RightShoulder, LeftThumb, RightThumb, Start, Back,
    DpadUp, DpadDown, DpadLeft, DpadRight, LeftTrigger, RightTrigger,
    MoveForward, MoveBack, MoveLeft, MoveRight, Walk, LookUp, LookDown, LookLeft, LookRight,
    MenuBack, // B while a menu is up (Port::MenuActive), else nothing of its own
    Count
};

struct Binding
{
    Control control;
    bool mouse;    // code is an SDL mouse button (1 left, 2 middle, 3 right, 4 X1, 5 X2)
    uint32_t code; // otherwise an SDL_Scancode
};

struct Bindings
{
    std::vector<Binding> list;
    // Direct mouse aim (MouseAim = direct, the default): mouse counts turn the camera by
    // 0.066 degrees each times the sensitivity, through patches/mouse_aim.cpp, with no stick
    // dead zone or acceleration. MouseAim = stick: the mouse drives the right stick instead,
    // full deflection at 1500 / sensitivity counts per second.
    float mouse_sensitivity = 1.0f;
    bool invert_y = false;
    bool mouse_aim_direct = true;
    // Mouse movement on the right stick at all (MouseCamera = on, the default): the stick turns the
    // camera in this game.
    bool mouse_camera = true;
    // Gyro aim (GyroAim = on) for gamepads with a gyroscope (DualSense, DualShock 4,
    // Switch Pro, Steam Deck): the controller's turn rate adds to the camera turn through the same
    // direct path as the mouse, GyroSensitivity degrees of camera per degree of controller.
    bool gyro_aim = false;
    float gyro_sensitivity = 1.0f;
    // DualSense adaptive triggers (AdaptiveTriggers = on, the default): resistance on both
    // triggers, a vibrating trigger while the title rumbles the controller.
    bool adaptive_triggers = true;
    // The mouse in the game's own menus (MenuMouse = on, the default; patches/menu_mouse.cpp):
    // while a menu is up the cursor is free, the row under it is selected, a left click is A,
    // right click B and the wheel Up / Down.
    bool menu_mouse = true;
    // KeyboardSeparate (off, the default): the keyboard and the first gamepad are both player 1.
    // On: the keyboard is player 1 alone and every gamepad moves up one, so that Split Screen can
    // be played with the keyboard and one gamepad.
    bool keyboard_separate = false;
    // Controller prompts (ButtonPrompts): Auto follows the gamepad last used (a DualShock 4 or
    // DualSense shows the PlayStation symbols, any other the Xbox letters; the keyboard and
    // mouse change nothing); Xbox or PlayStation always shows that set.
    enum class Prompts
    {
        Auto,
        Xbox,
        PlayStation
    };
    Prompts prompts = Prompts::Auto;
};

// The defaults, then `path` applied over them (a control named in the file replaces its
// default inputs). Writes the default file if `path` does not exist. Problems are logged and
// the line is skipped.
Bindings LoadBindings(const std::string& path);

// For the PC Settings > Controls page: a control's name as bindings.ini writes it ("LB",
// "MoveForward"), an input's name ("E", "Left Shift", "Mouse Left"), and a control's inputs as
// its bindings.ini line lists them ("E, Return"; "" when unbound).
const char* ControlName(Control control);
std::string InputName(const Binding& binding);
std::string BindingText(const Bindings& bindings, Control control);
