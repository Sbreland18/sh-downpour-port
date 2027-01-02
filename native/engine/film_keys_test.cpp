// Keys, sticks and the mouse for the films of the interface, on a small package, a film and settings made here (no game data). The comparison with the
// original is native/parity/script_test.cpp.

#include "engine.h"
#include "film_words.h"
#include "interface_films.h"
#include "playback.h"
#include "sequences.h"
#include "settings_files.h"
#include "test_words.h"

#include <cstdio>
#include <cstring>
#include <algorithm>
#include <deque>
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

    std::vector<uint8_t> Classes(int which)
    {
        Maker m;
        Builder build{ m };
        if (which == 0)
        {
            const int32_t root = m.Add("Class", "Object", 0);
            Types t{ m, build, root };
            Words words{ t, {} };
            t.Class("Object", 0, words("one: Outer name: Name"), root);
            t.Class("LocalPlayer", root, words("whole: ControllerId")), t.Class("GameEngine", root, words("things: GamePlayers"));
            return m.Finish();
        }
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        if (which == 1)
        {
            t.Class("SwfMovie", t.anything, words("bytes: RawData"));
            const auto asks = [](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Do(Op::VirtualFunction), c.maker.PutName(c.bytes, "Filtered"), c.Do(Op::EndOfParameters); };
            With(m, build, words, "GFxMoviePlayer", t.anything, "one: MovieInfo ExternalInterface byte: TimingMode whole: LocalPlayerOwnerIndex flag: bCaptureInput bOnlyOwnerFocusable bDiscardNonOwnerInput bIgnoreMouseInput things: ExternalTextures ObjectValues",
                 { { "FilterButtonInput", "whole: ControllerId name: ButtonName byte: InputEvent", "flag: ReturnValue", false, asks, false }, { "Filtered", "", "flag: ReturnValue" } });
            return m.Finish();
        }
        words.Structure("PressedKeysData", "text: MoviePathName names: Keys");
        t.Class("OurGFxMovie", m.Import("GFxUI", "GFxMoviePlayer"), words("flag: bFilterKeys bClearPressedKeys names: KeysToFilter"));
        t.Class("OurGFxInteraction", t.anything, words("PressedKeysData: PressedKeys"));
        return m.Finish();
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    int number = 0;
    for (const char16_t* const called : { u"Engine", u"GFxUI", u"OurGameGFx" })
    {
        auto package = Package::Parse(Classes(number++), error);
        if (!package || !program.Add(called, std::move(*package), error))
        {
            std::printf("FAIL: %s\n", error.c_str());
            return 1;
        }
    }
    try
    {
        ObjectWorld world(program);
        ScriptMachine m(program, world);
        EngineState state;
        SettingsFiles settings;
        SettingsSection& map = settings.Make(SettingsFiles::FileFor(u"Input"), u"GFxUI.KeyMap");
        map.Add(u"FullKeyboard", u"True"), map.Add(u"XboxTypeS_A", u"Enter"), map.Add(u"XboxTypeS_B", u"NoKey"), map.Add(u"Gamepad_LeftStick_Up", u"Up");
        SettingsSection& bag = settings.Make(SettingsFiles::FileFor(u"Input"), u"GFxUI.KeyMap:Bag");
        bag.Add(u"FullKeyboard", u"False"), bag.Add(u"XboxTypeS_X", u"Tab");
        settings.Make(SettingsFiles::FileFor(u"Input"), u"Engine.UIInputConfiguration").Add(u"AxisEmulationDefinitions", u"(AxisInputKey=XboxTypeS_LeftY,InputKeyToEmulate[0]=Gamepad_LeftStick_Up,InputKeyToEmulate[1]=Gamepad_LeftStick_Down,bEmulateButtonPress=True)");
        settings.Make(SettingsFiles::FileFor(u"Input"), u"Engine.UIInputConfiguration").Add(u"AxisEmulationDefinitions", u"(AxisInputKey=XboxTypeS_RightY,InputKeyToEmulate[0]=Up,bEmulateButtonPress=False)");
        SettingsSection& times = settings.Make(SettingsFiles::FileFor(u"UI"), u"Engine.UIInteraction");
        times.Add(u"AxisRepeatDelay", u"0.5"), times.Add(u"AxisRepeatDelayFirst", u"2"), times.Add(u"UIJoystickDeadZone", u"0.8");
        world.UseSettings(&settings);
        bool filtered = false;
        m.Register(u"GFxUI.GFxMoviePlayer.Filtered", [&](NativeCall& c) { c.Return(filtered); });

        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string n = std::to_string(made++);
            return *world.Create(program.Find(kind), u"Thing" + std::u16string(n.begin(), n.end()) + u"x");
        };
        const auto name = [&](const char16_t* text) { return m.NameFrom(text); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(m, o, n); };
        ScriptObject &engine = make(u"Engine.GameEngine"), &first = make(u"Engine.LocalPlayer"), &second = make(u"Engine.LocalPlayer"), &file = make(u"GFxUI.SwfMovie");
        state.engine = &engine;
        Steps::Append(m, engine, u"GamePlayers", &first), Steps::Append(m, engine, u"GamePlayers", &second), Field<int32_t>(m, second, u"ControllerId") = 1;
        const std::vector<uint8_t> bytes = TestFilm::File(TestFilm::kShow);
        ScriptArray& raw = Field<ScriptArray>(m, file, u"RawData");
        InsertInArray(ElementOf(m, file, u"RawData"), raw, 0, int32_t(bytes.size())), std::memcpy(raw.data, bytes.data(), bytes.size());

        InterfaceFilms& all = FilmsOf(state);
        double wall = 100;
        all.clock = [&] { return wall; };
        all.mouse = { 30, 40 };
        const auto film = [&] {
            const auto one = std::make_shared<InterfaceFilm>();
            one->owner = &make(u"OurGameGFx.OurGFxMovie"), one->info = &file, one->shown = true;
            Field<ScriptObject*>(m, *one->owner, u"MovieInfo") = &file;
            return one;
        };
        const auto top = film(), other = film(), sign = film();
        all.open = { other, top }, all.focused = { top, nullptr };
        using Input = Flash::Playback::Input;
        // What a film has heard since it was asked last
        std::map<const InterfaceFilm*, size_t> known;
        const auto heard = [&](const std::shared_ptr<InterfaceFilm>& one) {
            const std::deque<Input>& entered = PlaybackOf(m, state, one).Entered();
            const size_t from = std::exchange(known[one.get()], entered.size());
            return std::vector<Input>(entered.begin() + ptrdiff_t(std::min(from, entered.size())), entered.end());
        };
        const auto key = [&](const char16_t* which, KeyEvent event = KeyEvent::Pressed, int32_t controller = 0) { return KeyInFilms(m, state, controller, name(which), event); };
        const auto as_key = [](int32_t code, bool down = true) { return std::vector<Input>{ { .kind = Input::Key, .what = code, .down = down } }; };

        Expect(!key(u"XboxTypeS_A") && heard(top) == as_key(13) && heard(other).empty(), "a button is a key of the settings, for the film with the focus");
        Expect(PlaybackOf(m, state, top).Scripts().ToNumber(PlaybackOf(m, state, top).GetVariable(u"_global.bIsKeyHold")) == 0, "which was not held");
        key(u"XboxTypeS_A", KeyEvent::Again);
        Expect(PlaybackOf(m, state, top).Scripts().ToNumber(PlaybackOf(m, state, top).GetVariable(u"_global.bIsKeyHold")) == 1 && heard(top) == as_key(13), "and now is");
        key(u"XboxTypeS_A", KeyEvent::Released);
        Expect(heard(top) == as_key(13, false) && !key(u"XboxTypeS_A", KeyEvent::Twice) && heard(top).empty(), "it is let go, and twice at once is nothing");
        key(u"Q"), key(u"F11"), key(u"GAMEPAD_L1");
        Expect(heard(top) == std::vector<Input>{ as_key('Q')[0], as_key(122)[0], as_key(100)[0] }, "the usual keys are there too");
        Expect(!key(u"XboxTypeS_B") && !key(u"Unknown") && heard(top).empty(), "keys that no film knows");
        yes(*top->owner, u"bCaptureInput") = true;
        Expect(key(u"Unknown") && key(u"XboxTypeS_A") && heard(top).size() == 1, "a film can keep all of them from others"), yes(*top->owner, u"bCaptureInput") = false;
        all.captured[top->owner] = { name(u"Enter") };
        Expect(key(u"Enter") && !key(u"Tab") && heard(top).size() == 2, "or some");
        all.ignored[top->owner] = { name(u"Enter") };
        Expect(!key(u"Enter") && heard(top).empty(), "or leave them to others"), all.ignored.clear(), all.captured.clear();
        filtered = true;
        Expect(key(u"Tab") && heard(top).empty(), "its scripts can take a key first"), filtered = false;
        top->takes_keys = false;
        Expect(!key(u"Tab") && heard(top).empty(), "a film without keys"), top->takes_keys = true;
        all.let_go[0] = { name(u"Tab") };
        Expect(key(u"Tab", KeyEvent::Again) && key(u"Tab", KeyEvent::Released) && all.let_go[0].empty() && heard(top).empty() && !key(u"Tab", KeyEvent::Released) && heard(top).size() == 1, "a key that was held before counts when it is pressed anew");

        // Whose controller
        Expect(!key(u"Tab", KeyEvent::Pressed, 1) && heard(top).empty(), "the second player has no film");
        all.focused[1] = other, yes(*other->owner, u"bDiscardNonOwnerInput") = true;
        Expect(key(u"Tab", KeyEvent::Pressed, 1) && heard(other).empty(), "a film for its own player only");
        Field<int32_t>(m, *other->owner, u"LocalPlayerOwnerIndex") = 1;
        Expect(!key(u"Tab", KeyEvent::Pressed, 1) && heard(other) == std::vector<Input>{ { .kind = Input::Key, .what = 9, .who = 1, .down = true } }, "hears that one"), all.focused[1] = nullptr;
        top->owner->pending_kill = true;
        Expect(key(u"Tab") && heard(top).empty(), "one that goes keeps the key"), top->owner->pending_kill = false;

        // The mouse is for all that are open
        const auto as_mouse = [](Flash::MouseEvent event, int32_t what = 0) { return std::vector<Input>{ { .kind = Input::Mouse, .what = what, .event = event, .x = 30, .y = 40 } }; };
        key(u"RightMouseButton");
        Expect(heard(top) == as_mouse(Flash::MouseEvent::Down, 1) && heard(other) == as_mouse(Flash::MouseEvent::Down, 1), "every film hears the mouse");
        key(u"RightMouseButton", KeyEvent::Again), key(u"LeftMouseButton", KeyEvent::Released);
        Expect(heard(top) == as_mouse(Flash::MouseEvent::Up), "a button is let go"), key(u"MouseScrollUp"), key(u"MouseScrollDown", KeyEvent::Released);
        Expect(heard(top) == as_mouse(Flash::MouseEvent::Wheel, -3), "the wheel only turns");
        heard(other), PointInFilm(m, state, top, Flash::MouseEvent::Up, 12, 34);
        const std::vector<Input> pointed = heard(top);
        Expect(pointed == std::vector<Input>{ { .kind = Input::Mouse, .event = Flash::MouseEvent::Up, .x = 12, .y = 34 } } && heard(other).empty(), "a place in one film");
        other->shown = false, heard(other);
        const auto mouse_in = [&](const std::shared_ptr<InterfaceFilm>& one) {
            Flash::Playback& play = PlaybackOf(m, state, one);
            play.Advance(0.1);
            return play.Scripts().ToNumber(play.GetVariable(u"_root._xmouse"));
        };
        const auto moves_to = [&](int32_t x) { return all.mouse = { x, 40 }, StickInFilms(m, state, 0, name(u"MouseX"), 3, false); };
        const double before = mouse_in(top), left = mouse_in(other);
        Expect(!moves_to(130) && mouse_in(top) > before && mouse_in(other) == left, "it moves, for films that are seen");
        const double now = mouse_in(top);
        yes(*top->owner, u"bIgnoreMouseInput") = true;
        Expect(!moves_to(230) && mouse_in(top) == now, "unless one does not want it"), known.clear(), heard(top), heard(other);

        // Sticks
        const auto stick = [&](float amount, const char16_t* axis = u"XboxTypeS_LeftY") { return StickInFilms(m, state, 0, name(axis), amount, true); };
        stick(0.05f), stick(0.7f);
        Expect(heard(top).empty(), "a stick that is hardly moved"), stick(0.9f);
        Expect(heard(top) == as_key(38) && all.held[0].size() == 1, "its direction is a key"), stick(0.9f), wall += 0.9, stick(1);
        Expect(heard(top).empty(), "that is held"), wall += 0.2, stick(1);
        Expect(heard(top) == as_key(38), "and counts again after a while"), wall += 0.2, stick(1);
        Expect(heard(top).empty(), "but"), wall += 0.1, stick(1);
        Expect(heard(top) == as_key(38), "sooner"), stick(0.3f);
        Expect(heard(top) == as_key(38, false) && all.held[0].empty(), "until it is let go");
        Expect(!stick(1, u"XboxTypeS_RightY") && !stick(1, u"XboxTypeS_RightX") && heard(top).empty(), "other sticks are nothing");
        all.captured[top->owner] = { name(u"Gamepad_LeftStick_Down") };
        Expect(stick(0.3f), "a film that wants a direction has the stick"), all.captured.clear();
        Expect(!StickInFilms(m, state, 1, name(u"XboxTypeS_LeftY"), 1, true), "nobody there");

        // A film on something in the world
        all.on_textures = { sign }, all.captured[sign->owner] = { name(u"F9") };
        Expect(key(u"F9") && heard(sign) == as_key(120) && heard(top) == as_key(120) && !key(u"F8") && heard(sign).empty(), "one on a thing gets what it has asked for"), heard(top);

        // Another map of keys
        ReadFilmKeys(m, state, u"Bag");
        Expect(all.keys.size() == 1 && !key(u"Enter") && !key(u"XboxTypeS_X") && heard(top) == as_key(9), "a screen has its own keys"), ReadFilmKeys(m, state, u"Nowhere");
        Expect(all.keys == all.usual_keys && all.keys.at(name(u"MouseScrollDown")).button == 4, "or the usual ones");

        // A film that leaves out keys while others are held
        ScriptObject& interaction = make(u"OurGameGFx.OurGFxInteraction");
        const auto by_way = [&](const char16_t* which, KeyEvent event = KeyEvent::Pressed) { return KeyInInterface(m, state, interaction, 0, name(which), event), heard(top).size(); };
        const auto held = [&] { return Inside(m, interaction, u"PressedKeys").Get<ScriptArray>(u"Keys").count; };
        Expect(by_way(u"Up") == 1 && !held(), "films usually hear all keys");
        yes(*top->owner, u"bFilterKeys") = true;
        ScriptArray& list = Field<ScriptArray>(m, *top->owner, u"KeysToFilter");
        InsertInArray(ElementOf(m, *top->owner, u"KeysToFilter"), list, 0, 2);
        reinterpret_cast<ScriptName*>(list.data)[0] = name(u"Up"), reinterpret_cast<ScriptName*>(list.data)[1] = name(u"Down");
        Expect(by_way(u"Up") == 1 && by_way(u"Up", KeyEvent::Again) == 1 && by_way(u"Down") == 0 && by_way(u"Enter") == 1 && held() == 2, "of some only one at a time");
        Expect(by_way(u"Down", KeyEvent::Released) == 0 && by_way(u"Up", KeyEvent::Released) == 1 && by_way(u"Down") == 1 && held() == 2, "until it is let go");
        yes(*top->owner, u"bClearPressedKeys") = true;
        Expect(by_way(u"Enter", KeyEvent::Released) == 0 && !held() && !yes(*top->owner, u"bClearPressedKeys"), "or all are forgotten");
        all.open = { std::make_shared<InterfaceFilm>() }, all.open[0]->info = &file, all.focused[0] = all.open[0];
        bool refused = false;
        try
        {
            key(u"Tab");
        }
        catch (const ScriptError&)
        {
            refused = true;
        }
        Expect(refused, "a film belongs to a player");
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}
