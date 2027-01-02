#include "film_pointer.h"

#include "window_keys.h"

#include <algorithm>

#include <utility>

namespace Native::Show
{
    std::shared_ptr<InterfaceFilm> OpenMenu(EngineState& state)
    {
        ScriptObject* const player = FocusedPlayer(state, 0);
        std::shared_ptr<InterfaceFilm> film = player ? FilmsOf(state).Of(player) : nullptr;
        return film && film->shown && film->plays && film->takes_focus && film->takes_keys ? film : nullptr;
    }

    void FilmPointer::Hear(const SDL_Event& event, const std::array<float, 2>& size, float shape)
    {
        const auto at = [&](float x, float y) -> std::array<float, 2> {
            const float width = std::min(size[0], size[1] * shape), height = std::min(size[1], size[0] / shape);
            return { (x - (size[0] - width) / 2) / width, (y - (size[1] - height) / 2) / height };
        };
        using Flash::MouseEvent;
        if (event.type == SDL_EVENT_MOUSE_MOTION)
        {
            m_at = at(event.motion.x, event.motion.y);
            if (m_acts.empty() || m_acts.back().what != MouseEvent::Move)
                m_acts.push_back({ MouseEvent::Move, *m_at });
            m_acts.back().at = *m_at;
        }
        else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP)
        {
            const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            if (event.button.button == SDL_BUTTON_LEFT)
                m_at = at(event.button.x, event.button.y), m_acts.push_back({ down ? MouseEvent::Down : MouseEvent::Up, *m_at });
            else if (down && event.button.button == SDL_BUTTON_RIGHT)
                m_presses = Gamepad::B;
        }
        else if (event.type == SDL_EVENT_MOUSE_WHEEL && event.wheel.y != 0)
            m_presses = event.wheel.y > 0 ? Gamepad::Up : Gamepad::Down;
    }

    bool FilmPointer::Tell(ScriptMachine& m, EngineState& state, const OnFilm& on_film)
    {
        const std::shared_ptr<InterfaceFilm> film = OpenMenu(state);
        std::vector<Act> acts = std::exchange(m_acts, {});
        if (!film)
            return m_film = nullptr, m_presses = 0, false;
        if (film.get() != m_film) // it starts with the button up, as what opened it may still be held
        {
            acts.clear();
            if (m_at)
                acts = { { Flash::MouseEvent::Move, *m_at }, { Flash::MouseEvent::Up, *m_at } };
            m_film = film.get();
        }
        for (const Act& act : acts)
            if (const auto place = on_film(*film, act.at))
                PointInFilm(m, state, film, act.what, (*place)[0] * film->place[2], (*place)[1] * film->place[3]);
            else if (act.what != Flash::MouseEvent::Down)
                m_film = nullptr; // told when the menu can be seen
        return true;
    }

    uint16_t FilmPointer::Buttons(double now)
    {
        constexpr double kPress = 0.12; // as long as a quick one
        if (const uint16_t pressed = std::exchange(m_presses, uint16_t(0)))
            m_button = pressed, m_until = now + kPress;
        return now < m_until ? m_button : uint16_t(0);
    }
}
