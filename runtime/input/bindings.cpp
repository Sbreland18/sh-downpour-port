#include "bindings.h"
#include "log.h"
#include "port_config.h"

#include <SDL3/SDL.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace
{
    constexpr const char* kControlNames[size_t(Control::Count)] = {
        "A", "B", "X", "Y", "LB", "RB", "LeftStickClick", "RightStickClick", "Start", "Back",
        "DpadUp", "DpadDown", "DpadLeft", "DpadRight", "LeftTrigger", "RightTrigger",
        "MoveForward", "MoveBack", "MoveLeft", "MoveRight", "Walk", "LookUp", "LookDown", "LookLeft", "LookRight", "MenuBack",
    };
    constexpr const char* kMouseButtonNames[] = {"", "Mouse Left", "Mouse Middle", "Mouse Right", "Mouse X1", "Mouse X2"};

    // The default file, also the source of the defaults: this disc's own controls
    // (runtime/input/default_bindings_<disc>.inc, chosen by downpour_runtime.cmake).
    constexpr char kDefaultFile[] =
#include DOWNPOUR_DEFAULT_BINDINGS_INC
        ;

    std::string Trim(const std::string& s)
    {
        size_t a = 0, b = s.size();
        while (a < b && isspace(static_cast<unsigned char>(s[a])))
            a++;
        while (b > a && isspace(static_cast<unsigned char>(s[b - 1])))
            b--;
        return s.substr(a, b - a);
    }

    void Apply(std::istream& in, const char* source, Bindings& b)
    {
        bool replaced[size_t(Control::Count)] = {};
        std::string line;
        for (int number = 1; std::getline(in, line); number++)
        {
            line = Trim(line);
            if (line.empty() || line[0] == '#')
                continue;
            const size_t eq = line.find('=');
            if (eq == std::string::npos)
            {
                LOG_INPUT(WARN, "%s:%d: expected Control = input", source, number);
                continue;
            }
            const std::string name = Trim(line.substr(0, eq)), value = Trim(line.substr(eq + 1));
            if (_stricmp(name.c_str(), "MouseSensitivity") == 0)
            {
                const float s = strtof(value.c_str(), nullptr);
                if (s > 0)
                    b.mouse_sensitivity = s;
                else
                    LOG_INPUT(WARN, "%s:%d: MouseSensitivity must be above 0", source, number);
                continue;
            }
            if (_stricmp(name.c_str(), "MouseAim") == 0)
            {
                if (_stricmp(value.c_str(), "direct") == 0)
                    b.mouse_aim_direct = true;
                else if (_stricmp(value.c_str(), "stick") == 0)
                    b.mouse_aim_direct = false;
                else
                    LOG_INPUT(WARN, "%s:%d: MouseAim must be direct or stick", source, number);
                continue;
            }
            if (_stricmp(name.c_str(), "GyroSensitivity") == 0)
            {
                const float s = strtof(value.c_str(), nullptr);
                if (s > 0)
                    b.gyro_sensitivity = s;
                else
                    LOG_INPUT(WARN, "%s:%d: GyroSensitivity must be above 0", source, number);
                continue;
            }
            if (_stricmp(name.c_str(), "ButtonPrompts") == 0)
            {
                if (_stricmp(value.c_str(), "auto") == 0)
                    b.prompts = Bindings::Prompts::Auto;
                else if (_stricmp(value.c_str(), "xbox") == 0)
                    b.prompts = Bindings::Prompts::Xbox;
                else if (_stricmp(value.c_str(), "playstation") == 0)
                    b.prompts = Bindings::Prompts::PlayStation;
                else if (_stricmp(value.c_str(), "keyboard") == 0)
                    b.prompts = Bindings::Prompts::Keyboard;
                else
                    LOG_INPUT(WARN, "%s:%d: ButtonPrompts must be auto, xbox, playstation or keyboard", source, number);
                continue;
            }
            if (_stricmp(name.c_str(), "RunMode") == 0 || _stricmp(name.c_str(), "AimMode") == 0)
            {
                bool& toggle = _stricmp(name.c_str(), "RunMode") == 0 ? b.run_toggle : b.aim_toggle;
                if (_stricmp(value.c_str(), "hold") == 0)
                    toggle = false;
                else if (_stricmp(value.c_str(), "toggle") == 0)
                    toggle = true;
                else
                    LOG_INPUT(WARN, "%s:%d: %s must be hold or toggle", source, number, name.c_str());
                continue;
            }
            if (_stricmp(name.c_str(), "GyroAim") == 0 || _stricmp(name.c_str(), "AdaptiveTriggers") == 0 ||
                _stricmp(name.c_str(), "InvertY") == 0 || _stricmp(name.c_str(), "MenuMouse") == 0 ||
                _stricmp(name.c_str(), "MouseCamera") == 0 || _stricmp(name.c_str(), "KeyboardSeparate") == 0)
            {
                bool& flag = _stricmp(name.c_str(), "GyroAim") == 0            ? b.gyro_aim
                             : _stricmp(name.c_str(), "AdaptiveTriggers") == 0 ? b.adaptive_triggers
                             : _stricmp(name.c_str(), "MenuMouse") == 0        ? b.menu_mouse
                             : _stricmp(name.c_str(), "MouseCamera") == 0       ? b.mouse_camera
                             : _stricmp(name.c_str(), "KeyboardSeparate") == 0 ? b.keyboard_separate
                                                                               : b.invert_y;
                if (_stricmp(value.c_str(), "on") == 0 || _stricmp(value.c_str(), "true") == 0 || value == "1")
                    flag = true;
                else if (_stricmp(value.c_str(), "off") == 0 || _stricmp(value.c_str(), "false") == 0 || value == "0")
                    flag = false;
                else
                    LOG_INPUT(WARN, "%s:%d: %s must be on or off", source, number, name.c_str());
                continue;
            }
            size_t c = 0;
            while (c < size_t(Control::Count) && _stricmp(name.c_str(), kControlNames[c]) != 0)
                c++;
            if (c == size_t(Control::Count))
            {
                LOG_INPUT(WARN, "%s:%d: unknown control \"%s\"", source, number, name.c_str());
                continue;
            }
            if (!replaced[c]) // the file's line replaces the defaults of this control
            {
                std::erase_if(b.list, [&](const Binding& x) { return size_t(x.control) == c; });
                replaced[c] = true;
            }
            std::stringstream inputs(value);
            std::string input;
            while (std::getline(inputs, input, ','))
            {
                input = Trim(input);
                if (input.empty())
                    continue;
                bool found = false;
                for (uint32_t m = 1; m < 6 && !found; m++)
                    if (_stricmp(input.c_str(), kMouseButtonNames[m]) == 0)
                        b.list.push_back({Control(c), true, m}), found = true;
                if (!found)
                {
                    const SDL_Scancode key = SDL_GetScancodeFromName(input.c_str());
                    if (key != SDL_SCANCODE_UNKNOWN)
                        b.list.push_back({Control(c), false, uint32_t(key)}), found = true;
                }
                if (!found)
                    LOG_INPUT(WARN, "%s:%d: unknown key or mouse button \"%s\"", source, number, input.c_str());
            }
        }
    }
}

Bindings LoadBindings(const std::string& path)
{
    Bindings b;
    std::istringstream defaults(kDefaultFile);
    Apply(defaults, "default bindings", b);
    std::ifstream file(path);
    if (!file)
    {
        if (std::ofstream(path) << kDefaultFile)
            LOG_INPUT(INFO, "Key bindings: wrote the defaults to %s", path.c_str());
        else
            LOG_INPUT(WARN, "Key bindings: %s could not be written; using the defaults", path.c_str());
        return b;
    }
    Apply(file, path.c_str(), b);
    LOG_INPUT(INFO, "Key bindings: %s (%zu inputs, mouse aim %s, sensitivity %.2f%s; gyro aim %s x%.2f, adaptive triggers %s, "
              "button prompts %s)",
              path.c_str(), b.list.size(), b.mouse_aim_direct ? "direct" : "stick", b.mouse_sensitivity,
              b.invert_y ? ", Y inverted" : "", b.gyro_aim ? "on" : "off", b.gyro_sensitivity,
              b.adaptive_triggers ? "on" : "off",
              b.prompts == Bindings::Prompts::Auto ? "auto" : b.prompts == Bindings::Prompts::Xbox ? "xbox" : "playstation");
    return b;
}

const char* ControlName(Control control)
{
    return size_t(control) < size_t(Control::Count) ? kControlNames[size_t(control)] : "";
}

std::string InputName(const Binding& binding)
{
    if (binding.mouse)
        return binding.code >= 1 && binding.code <= 5 ? kMouseButtonNames[binding.code] : "";
    return SDL_GetScancodeName(SDL_Scancode(binding.code));
}

std::string BindingText(const Bindings& bindings, Control control)
{
    std::string text;
    for (const Binding& b : bindings.list)
        if (b.control == control)
            text += (text.empty() ? "" : ", ") + InputName(b);
    return text;
}

std::string OptionText(const Bindings& b, const char* name)
{
    char s[32] = "";
    if (_stricmp(name, "MouseSensitivity") == 0)
        snprintf(s, sizeof(s), "%g", double(b.mouse_sensitivity));
    else if (_stricmp(name, "GyroSensitivity") == 0)
        snprintf(s, sizeof(s), "%g", double(b.gyro_sensitivity));
    else if (_stricmp(name, "InvertY") == 0)
        return b.invert_y ? "on" : "off";
    else if (_stricmp(name, "GyroAim") == 0)
        return b.gyro_aim ? "on" : "off";
    else if (_stricmp(name, "AdaptiveTriggers") == 0)
        return b.adaptive_triggers ? "on" : "off";
    else if (_stricmp(name, "MenuMouse") == 0)
        return b.menu_mouse ? "on" : "off";
    else if (_stricmp(name, "RunMode") == 0)
        return b.run_toggle ? "toggle" : "hold";
    else if (_stricmp(name, "AimMode") == 0)
        return b.aim_toggle ? "toggle" : "hold";
    else if (_stricmp(name, "MouseCamera") == 0)
        return b.mouse_camera ? "on" : "off";
    else if (_stricmp(name, "KeyboardSeparate") == 0)
        return b.keyboard_separate ? "on" : "off";
    else if (_stricmp(name, "ButtonPrompts") == 0)
        return b.prompts == Bindings::Prompts::Auto ? "auto" : b.prompts == Bindings::Prompts::Xbox ? "xbox"
               : b.prompts == Bindings::Prompts::PlayStation ? "playstation" : "keyboard";
    else if (_stricmp(name, "MouseAim") == 0)
        return b.mouse_aim_direct ? "direct" : "stick";
    else
        // A control's inputs, as its line lists them; "none" when unbound (never "", which
        // means "not kept here").
        for (size_t c = 0; c < size_t(Control::Count); c++)
            if (_stricmp(name, ControlName(Control(c))) == 0)
            {
                const std::string text = BindingText(b, Control(c));
                return text.empty() ? "none" : text;
            }
    return s;
}

bool SetOption(Bindings& bindings, const std::string& path, const char* name, const std::string& value)
{
    const std::string before = OptionText(bindings, name);
    if (before.empty() || path.empty())
        return false;
    // Written to the file and the whole file read again, so the value is checked as at start-up.
    if (!Port::WriteIniValue(path, name, _stricmp(value.c_str(), "none") == 0 ? std::string() : value))
        return false;
    bindings = LoadBindings(path);
    return OptionText(bindings, name) != before || value == before;
}
