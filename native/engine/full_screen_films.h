#pragma once
// The films over the whole screen: what plays while something is loaded. The original's manager of them is at -31877:-20876.

#include "drawing.h"
#include "fields.h"
#include "loading_hints.h"
#include "playback.h"
#include "video_words.h"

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
    // A film that comes from a file of its own, with pictures and sound. Who shows the films also decodes them.
    class FilmVideo
    {
    public:
        struct Picture
        {
            uint32_t width = 0, height = 0; // the planes of color have half as many each way, rounded up
            std::array<const uint8_t*, 3> planes{}; // brightness, blue, red
            std::array<uint32_t, 3> strides{};
            uint64_t number = 0; // from 1, of all pictures of the film
            double seconds = 0;  // when it is shown
        };
        virtual ~FilmVideo() = default;
        virtual void Go(float seconds) = 0;
        virtual void Halt(bool halted) = 0;         // no sound meanwhile
        virtual bool Over() const = 0;
        virtual const Picture* Now() const = 0;     // none before the first
    };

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
        // Opens the file, which is named from the folder above the one with the packages. Without it, or if it gives nothing (it says why), no video is shown.
        std::function<std::unique_ptr<FilmVideo>(const std::u16string& file, std::string& why)> open_video;
        // Whether a video is shown; `with` gets its picture, if it has one yet, the power that its colors are taken to,
        // and the words over it, for a picture of VideoWords::kWidth x kHeight, if the player wants them
        bool Video(const std::function<void(const FilmVideo::Picture& picture, float power, const std::vector<Flash::Command>& words)>& with);
        // What it shows now, with its size in `size`; nothing if none does
        std::vector<Flash::Command> Picture(std::array<float, 2>& size);

    private:
        bool Start(const std::u16string& name, bool rounds, int32_t skipped, bool may_skip); // 82A08370
        bool StartVideo(const std::u16string& resource, bool rounds, int32_t skipped);
        bool Stop(float after, bool to_the_end, bool at_once); // 82A08830
        bool Plays() const { return m_playback || m_video; }
        void Begins(bool may_skip);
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
        std::unique_ptr<FilmVideo> m_video; // instead of it
        std::u16string m_file;              // of the video
        int32_t m_rounds = 0;               // that it still makes after this one; less than 0: it is at its end
        uint64_t m_skipped = 0;             // so many pictures of it are not shown
        float m_power = 1.0f;
        bool m_subtitles = false;
        VideoWords m_video_words;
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
