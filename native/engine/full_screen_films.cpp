#include "full_screen_films.h"

#include "engine.h"
#include "interface_films.h"
#include "notices.h"
#include "loading_screens.h"
#include "player_settings.h"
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
        if (std::ranges::any_of(m_resources, [](const auto& one) { return std::ranges::any_of(one.second, [](const std::u16string& resource) { return resource.starts_with(u"mov://"); }); }))
            if (m_video_words.Prepare(m_machine, m_state.language); m_video_words.Font().movie)
                m_movies.push_back({ m_video_words.Font().movie, m_video_words.Pictures() });
        auto& films = m_state.loading_films;
        films.show = [this](const std::u16string& name) { return Start(name, false, 0, false); };
        films.play = [this](const std::u16string& name, bool rounds, int32_t skipped, bool may_skip) { return Start(name, rounds, skipped, may_skip); };
        films.stop = [this](float after, bool to_the_end, bool at_once) { return Stop(after, to_the_end, at_once); };
        films.plays = [this] {
            const std::lock_guard lock(m_busy);
            return Plays();
        };
        films.halt = [this] { // 82A08CE0
            const std::lock_guard lock(m_busy);
            m_halts++;
            if (m_video)
                m_video->Halt(true);
        };
        films.go_on = [this] { // 82A08F20
            const std::lock_guard lock(m_busy);
            m_halts = std::max(0, m_halts - 1);
            if (m_video)
                m_video->Halt(m_halts > 0);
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

    void FullScreenFilms::Begins(bool may_skip)
    {
        m_ended = false, m_may_skip = may_skip, m_until_ready = false, m_ends_in = 0.0f, m_halts = 0;
    }

    // 82A0B128. A file is named as in mov://..\SHGame\Movies\X360\start_trailer.wmv
    bool FullScreenFilms::StartVideo(const std::u16string& resource, bool rounds, int32_t skipped)
    {
        std::u16string file = resource.substr(resource.find(u"://") + 3);
        if (file.starts_with(u"..\\"))
            file.erase(0, 3);
        m_video.reset(); // if one is there it is at its end, and its sound ends before that of the next begins
        std::string why = "nobody here decodes videos";
        std::unique_ptr<FilmVideo> video = open_video ? open_video(file, why) : nullptr;
        if (!video)
            return m_said("not shown: " + Plain(resource) + ": " + why), false;
        m_playback.reset(), m_video = std::move(video), m_file = std::move(file);
        m_rounds = rounds ? 0x7FFFFFFF : 0, m_skipped = uint64_t(std::max(0, skipped));
        m_video_words.Take(m_machine, m_state.language, m_file);
        return true;
    }

    bool FullScreenFilms::Start(const std::u16string& name, bool rounds, int32_t skipped, bool may_skip)
    {
        const auto known = m_resources.find(Folded(name));
        const std::lock_guard lock(m_busy);
        if (known == m_resources.end())
            return Plays();
        const std::u16string& resource = known->second[size_t(m_machine.random.Next()) % known->second.size()];
        const auto film = m_films.find(resource);
        if (film == m_films.end())
        {
            if (m_video && !m_ended)
                return true;
            if (StartVideo(resource, rounds, skipped))
                Begins(may_skip);
            return Plays();
        }
        if (!film->second)
            return Plays();
        if (m_playback && !m_ended) // it goes on; all films of this kind have the same player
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
        m_video.reset(); // one of another kind ends
        m_playback = std::make_unique<Flash::Playback>(film->second, std::move(host));
        Begins(may_skip);
        return true;
    }

    bool FullScreenFilms::Stop(float after, bool to_the_end, bool at_once)
    {
        const std::lock_guard lock(m_busy);
        if (!Plays())
            return false;
        if (m_video && !at_once && (to_the_end || after > 0.0f)) // 82A0BCD0
        {
            if (to_the_end)
                m_rounds = 1;
            else
                m_ends_in = after, m_rounds = 0; // and it still goes on to its end
        }
        else if (!at_once && after > 0.0f)
            m_ends_in = after;
        else
            m_ended = true;
        return true;
    }

    bool FullScreenFilms::Ends(ScriptName key, bool pressed)
    {
        {
            const std::lock_guard lock(m_busy);
            if (!Plays() || !m_may_skip || !pressed || std::ranges::find(m_keys, key) == m_keys.end())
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
        if (!Plays() || m_halts > 0)
            return;
        m_power = 2.1f / m_state.gamma.value_or(2.2f); // 82A0D4D0: lfs f0,3144(r30) / fdivs f0,f0,f1, by the screen's gamma
        m_subtitles = m_video && GameOf(m_machine, m_state) && PlayerSetting(m_machine, m_state, int32_t(Setting::Subtitles)) > 0; // 82A09768
        if (m_ended)
            m_playback.reset(), m_video.reset(), m_ended = false;
        else if (m_video) // 82A0E1F8
        {
            m_ends_in = std::max(0.0f, m_ends_in - seconds);
            m_ended = m_rounds < 0 && m_ends_in <= 0.0f;
        }
        else if (LookUpWords(); m_ends_in > 0.0f && (m_ends_in -= seconds) <= 0.0f)
            m_ended = true;
    }

    bool FullScreenFilms::Shows() const
    {
        const std::lock_guard lock(m_busy);
        return Plays() && !m_ended && m_halts == 0;
    }

    void FullScreenFilms::Go(float seconds)
    {
        const std::lock_guard lock(m_busy);
        if (!Plays() || m_ended || m_halts > 0)
            return;
        if (m_playback)
            return m_playback->Advance(seconds);
        if (m_rounds < 0 && m_ends_in <= 0.0f)
            return; // the next turn of the game ends it
        m_video->Go(seconds);
        if (!m_video->Over())
            return;
        // It begins once more, and if it need not it is at its end
        m_rounds = std::max(-1, m_rounds - 1);
        if (std::string why; m_rounds >= 0 || m_ends_in > 0.0f)
        {
            m_video.reset(); // its sound ends first
            if (!(m_video = open_video(m_file, why)))
                m_said("not shown again: " + why), m_playback.reset();
        }
    }

    bool FullScreenFilms::Video(const std::function<void(const FilmVideo::Picture&, float, const std::vector<Flash::Command>&)>& with)
    {
        const std::lock_guard lock(m_busy);
        if (!m_video || m_ended || m_halts > 0)
            return false;
        if (const FilmVideo::Picture* const picture = m_video->Now(); picture && picture->number > m_skipped)
            with(*picture, m_power, m_subtitles ? m_video_words.Draw(picture->seconds) : std::vector<Flash::Command>());
        return true;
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
