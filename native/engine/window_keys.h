#pragma once
// What is pressed and moved on the players' gamepads, and how the game's window hands that on: to its layers one after the other, until one takes it
// (the FViewportClient of Engine.GameViewportClient, 82697B60 and 82697D38).

#include "interface_films.h"

#include <array>

namespace Native
{
    // A key of a player's gamepad, or of the keyboard if it is no `gamepad`. Whether anybody took it
    bool KeyInWindow(ScriptMachine& m, EngineState& state, int32_t controller, ScriptName key, KeyEvent event, float amount, bool gamepad);
    bool StickInWindow(ScriptMachine& m, EngineState& state, int32_t controller, ScriptName axis, float amount, float seconds, bool gamepad);
    void FinishAssigning(ScriptMachine& m, EngineState& state, ScriptObject& interaction); // 82A47FC0: the controller that was used belongs to the player from now on

    // One gamepad as the platform reads it
    struct Gamepad
    {
        enum Button : uint16_t { Up = 0x1, Down = 0x2, Left = 0x4, Right = 0x8, Start = 0x10, Back = 0x20, LeftStick = 0x40, RightStick = 0x80, LeftShoulder = 0x100, RightShoulder = 0x200, Big = 0x800, A = 0x1000, B = 0x2000, X = 0x4000, Y = 0x8000 };
        bool there = false;
        bool guitar = false; // its triggers are something else
        uint16_t buttons = 0;
        std::array<uint8_t, 2> triggers{};
        std::array<int16_t, 2> left{}, right{};
        bool operator==(const Gamepad&) const = default;
    };
    class Gamepads
    {
    public:
        static constexpr size_t kCount = 4, kKeys = 17;
        // 829D7DB0: tells the window what is different, what is still held, and where the sticks are. `now` in seconds
        // `turned`: how many degrees to the right and up the first player turned the view by something that isn't a stick (not of the original)
        void Tell(ScriptMachine& m, EngineState& state, const std::array<Gamepad, kCount>& pads, float seconds, double now, const std::array<float, 2>& turned = {});
        using Shaking = std::array<uint16_t, 2>; // how fast the left motor and the right one turn
        const std::array<Shaking, kCount>& Shakes() const { return m_shakes; }

    private:
        void TellKey(ScriptMachine& m, EngineState& state, size_t key, size_t pad, const char16_t* name, uint8_t amount, double now);
        std::array<std::array<uint8_t, kKeys>, kCount> m_amounts{};
        std::array<std::array<double, kKeys>, kCount> m_again{};
        std::array<Shaking, kCount> m_shakes{};
    };
    Gamepads::Shaking ShakingOf(ScriptMachine& m, ScriptObject& manager, float seconds); // 829D8448: of an Engine.ForceFeedbackManager, after so long
}
