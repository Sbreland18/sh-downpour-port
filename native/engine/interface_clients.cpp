#include "interface_screens.h"

#include "hands.h"
#include "input_hints.h"
#include "input_rules.h"
#include "interface_films.h"
#include "level_steps.h"
#include "notices.h"
#include "playback.h"
#include "screen_clouds.h"
#include "sequences.h"
#include "sounds.h"
#include "text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <string>

namespace Native
{
    using namespace Steps;

    namespace
    {
        using Answers = std::vector<Flash::Value>;

        ScriptObject* OuterOf(ScriptMachine& m, ScriptObject& o) { return Field<ScriptObject*>(m, o, u"Outer"); }
        // The screen that a client belongs to. 82A3AC78, 82ADA6D0, 82AF7268, 82AF7100
        ScriptObject* ScreenOf(ScriptMachine& m, ScriptObject& client, const char16_t* kind = u"OurGameGFx.GuiScreen") { return As(m, OuterOf(m, client), kind); }
        ScriptObject& NeededScreen(ScriptMachine& m, ScriptObject& client, const char16_t* kind)
        {
            ScriptObject* const screen = ScreenOf(m, client, kind);
            return screen ? *screen : throw ScriptError("a client without its screen");
        }
        ScriptObject* InputOf(ScriptMachine& m, EngineState& state) // 82ADAA18
        {
            ScriptObject* const player = FirstPlayer(m, state);
            return player ? As(m, Field<ScriptObject*>(m, *player, u"PlayerInput"), u"SHGame.SHPlayerInput") : nullptr;
        }

        // 82A38528: a film asked something, with a number by which it knows the answer again
        void Respond(ScriptMachine& m, EngineState& state, ScriptObject& client, int32_t question, Answers answers)
        {
            ScriptObject* const screen = ScreenOf(m, client);
            ScriptObject* const movie = screen ? Field<ScriptObject*>(m, *screen, u"Movie") : nullptr;
            const auto film = movie ? FilmsOf(state).Of(movie) : nullptr;
            if (!film)
                return;
            answers.insert(answers.begin(), Flash::Value(double(question)));
            PlaybackOf(m, state, film).Invoke(u"respond", answers);
        }

        // 82ADE288, 82ADD9E0: what a film takes apart again
        void Say(std::u16string& to, const char16_t* name, const std::u16string& value) { to += std::u16string(name) + u"=" + value + u"|"; }
        void Say(std::u16string& to, const char16_t* name, bool value) { Say(to, name, std::u16string(value ? u"true" : u"false")); }
        std::u16string Number(int32_t v) { return Flash::Machine::NumberText(v); }

        std::u16string InSmallLetters(std::u16string text) // 82343400
        {
            for (char16_t& c : text)
                if (c >= u'A' && c <= u'Z')
                    c = char16_t(c + 32);
            return text;
        }

        std::vector<ScriptName> Names(const ScriptArray& list)
        {
            const ScriptName* const first = reinterpret_cast<const ScriptName*>(list.data);
            return { first, first + list.count };
        }

        // 82A36278 (function 288 of OurGameGFx.AvatarCache)
        ScriptObject* PictureAt(ScriptMachine& m, ScriptObject& known, const std::u16string& path)
        {
            enum : uint8_t { kNothing, kNoPath, kNoPackage };
            uint8_t& error = Field<uint8_t>(m, known, u"LastError");
            error = path.empty() ? kNoPath : kNothing;
            if (path.empty())
                return nullptr;
            ScriptArray& all = Field<ScriptArray>(m, known, u"Cache");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const one = reinterpret_cast<ScriptObject**>(all.data)[i]; Folded(PathOf(m, one)) == Folded(path))
                    return one;
            ScriptObject* const found = m.World().Find(path); // 82A365B0
            if (!found && path.find(u'.') == std::u16string::npos)
                return error = kNoPackage, nullptr;
            if (!found)
                throw NotWritten("loading a picture of a key");
            InsertInArray(ElementOf(m, known, u"Cache"), all, all.count, 1);
            return reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = found;
        }

        // 82A41F98
        ScriptObject* PictureOf(ScriptMachine& m, EngineState& state, const ScriptObject* pictures, ScriptName key)
        {
            ScriptObject* const game = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"OurGameGFx.OurGFxGameInfo");
            ScriptObject* const known = game ? Field<ScriptObject*>(m, *game, u"AvatarCache") : nullptr;
            const auto all = state.key_pictures.find(pictures);
            if (!known || all == state.key_pictures.end())
                return nullptr;
            const auto path = all->second.find(key);
            return path == all->second.end() ? nullptr : PictureAt(m, *known, path->second);
        }

        // 82ABC5B8: the picture of the key for something, on a gamepad if it is on one
        ScriptObject* PictureFor(ScriptMachine& m, EngineState& state, ScriptName what)
        {
            ScriptObject* const input = InputOf(m, state);
            if (!input)
                return nullptr;
            NamedKeys its = KeysNamed(m, state, *input, what);
            if (its.keys.empty())
                its.keys = { its.name };
            const ScriptObject* const pictures = Field<ScriptObject*>(m, *input, u"Avatars");
            const ScriptName key = GamepadKeyOf(m, its.keys), whole = key == ScriptName{} ? what : its.With(m, key);
            ScriptObject* const found = PictureOf(m, state, pictures, whole);
            return found || whole == key || key == ScriptName{} ? found : PictureOf(m, state, pictures, key);
        }

        // 82ABC810: the keys for something by their numbers in films
        std::u16string FilmKeysFor(ScriptMachine& m, EngineState& state, std::vector<ScriptName> names)
        {
            InterfaceFilms& all = FilmsOf(state);
            if (all.usual_keys.empty())
                ReadFilmKeys(m, state, {});
            std::u16string out = u"[";
            for (size_t i = 0; i < names.size(); i++) // it grows
            {
                const InterfaceFilms::FilmKey* found = nullptr;
                for (const auto* const keys : { &all.keys, &all.usual_keys })
                    if (const auto one = keys->find(names[i]); !found && one != keys->end())
                        found = &one->second;
                if (found) // 0 for a button of the mouse
                {
                    out += Number(found->code) + u",";
                    continue;
                }
                ScriptObject* const input = InputOf(m, state);
                if (!input)
                    throw ScriptError("keys without a player");
                const std::vector<ScriptName> more = KeysNamed(m, state, *input, names[i]).keys;
                if (more.empty())
                    m.Warn("a key that films do not know");
                if (names.size() + more.size() > 1000)
                    throw ScriptError("a name for keys that stands for itself");
                names.insert(names.end(), more.begin(), more.end());
            }
            return out + u"]";
        }

        // 82ABCBF8: a SHGame.GuiScreenSH.GuiAction for a film
        std::u16string ActionText(ScriptMachine& m, EngineState& state, const Members& action)
        {
            const std::u16string name = m.World().Names().Text(action.Get<ScriptName>(u"Ident"));
            const ScriptName line = action.Get<ScriptName>(u"TextID");
            const bool shows = action.Get<bool>(u"ShowHint");
            std::u16string out;
            Say(out, u"id", name);
            Say(out, u"text", line == ScriptName{} ? name + u"_Text" : TextOf(m, state, line));
            Say(out, u"visible", shows);
            const std::vector<ScriptName> keys = Names(action.Get<ScriptArray>(u"Keys"));
            if (keys.empty())
                return out;
            if (shows) // 82ABC7B8
            {
                const ScriptName key = InputOf(m, state) ? GamepadKeyOf(m, keys) : ScriptName{}; // 82ABC2C0
                Say(out, u"image", AddressOf(m, PictureFor(m, state, key == ScriptName{} ? keys[0] : key)));
            }
            Say(out, u"keys", FilmKeysFor(m, state, keys));
            Say(out, u"keyState", InSmallLetters(action.Get<std::u16string>(u"KeyState")));
            return out;
        }

        // Of a screen's list the entry with this name
        std::optional<Members> Named(ScriptMachine& m, ScriptObject& screen, const char16_t* list, ScriptName name)
        {
            const ScriptArray& all = Field<ScriptArray>(m, screen, list);
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, screen, list, all, i); one.Get<ScriptName>(u"Ident") == name)
                    return one;
            return std::nullopt;
        }

        void Play(ScriptMachine& m, EngineState& state, ScriptObject& screen, ScriptName name) // 82C6F408
        {
            if (const auto one = Named(m, screen, u"Sounds", name))
                PlayInterfaceSound(m, state, one->Get<ScriptObject*>(u"Sound"));
        }

        // ---- The bag ----
        constexpr const char16_t* kBag = u"SHGame.GuiScreen_Inventory";

        ScriptObject* PlayersPerson(ScriptMachine& m, ScriptObject& screen) // 82AF7090: of the player whose screens these are
        {
            ScriptObject* const screens = As(m, OuterOf(m, screen), u"OurGameGFx.OurGFxGuiManager");
            ScriptObject* const local = screens ? Field<ScriptObject*>(m, *screens, u"LocalPlayer") : nullptr;
            ScriptObject* const player = local ? As(m, Field<ScriptObject*>(m, *m.Use(local), u"Actor"), u"Engine.PlayerController") : nullptr;
            return player ? As(m, Field<ScriptObject*>(m, *player, u"Pawn"), u"SHGame.SHPawn") : nullptr;
        }

        // 82AE02D8: what is in the player's bag
        void LookIntoBag(ScriptMachine& m, EngineState& state, ScriptObject& screen)
        {
            const ObjectVariable& element = ElementOf(m, screen, u"Items");
            ScriptArray& items = Field<ScriptArray>(m, screen, u"Items");
            RemoveFromArray(element, items, 0, items.count);
            ScriptObject* const person = PlayersPerson(m, screen);
            ScriptObject* const bag = person ? Field<ScriptObject*>(m, *person, u"m_InventoryManager") : nullptr;
            if (!bag)
                return;
            for (const BagThing& thing : ThingsInBag(m, state, *bag))
            {
                InsertInArray(element, items, items.count, 1);
                const Members item = InList(m, screen, u"Items", items, items.count - 1), words = Inside(m, *thing.definition, u"m_Desc");
                item.Get<int32_t>(u"Ident") = thing.place;
                item.Get<ScriptName>(u"Label") = words.Get<ScriptName>(u"m_BDesc"), item.Get<ScriptName>(u"Description") = words.Get<ScriptName>(u"m_DDesc");
                item.Get<ScriptObject*>(u"Image") = words.Get<ScriptObject*>(u"m_Picture");
                item.Get<int32_t>(u"Amount") = thing.amount, item.Get<int32_t>(u"MaxAmount") = thing.most;
                if (thing.action != ScriptName{})
                {
                    ScriptArray& actions = item.Get<ScriptArray>(u"Actions");
                    InsertInArray(item.ElementOf(u"Actions"), actions, 0, 1);
                    *reinterpret_cast<ScriptName*>(actions.data) = thing.action;
                }
            }
            state.selected_thing = std::min(std::max(state.selected_thing, 0), items.count);
        }

        std::optional<Members> ItemAt(ScriptMachine& m, ScriptObject& screen, int32_t i)
        {
            const ScriptArray& items = Field<ScriptArray>(m, screen, u"Items");
            return i >= 0 && i < items.count ? std::optional(InList(m, screen, u"Items", items, i)) : std::nullopt;
        }

        // 82AE03B0: the player is to do something with things out of the bag. False if something else is not over yet
        bool DoWithThings(ScriptMachine& m, ScriptObject& client, ScriptName what, std::initializer_list<int32_t> items)
        {
            ScriptObject& screen = NeededScreen(m, client, kBag);
            ScriptObject* const person = PlayersPerson(m, screen);
            ScriptObject*& waits = Field<ScriptObject*>(m, screen, u"PawnAction");
            if (!person || waits)
                return false;
            ScriptObject* const action = m.MakeObject(m.Program().Find(u"SHGame.PawnActionInventory"), m.World().Find(u"Transient"), {}, nullptr);
            waits = action;
            if (!action)
                return false;
            Field<ScriptName>(m, *action, u"m_ID") = what;
            ScriptArray& places = Field<ScriptArray>(m, *action, u"m_Indices");
            ResizeArray(ElementOf(m, *action, u"m_Indices"), places, int32_t(items.size()));
            int32_t* place = reinterpret_cast<int32_t*>(places.data);
            for (const int32_t i : items)
            {
                const auto item = ItemAt(m, screen, i);
                *place++ = item ? item->Get<int32_t>(u"Ident") : -1;
            }
            ScriptArray& next = Field<ScriptArray>(m, *person, u"m_NewActions"); // function 1228, 82C1EA70
            InsertInArray(ElementOf(m, *person, u"m_NewActions"), next, next.count, 1);
            reinterpret_cast<ScriptObject**>(next.data)[next.count - 1] = action;
            return true;
        }

        // 82ADF160: the film's part for the bag goes to the middle of a screen of any shape
        void PutInTheMiddle(ScriptMachine& m, EngineState& state, ScriptObject& client, const std::u16string& way)
        {
            constexpr float kWide = 0.5625f;
            ScriptObject& screen = NeededScreen(m, client, kBag);
            ScriptObject* const movie = Field<ScriptObject*>(m, screen, u"Movie");
            const auto& seen = FilmsOf(state).screen;
            const auto film = movie ? FilmsOf(state).Of(movie) : nullptr;
            if (!film || !seen)
                return;
            Flash::Playback& play = PlaybackOf(m, state, film);
            const Flash::Value part = play.GetVariable(way);
            if (!ThingInFilm(m, *film, part))
                return;
            const Members size = Inside(m, screen, u"MovieSize");
            const float width = (*seen)[0], height = float(int32_t(width * kWide)) * (float(size.Get<int32_t>(u"X")) / width);
            const int32_t left = size.Get<int32_t>(u"Y") - int32_t(std::ceil(height));
            play.SetVariable(way + u"._y", double(float(int32_t(std::ceil(float(left) * 0.5f)))));
        }
    }

    void RegisterScreenClients(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.GuiClient_Book.Loaded", [](NativeCall& call) { // 82AE9E08
            if (ScriptObject* const screen = ScreenOf(call.machine, *call.self, u"SHGame.GuiScreen_Book"))
                Field<bool>(call.machine, *screen, u"bLoaded") = true;
        });
        constexpr const char16_t* kScreen = u"SHGame.GuiScreenSH";
        const auto ours = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"SHGame.GuiClientSH.") + name, native); };
        const auto actions = [&state](NativeCall& call, ScriptObject& screen, auto wanted) {
            const ScriptArray& all = Field<ScriptArray>(call.machine, screen, u"Actions");
            Answers answers;
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(call.machine, screen, u"Actions", all, i); wanted(one))
                    answers.push_back(Flash::Value(ActionText(call.machine, state, one)));
            Respond(call.machine, state, *call.self, call.Get<int32_t>(0), std::move(answers));
        };
        ours(u"ActivateRemoteEvent", [&state](NativeCall& call) { ActivateRemoteEvents(call.machine, state, call.machine.NameFrom(call.Get<std::u16string>(0))); }); // 82AB6A08
        ours(u"IsKeywordDefined", [](NativeCall& call) { // 82AB6ED8
            const SettingsFiles* const files = call.machine.World().Settings();
            const SettingsSection* const section = files ? files->Find(SettingsFiles::FileFor(u"SHGame"), u"SHGame.SeqAct_AreKeywordsDefined") : nullptr;
            const std::vector<const std::u16string*> words = section ? section->List(u"Keywords") : std::vector<const std::u16string*>();
            const std::u16string wanted = Folded(call.Get<std::u16string>(0));
            call.Return(int32_t(std::ranges::any_of(words, [&](const std::u16string* one) { return Folded(*one) == wanted; })));
        });
        ours(u"GetActionsInfo", [actions](NativeCall& call) { // 82AB6F78
            if (ScriptObject* const screen = ScreenOf(call.machine, *call.self, kScreen))
                actions(call, *screen, [](const Members&) { return true; });
        });
        ours(u"GetActionInfo", [&state](NativeCall& call) { // 82AB7030
            const auto one = Named(call.machine, NeededScreen(call.machine, *call.self, kScreen), u"Actions", call.machine.NameFrom(call.Get<std::u16string>(0)));
            call.Return(one ? ActionText(call.machine, state, *one) : std::u16string());
        });
        ours(u"PlaySound", [&state](NativeCall& call) { // 82AB72C8
            if (ScriptObject* const screen = ScreenOf(call.machine, *call.self, kScreen))
                Play(call.machine, state, *screen, call.machine.NameFrom(call.Get<std::u16string>(0)));
        });
        ours(u"StopSound", [&state](NativeCall& call) { // 82AB7338, 82C6F490
            ScriptMachine& m = call.machine;
            ScriptObject* const screen = ScreenOf(m, *call.self, kScreen);
            const auto one = screen ? Named(m, *screen, u"Sounds", m.NameFrom(call.Get<std::u16string>(0))) : std::nullopt;
            if (!one)
                return;
            for (ScriptObject* next = Field<ScriptObject*>(m, *WorldInfo(state), u"ControllerList"); next; next = Field<ScriptObject*>(m, *next, u"NextController"))
                if (Is(m, *m.Use(next), u"Engine.PlayerController"))
                    m.Tell(*next, u"Kismet_ClientStopSound", one->Get<ScriptObject*>(u"Sound"), next, one->Get<float>(u"FadeOutTime"));
        });
        for (const bool starts : { true, false }) // 82AB73A8, 82AB74D8: only noted
            ours(starts ? u"PlayLoopedSound" : u"StopLoopedSound", [starts](NativeCall& call) {
                ScriptMachine& m = call.machine;
                ScriptObject* const screen = ScreenOf(m, *call.self, kScreen);
                const auto one = screen ? Named(m, *screen, u"Sounds", m.NameFrom(call.Get<std::u16string>(0))) : std::nullopt;
                if (!one)
                    return;
                ScriptObject* const sound = one->Get<ScriptObject*>(u"Sound");
                ScriptArray& all = Field<ScriptArray>(m, *screen, u"LoopedSounds");
                const auto at = [&](int32_t i) -> ScriptObject*& { return reinterpret_cast<ScriptObject**>(all.data)[i]; };
                bool there = false;
                for (int32_t i = all.count; i-- > 0;)
                    if (at(i) == sound)
                    {
                        there = true;
                        if (!starts)
                            RemoveFromArray(ElementOf(m, *screen, u"LoopedSounds"), all, i, 1);
                    }
                if (starts && !there)
                    InsertInArray(ElementOf(m, *screen, u"LoopedSounds"), all, all.count, 1), at(all.count - 1) = sound;
            });
        ours(u"SetMaterialParameter", [](NativeCall& call) { // 82AB75F8
            if (Field<ScriptObject*>(call.machine, *call.self, u"MaterialInstance"))
                throw NotWritten("a material that a film changes"); // no film of the game has one
        });

        // A dialogue where the player decides something: 82AE46B0, 82AE4788
        machine.Register(u"SHGame.GuiClient_InteractiveDialogue.GetAvailableActions", [actions](NativeCall& call) {
            if (ScriptObject* const screen = ScreenOf(call.machine, *call.self, u"SHGame.GuiScreen_InteractiveDialogue"))
                actions(call, *screen, [](const Members& one) { return one.Get<ScriptName>(u"TextID") != ScriptName{}; });
        });
        machine.Register(u"SHGame.GuiClient_InteractiveDialogue.SetDecision", [&state](NativeCall& call) {
            ScriptMachine& m = call.machine;
            ScriptObject* const screen = ScreenOf(m, *call.self, u"SHGame.GuiScreen_InteractiveDialogue");
            if (!screen)
                return;
            const ScriptName wanted = m.NameFrom(call.Get<std::u16string>(0));
            const ScriptArray& all = Field<ScriptArray>(m, *screen, u"Actions");
            for (int32_t i = 0; i < all.count; i++)
                if (InList(m, *screen, u"Actions", all, i).Get<ScriptName>(u"Ident") == wanted)
                {
                    Field<int32_t>(m, *screen, u"Decision") = i;
                    return Play(m, state, *screen, m.NameFrom(u"Decided"));
                }
        });

        const auto bag = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"SHGame.GuiClient_Inventory.") + name, native); };
        bag(u"GetItems", [&state](NativeCall& call) { // 82ADF340
            ScriptMachine& m = call.machine;
            ScriptObject& screen = NeededScreen(m, *call.self, kBag);
            LookIntoBag(m, state, screen);
            Answers answers;
            for (int32_t i = 0; const auto item = ItemAt(m, screen, i); i++)
            {
                std::u16string text;
                Say(text, u"id", Number(item->Get<int32_t>(u"Ident")));
                Say(text, u"label", m.World().Names().Text(item->Get<ScriptName>(u"Label")));
                Say(text, u"desc", m.World().Names().Text(item->Get<ScriptName>(u"Description")));
                Say(text, u"image", AddressOf(m, item->Get<ScriptObject*>(u"Image")));
                Say(text, u"amount", Number(item->Get<int32_t>(u"Amount")));
                Say(text, u"maxAmount", Number(item->Get<int32_t>(u"MaxAmount")));
                answers.push_back(Flash::Value(text));
            }
            Respond(m, state, *call.self, call.Get<int32_t>(0), std::move(answers));
        });
        bag(u"GetSelectedItem", [&state](NativeCall& call) { // 82ADFB98
            ScriptObject& screen = NeededScreen(call.machine, *call.self, kBag);
            int32_t found = -1;
            for (int32_t i = Field<ScriptArray>(call.machine, screen, u"Items").count; i-- > 0;)
                if (ItemAt(call.machine, screen, i)->Get<int32_t>(u"Ident") == state.selected_thing)
                    found = i;
            Respond(call.machine, state, *call.self, call.Get<int32_t>(0), { Flash::Value(double(found)) });
        });
        bag(u"ItemSelected", [&state](NativeCall& call) { // 82ADFC48: the thing in the bag's first place is not noted
            const auto item = ItemAt(call.machine, NeededScreen(call.machine, *call.self, kBag), call.Get<int32_t>(0));
            if (const int32_t place = item ? item->Get<int32_t>(u"Ident") : -1; place != 0)
                state.selected_thing = place;
        });
        bag(u"GetAvailableActions", [](NativeCall& call) { // 82ADFCB8
            ScriptMachine& m = call.machine;
            const auto item = ItemAt(m, NeededScreen(m, *call.self, kBag), call.Get<int32_t>(0));
            const std::vector<ScriptName> all = item ? Names(item->Get<ScriptArray>(u"Actions")) : std::vector<ScriptName>{};
            const auto text = [&](ScriptName name) { return u"," + InSmallLetters(m.World().Names().Text(name)); };
            const ScriptName combine = m.NameFrom(u"Combine");
            const bool combines = m.NameFrom(call.Get<std::u16string>(1)) == combine;
            std::u16string out = combines ? u"cancel" : u"back";
            if (!combines)
                for (const ScriptName one : all)
                    out += text(one);
            else if (std::ranges::find(all, combine) != all.end())
                out += text(m.NameFrom(u"Select"));
            call.Return(out);
        });
        bag(u"ActionOneItem", [](NativeCall& call) { // 82ADFFA8
            call.Return(DoWithThings(call.machine, *call.self, call.machine.NameFrom(call.Get<std::u16string>(0)), { call.Get<int32_t>(1) }));
        });
        bag(u"ActionTwoItems", [](NativeCall& call) { // 82AE0088
            call.Return(DoWithThings(call.machine, *call.self, call.machine.NameFrom(call.Get<std::u16string>(0)), { call.Get<int32_t>(1), call.Get<int32_t>(2) }));
        });
        bag(u"GetActionResult", [&state](NativeCall& call) { // 82AE01C0
            ScriptMachine& m = call.machine;
            constexpr int32_t kDone = 3, kFailed = 4; // of an ActorAction
            ScriptObject*& action = Field<ScriptObject*>(m, NeededScreen(m, *call.self, kBag), u"PawnAction");
            const int32_t status = action ? Field<int32_t>(m, *m.Use(action), u"m_Status") : kDone;
            const bool done = status == kDone || status == kFailed;
            std::u16string text;
            Say(text, u"done", done);
            Say(text, u"failed", action && status == kFailed);
            Say(text, u"result", Number(action && done ? Field<int32_t>(m, *action, u"m_ResultIndex") : -1));
            if (done)
                action = nullptr;
            Respond(m, state, *call.self, call.Get<int32_t>(0), { Flash::Value(text) });
        });
        machine.Register(u"SHGame.GuiClient_Inventory.UpdateLayoutPosition", [&state](NativeCall& call) { PutInTheMiddle(call.machine, state, *call.self, call.Get<std::u16string>(0)); });
    }
}
