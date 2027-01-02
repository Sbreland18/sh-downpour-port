#include "drawn_films.h"

#include "playback.h"

#include <algorithm>

namespace Native::Scene
{
    std::u16string PathOfFilmPicture(const std::u16string& movie, const std::u16string& file)
    {
        const size_t group = movie.rfind(u'.');
        return (group == movie.npos ? std::u16string() : movie.substr(0, group + 1)) + file.substr(0, file.rfind(u'.'));
    }

    bool InterfaceShows(ScriptMachine& m, const EngineState& state)
    {
        const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
        ScriptObject* const player = players.count ? m.Use(*reinterpret_cast<ScriptObject* const*>(players.data)) : nullptr;
        ScriptObject* const controller = player ? m.Use(Field<ScriptObject*>(m, *player, u"Actor")) : nullptr;
        ScriptObject* const interface = controller ? m.Use(Field<ScriptObject*>(m, *controller, u"myHUD")) : nullptr;
        return interface && Field<bool>(m, *interface, u"bShowHUD");
    }

    DrawnFilms::DrawnFilms(Rhi::Device& device, ScriptMachine& m, EngineState& state, std::function<Show::FilmRenderer::Found(ScriptObject&)> find, std::function<void(const std::string&)> trouble)
        : m_device(device), m_machine(m), m_state(state), m_find(std::move(find)), m_trouble(std::move(trouble)),
          m_over(device, [this](const Flash::Movie& movie, const Flash::Picture& picture) -> Show::FilmRenderer::Found {
              for (const auto& [info, one] : FilmsOf(m_state).movies)
                  if (one.get() == &movie)
                  {
                      const ScriptObject* const found = m_machine.World().Find(PathOfFilmPicture(info->path, picture.file), u"Texture2D"); // a film may be called the same
                      return found ? m_find(const_cast<ScriptObject&>(*found)) : Show::FilmRenderer::Found{};
                  }
              for (const auto& [texture, one] : FilmsOf(m_state).pictures)
                  if (one.get() == &movie)
                      return m_find(const_cast<ScriptObject&>(*texture));
              return {};
          }),
          m_on(device, [this](const Flash::Movie& movie, const Flash::Picture& picture) { return m_over.Find(movie, picture); })
    {
    }

    void DrawnFilms::Draw(const std::shared_ptr<InterfaceFilm>& film, Rhi::Texture& to, const Rhi::Rect& place, bool with_alpha)
    {
        Flash::Playback& play = PlaybackOf(m_machine, m_state, film);
        Show::FilmRenderer& renderer = with_alpha ? m_on : m_over;
        if (!renderer.Draw(to, place, m_drawers[&play].Draw(play), film->place[2], film->place[3], false, 2, with_alpha))
            m_trouble("a film: " + renderer.Error());
    }

    void DrawnFilms::OnPictures(const std::function<Rhi::Texture*(ScriptObject&)>& target, const ScriptObject* begun)
    {
        constexpr float kNothing[4] = {};
        std::erase_if(m_drawers, [&](const auto& one) { // films that are gone
            const auto& films = FilmsOf(m_state).by_player;
            return std::ranges::none_of(films, [&](const auto& film) { return film.second && film.second->playback.get() == one.first; });
        });
        for (const auto& film : FilmsOf(m_state).on_textures)
        {
            if (!film->shown || !film->texture)
                continue;
            Rhi::Texture* const to = target(*film->texture);
            if (!to)
                continue;
            if (film->texture != begun && film->owner && Field<bool>(m_machine, *film->owner, u"bClearBeforeRendering"))
                m_device.ClearTexture(*to, kNothing);
            Draw(film, *to, { 0, 0, int32_t(to->Width()), int32_t(to->Height()) }, true);
        }
    }

    void DrawnFilms::Over(Rhi::Texture& screen, uint32_t width, uint32_t height)
    {
        const InterfaceFilms& all = FilmsOf(m_state);
        const std::array<float, 2> size = all.screen.value_or(std::array{ 1280.0f, 720.0f });
        const float x = float(width) / size[0], y = float(height) / size[1];
        const bool shows = InterfaceShows(m_machine, m_state);
        for (const auto& film : all.open)
        {
            const bool always = film->owner && Field<bool>(m_machine, *film->owner, u"bDisplayWithHudOff");
            if (!always && (!film->shown || !shows))
                continue;
            const auto& [left, top, wide, high] = film->place;
            Draw(film, screen, { int32_t(left * x), int32_t(top * y), int32_t((left + wide) * x), int32_t((top + high) * y) }, false);
        }
    }
}
