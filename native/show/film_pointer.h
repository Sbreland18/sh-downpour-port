#pragma once
// The mouse in the game's own menus, as the playable port has it (patches/downpour/menu_mouse.cpp): the row under it is chosen, the left button
// presses it, the right one goes back, and the wheel goes up and down. The films know a mouse; the console just never told them of one.

#include "interface_films.h"
#include "playback.h"

#include <SDL3/SDL.h>

#include <array>
#include <functional>
#include <optional>
#include <vector>

namespace Native::Show
{
    class FilmPointer
    {
    public:
        // `size` of the window, `shape` of the picture that lies at its middle. Of the presses only what is meant for a menu
        void Hear(const SDL_Event& event, const std::array<float, 2>& size, float shape);
        // Gives the film of the menu what has come since. `on_film`: a place on the picture, both 0 to 1, as one on what the film is painted on, or
        // nothing while it isn't to be seen. Returns whether a menu is open
        using OnFilm = std::function<std::optional<std::array<float, 2>>(const InterfaceFilm& film, const std::array<float, 2>& at)>;
        bool Tell(ScriptMachine& m, EngineState& state, const OnFilm& on_film);
        uint16_t Buttons(double now); // of a gamepad, that the right button and the wheel stand for at the time

    private:
        struct Act
        {
            Flash::MouseEvent what;
            std::array<float, 2> at;
        };
        std::vector<Act> m_acts;
        std::optional<std::array<float, 2>> m_at;
        const InterfaceFilm* m_film = nullptr; // that knows where it is
        uint16_t m_button = 0, m_presses = 0;
        double m_until = 0;
    };

    std::shared_ptr<InterfaceFilm> OpenMenu(EngineState& state); // the film that has the first player's keys
}
