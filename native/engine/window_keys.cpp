#include "window_keys.h"

#include "engine.h"
#include "input_rules.h"
#include "level_steps.h"
#include "player_keys.h"
#include "sequences.h"
#include "sign_in.h"

#include <algorithm>
#include <cmath>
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

        ScriptObject* ShakerOf(ScriptMachine& m, EngineState& state, int32_t controller) // 82698068
        {
            const ScriptObject* const window = m.Use(Field<ScriptObject*>(m, *state.engine, u"GameViewport"));
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            for (int32_t i = 0; window && i < players.count; i++)
                if (ScriptObject& player = Needed(m.Use(At(players, i))); Field<ScriptObject*>(m, player, u"ViewportClient") == window && Field<int32_t>(m, player, u"ControllerId") == controller)
                {
                    ScriptObject* const mind = m.Use(Field<ScriptObject*>(m, player, u"Actor"));
                    return mind ? m.Use(Field<ScriptObject*>(m, *mind, u"ForceFeedbackManager")) : nullptr;
                }
            return nullptr;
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

    Gamepads::Shaking ShakingOf(ScriptMachine& m, ScriptObject& manager, float seconds)
    {
        ScriptObject* const wave = m.Use(Field<ScriptObject*>(m, manager, u"FFWaveform"));
        if (!wave || Field<bool>(m, manager, u"bIsPaused"))
            return {};
        // 825B2C30: how far it is
        const ScriptArray& samples = Field<ScriptArray>(m, *wave, u"Samples");
        int32_t& at = Field<int32_t>(m, manager, u"CurrentSample");
        float& elapsed = Field<float>(m, manager, u"ElapsedTime");
        const auto sample = [&] { return at >= 0 && at < samples.count ? InList(m, *wave, u"Samples", samples, at) : throw ScriptError("a way to shake without that step"); };
        elapsed = seconds + elapsed;
        if (const float lasts = sample().Get<float>(u"Duration"); !(elapsed < lasts))
        {
            elapsed -= lasts;
            if (++at == samples.count)
            {
                if (!Field<bool>(m, *wave, u"bIsLooping"))
                    return Field<ScriptObject*>(m, manager, u"FFWaveform") = nullptr, Gamepads::Shaking{};
                at = 0, elapsed = 0.0f;
            }
        }

        float much = Field<float>(m, manager, u"ScaleAllWaveformsBy");
        ScriptObject* const source = m.Use(Field<ScriptObject*>(m, manager, u"WaveformInstigator"));
        if (const float most = Field<float>(m, *wave, u"MaxWaveformDistance"); source && most > 0.0f)
        {
            if (!(much > 0.0f))
                return {};
            if (ScriptObject* const mind = As(m, Field<ScriptObject*>(m, manager, u"Outer"), u"Engine.PlayerController"))
            {
                ScriptObject* const body = m.Use(Field<ScriptObject*>(m, *mind, u"Pawn"));
                const Vector &here = Field<Vector>(m, body ? *body : *mind, u"Location"), &there = Field<Vector>(m, *source, u"Location");
                const float start = Field<float>(m, *wave, u"WaveformFalloffStartDistance"), full = start * start;
                const float x = there.x - here.x, y = there.y - here.y, z = there.z - here.z;
                if (const float far = MulAdd(x, x, MulAdd(z, z, y * y)); far > full)
                    much = std::clamp(1.0f - (far - full) / MulAdd(most, most, -full), 0.0f, 1.0f) * much;
            }
        }
        if (!(much > 0.0f))
            return {};

        // 829D8690. The three that follow a wave go by this turn's length, where the time that has passed was certainly meant
        const Members now = sample();
        const float part = elapsed / now.Get<float>(u"Duration"), step = seconds / now.Get<float>(u"Duration");
        constexpr double kPi = 3.141592653589793;
        const auto speed = [&](uint8_t strength, uint8_t way) -> uint16_t {
            constexpr int32_t kFull = 655;
            const auto whole = [](float amount) { return uint16_t(int64_t(amount)); };
            const auto by = [&](float amount) { return whole(amount * float(strength) * float(kFull)); };
            const auto wave_at = [](double turn) { return float(std::sin(double(float(turn)))); };
            switch (way)
            {
            case 0: return uint16_t(strength * kFull);
            case 1: return by(part);
            case 2: return by(1.0f - part);
            case 3: return by(wave_at(double(step) * (kPi / 2)));
            case 4: return by(wave_at((double(step) + 1.0) * (kPi / 2)));
            case 5: return by(wave_at(double(step) * kPi));
            case 6: return whole(float(m.random.Next()) * 0x1.0002p-15f * float(strength * kFull)); // 8230EFF8
            default: return 0;
            }
        };
        const auto left = speed(now.Get<uint8_t>(u"LeftAmplitude"), now.Get<uint8_t>(u"LeftFunction")), right = speed(now.Get<uint8_t>(u"RightAmplitude"), now.Get<uint8_t>(u"RightFunction"));
        const auto scaled = [&](uint16_t motor) { return uint16_t(int64_t(float(motor) * much)); };
        return { scaled(left), scaled(right) };
    }

    void Gamepads::Tell(ScriptMachine& m, EngineState& state, const std::array<Gamepad, kCount>& pads, float seconds, double now, const std::array<float, 2>& turned)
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
            if (pad == 0)
            {
                // As the playable port does (patches/downpour/mouse_aim.cpp): so far out that the camera turns by that much in this time, beyond the part of a stick that does
                // nothing, and by the one unit of an angle that is lost when it is rounded
                const auto turn = [&](const char16_t* name, float degrees, float each_second) {
                    if (degrees != 0 && seconds > 0)
                        stick(name, std::copysign((std::fabs(degrees) + 360.0f / 65536) / (each_second * seconds) + 0.2f, degrees));
                };
                turn(u"XboxTypeS_RightX", turned[0], 205.0f), turn(u"XboxTypeS_RightY", -turned[1], 174.0f);
            }
            if (ScriptObject* const manager = ShakerOf(m, state, int32_t(pad)))
                m_shakes[pad] = ShakingOf(m, *manager, seconds); // 829D8408
        }
    }
}
