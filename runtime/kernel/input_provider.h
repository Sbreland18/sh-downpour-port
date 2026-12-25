#pragma once
// Host input as the xam input imports see it (kernel_input.cpp). The windowed runner installs
// a provider (runtime/input, SDL3); without one (headless runner) every pad reads as
// connected and idle. Layouts and values follow the XInput SDK / Xenia hid/input.h.

#include <cstdint>

namespace Kernel
{
    // XINPUT_GAMEPAD in host byte order; thumb Y axes are positive up.
    struct PadState
    {
        uint16_t buttons = 0; // XINPUT_GAMEPAD_* bits
        uint8_t left_trigger = 0, right_trigger = 0;
        int16_t thumb_lx = 0, thumb_ly = 0, thumb_rx = 0, thumb_ry = 0;
        bool operator==(const PadState&) const = default;
    };

    // XINPUT_KEYSTROKE: virtual key VK_PAD_*, flags 1 down / 2 up / 4 repeat.
    struct Keystroke
    {
        uint16_t virtual_key = 0;
        uint16_t flags = 0;
        uint8_t user = 0;
    };

    class InputProvider
    {
    public:
        virtual ~InputProvider() = default;
        // Called on guest threads. False: no device for this user (0-3).
        virtual bool GetPad(uint32_t user, PadState& out) = 0;
        // Oldest queued keystroke of `user` (0xFF: any user). False if none.
        virtual bool PopKeystroke(uint32_t user, Keystroke& out) = 0;
        // XINPUT_VIBRATION motor speeds (0-65535). False: no device for this user.
        virtual bool SetVibration(uint32_t user, uint16_t left, uint16_t right) = 0;
        // Direct mouse and gyro aim: camera turn since the last call, in degrees (yaw positive
        // right, pitch positive up), and resets it. False when both are off (no mouse captured
        // and no gyro motion give true with zeros).
        virtual bool TakeLookDelta(float& yaw_degrees, float& pitch_degrees)
        {
            (void)yaw_degrees, (void)pitch_degrees;
            return false;
        }
    };

    // The installed provider's TakeLookDelta (false without a provider).
    bool TakeLookDelta(float& yaw_degrees, float& pitch_degrees);

    // Direct aim's target (patches/mouse_aim.cpp): the player's look update notes each frame
    // whether the camera is free to turn. DirectLookLive: it did within the last 0.25 s with the
    // camera free. Otherwise (a prompt that turns knobs or antennas with the right stick, a
    // locked view) the mouse drives the right stick instead.
    void NoteDirectLook(bool camera_free);
    bool DirectLookLive();

    // A menu entry of the port's own is selected in one of the title's menus: for the next quarter
    // second, a press of A on any pad calls `accepted` (on the title's thread that reads the pad)
    // instead of reaching the title. Called every frame while the entry is selected.
    void TakeNextAccept(void (*accepted)());

    // Install before the title starts; the provider must outlive the guest.
    void SetInputProvider(InputProvider* provider);
}
