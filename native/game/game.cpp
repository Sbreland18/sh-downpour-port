#include "game.h"

#include "achievements.h"
#include "clearing.h"
#include "engine.h"
#include "engine_start.h"
#include "engine_turn.h"
#include "interface_films.h"
#include "level_files.h"
#include "level_start.h"
#include "level_streaming.h"
#include "loading_game.h"
#include "map_changes.h"
#include "notices.h"
#include "object_files.h"
#include "platform.h"
#include "saving.h"
#include "screen_clouds.h"
#include "subsystems.h"
#include "text.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>
#include <random>
#include <ratio>
#include <utility>

namespace Native
{
    namespace
    {
        std::string Plain(const std::u16string& text)
        {
            std::string plain;
            for (const char16_t c : text)
                plain += c < 128 ? char(c) : '?';
            return plain;
        }
        std::vector<uint8_t> Contents(const std::filesystem::path& file)
        {
            std::ifstream in(file, std::ios::binary);
            if (!in)
                throw FormatError("a file that can't be read: " + file.string());
            return { std::istreambuf_iterator<char>(in), {} };
        }

        // What the original has in memory before its first map: the packages of scripts, and what all maps need
        constexpr const char16_t* kFirst[] = { u"Core", u"Engine", u"GameFramework", u"GFxUI", u"IpDrv", u"OnlineSubsystemLive", u"OurEngine", u"OurGameAI", u"OurGameAICommon",
            u"OurGameAnim", u"OurGameFramework", u"OurGameGFx", u"OurGameInput", u"OurGameOnlineSubsystem", u"OurUtils", u"SHGame", u"SHGameAI", u"Startup_INT" };
    }

    Game::Game(const std::filesystem::path& content, std::function<void(const std::string&)> said, Voices* voices)
        : m_content(content), m_said(std::move(said)), m_settings(SettingsFiles::Parse(Contents(content / "Coalesced_INT.bin"))), m_world(m_program), m_machine(m_program, m_world), m_films(m_machine, m_state)
    {
        m_world.UseSettings(&m_settings);
        // A level that went away leaves its file open here, but nobody finds its objects any more.
        m_world.is_there = [this](const ScriptObject& o) { return o.loaded || !o.stored || m_program.All().contains(o.stored); };
        m_state.has_package = [this](const std::u16string& name) { return m_content.Has(name); };
        m_state.load_package_now = [this](const std::u16string& name) { m_wanted.push_back({ name, [](ScriptObject*) {} }), WaitForLoading(m_state); };
        m_state.load_package = [this](const std::u16string& name, const std::function<void(ScriptObject*)>& then) { m_wanted.push_back({ name, then }); };
        m_state.load_level = [this](const std::u16string& name) {
            m_wanted.push_back({ name, [this, name](ScriptObject* there) {
                LevelHasCome(m_machine, m_state, name, there ? m_world.Find(name + u".TheWorld.PersistentLevel") : nullptr);
            } });
        };
        m_state.loads = [this] { return !m_wanted.empty(); };
        m_state.load_now = [this](float seconds) {
            const auto start = std::chrono::steady_clock::now();
            while (LoadNext() && std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count() < seconds)
                ;
        };
        m_state.clean = [this](bool) { Clear(m_machine, m_state); };
        m_state.always = [this](const ScriptObject& o) { return (o.stored && o.stored.package < m_always) || m_from_start.contains(&o); };
        m_state.animations_in_memory = [this](const std::u16string& name) -> ScriptObject* {
            ScriptObject* const set = m_world.Find(name);
            return set && set->loaded && set->type ? set : nullptr;
        };
        m_state.clock = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
        m_state.new_number = [numbers = std::mt19937(std::random_device{}())]() mutable {
            return std::array<int32_t, 4>{ int32_t(numbers()), int32_t(numbers()), int32_t(numbers()), int32_t(numbers()) };
        };
        m_state.saved.now = [] {
            const std::time_t seconds = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
            std::tm here{};
#ifdef _WIN32
            localtime_s(&here, &seconds);
#else
            localtime_r(&seconds, &here);
#endif
            return EngineState::SavedGames::Time{ here.tm_year + 1900, here.tm_mon + 1, here.tm_wday, here.tm_mday, here.tm_hour, here.tm_min, here.tm_sec, 0 };
        };
        m_state.saved.owner = [this] { // 82C65070
            char digits[20];
            std::snprintf(digits, sizeof(digits), "%016llx", static_cast<unsigned long long>(m_state.profiles[0].number));
            return std::u16string(digits, digits + 16);
        };
        m_state.achievements.give = [this](uint8_t, int32_t id) {
            constexpr int64_t kFrom1601 = 116'444'736'000'000'000; // to 1970
            const auto now = std::chrono::duration_cast<std::chrono::duration<int64_t, std::ratio<1, 10'000'000>>>(std::chrono::system_clock::now().time_since_epoch()).count();
            if (earned.try_emplace(id, uint64_t(now + kFrom1601)).second)
                m_said("achievement " + std::to_string(id) + " is earned");
            return true;
        };
        m_state.achievements.known = [this](uint8_t) { // as many as the game has: it compares
            std::vector<EngineState::KnownAchievement> all;
            if (ScriptObject* const service = Achievements(m_machine, m_state))
            {
                const ScriptArray& list = Field<ScriptArray>(m_machine, *service, u"Achievements");
                for (int32_t i = 0; i < list.count; i++)
                    if (const int32_t id = InList(m_machine, *service, u"Achievements", list, i).Get<int32_t>(u"Id"); id > 0)
                    {
                        EngineState::KnownAchievement& one = all.emplace_back();
                        one.id = id, one.won = earned.contains(id);
                    }
            }
            return all;
        };
        m_state.saved.store = [this](const std::u16string& name, const std::vector<std::byte>& file) { saved_games[Folded(name)] = file; };
        m_state.saved.fetch = [this](const std::u16string& name) { m_wanted_save = Folded(name); };
        m_state.store_settings = [this](ScriptObject& settings) { StoreSettings(settings); };
        m_state.load_settings = [this](ScriptObject& settings) { LoadSettings(settings); };
        m_state.tick_services = [this](float) { GivePlatformItsTurn(m_machine, m_state); };
        m_state.turn.keys = [this](float seconds) { m_gamepads.Tell(m_machine, m_state, pads, seconds, m_now, std::exchange(turned, {})); };
        m_state.turn.draw = [this] { SeeWorld(m_machine, m_state); };
        m_state.show_notices = [this](ScriptObject& screen, float seconds) { TellNotices(m_machine, m_state, screen, seconds); };
        m_state.ripple = [](ScriptObject&, Water&) {}; // VERIFIED_NOOP: there is no picture here, and nothing else shows them
        if (voices)
        {
            m_state.sound_player = &m_sounds.emplace(*voices);
            m_state.sounds_now = [this](bool goes_on) { UpdateSounds(m_machine, m_state, goes_on, m_seconds); };
            m_state.saved.silence = [this](bool interface_too) { StopSounds(m_machine, m_state, interface_too); };
            m_state.where_in_sound = [this](ScriptObject& sound) { return WhereInSound(m_state, sound); };
        }
        m_state.transient = m_world.Refer(DefinitionId{}, u"Transient");
    }

    namespace
    {
        constexpr size_t kPartsOfSetting = 5; // who it belongs to, which one it is, its kind, and its value in two parts; each in four bytes, the lowest first
    }

    void Game::StoreSettings(ScriptObject& settings)
    {
        const ScriptArray& all = Field<ScriptArray>(m_machine, settings, u"ProfileSettings");
        std::vector<std::byte>& file = saved_games[kSettings];
        file.clear();
        const auto put = [&](uint32_t value) {
            for (int i = 0; i < 4; i++)
                file.push_back(std::byte(value >> i * 8));
        };
        for (int32_t i = 0; i < all.count; i++)
        {
            const Members one = InList(m_machine, settings, u"ProfileSettings", all, i);
            const Members setting = one.Inside(u"ProfileSetting"), data = setting.Inside(u"Data");
            put(one.Get<uint8_t>(u"Owner")), put(uint32_t(setting.Get<int32_t>(u"PropertyId"))), put(data.Get<uint8_t>(u"Type"));
            put(uint32_t(data.Get<int32_t>(u"Value1"))), put(uint32_t(data.Get<int32_t>(u"Value2")));
        }
    }

    void Game::LoadSettings(ScriptObject& settings)
    {
        const auto known = saved_games.find(kSettings);
        if (known == saved_games.end() || known->second.size() % (kPartsOfSetting * 4) != 0)
            return;
        const std::vector<std::byte>& file = known->second;
        ScriptArray& all = Field<ScriptArray>(m_machine, settings, u"ProfileSettings");
        ResizeArray(ElementOf(m_machine, settings, u"ProfileSettings"), all, int32_t(file.size() / (kPartsOfSetting * 4)));
        for (int32_t i = 0; i < all.count; i++)
        {
            std::array<uint32_t, kPartsOfSetting> parts{};
            for (size_t k = 0; k < kPartsOfSetting * 4; k++)
                parts[k / 4] |= uint32_t(file[size_t(i) * kPartsOfSetting * 4 + k]) << k % 4 * 8;
            const Members one = InList(m_machine, settings, u"ProfileSettings", all, i);
            const Members setting = one.Inside(u"ProfileSetting"), data = setting.Inside(u"Data");
            one.Get<uint8_t>(u"Owner") = uint8_t(parts[0]), setting.Get<int32_t>(u"PropertyId") = int32_t(parts[1]), data.Get<uint8_t>(u"Type") = uint8_t(parts[2]);
            data.Get<int32_t>(u"Value1") = int32_t(parts[3]), data.Get<int32_t>(u"Value2") = int32_t(parts[4]);
        }
    }

    void Game::SetShape(float shape)
    {
        constexpr float kWidth = 1280, kHeight = 720; // the original's
        FilmsOf(m_state).screen = { shape > kShape ? std::round(kHeight * shape) : kWidth, shape < kShape ? std::round(kWidth / shape) : kHeight };
    }

    void Game::Start()
    {
        if (!FilmsOf(m_state).screen)
            SetShape(kShape);
        std::vector<uint32_t> first;
        for (const char16_t* const name : kFirst)
            first.push_back(Add(name).value_or(~0u));
        if (const auto missing = std::ranges::find(first, ~0u); missing != first.end())
            throw FormatError("the game needs the package " + Plain(kFirst[missing - first.begin()]));
        RegisterObjectFunctions(m_machine);
        RegisterEngineFunctions(m_machine, m_state);
        Read(first); // together, as they know each other's classes
        m_said(std::to_string(first.size()) + " packages with " + std::to_string(m_world.Objects().size()) + " objects");
        const std::u16string letters = FilmLetters(m_machine);
        if (!LoadPackage(letters.substr(0, letters.find(u'.')) + u"_SF")) // as cooked packages are called that are loaded by themselves
            m_said("no letters for the interface");
        if (!LoadPackage(u"loader_default_SF"))
            m_said("no film for what takes a while");
        StartEngine(m_machine, m_state);
        m_state.load_now(std::numeric_limits<float>::infinity());
        m_films.Prepare(m_said);
        m_always = uint32_t(m_program.PackageCount()); // 829FF008
        for (const ScriptObject& o : m_world.Made())
            if (o.data)
                m_from_start.insert(&o);
    }

    bool Game::GoToMap(const std::u16string& address, std::u16string& error)
    {
        return GoTo(m_machine, m_state, address.empty() ? FirstMap(m_machine) : ReadAddress(nullptr, address), error);
    }

    void Game::Turn(float seconds)
    {
        m_now += seconds, m_seconds = seconds, m_state.mixer.clock = m_now;
        m_films.Tick(seconds);
        LoadNext();
        if (const std::optional<std::u16string> name = std::exchange(m_wanted_save, std::nullopt))
        {
            const auto file = saved_games.find(*name);
            ScriptObject* const manager = SaveManager(m_machine, m_state);
            if (file != saved_games.end() && manager)
                TakeSavedGame(m_machine, m_state, *manager, file->second);
        }
        TickServices(m_machine, m_state, seconds, kServicesFirst);
        TickEngine(m_machine, m_state, seconds);
        TickServices(m_machine, m_state, seconds, kServicesAtEnd);
        PassClouds(m_machine, m_state); // the original does it when it draws
    }

    bool Game::LoadNext()
    {
        if (m_wanted.empty())
            return false;
        const Wanted next = std::move(m_wanted.front());
        m_wanted.pop_front();
        const bool there = LoadPackage(next.package);
        if (next.then)
            next.then(there ? m_world.Refer(DefinitionId{}, next.package) : nullptr);
        return true;
    }

    bool Game::LoadPackage(const std::u16string& name)
    {
        const std::optional<uint32_t> package = Add(name);
        if (package)
            Read({ *package }); // also what was cleared away since
        return package.has_value();
    }

    std::optional<uint32_t> Game::Add(const std::u16string& name)
    {
        if (const auto known = m_packages.find(Folded(name)); known != m_packages.end())
            return known->second;
        const std::filesystem::path* const file = m_content.Find(name);
        if (!file)
            return std::nullopt;
        std::string error;
        std::optional<Package> package = Package::Load(*file, error);
        if (!package)
            throw FormatError(Plain(name) + ": " + error);
        if (!m_program.Add(file->stem().u16string(), std::move(*package), error))
            throw FormatError(Plain(name) + ": " + error);
        const uint32_t index = uint32_t(m_program.PackageCount() - 1);
        m_packages.emplace(Folded(name), index);
        // Others may have spoken of its objects before.
        for (size_t i = 0; i < m_program.PackageAt(index).Exports().size(); i++)
            m_world.HasCome({ index, ObjectReference(i + 1) });
        return index;
    }

    void Game::Read(const std::vector<uint32_t>& packages)
    {
        for (const uint32_t package : packages)
        {
            std::vector<ScriptObject*> known;
            bool used = false; // by the world, as a level
            for (size_t i = 0; i < m_program.PackageAt(package).Exports().size(); i++)
                if (const DefinitionId id{ package, ObjectReference(i + 1) }; !m_program.All().contains(id) && m_world.Comes(id))
                    if (ScriptObject* const o = m_world.Refer(id, m_program.Path(id)); o->loaded && o->stored == id)
                        known.push_back(o), used = used || FindLevel(m_state, o);
            if (!used)
                TakeLeftOvers(m_machine, m_state, known);
        }
        std::vector<ScriptObject*> come; // all that is not there yet, before any of them brings others along
        for (const uint32_t package : packages)
            for (size_t i = 0; i < m_program.PackageAt(package).Exports().size(); i++)
            {
                const DefinitionId id{ package, ObjectReference(i + 1) };
                if (m_program.All().contains(id) || !m_world.Comes(id))
                    continue;
                ScriptObject* const o = m_world.Refer(id, m_program.Path(id));
                if (o->loaded)
                    continue;
                if (o->stored != id) // another package had it, and it was cleared away since
                    m_world.HasCome(id);
                come.push_back(o);
            }
        for (ScriptObject* const o : come)
            m_world.Load(*o);
        for (ScriptObject* const o : come)
            ReadObjectFile(m_machine, m_state, *o);
        std::erase_if(come, [](const ScriptObject* o) { return !o->type; }); // such as meshes and models, whose classes no package has
        for (ScriptObject* const o : come)
            AfterLoading(m_machine, *o, &m_state);
    }
}
