#pragma once
// The films of the interface (GFxUI.GFxMoviePlayer): opening and closing them, which lies over which, which of them gets the player's keys, and how
// they and the scripts call each other. native/flash plays them.

#include "fields.h"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <span>
#include <unordered_map>
#include <vector>

namespace Native
{
    namespace Flash { class Playback; struct Host; struct Movie; struct Value; enum class MouseEvent : uint8_t; }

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
        std::unordered_map<const ScriptObject*, std::shared_ptr<const Flash::Movie>> pictures; // textures that films show by their address, each as a film of its own
        std::shared_ptr<const Flash::Movie> letters; // the film with the letters for all others (FontLib in GFxUI.int), when its package is not among the loaded ones

        // What the keys of the game are for a film: Flash's number of the key, or a button of the mouse, where 3 and 4 are its wheel
        struct FilmKey { int32_t code = 0, button = -1; bool operator==(const FilmKey&) const = default; };
        struct Stick { std::array<ScriptName, 2> as; bool presses = false; }; // which keys an axis of a stick stands for, in its two directions
        struct Held { ScriptName axis; double again = 0; };                    // until when it does nothing more
        std::map<ScriptName, FilmKey> usual_keys, keys;                         // `keys` by the settings, for what is on the screen
        std::map<ScriptName, Stick> sticks;
        bool keys_read = false;
        float stick_edge = 0.9f, again_after = 0.2f, first_again = 1.5f, next_again = 0.5f; // UIJoystickDeadZone, AxisRepeatDelay…First, …Next
        std::array<std::vector<Held>, 4> held;
        ScriptObject* interaction = nullptr;                                    // Engine.GameViewportClient.ScaleformInteraction: hears the keys first
        std::map<int32_t, std::vector<ScriptName>> let_go;                      // keys that films no longer get until they are pressed anew, by controller
        std::array<int32_t, 2> mouse{};                                         // where it is on the screen
        std::optional<std::array<float, 2>> screen; // its size; 1280 x 720 until there is one
        std::mt19937 random{ std::random_device()() };
        std::function<void(const std::u16string& function, std::span<const Flash::Value> values)> overhear; // what the clients of screens tell films, for tests
        // Of whoever shows the game: another film in place of one's bytes, if it wants one, and what is said for words that the game doesn't have
        std::function<std::optional<std::vector<uint8_t>>(std::span<const uint8_t>)> change;
        std::function<std::optional<std::u16string>(const std::u16string& word)> own_words;
        std::function<double()> clock;              // seconds on the wall; without it, the computer's

        std::shared_ptr<InterfaceFilm> Of(const ScriptObject* player) const;
    };
    InterfaceFilms& FilmsOf(EngineState& state); // 829826C0: made when they are first asked for
    std::u16string FilmLetters(ScriptMachine& m);                                       // the film with the letters for all others, by the texts
    std::shared_ptr<const Flash::Movie> FilmFile(ScriptMachine& m, EngineState& state, ScriptObject* info); // of a GFxUI.GFxMovieInfo; null if it has none
    // Another film by the name of its file, which one of them has in it: the one next to it, or any that is called so. `whose`: its object
    std::shared_ptr<const Flash::Movie> OtherFilmFile(ScriptMachine& m, EngineState& state, const std::u16string& file, const std::shared_ptr<const Flash::Movie>& by, ScriptObject** whose = nullptr);
    Flash::Host HostOfFilms(ScriptMachine& m, EngineState& state); // what all films have: each other, letters, and random numbers
    Flash::Playback& PlaybackOf(ScriptMachine& m, EngineState& state, const std::shared_ptr<InterfaceFilm>& film);

    bool StartMovie(ScriptMachine& m, EngineState& state, ScriptObject& player, bool paused);  // 8298FB28, 829A62F0 and 82A38170, by the player's class; whether it runs
    void CloseMovie(ScriptMachine& m, EngineState& state, ScriptObject& player, bool unload);  // 82990068
    void ForgetMovie(ScriptMachine& m, EngineState& state, ScriptObject& player);             // the same for a player that nobody knows any more, whose scripts hear nothing
    void EndFilms(ScriptMachine& m, EngineState& state);                                      // 829854D0: with the world that they are shown in
    void LoseFilm(ScriptMachine& m, EngineState& state, const ScriptObject& player);           // 8298F0D0: the player ends without having closed it
    void FocusFilms(ScriptMachine& m, EngineState& state);                                    // 829887D8: finds out anew who gets the keys
    void TickFilms(ScriptMachine& m, EngineState& state);                                     // 82985C68
    void PauseFilm(EngineState& state, ScriptObject& player, bool paused);                    // function 292
    void SetFilmPriority(ScriptMachine& m, EngineState& state, ScriptObject& player, uint8_t priority);  // function 316
    void ShowFilm(ScriptMachine& m, EngineState& state, ScriptObject& player, bool shown);    // 829A6760
    double RealTime(EngineState& state);                                                      // seconds on the wall, for films
    void AdvanceFilm(ScriptMachine& m, EngineState& state, ScriptObject& player, float seconds); // 82992620
    // 82ABD000: a part of a stage of this size as one of the screen, from the upper left to the lower right corner; nothing without a screen
    std::array<std::array<float, 2>, 2> OnScreen(ScriptMachine& m, EngineState& state, const std::array<float, 4>& edges, float width, float height);
    bool FilmShows(const EngineState& state, const ScriptObject& player);                     // 829A6580 and 829A66F0: it is open and can be seen
    ScriptObject* FocusedPlayer(const EngineState& state, int32_t player);                    // 82988F88

    // ---- Keys for films: film_keys.cpp ----
    enum class KeyEvent : uint8_t { Pressed, Released, Again, Twice, Axis }; // Object.EInputEvent
    std::map<ScriptName, InterfaceFilms::Stick> SticksOfSettings(ScriptMachine& m);                                            // Engine.UIInputConfiguration.AxisEmulationDefinitions
    void ReadFilmKeys(ScriptMachine& m, EngineState& state, const std::u16string& map);                                         // 82982AB0: GFxUI.KeyMap:<map> of the settings
    bool KeyInFilms(ScriptMachine& m, EngineState& state, int32_t controller, ScriptName key, KeyEvent event);                  // 82987758; whether nobody else gets it
    bool KeyInInterface(ScriptMachine& m, EngineState& state, ScriptObject& interaction, int32_t controller, ScriptName key, KeyEvent event); // 82A37ED0: of OurGFxInteraction
    bool StickInFilms(ScriptMachine& m, EngineState& state, int32_t controller, ScriptName axis, float amount, bool gamepad);   // 82987BE0

    // A place on a film, in what its own `place` counts in, for the mouse of whoever shows the game: the left button, or just a move
    void PointInFilm(ScriptMachine& m, EngineState& state, const std::shared_ptr<InterfaceFilm>& film, Flash::MouseEvent event, float x, float y);

    // ---- What scripts and films say to each other: film_values.cpp ----
    // A GFxUI.GFxObject, or one of a class of these, for something in a film. 82990A98
    ScriptObject* ThingInFilm(ScriptMachine& m, InterfaceFilm& film, const Flash::Value& v, DefinitionId kind = {});
    // A film calls a function of the scripts. 82982378 and 82996188 from where it is found
    Flash::Value CallScript(ScriptMachine& m, InterfaceFilm& film, ScriptObject& who, const ScriptFunction& f, std::span<const Flash::Value> values);
    void RegisterFilmValues(ScriptMachine& machine, EngineState& state);
    // Between the values of a film and variables of the scripts. 82696EF8, 8297D7F0
    void ToScript(ScriptMachine& m, InterfaceFilm& film, const ObjectVariable& to, std::byte* value, const Flash::Value& from);
    Flash::Value FromScript(ScriptMachine& m, InterfaceFilm& film, const ObjectVariable& from, const std::byte* value);

    // GFxAction_OpenMovie and _CloseMovie, by the original's functions
    bool ActivateFilmStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    bool ActivateFilmInLevel(ScriptMachine& m, EngineState& state, ScriptObject& op); // film_steps.cpp: OpenGFxMovieWithLod
    bool UpdateFilmInLevel(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds); // whether it is over
    void DeactivateFilmInLevel(ScriptMachine& m, EngineState& state, ScriptObject& op);
    void RegisterInterfaceFilms(ScriptMachine& machine, EngineState& state);
}
