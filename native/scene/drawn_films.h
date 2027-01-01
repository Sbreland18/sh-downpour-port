#pragma once
// The films of the interface in a picture: over it, and on pictures that things in the level show (829861F8, 82985E40).

#include "film_renderer.h"
#include "interface_films.h"

#include <functional>
#include <string>
#include <unordered_map>

namespace Native::Scene
{
    class DrawnFilms
    {
    public:
        // `find`: a picture of the game, for the films' own pictures
        DrawnFilms(Rhi::Device& device, ScriptMachine& m, EngineState& state, std::function<Show::FilmRenderer::Found(ScriptObject&)> find, std::function<void(const std::string&)> trouble);

        // 829861F8: before the scene, those that are shown on a picture. `target`: what that picture is painted on
        // `begun`: a picture with something on it that the films leave there
        void OnPictures(const std::function<Rhi::Texture*(ScriptObject&)>& target, const ScriptObject* begun = nullptr);
        // 82985E40: after it, those over the screen, from back to front
        void Over(Rhi::Texture& screen, uint32_t width, uint32_t height);

    private:
        void Draw(const std::shared_ptr<InterfaceFilm>& film, Rhi::Texture& to, const Rhi::Rect& place, bool with_alpha);

        Rhi::Device& m_device;
        ScriptMachine& m_machine;
        EngineState& m_state;
        std::function<Show::FilmRenderer::Found(ScriptObject&)> m_find;
        std::function<void(const std::string&)> m_trouble;
        Show::FilmRenderer m_over, m_on; // each keeps surfaces of its size
        std::unordered_map<const Flash::Playback*, Flash::Drawer> m_drawers;
    };

    // The package's group that a movie lies in with its pictures, and the picture's name without its ending
    std::u16string PathOfFilmPicture(const std::u16string& movie, const std::u16string& file);
    // 829861F8, 82985E40: whether the player's interface may be seen; films that don't ask for it are
    bool InterfaceShows(ScriptMachine& m, const EngineState& state);
}
