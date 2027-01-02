#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS // sscanf
#endif
// The game in its window, without the recompiled code: NativePlay FOLDER [--map ADDRESS] [--saves FOLDER] [--config FOLDER] [--achievements FILE] [--achievement-data FILE] [--bindings FILE] [--audio FILE] [--d3d12 | --vulkan] [--size WIDTHxHEIGHT] [--full] [--no-vsync] [--hidden] [--mute]
//     [--turns N] [--press TURN:BUTTON]... [--stick FROM:TO:LEFT X:LEFT Y:RIGHT X:RIGHT Y]... [--film TURN:NAME]... [--earn TURN:NUMBER]... [--key TURN:NUMBER]... [--picture FILE [--each N]] [--present TURN:FILE]... [--colors N] [--sound FILE] [--loud PART] [--times] [--validation]
// FOLDER is the one with the game's packages (CookedXenon). Alt and Return: the whole screen or a window.
// With --turns the game goes on by turns of 1/30 s and ends after so many; then only --press presses anything, where BUTTON is the number that the gamepad has for it: 16 is Start, 4096 is A.
// --film shows one of the films over the whole screen, by the name that the settings have for it ([FullScreenMovie] of the engine).
// --picture writes what was shown last; --colors: at least so many different ones in it, or it fails. --times tells every few seconds how long a turn and a picture take.
// --config: the folder of graphics.ini, bindings.ini and audio.ini, the same as those of the playable port; without it nothing is read but the last two, where the program is started. Of graphics.ini it uses the window, the frame rate,
// what happens without the focus, the picture's shape, depth of field, bloom, shafts of light, flares, the page of settings (F10), the achievements (F4) and the performance overlay (F3) so far.
// --achievements: what the player has earned; without it, achievements.json beside the saved games. The playable port can use the same file. --achievement-data: their names and pictures, which tools/xex_unpack.py --resource takes from the
// game's program; without it none is shown. F3 shows how fast it goes.
// F4, or Back and the left stick of a gamepad: the list of achievements. --earn TURN:NUMBER gives the player one; --key TURN:NUMBER is a key of the keyboard, by SDL's number for it (F4 is 61).
// --present TURN:FILE writes what the window gets then, with what lies over the picture, for tools/bbuf.py.
// Nothing comes from the speakers with --turns. --sound writes what they would get; --loud: how loud it has to be at least once, where 1 is as loud as it gets, or it fails.
#include "achievement_popup.h"
#include "game.h"
#include "interface_films.h"
#include "kept_achievements.h"
#include "loading_picture.h"
#include "menu_films.h"
#include "pc_settings.h"
#include "picture_files.h"
#include "port_config.h"
#include "saved_files.h"
#include "perf_overlay.h"
#include "port_pages.h"
#include "scene_renderer.h"
#include "script.h"
#include "sequences.h"
#include "sound_output.h"
#include "sound_record.h"
#include "value_lines.h"
#include "video_player.h"
#include "window_device.h"
#include "film_pointer.h"
#include "window_input.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace Native;

namespace
{
    struct Wishes
    {
        std::filesystem::path folder, saves, achievements, achievement_data, config, bindings, audio, sound;
        std::u16string map;
        std::string picture;
#ifdef _WIN32
        std::optional<bool> vulkan; // else as the settings say
#else
        std::optional<bool> vulkan = true;
#endif
        bool full = false, hidden = false, times = false, validation = false, waits = true, mute = false;
        float loud = 0;
        int width = 0, height = 0, turns = 0;
        size_t least_colors = 0;
        int each = 0; // also a picture after every so many turns
        std::vector<std::pair<int, int>> presses, earns, keys;
        struct Pointed
        {
            int turn = 0;
            bool click = false;
            std::array<float, 2> at{};
        };
        std::vector<Pointed> points; // of the mouse, as parts of the window
        std::vector<std::pair<int, std::string>> presents;
        std::vector<std::pair<int, std::u16string>> films;
        struct Stick { int from = 0, to = 0; std::array<float, 4> sticks{}; }; // the left one's sideways and forward, and the right one's
        std::vector<Stick> sticks;
        struct Look { int from = 0, to = 0; std::array<float, 2> each{}; }; // degrees to the right and up in each turn, as by the mouse
        std::vector<Look> looks;
    };

    std::optional<Wishes> WishesOf(int count, char** given)
    {
        Wishes w;
        for (int i = 1; i < count; i++)
        {
            const std::string one = given[i];
            const char* const next = i + 1 < count ? given[i + 1] : nullptr;
            if (one == "--vulkan" || one == "--d3d12")
                w.vulkan = one == "--vulkan";
            else if (one == "--full")
                w.full = true;
            else if (one == "--hidden")
                w.hidden = true;
            else if (one == "--mute")
                w.mute = true;
            else if (one == "--times")
                w.times = true;
            else if (one == "--validation") // the graphics system looks for mistakes
                w.validation = true;
            else if (one == "--no-vsync")
                w.waits = false;
            else if (!one.starts_with("--"))
                w.folder = one;
            else if (!next)
                return std::nullopt;
            else
            {
                i++;
                if (one == "--map")
                    w.map.assign(next, next + std::strlen(next));
                else if (one == "--saves")
                    w.saves = next;
                else if (one == "--achievements")
                    w.achievements = next;
                else if (one == "--achievement-data")
                    w.achievement_data = next;
                else if (one == "--present")
                {
                    const char* const colon = std::strchr(next, ':');
                    if (!colon)
                        return std::nullopt;
                    w.presents.push_back({ std::atoi(next), colon + 1 });
                }
                else if (one == "--config")
                    w.config = next;
                else if (one == "--bindings")
                    w.bindings = next;
                else if (one == "--audio")
                    w.audio = next;
                else if (one == "--sound")
                    w.sound = next;
                else if (one == "--loud")
                    w.loud = float(std::atof(next));
                else if (one == "--picture")
                    w.picture = next;
                else if (one == "--turns")
                    w.turns = std::atoi(next);
                else if (one == "--each")
                    w.each = std::atoi(next);
                else if (one == "--colors")
                    w.least_colors = size_t(std::atoi(next));
                else if (one == "--press")
                {
                    auto& [turn, button] = w.presses.emplace_back();
                    if (std::sscanf(next, "%d:%d", &turn, &button) != 2)
                        return std::nullopt;
                }
                else if (one == "--key")
                {
                    if (auto& [turn, key] = w.keys.emplace_back(); std::sscanf(next, "%d:%d", &turn, &key) != 2)
                        return std::nullopt;
                }
                else if (one == "--point" || one == "--click")
                {
                    auto& [turn, click, at] = w.points.emplace_back();
                    if (click = one == "--click"; std::sscanf(next, "%d:%f:%f", &turn, &at[0], &at[1]) != 3)
                        return std::nullopt;
                }
                else if (one == "--earn")
                {
                    if (auto& [turn, id] = w.earns.emplace_back(); std::sscanf(next, "%d:%d", &turn, &id) != 2)
                        return std::nullopt;
                }
                else if (one == "--film")
                {
                    const char* const colon = std::strchr(next, ':');
                    if (!colon)
                        return std::nullopt;
                    w.films.push_back({ std::atoi(next), { colon + 1, next + std::strlen(next) } });
                }
                else if (one == "--look")
                {
                    if (auto& [from, to, each] = w.looks.emplace_back(); std::sscanf(next, "%d:%d:%f:%f", &from, &to, &each[0], &each[1]) != 4)
                        return std::nullopt;
                }
                else if (one == "--stick")
                {
                    auto& [from, to, at] = w.sticks.emplace_back();
                    if (std::sscanf(next, "%d:%d:%f:%f:%f:%f", &from, &to, &at[0], &at[1], &at[2], &at[3]) != 6)
                        return std::nullopt;
                }
                else if (one != "--size" || std::sscanf(next, "%dx%d", &w.width, &w.height) != 2 || w.width < 16 || w.height < 16)
                    return std::nullopt;
            }
        }
        return w.folder.empty() ? std::nullopt : std::optional(w);
    }

    double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

    bool WritePicture(const std::string& path, const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height)
    {
        std::ofstream to(path, std::ios::binary);
        to << "P6\n" << width << ' ' << height << "\n255\n";
        const std::array<uint32_t, 256> ramp = Scene::ScreenRamp(); // as the television gets it
        for (size_t i = 0; i < rgba.size(); i += 4)
            for (size_t k = 0; k < 3; k++)
                to.put(char(((ramp[rgba[i + k]] & 1023) * 255 + 511) / 1023));
        return bool(to.flush());
    }

    // How long things take, on average and at most
    struct Times
    {
        double turns = 0, draws = 0, most = 0, since = Now();
        int frames = 0;
        void Add(double turn, double draw)
        {
            turns += turn, draws += draw, most = std::max(most, turn + draw), frames++;
            if (const double now = Now(); now - since >= 5)
            {
                std::printf("%.1f pictures in a second; a turn takes %.1f ms, a picture %.1f ms; the longest both %.1f ms\n", frames / (now - since), turns / frames * 1000, draws / frames * 1000, most * 1000), std::fflush(stdout);
                *this = {};
            }
        }
    };

    int Play(const Wishes& w)
    {
        const bool by_itself = w.turns > 0;
        AchievementPopup popup;
        AchievementList list(popup);
        PcSettingsPanel pages(popup);
        if (!w.config.empty())
            Port::LoadConfig((w.config / "graphics.ini").string());
        const Port::Config& settings = Port::Config::Get(); // it may change at any time
        std::optional<PerfOverlay> over; // it goes after the window's device, and its parts after it
        // As the playable port: wider than 16:9 shows more at the sides, higher more above and below; nothing beyond 32:9 and 16:10
        float display = w.width ? float(w.width) / float(w.height) : Game::kShape;
        if (!w.width && !by_itself)
        {
            SDL_Init(SDL_INIT_VIDEO);
            if (const SDL_DisplayMode* const screen = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay()); screen && screen->h > 0)
                display = float(screen->w) / float(screen->h);
        }
        const float shape = std::clamp(settings.aspect > 0 ? settings.aspect : display, 16.0f / 10, 32.0f / 9); // a change of it waits for the next start
        const int window_height = w.width ? w.height : 720, window_width = w.width ? w.width : int(std::lround(float(window_height) * shape));
        // The window comes first, as reading the game takes a while.
        WindowDevice window(w.vulkan.value_or(settings.backend == Port::Config::GraphicsBackend::Vulkan) ? Rhi::Backend::Vulkan : Rhi::Backend::D3D12, "Silent Hill: Downpour", window_width, window_height, (w.hidden ? SDL_WINDOW_HIDDEN : SDL_WINDOW_RESIZABLE) | (w.full || (settings.borderless && !by_itself) ? SDL_WINDOW_FULLSCREEN : 0), w.validation);
        if (!window.device)
            return std::puts("no graphics card that can do it"), 77;
        over.emplace(*window.device);
#ifndef _WIN32 // there the program's own icon is the window's
        {
#include NATIVE_WINDOW_ICON
            SDL_Surface* const icon = SDL_CreateSurfaceFrom(kWindowIconSize, kWindowIconSize, SDL_PIXELFORMAT_RGBA32, const_cast<unsigned char*>(kWindowIconPixels), kWindowIconSize * 4);
            if (icon)
                SDL_SetWindowIcon(window.window, icon);
            SDL_DestroySurface(icon);
        }
#endif
        const std::array<uint32_t, 256> ramp = Scene::ScreenRamp();
        window.device->SetGammaRamp(ramp.data());
        std::optional<WindowInput> input;
        if (!by_itself || !w.config.empty())
            Port::AddSettingsOwner(&input.emplace((w.bindings.empty() ? w.config / "bindings.ini" : w.bindings).string()));

        const auto say = [](const std::string& what) { std::puts(what.c_str()), std::fflush(stdout); };
        const ScriptProgram* program = nullptr;
        Mixer mixer([&](const ScriptObject& wave) { return StoredSound(*program, wave); }, MakeFrameReader, [&](const std::string& what) { say("  not heard: " + what); });
        Game game(w.folder, say, &mixer);
        program = &game.Machine().Program();
        SavedFiles kept;
        if (!w.saves.empty())
            game.saved_games = kept = ReadSavedFiles(w.saves);
        game.Films().open_video = [&](const std::u16string& file, std::string& why) { return OpenVideo(w.folder, file, &mixer, why); };
        game.earned = Show::KeepAchievements(w.achievements.empty() && !w.saves.empty() ? w.saves / "achievements.json" : w.achievements, w.achievement_data);
        if (!w.achievement_data.empty())
            over->AddPanel(&list);
        over->AddPanel(&pages), over->AddPanel(&popup);
        Show::OfferPages(!w.achievement_data.empty());
        if (InterfaceFilms& films = FilmsOf(game.State()); !w.config.empty()) // the port's rows in the menus, and larger subtitles
        {
            films.change = [list = !w.achievement_data.empty()](std::span<const uint8_t> film) -> std::optional<std::vector<uint8_t>> {
                auto other = Port::MenuFilms::Edit(film.data(), film.size(), list);
                std::vector<uint8_t> bytes = other ? std::move(*other) : std::vector<uint8_t>(film.begin(), film.end());
                const bool points = Port::MenuFilms::SelectOnRollOver(bytes.data(), bytes.size());
                return other || points ? std::optional(std::move(bytes)) : std::nullopt;
            };
            films.own_words = [](const std::u16string& word) { 
                std::string plain;
                for (const char16_t letter : word)
                    plain += letter < 128 ? char(letter) : '?';
                return Port::MenuFilms::Answer(plain);
            };
        }
        game.SetShape(shape);
        game.Start();
        ScriptMachine& m = game.Machine();
        Scene::WaitingRipples ripples;
        game.State().ripple = [&](ScriptObject& surface, Water& water) { ripples.Move(m, surface, water); };
        std::ifstream shaders(w.folder / "GlobalShaderCache-Xbox360.bin", std::ios::binary);
        const std::vector<uint8_t> general{ std::istreambuf_iterator<char>(shaders), {} };
        Scene::SceneRenderer renderer(*window.device, m, game.State(), Scene::PictureFiles(w.folder), ReadGlobalShaders(general), [](const std::string& what) { std::printf("  not drawn: %s\n", what.c_str()), std::fflush(stdout); });
        renderer.Ripples(ripples);

        SoundRecord record(mixer, !w.sound.empty());
        std::optional<SoundOutput> speakers;
        if (!by_itself)
            if (!speakers.emplace(mixer, w.audio.empty() ? w.config / "audio.ini" : w.audio, w.mute).Works())
                say("no speakers");
        if (speakers)
            Port::AddSettingsOwner(&speakers->Settings());

        int pixel_width = 0, pixel_height = 0;
        SDL_GetWindowSizeInPixels(window.window, &pixel_width, &pixel_height);
        uint32_t width = 0, height = 0; // of the picture
        const auto fit = [&] {
            if (int x = 0, y = 0; SDL_GetWindowSizeInPixels(window.window, &x, &y) && x > 0 && y > 0 && (x != pixel_width || y != pixel_height))
            {
                pixel_width = x, pixel_height = y;
                if (!window.device->Resize(uint32_t(x), uint32_t(y)))
                    throw std::runtime_error("the window's new size cannot be used");
            }
            // As large as the window lets a picture of this shape be
            width = uint32_t(std::min(pixel_width, int(std::lround(float(pixel_height) * shape)))), height = uint32_t(std::min(pixel_height, int(std::lround(float(pixel_width) / shape))));
        };
        bool leaves = false;
        Show::FilmPointer pointer;
        int last_page = -1;    // turn when one was open
        bool free = by_itself; // the mouse: it has a cursor, and doesn't look around
        const auto free_mouse = [&](bool wanted) {
            if (by_itself || wanted == free)
                return;
            free = wanted;
            SDL_SetWindowRelativeMouseMode(window.window, !free && (SDL_GetWindowFlags(window.window) & SDL_WINDOW_INPUT_FOCUS));
            if (SDL_Event event{}; free) // where it is
                event.type = SDL_EVENT_MOUSE_MOTION, SDL_GetMouseState(&event.motion.x, &event.motion.y), SDL_PushEvent(&event);
        };
        const auto hear = [&] {
            for (SDL_Event event; SDL_PollEvent(&event);)
            {
                if (Show::PageHears(window.window, event))
                    continue;
                if (event.type == SDL_EVENT_QUIT)
                    leaves = true;
                if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_RETURN && (event.key.mod & SDL_KMOD_ALT) && !event.key.repeat)
                    SDL_SetWindowFullscreen(window.window, !(SDL_GetWindowFlags(window.window) & SDL_WINDOW_FULLSCREEN));
                if (!by_itself && (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED || event.type == SDL_EVENT_WINDOW_FOCUS_LOST))
                    SDL_SetWindowRelativeMouseMode(window.window, event.type == SDL_EVENT_WINDOW_FOCUS_GAINED && !free);
                if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_F3 && !event.key.repeat)
                    over->Toggle();
                if (speakers && (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED || event.type == SDL_EVENT_WINDOW_FOCUS_LOST))
                    speakers->SetFocused(event.type == SDL_EVENT_WINDOW_FOCUS_GAINED);
                if (input)
                    input->Hear(event);
                if (int x = 0, y = 0; free && SDL_GetWindowSize(window.window, &x, &y) && x > 0 && y > 0)
                    pointer.Hear(event, { float(x), float(y) }, shape);
            }
        };
        Show::LoadingPicture loading(*window.device, game.Films(), [&](const std::u16string& path) { return renderer.PictureNamed(path); });
        double film_time = Now();
        const auto film_goes_on = [&] {
            const double now = Now();
            game.Films().Go(by_itself ? 1.0f / 30 : std::min(float(now - film_time), 0.25f)), film_time = now;
        };
        const auto draw_film = [&]() -> Rhi::Texture* {
            Rhi::Texture* const picture = loading.Draw(width, height);
            if (!loading.Error().empty())
                throw std::runtime_error("the film while loading is not drawn: " + loading.Error());
            return picture;
        };
        const auto present = [&](Rhi::Texture* picture, bool waits) {
            over->OnFrame(SDL_GetTicksNS());
            return window.device->EndFrame(picture, waits ? 1 : 0);
        };
        // What may take long is done beside the window, which shows the film of it meanwhile and doesn't stop
        Show::Helper helper;
        int meanwhile = 0; // so many pictures
        const auto beside = [&](const std::function<void()>& what) {
            if (by_itself)
                return what();
            struct Settled // whoever leaves early takes along what the work still writes to
            {
                Show::Helper& helper;
                ~Settled() { helper.Settle(); }
            } settled{ helper };
            helper.Begin(what);
            for (const double start = Now(); !helper.Done(0.01f);)
                if (Now() - start > 0.05)
                {
                    hear();
                    if (leaves)
                        SDL_HideWindow(window.window);
                    fit(), film_goes_on();
                    if (Rhi::Texture* const picture = draw_film(); picture && !present(picture, w.waits && settings.vsync))
                        throw std::runtime_error("the picture could not be shown");
                    else if (picture)
                        meanwhile++;
                }
            if (w.times && meanwhile > 0)
                std::printf("%d pictures of a film while something was loaded\n", std::exchange(meanwhile, 0)), std::fflush(stdout);
        };
        fit();
        {
            std::u16string error;
            bool there = false;
            beside([&] { there = game.GoToMap(w.map, error); });
            if (!there)
                return std::printf("no map: %s\n", PlainText(error).c_str()), 1;
        }
        Scene::View view;
        Rhi::Texture* shown = nullptr;
        Times times;
        double before = Now();
        bool focused = true;
        Uint64 next = 0; // when a picture may come again, as the player limits them
        const auto keep_pace = [&] {
            float most = settings.unlock_fps ? settings.fps_limit : 30.0f;
            if (!focused && settings.background_fps > 0 && (most <= 0 || settings.background_fps < most))
                most = settings.background_fps;
            if (by_itself || most <= 0)
                return;
            const Uint64 now = SDL_GetTicksNS(), each = Uint64(double(SDL_NS_PER_SECOND) / most);
            if (next > now)
                SDL_DelayPrecise(next - now);
            next = std::max(next, now > each ? now - each : 0) + each; // what came late is not made up for
        };
        bool let_go = true; // what closed the list is not meant for the game
        for (int turn = 0; !by_itself || turn < w.turns; turn++)
        {
            for (const auto& [when, key] : w.keys)
                if (when == turn)
                {
                    SDL_Event event{};
                    event.type = SDL_EVENT_KEY_DOWN, event.key.scancode = SDL_Scancode(key), event.key.down = true;
                    SDL_PushEvent(&event);
                }
            for (const auto& [when, click, at] : w.points)
                if (when == turn || (click && when + 4 == turn))
                {
                    int x = 0, y = 0;
                    SDL_GetWindowSize(window.window, &x, &y);
                    SDL_Event event{};
                    event.type = SDL_EVENT_MOUSE_MOTION, event.motion.x = at[0] * float(x), event.motion.y = at[1] * float(y);
                    SDL_PushEvent(&event);
                    if (click)
                    {
                        event = {}, event.type = when == turn ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                        event.button.button = SDL_BUTTON_LEFT, event.button.x = at[0] * float(x), event.button.y = at[1] * float(y), SDL_PushEvent(&event);
                    }
                }
            hear();
            if (leaves || game.State().quits)
                return 0;
            if (bool on = false; Port::TakeBorderlessRequest(on))
                SDL_SetWindowFullscreen(window.window, on);
            Show::PageGoesOn(Now());
            fit();
            const double start = Now();
            float seconds = 1.0f / 30;
            if (by_itself)
            {
                Gamepad& pad = game.pads[0];
                pad = {}, pad.there = !w.presses.empty() || !w.sticks.empty();
                for (const auto& [from, button] : w.presses)
                    if (turn >= from && turn < from + 3)
                        pad.buttons |= uint16_t(button);
                if (input)
                {
                    std::array<bool, SDL_SCANCODE_COUNT> keys{};
                    if (Show::PageIsOpen())
                        last_page = turn;
                    for (const auto& [from, key] : w.keys) // what was for a page of the port is not for the game
                        keys[size_t(key) % keys.size()] |= from > last_page && turn >= from && turn < from + 12;
                    pad.buttons |= input->OfKeys(keys.data(), int(keys.size()), 0).buttons;
                }
                for (const auto& [from, to, at] : w.sticks)
                {
                    const auto whole = [](float part) { return int16_t(std::lround(std::clamp(part, -1.0f, 1.0f) * 32767)); };
                    if (turn >= from && turn < to)
                        pad.left = { whole(at[0]), whole(at[1]) }, pad.right = { whole(at[2]), whole(at[3]) };
                }
            }
            else
            {
                seconds = std::clamp(float(start - before), 0.0005f, 0.1f); // after something that took long, the game does not jump
                game.pads = input->Held(window.window, float(start - before)), game.turned = input->Turned();
                const bool holds = std::ranges::any_of(game.pads, [](const Gamepad& pad) { return pad.buttons != 0; });
                let_go = !Show::PageIsOpen() && (let_go || !holds);
                if (!let_go)
                    for (Gamepad& pad : game.pads)
                        pad = Gamepad{ pad.there, {}, {}, {}, {}, {} };
            }
            const bool menu = !w.config.empty() && Show::OpenMenu(game.State()), points = menu && input && input->PointsInMenus();
            if (input)
                input->InMenu(menu);
            free_mouse(points || Show::PageIsOpen());
            if (points && !Show::PageIsOpen())
            {
                pointer.Tell(m, game.State(), [&](const InterfaceFilm& film, const std::array<float, 2>& at) { return film.texture ? renderer.OnPainted(*film.texture, at) : std::optional(at); });
                if (let_go || by_itself)
                    game.pads[0].buttons |= pointer.Buttons(by_itself ? turn / 30.0 : start);
            }
            before = start;
            focused = by_itself || (SDL_GetWindowFlags(window.window) & SDL_WINDOW_INPUT_FOCUS);
            const bool rests = shown && (Show::PageIsOpen() || (!focused && settings.pause_on_focus_loss));
            if (speakers)
                speakers->Rest(rests);
            if (input)
                input->Shake(rests ? std::remove_cvref_t<decltype(game.Shakes())>{} : game.Shakes(), start);
            if (rests) // over the last picture, and nothing goes on
            {
                for (const auto& [when, file] : w.presents)
                    if (when == turn)
                        window.device->CaptureNextPresent(file);
                if (!present(shown, !by_itself && w.waits && settings.vsync))
                    return std::puts("the picture could not be shown"), 1;
                keep_pace();
                continue;
            }
            for (const auto& [when, name] : w.films)
                if (when == turn && !game.State().loading_films.play(name, false, 0, false))
                    return std::puts("there is no such film"), 1;
            for (const auto& [from, to, each] : w.looks)
            {
                if (turn >= from && turn < to)
                    game.turned = each;
                if (turn == from || turn == to)
                    std::printf("turn %d: looks %.2f degrees to the right, %.2f up\n", turn, view.turn.yaw * 360.0 / 65536, view.turn.pitch * 360.0 / 65536);
            }
            beside([&] { game.Turn(seconds); });
            film_goes_on();
            if (by_itself)
                record.Go(seconds);
            if (!w.saves.empty() && !WriteSavedFiles(w.saves, game.saved_games, kept))
                std::puts("a saved game could not be written"), std::fflush(stdout);
            for (const auto& [when, id] : w.earns)
                if (when == turn)
                    game.State().achievements.give(0, id);
            Show::KeepNew(game.earned);
            const double turned = Now();
            if (const auto seen = Scene::ViewOfPlayer(m, game.State())) // otherwise from where it was
                view = *seen, Scene::ShowMore(view, shape);
            shown = draw_film(); // 82A08370: the scene isn't drawn under it
            renderer.Want({ settings.depth_of_field, settings.bloom, settings.light_shafts, settings.lens_flares });
            if (!shown && (!renderer.Draw(view, width, height) || !renderer.DrawFilms()))
                return std::printf("not drawn in turn %d: %s\n", turn, renderer.Error().c_str()), 1;
            if (!shown)
                shown = renderer.Picture();
            if (by_itself && turn + 1 == w.turns)
                break;
            if (w.each > 0 && turn > 0 && turn % w.each == 0 && !w.picture.empty())
                if (std::vector<uint8_t> now; !window.device->ReadTexture(*shown, now) || !WritePicture(w.picture + "." + std::to_string(turn), now, width, height))
                    return std::puts("a picture cannot be written"), 1;
            const double drawn = Now();
            for (const auto& [when, file] : w.presents)
                if (when == turn)
                    window.device->CaptureNextPresent(file);
            if (!present(shown, !by_itself && w.waits && settings.vsync))
                return std::puts("the picture could not be shown"), 1;
            keep_pace();
            if (w.times)
                times.Add(turned - start, drawn - turned);
        }
        std::vector<uint8_t> rgba;
        if (!window.device->ReadTexture(*shown, rgba))
            return std::puts("the picture cannot be read"), 1;
        std::set<uint32_t> colors;
        for (size_t i = 0; i < rgba.size(); i += 4)
            colors.insert(uint32_t(rgba[i]) << 16 | uint32_t(rgba[i + 1]) << 8 | rgba[i + 2]);
        std::printf("%d turns, %zu colors\n", w.turns, colors.size());
        if (!w.picture.empty() && !WritePicture(w.picture, rgba, width, height))
            return std::puts("the picture cannot be written"), 1;
        std::printf("sound: %.3f at the loudest, heard %.0f%% of the time\n", record.Loudest(), record.PartHeard() * 100);
        if (!w.sound.empty() && !record.Write(w.sound))
            return std::puts("the sound cannot be written"), 1;
        if (record.Loudest() < w.loud || !std::isfinite(record.Loudest()))
            return std::puts("FAIL: not loud enough"), 1;
        return colors.size() < w.least_colors ? (std::puts("FAIL: too few colors"), 1) : 0;
    }
}

int main(int count, char** given)
{
    const std::optional<Wishes> wishes = WishesOf(count, given);
    if (!wishes)
        return std::fputs("NativePlay FOLDER [--map ADDRESS] [--saves FOLDER] [--config FOLDER] [--achievements FILE] [--achievement-data FILE] [--bindings FILE] [--audio FILE] [--d3d12 | --vulkan] [--size WIDTHxHEIGHT] [--full] [--no-vsync] [--hidden] [--mute]\n"
                          "    [--turns N] [--press TURN:BUTTON] [--stick FROM:TO:X:Y:X:Y] [--picture FILE [--each N]] [--present TURN:FILE]... [--colors N] [--sound FILE] [--loud PART] [--times] [--validation]\n", stderr), 1;
    std::error_code error;
    if (!std::filesystem::is_directory(wishes->folder, error))
        return std::puts("no folder with packages"), 77;
    try
    {
        return Play(*wishes);
    }
    catch (const NotWritten& e)
    {
        std::printf("NOT WRITTEN: %s\n", e.what());
    }
    catch (const std::exception& e)
    {
        std::printf("ERROR: %s\n", e.what());
    }
    return 1;
}
