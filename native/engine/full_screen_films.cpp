#include "full_screen_films.h"

#include "engine.h"
#include "interface_films.h"
#include "loading_screens.h"
#include "sequences.h"
#include "settings_files.h"
#include "text.h"

#include <algorithm>

namespace Native
{
    namespace
    {
        // What stands after `key` in quotes, as in (Name="CommonLoader", Resource="Loader_default.loader")
        std::u16string Quoted(const std::u16string& line, const std::u16string& key)
        {
            const size_t at = Folded(line).find(Folded(key) + u"=\"");
            if (at == line.npos)
                return {};
            const size_t from = at + key.size() + 2, to = line.find(u'"', from);
            return to == line.npos ? std::u16string() : line.substr(from, to - from);
        }
        std::string Plain(const std::u16string& text)
        {
            std::string plain;
            for (const char16_t c : text)
                plain += c < 128 ? char(c) : '?';
            return plain;
        }
    }

    std::shared_ptr<const Flash::Movie> FullScreenFilms::Keep(ScriptObject* info)
    {
        const auto movie = FilmFile(m_machine, m_state, info);
        if (!movie || std::ranges::any_of(m_movies, [&](const Known& one) { return one.movie == movie; }))
            return movie;
        m_movies.push_back({ movie, info->path });
        for (const Flash::Import& one : movie->imports)
            if (!m_others.contains(one.file))
            {
                m_others[one.file] = nullptr;
                ScriptObject* whose = nullptr;
                OtherFilmFile(m_machine, m_state, one.file, movie, &whose);
                m_others[one.file] = Keep(whose);
            }
        return movie;
    }

    void FullScreenFilms::Prepare(std::function<void(const std::string&)> said)
    {
        m_said = std::move(said);
        const SettingsFiles* const settings = m_machine.World().Settings();
        const SettingsSection* const about = settings ? settings->Find(SettingsFiles::FileFor(u"Engine"), u"FullScreenMovie") : nullptr;
        if (!about || SettingsFiles::IsOn(about->Find(u"bForceNoMovies")))
            return;
        for (const std::u16string* const key : about->List(u"SkipKeys"))
            m_keys.push_back(m_machine.NameFrom(*key));
        Keep(m_machine.World().Find(FilmLetters(m_machine)));
        for (const std::u16string* const line : about->List(u"NamedMovies")) // 82A0A038
        {
            const std::u16string name = Quoted(*line, u"Name"), resource = Quoted(*line, u"Resource");
            m_resources[Folded(name)].push_back(resource);
            if (!resource.starts_with(u"mov://"))
                if (!(m_films[resource] = Keep(m_machine.World().Find(resource))))
                    m_said("there is no film " + Plain(resource));
        }
        auto& films = m_state.loading_films;
        films.show = [this](const std::u16string& name) { return Start(name, false); };
        films.play = [this](const std::u16string& name, bool, int32_t, bool may_skip) { return Start(name, may_skip); }; // these films have no end, and no frames to begin at
        films.stop = [this](float after, bool, bool at_once) { return Stop(after, at_once); };
        films.plays = [this] {
            const std::lock_guard lock(m_busy);
            return m_playback != nullptr;
        };
        films.halt = [this] { // 82A08CE0
            const std::lock_guard lock(m_busy);
            m_halts++;
        };
        films.go_on = [this] { // 82A08F20
            const std::lock_guard lock(m_busy);
            m_halts = std::max(0, m_halts - 1);
        };
        films.under_menu = [](bool) {}; // VERIFIED_NOOP: 82A09170 only changes where films of pictures are shown, and these are none
        films.break_off = [this] { // 82A08AD8: it goes on until the game can begin
            const std::lock_guard lock(m_busy);
            m_until_ready = true;
        };
        films.game_is_ready = [this] { // 82A09C20
            {
                const std::lock_guard lock(m_busy);
                if (!std::exchange(m_until_ready, false))
                    return;
            }
            EndFilm(m_machine, m_state, 0.0f, false, true);
        };
        films.key = [this](ScriptName key, bool pressed) { return Ends(key, pressed); };
    }

    bool FullScreenFilms::Start(const std::u16string& name, bool may_skip)
    {
        const auto known = m_resources.find(Folded(name));
        const std::lock_guard lock(m_busy);
        if (known == m_resources.end())
            return m_playback != nullptr;
        const std::u16string& resource = known->second[size_t(m_machine.random.Next()) % known->second.size()];
        const auto film = m_films.find(resource);
        if (film == m_films.end())
        {
            m_said("not shown yet: " + Plain(resource)); // videos
            return m_playback != nullptr;
        }
        if (!film->second)
            return m_playback != nullptr;
        if (m_playback && !m_ended) // it goes on; all films have the same player
            return true;
        LookUpWords();
        Flash::Host host = HostOfFilms(m_machine, m_state);
        host.load = [this](const std::u16string& file, const std::shared_ptr<const Flash::Movie>&) {
            const auto one = m_others.find(file);
            return one == m_others.end() ? nullptr : one->second;
        };
        host.random = [this] { return std::uniform_real_distribution<>()(m_random); };
        host.call = [this](Flash::Playback& playback, const std::u16string& method, std::span<const Flash::Value> values) -> Flash::Value { // 82A3BA78
            if (Folded(method) != u"translate" || values.empty())
                return {};
            const std::u16string asked = Folded(playback.Scripts().ToText(values[0]));
            if (asked == u"%loading_hint%")
                return Flash::Value(m_hints.Choose([this] { return int32_t(m_random() & 0x7FFF); }));
            return asked == u"%loading_text%" ? Flash::Value(m_word) : Flash::Value{};
        };
        m_drawer = {}, m_size = film->second->bounds;
        m_playback = std::make_unique<Flash::Playback>(film->second, std::move(host));
        m_ended = false, m_may_skip = may_skip, m_until_ready = false, m_ends_in = 0.0f, m_halts = 0;
        return true;
    }

    bool FullScreenFilms::Stop(float after, bool at_once)
    {
        const std::lock_guard lock(m_busy);
        if (!m_playback)
            return false;
        if (!at_once && after > 0.0f)
            m_ends_in = after;
        else
            m_ended = true;
        return true;
    }

    bool FullScreenFilms::Ends(ScriptName key, bool pressed)
    {
        {
            const std::lock_guard lock(m_busy);
            if (!m_playback || !m_may_skip || !pressed || std::ranges::find(m_keys, key) == m_keys.end())
                return false;
        }
        EndFilm(m_machine, m_state, 0.0f, false, true);
        return true;
    }

    void FullScreenFilms::LookUpWords()
    {
        m_hints = HintsFor(m_machine, m_state, ChapterOfHints(m_machine, m_state), Killer(m_machine, m_state));
        m_word = LoadingWord(m_machine, m_state);
    }

    void FullScreenFilms::Tick(float seconds)
    {
        const std::lock_guard lock(m_busy);
        if (!m_playback || m_halts > 0)
            return;
        if (m_ended)
            m_playback.reset(), m_ended = false;
        else if (LookUpWords(); m_ends_in > 0.0f && (m_ends_in -= seconds) <= 0.0f)
            m_ended = true;
    }

    bool FullScreenFilms::Shows() const
    {
        const std::lock_guard lock(m_busy);
        return m_playback && !m_ended && m_halts == 0;
    }

    void FullScreenFilms::Go(float seconds)
    {
        const std::lock_guard lock(m_busy);
        if (m_playback && !m_ended && m_halts == 0)
            m_playback->Advance(seconds);
    }

    std::vector<Flash::Command> FullScreenFilms::Picture(std::array<float, 2>& size)
    {
        const std::lock_guard lock(m_busy);
        if (!m_playback || m_ended || m_halts > 0)
            return {};
        const Flash::Box& stage = m_size;
        size = { (stage.right - stage.left) / 20.0f, (stage.bottom - stage.top) / 20.0f };
        return m_drawer.Draw(*m_playback);
    }
}
