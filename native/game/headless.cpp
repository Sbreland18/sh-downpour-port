// The game without a window, a picture or a sound: NativeHeadless FOLDER [--map ADDRESS] [--turns N] [--values FILE] [--press TURN:BUTTON]... [--play TURN[:NUMBER]] [--roam TURNS] [--stir TURNS] [--entry N] [--do TURN:WHAT]... [--reach MAP] [--tell] [--missing]
// BUTTON: up, down, left, right, start, back, a, b, x, y, lb, rb, ls or rs, held for three turns. --tell shows what the films of the interface are told.
// --play lets somebody play who presses what comes, from that turn on; the number is where it draws from. Without MAP at the end the result is 1.
// --roam puts that player somewhere else every so many turns: at one of the places that characters walk by, in any level that is there.
// --stir lets one of the named events of the levels' scripts happen every so many turns, whichever comes: the story jumps about.
// --entry is the number of the way into a chapter, as if it had been chosen from the list of chapters.
// --do TURN:WHAT lets one thing happen at a turn, and may be given often: +NAME wants a part of the world to be there from then on, !NAME is a named event (once no film plays), :COMMAND is one that the player gives by text, and the end of
// the address of a step is that step. So a chapter can be left without playing it.
// --missing passes over functions of the engine's that nobody has written yet, names them and goes on, to see what else a map needs. What it does then is wrong.
// FILE gets all objects with their values at the end, as tools/live_objects.py --values writes them from the original's memory.

#include "world_checks.h"
#include "game.h"
#include "interface_films.h"
#include "player_keys.h"
#include "saving.h"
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
        uint32_t Draw(uint32_t below) { return m_next = m_next * 1664525 + 1013904223, uint32_t(uint64_t(m_next) * below >> 32); }

    private:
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
    std::vector<std::pair<int, std::u16string>> orders;
    std::optional<Player> player;
    int plays_from = 0, roams = 0, stirs = 0;
    std::optional<int32_t> entry;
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
        else if (!std::strcmp(given[i], "--roam") && i + 1 < count)
            roams = std::atoi(given[++i]);
        else if (!std::strcmp(given[i], "--stir") && i + 1 < count)
            stirs = std::atoi(given[++i]);
        else if (!std::strcmp(given[i], "--entry") && i + 1 < count)
            entry = std::atoi(given[++i]);
        else if (!std::strcmp(given[i], "--do") && i + 1 < count)
        {
            const std::string one = given[++i];
            const size_t colon = one.find(':');
            if (colon == std::string::npos || colon + 1 == one.size())
                return std::fprintf(stderr, "--do TURN:WHAT\n"), 1;
            orders.push_back({ std::atoi(one.c_str()), { one.begin() + ptrdiff_t(colon) + 1, one.end() } });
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
        return std::fprintf(stderr, "NativeHeadless FOLDER [--map ADDRESS] [--turns N] [--values FILE] [--press TURN:BUTTON] [--play TURN[:NUMBER]] [--roam TURNS] [--stir TURNS] [--entry N] [--do TURN:WHAT] [--reach MAP] [--tell] [--missing]\n"), 1;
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
        if (entry)
            game->State().chapter.entry = *entry, game->State().chapter_was_chosen = true;
        const bool there = game->GoToMap(map, error);
        warnings();
        if (!there)
            return say("no map: " + std::string(error.begin(), error.end())), 1;
        say("the map is there");
        std::u16string map_now;
        const auto look = [&] {
            const Native::ScriptObject* const world = Native::Steps::WorldInfo(game->State());
            std::u16string now = world ? world->path.substr(0, world->path.find(u'.')) : u"none";
            if (const auto chapter = Native::OptionOf(Native::Inside(game->Machine(), *game->State().engine, u"LastURL"), u"chapter="); world && chapter)
                now += u", the chapter " + *chapter;
            if (now != map_now)
                say("turn " + std::to_string(turn) + ": the map " + Native::PlainText(now)), map_now = now;
        };
        bool film_shows = false;
        const auto film = [&] {
            if (const bool now = game->Films().Shows(); now != film_shows)
                say("turn " + std::to_string(turn) + (now ? ": a film over the whole screen" : ": no film over the screen any more")), film_shows = now;
        };
        const auto person = [&] {
            Native::ScriptMachine& m = game->Machine();
            const Native::ScriptArray& players = Native::Field<Native::ScriptArray>(m, *game->State().engine, u"GamePlayers");
            Native::ScriptObject* const who = players.count ? m.Use(Native::Field<Native::ScriptObject*>(m, **static_cast<Native::ScriptObject**>(static_cast<void*>(players.data)), u"Actor")) : nullptr;
            return who ? m.Use(Native::Field<Native::ScriptObject*>(m, *who, u"Pawn")) : nullptr;
        };
        // A film moves the player. If its level went away around it, the original wouldn't survive that either (82C73C50).
        const auto in_film = [&] {
            Native::ScriptMachine& m = game->Machine();
            bool there = false;
            for (const Native::ScriptObject& o : m.World().Objects())
                there = there || (o.type && o.data && m.Program().IsA(o.type->id, m.Program().Find(u"SHGame.PlayerSkeletalMeshActor")) && Native::Field<bool>(m, const_cast<Native::ScriptObject&>(o), u"bActive"));
            return there;
        };
        const auto roam = [&] {
            Native::ScriptMachine& m = game->Machine();
            Native::ScriptObject* const body = person();
            if (in_film())
                return say("a film is playing");
            std::vector<Native::Vector> places;
            for (const Native::ScriptObject& o : m.World().Objects())
                if (o.type && o.data && m.Program().IsA(o.type->id, m.Program().Find(u"Engine.NavigationPoint")) && Native::Field<Native::ScriptObject*>(m, const_cast<Native::ScriptObject&>(o), u"WorldInfo"))
                    places.push_back(Native::Field<Native::Vector>(m, const_cast<Native::ScriptObject&>(o), u"Location"));
            if (body && !places.empty() && Native::PutActor(m, game->State(), *body, places[player->Draw(uint32_t(places.size()))], false, false))
                say("one of " + std::to_string(places.size()) + " places");
        };
        const auto stir = [&] {
            Native::ScriptMachine& m = game->Machine();
            std::set<std::u16string> names;
            for (const Native::ScriptObject& o : m.World().Objects())
                if (o.type && o.data && m.Program().IsA(o.type->id, m.Program().Find(u"Engine.SeqEvent_RemoteEvent")))
                    names.insert(m.World().Names().Text(Native::Field<Native::ScriptName>(m, const_cast<Native::ScriptObject&>(o), u"EventName")));
            if (names.empty())
                return;
            const std::u16string& one = *std::next(names.begin(), player->Draw(uint32_t(names.size())));
            say("turn " + std::to_string(turn) + ": the event " + Native::PlainText(one) + ", one of " + std::to_string(names.size()));
            Native::Steps::ActivateRemoteEvents(m, game->State(), m.NameFrom(one));
        };
        const auto order = [&](const std::u16string& what, bool first) {
            Native::ScriptMachine& m = game->Machine();
            if (first)
                say("turn " + std::to_string(turn) + ": " + Native::PlainText(what));
            if (what[0] == u'!')
                return Native::Steps::ActivateRemoteEvents(m, game->State(), m.NameFrom(what.substr(1)));
            if (what[0] == u':')
            {
                Native::ScriptObject* const local = Native::Field<Native::ScriptArray>(m, *game->State().engine, u"GamePlayers").count > 0 ? Native::Steps::At(Native::Field<Native::ScriptArray>(m, *game->State().engine, u"GamePlayers"), 0) : nullptr;
                Native::ScriptObject* const who = local ? m.Use(Native::Field<Native::ScriptObject*>(m, *m.Use(local), u"Actor")) : nullptr;
                if (!who || !Native::CommandForPlayer(m, game->State(), *who, what.substr(1)).empty())
                    throw Native::ScriptError("nobody knows the command " + Native::PlainText(what.substr(1)));
                return;
            }
            const auto field = [&](const Native::ScriptObject& o, const char16_t* name) -> bool& { return Native::Field<bool>(m, const_cast<Native::ScriptObject&>(o), name); };
            size_t found = 0;
            for (const Native::ScriptObject& o : m.World().Objects())
                if (!o.type || !o.data)
                    continue;
                else if (what[0] == u'+')
                {
                    if (m.Program().IsA(o.type->id, m.Program().Find(u"Engine.LevelStreaming")) && Native::Folded(m.World().Names().Text(Native::Field<Native::ScriptName>(m, const_cast<Native::ScriptObject&>(o), u"PackageName"))) == Native::Folded(what.substr(1)))
                        field(o, u"bShouldBeLoaded") = field(o, u"bShouldBeVisible") = true, found++;
                }
                else if (o.path.ends_with(what) && m.Program().IsA(o.type->id, m.Program().Find(u"Engine.SequenceOp")))
                {
                    Native::ScriptObject& step = const_cast<Native::ScriptObject&>(o);
                    Native::Steps::Input(m, step, 0).Get<bool>(u"bHasImpulse") = true;
                    Native::Steps::AppendNew(m, *m.Use(Native::Field<Native::ScriptObject*>(m, step, u"ParentSequence")), u"ActiveSequenceOps", &step), found++;
                }
            if (first && found != 1)
                throw Native::ScriptError("there are " + std::to_string(found) + " of " + Native::PlainText(what));
        };
        const auto where = [&] {
            if (Native::ScriptObject* const body = person())
            {
                const Native::Vector& at = Native::Field<Native::Vector>(game->Machine(), *body, u"Location");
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
            for (auto& [when, what] : orders)
                if (when == turn && what[0] != u'+' && in_film())
                    when += 30;
                else if (when == turn || (turn > when && what[0] == u'+')) // an area that the player isn't in would send the part away again
                    order(what, when == turn);
            if (player && roams > 0 && turn > plays_from && turn % roams == 0)
                roam(), where();
            if (player && stirs > 0 && turn > plays_from && turn % stirs == 0 && !in_film()) // no level goes while a film in it has the player
                stir();
            game->Turn(1.0f / 30), game->Films().Go(1.0f / 30), film(), sounds.Go(1.0f / 30), warnings(), look();
            if (player && turn >= plays_from && turn % 300 == 0)
                where();
        }
        say(std::to_string(turns) + " turns");
        if (!to_reach.empty() && map_now.find(to_reach) == std::u16string::npos)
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
