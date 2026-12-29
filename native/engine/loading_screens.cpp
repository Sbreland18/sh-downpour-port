#include "loading_screens.h"

#include "engine.h"
#include "saving.h"
#include "sequences.h"
#include "sound_modes.h"

namespace Native
{
    using namespace Steps;

    void ShowLoadingScreen(ScriptMachine& m, EngineState& state)
    {
        const auto show = [&](const std::u16string& film) { // 82A074C0, 82AE5610: whether one plays; the game itself is quiet then
            const bool plays = state.loading_films.show && state.loading_films.show(film);
            if (plays && state.audio)
                SetSoundMode(m, state, m.NameFrom(u"Loading_screen"));
            return plays;
        };
        const Members address = Inside(m, *state.engine, u"LastURL");
        const std::u16string& map = address.Get<std::u16string>(u"Map");
        if (const auto chapter = OptionOf(address, u"chapter="); chapter && !chapter->empty() && show(map + u"." + *chapter))
            return;
        if (show(map))
            return;
        // 82579D78
        const SettingsFiles* const settings = m.World().Settings();
        const SettingsSection* const about = settings ? settings->Find(SettingsFiles::FileFor(u"Engine"), u"FullScreenMovie") : nullptr;
        if (!about)
            return;
        if (const auto films = about->List(u"LoadMapMovies"); !films.empty())
            show(*films[m.random.Next() % films.size()]);
    }

    bool ActivateLoadingScreenStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        if (function != 0x82A0AD58)
            return false;
        if (HasImpulse(m, op, 0))
        {
            if (As(m, state.engine, u"OurEngine.OurEngine"))
                ShowLoadingScreen(m, state);
        }
        else if (HasImpulse(m, op, 1))
        {
            // 82AE5538: the game's own sounds come back while the film still plays
            const bool plays = state.loading_films.stop && state.loading_films.stop(Field<float>(m, op, u"DelayInSeconds"), Field<bool>(m, op, u"bWaitForMovie"), Field<bool>(m, op, u"bForceStop"));
            if (plays && state.audio)
                SetSoundMode(m, state, m.NameFrom(u"Default")), RestartMixing(m, state);
        }
        CallTargets(m, state, op);
        return true;
    }
}
