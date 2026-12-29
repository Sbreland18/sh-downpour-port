#pragma once
// The films of the interface (GFxUI.GFxMoviePlayer): opening and closing them, which lies over which, which of them gets the player's keys, and how
// they and the scripts call each other. native/flash plays them.

#include "fields.h"

#include <array>
#include <memory>
#include <random>
#include <set>
#include <span>
#include <unordered_map>
#include <vector>

namespace Native
{
    namespace Flash { class Playback; struct Movie; struct Value; }

    // One that is loaded, as the original's engine keeps it beside the player
    struct InterfaceFilm
    {
        ScriptObject* owner = nullptr;   // the player
        ScriptObject* info = nullptr;    // GFxUI.GFxMovieInfo: what is played
        ScriptObject* texture = nullptr; // it is shown there instead of over the screen
        std::unique_ptr<Flash::Playback> playback; // see PlaybackOf
        double time = 0;                 // when it went on last, by its clock
        bool active = false, shown = false, plays = false, takes_focus = true, takes_keys = true;
        bool speaks = true;              // whether the scripts hear its calls
        uint8_t clock = 0;               // GFxTimingMode
        std::array<float, 4> place{ 0.0f, 0.0f, 1280.0f, 720.0f }; // on the screen: from where, and how large
        std::unordered_map<const ScriptObject*, Flash::Value> things; // what the GFxUI.GFxObject of the scripts mean in it

        InterfaceFilm();
        ~InterfaceFilm();
    };

    struct InterfaceFilms
    {
        using Films = std::vector<std::shared_ptr<InterfaceFilm>>;
        Films loaded;                 // all that are not on a texture, until they are unloaded
        Films open;                   // of these the ones that are shown, those that lie on top last
        std::array<Films, 5> layers;  // the same by DepthPriorityGroup
        Films on_textures;
        Films closed;                 // go away with the next frame
        Films focused;                // which gets the keys, for each player; null for none
        std::unordered_map<const ScriptObject*, std::shared_ptr<InterfaceFilm>> by_player;
        std::unordered_map<const ScriptObject*, std::set<ScriptName>> captured, ignored; // keys: that a player gets without the focus, or leaves to others with it
        std::unordered_map<const ScriptObject*, std::shared_ptr<const Flash::Movie>> movies;
        std::optional<std::array<float, 2>> screen; // its size; 1280 x 720 until there is one
        std::mt19937 random{ std::random_device()() };
        std::function<double()> clock;              // seconds on the wall; without it, the computer's

        std::shared_ptr<InterfaceFilm> Of(const ScriptObject* player) const;
    };
    InterfaceFilms& FilmsOf(EngineState& state); // 829826C0: made when they are first asked for
    Flash::Playback& PlaybackOf(ScriptMachine& m, EngineState& state, const std::shared_ptr<InterfaceFilm>& film);

    bool StartMovie(ScriptMachine& m, EngineState& state, ScriptObject& player, bool paused);  // 8298FB28, 829A62F0 and 82A38170, by the player's class; whether it runs
    void CloseMovie(ScriptMachine& m, EngineState& state, ScriptObject& player, bool unload);  // 82990068
    void FocusFilms(ScriptMachine& m, EngineState& state);                                    // 829887D8: finds out anew who gets the keys
    void TickFilms(ScriptMachine& m, EngineState& state);                                     // 82985C68
    void PauseFilm(EngineState& state, ScriptObject& player, bool paused);                    // function 292
    void SetFilmPriority(ScriptMachine& m, EngineState& state, ScriptObject& player, uint8_t priority);  // function 316
    void ShowFilm(ScriptMachine& m, EngineState& state, ScriptObject& player, bool shown);    // 829A6760
    bool FilmShows(const EngineState& state, const ScriptObject& player);                     // 829A6580 and 829A66F0: it is open and can be seen
    ScriptObject* FocusedPlayer(const EngineState& state, int32_t player);                    // 82988F88

    // Between the values of a film and variables of the scripts. 82696EF8, 8297D7F0
    void ToScript(ScriptMachine& m, InterfaceFilm& film, const ObjectVariable& to, std::byte* value, const Flash::Value& from);
    Flash::Value FromScript(ScriptMachine& m, InterfaceFilm& film, const ObjectVariable& from, const std::byte* value);

    // GFxAction_OpenMovie and _CloseMovie, by the original's functions
    bool ActivateFilmStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    void RegisterInterfaceFilms(ScriptMachine& machine, EngineState& state);
}
