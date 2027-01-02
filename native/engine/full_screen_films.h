#pragma once
// The films over the whole screen: what plays while something is loaded. The original's manager of them is at -31877:-20876.

#include "drawing.h"
#include "fields.h"
#include "loading_hints.h"
#include "playback.h"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <vector>

namespace Native
{
    // The engine asks for films during its turns. Showing one needs nothing of the game, so that it goes on while another thread is busy with a turn that takes long:
    // Go, Shows and Play may be called at any time, all else only between or in turns.
    class FullScreenFilms
    {
    public:
        struct Known // a movie that one of the films uses, and the path of its object
        {
            std::shared_ptr<const Flash::Movie> movie;
            std::u16string path;
        };

        FullScreenFilms(ScriptMachine& m, EngineState& state) : m_machine(m), m_state(state) {}
        FullScreenFilms(const FullScreenFilms&) = delete;
        FullScreenFilms& operator=(const FullScreenFilms&) = delete;

        void Prepare(std::function<void(const std::string&)> said); // finds the films that the settings name, and lets the engine ask for them
        void Tick(float seconds);                                   // 82A09480: with every turn of the game
        const std::vector<Known>& Movies() const { return m_movies; }

        bool Shows() const;     // one covers the whole screen
        void Go(float seconds); // it goes on
        // What it shows now, with its size in `size`; nothing if none does
        std::vector<Flash::Command> Picture(std::array<float, 2>& size);

    private:
        bool Start(const std::u16string& name, bool may_skip); // 82A08370
        bool Stop(float after, bool at_once);                  // 82A08830
        bool Ends(ScriptName key, bool pressed);               // 82A0ACC0
        void LookUpWords();
        std::shared_ptr<const Flash::Movie> Keep(ScriptObject* info);

        ScriptMachine& m_machine;
        EngineState& m_state;
        std::function<void(const std::string&)> m_said;
        std::map<std::u16string, std::vector<std::u16string>> m_resources; // by the names of the films, in small letters
        std::map<std::u16string, std::shared_ptr<const Flash::Movie>> m_films; // by resource
        std::map<std::u16string, std::shared_ptr<const Flash::Movie>> m_others; // by the names that films have for the files of others
        std::vector<Known> m_movies;
        std::vector<ScriptName> m_keys; // that end a film which may be ended

        mutable std::mutex m_busy; // what follows
        std::unique_ptr<Flash::Playback> m_playback;
        Flash::Drawer m_drawer;
        Flash::Box m_size;
        bool m_ended = false;    // it is gone with the next turn, until when it still counts
        bool m_may_skip = false;
        bool m_until_ready = false; // it only waits for the game to begin
        float m_ends_in = 0.0f;
        int32_t m_halts = 0;
        LoadingHints m_hints;
        std::u16string m_word;
        std::mt19937 m_random{ std::random_device()() }; // of its own, as how often a film asks depends on the computer
    };
}
