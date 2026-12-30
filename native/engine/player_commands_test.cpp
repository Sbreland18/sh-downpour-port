// What the commands of the player's keys do, and what scripts ask the player. On small packages made here (no game data). The comparison with the original
// is native/parity/script_test.cpp, --only SHPlayerController.

#include "player_commands.h"

#include "engine.h"
#include "test_words.h"

#include <cstdio>
#include <cstring>
#include <exception>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual(), words.Structure("URL", "text: Map"), words.Structure("TPOV", "Vector: Location Rotator: Rotation real: FOV"), words.Structure("TCameraCache", "TPOV: POV");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer name: Name", root);
        const int32_t actor = cls("Actor", root, "Vector: Location one: CollisionComponent");
        cls("CylinderComponent", root, "real: CollisionRadius CollisionHeight"), cls("GameEngine", root, "URL: LastURL"), cls("CameraActor", actor, "flag: bConstrainAspectRatio");
        cls("Camera", actor, "one: PCOwner flag: bLockedFOV real: LockedFOV TCameraCache: CameraCache");
        cls("Pawn", actor, "one: Controller CylinderComponent");
        const auto says = [](const char* native) { return [native](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Do(Op::VirtualFunction), c.maker.PutName(c.bytes, native), c.Do(Op::EndOfParameters); }; };
        With(m, build, words, "PlayerController", actor, "one: Pawn PlayerCamera ViewTarget flag: bCinematicMode bIsExternalUIOpen real: FOVAngle",
             { { "IsLookInputIgnored", "", "flag: ReturnValue", false, says("NoLook"), false }, { "NoLook", "", "flag: ReturnValue" }, { "IsMoveInputIgnored", "", "flag: ReturnValue", false, says("NoMove"), false }, { "NoMove", "", "flag: ReturnValue" } });
        return m.Finish();
    }
    std::vector<uint8_t> Framework()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        t.Class("OurSignInManager", t.anything, { Byte("SignInState") });
        return m.Finish();
    }
    const char* const kCommands[] = { "ToggleFlashLight", "StartRun", "StopRun", "ToggleRun", "Fire", "FireOrThrow", "MeleePressed", "MeleeReleased", "StartCombat", "StopCombat", "StartStrafe", "StopStrafe", "StartBlock", "StopBlock", "ThrowItem", "DropItem",
        "ThrowOrDropItem", "SwapWeapon", "SwapLight", "UseMedikit", "TurnInCameraDirection", "CameraZoomStart", "CameraZoomStop", "ToggleCameraZoom", "ToggleCameraReverting", "RevertCameraStart", "RevertCameraStop", "DebugCamera", "DebugCameraControl", "DebugCameraLock" };
    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.structures["Vector"] = m.Import("Engine", "Vector"), words.structures["Rotator"] = m.Import("Engine", "Rotator");
        t.Class("SHAIServiceRequestInput", t.anything, words("name: m_ID text: m_Detail one: m_ContextDependentVariable byte: m_Status"));
        t.Class("SHPawn", m.Import("Engine", "Pawn"), {}), t.Class("SHSignInManager", m.Import("OurGameOnlineSubsystem", "OurSignInManager"), {});
        t.Class("SHPlayerCamera", m.Import("Engine", "Camera"), words("flag: bDebugCamera bDebugCameraControl bDebugCameraLock Vector: DebugCameraLocation DebugCameraPawnLocation Rotator: DebugCameraRotation real: DebugCameraFOV"));
        std::vector<Task> tasks;
        for (const char* const name : kCommands)
            tasks.push_back({ name, "", "" });
        for (const char* const name : { "AbleToSearch", "IsInMainMenu", "IsInStartScreen", "IsExternalUIOpen" })
            tasks.push_back({ name, "", "flag: ReturnValue" });
        for (const char* const name : { "GetMyBrainWrapper", "GetSHPawn", "GetCrosshair" })
            tasks.push_back({ name, "", "one: ReturnValue" });
        for (const char* const name : { "GetSearchStart", "GetSearchExtent" })
            tasks.push_back({ name, "", "Vector: ReturnValue" });
        tasks.push_back({ "GetEdgeZAdjust", "one: Edge", "Vector: ReturnValue" }), tasks.push_back({ "GetCurrentFOV", "", "whole: ReturnValue" }), tasks.push_back({ "GetCinematicMode", "", "byte: ReturnValue" });
        tasks.push_back({ "SetExternalUIOpen", "flag: Open", "" }), tasks.push_back({ "GetIncomingEvents", "", "names: ReturnValue" });
        With(m, build, words, "SHPlayerController", m.Import("Engine", "PlayerController"),
             "flag: PressedZoom PressedCameraRevert PressedStrafe PressedRun PressedBlock bDebugCamera bDebugCameraControl one: m_BrainWrapper m_Crosshair names: m_IncomingEvents", tasks);
        return m.Finish();
    }

    struct Test
    {
        ScriptProgram& program;
        ObjectWorld world{ program };
        ScriptMachine m{ program, world };
        EngineState state;
        int made = 0;
        bool no_look = false, no_move = false;
        ScriptObject &engine = make(u"Engine.GameEngine"), &player = make(u"SHGame.SHPlayerController"), &body = make(u"SHGame.SHPawn"), &camera = make(u"SHGame.SHPlayerCamera"), &shape = make(u"Engine.CylinderComponent");

        template <typename T> T& in(ScriptObject& o, const char16_t* n) { return Field<T>(m, o, n); }
        ScriptObject& make(const std::u16string& cls)
        {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(cls), u"Town.thing" + std::u16string(number.begin(), number.end()) + u"x");
        }
        void run(const char16_t* name, uint32_t given = 0, void* answer = nullptr)
        {
            std::byte block[64] = {};
            std::memcpy(block, &given, sizeof given);
            m.Call(player, *m.FindFunction(player, m.NameFrom(name)), block, reinterpret_cast<std::byte*>(answer));
        }
        template <typename T> T ask(const char16_t* name)
        {
            T answer{};
            run(name, 0, &answer);
            return answer;
        }
        bool yes(const char16_t* name) { return in<bool>(player, name); }
        // What the player's mind was asked for last, which has no mind to hear it
        std::u16string asked()
        {
            ScriptObject* told = nullptr;
            for (const ScriptObject& o : world.Made())
                if (o.type->id == program.Find(u"SHGame.SHAIServiceRequestInput"))
                    told = const_cast<ScriptObject*>(&o);
            if (!told || Field<uint8_t>(m, *told, u"m_Status") != 2)
                return u"nothing";
            return world.Names().Text(Field<ScriptName>(m, *told, u"m_ID"));
        }
        template <typename F> bool refused(const F& what)
        {
            try
            {
                what();
            }
            catch (const std::exception&) // NotWritten or ScriptError
            {
                return true;
            }
            return false;
        }

        explicit Test(ScriptProgram& p) : program(p)
        {
            RegisterPlayerCommands(m, state);
            m.Register(u"Engine.PlayerController.NoLook", [this](NativeCall& c) { c.Return(no_look); }), m.Register(u"Engine.PlayerController.NoMove", [this](NativeCall& c) { c.Return(no_move); });
            state.engine = &engine, state.subsystems = { nullptr, &shape };
            in<ScriptObject*>(player, u"Pawn") = &body, in<ScriptObject*>(player, u"PlayerCamera") = &camera, in<ScriptObject*>(camera, u"PCOwner") = &player;
            in<ScriptObject*>(body, u"CylinderComponent") = in<ScriptObject*>(body, u"CollisionComponent") = &shape, in<Vector>(body, u"Location") = { 1, 2, 300 };
            in<float>(shape, u"CollisionRadius") = 20, in<float>(shape, u"CollisionHeight") = 100;
        }
    };

    void Commands(Test& t)
    {
        for (const auto& [command, what] : { std::pair{ u"ToggleFlashLight", u"ToggleFlashLight" }, std::pair{ u"Fire", u"Fire" }, std::pair{ u"MeleePressed", u"Attack" }, std::pair{ u"FireOrThrow", u"Fire" }, std::pair{ u"MeleeReleased", u"AttackReleased" }, std::pair{ u"StartCombat", u"CombatStart" }, std::pair{ u"StopCombat", u"CombatStop" }, std::pair{ u"ThrowItem", u"Throw" }, std::pair{ u"DropItem", u"Drop" },
                 std::pair{ u"ThrowOrDropItem", u"ThrowOrDrop" }, std::pair{ u"SwapWeapon", u"SwapWeapon" }, std::pair{ u"SwapLight", u"SwapLight" }, std::pair{ u"UseMedikit", u"UseMedikit" }, std::pair{ u"TurnInCameraDirection", u"Turn" } })
            t.run(command), Expect(t.asked() == what, "the mind hears what the player wants");
        t.run(u"StartStrafe");
        Expect(t.asked() == u"StartStrafe" && t.yes(u"PressedStrafe"), "or that they walk sideways"), t.run(u"StopStrafe"), t.run(u"StartBlock");
        Expect(t.asked() == u"StartBlock" && t.yes(u"PressedBlock") && !t.yes(u"PressedStrafe"), "or cover themselves"), t.run(u"StopBlock");
        Expect(!t.yes(u"PressedBlock") && t.asked() == u"StartBlock", "it is not told when that ends");
        for (const auto& [on, off, other, what] : { std::tuple{ u"StartRun", u"StopRun", u"ToggleRun", u"PressedRun" }, std::tuple{ u"CameraZoomStart", u"CameraZoomStop", u"ToggleCameraZoom", u"PressedZoom" }, std::tuple{ u"RevertCameraStart", u"RevertCameraStop", u"ToggleCameraReverting", u"PressedCameraRevert" } })
        {
            t.run(on), t.run(on);
            const bool was = t.yes(what);
            t.run(off), t.run(off);
            const bool is = t.yes(what);
            t.run(other);
            const bool now = t.yes(what);
            t.run(other), Expect(was && !is && now && !t.yes(what), "a switch goes on, off, and to the other side");
        }
    }

    void Questions(Test& t)
    {
        const auto mode = [&] { return int(t.ask<uint8_t>(u"GetCinematicMode")); };
        Expect(mode() == 0, "usually the game is no film"), t.no_move = true;
        Expect(mode() == 1, "the player cannot walk"), t.no_look = true;
        Expect(mode() == 2, "or not look around");
        ScriptObject& other = t.make(u"Engine.CameraActor");
        t.in<ScriptObject*>(t.player, u"ViewTarget") = &other;
        Expect(mode() == 3, "or looks through another camera"), t.in<bool>(other, u"bConstrainAspectRatio") = true;
        Expect(mode() == 4, "with bars"), t.in<bool>(t.player, u"bCinematicMode") = true;
        Expect(mode() == 5, "or it is one");

        t.in<float>(t.player, u"FOVAngle") = 90.7f, t.in<float>(t.camera, u"LockedFOV") = 70.9f, Inside(t.m, t.camera, u"CameraCache").Inside(u"POV").Get<float>(u"FOV") = 65.5f;
        Expect(t.ask<int32_t>(u"GetCurrentFOV") == 65, "how wide the camera sees"), t.in<bool>(t.camera, u"bLockedFOV") = true;
        Expect(t.ask<int32_t>(u"GetCurrentFOV") == 70, "if that is fixed"), t.in<ScriptObject*>(t.player, u"PlayerCamera") = nullptr;
        Expect(t.ask<int32_t>(u"GetCurrentFOV") == 90, "or without one");

        const Vector from = t.ask<Vector>(u"GetSearchStart"), size = t.ask<Vector>(u"GetSearchExtent"), edge = t.ask<Vector>(u"GetEdgeZAdjust");
        Expect(from.x == 1 && from.y == 2 && from.z == 205 && size.x == 20 && size.y == 20 && size.z == 100 && edge.z == 0 && t.ask<uint32_t>(u"AbleToSearch"), "where they search for things");
        t.in<ScriptObject*>(t.body, u"CollisionComponent") = &t.engine;
        Expect(t.refused([&] { t.ask<Vector>(u"GetSearchExtent"); }), "another shape is not written");
        t.in<ScriptObject*>(t.player, u"m_BrainWrapper") = &t.shape, t.in<ScriptObject*>(t.player, u"m_Crosshair") = &t.engine;
        Expect(t.ask<ScriptObject*>(u"GetSHPawn") == &t.body && t.ask<ScriptObject*>(u"GetMyBrainWrapper") == &t.shape && t.ask<ScriptObject*>(u"GetCrosshair") == &t.engine, "their body, mind and crosshair");
        t.in<ScriptObject*>(t.player, u"Pawn") = nullptr;
        Expect(!t.ask<ScriptObject*>(u"GetSHPawn") && t.refused([&] { t.ask<Vector>(u"GetSearchStart"); }), "or no body");
        ScriptArray& events = t.in<ScriptArray>(t.player, u"m_IncomingEvents");
        ResizeArray(ElementOf(t.m, t.player, u"m_IncomingEvents"), events, 2), reinterpret_cast<ScriptName*>(events.data)[1] = t.m.NameFrom(u"Hit");
        ScriptArray copy;
        t.run(u"GetIncomingEvents", 0, &copy);
        Expect(copy.count == 2 && copy.data != events.data && reinterpret_cast<ScriptName*>(copy.data)[1] == t.m.NameFrom(u"Hit"), "what comes to them, as a list of its own");
        DestroyValue(*t.m.FindFunction(t.player, t.m.NameFrom(u"GetIncomingEvents"))->result, reinterpret_cast<std::byte*>(&copy));

        const auto yes = [&](const char16_t* name) { return t.ask<uint32_t>(name) != 0; };
        std::u16string& map = Inside(t.m, t.engine, u"LastURL").Get<std::u16string>(u"Map");
        Expect(!yes(u"IsInMainMenu"), "in no level"), map = u"shmenu";
        Expect(yes(u"IsInMainMenu"), "in the menu"), map = u"SHMenu2";
        Expect(!yes(u"IsInMainMenu"), "in another level"), t.state.engine = nullptr;
        Expect(!yes(u"IsInMainMenu") && !yes(u"IsInStartScreen"), "without a game");
        ScriptObject& who = t.make(u"SHGame.SHSignInManager");
        t.state.subsystems.push_back(&who);
        std::string all;
        for (uint8_t how = 0; how < 6; how++)
            t.in<uint8_t>(who, u"SignInState") = how, all += yes(u"IsInStartScreen") ? '1' : '0';
        Expect(all == "011100", "or before somebody has signed in");
        Expect(!yes(u"IsExternalUIOpen"), "nothing else over the game"), t.run(u"SetExternalUIOpen", 1);
        Expect(yes(u"IsExternalUIOpen") && t.state.console_menu_open, "or something of the console"), t.run(u"SetExternalUIOpen", 0), t.in<bool>(t.player, u"bIsExternalUIOpen") = true;
        Expect(yes(u"IsExternalUIOpen") && !t.state.console_menu_open, "or as the player says");
    }

    void Flying(Test& t)
    {
        const Members view = Inside(t.m, t.camera, u"CameraCache").Inside(u"POV");
        view.Get<Vector>(u"Location") = { 7, 8, 9 }, view.Get<Rotator>(u"Rotation") = { 1, 2, 3 }, view.Get<float>(u"FOV") = 65;
        const auto on = [&](const char16_t* n) { return t.in<bool>(t.camera, n); };
        t.run(u"DebugCamera");
        Expect(on(u"bDebugCamera") && t.yes(u"bDebugCamera") && t.in<Vector>(t.camera, u"DebugCameraLocation").y == 8 && t.in<Rotator>(t.camera, u"DebugCameraRotation").yaw == 2 && t.in<float>(t.camera, u"DebugCameraFOV") == 65 &&
                   t.in<Vector>(t.camera, u"DebugCameraPawnLocation").z == 300, "a camera that flies begins where the player's is");
        view.Get<float>(u"FOV") = 80, t.run(u"DebugCamera");
        Expect(!on(u"bDebugCamera") && t.in<float>(t.camera, u"DebugCameraFOV") == 65, "and ends"), t.in<ScriptObject*>(t.player, u"Pawn") = nullptr, t.run(u"DebugCamera");
        Expect(on(u"bDebugCamera") && t.in<Vector>(t.camera, u"DebugCameraPawnLocation").z == 0, "for nobody too"), t.run(u"DebugCameraControl"), t.run(u"DebugCameraLock");
        Expect(on(u"bDebugCameraControl") && t.yes(u"bDebugCameraControl") && on(u"bDebugCameraLock"), "the sticks move it, or nothing"), t.run(u"DebugCameraControl"), t.run(u"DebugCameraLock");
        Expect(!on(u"bDebugCameraControl") && !on(u"bDebugCameraLock"), "or not"), t.in<ScriptObject*>(t.player, u"PlayerCamera") = nullptr;
        t.run(u"DebugCamera"), t.run(u"DebugCameraControl"), t.run(u"DebugCameraLock");
        Expect(t.yes(u"bDebugCamera") && !t.yes(u"bDebugCameraControl"), "without a camera nothing changes");
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameOnlineSubsystem", Framework() }, std::pair{ u"SHGame", Game() } })
    {
        auto package = Package::Parse(bytes, error);
        if (!package || !program.Add(name, std::move(*package), error))
        {
            std::printf("FAIL: %s\n", error.c_str());
            return 1;
        }
    }
    for (const auto part : { Commands, Questions, Flying })
        try
        {
            Test test(program);
            part(test);
        }
        catch (const std::exception& e)
        {
            Expect(false, e.what());
        }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}
