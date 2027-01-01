#include "death_screen.h"

#include "dialogs.h"
#include "interface_films.h"
#include "level_steps.h"
#include "loading_game.h"
#include "loading_screens.h"
#include "player_settings.h"
#include "saving.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sounds.h"
#include "text.h"

#include "../flash/playback.h"

#include <algorithm>
#include <string>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr float kStopped = -1.0f;

        ScriptObject* Game(ScriptMachine& m, EngineState& state) // 8276BEF8
        {
            ScriptObject* const world = WorldInfo(state);
            return world ? As(m, Field<ScriptObject*>(m, *m.Use(world), u"Game"), u"Engine.GameInfo") : nullptr;
        }

        // 82AED050: how fast time goes in the game
        void SetSpeed(ScriptMachine& m, EngineState& state, float speed)
        {
            ScriptObject* const game = Game(m, state);
            if (!game || Field<float>(m, *game, u"GameSpeed") == speed)
                return;
            Field<float>(m, *game, u"GameSpeed") = speed, Field<float>(m, *WorldInfo(state), u"TimeDilation") = speed;
            SetTimer(m, *game, speed, true, m.NameFrom(u"Timer"));
        }

        // From one value to a smaller one in some seconds
        float On(float from, float to, float passed, float all)
        {
            if (!(passed < all))
                return to;
            const float now = MulAdd(to - from, passed / all, from);
            return now < to ? to : now < 1.0f ? now : 1.0f;
        }

        ScriptObject* Part(ScriptMachine& m, EngineState& state, ScriptObject& screen, const char16_t* way) // function 336 of a film
        {
            const auto film = FilmsOf(state).Of(&screen);
            const auto found = film ? PlaybackOf(m, state, film).FindVariable(way) : std::nullopt;
            return found ? ThingInFilm(m, *film, *found) : nullptr;
        }

        void Darken(ScriptMachine& m, EngineState& state, ScriptObject& screen, float light) // 82AECF60: 1 for no darkness at all
        {
            ScriptObject*& black = Field<ScriptObject*>(m, screen, u"BlackObject");
            if (!black && !(black = Part(m, state, screen, u"_root.black")))
                return;
            Flash::Playback& play = PlaybackOf(m, state, FilmsOf(state).Of(&screen));
            play.SetVariable(u"_root.black._alpha", double((1.0f - light) * 100.0f)), play.SetVariable(u"_root.black._visible", light < 1.0f);
            Field<float>(m, screen, u"CurrentFade") = light;
        }

        void LoadAgain(ScriptMachine& m, EngineState& state) // 82AED110: the game that was saved or loaded last, or the newest of this way through it
        {
            if (const std::u16string last = PlayerText(m, state, int32_t(Setting::LastSaved)); !last.empty() && LoadOwnSave(m, state, last))
                return;
            if (ScriptObject* const newest = NewestSave(m, state, state.saved.branch); newest && LoadOwnSave(m, state, Field<std::u16string>(m, *newest, u"save_path_short")))
                return;
            if (FirstPlayer(m, state))
                throw NotWritten("a level that begins again without a saved game"); // the player's command "RestartLevel"
        }

        void GoOn(ScriptMachine& m, EngineState& state) // 82AECE50: without having asked
        {
            ShowLoadingScreen(m, state);
            LoadAgain(m, state);
            SetSpeed(m, state, 1.0f);
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            ScriptObject* const first = players.count > 0 ? m.Use(At(players, 0)) : nullptr;
            if (ScriptObject* const controller = first ? m.Use(Field<ScriptObject*>(m, *first, u"Actor")) : nullptr)
                m.Tell(*controller, u"ConditionalPause", true);
        }
    }

    void ShowDeathScreen(ScriptMachine& m, EngineState& state, ScriptObject* killer)
    {
        if (ScriptObject* const world = WorldInfo(state); world && As(m, Field<ScriptObject*>(m, *m.Use(world), u"Game"), u"SHGame.SHGameInfo"))
        {
            std::u16string news;
            if (killer)
            {
                const std::u16string path = m.Program().Path(m.Use(killer)->type->id), name = path.substr(path.find_last_of(u'.') + 1);
                const std::u16string before = PlayerText(m, state, int32_t(Setting::Deaths));
                int32_t times = 1;
                if (const size_t at = before.rfind(u'#'); at != std::u16string::npos)
                    times = ParseInt(before.substr(at + 1)) + (Folded(before.substr(0, at)) == Folded(name));
                const std::string number = std::to_string(times);
                news = name + u"#" + std::u16string(number.begin(), number.end());
            }
            if (ScriptObject* const settings = SettingsOfPlayer(m, state)) // 82C0CED0
                ChangeSetting(m, state, *settings, int32_t(Setting::Deaths), news);
            StoreSettings(m, state);
        }
        const DefinitionId kind = m.Program().Find(u"SHGame.SHDeathScreen");
        AskPlayer(m, state, { m.World().Refer(kind.package, kind.object), {}, {}, {}, {} });
    }

    void BeginDeathScreen(ScriptMachine& m, EngineState& state, ScriptObject& screen)
    {
        constexpr float kSlowest = 0.01f;
        Field<ScriptObject*>(m, screen, u"RootObject") = Field<ScriptObject*>(m, screen, u"BlackObject") = nullptr;
        Field<float>(m, screen, u"StartTime") = float(RealTime(state));
        float &slow = Field<float>(m, screen, u"SlomoTarget"), &dark = Field<float>(m, screen, u"FadeOutTarget");
        slow = std::clamp(slow, kSlowest, 1.0f), dark = std::clamp(dark, 0.0f, 1.0f);
        Field<float>(m, screen, u"CurrentFade") = 1.0f;
        if (ScriptObject* const game = Field<bool>(m, screen, u"bPlaySounds") ? Game(m, state) : nullptr)
            for (const char16_t* const cue : { u"PlayerDeath", u"GhostVoices" })
                PlayFor(m, state, *game, Field<ScriptObject*>(m, screen, cue), {}, false, false);
    }

    void TickDeathScreen(ScriptMachine& m, EngineState& state, ScriptObject& screen)
    {
        const float began = Field<float>(m, screen, u"StartTime");
        if (!(began > 0.0f))
            return;
        const float since = float(RealTime(state) - double(began)), passed = -since >= 0.0f ? 0.0f : since;
        const float target = Field<float>(m, screen, u"SlomoTarget");
        ScriptObject* const game = Game(m, state);
        SetSpeed(m, state, !(passed < Field<float>(m, screen, u"SlomoBlendTime")) ? target : !game ? 1.0f : On(Field<float>(m, *game, u"GameSpeed"), target, passed, Field<float>(m, screen, u"SlomoBlendTime")));
        Darken(m, state, screen, On(1.0f, Field<float>(m, screen, u"FadeOutTarget"), passed, Field<float>(m, screen, u"FadeOutBlendTime")));
        if (!(passed < Field<float>(m, screen, u"PromptDelay")) && !Field<ScriptObject*>(m, screen, u"RootObject"))
            if (ScriptObject* const root = Field<ScriptObject*>(m, screen, u"RootObject") = Part(m, state, screen, u"_root"))
                if (Flash::Playback& play = PlaybackOf(m, state, FilmsOf(state).Of(&screen)); root)
                    play.Go(&play.Root(), u"show", true); // 82992E00
        if (const float longest = Field<float>(m, screen, u"MaxDelay"); longest > 0.0f && !(passed < longest))
        {
            GoOn(m, state);
            Field<float>(m, screen, u"StartTime") = kStopped;
        }
    }
}
