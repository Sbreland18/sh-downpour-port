// Keys, sticks and the mouse for the films of the interface.
//
//   82A37ED0  OurGFxInteraction: a film can leave out keys (KeysToFilter) as long as another key is held
//   82987758  the film with the focus gets a key first, then those on textures that have asked for it
//   82987260  one film gets it: first its scripts (FilterButtonInput), then the film, as a key of Flash or a button of the mouse
//   82987BE0  the direction of a stick is a key that is pressed, held and let go
//   82982AB0  which key is which for a film: the settings [GFxUI.KeyMap] and [GFxUI.KeyMap:<name>]
//   82982EB8, 829832A0  the usual keys, and the sticks: [Engine.UIInputConfiguration]

#include "interface_films.h"

#include "playback.h"
#include "sequences.h"
#include "settings_files.h"
#include "text.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>

namespace Native
{
    using namespace Steps;

    namespace
    {
        using Film = std::shared_ptr<InterfaceFilm>;
        using FilmKey = InterfaceFilms::FilmKey;

        // 829832A0
        std::map<ScriptName, FilmKey> UsualKeys(ScriptMachine& m)
        {
            static constexpr std::pair<const char16_t*, int32_t> kNamed[] = {
                { u"Zero", 48 }, { u"One", 49 }, { u"Two", 50 }, { u"Three", 51 }, { u"Four", 52 }, { u"Five", 53 }, { u"Six", 54 }, { u"Seven", 55 }, { u"Eight", 56 }, { u"Nine", 57 },
                { u"NumPadZero", 96 }, { u"NumPadOne", 97 }, { u"NumPadTwo", 98 }, { u"NumPadThree", 99 }, { u"NumPadFour", 100 }, { u"NumPadFive", 101 }, { u"NumPadSix", 102 }, { u"NumPadSeven", 103 },
                { u"NumPadEight", 104 }, { u"NumPadNine", 105 }, { u"Multiply", 106 }, { u"Add", 107 }, { u"Subtract", 109 }, { u"Decimal", 110 }, { u"Divide", 111 },
                { u"Backspace", 8 }, { u"Tab", 9 }, { u"Clear", 12 }, { u"Enter", 13 }, { u"LeftShift", 16 }, { u"LeftControl", 17 }, { u"LeftAlt", 18 }, { u"RightShift", 16 }, { u"RightControl", 17 },
                { u"RightAlt", 18 }, { u"CapsLock", 20 }, { u"Escape", 27 }, { u"SpaceBar", 32 }, { u"PageUp", 33 }, { u"PageDown", 34 }, { u"End", 35 }, { u"Home", 36 }, { u"Left", 37 }, { u"Up", 38 },
                { u"Right", 39 }, { u"Down", 40 }, { u"Insert", 45 }, { u"Delete", 46 }, { u"Help", 47 }, { u"NumLock", 144 }, { u"ScrollLock", 145 }, { u"Semicolon", 186 }, { u"Equal", 187 }, { u"Comma", 188 },
                { u"Underscore", 189 }, { u"Period", 190 }, { u"Slash", 191 }, { u"Bar", 192 }, { u"LeftBracket", 219 }, { u"Backslash", 220 }, { u"RightBracket", 221 }, { u"Quote", 222 },
                { u"GAMEPAD_RS_Up", 112 }, { u"GAMEPAD_RS_Down", 113 }, { u"GAMEPAD_RS_Left", 114 }, { u"GAMEPAD_RS_Right", 115 }, { u"GAMEPAD_A", 96 }, { u"GAMEPAD_B", 97 }, { u"GAMEPAD_X", 98 },
                { u"GAMEPAD_Y", 99 }, { u"GAMEPAD_L1", 100 }, { u"GAMEPAD_L2", 101 }, { u"GAMEPAD_L3", 102 }, { u"GAMEPAD_R1", 103 }, { u"GAMEPAD_R2", 104 }, { u"GAMEPAD_R3", 105 }, { u"Start", 106 }, { u"Back", 107 },
            };
            static constexpr const char16_t* kButtons[] = { u"LeftMouseButton", u"RightMouseButton", u"MiddleMouseButton", u"MouseScrollUp", u"MouseScrollDown" };
            std::map<ScriptName, FilmKey> keys;
            for (char16_t c = u'0'; c <= u'Z'; c++)
                if (c <= u'9' || c >= u'A')
                    keys[m.NameFrom(std::u16string(1, c))] = { c };
            for (int32_t i = 1; i <= 12; i++)
                keys[m.NameFrom((i < 10 ? u"F" : u"F1") + std::u16string(1, char16_t(u'0' + i % 10)))] = { 111 + i };
            for (const auto& [name, code] : kNamed)
                keys[m.NameFrom(name)] = { code };
            for (int32_t i = 0; i < int32_t(std::size(kButtons)); i++)
                keys[m.NameFrom(kButtons[i])] = { 0, i };
            return keys;
        }

        const SettingsSection* Section(ScriptMachine& m, const char16_t* file, const std::u16string& name)
        {
            const SettingsFiles* const settings = m.World().Settings();
            return settings ? settings->Find(SettingsFiles::FileFor(file), name) : nullptr;
        }

        // 8235AA50: what follows "key=", up to a space, a comma or a bracket
        std::u16string ValueIn(const std::u16string& text, const std::u16string& key)
        {
            const size_t at = text.find(key + u"=");
            if (at == std::u16string::npos)
                return {};
            const size_t from = at + key.size() + 1;
            return text.substr(from, std::min(text.find_first_of(u" ,)", from), text.size()) - from);
        }

        // The rest of 829832A0, and 82982EB8
        void ReadOnce(ScriptMachine& m, EngineState& state)
        {
            InterfaceFilms& all = FilmsOf(state);
            if (std::exchange(all.keys_read, true))
                return;
            all.usual_keys = UsualKeys(m);
            if (all.keys.empty())
                ReadFilmKeys(m, state, {});
            all.sticks = SticksOfSettings(m);
            if (const SettingsSection* const times = Section(m, u"UI", u"Engine.UIInteraction"))
                for (const auto& [name, to] : { std::pair{ u"AxisRepeatDelay", &all.again_after }, { u"AxisRepeatDelayFirst", &all.first_again }, { u"AxisRepeatDelayNext", &all.next_again }, { u"UIJoystickDeadZone", &all.stick_edge } })
                    if (const std::u16string* const text = times->Find(name))
                        *to = ParseFloat(*text);
        }

        // 82988F30: which player has a controller; the first one, if none has it
        int32_t PlayerWith(ScriptMachine& m, EngineState& state, int32_t controller)
        {
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            for (int32_t i = 0; i < players.count; i++)
                if (Field<int32_t>(m, *At(players, i), u"ControllerId") == controller)
                    return i;
            return 0;
        }
        Film Focused(ScriptMachine& m, EngineState& state, int32_t controller) // 82988F88
        {
            const InterfaceFilms& all = FilmsOf(state);
            const size_t which = size_t(PlayerWith(m, state, controller));
            return which < all.focused.size() ? all.focused[which] : nullptr;
        }

        bool Among(const std::unordered_map<const ScriptObject*, std::set<ScriptName>>& sets, const ScriptObject* player, ScriptName key)
        {
            const auto it = sets.find(player);
            return it != sets.end() && it->second.contains({ key.index, 0 });
        }

        void ToAllThatHear(ScriptMachine& m, EngineState& state, const Flash::Playback::Input& input)
        {
            const InterfaceFilms& all = FilmsOf(state);
            for (const InterfaceFilms::Films* const films : { &all.open, &all.on_textures })
                for (const Film& film : *films)
                    if (film->shown && film->takes_keys)
                        PlaybackOf(m, state, film).Enter(input);
        }

        // 82987260
        bool KeyInFilm(ScriptMachine& m, EngineState& state, int32_t controller, const Film& film, ScriptName key, KeyEvent event)
        {
            InterfaceFilms& all = FilmsOf(state);
            if (!film->owner)
                throw ScriptError("a key for a film without a player");
            ScriptObject& player = *film->owner;
            if (!Field<bool>(m, player, u"bOnlyOwnerFocusable") && !Field<bool>(m, player, u"bDiscardNonOwnerInput"))
                controller = 0;
            const bool all_of_them = Field<bool>(m, player, u"bCaptureInput");
            if (event == KeyEvent::Again || event == KeyEvent::Released)
                if (const auto it = all.let_go.find(controller); it != all.let_go.end())
                    if (const auto at = std::find(it->second.begin(), it->second.end(), key); at != it->second.end())
                    {
                        if (event == KeyEvent::Released)
                            it->second.erase(at);
                        return true;
                    }
            if (player.pending_kill)
                return true;
            if (Field<bool>(m, player, u"bDiscardNonOwnerInput") && PlayerWith(m, state, controller) != Field<int32_t>(m, player, u"LocalPlayerOwnerIndex"))
                return true;
            if (m.AskWith(player, u"FilterButtonInput", controller, key, uint8_t(event)))
                return true;
            const auto it = all.keys.find(key);
            if (it == all.keys.end())
                return all_of_them;

            using Input = Flash::Playback::Input;
            const FilmKey as = it->second;
            constexpr int32_t kWheel = 3;
            if (as.button < 0 || as.code)
            {
                if (event > KeyEvent::Again)
                    return false;
                if (!film->takes_keys)
                    return all_of_them;
                Flash::Playback& play = PlaybackOf(m, state, film);
                play.SetVariable(u"_global.bIsKeyHold", event == KeyEvent::Again);
                play.Enter({ .kind = Input::Key, .what = as.code, .who = uint8_t(controller), .down = event != KeyEvent::Released });
                return Among(all.captured, &player, key) || all_of_them;
            }
            Input input{ .kind = Input::Mouse, .what = as.button, .x = float(all.mouse[0]), .y = float(all.mouse[1]) };
            if (as.button < kWheel)
            {
                if (event > KeyEvent::Released)
                    return false;
                input.event = event == KeyEvent::Pressed ? Flash::MouseEvent::Down : Flash::MouseEvent::Up;
            }
            else
            {
                if (event != KeyEvent::Pressed && event != KeyEvent::Again)
                    return all_of_them;
                input.event = Flash::MouseEvent::Wheel, input.what = 6 * as.button - 21;
            }
            ToAllThatHear(m, state, input);
            return all_of_them;
        }

        // 82987888: whether any film that is shown has asked for a key
        bool Wanted(const InterfaceFilms& all, ScriptName key)
        {
            for (const InterfaceFilms::Films* const films : { &all.open, &all.on_textures })
                for (const Film& film : *films)
                    if (film->shown && film->takes_keys && film->owner && Among(all.captured, film->owner, key))
                        return true;
            return false;
        }
    }

    std::map<ScriptName, InterfaceFilms::Stick> SticksOfSettings(ScriptMachine& m)
    {
        std::map<ScriptName, InterfaceFilms::Stick> all;
        if (const SettingsSection* const sticks = Section(m, u"Input", u"Engine.UIInputConfiguration"))
            for (const std::u16string* const one : sticks->List(u"AxisEmulationDefinitions"))
                if (const std::u16string axis = ValueIn(*one, u"AxisInputKey"); !axis.empty())
                    all[m.NameFrom(axis)] = { { m.NameFrom(ValueIn(*one, u"InputKeyToEmulate[0]")), m.NameFrom(ValueIn(*one, u"InputKeyToEmulate[1]")) }, Folded(ValueIn(*one, u"bEmulateButtonPress")) == u"true" };
        return all;
    }

    void ReadFilmKeys(ScriptMachine& m, EngineState& state, const std::u16string& map)
    {
        InterfaceFilms& all = FilmsOf(state);
        if (all.usual_keys.empty())
            all.usual_keys = UsualKeys(m);
        const SettingsSection* const section = Section(m, u"Input", map.empty() ? u"GFxUI.KeyMap" : u"GFxUI.KeyMap:" + map);
        all.keys.clear();
        const std::u16string* const full = section ? section->Find(u"FullKeyboard") : nullptr;
        if (!section || (full && (*full == u"1" || Folded(*full) == u"true")))
            all.keys = all.usual_keys;
        if (!section)
            return;
        for (const auto& [name, value] : section->Entries())
            if (Folded(name) != u"fullkeyboard")
                if (const auto it = all.usual_keys.find(m.NameFrom(value)); it != all.usual_keys.end())
                    all.keys[m.NameFrom(name)] = it->second;
    }

    bool KeyInFilms(ScriptMachine& m, EngineState& state, int32_t controller, ScriptName key, KeyEvent event)
    {
        InterfaceFilms& all = FilmsOf(state);
        ReadOnce(m, state);
        if (const Film film = Focused(m, state, controller); film && !Among(all.ignored, film->owner, key) && film->takes_keys && KeyInFilm(m, state, controller, film, key, event))
            return true;
        for (size_t i = 0; i < all.on_textures.size(); i++)
            if (const Film film = all.on_textures[i]; film->shown && film->takes_keys && Among(all.captured, film->owner, key))
            {
                KeyInFilm(m, state, controller, film, key, event);
                return true;
            }
        return false;
    }

    bool KeyInInterface(ScriptMachine& m, EngineState& state, ScriptObject& interaction, int32_t controller, ScriptName key, KeyEvent event)
    {
        // Which film the list of held keys is for, and the keys
        const Members pressed = Inside(m, interaction, u"PressedKeys");
        if (std::exchange(state.forgets_pressed_keys, false))
            pressed.Get<std::u16string>(u"MoviePathName").clear();
        const Film film = Focused(m, state, controller);
        if (ScriptObject* const player = film ? film->owner : nullptr; player && Is(m, *player, u"OurGameGFx.OurGFxMovie") && Field<bool>(m, *player, u"bFilterKeys"))
        {
            std::u16string& whose = pressed.Get<std::u16string>(u"MoviePathName");
            ScriptArray& keys = pressed.Get<ScriptArray>(u"Keys");
            const auto filtered = [&](ScriptName one) {
                const ScriptArray& list = Field<ScriptArray>(m, *player, u"KeysToFilter");
                const ScriptName* const all = reinterpret_cast<const ScriptName*>(list.data);
                return std::find(all, all + list.count, one) != all + list.count;
            };
            const auto held = [&] { return reinterpret_cast<ScriptName*>(keys.data); };
            const std::u16string path = PathOf(m, player);
            if (std::exchange(Field<bool>(m, *player, u"bClearPressedKeys"), false) || Folded(whose) != Folded(path))
                whose = path, ResizeArray(pressed.ElementOf(u"Keys"), keys, 0);
            const int32_t at = int32_t(std::find(held(), held() + keys.count, key) - held());
            if (event == KeyEvent::Pressed)
            {
                if (filtered(key) && std::any_of(held(), held() + keys.count, filtered))
                    return false;
                if (at == keys.count)
                    ResizeArray(pressed.ElementOf(u"Keys"), keys, at + 1), held()[at] = key;
            }
            else if (at == keys.count)
                return false;
            else if (event == KeyEvent::Released)
                RemoveFromArray(pressed.ElementOf(u"Keys"), keys, at, 1);
        }
        return KeyInFilms(m, state, controller, key, event);
    }

    void PointInFilm(ScriptMachine& m, EngineState& state, const std::shared_ptr<InterfaceFilm>& film, Flash::MouseEvent event, float x, float y)
    {
        PlaybackOf(m, state, film).Enter({ .kind = Flash::Playback::Input::Mouse, .event = event, .x = x, .y = y });
    }

    bool StickInFilms(ScriptMachine& m, EngineState& state, int32_t controller, ScriptName axis, float amount, bool gamepad)
    {
        InterfaceFilms& all = FilmsOf(state);
        ReadOnce(m, state);
        const Film film = Focused(m, state, controller);
        if (!film)
            return false;
        const bool taken = Field<bool>(m, *film->owner, u"bCaptureInput") || Wanted(all, axis);
        if (!gamepad || !film->takes_keys)
        {
            if (!Field<bool>(m, *film->owner, u"bIgnoreMouseInput"))
                ToAllThatHear(m, state, { .kind = Flash::Playback::Input::Mouse, .event = Flash::MouseEvent::Move, .x = float(all.mouse[0]), .y = float(all.mouse[1]) });
            return taken;
        }
        if (int32_t(amount * 10.0f) == 0)
            return taken;
        const auto it = all.sticks.find(axis);
        if (it == all.sticks.end() || !it->second.presses || controller < 0 || size_t(controller) >= all.held.size())
            return false;
        const InterfaceFilms::Stick& stick = it->second;
        std::vector<InterfaceFilms::Held>& held = all.held[size_t(controller)];
        const ScriptName key = stick.as[amount > 0.0f ? 0 : 1];
        const auto wanted = [&] { return taken || Wanted(all, stick.as[0]) || Wanted(all, stick.as[1]); };
        auto at = std::find_if(held.begin(), held.end(), [&](const InterfaceFilms::Held& one) { return one.axis == axis; });
        using namespace std::chrono;
        const double now = all.clock ? all.clock() : duration<double>(steady_clock::now().time_since_epoch()).count();
        KeyEvent event = KeyEvent::Pressed;
        if (!(std::fabs(amount) >= all.stick_edge))
        {
            if (at == held.end())
                return wanted();
            std::erase_if(held, [&](const InterfaceFilms::Held& one) { return one.axis == axis; });
            event = KeyEvent::Released;
        }
        else if (at == held.end())
            held.push_back({ axis, double(all.first_again * all.again_after) + now });
        else if (now < at->again)
            return wanted();
        else
            at->again = double(all.next_again * all.again_after) + now, event = KeyEvent::Again;
        return KeyInFilms(m, state, controller, key, event);
    }
}
