// The game without a window, a picture or a sound: NativeHeadless FOLDER [--map ADDRESS] [--turns N] [--values FILE] [--press TURN:BUTTON]... [--play TURN[:NUMBER]] [--reach MAP] [--tell] [--missing]
// BUTTON: up, down, left, right, start, back, a, b, x, y, lb, rb, ls or rs, held for three turns. --tell shows what the films of the interface are told.
// --play lets somebody play who presses what comes, from that turn on; the number is where it draws from. Without MAP at the end the result is 1.
// --missing passes over functions of the engine's that nobody has written yet, names them and goes on, to see what else a map needs. What it does then is wrong.
// FILE gets all objects with their values at the end, as tools/live_objects.py --values writes them from the original's memory.

#include "game.h"
#include "interface_films.h"
#include "script.h"
#include "sound_record.h"
#include "sequences.h"
#include "value_lines.h"
#include "vector_math.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace
{
    bool WriteValues(Native::Game& game, const char* path)
    {
        std::ofstream to(path, std::ios::binary);
        const auto tell = [&](const Native::ScriptObject& o) {
            if (!o.type || !o.data)
                return;
            to << "object " << Native::PlainText(o.path) << ' ' << Native::PlainText(game.Machine().Program().Path(o.type->id)) << '\n';
            Native::TellValues(game.Machine().World().Names(), "", *o.type, o.data, [&](const std::string& line) { to << ' ' << line << '\n'; });
        };
        for (const Native::ScriptObject& o : game.Machine().World().Objects())
            tell(o);
        for (const Native::ScriptObject& o : game.Machine().World().Made())
            tell(o);
        return bool(to.flush());
    }

    // Which button of the gamepad that is, or 0
    uint16_t ButtonOf(const std::string& name)
    {
        using G = Native::Gamepad;
        constexpr std::pair<const char*, uint16_t> kNames[] = { { "up", G::Up }, { "down", G::Down }, { "left", G::Left }, { "right", G::Right }, { "start", G::Start }, { "back", G::Back }, { "a", G::A },
            { "b", G::B }, { "x", G::X }, { "y", G::Y }, { "lb", G::LeftShoulder }, { "rb", G::RightShoulder }, { "ls", G::LeftStick }, { "rs", G::RightStick } };
        for (const auto& [one, button] : kNames)
            if (name == one)
                return button;
        return 0;
    }

    // What somebody might do who plays without looking: walks and turns some way for a while, and presses something now and then
    class Player
    {
    public:
        explicit Player(uint32_t seed) : m_next(seed) {}
        void Do(Native::Gamepad& pad)
        {
            using G = Native::Gamepad;
            if (m_walks-- <= 0)
                m_walks = 20 + int(Draw(80)), m_left = { Way(), int16_t(Draw(4) ? 32000 : Way()) }, m_right = { int16_t(Draw(2) ? 0 : Way() / 2), 0 };
            if (m_holds-- <= 0)
            {
                constexpr uint16_t kButtons[] = { G::A, G::A, G::A, G::X, G::B, G::Y, G::LeftShoulder, G::RightShoulder, G::Up, G::Down, G::Left, G::Right, G::RightStick, G::LeftStick };
                m_button = Draw(2) ? kButtons[Draw(uint32_t(std::size(kButtons)))] : uint16_t(0), m_holds = m_button ? 2 + int(Draw(10)) : 5 + int(Draw(20));
                m_triggers = { uint8_t(Draw(6) ? 0 : 255), uint8_t(Draw(6) ? 0 : 255) };
            }
            pad.left = m_left, pad.right = m_right, pad.buttons |= m_button, pad.triggers = m_triggers;
        }

    private:
        uint32_t Draw(uint32_t below) { return m_next = m_next * 1664525 + 1013904223, uint32_t(uint64_t(m_next) * below >> 32); }
        int16_t Way() { return int16_t(int(Draw(65000)) - 32500); }
        uint32_t m_next;
        int m_walks = 0, m_holds = 0;
        uint16_t m_button = 0;
        std::array<uint8_t, 2> m_triggers{};
        std::array<int16_t, 2> m_left{}, m_right{};
    };

    std::string TextOf(const Native::Flash::Value& value)
    {
        return value.IsText() ? Native::PlainText(*value.text) : value.kind == Native::Flash::Value::Bool ? value.number ? "true" : "false" : value.IsNumber() ? std::to_string(value.number) : "?";
    }
}

int main(int count, char** given)
{
    std::filesystem::path folder;
    std::u16string map;
    const char* values = nullptr;
    int turns = 60;
    std::vector<std::pair<int, uint16_t>> presses;
    std::optional<Player> player;
    int plays_from = 0;
    bool tells = false, passes_over = false;
    std::set<std::string> missing;
    std::u16string to_reach;
    for (int i = 1; i < count; i++)
        if (!std::strcmp(given[i], "--turns") && i + 1 < count)
            turns = std::atoi(given[++i]);
        else if (!std::strcmp(given[i], "--map") && i + 1 < count)
            map.assign(given[i + 1], given[i + 1] + std::strlen(given[i + 1])), i++;
        else if (!std::strcmp(given[i], "--reach") && i + 1 < count)
            to_reach.assign(given[i + 1], given[i + 1] + std::strlen(given[i + 1])), i++;
        else if (!std::strcmp(given[i], "--values") && i + 1 < count)
            values = given[++i];
        else if (!std::strcmp(given[i], "--play") && i + 1 < count) // from which turn on, and with which number to draw from
        {
            const std::string one = given[++i];
            const size_t colon = one.find(':');
            plays_from = std::atoi(one.c_str());
            player.emplace(colon == std::string::npos ? 1u : uint32_t(std::atoi(one.c_str() + colon + 1)));
        }
        else if (!std::strcmp(given[i], "--tell"))
            tells = true;
        else if (!std::strcmp(given[i], "--missing"))
            passes_over = true;
        else if (!std::strcmp(given[i], "--press") && i + 1 < count)
        {
            const std::string one = given[++i];
            const size_t colon = one.find(':');
            const uint16_t button = colon == std::string::npos ? uint16_t(0) : ButtonOf(one.substr(colon + 1));
            if (!button)
                return std::fprintf(stderr, "--press TURN:BUTTON\n"), 1;
            presses.push_back({ std::atoi(one.c_str()), button });
        }
        else
            folder = given[i];
    if (folder.empty())
        return std::fprintf(stderr, "NativeHeadless FOLDER [--map ADDRESS] [--turns N] [--values FILE] [--press TURN:BUTTON] [--play TURN[:NUMBER]] [--reach MAP] [--tell] [--missing]\n"), 1;
    if (!std::filesystem::is_directory(folder))
        return std::printf("the game is not there: %s\n", folder.string().c_str()), 77; // a test that is left out
    std::optional<Native::Mixer> mixer; // of sounds that are silent, but start and end
    std::optional<Native::Game> game;
    const auto say = [](const std::string& what) { std::printf("%s\n", what.c_str()), std::fflush(stdout); };
    const auto warnings = [&] {
        for (const std::string& one : game->Machine().Warnings())
            say("  warning: " + one);
        game->Machine().ClearWarnings();
    };
    std::string doing = "opening the folder";
    int turn = 0;
    try
    {
        mixer.emplace([&](const Native::ScriptObject& wave) { return Native::StoredSound(game->Machine().Program(), wave); }, nullptr, [&](const std::string& what) { say("  not heard: " + what); });
        Native::SoundRecord sounds(*mixer, false);
        game.emplace(folder, say, &*mixer);
        if (passes_over)
            game->Machine().passes_over = [&](const Native::ScriptFunction& f) {
                if (const std::string name = Native::PlainText(game->Machine().Program().Path(f.id)); missing.insert(name).second)
                    say("turn " + std::to_string(turn) + ": MISSING " + name);
                return true;
            };
        if (tells)
            Native::FilmsOf(game->State()).overhear = [&](const std::u16string& function, std::span<const Native::Flash::Value> values) {
                std::string line = "turn " + std::to_string(turn) + ": " + Native::PlainText(function);
                for (const Native::Flash::Value& value : values)
                    line += " | " + TextOf(value);
                say(line);
            };
        doing = "starting", game->Start(), warnings();
        say("the engine has started");
        doing = "going to the first map";
        std::u16string error;
        const bool there = game->GoToMap(map, error);
        warnings();
        if (!there)
            return say("no map: " + std::string(error.begin(), error.end())), 1;
        say("the map is there");
        std::u16string map_now;
        const auto look = [&] {
            const Native::ScriptObject* const world = Native::Steps::WorldInfo(game->State());
            const std::u16string now = world ? world->path.substr(0, world->path.find(u'.')) : u"none";
            if (now != map_now)
                say("turn " + std::to_string(turn) + ": the map " + Native::PlainText(now)), map_now = now;
        };
        const auto where = [&] {
            Native::ScriptMachine& m = game->Machine();
            const Native::ScriptArray& players = Native::Field<Native::ScriptArray>(m, *game->State().engine, u"GamePlayers");
            Native::ScriptObject* const who = players.count ? m.Use(Native::Field<Native::ScriptObject*>(m, **static_cast<Native::ScriptObject**>(static_cast<void*>(players.data)), u"Actor")) : nullptr;
            if (Native::ScriptObject* const body = who ? m.Use(Native::Field<Native::ScriptObject*>(m, *who, u"Pawn")) : nullptr)
            {
                const Native::Vector& at = Native::Field<Native::Vector>(m, *body, u"Location");
                say("turn " + std::to_string(turn) + ": the player is at " + std::to_string(int(at.x)) + ' ' + std::to_string(int(at.y)) + ' ' + std::to_string(int(at.z)));
            }
        };
        look();
        for (doing = "turn"; turn < turns; turn++)
        {
            Native::Gamepad& pad = game->pads[0];
            pad = {}, pad.there = !presses.empty() || player;
            for (const auto& [from, button] : presses)
                if (turn >= from && turn < from + 3)
                    pad.buttons |= button;
            if (player && turn >= plays_from)
                player->Do(pad);
            game->Turn(1.0f / 30), sounds.Go(1.0f / 30), warnings(), look();
            if (player && turn >= plays_from && turn % 300 == 0)
                where();
        }
        say(std::to_string(turns) + " turns");
        if (!to_reach.empty() && map_now != to_reach)
            return say("it did not come to " + Native::PlainText(to_reach)), 1;
        if (values && !WriteValues(*game, values))
            return say("can't write the values"), 1;
        return 0;
    }
    catch (const Native::NotWritten& e)
    {
        say("NOT WRITTEN, " + doing + " " + std::to_string(turn) + ": " + e.what());
    }
    catch (const std::exception& e)
    {
        say("ERROR, " + doing + " " + std::to_string(turn) + ": " + e.what());
    }
    if (game)
        warnings();
    return 1;
}
