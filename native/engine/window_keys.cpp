#include "window_keys.h"

#include "engine.h"
#include "input_rules.h"
#include "level_steps.h"
#include "player_keys.h"
#include "sequences.h"
#include "sign_in.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <utility>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("something that listens to keys is missing"); }

        struct Told
        {
            int32_t controller;
            ScriptName key;
            KeyEvent event; // Axis: a stick
            float amount, seconds;
            bool gamepad;
        };

        // The scripts' own functions for that, which some layers and the window may have. 82696AD0
        bool HeardByScript(ScriptMachine& m, ScriptObject& owner, const char16_t* variable, const Told& told)
        {
            std::vector<std::byte> answer;
            const auto fill = [&](const ScriptFunction& f, std::byte* values) {
                for (size_t i = 0; i < f.parameters.size(); i++)
                {
                    const auto& one = *f.parameters[i];
                    std::byte* const to = values + one.offset;
                    const auto put = [&](const auto& what) { std::memcpy(to, &what, sizeof(what)); };
                    if (i == 0 && one.type == VariableType::Int)
                        put(told.controller);
                    else if (i == 1 && one.type == VariableType::Name)
                        put(told.key);
                    else if (one.type == VariableType::Byte)
                        put(told.event);
                    else if (one.type == VariableType::Float)
                        put(i == 3 && told.event == KeyEvent::Axis ? told.seconds : told.amount);
                    else if (one.type == VariableType::Bool)
                        put(told.gamepad);
                    else
                        throw ScriptError("a function for keys with other parameters");
                }
            };
            return CallNamed(m, owner, Field<ScriptDelegate>(m, owner, variable), fill, {}, &answer) && !answer.empty() && answer[0] != std::byte{};
        }

        bool IsIn(const ScriptArray& list, ScriptName key) // 82323B70, 82A47AD0
        {
            const ScriptName* const first = reinterpret_cast<const ScriptName*>(list.data);
            return std::find(first, first + list.count, key) != first + list.count;
        }

        void NoteAssigned(ScriptMachine& m, EngineState& state, ScriptObject& layer, const Told& told) // 82A480D0
        {
            const Members wanted = Inside(m, layer, u"AssignData");
            if (wanted.Get<int32_t>(u"Gamepad") != -1 || !IsIn(wanted.Get<ScriptArray>(u"Keys"), told.key))
                return;
            wanted.Get<int32_t>(u"Gamepad") = told.controller;
            if (wanted.Get<bool>(u"bAutoFinish"))
                FinishAssigning(m, state, layer); // function 344
        }

        // 82A47C88, 82A47D38: the films, for every controller or while somebody still has to say which one is theirs
        bool HeardByFilms(ScriptMachine& m, EngineState& state, ScriptObject& layer, const Told& told)
        {
            const bool stick = told.event == KeyEvent::Axis;
            if (Is(m, layer, u"OurGameInput.OurInputGFxInteraction"))
            {
                if (stick || told.event == KeyEvent::Pressed)
                    NoteAssigned(m, state, layer, told);
                if (Field<bool>(m, layer, u"bUseOurInputSystem") && !Field<bool>(m, layer, u"bAllowAllControllers"))
                    return false;
                const ScriptArray& keys = Inside(m, layer, u"AssignData").Get<ScriptArray>(u"Keys");
                if (keys.count > 0 && !IsIn(keys, told.key))
                    return false;
            }
            return stick ? StickInFilms(m, state, told.controller, told.key, told.amount, told.gamepad) : KeyInInterface(m, state, layer, told.controller, told.key, told.event);
        }

        bool HeardByPlayers(ScriptMachine& m, EngineState& state, const Told& told); // 82697670, 82697790

        // Functions 292 and 296 of a layer
        bool HeardBy(ScriptMachine& m, EngineState& state, ScriptObject& layer, const Told& told)
        {
            const bool stick = told.event == KeyEvent::Axis;
            if (Is(m, layer, u"GFxUI.GFxInteraction"))
                return HeardByFilms(m, state, layer, told);
            if (Is(m, layer, u"Engine.PlayerManagerInteraction"))
                return HeardByPlayers(m, state, told);
            if (Is(m, layer, u"OurGameOnlineSubsystem.OurSignInInteraction"))
                return stick ? SignInWantsInput(m, layer) : KeyForSignIn(m, state, layer, told.controller, told.key, told.event == KeyEvent::Pressed);
            if (Is(m, layer, u"Engine.UIInteraction")) // 827C7C70
                return told.event == KeyEvent::Again && IsIn(Field<ScriptArray>(m, layer, u"SupportedDoubleClickKeys"), told.key);
            if (Is(m, layer, u"Engine.PlayerInput"))
                return stick ? StickForPlayer(m, state, layer, told.controller, told.key, told.amount, told.seconds, told.gamepad)
                             : KeyForPlayer(m, state, layer, told.controller, told.key, told.event, told.amount, told.gamepad);
            return false; // 82882AD0
        }

        bool HeardByOne(ScriptMachine& m, EngineState& state, ScriptArray& all, const Told& told)
        {
            for (int32_t i = 0; i < all.count; i++) // some of them change the list
            {
                ScriptObject& layer = Needed(m.Use(At(all, i)));
                if (HeardByScript(m, layer, told.event == KeyEvent::Axis ? u"__OnReceivedNativeInputAxis__Delegate" : u"__OnReceivedNativeInputKey__Delegate", told) || HeardBy(m, state, layer, told))
                    return true;
            }
            return false;
        }

        bool HeardByPlayers(ScriptMachine& m, EngineState& state, const Told& told)
        {
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            for (int32_t i = 0; i < players.count; i++) // 827C7B10
            {
                ScriptObject* const player = m.Use(At(players, i));
                if (!player || Field<int32_t>(m, *player, u"ControllerId") != told.controller)
                    continue;
                ScriptObject* const controller = m.Use(Field<ScriptObject*>(m, *player, u"Actor"));
                return controller && HeardByOne(m, state, Field<ScriptArray>(m, *controller, u"Interactions"), told);
            }
            return false;
        }

        bool HeardInWindow(ScriptMachine& m, EngineState& state, const Told& told)
        {
            ScriptObject* const window = m.Use(Field<ScriptObject*>(m, *state.engine, u"GameViewport"));
            if (!window)
                return false;
            return HeardByScript(m, *window, told.event == KeyEvent::Axis ? u"__HandleInputAxis__Delegate" : u"__HandleInputKey__Delegate", told) ||
                   HeardByOne(m, state, Field<ScriptArray>(m, *window, u"GlobalInteractions"), told);
        }
    }

    bool KeyInWindow(ScriptMachine& m, EngineState& state, int32_t controller, ScriptName key, KeyEvent event, float amount, bool gamepad)
    {
        const auto& films = state.loading_films; // a film over the whole screen may end with a key. 82A0ACC0
        if (films.plays && films.plays() && films.key && films.key(key, event == KeyEvent::Pressed))
            return true;
        return HeardInWindow(m, state, { controller, key, event, amount, 0.0f, gamepad });
    }

    bool StickInWindow(ScriptMachine& m, EngineState& state, int32_t controller, ScriptName axis, float amount, float seconds, bool gamepad)
    {
        return HeardInWindow(m, state, { controller, axis, KeyEvent::Axis, amount, seconds, gamepad });
    }

    void FinishAssigning(ScriptMachine& m, EngineState& state, ScriptObject& interaction)
    {
        const Members wanted = Inside(m, interaction, u"AssignData");
        const int32_t number = wanted.Get<int32_t>(u"Player"), gamepad = wanted.Get<int32_t>(u"Gamepad");
        const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
        if (ScriptObject* const player = players.count > number ? m.Use(At(players, number)) : nullptr)
        {
            if (ScriptObject* const controller = FirstPlayer(m, state))
                if (ScriptObject* const input = As(m, Field<ScriptObject*>(m, *controller, u"PlayerInput"), u"Engine.PlayerInput"))
                    LetGoOfKeys(m, state, *input); // its function 316
            m.Tell(interaction, u"AssignControllerToPlayer", player, gamepad);
        }
        wanted.Get<int32_t>(u"Player") = wanted.Get<int32_t>(u"Gamepad") = -1, wanted.Get<bool>(u"bAutoFinish") = false;
        ResizeArray(wanted.ElementOf(u"Keys"), wanted.Get<ScriptArray>(u"Keys"), 0);
        Field<bool>(m, interaction, u"bAllowAllControllers") = false;
    }

    void Gamepads::TellKey(ScriptMachine& m, EngineState& state, size_t key, size_t pad, const char16_t* name, uint8_t amount, double now) // 829D7BC0
    {
        constexpr uint8_t kPressedFrom = 31;
        const bool was = std::exchange(m_amounts[pad][key], amount) >= kPressedFrom, is = amount >= kPressedFrom;
        double& again = m_again[pad][key];
        if ((!was && !is) || (was && is && again > now))
            return;
        // Of XeDrv.XenonClient, whose class is in no package: in memory it has these. Those of the settings, 0.2 and 0.1, are for Engine.Client.
        constexpr double kFirstAgain = 0.3f, kNextAgain = 0.1f;
        const KeyEvent event = was && is ? KeyEvent::Again : is ? KeyEvent::Pressed : KeyEvent::Released;
        KeyInWindow(m, state, int32_t(pad), m.NameFrom(name), event, float(amount) * (1.0f / 255), true);
        if (event != KeyEvent::Released)
            again = now + (event == KeyEvent::Pressed ? kFirstAgain : kNextAgain);
    }

    void Gamepads::Tell(ScriptMachine& m, EngineState& state, const std::array<Gamepad, kCount>& pads, float seconds, double now)
    {
        struct Key
        {
            uint16_t button;
            const char16_t* name;
        };
        static constexpr Key kButtons[] = {
            { Gamepad::LeftStick, u"XboxTypeS_LeftThumbstick" }, { Gamepad::RightStick, u"XboxTypeS_RightThumbstick" }, { Gamepad::Back, u"XboxTypeS_Back" }, { Gamepad::Start, u"XboxTypeS_Start" },
            { Gamepad::Up, u"XboxTypeS_DPad_Up" }, { Gamepad::Down, u"XboxTypeS_DPad_Down" }, { Gamepad::Left, u"XboxTypeS_DPad_Left" }, { Gamepad::Right, u"XboxTypeS_DPad_Right" },
            { Gamepad::A, u"XboxTypeS_A" }, { Gamepad::B, u"XboxTypeS_B" }, { Gamepad::X, u"XboxTypeS_X" }, { Gamepad::Y, u"XboxTypeS_Y" },
            { Gamepad::LeftShoulder, u"XboxTypeS_LeftShoulder" }, { Gamepad::RightShoulder, u"XboxTypeS_RightShoulder" }, { Gamepad::Big, u"XboxTypeS_BigButton" },
        };
        static_assert(std::size(kButtons) + 2 == kKeys);
        for (size_t pad = 0; pad < pads.size(); pad++)
        {
            Gamepad one = pads[pad];
            if (!one.there)
                continue; // what was held then stays so until it is there again
            if (one.guitar)
                one.triggers = {};
            TellKey(m, state, 0, pad, u"XboxTypeS_LeftTrigger", one.triggers[0], now);
            TellKey(m, state, 1, pad, u"XboxTypeS_RightTrigger", one.triggers[1], now);
            for (size_t i = 0; i < std::size(kButtons); i++)
                TellKey(m, state, i + 2, pad, kButtons[i].name, one.buttons & kButtons[i].button ? 255 : 0, now);
            const auto stick = [&](const char16_t* name, float amount) { StickInWindow(m, state, int32_t(pad), m.NameFrom(name), amount, seconds, true); };
            constexpr float kStick = 1.0f / 32768, kTrigger = 1.0f / 255; // 82128CB8, 82128A1C
            stick(u"XboxTypeS_LeftX", float(one.left[0]) * kStick), stick(u"XboxTypeS_LeftY", float(one.left[1]) * kStick);
            stick(u"XboxTypeS_RightX", float(one.right[0]) * kStick), stick(u"XboxTypeS_RightY", float(-int32_t(one.right[1])) * kStick);
            stick(u"XboxTypeS_LeftTriggerAxis", float(one.triggers[0]) * kTrigger), stick(u"XboxTypeS_RightTriggerAxis", float(one.triggers[1]) * kTrigger);
        }
    }
}
