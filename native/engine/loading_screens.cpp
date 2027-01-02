#include "loading_screens.h"

#include "engine.h"
#include "saving.h"
#include "sequences.h"
#include "sound_modes.h"

namespace Native
{
    using namespace Steps;

    void EndLoadingScreen(ScriptMachine& m, EngineState& state) // as 825C2EB8 and 82A62190 end
    {
        const SettingsFiles* const settings = m.World().Settings();
        const SettingsSection* const about = settings ? settings->Find(SettingsFiles::FileFor(u"Engine"), u"FullScreenMovie") : nullptr;
        if (state.loading_films.break_off && about && SettingsFiles::IsOn(about->Find(u"bShouldStopMovieAtEndOfLoadMap")))
            state.loading_films.break_off();
    }

    void EndFilm(ScriptMachine& m, EngineState& state, float after, bool to_the_end, bool at_once)
    {
        const bool plays = state.loading_films.stop && state.loading_films.stop(after, to_the_end, at_once);
        if (plays && state.audio)
            SetSoundMode(m, state, m.NameFrom(u"Default")), RestartMixing(m, state);
    }

    namespace
    {
        bool Quieten(ScriptMachine& m, EngineState& state, bool plays) // 82AE5610: the game itself is quiet while a film plays
        {
            if (plays && state.audio)
                SetSoundMode(m, state, m.NameFrom(u"Loading_screen"));
            return plays;
        }
    }

    bool ShowLoadingScreen(ScriptMachine& m, EngineState& state)
    {
        const Members address = Inside(m, *state.engine, u"LastURL");
        return ShowLoadingScreen(m, state, address.Get<std::u16string>(u"Map"), OptionOf(address, u"chapter=").value_or(std::u16string()));
    }

    bool ShowLoadingScreen(ScriptMachine& m, EngineState& state, const std::u16string& map, const std::u16string& chapter)
    {
        const auto show = [&](const std::u16string& film) { return Quieten(m, state, state.loading_films.show && state.loading_films.show(film)); }; // 82A074C0
        if (!chapter.empty() && show(map + u"." + chapter))
            return true;
        if (show(map))
            return true;
        // 82579D78
        const SettingsFiles* const settings = m.World().Settings();
        const SettingsSection* const about = settings ? settings->Find(SettingsFiles::FileFor(u"Engine"), u"FullScreenMovie") : nullptr;
        if (!about)
            return false;
        if (const auto films = about->List(u"LoadMapMovies"); !films.empty())
            return show(*films[m.random.Next() % films.size()]), true;
        return false;
    }

    namespace
    {
        // 82A0AE10
        void ShowFilm(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            const auto& films = state.loading_films;
            const std::u16string film = Field<std::u16string>(m, op, u"MovieName");
            bool plays = false;
            if (films.plays) // there is a player for films
            {
                enum : uint8_t { kPlay, kPause, kGoOn, kStop }; // MovieMode
                switch (Field<uint8_t>(m, op, u"MovieMode"))
                {
                case kPlay: Quieten(m, state, films.play(film, Field<int32_t>(m, op, u"Loops") != 1, Field<int32_t>(m, op, u"SkipFrames"), Field<bool>(m, op, u"bIsSkippable"))); break;
                case kPause: films.halt(); break;
                case kGoOn: films.go_on(); break;
                case kStop:
                {
                    const bool to_the_end = Field<bool>(m, op, u"bWaitForMovie");
                    EndFilm(m, state, Field<float>(m, op, u"DelayInSeconds"), to_the_end, !to_the_end);
                    break;
                }
                default: return;
                }
                plays = Field<bool>(m, op, u"bLatentExecution") = films.plays();
            }
            FireNamed(m, op, plays ? u"Success" : u"Failed");
        }
    }

    bool UpdateFilmStep(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        if (state.loading_films.plays && state.loading_films.plays())
            return false;
        FireNamed(m, op, u"Finished");
        return true;
    }

    bool ActivateLoadingScreenStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        if (function == 0x82A0AE10)
        {
            ShowFilm(m, state, op);
            return true;
        }
        if (function != 0x82A0AD58)
            return false;
        if (HasImpulse(m, op, 0))
        {
            if (As(m, state.engine, u"OurEngine.OurEngine"))
                ShowLoadingScreen(m, state);
        }
        else if (HasImpulse(m, op, 1))
        {
            EndFilm(m, state, Field<float>(m, op, u"DelayInSeconds"), Field<bool>(m, op, u"bWaitForMovie"), Field<bool>(m, op, u"bForceStop"));
        }
        CallTargets(m, state, op);
        return true;
    }
}
