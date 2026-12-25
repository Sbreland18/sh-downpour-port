#pragma once
// Host input for the windowed runner (CLAUDE.md §5.2): SDL3 gamepads as users 0-3, and the
// keyboard and mouse merged into user 0 as a virtual gamepad, so a controller and mouse and
// keyboard work at the same time. The xam input imports read it through
// Kernel::InputProvider (kernel_input.cpp). Gamepads with a gyroscope add gyro aim to the
// direct look path (patches/mouse_aim.cpp); DualSense pads get adaptive trigger effects; the
// title's vibration requests drive the rumble motors (on a DualSense, its haptic actuators).
//
// Threads: Init, HandleEvent and Update run on the host main thread (SDL's event thread);
// GetPad, PopKeystroke and SetVibration are called on guest threads and only touch the
// snapshot that Update publishes.
//
// The mouse and gamepad options of bindings.ini (MouseSensitivity, InvertY, GyroAim,
// GyroSensitivity, AdaptiveTriggers) are also set from the PC Settings pages
// (Port::SettingsOwner, game thread): the file is rewritten and read again, and the next
// Update takes the new options.

#include "bindings.h"
#include "input_provider.h"
#include "achievement_list.h"
#include "photo_mode.h"
#include "port_config.h"

#include <array>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>

struct SDL_Window;
struct SDL_Gamepad;
union SDL_Event;

class HostInput final : public Kernel::InputProvider, public Port::SettingsOwner
{
public:
    ~HostInput() override;

    // bindings_path: the keyboard and mouse bindings file (bindings.h).
    bool Init(SDL_Window* window, const std::string& bindings_path);
    void HandleEvent(const SDL_Event& event);
    // Read the devices, publish the users' pads and queue keystrokes. Call after each event pump.
    void Update();
    // Scripted checks (--host-key Pad:NAME@S): a controller's buttons (XINPUT bits) held on
    // user 0 for 150 ms, as a real gamepad would hold them. Main thread.
    void ScriptPadButtons(uint16_t buttons);
    // Scripted checks (--host-key Hold:NAME:SECONDS@S, Move:DX:DY@S): a key or mouse button
    // (SDL_BUTTON_* when mouse) held for `seconds`, and relative mouse motion in counts, as the
    // keyboard and a captured mouse would give them (focus and capture are taken as given, so a
    // run in a window behind others behaves the same). Main thread.
    void ScriptHold(bool mouse, int code, double seconds);
    void ScriptMouseMotion(float dx, float dy);

    bool GetPad(uint32_t user, Kernel::PadState& out) override;
    bool PopKeystroke(uint32_t user, Kernel::Keystroke& out) override;
    bool SetVibration(uint32_t user, uint16_t left, uint16_t right) override;
    bool TakeLookDelta(float& yaw_degrees, float& pitch_degrees) override;

    std::string GetSetting(const char* name) const override;
    bool SetSetting(const char* name, const std::string& value) override;

private:
    static constexpr uint32_t kUsers = 4;
    uint16_t m_script_buttons = 0;     // ScriptPadButtons
    struct ScriptedHold
    {
        bool mouse = false;
        int code = 0;
        uint64_t until_ns = 0;
    };
    std::vector<ScriptedHold> m_script_holds; // ScriptHold
    bool m_script_mouse = false;              // a scripted mouse: taken as captured from then on
    uint64_t m_script_until_ns = 0;

    struct Held // per user and virtual key: when it went down, when it last repeated
    {
        uint64_t down_ns = 0, repeat_ns = 0;
    };

    Kernel::PadState ReadGamepad(SDL_Gamepad* pad) const;
    Kernel::PadState ReadKeyboardMouse(uint64_t now_ns);
    void SetMouseCaptured(bool captured);
    void QueueKeystrokes(uint32_t user, const Kernel::PadState& pad, uint64_t now_ns);
    void OnGyro(uint32_t user, const float rate[3], uint64_t sensor_ns);
    // DualSense trigger effect of a user's pad: kTriggerOff, kTriggerResist or kTriggerVibrate.
    void SetTriggerEffect(uint32_t user, uint8_t effect);
    // Main thread: options changed from the PC Settings pages take effect.
    void ApplyBindings(Bindings bindings);
    // Main thread, in Update: Photo Mode's gamepad toggle (Back + right stick click), and while
    // it is on the free camera's controls from the keyboard, mouse and gamepads. pads: the
    // users' gamepad states this update.
    void UpdatePhotoMode(const std::array<Kernel::PadState, kUsers>& pads, float seconds);
    void UpdateAchievementList(const std::array<Kernel::PadState, kUsers>& pads, uint64_t now_ns);
    // Main thread, in Update: PC Settings' gamepad controls (runtime/kernel/pc_settings.h).
    void UpdatePcSettings(const std::array<Kernel::PadState, kUsers>& pads, uint64_t now_ns);
    // Main thread, in Update: the controller prompts (bindings.ini ButtonPrompts) from the
    // gamepad last used: one whose buttons, triggers or sticks moved this update. `connected`:
    // a gamepad that was just connected (-1: none), which counts as used until one is.
    void UpdatePrompts(const std::array<Kernel::PadState, kUsers>& pads, int connected);

    SDL_Window* m_window = nullptr;
    std::string m_bindings_path;
    Bindings m_bindings;                              // main thread; TakeLookDelta under m_mutex
    Bindings m_owned;                                 // game thread (GetSetting / SetSetting)
    std::array<SDL_Gamepad*, kUsers> m_pads{};        // main thread
    bool m_focused = true, m_captured = false;
    float m_mouse_dx = 0, m_mouse_dy = 0;             // relative motion since the last Update
    float m_mouse_vx = 0, m_mouse_vy = 0;             // smoothed velocity, counts per second
    uint64_t m_last_update_ns = 0;
    std::array<std::array<Held, 24>, kUsers> m_held{}; // keystroke state per user and key slot
    std::array<uint64_t, kUsers> m_gyro_ns{};          // sensor time of the last gyro sample (0: none)
    std::array<uint8_t, kUsers> m_trigger_effect{};    // DualSense trigger effect last sent (0: none yet)
    // Photo Mode (main thread): the gamepad buttons of the last update, and the key presses,
    // mouse motion and wheel steps since the last update.
    std::array<uint16_t, kUsers> m_photo_buttons{};
    std::array<uint16_t, kUsers> m_list_buttons{}; // the achievement list's previous buttons
    int m_list_direction = 0;                       // held up (-1) or down (1)
    std::array<uint16_t, kUsers> m_settings_buttons{}; // PC Settings: the previous buttons
    int m_settings_direction = 0;                      // held: 1 up, 2 down, 3 left, 4 right
    uint64_t m_settings_repeat_ns = 0;
    uint64_t m_list_repeat_ns = 0;
    static constexpr int kListPage = 6;             // rows a page key moves
    Port::Photo::Controls m_photo_pending;
    // Left Photo Mode: the title keeps seeing idle pads until every button and key is up, so
    // the key that left (Escape, B) does not reach the game as a press.
    bool m_photo_release = false;
    bool m_photo_was_active = false;
    // Mouse pointing in the port's panels (menu_pointer.h): the mouse was let go when a panel
    // opened and is taken back when it closes.
    bool m_panel_was_open = false, m_released_for_panel = false;
    void PointAt(float x, float y, bool click);
    // The mouse in the game's own menus (runtime/kernel/menu_mouse.h): while a menu reports
    // itself the mouse is let go (m_released_for_menu) and taken back when it goes; right click
    // and the wheel press B and Up / Down for a moment (m_menu_buttons until m_menu_until_ns).
    bool MenuMouseLive() const;
    void MenuMouseAt(float x, float y);
    void MenuMousePulse(uint16_t buttons);
    bool m_released_for_menu = false;
    uint16_t m_menu_buttons = 0;
    uint64_t m_menu_until_ns = 0;
    bool m_last_pad_playstation = false, m_pad_used = false, m_keyboard_last = false; // UpdatePrompts
    void PublishPromptLabels();
    // Main thread, in Update: RunMode and AimMode = toggle (bindings.h), on player 1's state.
    void ApplyToggles(Kernel::PadState& pad, uint64_t now_ns);
    bool m_run_down = false, m_run_on = false, m_aim_down = false, m_aim_on = false;
    uint64_t m_run_moved_ns = 0;
    int m_prompts_shown = -1;                                // Port::PromptSet set last, -1 none
    int m_just_connected = -1;

    std::mutex m_mutex; // guards everything below
    float m_look_dx = 0, m_look_dy = 0; // direct mouse aim: counts not yet taken by the title
    float m_gyro_yaw = 0, m_gyro_pitch = 0; // gyro aim: degrees (right, up) not yet taken
    std::array<Kernel::PadState, kUsers> m_state{};
    std::array<bool, kUsers> m_connected{};
    std::deque<Kernel::Keystroke> m_keystrokes;
    std::array<uint32_t, kUsers> m_vibration{};       // left << 16 | right, requested by the guest
    std::array<uint32_t, kUsers> m_applied_vibration{};
    std::array<uint64_t, kUsers> m_vibration_ns{};
    std::optional<Bindings> m_new_bindings;           // set from PC Settings, taken by Update
};
