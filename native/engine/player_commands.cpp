#include "player_commands.h"

#include "ai_orders.h"
#include "sequences.h"
#include "text.h"

#include <string>

namespace Native
{
    using Steps::As, Steps::At, Steps::Is;

    namespace
    {
        // Two natives of the original for each: what scripts and keys call, and a function of the controller
        struct Command
        {
            const char16_t* name;
            const char16_t* asks = nullptr;                   // what the mind hears
            const char16_t* sets = nullptr;                   // a switch of the controller
            enum : uint8_t { kOn, kOff, kOther } to = kOn;
        };
        constexpr Command kCommands[] = {
            { u"ToggleFlashLight", u"ToggleFlashLight" },                           // 82B8E160, 82BF7D48
            { u"StartRun", nullptr, u"PressedRun" },                                // 82B8E180, 82BF7DC0
            { u"StopRun", nullptr, u"PressedRun", Command::kOff },                  // 82B8E1A0, 82BF7DD0
            { u"ToggleRun", nullptr, u"PressedRun", Command::kOther },              // 82B8E1C0, 82BF7DE0
            { u"Fire", u"Fire" },                                                   // 82B89FE0, 82BF7DF8
            { u"FireOrThrow", u"Fire" },                                            // 82B8E1E0, 82BF7E70
            { u"MeleePressed", u"Attack" },                                         // 82B8E200, 82BF7E80
            { u"MeleeReleased", u"AttackReleased" },                                // 82B8E220, 82BF7EF8
            { u"StartCombat", u"CombatStart" },                                     // 82B8E240, 82BF7F70
            { u"StopCombat", u"CombatStop" },                                       // 82B8E260, 82BF7FE8
            { u"StartStrafe", u"StartStrafe", u"PressedStrafe" },                   // 82B8E280, 82BF8060
            { u"StopStrafe", nullptr, u"PressedStrafe", Command::kOff },            // 82B8E2A0, 82BF80E8
            { u"StartBlock", u"StartBlock", u"PressedBlock" },                      // 82B8E2C0, 82BF80F8
            { u"StopBlock", nullptr, u"PressedBlock", Command::kOff },              // 82B8E2E0, 82BF8180
            { u"ThrowItem", u"Throw" },                                             // 82B8E300, 82BF8190
            { u"DropItem", u"Drop" },                                               // 82B8A558, 82BF8208
            { u"ThrowOrDropItem", u"ThrowOrDrop" },                                 // 82B8E320, 82BF8280
            { u"SwapWeapon", u"SwapWeapon" },                                       // 82B8E340, 82BF82F8
            { u"SwapLight", u"SwapLight" },                                         // 82B8E360, 82BF8358
            { u"UseMedikit", u"UseMedikit" },                                       // 82B8E380, 82BF83B8
            { u"TurnInCameraDirection", u"Turn" },                                  // 82B8E3A0, 82BF8418
            { u"CameraZoomStart", nullptr, u"PressedZoom" },                        // 82B8E3C0, 82BF8490
            { u"CameraZoomStop", nullptr, u"PressedZoom", Command::kOff },          // 82B8E3E0, 82BF84A0
            { u"ToggleCameraZoom", nullptr, u"PressedZoom", Command::kOther },      // 82B8E400, 82BF84B0
            { u"ToggleCameraReverting", nullptr, u"PressedCameraRevert", Command::kOther }, // 82B8E420, 82BF84C8
            { u"RevertCameraStart", nullptr, u"PressedCameraRevert" },              // 82B8ABF0, 82BF84E0
            { u"RevertCameraStop", nullptr, u"PressedCameraRevert", Command::kOff }, // 82B8E440, 82BF84F0
        };

        ScriptObject* CameraOf(ScriptMachine& m, ScriptObject& controller, const char16_t* kind) { return As(m, Field<ScriptObject*>(m, controller, u"PlayerCamera"), kind); }
        ScriptObject& BodyOf(ScriptMachine& m, ScriptObject& controller)
        {
            ScriptObject* const body = m.Use(Field<ScriptObject*>(m, controller, u"Pawn"));
            return body ? *body : throw ScriptError("a player without a body");
        }

        // Function 1244, 82BF7BB8: how much of the game is a film at the moment
        uint8_t FilmMode(ScriptMachine& m, ScriptObject& controller)
        {
            enum : uint8_t { kNone, kNoMoving, kNoLooking, kCamera, kCameraWithBars, kFilm };
            if (Field<bool>(m, controller, u"bCinematicMode"))
                return kFilm;
            if (ScriptObject* const camera = As(m, Field<ScriptObject*>(m, controller, u"ViewTarget"), u"Engine.CameraActor"))
                return Field<bool>(m, *camera, u"bConstrainAspectRatio") ? kCameraWithBars : kCamera;
            if (m.AskWith(controller, u"IsLookInputIgnored"))
                return kNoLooking;
            return m.AskWith(controller, u"IsMoveInputIgnored") ? kNoMoving : kNone; // 82C06330
        }

        // Function 1412, 82BF89F8: a camera that flies by itself, for the makers of the game; it begins where the usual one is
        void SwitchFlyingCamera(ScriptMachine& m, ScriptObject& controller)
        {
            ScriptObject* const camera = CameraOf(m, controller, u"SHGame.SHPlayerCamera");
            if (!camera)
                return;
            bool& on = Field<bool>(m, controller, u"bDebugCamera");
            Field<bool>(m, *camera, u"bDebugCamera") = on = !on;
            if (!on)
                return;
            const Members seen = Inside(m, *camera, u"CameraCache").Inside(u"POV");
            Field<Vector>(m, *camera, u"DebugCameraLocation") = seen.Get<Vector>(u"Location");
            Field<Rotator>(m, *camera, u"DebugCameraRotation") = seen.Get<Rotator>(u"Rotation");
            Field<float>(m, *camera, u"DebugCameraFOV") = seen.Get<float>(u"FOV");
            ScriptObject* const body = Field<ScriptObject*>(m, *m.Use(Field<ScriptObject*>(m, *camera, u"PCOwner")), u"Pawn");
            Field<Vector>(m, *camera, u"DebugCameraPawnLocation") = body ? Field<Vector>(m, *m.Use(body), u"Location") : Vector{};
        }

        bool IsInStartScreen(ScriptMachine& m, const EngineState& state) // 82BF90D0: the player is not signed in yet
        {
            for (ScriptObject* const one : state.subsystems) // 82A531F0
                if (one && Is(m, *one, u"OurGameFramework.OurSignInManager"))
                {
                    const uint8_t how = Field<uint8_t>(m, *one, u"SignInState");
                    return how >= 1 && how < 4;
                }
            return false;
        }
        bool IsInMainMenu(ScriptMachine& m, const EngineState& state) // 82ABD938
        {
            ScriptObject* const engine = As(m, state.engine, u"Engine.GameEngine");
            return engine && Folded(Inside(m, *engine, u"LastURL").Get<std::u16string>(u"Map")) == u"shmenu";
        }
    }

    void RegisterPlayerCommands(ScriptMachine& machine, EngineState& state)
    {
        for (const Command& command : kCommands)
            machine.Register(std::u16string(u"SHGame.SHPlayerController.") + command.name, [&state, &command](NativeCall& call) {
                if (command.asks)
                    PassOrder(call.machine, *call.self, InputRequest(call.machine, state, command.asks));
                if (command.sets)
                {
                    bool& pressed = Field<bool>(call.machine, *call.self, command.sets);
                    pressed = command.to == Command::kOn || (command.to == Command::kOther && !pressed);
                }
            });
        const auto add = [&](const char16_t* name, auto what) { machine.Register(std::u16string(u"SHGame.SHPlayerController.") + name, std::move(what)); };
        add(u"GetCinematicMode", [](NativeCall& call) { call.Return(FilmMode(call.machine, *call.self)); }); // 82B8DE50
        add(u"GetIncomingEvents", [](NativeCall& call) { CopyValue(*call.function.result, call.Result(), reinterpret_cast<const std::byte*>(&Field<ScriptArray>(call.machine, *call.self, u"m_IncomingEvents"))); }); // 82B8E510, 82BF7C98
        add(u"GetEdgeZAdjust", [](NativeCall& call) { call.Return(Vector{}); });                              // 82B8E590, 8267E1B0
        add(u"GetSearchStart", [](NativeCall& call) {                                                         // 82B8E628, 82C6D820: near the feet
            ScriptObject& body = BodyOf(call.machine, *call.self);
            Vector at = Field<Vector>(call.machine, body, u"Location");
            at.z -= Field<float>(call.machine, *call.machine.Use(Field<ScriptObject*>(call.machine, body, u"CylinderComponent")), u"CollisionHeight") * 0.95f;
            call.Return(at);
        });
        add(u"AbleToSearch", [](NativeCall& call) { call.Return(true); });                                    // 82B8E690, 82A84CA8
        add(u"GetSearchExtent", [](NativeCall& call) {                                                        // 82B8E6D8, 82C6D7E8, 824A5EB0
            ScriptMachine& m = call.machine;
            ScriptObject* const shape = As(m, Field<ScriptObject*>(m, BodyOf(m, *call.self), u"CollisionComponent"), u"Engine.CylinderComponent");
            if (!shape)
                throw NotWritten("the size of a player who is no cylinder");
            const float radius = Field<float>(m, *shape, u"CollisionRadius");
            call.Return(Vector{ radius, radius, Field<float>(m, *shape, u"CollisionHeight") });
        });
        add(u"GetMyBrainWrapper", [](NativeCall& call) { call.Return(Field<ScriptObject*>(call.machine, *call.self, u"m_BrainWrapper")); }); // 82B8E740, 830511C8
        add(u"GetSHPawn", [](NativeCall& call) { call.Return(As(call.machine, Field<ScriptObject*>(call.machine, *call.self, u"Pawn"), u"SHGame.SHPawn")); }); // 82B8E790, 82BF7CE0
        add(u"GetCurrentFOV", [](NativeCall& call) { // 82B8E7E0, 82BF7CE8
            ScriptMachine& m = call.machine;
            ScriptObject* const camera = m.Use(Field<ScriptObject*>(m, *call.self, u"PlayerCamera"));
            if (!camera)
                return call.Return(int32_t(Field<float>(m, *call.self, u"FOVAngle")));
            if (Field<bool>(m, *camera, u"bLockedFOV"))
                return call.Return(int32_t(Field<float>(m, *camera, u"LockedFOV")));
            call.Return(int32_t(Inside(m, *camera, u"CameraCache").Inside(u"POV").Get<float>(u"FOV")));
        });
        add(u"GetCrosshair", [](NativeCall& call) { call.Return(Field<ScriptObject*>(call.machine, *call.self, u"m_Crosshair")); }); // 82B8E828, 82BF7D40
        add(u"DebugCamera", [](NativeCall& call) { SwitchFlyingCamera(call.machine, *call.self); });                               // 82B8E8B8
        add(u"DebugCameraControl", [](NativeCall& call) {                                                                          // 82B8E8D8, 82BF8AD0
            if (ScriptObject* const camera = CameraOf(call.machine, *call.self, u"SHGame.SHPlayerCamera"))
            {
                bool& on = Field<bool>(call.machine, *call.self, u"bDebugCameraControl");
                Field<bool>(call.machine, *camera, u"bDebugCameraControl") = on = !on;
            }
        });
        add(u"DebugCameraLock", [](NativeCall& call) { // 82B8E8F8, 82BF8B28
            if (ScriptObject* const camera = CameraOf(call.machine, *call.self, u"SHGame.SHPlayerCamera"))
            {
                bool& on = Field<bool>(call.machine, *camera, u"bDebugCameraLock");
                on = !on;
            }
        });
        add(u"IsInMainMenu", [&state](NativeCall& call) { call.Return(IsInMainMenu(call.machine, state)); });         // 82B8E9A8, 82ABF080
        add(u"IsInStartScreen", [&state](NativeCall& call) { call.Return(IsInStartScreen(call.machine, state)); });   // 82B8EAD8, 82BF90D0
        add(u"SetExternalUIOpen", [&state](NativeCall& call) { state.console_menu_open = call.Get<bool>(0); });       // 82B8E9F0, 82BF91A8
        add(u"IsExternalUIOpen", [&state](NativeCall& call) { call.Return(state.console_menu_open || Field<bool>(call.machine, *call.self, u"bIsExternalUIOpen")); }); // 82B8EA90, 82BF91B8
    }
}
