#include "player_keys.h"
#include "engine_turn.h"
#include "films.h"

#include "input_rules.h"
#include "input_sets.h"
#include "level_steps.h"
#include "map_address.h"
#include "map_changes.h"
#include "sequences.h"
#include "text.h"
#include "value_text.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <set>
#include <utility>

namespace Native
{
    using Steps::As, Steps::At, Steps::Is, Steps::WorldInfo;

    namespace
    {
        constexpr float kStickCounts = 0.25f, kPlayerDoesSomething = 0.4f;

        enum Opacity : uint8_t { kOpaque, kSemitransparent };

        bool IsNone(ScriptName name) { return name == ScriptName{}; }

        // What a layer hears
        struct Input
        {
            int32_t controller = 0;
            std::u16string command;
            enum : uint8_t { kNobodys, kDone, kOpen } answer = kOpen;
            ScriptName key, alias;
            PlayerKeys::Heard* heard = nullptr; // of the alias
            bool gamepad = false, ctrl = false, shift = false, alt = false;
            float amount = 0.0f;
            KeyEvent event = KeyEvent::Axis;
        };

        // ---- Text of commands ----

        bool IsLetterOrDigit(char16_t c) { return (c >= u'0' && c <= u'9') || (c >= u'A' && c <= u'Z') || (c >= u'a' && c <= u'z'); }

        // A command that is read from its start
        class Line
        {
        public:
            explicit Line(std::u16string text) : m_text(std::move(text)) {}
            // 8235B020: whether it goes on with a word, which it then steps over
            bool Takes(std::u16string_view word)
            {
                SkipSpaces();
                if (Folded(m_text.substr(m_at, word.size())) != Folded(std::u16string(word)) || (m_at + word.size() < m_text.size() && IsLetterOrDigit(m_text[m_at + word.size()])))
                    return false;
                m_at += word.size();
                SkipSpaces();
                return true;
            }
            // 8235B258: the next word, or what is in quotation marks
            std::u16string Word()
            {
                SkipSpaces();
                std::u16string word;
                if (Next() == u'"')
                {
                    for (m_at++; m_at < m_text.size() && Next() != u'"'; m_at++)
                    {
                        if (Next() == u'\\' && ++m_at == m_text.size())
                            break;
                        word += Next();
                    }
                    m_at += Next() == u'"';
                    return word;
                }
                while (m_at < m_text.size() && Next() != u' ' && Next() != u'\t')
                    word += m_text[m_at++];
                return word;
            }
            std::u16string Rest() const { return m_text.substr(m_at); }

        private:
            char16_t Next() const { return m_at < m_text.size() ? m_text[m_at] : u'\0'; }
            void SkipSpaces()
            {
                while (Next() == u' ' || Next() == u'\t')
                    m_at++;
            }
            std::u16string m_text;
            size_t m_at = 0;
        };

        // 8235B498: the commands of a line, which | divides
        std::vector<std::u16string> CommandsOf(const std::u16string& text)
        {
            std::vector<std::u16string> all;
            const auto ends = [](char16_t c) { return c == u'|' || c == u'\r' || c == u'\n'; };
            for (size_t at = 0; at < text.size();)
            {
                std::u16string one;
                bool quoted = false, comment = false;
                for (; at < text.size() && text[at] != u'\r' && text[at] != u'\n'; at++)
                {
                    comment = comment || (!quoted && text.compare(at, 2, u"//") == 0);
                    if (!quoted && text[at] == u'|')
                        break;
                    quoted ^= text[at] == u'"';
                    if (!comment)
                        one += text[at];
                }
                while (at < text.size() && ends(text[at]))
                    at++;
                all.push_back(std::move(one));
            }
            return all;
        }

        // 82358928: the number after a word such as "Speed=", which must not be the end of another one
        std::optional<std::u16string> After(const std::u16string& text, const std::u16string& word)
        {
            const std::u16string folded = Folded(text), wanted = Folded(word);
            for (size_t at = folded.find(wanted); at != std::u16string::npos; at = folded.find(wanted, at + 1))
                if (at == 0 || !IsLetterOrDigit(text[at - 1]))
                    return text.substr(at + word.size());
            return std::nullopt;
        }
        float NumberAfter(const std::u16string& text, const char16_t* word, float usual)
        {
            const auto found = After(text, word);
            return found ? ParseFloat(*found) : usual;
        }

        // ---- What the player's input knows ----

        ScriptObject& Part(ScriptMachine& m, ScriptObject& input, const char16_t* name)
        {
            ScriptObject* const part = m.Use(Field<ScriptObject*>(m, input, name));
            return part ? *part : throw ScriptError("a player's input without its layers or names");
        }
        ScriptName* NamesIn(const ScriptArray& list) { return reinterpret_cast<ScriptName*>(list.data); }
        int32_t Find(const ScriptArray& names, ScriptName name) { return int32_t(std::find(NamesIn(names), NamesIn(names) + names.count, name) - NamesIn(names)); }
        bool Holds(const ScriptArray& names, ScriptName name) { return Find(names, name) < names.count; }
        bool Hears(const ScriptArray& events, KeyEvent event) { return std::find(events.data, events.data + events.count, std::byte(event)) != events.data + events.count; }

        // Which set of names: by its own name, or the one in use. -1: none
        int32_t SetOfNames(ScriptMachine& m, ScriptObject& input, ScriptName set)
        {
            ScriptObject& aliases = Part(m, input, u"Aliases");
            if (IsNone(set))
                return Inside(m, aliases, u"ActiveAliasSet").Get<int32_t>(u"Dummy") - 1;
            const ScriptArray& sets = Field<ScriptArray>(m, aliases, u"AliasSets"); // 82A418A0
            for (int32_t i = 0; i < sets.count; i++)
                if (InList(m, aliases, u"AliasSets", sets, i).Get<ScriptName>(u"Name") == set)
                    return i;
            return -1;
        }
        // 82A416E8: what a key is called
        ScriptName AliasOf(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptName key, ScriptName set)
        {
            const PlayerKeys& keys = KeysOfPlayer(state, input);
            const int32_t which = SetOfNames(m, input, set);
            if (which < 0 || size_t(which) >= keys.names.size())
                return {};
            const auto found = keys.names[size_t(which)].find(key);
            return found == keys.names[size_t(which)].end() ? ScriptName{} : found->second;
        }
        // 82A417C0: the keys with a name
        const std::vector<ScriptName>* KeysNamed(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptName alias, int32_t set)
        {
            const auto all = state.named_keys.find(&Part(m, input, u"Aliases"));
            if (set < 0 || all == state.named_keys.end() || size_t(set) >= all->second.size())
                return nullptr;
            const auto found = all->second[size_t(set)].find(alias);
            return found == all->second[size_t(set)].end() ? nullptr : &found->second;
        }
        void NameKey(ScriptMachine& m, EngineState& state, ScriptObject& input, Input& in, ScriptName set)
        {
            in.alias = AliasOf(m, state, input, in.key, set);
            const int32_t which = SetOfNames(m, input, set);
            in.heard = KeysNamed(m, state, input, in.alias, which) ? &KeysOfPlayer(state, input).heard[{ which, in.alias }] : nullptr;
        }

        float TimeNow(ScriptMachine& m, const EngineState& state) { return Field<float>(m, *WorldInfo(state), u"TimeSeconds"); }

        // 82A44738
        Input InputFor(ScriptMachine& m, EngineState& state, ScriptObject& input, int32_t controller, ScriptName key, bool gamepad)
        {
            const ScriptArray& pressed = Field<ScriptArray>(m, input, u"PressedKeys");
            const auto one_of = [&](const char16_t* a, const char16_t* b) { return Holds(pressed, m.NameFrom(a)) || Holds(pressed, m.NameFrom(b)); };
            Input in;
            in.controller = controller, in.key = key, in.gamepad = gamepad;
            in.ctrl = one_of(u"LeftControl", u"RightControl"), in.shift = one_of(u"LeftShift", u"RightShift"), in.alt = one_of(u"LeftAlt", u"RightAlt");
            NameKey(m, state, input, in, {});
            return in;
        }

        template <typename T> void Give(const ScriptFunction& f, std::byte* values, size_t i, T value)
        {
            if (i >= f.parameters.size())
                return;
            if (f.parameters[i]->element_size != sizeof(T))
                throw ScriptError("something to call with other parameters");
            *reinterpret_cast<T*>(values + f.parameters[i]->offset) = value;
        }
        // ---- The layers ----

        // 82A46D88: something that the player can use nearby, or a command. A layer without a command for the key leaves it to others.
        bool HearGame(ScriptMachine& m, ScriptObject& layer, Input& in, KeyEvent event)
        {
            if (IsNone(in.alias))
                return false;
            const ScriptDelegate& use = Field<ScriptDelegate>(m, layer, u"__OnPerformInteraction__Delegate");
            if (event == KeyEvent::Pressed && !IsNone(use.function))
            {
                const ScriptArray& offers = Field<ScriptArray>(m, layer, u"Interactions");
                for (int32_t i = 0; i < offers.count; i++)
                    if (InList(m, layer, u"Interactions", offers, i).Get<ScriptName>(u"Input") == in.alias)
                    {
                        if (CallNamed(m, layer, use, [&](const ScriptFunction& f, std::byte* values) { Give(f, values, 0, i); }))
                            return true;
                        break;
                    }
            }
            const ScriptArray& bindings = Field<ScriptArray>(m, layer, u"Bindings");
            for (int32_t i = 0; i < bindings.count; i++)
                if (const Members one = InList(m, layer, u"Bindings", bindings, i); one.Get<ScriptName>(u"Name") == in.alias)
                {
                    in.command = one.Get<std::u16string>(u"Command");
                    return true;
                }
            return false;
        }

        // 82A46C28
        bool HearSystem(ScriptMachine& m, ScriptObject& layer, Input& in)
        {
            const ScriptArray& bindings = Field<ScriptArray>(m, layer, u"Bindings");
            for (int32_t i = 0; i < bindings.count; i++)
                if (const Members one = InList(m, layer, u"Bindings", bindings, i);
                    one.Get<ScriptName>(u"Name") == in.key && one.Get<bool>(u"Control") == in.ctrl && one.Get<bool>(u"Shift") == in.shift && one.Get<bool>(u"Alt") == in.alt)
                {
                    in.command = one.Get<std::u16string>(u"Command");
                    return true;
                }
            return false;
        }

        // 82A471B8 and 82A47120: the films of the interface, unless every controller is listened to
        bool HearFilms(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptObject& layer, const Input& in, bool stick)
        {
            if (!stick && in.event == KeyEvent::Again && !Holds(Field<ScriptArray>(m, layer, u"KeysToAllowRepeat"), in.key))
                return false;
            ScriptObject* const player = As(m, Field<ScriptObject*>(m, *m.Use(Field<ScriptObject*>(m, input, u"Outer")), u"Player"), u"Engine.LocalPlayer");
            ScriptObject* const view = player ? As(m, Field<ScriptObject*>(m, *player, u"ViewportClient"), u"OurGameInput.OurInputViewportClient") : nullptr;
            ScriptObject* const interaction = view ? As(m, FilmsOf(state).interaction, u"OurGameInput.OurInputGFxInteraction") : nullptr;
            if (!interaction || Field<bool>(m, *interaction, u"bAllowAllControllers") || Inside(m, *interaction, u"AssignData").Get<ScriptArray>(u"Keys").count > 0)
                return false;
            return stick ? StickInFilms(m, state, in.controller, in.key, in.amount, in.gamepad) : KeyInInterface(m, state, *interaction, in.controller, in.key, in.event);
        }

        // Functions 328 and 332 of a layer
        bool Hear(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptObject& layer, Input& in, bool stick)
        {
            if (Is(m, layer, u"OurGameInput.InputLayer_Application"))
                return HearSystem(m, layer, in);
            if (Is(m, layer, u"OurGameInput.InputLayer_Gui"))
                return HearFilms(m, state, input, layer, in, stick);
            if (Is(m, layer, u"OurGameInput.InputLayer_Rules"))
            {
                if (stick && !Holds(Field<ScriptArray>(m, layer, u"AxisNames"), in.key)) // 82A478D0
                    return false;
                return HearGame(m, layer, in, stick ? KeyEvent::Axis : in.event) || HearRules(m, layer, { in.alias, stick ? KeyEvent::Axis : in.event, in.amount, stick }); // 82A47880
            }
            if (Is(m, layer, u"OurGameInput.InputLayer_Game"))
                return HearGame(m, layer, in, stick ? KeyEvent::Axis : in.event);
            return false;
        }

        // Function 348 of the input, 82C67050: while a film covers the screen only the system hears the player
        bool MayHear(ScriptMachine& m, EngineState& state, ScriptObject& layer)
        {
            if (Is(m, layer, u"OurGameInput.InputLayer_Application"))
                return true;
            if (state.loading_films.plays && state.loading_films.plays())
                return false;
            if (ScriptObject* const first = FirstPlayer(m, state); first && Field<bool>(m, *first, u"bCinematicMode"))
                return true;
            ScriptObject* const game = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"SHGame.SHGameInfo");
            return game && Field<bool>(m, *game, u"bGameIsReadyToGo");
        }

        // Function 336 of a layer: 82A3D440, and with rules 82A47400
        bool HearsEvent(ScriptMachine& m, ScriptObject& layer, KeyEvent event)
        {
            return Hears(Field<ScriptArray>(m, layer, u"AcceptableEvents"), event)
                || (Is(m, layer, u"OurGameInput.InputLayer_Rules") && Hears(Field<ScriptArray>(m, layer, u"AggregatedAcceptableEvents"), event));
        }

        // 82A4CB68 and 82A4CD18: whether one of the layers has done something with it
        bool HearLayers(ScriptMachine& m, EngineState& state, ScriptObject& input, Input& in, bool stick)
        {
            const ScriptArray& layers = Field<ScriptArray>(m, Part(m, input, u"Layers"), u"Layers");
            for (int32_t i = 0; i < layers.count; i++)
            {
                ScriptObject& layer = *m.Use(At(layers, i));
                if (!Field<bool>(m, layer, u"bEnabled") || !MayHear(m, state, layer))
                    continue;
                const bool own_names = Is(m, layer, u"OurGameInput.InputLayer_Game") && !Field<bool>(m, layer, u"bUsesGlobalInputAliasSet"); // 82A4D938
                NameKey(m, state, input, in, own_names ? Inside(m, layer, u"ActiveCommandSet").Get<ScriptName>(u"InputAliases") : ScriptName{});
                const float amount = stick ? std::fabs(in.amount) : 1.0f;
                if (amount >= Field<float>(m, layer, u"DeltaTreshold") && HearsEvent(m, layer, stick ? KeyEvent::Axis : in.event) && Hear(m, state, input, layer, in, stick))
                {
                    RunCommand(m, state, input, in.command);
                    in.command.clear();
                    in.answer = Input::kDone;
                    if (Field<uint8_t>(m, layer, u"Opacity") == kSemitransparent)
                        break;
                }
                if (Field<uint8_t>(m, layer, u"Opacity") == kOpaque)
                {
                    in.answer = Input::kNobodys;
                    break;
                }
            }
            if (in.heard)
                *in.heard = { uint8_t(stick ? KeyEvent::Axis : in.event), TimeNow(m, state) };
            return in.answer != Input::kOpen;
        }

        // ---- What comes before the layers ----

        // Function 352, 82A451D8: a key that a level's script waits for is not for anybody else, if the script says so
        bool IsTrapped(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptName key, KeyEvent event)
        {
            bool& trapped = Field<bool>(m, input, u"bInputTrapped");
            trapped = false;
            if (!As(m, Field<ScriptObject*>(m, input, u"Outer"), u"OurGameInput.OurInputController"))
                return false;
            const auto filter = [&](ScriptName what, bool inactive) { return m.AskWith(input, u"FilterInput", what, inactive); };
            if (event == KeyEvent::Axis && filter(key, true)) // 82A45328: at once pressed and let go
            {
                filter(key, false);
                return trapped;
            }
            if (filter(key, event != KeyEvent::Released)) // 82A453E8
                return trapped;
            const auto& commands = KeysOfPlayer(state, input).commands; // 82A453F8
            if (const auto named = commands.find(key); named != commands.end() && !named->second.empty() && filter(m.NameFrom(named->second), event != KeyEvent::Released))
                return trapped;
            return false;
        }

        // 82A44568: of two directions of the cross that are pressed together only the first counts
        bool CrossCounts(ScriptMachine& m, EngineState& state, PlayerKeys& keys, ScriptName key, KeyEvent event)
        {
            constexpr const char16_t* kCross[] = { u"XboxTypeS_DPad_Up", u"XboxTypeS_DPad_Down", u"XboxTypeS_DPad_Right", u"XboxTypeS_DPad_Left" };
            const int32_t which = int32_t(std::find_if(std::begin(kCross), std::end(kCross), [&](const char16_t* one) { return m.NameFrom(one) == key; }) - std::begin(kCross));
            if (which == 4 || (event == KeyEvent::Released && which == keys.cross))
            {
                keys.cross = -1, keys.cross_since = 0.0f;
                return true;
            }
            if (event != KeyEvent::Pressed)
                return which == keys.cross;
            const float now = TimeNow(m, state);
            if (keys.cross != -1 && now - keys.cross_since <= keys.cross_wait)
                return false;
            keys.cross_since = now, keys.cross = which;
            return true;
        }
        bool IsCross(ScriptMachine& m, ScriptName key)
        {
            const auto is = [&](const char16_t* one) { return m.NameFrom(one) == key; };
            return is(u"XboxTypeS_DPad_Up") || is(u"XboxTypeS_DPad_Down") || is(u"XboxTypeS_DPad_Right") || is(u"XboxTypeS_DPad_Left");
        }

        // Functions 376 and 380, 82A454A8 and 82A45578
        bool BeforeKey(ScriptMachine& m, EngineState& state, PlayerKeys& keys, ScriptName key, KeyEvent event)
        {
            const auto down = keys.down.find(key);
            if (event == KeyEvent::Released || event == KeyEvent::Again)
                return down != keys.down.end();
            if (event == KeyEvent::Pressed)
                keys.down[key] = { TimeNow(m, state), 0 };
            return true;
        }
        void AfterKey(PlayerKeys& keys, ScriptName key, KeyEvent event)
        {
            const auto down = keys.down.find(key);
            if (down == keys.down.end() || down->second.state == 2)
                return;
            if (event == KeyEvent::Released)
                down->second.state = 2;
            else if (event == KeyEvent::Again)
                down->second.state = 1;
        }

        // Function 384, 82A45610: a key that is held counts as pressed anew once it has a new meaning
        KeyEvent PressedAnew(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptName key, KeyEvent event)
        {
            if (event != KeyEvent::Again)
                return event;
            ScriptArray& names = Field<ScriptArray>(m, input, u"KeyAliasesToReactivate");
            for (int32_t i = names.count; i-- > 0;)
                if (const std::vector<ScriptName>* const all = KeysNamed(m, state, input, NamesIn(names)[i], SetOfNames(m, input, {})); all && std::ranges::find(*all, key) != all->end())
                {
                    RemoveFromArray(ElementOf(m, input, u"KeyAliasesToReactivate"), names, i, 1);
                    return KeysOfPlayer(state, input).down.contains(key) ? event : KeyEvent::Pressed;
                }
            return event;
        }

        // 82C67188: and one that was held already when the game began to listen, for a command that wants to know its state
        KeyEvent PressedLater(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptName key, KeyEvent event)
        {
            if (event != KeyEvent::Again || KeysOfPlayer(state, input).down.contains(key))
                return event;
            if (ScriptObject* const films = LayerOfInput(m, &input, m.NameFrom(u"Gui")); films && Field<bool>(m, *films, u"bEnabled"))
                return event;
            ScriptObject* const game = LayerOfInput(m, &input, m.NameFrom(u"Game"));
            const ScriptName alias = game ? AliasOf(m, state, input, key, Inside(m, *game, u"ActiveCommandSet").Get<ScriptName>(u"Name")) : ScriptName{};
            if (IsNone(alias))
                return event;
            const ScriptArray& bindings = Field<ScriptArray>(m, *game, u"Bindings");
            for (int32_t i = 0; i < bindings.count; i++)
                if (const Members one = InList(m, *game, u"Bindings", bindings, i); one.Get<ScriptName>(u"Name") == alias)
                    return one.Get<bool>(u"bForceCheckState") ? KeyEvent::Pressed : event;
            return event;
        }

        bool NotePressed(ScriptMachine& m, ScriptObject& input, ScriptName key, KeyEvent event)
        {
            ScriptArray& pressed = Field<ScriptArray>(m, input, u"PressedKeys");
            const ObjectVariable& element = ElementOf(m, input, u"PressedKeys");
            if (event == KeyEvent::Released)
            {
                const int32_t before = pressed.count;
                for (int32_t i = pressed.count; i-- > 0;)
                    if (NamesIn(pressed)[i] == key)
                        RemoveFromArray(element, pressed, i, 1);
                return pressed.count != before;
            }
            if (event != KeyEvent::Pressed)
                return true;
            if (Holds(pressed, key))
                return false;
            InsertInArray(element, pressed, pressed.count, 1);
            NamesIn(pressed)[pressed.count - 1] = key;
            return true;
        }

        // 827C1B28 and 827C16D0: what the engine's own input does, whose keys the layers have replaced
        void RefuseBindings(ScriptMachine& m, ScriptObject& input)
        {
            if (Field<ScriptArray>(m, input, u"Bindings").count > 0)
                throw NotWritten("keys that are bound without the input layers");
        }

        bool Listens(ScriptMachine& m, ScriptObject& input)
        {
            return Field<bool>(m, input, u"bUseOurInputSystem") && (Field<bool>(m, input, u"bIsFlushing") || !Field<bool>(m, input, u"bIgnoreInput"));
        }

        // ---- Commands ----

        // 827C0990 and 827C0B00: a variable that keys and sticks may change, of the input or of whom it belongs to
        std::byte* Changes(ScriptMachine& m, ScriptObject& input, ScriptName name, VariableType type)
        {
            constexpr uint64_t kInput = 0x4;
            if (IsNone(name))
                return nullptr;
            const ScriptName outer = m.NameFrom(u"Outer");
            for (ScriptObject* o = m.Use(&input); o && o->type;)
            {
                for (const ObjectType* t = o->type; t; t = t->parent)
                    for (const ObjectVariable& v : t->variables)
                        if (v.name == name && v.type == type && (v.flags & kInput))
                            return o->data + v.offset;
                const auto next = o->type->by_name.find(outer); // a level and what it lies in have no variables
                o = next == o->type->by_name.end() ? nullptr : m.Use(*reinterpret_cast<ScriptObject**>(o->data + next->second->offset));
            }
            return nullptr;
        }

        bool IsGamepadKey(ScriptMachine& m, ScriptName key) // function 324, 827C1D18
        {
            const std::u16string name = Folded(m.World().Names().Text(key));
            return name != u"gamepad_leftstick" && name != u"gamepad_rightstick" && (name.starts_with(u"xboxtypes_") || name.starts_with(u"gamepad_") || name.starts_with(u"sixaxis_"));
        }

        // Function 312, 827C0F90: the commands of the input itself
        bool OwnCommand(ScriptMachine& m, ScriptObject& input, const std::u16string& command)
        {
            Line line(command);
            const KeyEvent event = KeyEvent(Field<uint8_t>(m, input, u"CurrentEvent"));
            const auto button = [&]() -> uint8_t* {
                const std::u16string name = line.Word(); // the original writes to the log if there is none
                return name.empty() ? nullptr : reinterpret_cast<uint8_t*>(Changes(m, input, m.NameFrom(name), VariableType::Byte));
            };
            if (line.Takes(u"Button"))
            {
                if (uint8_t* const b = button(); b && event == KeyEvent::Pressed)
                    *b = 1;
                else if (b && event == KeyEvent::Released)
                    *b = 0;
                return true;
            }
            if (const bool pulse = line.Takes(u"Pulse"); pulse || line.Takes(u"Toggle"))
            {
                if (uint8_t* const b = button(); b && event == KeyEvent::Pressed)
                    *b = pulse ? 1 : uint8_t(*b ^ 0x80);
                return true;
            }
            if (line.Takes(u"Count"))
            {
                if (uint8_t* const b = button())
                    ++*b;
                else
                    m.Warn("a command that counts with a button that is not there");
                return true;
            }
            if (line.Takes(u"Axis"))
            {
                const std::u16string name = line.Word();
                float* const axis = name.empty() ? nullptr : reinterpret_cast<float*>(Changes(m, input, m.NameFrom(name), VariableType::Float));
                if (!axis)
                    m.Warn("a command for an axis that is not there");
                if (!axis || event != KeyEvent::Axis)
                    return true;
                const std::u16string rest = line.Rest();
                const float speed = NumberAfter(rest, u"Speed=", 1.0f), dead = NumberAfter(rest, u"DeadZone=", 0.0f), absolute = NumberAfter(rest, u"AbsoluteAxis=", 0.0f);
                const auto inverted = After(rest, u"Invert=");
                float& amount = Field<float>(m, input, u"CurrentDelta");
                if (dead > 0.0f && dead < 1.0f)
                {
                    const float beyond = std::fabs(amount) - dead, part = (-beyond >= 0.0f ? 0.0f : beyond) / (1.0f - dead);
                    amount = amount > 0.0f ? part : -part;
                }
                const float scale = absolute != 0.0f ? Field<float>(m, input, u"CurrentDeltaTime") * absolute * speed : speed;
                const float by = amount * float(inverted ? ParseInt(*inverted) : 1) * scale;
                ScriptName& last = Field<ScriptName>(m, input, u"LastAxisKeyName"); // function 320, 827C21F8
                const ScriptName none = m.NameFrom(u"Name"); // the original's word for no key, number 84
                if (by != 0.0f)
                {
                    if (IsGamepadKey(m, last))
                        Field<bool>(m, input, u"bUsingGamepad") = true;
                    else if (last != none)
                        Field<bool>(m, input, u"bUsingGamepad") = false;
                }
                *axis += by;
                last = none;
                return true;
            }
            if (line.Takes(u"KeyBinding")) // 827C13DC: writes what a key is bound to into the log
            {
                RefuseBindings(m, input);
                return true;
            }
            if (const ScriptName name = m.NameFrom(line.Word()); !IsNone(name)) // 827C14D0: a command that the settings have under this name
            {
                const ScriptArray& bindings = Field<ScriptArray>(m, input, u"Bindings");
                for (int32_t i = bindings.count; i-- > 0;)
                    if (InList(m, input, u"Bindings", bindings, i).Get<ScriptName>(u"Name") == name)
                        RefuseBindings(m, input);
            }
            return false;
        }

        constexpr const char16_t* kClosing = u"Closing by request";

        void SayInConsole(ScriptMachine& m, EngineState& state, const std::u16string& what) // 8269FD88
        {
            ScriptObject* const window = m.Use(Field<ScriptObject*>(m, *m.Use(state.engine), u"GameViewport"));
            if (ScriptObject* const console = window ? Field<ScriptObject*>(m, *window, u"ViewportConsole") : nullptr)
                m.Tell(*m.Use(console), u"OutputText", what);
        }

        // 8269EF78 and 8269CA38: a command that the input does not know is for one of those around the player. What the engine's developers had is left out.
        bool PlayersCommand(ScriptMachine& m, EngineState& state, ScriptObject& controller, const std::u16string& command, std::u16string& said)
        {
            if (Line line(command); line.Takes(u"CancelMatinee"))
                return Steps::LeaveOutFilms(m, state, controller, ParseFloat(line.Rest())), true;
            if (Line line(command); line.Takes(u"OPEN")) // 825C0078
                return TravelTo(m, state, line.Rest(), Travel::Partial), true;
            if (Line line(command); line.Takes(u"GAMMA")) // 82520658
            {
                const std::u16string amount = line.Word();
                state.gamma = amount.empty() ? std::nullopt : std::optional(std::clamp(ParseFloat(amount), 0.5f, 5.0f)); // without a number as at first
                return true;
            }
            if (Line line(command); line.Takes(u"EXIT") || line.Takes(u"QUIT")) // 825C1A80
                return said = kClosing, state.quits = true;
            if (Line line(command); line.Takes(u"DISCONNECT"))
            {
                const Members last = Inside(m, *m.Use(state.engine), u"LastURL");
                MapAddress address = AddressIn(last);
                std::erase_if(address.options, [](const std::u16string& one) { return Folded(one) == u"listen" || Folded(one) == u"lan"; }); // 8275E138
                KeepAddress(last, address);
                if (!line.Takes(u"LOCAL")) // then only a connection to others would end, and there is none
                    TravelTo(m, state, u"?closed", Travel::Absolute);
                return true;
            }
            ScriptObject* const body = Field<ScriptObject*>(m, controller, u"Pawn");
            std::vector<ScriptObject*> all{ Field<ScriptObject*>(m, controller, u"PlayerInput"), &controller, body };
            if (body)
                all.insert(all.end(), { Field<ScriptObject*>(m, *m.Use(body), u"InvManager"), Field<ScriptObject*>(m, *body, u"Weapon") });
            all.insert(all.end(), { Field<ScriptObject*>(m, controller, u"myHUD"), Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), Field<ScriptObject*>(m, controller, u"CheatManager") });
            const ScriptArray& listeners = Field<ScriptArray>(m, controller, u"Interactions");
            for (int32_t i = 0; i < listeners.count; i++)
                all.push_back(At(listeners, i));
            return std::ranges::any_of(all, [&](ScriptObject* one) { return one && CallByText(m, *m.Use(one), command); });
        }

        // Function 372, 82A45858
        void RunLine(ScriptMachine& m, EngineState& state, ScriptObject& input, const std::u16string& text)
        {
            ScriptObject* const controller = As(m, Field<ScriptObject*>(m, input, u"Outer"), u"Engine.PlayerController");
            const PlayerKeys& keys = KeysOfPlayer(state, input);
            const auto down = keys.down.find(Field<ScriptName>(m, input, u"CurrentKey"));
            const int held = down == keys.down.end() ? 3 : down->second.state;
            const std::u16string whole = Folded(text);
            // 82A44658: a command that does something once its key is held for longer does no more when the key is let go after that, unless it says so
            const std::u16string after_long = whole.find(u"ondelayedrelease") != std::u16string::npos || whole.find(u"onhold") != std::u16string::npos ? u"OnDelayedRelease" : u"OnRelease";
            for (const std::u16string& one : CommandsOf(text))
            {
                Line line(one);
                const bool lets_go = Field<bool>(m, input, u"bIsFlushing");
                const KeyEvent event = KeyEvent(Field<uint8_t>(m, input, u"CurrentEvent"));
                bool now;
                if (lets_go)
                    now = line.Takes(u"OnFlush");
                else if (event == KeyEvent::Pressed)
                    now = true;
                else if (event == KeyEvent::Released)
                    now = line.Takes(held == 1 ? after_long : u"OnRelease");
                else
                    now = event == KeyEvent::Again && held == 0 && line.Takes(u"OnHold");
                const std::u16string command = line.Rest();
                if (now)
                {
                    if (std::u16string answer; !CallByText(m, input, command) && !OwnCommand(m, input, command) && controller && Field<ScriptObject*>(m, *controller, u"Player"))
                        PlayersCommand(m, state, *controller, command, answer); // it may be one for the engine's developers, or for nobody
                }
                else if (!lets_go)
                    OwnCommand(m, input, command);
            }
        }
    }

    PlayerKeys& KeysOfPlayer(EngineState& state, const ScriptObject& input)
    {
        std::shared_ptr<PlayerKeys>& keys = state.player_keys[&input];
        if (!keys)
            keys = std::make_shared<PlayerKeys>();
        return *keys;
    }

    bool CallByText(ScriptMachine& m, ScriptObject& object, const std::u16string& text)
    {
        constexpr uint32_t kExec = 0x200;
        constexpr uint64_t kOptional = 0x10;
        Line line(text);
        const ScriptName name = m.NameFrom(line.Word());
        const ScriptFunction* const f = IsNone(name) ? nullptr : m.FindFunction(object, name);
        if (!f || !(f->definition->flags & kExec))
            return false;
        std::vector<std::byte> values(f->type->size);
        ConstructValues(*f->type, values.data());
        ValueReader reader(m.Program(), m.World(), &object);
        const std::u16string all = line.Rest();
        const char16_t* at = all.c_str();
        bool good = true;
        uint64_t left_out = 0;
        for (size_t i = 0; i < f->parameters.size() && !left_out; i++)
        {
            const ObjectVariable& v = *f->parameters[i];
            if (v.type == VariableType::Object && i == 0) // 8236C7D0: may be whoever gives the command
                throw NotWritten("a command with an object as its first parameter");
            for (; *at == u' ' || *at == u'\t' || *at == u'\r' || *at == u'\n' || *at == u';'; at++) // 8236C7F4: ; begins a comment
                if (*at == u';')
                    while (at[1] && at[1] != u'\r' && at[1] != u'\n')
                        at++;
            const char16_t* const end = reader.Read(v, at, values.data() + v.offset, i + 1 == f->parameters.size() ? ValueReader::Place::Alone : ValueReader::Place::Inside);
            if (end && end != at)
                at = end;
            else // this one and all after it
                good = (v.flags & kOptional) != 0, left_out = ~uint64_t(0) << i;
        }
        if (!good)
            m.Warn("a command without one of its parameters");
        else
            m.Call(object, *f, values.data(), nullptr, left_out);
        DestroyValues(*f->type, values.data());
        return true;
    }

    void CloseGame(ScriptMachine& m, EngineState& state)
    {
        SayInConsole(m, state, kClosing);
        state.quits = true;
    }

    std::u16string CommandForPlayer(ScriptMachine& m, EngineState& state, ScriptObject& controller, const std::u16string& text)
    {
        std::u16string said;
        if (!Field<ScriptObject*>(m, controller, u"Player"))
            return said;
        for (const std::u16string& one : CommandsOf(text))
            if (std::u16string answer; Field<ScriptObject*>(m, controller, u"Player")) // a command before may have ended the player
            {
                if (!PlayersCommand(m, state, controller, one, answer))
                    m.Warn("a command that nobody knows"), answer = u"Command not recognized";
                if (!answer.empty())
                    said += answer + u"\n", SayInConsole(m, state, answer);
            }
        return said;
    }

    void RunCommand(ScriptMachine& m, EngineState& state, ScriptObject& input, const std::u16string& command)
    {
        if ((!Field<bool>(m, input, u"bIsFlushing") && Field<bool>(m, input, u"bIgnoreInput")) || command.empty())
            return;
        const auto& named = KeysOfPlayer(state, input).commands;
        const auto found = named.find(m.NameFrom(command));
        RunLine(m, state, input, found != named.end() && !found->second.empty() ? found->second : command);
    }

    bool KeyForPlayer(ScriptMachine& m, EngineState& state, ScriptObject& input, int32_t controller, ScriptName key, KeyEvent event, float amount, bool gamepad)
    {
        PlayerKeys& keys = KeysOfPlayer(state, input);
        event = PressedLater(m, state, input, key, event);
        state.input_checked = 0.0f;
        // 82A44A98
        RenewInput(m, state, input);
        event = PressedAnew(m, state, input, key, event);
        if (IsTrapped(m, state, input, key, event))
        {
            if (event <= KeyEvent::Released && !NotePressed(m, input, key, event))
                return false;
            BeforeKey(m, state, keys, key, event);
            AfterKey(keys, key, event);
            return true;
        }
        // 827C1B28
        const std::u16string name = Folded(m.World().Names().Text(key));
        const bool changes_others = name == u"leftshift" || name == u"rightshift" || name == u"leftcontrol" || name == u"rightcontrol" || name == u"leftalt" || name == u"rightalt";
        if (!changes_others)
            Field<bool>(m, input, u"bUsingGamepad") = gamepad;
        ScriptName& last = Field<ScriptName>(m, input, u"LastAxisKeyName");
        if (IsGamepadKey(m, last))
            Field<bool>(m, input, u"bUsingGamepad") = true;
        if (NotePressed(m, input, key, event))
        {
            Field<uint8_t>(m, input, u"CurrentEvent") = uint8_t(event);
            Field<float>(m, input, u"CurrentDelta") = Field<float>(m, input, u"CurrentDeltaTime") = 0.0f;
            RefuseBindings(m, input);
        }
        last = m.NameFrom(u"Name");

        if (!Listens(m, input) || (Field<bool>(m, input, u"bFilterDPadAxis") && !CrossCounts(m, state, keys, key, event)) || !BeforeKey(m, state, keys, key, event))
            return false;
        Field<ScriptName>(m, input, u"CurrentKey") = key;
        Input in = InputFor(m, state, input, controller, key, gamepad);
        in.amount = amount, in.event = event;
        const bool heard = HearLayers(m, state, input, in, false);
        AfterKey(keys, key, event);
        return heard;
    }

    bool StickForPlayer(ScriptMachine& m, EngineState& state, ScriptObject& input, int32_t controller, ScriptName axis, float amount, float seconds, bool gamepad)
    {
        PlayerKeys& keys = KeysOfPlayer(state, input);
        if (std::fabs(amount) >= kPlayerDoesSomething)
            state.input_checked = 0.0f;
        keys.sticks[axis] = amount;
        // 82A44CC8
        RenewInput(m, state, input);
        if (std::fabs(amount) >= kStickCounts && IsTrapped(m, state, input, axis, KeyEvent::Axis))
            return true;
        const bool mouse_x = axis == m.NameFrom(u"MouseX"), mouse_y = axis == m.NameFrom(u"MouseY"); // 827C1C98
        if (mouse_x && Field<float>(m, input, u"SmoothedMouse") > 0.0f)
        {
            Field<float>(m, input, u"MouseSamplingTotal") += seconds;
            Field<int32_t>(m, input, u"MouseSamples")++;
        }
        Field<ScriptName>(m, input, u"LastAxisKeyName") = axis;
        float& now = Field<float>(m, input, u"CurrentDelta");
        now = amount, Field<float>(m, input, u"CurrentDeltaTime") = seconds;
        Field<uint8_t>(m, input, u"CurrentEvent") = uint8_t(KeyEvent::Axis);
        RefuseBindings(m, input);

        if (!Listens(m, input) || IsCross(m, axis))
            return false;
        if (mouse_x || mouse_y)
        {
            const auto ask = [&](ScriptObject& object, const char16_t* name, const std::function<void(const ScriptFunction&, std::byte*)>& fill) {
                const ScriptFunction* const f = m.FindFunction(object, m.NameFrom(name));
                if (!f || !f->result || f->result->type != VariableType::Float)
                    throw ScriptError("a player's input without one of its functions");
                float answer = 0.0f;
                m.Event(object, *f, [&](std::byte* values) { fill(*f, values); }, {}, reinterpret_cast<std::byte*>(&answer));
                return answer;
            };
            const float by_view = !Field<bool>(m, input, u"bEnableFOVScaling") ? 1.0f
                : float(double(ask(*m.Use(Field<ScriptObject*>(m, input, u"Outer")), u"GetFOVAngle", [](const ScriptFunction&, std::byte*) {})) * 0.01111);
            const float smooth = ask(input, u"OurSmoothMouse", [&](const ScriptFunction& f, std::byte* values) { Give(f, values, 0, amount), Give(f, values, 1, seconds), Give(f, values, 2, int32_t(!mouse_x)); });
            now = amount = Field<float>(m, input, u"MouseMovementMultiplier") * Field<float>(m, input, u"MouseSensitivity") * smooth * by_view;
        }
        Input in = InputFor(m, state, input, controller, axis, gamepad);
        in.amount = amount;
        if (HearLayers(m, state, input, in, true) && in.answer == Input::kDone)
            return true;
        const auto stick = keys.directions.find(axis); // function 356, 82A45298: otherwise as the key of its direction
        if (stick == keys.directions.end())
            return false;
        const ScriptName direction = stick->second.as[amount >= 0.0f ? 0 : 1];
        now = amount = std::fabs(amount);
        Field<ScriptName>(m, input, u"CurrentKey") = {};
        in = InputFor(m, state, input, controller, direction, gamepad);
        in.amount = amount;
        return HearLayers(m, state, input, in, true);
    }

    void LetGoOfKeys(ScriptMachine& m, EngineState& state, ScriptObject& input)
    {
        bool& lets_go = Field<bool>(m, input, u"bIsFlushing");
        if (lets_go)
            return;
        lets_go = true;
        ScriptObject* const controller = m.Use(Field<ScriptObject*>(m, input, u"Outer"));
        if (ScriptObject* const player = controller ? As(m, Field<ScriptObject*>(m, *controller, u"Player"), u"Engine.LocalPlayer") : nullptr)
        {
            const int32_t number = Field<int32_t>(m, *player, u"ControllerId");
            const ScriptArray& pressed = Field<ScriptArray>(m, input, u"PressedKeys");
            for (const ScriptName key : std::vector<ScriptName>(NamesIn(pressed), NamesIn(pressed) + pressed.count))
            {
                CallNamed(m, input, Field<ScriptDelegate>(m, input, u"__OnReceivedNativeInputKey__Delegate"), [&](const ScriptFunction& f, std::byte* values) {
                    Give(f, values, 0, number), Give(f, values, 1, key), Give(f, values, 2, uint8_t(KeyEvent::Released)), Give(f, values, 3, 0.0f), Give(f, values, 4, false);
                });
                KeyForPlayer(m, state, input, number, key, KeyEvent::Released, 0.0f, false);
            }
        }
        ResizeArray(ElementOf(m, input, u"PressedKeys"), Field<ScriptArray>(m, input, u"PressedKeys"), 0);
        KeysOfPlayer(state, input).down.clear();
        lets_go = false;
    }
}
