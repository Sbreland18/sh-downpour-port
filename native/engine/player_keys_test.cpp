// The player's keys and sticks: which layer hears them, the commands that they give, and rules about what is pressed. On small packages made here (no game
// data). The comparison with the original is native/parity/script_test.cpp.

#include "player_keys.h"

#include "engine.h"
#include "input_rules.h"
#include "key_settings.h"
#include "sequences.h"
#include "settings_files.h"
#include "test_words.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <string>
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
        words.Usual(), words.Structure("Pointer", "whole: Dummy");
        words.Structure("KeyBinding", "name: Name text: Command flag: Control Shift Alt bForDebugOnly bForceCheckState");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer name: Name", root);
        const int32_t actor = cls("Actor", root, "flag: bDeleteMe");
        cls("WorldInfo", actor, "one: Game ControllerList real: TimeSeconds"), cls("GameInfo", actor, "");
        cls("LocalPlayer", root, "one: Actor ViewportClient whole: ControllerId"), cls("GameEngine", root, "things: GamePlayers one: GameViewport"), cls("GameViewportClient", root, "one: ViewportConsole");
        With(m, build, words, "Console", root, "", { { "OutputText", "text: Text", "" } });
        const int32_t controller = cls("Controller", actor, "one: Pawn NextController");
        cls("PlayerController", controller, "one: Player PlayerInput myHUD CheatManager flag: bCinematicMode things: Interactions");
        With(m, build, words, "Pawn", actor, "one: InvManager Weapon button: bBodys", { { "Body", "", "", true, nullptr, true, true } });
        return m.Finish();
    }

    // An event in script code that gives back what a function in C++ says
    std::function<void(Code&, const std::vector<Member>&)> Asks(const char* native)
    {
        return [native](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Do(Op::VirtualFunction), c.maker.PutName(c.bytes, native), c.Do(Op::EndOfParameters); };
    }
    std::function<void(Code&, const std::vector<Member>&)> Says(const char* native)
    {
        return [native](Code& c, const std::vector<Member>&) { c.Do(Op::VirtualFunction), c.maker.PutName(c.bytes, native), c.Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); };
    }

    std::vector<uint8_t> Ours()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.structures["KeyBinding"] = m.Import("Engine", "KeyBinding"), words.structures["Pointer"] = m.Import("Engine", "Pointer");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        words.Structure("InputCommandSet", "name: Name Base InputAliases list-KeyBinding: Bindings");
        words.Structure("Offer", "name: Input"), words.Structure("InputAliasSet", "name: Name"), words.Structure("InputData", "name: Alias real: TimeOut"), words.Structure("AssignGamepadData", "names: Keys"), words.Structure("PressedKeysData", "text: MoviePathName names: Keys");
        const int32_t layer = cls("InputLayer", t.anything, "flag: bEnabled bIsDirty bUsesGlobalInputAliasSet things: Disablers byte: Opacity PendingOpacity whole: Order PendingOrder real: DeltaTreshold bytes: AcceptableEvents "
                                                            "name: DefaultCommandSetName PendingActiveCommandSet list-InputCommandSet: CommandSets InputCommandSet: ActiveCommandSet list-KeyBinding: Bindings");
        cls("InputLayer_Application", layer, ""), cls("InputLayer_Gui", layer, "names: KeysToAllowRepeat");
        const int32_t game = With(m, build, words, "InputLayer_Game", layer, "flag: bNeedsFlushInput list-Offer: Interactions delegate: __OnPerformInteraction__Delegate", { { "Use", "whole: Which", "" }, { "UseByScript", "whole: Which", "", false, Says("Used") }, { "Used", "", "" } });
        With(m, build, words, "InputLayer_Rules", game, "things: Rules names: ActiveAliases AxisNames bytes: AggregatedAcceptableEvents delegates: RulesRemovedDelegates RuleAddedDelegates CurrentRuleDelegates name: LastAlias byte: LastEvent", { { "HearRule", "one: Rule", "" } });
        cls("InputLayers", t.anything, "things: Layers"), cls("InputAvatars", t.anything, ""), cls("InputAliases", t.anything, "list-InputAliasSet: AliasSets Pointer: ActiveAliasSet");
        const int32_t rule = cls("InputRule", t.anything, "one: Owner byte: State Result Transparency real: ElapsedTime DeltaTreshold bytes: AcceptableEvents delegates: RuleStateDelegates");
        const int32_t simple = cls("InputRule_SimpleInput", rule, "InputData: Data flag: bCanReactivate");
        cls("InputRule_Axis", simple, "real: Value"), cls("InputRule_Roll", rule, "byte: Controller Direction FirstGuad CurrQuad NextQuad whole: DeltaX DeltaY real: TimeOut"), cls("InputRule_SimpleSequence", rule, "list-InputData: Rules whole: CurrentRule real: ElapsedRuleTime byte: IgnoreFailures");
        With(m, build, words, "OurPlayerInput", t.anything,
             "list-KeyBinding: Bindings names: PressedKeys KeyAliasesToReactivate flag: bUseOurInputSystem bIsFlushing bIsDirty bIgnoreInput bInputTrapped bUsingGamepad bFilterDPadAxis bEnableFOVScaling one: Layers Aliases Avatars name: LayersClassName AliasesClassName AvatarsClassName "
             "byte: CurrentEvent real: CurrentDelta CurrentDeltaTime SmoothedMouse MouseSamplingTotal MouseMovementMultiplier MouseSensitivity whole: MouseSamples name: LastAxisKeyName CurrentKey delegate: __OnReceivedNativeInputKey__Delegate "
             "stick: aUp aTurn button: bRun bAim",
             { { "FilterInput", "name: Key flag: Inactive", "flag: ReturnValue", false, Asks("Filters"), false }, { "Filters", "", "flag: ReturnValue" }, { "OurSmoothMouse", "real: Amount Seconds whole: Which", "real: ReturnValue", false, Asks("Smooth"), false }, { "Smooth", "", "real: ReturnValue" },
               { "HearKey", "whole: Controller name: Key byte: Event real: Amount flag: Gamepad", "flag: ReturnValue" }, { "Jump", "", "", true, nullptr, true, true } });
        const int32_t controller = With(m, build, words, "OurInputController", m.Import("Engine", "PlayerController"), "button: bOf",
             { { "GetFOVAngle", "", "real: ReturnValue", false, Asks("View"), false }, { "View", "", "real: ReturnValue" }, { "Fire", "", "", true, nullptr, true, true }, { "Stop", "", "", true, nullptr, true, true }, { "Long", "", "", true, nullptr, true, true },
               { "SetSpeed", "real: Speed", "", true, nullptr, true, true }, { "SetBoth", "whole: One maybe: Two Three", "", true, nullptr, true, true }, { "Say", "name: Name text: Text", "", true, nullptr, true, true }, { "Give", "one: Thing", "", true, nullptr, true, true }, { "Secret", "", "" } });
        cls("OurInputViewportClient", t.anything, ""), cls("OurInputGFxInteraction", t.anything, "flag: bAllowAllControllers AssignGamepadData: AssignData PressedKeysData: PressedKeys");
        t.Class("GFxMoviePlayer", t.anything, words("flag: bCaptureInput bOnlyOwnerFocusable bDiscardNonOwnerInput bIgnoreMouseInput")), (void)controller;
        return m.Finish();
    }
    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        t.Class("SHGameInfo", m.Import("Engine", "GameInfo"), words("flag: bGameIsReadyToGo")), t.Class("SHPlayerController", m.Import("OurGameInput", "OurInputController"), {}), t.Class("InputRule_Dummy", m.Import("OurGameInput", "InputRule_SimpleInput"), {});
        return m.Finish();
    }

    struct Test
    {
        ScriptProgram& program;
        ObjectWorld world{ program };
        ScriptMachine m{ program, world };
        EngineState state;
        int made = 0;
        std::vector<std::string> said; // by the functions that were called
        bool filters = false;
        ScriptObject &info = make(u"Engine.WorldInfo"), &engine = make(u"Engine.GameEngine"), &game_info = make(u"SHGame.SHGameInfo"), &local = make(u"Engine.LocalPlayer"), &player = make(u"SHGame.SHPlayerController"), &body = make(u"Engine.Pawn");
        ScriptObject &input = make(u"OurGameInput.OurPlayerInput"), &layers = make(u"OurGameInput.InputLayers"), &aliases = make(u"OurGameInput.InputAliases");
        ScriptObject &system = layer(u"OurGameInput.InputLayer_Application", u"System", 2), &gui = layer(u"OurGameInput.InputLayer_Gui", u"Gui", 2), &rules = layer(u"OurGameInput.InputLayer_Rules", u"Rules", 2), &game = layer(u"OurGameInput.InputLayer_Game", u"Game", 0);
        PlayerKeys& keys = KeysOfPlayer(state, input);

        template <typename T> T& in(ScriptObject& o, const char16_t* n) { return Field<T>(m, o, n); }
        ScriptName name(const char16_t* n) { return m.NameFrom(n); }
        ScriptObject& make(const std::u16string& cls)
        {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(cls), u"Town.thing" + std::u16string(number.begin(), number.end()) + u"x");
        }
        Members one_more(ScriptObject& o, const char16_t* n)
        {
            ScriptArray& all = in<ScriptArray>(o, n);
            InsertInArray(ElementOf(m, o, n), all, all.count, 1);
            return InList(m, o, n, all, all.count - 1);
        }
        template <typename T> void put(ScriptObject& o, const char16_t* n, T what)
        {
            ScriptArray& all = in<ScriptArray>(o, n);
            InsertInArray(ElementOf(m, o, n), all, all.count, 1);
            reinterpret_cast<T*>(all.data)[all.count - 1] = what;
        }
        void empty(ScriptObject& o, const char16_t* n) { ResizeArray(ElementOf(m, o, n), in<ScriptArray>(o, n), 0); }
        ScriptObject& layer(const char16_t* cls, const char16_t* called, uint8_t opacity)
        {
            ScriptObject& l = make(cls);
            in<ScriptName>(l, u"Name") = name(called), in<bool>(l, u"bEnabled") = in<bool>(l, u"bUsesGlobalInputAliasSet") = true, in<uint8_t>(l, u"Opacity") = in<uint8_t>(l, u"PendingOpacity") = opacity;
            for (uint8_t event = 0; event < 5; event++)
                put(l, u"AcceptableEvents", event);
            put(layers, u"Layers", &l);
            return l;
        }
        void bind(ScriptObject& l, const char16_t* key, const char16_t* command, bool alt = false, bool check = false)
        {
            const Members one = one_more(l, u"Bindings");
            one.Get<ScriptName>(u"Name") = name(key), one.Get<std::u16string>(u"Command") = command, one.Get<bool>(u"Alt") = alt, one.Get<bool>(u"bForceCheckState") = check;
        }
        void call(const char16_t* key, const char16_t* alias) { keys.names[0][name(key)] = name(alias), state.named_keys[&aliases][0][name(alias)].push_back(name(key)); }
        void hears(const std::u16string& function, std::function<std::string(NativeCall&)> more = {})
        {
            m.Register(function, [this, function, more](NativeCall& c) {
                const std::string whole(function.begin(), function.end());
                said.push_back(whole.substr(whole.rfind('.') + 1) + (more ? " " + more(c) : std::string()));
                if (c.function.result)
                    c.Return(false);
            });
        }
        std::string text(ScriptName n)
        {
            const std::u16string t = world.Names().Text(n);
            return { t.begin(), t.end() };
        }
        // What was called since this was asked last
        std::string now()
        {
            std::string all;
            for (const std::string& one : std::exchange(said, {}))
                all += (all.empty() ? "" : ", ") + one;
            return all;
        }
        bool key(const char16_t* which, KeyEvent event = KeyEvent::Pressed) { return KeyForPlayer(m, state, input, 0, name(which), event, 1.0f, true); }
        bool stick(const char16_t* which, float amount) { return StickForPlayer(m, state, input, 0, name(which), amount, 0.5f, true); }
        std::string run(const std::u16string& command, KeyEvent event = KeyEvent::Pressed)
        {
            in<uint8_t>(input, u"CurrentEvent") = uint8_t(event);
            RunCommand(m, state, input, command);
            return now();
        }
        template <typename F> bool throws(const F& what, const char* why)
        {
            try
            {
                what();
            }
            catch (const std::exception& e) // NotWritten or ScriptError
            {
                return std::string(e.what()).find(why) != std::string::npos;
            }
            return false;
        }

        explicit Test(ScriptProgram& p) : program(p)
        {
            for (const char16_t* const f : { u"OurGameInput.OurPlayerInput.Jump", u"OurGameInput.OurInputController.Fire", u"OurGameInput.OurInputController.Stop", u"OurGameInput.OurInputController.Long", u"OurGameInput.OurInputController.Give", u"OurGameInput.OurInputController.Secret", u"Engine.Pawn.Body", u"OurGameInput.InputLayer_Game.Used" })
                hears(f);
            hears(u"OurGameInput.InputLayer_Game.Use", [](NativeCall& c) { return std::to_string(c.Get<int32_t>(0)); });
            hears(u"OurGameInput.InputLayer_Rules.HearRule", [this](NativeCall& c) { return std::to_string(in<uint8_t>(*c.Get<ScriptObject*>(0), u"State")) + std::to_string(in<uint8_t>(*c.Get<ScriptObject*>(0), u"Result")); });
            hears(u"Engine.Console.OutputText", [](NativeCall& c) { const std::u16string t = c.Get<std::u16string>(0); return std::string(t.begin(), t.end()); });
            hears(u"OurGameInput.OurInputController.SetSpeed", [](NativeCall& c) { return std::to_string(c.Get<float>(0)).substr(0, 4); });
            hears(u"OurGameInput.OurInputController.SetBoth", [](NativeCall& c) { return std::to_string(c.Get<int32_t>(0)) + " " + std::to_string(c.Get<float>(1)).substr(0, 3) + " " + std::to_string(c.Get<float>(2)).substr(0, 3); });
            hears(u"OurGameInput.OurInputController.Say", [this](NativeCall& c) { const std::u16string t = c.Get<std::u16string>(1); return text(c.Get<ScriptName>(0)) + " " + std::string(t.begin(), t.end()); });
            hears(u"OurGameInput.OurPlayerInput.HearKey", [this](NativeCall& c) { return std::to_string(c.Get<int32_t>(0)) + " " + text(c.Get<ScriptName>(1)) + " " + std::to_string(c.Get<uint8_t>(2)); });
            m.Register(u"OurGameInput.OurPlayerInput.Filters", [this](NativeCall& c) { c.Return(filters); }), m.Register(u"OurGameInput.OurPlayerInput.Smooth", [](NativeCall& c) { c.Return(2.0f); }), m.Register(u"OurGameInput.OurInputController.View", [](NativeCall& c) { c.Return(45.0f); });
            state.world = &info, state.engine = &engine, state.levels.resize(1), state.levels[0].actors = { &info };
            Steps::Append(m, engine, u"GamePlayers", &local);
            in<ScriptObject*>(info, u"ControllerList") = in<ScriptObject*>(local, u"Actor") = &player, in<ScriptObject*>(info, u"Game") = &game_info, in<bool>(game_info, u"bGameIsReadyToGo") = true, in<float>(info, u"TimeSeconds") = 10;
            in<ScriptObject*>(player, u"Player") = &local, in<ScriptObject*>(player, u"PlayerInput") = &input, in<ScriptObject*>(player, u"Pawn") = &body, in<int32_t>(local, u"ControllerId") = 3;
            in<ScriptObject*>(input, u"Outer") = &player, in<ScriptObject*>(input, u"Layers") = &layers, in<ScriptObject*>(input, u"Aliases") = &aliases, in<bool>(input, u"bUseOurInputSystem") = true;
            one_more(aliases, u"AliasSets").Get<ScriptName>(u"Name") = name(u"Plain"), one_more(aliases, u"AliasSets").Get<ScriptName>(u"Name") = name(u"Film");
            Inside(m, aliases, u"ActiveAliasSet").Get<int32_t>(u"Dummy") = 1;
            keys.names.resize(2), state.named_keys[&aliases].resize(2);
            call(u"A", u"Action"), call(u"B", u"Back"), call(u"XboxTypeS_LeftY", u"Walk"), call(u"MouseX", u"Look"), call(u"XboxTypeS_DPad_Up", u"Action"), call(u"XboxTypeS_DPad_Left", u"Back"), call(u"Gamepad_LeftStick_Down", u"Down");
            bind(game, u"Action", u"cmd_Fire"), keys.commands[name(u"cmd_Fire")] = u"Fire | OnRelease Stop | OnHold Long";
            bind(game, u"Walk", u"Axis aUp Speed=2 DeadZone=0.2");
        }
    };

    // What the settings file says about layers, commands, names of keys and pictures
    void KeySettings(Test& t)
    {
        ScriptObject &own = t.make(u"OurGameInput.OurPlayerInput");
        t.in<ScriptObject*>(own, u"Outer") = &t.player;
        for (const auto& [variable, cls] : { std::pair{ u"LayersClassName", u"InputLayers" }, std::pair{ u"AliasesClassName", u"InputAliases" }, std::pair{ u"AvatarsClassName", u"Nothing" } })
            t.in<ScriptName>(own, variable) = t.name(cls);
        const size_t warnings = t.m.Warnings().size();
        MakeInputHelpers(t.m, own);
        ScriptObject* const own_layers = t.in<ScriptObject*>(own, u"Layers");
        Expect(own_layers && t.in<ScriptObject*>(own, u"Aliases") && !t.in<ScriptObject*>(own, u"Avatars") && t.m.Warnings().size() == warnings + 1, "a player's input has helpers, of the classes that it names");
        t.in<ScriptName>(own, u"AvatarsClassName") = t.name(u"InputAvatars"), MakeInputHelpers(t.m, own);
        ScriptObject* const pictures = t.in<ScriptObject*>(own, u"Avatars");
        Expect(pictures && t.in<ScriptObject*>(own, u"Layers") == own_layers, "and gets each of them once");

        LoadKeySettings(t.m, t.state, own);
        Expect(t.in<ScriptArray>(*own_layers, u"Layers").count == 0, "without settings there are no layers");
        SettingsFiles settings;
        const auto section = [&](const char16_t* name) -> SettingsSection& { return settings.Make(SettingsFiles::FileFor(u"Input"), name); };
        SettingsSection& walking = section(u"InputLayer.Walking");
        walking.Add(u"Type", u"Rules"), walking.Add(u"bEnabled", u"True"), walking.Add(u"Opacity", u"2"), walking.Add(u"Order", u"7"), walking.Add(u"Unknown", u"1");
        SettingsSection& hidden = section(u"InputLayer.Mistakes");
        hidden.Add(u"bForDebugOnly", u"True");
        section(u"InputLayer.Broken").Add(u"Type", u"Nowhere");
        SettingsSection& set = section(u"InputLayer.Walking:Usual");
        set.Add(u"Base", u"Other"), set.Add(u"InputAliases", u"Hands"), set.Add(u"Bindings", u"(Name=\"Go\",Command=\"Fire\")"), set.Add(u"Bindings", u"(Name=\"Rest\",Command=\"Stop\",Alt=True)");
        SettingsSection& names = section(u"InputAliases:Hands");
        names.Add(u"Go", u"XboxTypeS_A | Keyboard | Gamepad_B ; a remark"), names.Add(u"Rest", u"XboxTypeS_X");
        section(u"InputAliases:Feet").Add(u"Kick", u"SixAxis_1");
        section(u"CommandAliases").Add(u"cmd_All", u"Fire | Stop");
        section(u"ActionAvatars").Add(u"Open", u"img://Pictures/Door.Open");
        SettingsSection& seen = section(u"InputAvatars");
        seen.Add(u"XboxTypeS_A", u"img://Pictures/Keys/A"), seen.Add(u";XboxTypeS_B", u"img://Pictures/Keys/B"), seen.Add(u"MouseX", u"img://Pictures/Keys/Mouse"), seen.Add(u"XboxTypeS_X", u"Pictures/X");
        section(u"Engine.UIInputConfiguration").Add(u"AxisEmulationDefinitions", u"(AxisInputKey=XboxTypeS_LeftX,InputKeyToEmulate[0]=Gamepad_LeftStick_Right,InputKeyToEmulate[1]=Gamepad_LeftStick_Left)");
        section(u"Somebody.Else").Add(u"A", u"B");
        t.world.UseSettings(&settings);
        PlayerKeys& heard = KeysOfPlayer(t.state, own);
        heard.cross = 2, heard.commands[t.name(u"old")] = u"Fire";
        LoadKeySettings(t.m, t.state, own);

        const ScriptArray& layers = t.in<ScriptArray>(*own_layers, u"Layers");
        ScriptObject* const layer = layers.count == 1 ? reinterpret_cast<ScriptObject**>(layers.data)[0] : nullptr;
        Expect(layer && layer->type->id == t.program.Find(u"OurGameInput.InputLayer_Rules") && t.in<bool>(*layer, u"bEnabled") && t.in<uint8_t>(*layer, u"Opacity") == 2 && t.in<uint8_t>(*layer, u"PendingOpacity") == 2 && t.in<int32_t>(*layer, u"PendingOrder") == 7,
            "a layer is of the kind that is asked for and gets its values; one for finding mistakes and one of no kind are not made");
        const ScriptArray& sets = t.in<ScriptArray>(*layer, u"CommandSets");
        const Members first = InList(t.m, *layer, u"CommandSets", sets, 0);
        Expect(sets.count == 1 && first.Get<ScriptName>(u"Name") == t.name(u"Usual") && first.Get<ScriptName>(u"Base") == t.name(u"Other") && first.Get<ScriptName>(u"InputAliases") == t.name(u"Hands"), "it has a set of commands");
        const Members last = first.InList(u"Bindings", 0);
        Expect(first.Get<ScriptArray>(u"Bindings").count == 2 && last.Get<ScriptName>(u"Name") == t.name(u"Rest") && last.Get<bool>(u"Alt") && first.InList(u"Bindings", 1).Get<std::u16string>(u"Command") == u"Fire", "for keys, the last one first");
        ScriptObject& own_aliases = *t.in<ScriptObject*>(own, u"Aliases");
        const auto& known = t.state.named_keys[&own_aliases];
        const ScriptArray& groups = t.in<ScriptArray>(own_aliases, u"AliasSets");
        const size_t hands = groups.count == 2 && InList(t.m, own_aliases, u"AliasSets", groups, 0).Get<ScriptName>(u"Name") == t.name(u"Hands") ? 0 : 1;
        Expect(known.size() == 2 && known[hands].at(t.name(u"Go")).size() == 2 && known[hands].at(t.name(u"Rest")).size() == 1 && known[1 - hands].size() == 1, "keys have names, in groups; those of other machines are left out");
        const ScriptName button = t.name(u"XboxTypeS_A");
        Expect(heard.names.size() == 2 && heard.names[hands].at({ button.index, 0 }) == t.name(u"Go") && heard.heard.at({ int32_t(hands), t.name(u"Go") }).time == 10.0f, "each key knows its name, which nobody has heard yet");
        Expect(heard.cross == -1 && heard.commands.size() == 1 && heard.commands.at(t.name(u"cmd_All")) == u"Fire | Stop" && heard.directions.size() == 1, "commands have names, and what was there before is forgotten");
        Expect(t.state.action_pictures[pictures].at(t.name(u"Open")) == u"img://Pictures/Door.Open" && t.state.key_pictures[pictures].size() == 2 && t.state.key_pictures[pictures].at(button) == u"Pictures.Keys.A" && t.state.key_pictures[pictures].at(t.name(u"XboxTypeS_X")) == u"Pictures.X", "keys and actions have pictures");
        Expect(t.in<bool>(own, u"bIsDirty") && Inside(t.m, own_aliases, u"ActiveAliasSet").Get<int32_t>(u"Dummy") == 0, "which commands count is found out later");
        LoadKeySettings(t.m, t.state, own);
        Expect(t.in<ScriptArray>(*own_layers, u"Layers").count == 1 && t.in<ScriptArray>(own_aliases, u"AliasSets").count == 2, "read once more, they are no more than before");
        t.world.UseSettings(nullptr);
        t.in<ScriptObject*>(own, u"Avatars") = nullptr;
    }

    void Commands(Test& t)
    {
        const auto button = [&](const char16_t* n) -> uint8_t& { return t.in<uint8_t>(t.input, n); };
        Expect(t.run(u"Fire") == "Fire" && t.run(u"cmd_Fire") == "Fire" && t.run(u"\"Jump\"") == "Jump" && t.run(u"body") == "Body", "a command is a function of the input, the player or their body");
        Expect(t.run(u"Nothing").empty() && t.run(u"Secret").empty() && t.run(u"").empty() && t.run(u"Fire // now | Stop") == "Fire, Stop", "not all are");
        Expect(t.run(u"SetSpeed 3.5") == "SetSpeed 3.50" && CallByText(t.m, t.player, u"SetSpeed ; a word\n 2") && t.now() == "SetSpeed 2.00", "with a number");
        const size_t warnings = t.m.Warnings().size();
        Expect(t.run(u"SetSpeed").empty() && t.run(u"SetSpeed fast").empty() && t.m.Warnings().size() == warnings + 2, "which it needs");
        Expect(t.run(u"SetBoth 4 2 3") == "SetBoth 4 2.0 3.0" && t.run(u"SetBoth 4") == "SetBoth 4 0.0 0.0", "or may leave out");
        Expect(t.run(u"Say Murphy \"a word | \\\"or two\\\"\"") == "Say Murphy \"a word | \\\"or two\\\"\"", "or with text");
        Expect(t.throws([&] { t.run(u"Give thing"); }, "object"), "things cannot be written"), t.now();
        t.now();
        Expect(CommandForPlayer(t.m, t.state, t.player, u"SetSpeed 4\nFire | Stop").empty() && t.now() == "SetSpeed 4.00, Fire, Stop", "commands of a level's script, one in each line");
        Expect(CommandForPlayer(t.m, t.state, t.player, u"Nothing\nFire") == u"Command not recognized\n" && t.now() == "Fire", "one that nobody knows does not keep the others away");
        ScriptObject &window = t.make(u"Engine.GameViewportClient"), &console = t.make(u"Engine.Console");
        t.in<ScriptObject*>(*t.state.engine, u"GameViewport") = &window, t.in<ScriptObject*>(window, u"ViewportConsole") = &console;
        Expect(!CommandForPlayer(t.m, t.state, t.player, u"Nothing").empty() && t.now() == "OutputText Command not recognized", "which the console says");
        Expect(CommandForPlayer(t.m, t.state, t.player, u"quit") == u"Closing by request\n" && t.now() == "OutputText Closing by request" && std::exchange(t.state.quits, false), "the game ends"), t.in<ScriptObject*>(*t.state.engine, u"GameViewport") = nullptr;
        t.run(u"Button bRun");
        Expect(button(u"bRun") == 1, "a button is held"), t.run(u"Button bRun", KeyEvent::Released);
        Expect(button(u"bRun") == 0, "and let go"), t.run(u"Pulse bRun"), t.run(u"Pulse bRun", KeyEvent::Released), t.run(u"Toggle bAim");
        Expect(button(u"bRun") == 1 && button(u"bAim") == 0x80, "or not"), t.run(u"Toggle bAim"), t.run(u"Count bRun", KeyEvent::Released), t.run(u"Button bOf");
        Expect(button(u"bAim") == 0 && button(u"bRun") == 2 && t.in<uint8_t>(t.player, u"bOf") == 1, "it changes, or counts, and may be the player's"), t.run(u"Count bNone"), t.run(u"Button"), t.run(u"Axis aNone", KeyEvent::Axis);
        Expect(t.m.Warnings().size() == warnings + 6, "or there is none");

        const auto axis = [&](const char16_t* command, float amount) {
            t.in<float>(t.input, u"aUp") = 0, t.in<float>(t.input, u"CurrentDelta") = amount, t.in<float>(t.input, u"CurrentDeltaTime") = 0.5f;
            t.run(command, KeyEvent::Axis);
            return t.in<float>(t.input, u"aUp");
        };
        Expect(axis(u"Axis aUp", 0.5f) == 0.5f && axis(u"Axis aUp Speed=2 Invert=-1", 0.5f) == -1 && axis(u"Axis aUp AbsoluteAxis=100", 0.5f) == 25, "a stick moves something");
        Expect(axis(u"Axis aUp DeadZone=0.5", 0.4f) == 0 && axis(u"Axis aUp DeadZone=0.5", -0.75f) == -0.5f && axis(u"Axis aUp XSpeed=3", 1) == 1, "if it is far enough");
        t.in<ScriptName>(t.input, u"LastAxisKeyName") = t.name(u"XboxTypeS_LeftY"), t.in<bool>(t.input, u"bUsingGamepad") = false, axis(u"Axis aUp", 1);
        Expect(t.in<bool>(t.input, u"bUsingGamepad"), "the player uses a gamepad"), t.in<ScriptName>(t.input, u"LastAxisKeyName") = t.name(u"MouseX"), axis(u"Axis aUp", 1);
        Expect(!t.in<bool>(t.input, u"bUsingGamepad"), "or not"), t.in<float>(t.input, u"aUp") = 0;
        t.run(u"KeyBinding A"), t.in<bool>(t.input, u"bIgnoreInput") = true;
        Expect(t.run(u"Fire").empty() && !t.key(u"A"), "or is not heard"), t.in<bool>(t.input, u"bIgnoreInput") = false, t.key(u"A", KeyEvent::Released), t.now();
        t.bind(t.input, u"Fire", u"Stop");
        Expect(t.throws([&] { t.run(u"KeyBinding A"); }, "bound") && t.throws([&] { t.run(u"Fired"); t.run(u"cmd_Fire"); t.run(u"Fires"); t.bind(t.input, u"Fires", u"x"); t.run(u"Fires"); }, "bound"), "keys of the engine's own kind are not written"), t.empty(t.input, u"Bindings"), t.now();
        Expect(t.run(u"CancelMatinee 2").empty(), "without a film there is nothing to leave out");
    }

    void Keys(Test& t)
    {
        Expect(t.key(u"A") && t.now() == "Fire" && t.in<ScriptArray>(t.input, u"PressedKeys").count == 1 && t.in<bool>(t.input, u"bUsingGamepad") && t.keys.down.at(t.name(u"A")).since == 10, "a key gives the command of its name");
        Expect(t.key(u"A", KeyEvent::Again) && t.now() == "Long" && t.key(u"A", KeyEvent::Again) && t.now().empty(), "held for longer another one, once");
        Expect(t.key(u"A", KeyEvent::Released) && t.now().empty() && !t.in<ScriptArray>(t.input, u"PressedKeys").count, "and nothing after that");
        t.key(u"A"), t.now(), t.key(u"A", KeyEvent::Released);
        Expect(t.now() == "Stop", "let go sooner, a third"), Expect(!t.key(u"B", KeyEvent::Again) && t.key(u"Q") && t.now().empty(), "other keys do nothing, but end at the last layer");
        t.run(u"Fire | OnRelease Stop", KeyEvent::Released), t.in<ScriptName>(t.input, u"CurrentKey") = t.name(u"C"), t.keys.down[t.name(u"C")] = { 0, 1 };
        Expect(t.run(u"OnRelease Stop", KeyEvent::Released) == "Stop" && t.run(u"OnHold Long | OnDelayedRelease Stop", KeyEvent::Released) == "Stop" && t.run(u"OnHold Long | OnRelease Stop", KeyEvent::Released).empty(), "a command may say what happens then");

        // One that was held already
        t.keys.down.clear(), t.in<bool>(t.gui, u"bEnabled") = false;
        t.bind(t.game, u"Crouch", u"Fire", false, true), t.call(u"C", u"Crouch"), Inside(t.m, t.game, u"ActiveCommandSet").Get<ScriptName>(u"Name") = t.name(u"Plain");
        Expect(t.key(u"C", KeyEvent::Again) && t.now() == "Fire", "a command can want to know of a key that was held before"), t.key(u"C", KeyEvent::Released);
        t.keys.down.clear(), t.put(t.input, u"KeyAliasesToReactivate", t.name(u"Action"));
        Expect(t.key(u"A", KeyEvent::Again) && t.now() == "Fire" && !t.in<ScriptArray>(t.input, u"KeyAliasesToReactivate").count, "or a key has a new meaning"), t.key(u"A", KeyEvent::Released), t.now(), t.in<bool>(t.gui, u"bEnabled") = true;

        // Two directions of the cross
        t.in<bool>(t.input, u"bFilterDPadAxis") = true;
        Expect(t.key(u"XboxTypeS_DPad_Up") && t.now() == "Fire" && !t.key(u"XboxTypeS_DPad_Left") && t.keys.cross == 0, "only one direction of the cross counts"), t.key(u"XboxTypeS_DPad_Left", KeyEvent::Released);
        Expect(t.key(u"XboxTypeS_DPad_Up", KeyEvent::Again) && t.key(u"XboxTypeS_DPad_Up", KeyEvent::Released) && t.keys.cross == -1, "until it is let go");
        t.key(u"XboxTypeS_DPad_Up"), t.in<float>(t.info, u"TimeSeconds") = 11, t.key(u"XboxTypeS_DPad_Left");
        Expect(t.keys.cross == 3, "or for a moment"), t.key(u"XboxTypeS_DPad_Left", KeyEvent::Released), t.key(u"XboxTypeS_DPad_Up", KeyEvent::Released), t.in<bool>(t.input, u"bFilterDPadAxis") = false, t.now();

        // A level's script waits for it
        t.filters = true;
        Expect(t.key(u"A") && t.now() == "Fire", "a script may listen"), t.key(u"A", KeyEvent::Released), t.now();
        const auto traps = [&](bool on) { t.m.Register(u"OurGameInput.OurPlayerInput.Filters", [&t, on](NativeCall& c) { t.in<bool>(t.input, u"bInputTrapped") = on, c.Return(t.filters); }); };
        traps(true);
        Expect(t.key(u"A") && t.now().empty() && t.keys.down.contains(t.name(u"A")) && !t.key(u"A") && t.key(u"A", KeyEvent::Again) && t.key(u"A", KeyEvent::Released) && !t.key(u"A", KeyEvent::Released), "and keep a key for itself");
        Expect(t.stick(u"XboxTypeS_LeftY", 1) && t.in<float>(t.input, u"aUp") == 0, "or a stick"), traps(false), t.filters = false;
    }

    void Layers(Test& t)
    {
        t.bind(t.system, u"F4", u"Fire", true);
        Expect(t.key(u"F4") && t.now().empty(), "the system wants the right keys together"), t.key(u"F4", KeyEvent::Released), t.key(u"LeftAlt");
        Expect(t.key(u"F4") && t.now() == "Fire", "such as these"), t.key(u"F4", KeyEvent::Released), t.key(u"LeftAlt", KeyEvent::Released);
        t.in<uint8_t>(t.system, u"Opacity") = 1, t.bind(t.system, u"A", u"Jump");
        Expect(t.key(u"A") && t.now() == "Jump", "a layer that has heard a key can keep it"), t.key(u"A", KeyEvent::Released), t.in<uint8_t>(t.system, u"Opacity") = 2;
        t.key(u"A");
        Expect(t.now() == "Jump, Fire", "or not"), t.key(u"A", KeyEvent::Released), t.empty(t.system, u"Bindings"), t.now();
        t.in<bool>(t.game_info, u"bGameIsReadyToGo") = false;
        Expect(!t.key(u"A") && t.now().empty(), "before a game nobody listens"), t.key(u"A", KeyEvent::Released), t.in<bool>(t.player, u"bCinematicMode") = true;
        Expect(t.key(u"A") && t.now() == "Fire", "but in its films"), t.key(u"A", KeyEvent::Released), t.now(), t.state.loading_films.plays = [] { return true; };
        Expect(!t.key(u"A") && t.now().empty(), "not behind one that covers the screen"), t.key(u"A", KeyEvent::Released), t.state.loading_films.plays = {}, t.in<bool>(t.game_info, u"bGameIsReadyToGo") = true;
        t.in<bool>(t.game, u"bUsesGlobalInputAliasSet") = false, Inside(t.m, t.game, u"ActiveCommandSet").Get<ScriptName>(u"InputAliases") = t.name(u"Film");
        t.keys.names[1][t.name(u"B")] = t.name(u"Action"), t.state.named_keys[&t.aliases][1][t.name(u"Action")] = { t.name(u"B") };
        Expect(t.key(u"B") && t.now() == "Fire" && t.keys.heard.contains({ 1, t.name(u"Action") }), "a layer can have its own names"), t.key(u"B", KeyEvent::Released);
        Inside(t.m, t.game, u"ActiveCommandSet").Get<ScriptName>(u"InputAliases") = t.name(u"Nowhere"), t.now();
        Expect(t.key(u"B") && t.now().empty(), "or none"), t.key(u"B", KeyEvent::Released), t.in<bool>(t.game, u"bUsesGlobalInputAliasSet") = true;

        // Something nearby
        t.one_more(t.game, u"Interactions").Get<ScriptName>(u"Input") = t.name(u"Back"), t.one_more(t.game, u"Interactions").Get<ScriptName>(u"Input") = t.name(u"Action");
        ScriptDelegate& use = t.in<ScriptDelegate>(t.game, u"__OnPerformInteraction__Delegate");
        use = { nullptr, t.name(u"Use") };
        Expect(t.key(u"A") && t.now() == "Use 1", "a key uses what is nearby"), t.key(u"A", KeyEvent::Released), t.now(), use = { &t.game, t.name(u"UseByScript") };
        Expect(t.key(u"A") && t.now() == "Used", "by a script too"), t.key(u"A", KeyEvent::Released), t.now(), use.function = t.name(u"Nobody");
        Expect(t.throws([&] { t.key(u"A"); }, "nobody hears"), "if there is one"), use = { &t.body, t.name(u"Use") }, t.body.pending_kill = true, t.key(u"A", KeyEvent::Released), t.now();
        Expect(t.key(u"A") && t.now() == "Fire", "and not by one that goes"), t.key(u"A", KeyEvent::Released), t.now(), t.body.pending_kill = false, use = {};

        // The films
        ScriptObject &view = t.make(u"OurGameInput.OurInputViewportClient"), &interaction = t.make(u"OurGameInput.OurInputGFxInteraction"), &film_player = t.make(u"OurGameInput.GFxMoviePlayer");
        t.in<ScriptObject*>(t.local, u"ViewportClient") = &view;
        InterfaceFilms& films = FilmsOf(t.state);
        films.interaction = &interaction, films.focused = { std::make_shared<InterfaceFilm>() }, films.focused[0]->owner = &film_player, film_player.pending_kill = true, t.in<bool>(film_player, u"bCaptureInput") = true;
        t.in<uint8_t>(t.gui, u"Opacity") = 1;
        Expect(t.key(u"A") && t.now().empty(), "a film gets the keys first"), t.key(u"A", KeyEvent::Again);
        Expect(t.now() == "Long", "held ones only if it is said"), t.put(t.gui, u"KeysToAllowRepeat", t.name(u"A")), t.keys.down.at(t.name(u"A")).state = 0;
        Expect(t.key(u"A", KeyEvent::Again) && t.now().empty(), "so"), t.key(u"A", KeyEvent::Released);
        t.in<float>(t.input, u"aUp") = 0, t.in<bool>(film_player, u"bIgnoreMouseInput") = true, StickForPlayer(t.m, t.state, t.input, 0, t.name(u"XboxTypeS_LeftY"), 1, 0.5f, false);
        Expect(t.in<float>(t.input, u"aUp") == 0, "and the sticks"), t.in<bool>(interaction, u"bAllowAllControllers") = true;
        Expect(t.key(u"A") && t.now() == "Fire", "unless every controller is listened to"), t.key(u"A", KeyEvent::Released), t.now(), films.interaction = nullptr, films.focused.clear();
    }

    void Sticks(Test& t)
    {
        float& up = t.in<float>(t.input, u"aUp");
        up = 0, t.state.input_checked = 5;
        t.stick(u"XboxTypeS_LeftY", 0.6f);
        Expect(std::abs(up - 1) < 1e-5f && t.keys.sticks.at(t.name(u"XboxTypeS_LeftY")) == 0.6f && t.state.input_checked == 0, "a stick moves what its command says");
        t.keys.directions[t.name(u"XboxTypeS_RightY")] = { { t.name(u"Gamepad_LeftStick_Up"), t.name(u"Gamepad_LeftStick_Down") } }, t.bind(t.game, u"Down", u"Axis aTurn"), up = 0;
        t.stick(u"XboxTypeS_RightY", -0.5f);
        Expect(t.in<float>(t.input, u"aTurn") == 0.5f && !up, "or is the key of its direction"), Expect(!t.stick(u"XboxTypeS_DPad_Up", 1) && !t.stick(u"XboxTypeS_RightX", 1), "others are nothing");
        t.in<float>(t.game, u"DeltaTreshold") = 0.5f, t.stick(u"XboxTypeS_LeftY", 0.4f);
        Expect(up == 0, "a layer can want it to be moved further"), t.in<float>(t.game, u"DeltaTreshold") = 0;
        t.in<float>(t.input, u"SmoothedMouse") = t.in<float>(t.input, u"MouseMovementMultiplier") = 1, t.in<float>(t.input, u"MouseSensitivity") = 3, t.bind(t.game, u"Look", u"Axis aUp");
        t.stick(u"MouseX", 0.1f);
        Expect(std::abs(up - 6) < 1e-5f && t.in<int32_t>(t.input, u"MouseSamples") == 1 && t.in<float>(t.input, u"MouseSamplingTotal") == 0.5f, "the mouse is made smooth"), up = 0, t.in<bool>(t.input, u"bEnableFOVScaling") = true, t.stick(u"MouseX", 0.1f);
        Expect(std::abs(up - 6 * 0.49995f) < 1e-4f, "and slower for a narrow view");
    }

    void LettingGo(Test& t)
    {
        t.key(u"A"), t.key(u"B"), t.now(), t.keys.commands[t.name(u"cmd_Fire")] = u"Fire | OnRelease Stop | OnFlush Long";
        t.in<ScriptDelegate>(t.input, u"__OnReceivedNativeInputKey__Delegate") = { nullptr, t.name(u"HearKey") };
        LetGoOfKeys(t.m, t.state, t.input);
        Expect(t.now() == "HearKey 3 A 1, Long, HearKey 3 B 1" && !t.in<ScriptArray>(t.input, u"PressedKeys").count && t.keys.down.empty() && !t.in<bool>(t.input, u"bIsFlushing"), "all keys are let go at once");
        t.key(u"A"), t.now(), t.in<bool>(t.input, u"bIsFlushing") = true, LetGoOfKeys(t.m, t.state, t.input);
        Expect(t.now().empty() && t.in<ScriptArray>(t.input, u"PressedKeys").count == 1, "but not twice"), t.in<bool>(t.input, u"bIsFlushing") = false, t.in<ScriptObject*>(t.player, u"Player") = nullptr, LetGoOfKeys(t.m, t.state, t.input);
        Expect(t.now().empty() && !t.in<ScriptArray>(t.input, u"PressedKeys").count, "without a player nobody hears it"), t.in<ScriptObject*>(t.player, u"Player") = &t.local;
    }

    void Rules(Test& t)
    {
        enum : uint8_t { kWaits, kFinished, kRuns };
        enum : uint8_t { kNothing, kTimedOut, kFailed, kSucceeded };
        const auto rule = [&](const char16_t* cls, uint8_t transparency) -> ScriptObject& {
            ScriptObject& r = t.make(cls);
            t.in<uint8_t>(r, u"Transparency") = transparency;
            for (uint8_t event = 0; event < 5; event++)
                t.put(r, u"AcceptableEvents", event);
            t.put(r, u"RuleStateDelegates", ScriptDelegate{ &t.rules, t.name(u"HearRule") });
            t.put(t.rules, u"Rules", &r), StartRule(t.m, r, &t.rules);
            return r;
        };
        const auto hear = [&](const char16_t* alias, KeyEvent event = KeyEvent::Pressed, float amount = 1, bool stick = false) { return HearRules(t.m, t.rules, { t.name(alias), event, amount, stick }); };
        const auto is = [&](ScriptObject& r, uint8_t state, uint8_t result) { return t.in<uint8_t>(r, u"State") == state && t.in<uint8_t>(r, u"Result") == result; };
        ScriptObject& one = rule(u"OurGameInput.InputRule_SimpleInput", 2);
        Inside(t.m, one, u"Data").Get<ScriptName>(u"Alias") = t.name(u"Action");
        Expect(t.in<ScriptObject*>(one, u"Owner") == &t.rules && !hear(u"Back") && is(one, kWaits, kNothing), "a rule waits for a key");
        TickRules(t.m, t.rules, 0.5f);
        Expect(is(one, kRuns, kNothing) && t.in<float>(one, u"ElapsedTime") == 0.5f && t.now() == "HearRule 20", "it runs");
        Expect(t.key(u"A") && t.now() == "HearRule 13, Fire" && is(one, kFinished, kSucceeded) && t.in<ScriptName>(t.rules, u"LastAlias") == t.name(u"Action"), "and is fulfilled"), t.key(u"A", KeyEvent::Released), t.now();
        TickRules(t.m, t.rules, 0.5f);
        Expect(is(one, kFinished, kSucceeded) && !hear(u"Action"), "once"), t.in<bool>(one, u"bCanReactivate") = true, TickRules(t.m, t.rules, 0.25f);
        Expect(is(one, kRuns, kNothing) && t.in<float>(one, u"ElapsedTime") == 0.25f && hear(u"Action"), "or again"), t.empty(t.rules, u"Rules"), t.now();

        ScriptObject& axis = rule(u"OurGameInput.InputRule_Axis", 1);
        Inside(t.m, axis, u"Data").Get<ScriptName>(u"Alias") = t.name(u"Walk"), t.in<float>(axis, u"DeltaTreshold") = 0.5f;
        ScriptObject& behind = rule(u"SHGame.InputRule_Dummy", 0);
        Inside(t.m, behind, u"Data").Get<ScriptName>(u"Alias") = t.name(u"Walk");
        Expect(!hear(u"Walk", KeyEvent::Axis, 0.4f, true) && hear(u"Walk", KeyEvent::Axis, -0.7f, true) && t.in<float>(axis, u"Value") == -0.7f && is(behind, kWaits, kNothing), "one for a stick");
        t.put(t.rules, u"CurrentRuleDelegates", ScriptDelegate{ &t.rules, t.name(u"HearRule") }), t.now();
        Expect(!hear(u"Walk") && t.now() == "HearRule 00", "one that never is fulfilled"), t.empty(t.rules, u"CurrentRuleDelegates");
        t.put(t.rules, u"AxisNames", t.name(u"XboxTypeS_LeftY")), StartRule(t.m, axis, &t.rules), t.stick(u"XboxTypeS_LeftY", 1);
        Expect(is(axis, kFinished, kSucceeded) && t.in<float>(axis, u"Value") == 1, "sticks reach it by their names"), StartRule(t.m, axis, &t.rules);
        Expect(t.in<float>(axis, u"Value") == 0, "it begins anew"), t.empty(t.rules, u"Rules"), t.now();

        // One after the other
        ScriptObject& all = rule(u"OurGameInput.InputRule_SimpleSequence", 0);
        Expect(is(all, kFinished, kSucceeded), "without parts there is nothing to do"), t.in<int32_t>(all, u"CurrentRule") = 0;
        for (const char16_t* const alias : { u"Action", u"Back" })
        {
            const Members part = t.one_more(all, u"Rules");
            part.Get<ScriptName>(u"Alias") = t.name(alias), part.Get<float>(u"TimeOut") = 1;
        }
        const auto again = [&] { StartRule(t.m, all, &t.rules), t.in<int32_t>(all, u"CurrentRule") = 0, t.now(); };
        again(), TickRules(t.m, t.rules, 0.9f);
        Expect(hear(u"Action") && t.in<int32_t>(all, u"CurrentRule") == 1 && t.in<float>(all, u"ElapsedRuleTime") == 0 && hear(u"Back") && is(all, kFinished, kSucceeded), "keys one after the other");
        again();
        Expect(!hear(u"Back") && is(all, kFinished, kFailed), "in their order"), again(), t.in<uint8_t>(all, u"IgnoreFailures") = 1;
        Expect(hear(u"Back") && !hear(u"Look") && is(all, kWaits, kNothing), "or others do not matter"), TickRules(t.m, t.rules, 1.5f);
        Expect(is(all, kFinished, kTimedOut), "in time"), again(), t.in<float>(all, u"ElapsedRuleTime") = 2;
        Expect(!hear(u"Action") && is(all, kFinished, kTimedOut), "or it is too late"), again(), t.in<uint8_t>(all, u"IgnoreFailures") = 3, TickRules(t.m, t.rules, 5);
        Expect(is(all, kRuns, kNothing), "unless there is no hurry"), t.in<int32_t>(all, u"CurrentRule") = -1;
        Expect(t.throws([&] { hear(u"Action"); }, "one of its parts"), "before its first part it hears nothing"), TickRules(t.m, t.rules, 5);
        Expect(t.in<int32_t>(all, u"CurrentRule") == 0 && t.in<float>(all, u"ElapsedRuleTime") == 0, "time brings it there");
        ScriptObject& roll = t.make(u"OurGameInput.InputRule_Roll");
        {
            ScriptObject& usual = *t.m.DefaultObject(t.m.World().Refer(roll.type->id.package, roll.type->id.object));
            t.in<uint8_t>(usual, u"FirstGuad") = t.in<uint8_t>(usual, u"CurrQuad") = t.in<uint8_t>(usual, u"NextQuad") = 4;
            t.empty(t.rules, u"Rules"), t.put(t.rules, u"Rules", &roll), t.in<float>(roll, u"TimeOut") = 2;
            InsertInArray(ElementOf(t.m, roll, u"AcceptableEvents"), t.in<ScriptArray>(roll, u"AcceptableEvents"), 0, 1);
            t.in<ScriptArray>(roll, u"AcceptableEvents").data[0] = std::byte(KeyEvent::Pressed);
            const auto anew = [&] { StartRule(t.m, roll, &t.rules), t.in<int32_t>(roll, u"DeltaX") = t.in<int32_t>(roll, u"DeltaY") = 0; };
            const auto goes = [&](std::initializer_list<const char16_t*> keys) { bool all = true; for (const char16_t* key : keys) all = hear(key) && all; return all; };
            anew();
            Expect(!hear(u"Look") && !hear(u"Up") && is(roll, kWaits, kNothing), "one key says nothing about a stick that turns, and the other stick's keys are not for it");
            Expect(!hear(u"W") && goes({ u"D", u"S", u"A" }) && is(roll, kWaits, kNothing) && t.in<uint8_t>(roll, u"NextQuad") == 3 && !hear(u"A"), "three quarters of a turn");
            Expect(hear(u"W") && is(roll, kFinished, kSucceeded), "the whole turn"), t.in<uint8_t>(roll, u"Direction") = 1, anew();
            Expect(!hear(u"Gamepad_LeftStick_Up") && goes({ u"A", u"S", u"D" }) && is(roll, kWaits, kNothing) && goes({ u"W" }) && is(roll, kFinished, kSucceeded), "the other way round"), anew();
            Expect(!hear(u"W") && hear(u"D") && !hear(u"S") && is(roll, kFinished, kFailed) && t.in<uint8_t>(roll, u"FirstGuad") == 4, "but not backwards");
            t.in<uint8_t>(roll, u"Controller") = 1, t.in<uint8_t>(roll, u"Direction") = 0, anew(), TickRules(t.m, t.rules, 1.5f);
            Expect(!hear(u"W") && !hear(u"Down") && goes({ u"Left", u"Up" }) && is(roll, kRuns, kNothing), "the other stick"), TickRules(t.m, t.rules, 1.0f);
            Expect(is(roll, kFinished, kTimedOut), "and in time");
        }
        t.empty(t.rules, u"Rules"), t.put(t.rules, u"Rules", static_cast<ScriptObject*>(nullptr)), TickRules(t.m, t.rules, 1);
        Expect(!hear(u"Action"), "a rule that is gone");
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameInput", Ours() }, std::pair{ u"SHGame", Game() } })
    {
        auto package = Package::Parse(bytes, error);
        if (!package || !program.Add(name, std::move(*package), error))
        {
            std::printf("FAIL: %s\n", error.c_str());
            return 1;
        }
    }
    for (const auto part : { KeySettings, Commands, Keys, Layers, Sticks, LettingGo, Rules })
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
