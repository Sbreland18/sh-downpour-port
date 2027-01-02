// How the engine starts (engine_start.h), with its texts, services and platform, and the game's window with its layers and stores of values (game_window.h),
// and what it does with keys (window_keys.h): with made-up classes and no game data. The comparison with the original is native/parity/script_test.cpp.

#include "data_stores.h"
#include "engine_start.h"
#include "game_window.h"
#include "interface_films.h"
#include "mind_world.h"
#include "settings_files.h"
#include "window_keys.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace MindTest;

    struct Test : BehavingWorld
    {
        SettingsFiles settings = SettingsFiles::Parse(std::vector<uint8_t>(4)); // of no files
        std::vector<std::u16string> parts; // of the platform, in the order in which it hears of them
        ScriptObject* window = nullptr;
        bool opens = true, works = true;

        Test()
        {
            for (const char16_t* const one : { u"SetPlayerInterface", u"SetPlayerInterfaceEx", u"SetSystemInterface", u"SetGameInterface", u"SetContentInterface", u"SetStatsInterface", u"SetVoiceInterface",
                     u"SetTitleFileInterface", u"SetPartyChatInterface" })
                machine.Register(std::u16string(u"Engine.OnlineSubsystem.") + one, [this, one](NativeCall& call) { parts.push_back(one), call.Return(true); });
            machine.Register(u"Engine.OnlineSubsystem.PostInit", [this](NativeCall& call) { call.Return(works); });
            machine.Register(u"Engine.GameViewportClient.Init", [this](NativeCall& call) {
                window = call.self;
                if (!opens)
                    call.Get<std::u16string>(0) = u"no layer";
                call.Return(opens);
            });
            RegisterWindow(machine, state);
        }

        template <typename T> T Answer(ScriptObject& self, const char16_t* name, const std::function<void(const ScriptFunction&, std::byte*)>& give = {}) // of a native function
        {
            const ScriptFunction& f = *machine.FindFunction(self, Name(name));
            uint64_t block[16]{}, result[2]{};
            if (give)
                give(f, reinterpret_cast<std::byte*>(block));
            machine.Call(self, f, reinterpret_cast<std::byte*>(block), reinterpret_cast<std::byte*>(result));
            T answer{};
            std::memcpy(&answer, result, sizeof(answer));
            return answer;
        }
        ScriptObject* With(ScriptObject& self, const char16_t* name, ScriptObject* what) // one that is given an object and may answer with another
        {
            return Answer<ScriptObject*>(self, name, [&](const ScriptFunction& f, std::byte* block) { std::memcpy(block + f.parameters[0]->offset, &what, sizeof(what)); });
        }

        void Texts()
        {
            ScriptObject &manager = Make(u"SHGame.LocalizationManager"), &loaded = Make(u"SHGame.LocalizationTable");
            Of<std::u16string>(manager, u"mDefaultLanguage") = u"INT", state.language = u"FRA";
            std::vector<std::u16string> asked;
            std::function<void(ScriptObject*)> then;
            Expect(!LoadTexts(machine, state, manager, u"Loc_A"), "nobody loads texts");
            state.load_package = [&](const std::u16string& name, const std::function<void(ScriptObject*)>& after) { asked.push_back(name), then = after; };
            state.has_package = [](const std::u16string& name) { return name.find(u"-fra") == std::u16string::npos || name.starts_with(u"Loc_B"); };
            const bool first = LoadTexts(machine, state, manager, u"Loc_A") && state.texts.size() == 1;
            ScriptObject& info = *state.texts[0].second;
            const bool again = LoadTexts(machine, state, manager, u"LOC_a") && asked.size() == 1 && Whole(info, u"mRefCount") == 3 && Whole(info, u"mPackageLoadingCount") == 1;
            Expect(first && again && asked[0] == u"Loc_A-eng_SF", "in the usual language, once");
            then(nullptr);
            const bool nothing = Whole(info, u"mPackageLoadingCount") == 0 && Count(info, u"mLoadedPackages") == 0;
            LoadTexts(machine, state, manager, u"Loc_A"), then(&loaded);
            Expect(nothing && asked.size() == 2 && At(info, u"mLoadedPackages") == &loaded && LoadTexts(machine, state, manager, u"Loc_A") && asked.size() == 2, "until they are there");
            LoadTexts(machine, state, manager, u"Loc_B");
            Expect(asked.back() == u"Loc_B-fra_SF", "in one's own language");

            // Something in a level that needs some
            ScriptObject& holder = Make(u"SHGame.LocalizationResourceReferencer");
            ResizeArray(ElementOf(machine, holder, u"mPackages"), List(holder, u"mPackages"), 1);
            *reinterpret_cast<std::u16string*>(List(holder, u"mPackages").data) = u"Loc_C";
            state.text_manager = nullptr, world.UseSettings(&settings);
            Of<std::u16string>(Default(u"SHGame.LocalizationManager"), u"mDefaultLanguage") = u"INT";
            LoadTextsOf(machine, state, holder);
            Expect(state.text_manager && asked.back() == u"Loc_C-eng_SF" && Of<std::u16string>(*state.text_manager, u"mSelectedLanguage") == u"FRA", "what a level needs");
            const size_t before = asked.size();
            LoadTextsOf(machine, state, Default(u"SHGame.LocalizationResourceReferencer"));
            Expect(asked.size() == before, "a pattern needs nothing");
        }

        void Presence()
        {
            MakePresence(machine, state);
            ScriptObject& one = *state.presence;
            Expect(Whole(one, u"m_LocationCtx") == 4 && Whole(one, u"m_CombatCtx") == 6 && Count(one, u"m_PawnTypeIndex") == 25 && reinterpret_cast<int32_t*>(List(one, u"m_PawnTypeIndex").data)[19] == 11, "what friends are told");
        }

        void Starting()
        {
            Expect(Refused([&] { FirstMap(machine); }, "no first map"), "no settings");
            ScriptObject& usual = Default(u"SHGame.SHGameEngine");
            const auto say = [&](const char16_t* name, const char16_t* value) { Of<std::u16string>(usual, name) = value; };
            say(u"ConsoleClassName", u"Engine.Console"), say(u"GameViewportClientClassName", u"OurGameFramework.OurGameViewportClient"), say(u"DataStoreClientClassName", u"Engine.DataStoreClient");
            say(u"LocalPlayerClassName", u"Engine.LocalPlayer"), say(u"DefaultOnlineSubsystemName", u"Engine.NoSuchThing"), say(u"DefaultMaterialName", u"Nothing.There");
            Expect(Refused([&] { StartEngine(machine, state); }, "no package has"), "a class that is not there");
            say(u"DefaultOnlineSubsystemName", u"OnlineSubsystemLive.OnlineSubsystemLive");
            state.signed_in[0] = EngineState::SignedIn::Online, state.profiles[0].number = 0x100000002;
            works = false;
            StartEngine(machine, state);
            Expect(!In(*state.engine, u"OnlineSubsystem"), "a platform that does not work");
            works = true, parts.clear(), Whole(usual, u"MaxParticleVertexMemory") = 131972;
            StartEngine(machine, state);
            ScriptObject &begun = *state.engine, &platform = *In(begun, u"OnlineSubsystem");
            Expect(IsA(&begun, u"SHGame.SHGameEngine") && state.playing && state.text_manager && state.surfaces && state.animations && state.saves && state.presence, "all that lasts as long as the game");
            Expect(IsA(In(begun, u"SubsystemManager"), u"Engine.SubsystemManager") && In(begun, u"ConsoleClass") == Class(u"Engine.Console") && !In(begun, u"DefaultMaterial"), "what the settings name");
            Expect(Whole(begun, u"MaxParticleSpriteCount") == 515 && Whole(begun, u"MaxParticleSubUVCount") == 374, "how many particles there may be");
            Expect(IsA(&platform, u"OnlineSubsystemLive.OnlineSubsystemLive") && parts.size() == 9 && parts.front() == u"SetPlayerInterface" && parts.back() == u"SetPartyChatInterface", "a platform with its parts");
            Expect(window && In(begun, u"GameViewport") == window && IsA(window, u"OurGameFramework.OurGameViewportClient"), "a window");
            opens = false;
            Expect(Refused([&] { StartEngine(machine, state); }, "no layer"), "one that does not open");
            say(u"GameViewportClientClassName", u"Engine.Console"), opens = true;
            Expect(Refused([&] { StartEngine(machine, state); }, "does not begin"), "something that is no window");
        }

        void Configured() // everything as the settings have it
        {
            const std::u16string file = SettingsFiles::FileFor(u"Engine");
            const auto put = [](std::vector<uint8_t>& to, int32_t number) {
                for (int i = 24; i >= 0; i -= 8)
                    to.push_back(uint8_t(uint32_t(number) >> i));
            };
            const auto text = [&](std::vector<uint8_t>& to, const std::u16string& s) { // with its length, which is less than nothing, and a zero at its end
                put(to, -int32_t(s.size() + 1));
                for (const char16_t c : s + u'\0')
                    to.push_back(uint8_t(c)), to.push_back(0);
            };
            using Section = std::pair<std::u16string, std::vector<std::pair<std::u16string, std::u16string>>>;
            const std::vector<Section> sections = {
                { u"Engine.Engine", { { u"GameEngine", u"SHGame.SHGameEngine" }, { u"SubsystemManagerClassName", u"Engine.SubsystemManager" } } },
                { u"Engine.LocalizationLanguages", { { u"Language", u"int" }, { u"Language", u"fra" } } },
                { u"Engine.DefaultLocalizationPackages", { { u"Package", u"Loc_A" }, { u"Package", u"Loc_B" } } },
                { u"Engine.SubsystemManager", { { u"Subsystem", u"SHGame.SHDiscCacheMgr" }, { u"Subsystem", u"Engine.Console" } } },
                { u"URL", { { u"LocalMap", u"SHEntry.sh" }, { u"LocalOptions", u"?quiet" } } },
            };
            std::vector<uint8_t> bytes;
            put(bytes, 1), text(bytes, file), put(bytes, int32_t(sections.size()));
            for (const auto& [name, values] : sections)
            {
                text(bytes, name), put(bytes, int32_t(values.size()));
                for (const auto& [key, value] : values)
                    text(bytes, key), text(bytes, value);
            }
            settings = SettingsFiles::Parse(bytes), world.UseSettings(&settings);
            const MapAddress first = FirstMap(machine);
            Expect(first.map == u"SHEntry" && first.options == std::vector<std::u16string>{ u"quiet" }, "the first map");
            ScriptObject& usual = Default(u"SHGame.SHGameEngine");
            const auto say = [&](const char16_t* name, const char16_t* value) { Of<std::u16string>(usual, name) = value; };
            say(u"ConsoleClassName", u"Engine.Console"), say(u"GameViewportClientClassName", u"OurGameFramework.OurGameViewportClient"), say(u"DataStoreClientClassName", u"Engine.DataStoreClient");
            say(u"LocalPlayerClassName", u"Engine.LocalPlayer"), say(u"DefaultOnlineSubsystemName", u"OnlineSubsystemLive.OnlineSubsystemLive");
            Of<std::u16string>(Default(u"SHGame.LocalizationManager"), u"mDefaultLanguage") = u"INT";
            std::vector<std::u16string> asked;
            state.load_package = [&](const std::u16string& name, const std::function<void(ScriptObject*)>&) { asked.push_back(name); };
            StartEngine(machine, state);
            const ScriptArray& languages = List(*state.text_manager, u"mLanguageList");
            const auto* const names = reinterpret_cast<const std::u16string*>(languages.data);
            Expect(languages.count == 2 && names[0] == u"FRA" && names[1] == u"INT" && asked == std::vector<std::u16string>{ u"Loc_B-eng_SF", u"Loc_A-eng_SF" }, "its languages and texts, the last ones first");
            Expect(state.subsystems.size() == 1 && IsA(state.subsystems[0], u"SHGame.SHDiscCacheMgr"), "a service, and something that is none");
        }

        void Stores()
        {
            ScriptObject &layer = Make(u"Engine.UIInteraction"), &pattern = Default(u"Engine.DataStoreClient");
            const auto list = [&](const char16_t* name, std::vector<std::u16string> all) {
                ResizeArray(ElementOf(machine, pattern, name), List(pattern, name), int32_t(all.size()));
                std::copy(all.begin(), all.end(), reinterpret_cast<std::u16string*>(List(pattern, name).data));
            };
            Of<ScriptName>(Default(u"Engine.UIDataStore_InputAlias"), u"Tag") = Name(u"Buttons"), Of<ScriptName>(Default(u"Engine.UIDataStore_Registry"), u"Tag") = Name(u"Registry");
            for (const char16_t* const one : { u"beta", u"Alpha", u"alphA2" })
                More(Default(u"Engine.UIDataStore_InputAlias"), u"InputAliases").Get<ScriptName>(u"AliasName") = Name(one);
            list(u"GlobalDataStoreClasses", { u"Engine.UIDataStore_InputAlias", u"Engine.UIDataStore_Registry", u"Engine.UIDataStore_Registry", u"Engine.UIDataStore_Fonts", u"Engine.Console", u"Not.There" });
            list(u"PlayerDataStoreClassNames", { u"Engine.UIDataStore_Fonts" });
            In(*engine, u"DataStoreClientClass") = Class(u"Engine.DataStoreClient");
            Answer<int32_t>(layer, u"Init"), Answer<int32_t>(layer, u"Init");
            Expect(Count(layer, u"SupportedDoubleClickKeys") == 10, "which keys can be pressed twice");
            ScriptObject& client = *In(layer, u"DataStoreManager");
            Expect(Count(client, u"GlobalDataStores") == 2 && At(client, u"PlayerDataStoreClasses") == Class(u"Engine.UIDataStore_Fonts"), "each store once, if it has a name");
            ScriptObject &buttons = *At(client, u"GlobalDataStores"), &registry = *At(client, u"GlobalDataStores", 1);
            const auto alias = [&](int32_t i) { return InList(machine, buttons, u"InputAliases", List(buttons, u"InputAliases"), i).Get<ScriptName>(u"AliasName"); };
            Expect(Count(buttons, u"InputAliases") == 3 && alias(0) == Name(u"Alpha") && alias(1) == Name(u"alphA2") && alias(2) == Name(u"beta"), "in the order of their names");
            Expect(In(registry, u"RegistryDataProvider") && FindDataStore(machine, client, Name(u"Registry"), nullptr) == &registry, "a store that has values of others");
            Expect(!With(client, u"CreateDataStore", nullptr) && !With(client, u"CreateDataStore", Class(u"Engine.Console")) && IsA(With(client, u"CreateDataStore", Class(u"Engine.UIDataStore_Fonts")), u"Engine.UIDataStore_Fonts"), "one more");
            Expect(Refused([&] { With(client, u"CreateDataStore", Class(u"Engine.UIDataStore_OnlineStats")); }, "with others"), "one of a game with others");
        }

        void Keys()
        {
            struct Heard
            {
                int32_t pad;
                std::u16string key;
                int event; // -1: a stick
                float amount, seconds;
            };
            std::vector<Heard> heard;
            bool takes = true;
            ScriptObject &screen = Make(u"OurGameFramework.OurGameViewportClient"), &first = Make(u"Engine.LocalPlayer");
            const auto text = [&](ScriptName name) { return machine.World().Names().Text(name); };
            machine.Register(u"Engine.GameViewportClient.HearsKey", [&](NativeCall& call) {
                heard.push_back({ call.Get<int32_t>(0), text(call.Get<ScriptName>(1)), call.Get<uint8_t>(2), call.Get<float>(3), 0 }), call.Return(takes);
            });
            machine.Register(u"Engine.GameViewportClient.HearsStick", [&](NativeCall& call) {
                heard.push_back({ call.Get<int32_t>(0), text(call.Get<ScriptName>(1)), -1, call.Get<float>(2), call.Get<float>(3) }), call.Return(takes);
            });
            const auto key = [&](const char16_t* name, KeyEvent event = KeyEvent::Pressed, int32_t pad = 0) { return KeyInWindow(machine, state, pad, Name(name), event, 1, true); };
            const auto stick = [&](const char16_t* name, int32_t pad = 0) { return StickInWindow(machine, state, pad, Name(name), 0.5f, 0.1f, true); };
            In(*engine, u"GameViewport") = nullptr;
            Expect(!key(u"XboxTypeS_A"), "no window");
            In(*engine, u"GameViewport") = &screen;
            const auto listen = [&](bool yes) {
                Of<ScriptDelegate>(screen, u"__HandleInputKey__Delegate") = yes ? ScriptDelegate{ &screen, Name(u"HearsKey") } : ScriptDelegate{};
                Of<ScriptDelegate>(screen, u"__HandleInputAxis__Delegate") = yes ? ScriptDelegate{ &screen, Name(u"HearsStick") } : ScriptDelegate{};
            };
            listen(true);
            Expect(key(u"XboxTypeS_A", KeyEvent::Pressed, 2) && heard.size() == 1 && heard[0].pad == 2 && heard[0].key == u"XboxTypeS_A" && heard[0].amount == 1, "a script takes a key");
            Expect(stick(u"XboxTypeS_LeftX") && heard.back().event == -1 && heard.back().amount == 0.5f && heard.back().seconds == 0.1f, "and a stick");
            takes = false;
            Expect(!key(u"XboxTypeS_A") && !stick(u"XboxTypeS_LeftX"), "or it does not");

            // A gamepad: pressed, held, let go
            Gamepads pads;
            std::array<Gamepad, Gamepads::kCount> now;
            now[1].there = true, now[1].buttons = Gamepad::A, now[1].left = { 16384, -32768 }, now[1].right = { 0, 16384 }, now[1].triggers = { 255, 30 };
            const auto tell = [&](double when) {
                heard.clear(), pads.Tell(machine, state, now, 0.02f, when);
                std::u16string all;
                for (const Heard& one : heard)
                    if (one.event >= 0)
                        all += one.key.substr(10) + char16_t(u'0' + one.event) + u" ";
                return all;
            };
            const std::u16string down = tell(1);
            const auto along = [&](const char16_t* name) { return std::find_if(heard.begin(), heard.end(), [&](const Heard& one) { return one.event == -1 && one.key == name; })->amount; };
            Expect(heard.size() == 8 && along(u"XboxTypeS_LeftX") == 0.5f && along(u"XboxTypeS_LeftY") == -1 && along(u"XboxTypeS_RightY") == -0.5f && along(u"XboxTypeS_LeftTriggerAxis") == 1, "where its sticks are");
            const std::u16string held = tell(1.2), again = tell(1.35), soon = tell(1.4), more = tell(1.46);
            now[1].buttons = 0, now[1].guitar = true;
            const std::u16string up = tell(1.5);
            now[1].there = false;
            Expect(down == u"LeftTrigger0 A0 " && held.empty() && again == u"LeftTrigger2 A2 " && soon.empty() && more == again && up == u"LeftTrigger1 A1 " && tell(2).empty() && heard.empty(), "its keys");
            listen(false);

            // The layers one after the other
            ScriptObject &menus = Make(u"Engine.UIInteraction"), &players = Make(u"Engine.PlayerManagerInteraction"), &sign_in = Make(u"OurGameOnlineSubsystem.OurSignInInteraction"), &console = Make(u"Engine.Console"),
                         &controller = Make(u"Engine.PlayerController");
            In(*engine, u"DataStoreClientClass") = Class(u"Engine.DataStoreClient"), Put(screen, u"GlobalInteractions", { &console, &menus }), Answer<int32_t>(menus, u"Init");
            Expect(!key(u"LeftMouseButton") && key(u"LeftMouseButton", KeyEvent::Again) && !key(u"XboxTypeS_A", KeyEvent::Again), "a key pressed twice");
            Put(screen, u"GlobalInteractions", { &players }), Put(*engine, u"GamePlayers", { nullptr, &first }), Whole(first, u"ControllerId") = 1;
            const bool other = key(u"LeftMouseButton", KeyEvent::Again), nobody = key(u"LeftMouseButton", KeyEvent::Again, 1);
            In(first, u"Actor") = &controller, Put(controller, u"Interactions", { &menus });
            Expect(!other && !nobody && key(u"LeftMouseButton", KeyEvent::Again, 1), "the player whose gamepad it is");
            Put(controller, u"Interactions", { &sign_in });
            Expect(!stick(u"XboxTypeS_LeftX", 1), "nobody is signing in");
            Put(controller, u"Interactions", { nullptr });
            Expect(Refused([&] { key(u"XboxTypeS_A", KeyEvent::Pressed, 1); }, "is missing"), "a layer that is not there");

            // A film over the whole screen
            bool plays = true;
            state.loading_films.plays = [&] { return plays; };
            state.loading_films.key = [&](ScriptName, bool pressed) { return pressed; };
            Put(screen, u"GlobalInteractions", { &menus });
            const bool ends = key(u"XboxTypeS_Start");
            plays = false;
            Expect(ends && !key(u"XboxTypeS_Start"), "a film that ends with a key");
        }

        void Shaking() // of a gamepad, and the view that something else than a stick turns
        {
            ScriptObject &screen = Make(u"OurGameFramework.OurGameViewportClient"), &first = Make(u"Engine.LocalPlayer"), &controller = Make(u"Engine.PlayerController"), &manager = Make(u"Engine.ForceFeedbackManager"),
                         &wave = Make(u"Engine.ForceFeedbackWaveform"), &body = Make(u"Engine.Pawn"), &source = Make(u"Engine.Pawn");
            In(*engine, u"GameViewport") = &screen, Put(*engine, u"GamePlayers", { &first });
            std::map<std::u16string, float> sticks;
            machine.Register(u"Engine.GameViewportClient.HearsStick", [&](NativeCall& call) { sticks[machine.World().Names().Text(call.Get<ScriptName>(1))] = call.Get<float>(2), call.Return(true); });
            Of<ScriptDelegate>(screen, u"__HandleInputAxis__Delegate") = { &screen, Name(u"HearsStick") };
            Gamepads pads;
            std::array<Gamepad, Gamepads::kCount> now;
            now[0].there = true;
            const auto shakes = [&](float seconds, const std::array<float, 2>& turned = {}) { return pads.Tell(machine, state, now, seconds, 0, turned), pads.Shakes()[0]; };
            using Motors = Gamepads::Shaking;
            const bool nobody = shakes(0.1f) == Motors{};
            In(first, u"ViewportClient") = &screen;
            const bool nowhere = shakes(0.1f) == Motors{};
            In(first, u"Actor") = &controller;
            Expect(nobody && nowhere && shakes(0.1f) == Motors{}, "nobody whose gamepad could shake");
            In(controller, u"ForceFeedbackManager") = &manager, In(manager, u"Outer") = &controller, Real(manager, u"ScaleAllWaveformsBy") = 1;
            Expect(shakes(0.1f) == Motors{}, "nothing shakes");

            ScriptArray& steps = Of<ScriptArray>(wave, u"Samples");
            ResizeArray(ElementOf(machine, wave, u"Samples"), steps, 1);
            const auto step = [&](uint8_t left, uint8_t how_left, uint8_t right, uint8_t how_right) { // for a second, from its begin
                const Members one = InList(machine, wave, u"Samples", steps, 0);
                one.Get<uint8_t>(u"LeftAmplitude") = left, one.Get<uint8_t>(u"LeftFunction") = how_left, one.Get<uint8_t>(u"RightAmplitude") = right, one.Get<uint8_t>(u"RightFunction") = how_right;
                one.Get<float>(u"Duration") = 1, In(manager, u"FFWaveform") = &wave, Whole(manager, u"CurrentSample") = 0, Real(manager, u"ElapsedTime") = 0;
            };
            step(100, 0, 50, 1);
            const Motors half = shakes(0.5f);
            Yes(manager, u"bIsPaused") = true;
            const bool rests = shakes(0.1f) == Motors{};
            Yes(manager, u"bIsPaused") = false;
            Expect(half == Motors{ 65500, 16375 } && rests && Real(manager, u"ElapsedTime") == 0.5f, "all of it, and more and more");
            Expect(shakes(0.75f) == Motors{} && !In(manager, u"FFWaveform"), "it ends");
            Yes(wave, u"bIsLooping") = true, step(100, 2, 100, 3);
            const Motors falls = shakes(0.25f), anew = shakes(0.75f);
            Expect(falls[0] == 49125 && falls[1] == uint16_t(std::sin(0.25 * 1.5707963) * 65500) && anew[0] == 65500, "less and less, along a wave, and from its begin again");
            step(100, 4, 100, 5);
            const Motors waves = shakes(0.5f);
            step(100, 6, 100, 7);
            const Motors others = shakes(0.5f);
            Expect(std::abs(int(waves[0]) - 46315) <= 1 && waves[1] == 65500 && others[0] <= 65500 && others[1] == 0, "the other ways, and one that there is not");

            step(100, 0, 100, 0), In(manager, u"WaveformInstigator") = &source, In(controller, u"Pawn") = &body, Real(wave, u"MaxWaveformDistance") = 200, Real(wave, u"WaveformFalloffStartDistance") = 100;
            const auto from = [&](float x) { return Of<Vector>(source, u"Location") = { x, 0, 0 }, shakes(0.01f)[0]; };
            const uint16_t near_it = from(50), between = from(150), far_away = from(300);
            Real(manager, u"ScaleAllWaveformsBy") = 0;
            Expect(near_it == 65500 && std::abs(int(between) - 38208) <= 1 && far_away == 0 && from(50) == 0, "less from afar");

            sticks.clear(), shakes(0.1f, { 10.0f, 4.0f });
            const float right = sticks[u"XboxTypeS_RightX"], up = sticks[u"XboxTypeS_RightY"];
            shakes(0.0f, { 10.0f, 4.0f });
            Expect(std::fabs(right - (10.0054932f / 20.5f + 0.2f)) < 1e-5f && std::fabs(up + 4.0054932f / 17.4f + 0.2f) < 1e-5f, "the view turns by so many degrees");
        }

        void Assigning() // whose gamepad is it?
        {
            ScriptObject &screen = Make(u"OurGameFramework.OurGameViewportClient"), &first = Make(u"Engine.LocalPlayer"), &layer = Make(u"OurGameInput.OurInputGFxInteraction");
            In(*engine, u"GameViewport") = &screen, Put(screen, u"GlobalInteractions", { &layer }), Put(*engine, u"GamePlayers", { &first });
            const Members wanted = Inside(machine, layer, u"AssignData");
            const auto wants = [&](bool finishes) {
                wanted.Get<int32_t>(u"Player") = 0, wanted.Get<int32_t>(u"Gamepad") = -1, wanted.Get<bool>(u"bAutoFinish") = finishes;
                ResizeArray(wanted.ElementOf(u"Keys"), wanted.Get<ScriptArray>(u"Keys"), 1), *reinterpret_cast<ScriptName*>(wanted.Get<ScriptArray>(u"Keys").data) = Name(u"XboxTypeS_Start");
                Yes(layer, u"bAllowAllControllers") = true;
            };
            Yes(layer, u"bUseOurInputSystem") = true;
            const auto press = [&](const char16_t* name, int32_t pad) { return KeyInWindow(machine, state, pad, Name(name), KeyEvent::Pressed, 1, true); };
            wants(false), press(u"XboxTypeS_A", 3);
            const bool other = wanted.Get<int32_t>(u"Gamepad") == -1;
            press(u"XboxTypeS_Start", 2), press(u"XboxTypeS_Start", 3);
            Expect(other && wanted.Get<int32_t>(u"Gamepad") == 2 && Yes(layer, u"bAllowAllControllers"), "the first who presses it");
            const auto told = [&] { return std::exchange(machine.FindFunction(layer, Name(u"AssignControllerToPlayer"))->ready, false); };
            told(), wants(true), press(u"XboxTypeS_Start", 1);
            Expect(told() && wanted.Get<int32_t>(u"Player") == -1 && wanted.Get<ScriptArray>(u"Keys").count == 0 && !Yes(layer, u"bAllowAllControllers"), "and it is theirs at once");
            Expect(!press(u"XboxTypeS_Start", 1), "then others hear it");
        }

        void Window()
        {
            ScriptObject &plain = Make(u"Engine.GameViewportClient"), &own = Make(u"OurGameFramework.OurGameViewportClient"), &films = Make(u"GFxUI.GFxInteraction"), &somebody = Make(u"Engine.LocalPlayer");
            In(own, u"GFxInteractionClass") = Class(u"Engine.Console");
            Answer<int32_t>(films, u"Init");
            Expect(Answer<int32_t>(own, u"GetNumCustomInteractions") == 1 && Answer<ScriptObject*>(own, u"GetCustomInteractionClass") == Class(u"Engine.Console")
                       && Answer<ScriptObject*>(plain, u"GetCustomInteractionClass") == Class(u"GFxUI.GFxInteraction"),
                   "a layer for films");
            With(own, u"SetCustomInteractionObject", &plain);
            const bool none = !FilmsOf(state).interaction;
            With(own, u"SetCustomInteractionObject", &films), Answer<int32_t>(films, u"NotifyPlayerAdded");
            Expect(none && FilmsOf(state).interaction == &films && FilmsOf(state).focused.size() == 1, "which it keeps, with room for a player");
            Of<std::u16string>(own, u"GuiManagerClassName") = u"OurGameGFx.OurGFxGuiManager", With(own, u"CreateGuiManager", &somebody);
            ScriptObject* const manager = In(own, u"GuiManager");
            With(own, u"CreateGuiManager", nullptr);
            Expect(manager && In(own, u"GuiManager") == manager && In(*manager, u"LocalPlayer") == &somebody, "who shows the screens");

            // A player with the usual effects on the picture
            ScriptObject &usual = Make(u"Engine.PostProcessChain"), &mixer = Make(u"Engine.UberPostProcessEffect"), &other = Make(u"Engine.UberPostProcessEffect"), &blur = Make(u"Engine.PostProcessEffect");
            Put(usual, u"Effects", { &mixer, nullptr, &blur, &other }), In(*engine, u"DefaultPostProcess") = &usual;
            ScriptObject& comes = *machine.MakeObject(program.Find(u"Engine.LocalPlayer"), engine, {}, nullptr);
            ScriptObject& whole = *In(comes, u"PlayerPostProcess");
            Expect(Count(comes, u"PlayerPostProcessChains") == 1 && At(comes, u"PlayerPostProcessChains") != &usual && Count(whole, u"Effects") == 2, "one that mixes, and the others");
            Of<std::u16string>(own, u"PostProcessManagerClassName") = u"OurEngine.OurPostProcessManager";
            Expect(Refused([&] { With(own, u"CreatePostProcessManager", nullptr); }, "of nobody"), "effects of nobody");
            In(own, u"PostProcessManager") = nullptr, With(own, u"CreatePostProcessManager", &comes), With(own, u"CreatePostProcessManager", nullptr);
            ScriptObject& pictures = *In(own, u"PostProcessManager");
            Expect(In(pictures, u"LocalPlayer") == &comes && Whole(pictures, u"GlobalPostProcessPosition") == -1 && Count(comes, u"PlayerPostProcessChains") == 0
                       && IsA(At(*In(comes, u"PlayerPostProcess"), u"Effects"), u"OurEngine.OurUberPostProcessEffect"),
                   "the title's own instead");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Texts, &Test::Presence, &Test::Starting, &Test::Configured, &Test::Stores, &Test::Keys, &Test::Shaking, &Test::Assigning, &Test::Window })
        try
        {
            Test t; // each begins anew
            (t.*part)();
            failures += t.failures;
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n", e.what());
            failures++;
        }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
