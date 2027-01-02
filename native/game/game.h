#pragma once
// The whole game: its packages, its scripts, and the engine with its world. Whoever owns it gives it its turns.

#include "content.h"
#include "fields.h"
#include "full_screen_films.h"
#include "heard_sounds.h"
#include "map_address.h"
#include "settings_files.h"
#include "window_keys.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace Native
{
    class Game
    {
    public:
        // `said` hears what goes on. Without `voices` the game has no sounds
        Game(const std::filesystem::path& content, std::function<void(const std::string&)> said, Voices* voices = nullptr);

        static constexpr float kShape = 16.0f / 9; // of the original's picture, its width for its height
        void SetShape(float shape); // of what is seen: the interface lies on a screen of that shape, which is never smaller than the original's. Before Start
        void Start(); // the packages that it always needs, and the engine
        bool GoToMap(const std::u16string& address, std::u16string& error); // an empty one: the first
        void Turn(float seconds);
        std::map<std::u16string, std::vector<std::byte>> saved_games; // by name; who owns the game keeps them for the next time
        std::map<int32_t, uint64_t> earned; // achievements by the platform's number, and when, in 100 ns since 1601; kept likewise
        static constexpr const char16_t* kSettings = u"player's settings"; // among them, what the player chose; no saved game has such a name
        std::array<Gamepad, Gamepads::kCount> pads{}; // what the players hold during the next turn
        std::array<float, 2> turned{};                // degrees to the right and up that the first one turns the view then, by something that isn't a stick
        const auto& Shakes() const { return m_gamepads.Shakes(); } // what the motors of the gamepads are to do

        ScriptMachine& Machine() { return m_machine; }
        EngineState& State() { return m_state; }
        FullScreenFilms& Films() { return m_films; } // while something is loaded; whoever owns the game lets them go on

    private:
        struct Wanted
        {
            std::u16string package;
            std::function<void(ScriptObject*)> then;
        };
        std::optional<uint32_t> Add(const std::u16string& name); // which one of the program's packages it is
        bool LoadPackage(const std::u16string& name); // whether it is in memory then
        void StoreSettings(ScriptObject& settings);
        void LoadSettings(ScriptObject& settings);
        bool LoadNext();                              // the next one that something waits for
        void Read(const std::vector<uint32_t>& packages); // all objects that they have

        GameContent m_content;
        std::function<void(const std::string&)> m_said;
        SettingsFiles m_settings;
        ScriptProgram m_program;
        ObjectWorld m_world;
        ScriptMachine m_machine;
        EngineState m_state;
        FullScreenFilms m_films;
        Gamepads m_gamepads;
        std::optional<SoundPlayer> m_sounds;
        double m_now = 0.0;
        float m_seconds = 0.0f; // that this turn is long
        std::deque<Wanted> m_wanted;
        std::optional<std::u16string> m_wanted_save; // the saved game that is asked for
        std::map<std::u16string, uint32_t> m_packages; // those that were read, by their names in small letters
        uint32_t m_always = 0;                         // that many of them stay
        std::unordered_set<const ScriptObject*> m_from_start;
    };
}
