#include "weather_steps.h"

#include "ai_orders.h"
#include "lightning.h"
#include "rain.h"
#include "sequences.h"
#include "text.h"
#include "weather.h"

#include <algorithm>
#include <string>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        // The components of the lamps that a step is about, which get that strength; the last camera that it is about
        struct Subjects
        {
            std::vector<ScriptObject*> lights;
            ScriptObject* camera = nullptr;
        };
        Subjects SubjectsOf(ScriptMachine& m, ScriptObject& op, float strength, bool with_camera)
        {
            Subjects found;
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            for (int32_t i = 0; i < targets.count; i++)
                if (ScriptObject* const camera = with_camera ? As(m, At(targets, i), u"Engine.CameraActor") : nullptr)
                    found.camera = camera;
                else if (ScriptObject* const lamp = As(m, At(targets, i), u"Engine.Light"))
                {
                    const ScriptArray& parts = Field<ScriptArray>(m, *lamp, u"Components");
                    for (int32_t k = 0; k < parts.count; k++)
                        if (ScriptObject* const light = As(m, At(parts, k), u"Engine.LightComponent"))
                        {
                            Field<float>(m, *light, u"Brightness") = strength;
                            found.lights.push_back(light);
                        }
                }
            return found;
        }

        // A structure that is not a part of any object. Only for those without lists or texts.
        class Loose
        {
        public:
            Loose(ScriptMachine& m, ScriptObject& like, const char16_t* field) : m_like(Inside(m, like, field)), m_data(m_like.Type().size), m_members(m, m_like.Type(), m_data.data()) {}
            const Members* operator->() const { return &m_members; }
            const Members& operator*() const { return m_members; }
            void Times(float in, float stays, float out) const
            {
                const Members times = m_members.Inside(u"Blends");
                times.Get<float>(u"BlendInDuration") = in, times.Get<float>(u"Duration") = stays, times.Get<float>(u"BlendOutDuration") = out;
            }

        private:
            Members m_like;
            std::vector<std::byte> m_data;
            Members m_members;
        };
        ScriptObject& Usual(ScriptMachine& m, const char16_t* kind)
        {
            const DefinitionId id = m.Program().Find(kind);
            return *m.DefaultObject(m.World().Refer(id.package, id.object));
        }
        Loose NoRain(ScriptMachine& m) { return Loose(m, Usual(m, u"SHGame.SHSceneRainActor"), u"DesiredState"); }
        Loose NoWind(ScriptMachine& m) { return Loose(m, Usual(m, u"SHGame.SHFxSceneWind"), u"DesiredState"); }

        void SwitchLightning(ScriptMachine& m, EngineState& state, ScriptObject& op, bool on) // function 440, 82BFE478
        {
            if (!on)
                return StopLightning(m, state, EffectsOfGame(m, state));
            const Members settings = Inside(m, op, u"SceneRainLightningSettings");
            const Subjects subjects = SubjectsOf(m, op, settings.Get<float>(u"LightsIntensity"), false);
            StartLightning(m, state, EffectsOfGame(m, state), Field<ScriptArray>(m, op, u"SceneRainLightningTextures"), Field<ScriptObject*>(m, op, u"SceneRainLightningSound"), settings.Get<float>(u"LightningDelayDuration"), subjects.lights);
        }

        void SwitchRain(ScriptMachine& m, EngineState& state, ScriptObject& op, bool on) // function 440, 82BFE5E8
        {
            ScriptObject& effects = EffectsOfGame(m, state);
            if (!on)
            {
                StopRain(m, state, effects);
                StopWind(m, state, effects);
                return StopLightning(m, state, effects);
            }
            const Members settings = Inside(m, op, u"SceneRainLightningSettings");
            const Subjects subjects = SubjectsOf(m, op, settings.Get<float>(u"LightsIntensity"), true);
            Field<ScriptObject*>(m, op, u"LinkedCamera") = subjects.camera;
            // The times to begin and to end are the wrong way round, as the original has them. It leaves the strength of the rain and of
            // the wind, and what belongs to wet people, as they were on its stack; here they are 0.
            const float in = Field<float>(m, op, u"SceneRainBlendOutTime"), out = Field<float>(m, op, u"SceneRainBlendInTime");
            const Loose rain = NoRain(m), wind = NoWind(m);
            rain.Times(in, 9999.0f, out);
            for (const char16_t* one : { u"Opacity", u"Intensity", u"OcclusionIntensity", u"UShift", u"VShift", u"AnimationSpeed" })
                rain->Get<float>(one) = 1.0f;
            rain->Get<int32_t>(u"MaxSplashCount") = 200;
            StartRain(m, state, effects, Field<ScriptArray>(m, op, u"SceneRainPlanes"), *rain, subjects.camera);
            wind.Times(in, 9999.0f, out);
            StartWind(m, state, effects, *wind);
            if (settings.Get<bool>(u"bEnabled"))
                StartLightning(m, state, effects, Field<ScriptArray>(m, op, u"SceneRainLightningTextures"), nullptr, settings.Get<float>(u"LightningDelayDuration"), subjects.lights);
        }

        // ---- The levels of weather ----

        enum Passing : uint8_t { kEnding = 0, kBeginning = 1, kStaying = 2 }; // WeatherState

        Members LevelsNow(ScriptMachine& m, ScriptObject& op) { return Inside(m, op, u"CurrentWLInfo"); }

        int32_t LinkNamed(ScriptMachine& m, ScriptObject& op, const std::u16string& name) // -1: none
        {
            const ScriptArray& links = Links(m, op, u"VariableLinks");
            for (int32_t i = 0; i < links.count; i++)
                if (Folded(InList(m, op, u"VariableLinks", links, i).Get<std::u16string>(u"LinkDesc")) == Folded(name))
                    return i;
            return -1;
        }
        int32_t LinkOfLevel(ScriptMachine& m, ScriptObject& op, int32_t level) // 82C11000
        {
            const std::string number = std::to_string(level + 1);
            return LinkNamed(m, op, u"WS Level " + std::u16string(number.begin(), number.end()));
        }
        ScriptObject& FirstOf(ScriptMachine& m, ScriptObject& op, int32_t link, const char16_t* kind) // the first variable of a link
        {
            const ScriptArray& links = Links(m, op, u"VariableLinks");
            if (link < 0 || link >= links.count)
                throw ScriptError("weather without its link");
            const ScriptArray& all = InList(m, op, u"VariableLinks", links, link).Get<ScriptArray>(u"LinkedVariables");
            ScriptObject* const first = all.count > 0 ? As(m, At(all, 0), kind) : nullptr;
            return first ? *first : throw ScriptError("weather without a description");
        }
        ScriptObject& LevelOf(ScriptMachine& m, ScriptObject& op) { return FirstOf(m, op, LevelsNow(m, op).Get<int32_t>(u"LevelVariableLinkIndex"), u"SHGame.SeqVar_WeatherSystemLevelInfo"); }
        bool HasLevel(ScriptMachine& m, ScriptObject& op) { return Links(m, op, u"VariableLinks").count > 0 && LevelsNow(m, op).Get<int32_t>(u"LevelVariableLinkIndex") != -1; }

        void Begin(ScriptMachine& m, EngineState& state, ScriptObject& op) // function 444, 82C10A68
        {
            const int32_t levels = Field<int32_t>(m, op, u"WeatherLevelsNum");
            if (levels <= 0)
                return;
            const Members now = LevelsNow(m, op);
            uint8_t& passing = Field<uint8_t>(m, op, u"WeatherState");
            bool& paused = Field<bool>(m, op, u"bPaused");
            float& passed = Field<float>(m, op, u"CurrentLevelStartTimeToRealTimeDiff");
            int32_t& link = now.Get<int32_t>(u"LevelVariableLinkIndex");
            int32_t& next = now.Get<int32_t>(u"NextLevelVariableLinkIndex");
            if (HasImpulse(m, op, 0))
            {
                passing = kBeginning;
                now.Get<int32_t>(u"LevelNum") = -1;
                now.Get<float>(u"StartTime") = Now(m, state);
                link = next = LinkOfLevel(m, op, 0);
                Field<bool>(m, op, u"bLatentExecution") = true;
            }
            else if (HasImpulse(m, op, 1))
            {
                now.Get<int32_t>(u"LevelNum") = levels - 1;
                passing = kEnding;
            }
            else if (HasImpulse(m, op, 4))
            {
                const int32_t which = LinkNamed(m, op, u"Level To Set");
                if (which == -1)
                    return;
                const int32_t level = Field<int32_t>(m, FirstOf(m, op, which, u"Engine.SeqVar_Int"), u"IntValue");
                if (level > levels || level <= 0)
                    return;
                passing = kBeginning;
                now.Get<int32_t>(u"LevelNum") = level - 2;
                now.Get<float>(u"StartTime") = Now(m, state);
                link = LinkOfLevel(m, op, level - 1);
                next = link + 1;
            }
            else if (HasImpulse(m, op, 5))
            {
                if (ScriptObject* const lightning = m.Use(Field<ScriptObject*>(m, EffectsOfGame(m, state), u"SceneRainLightning")))
                    ForceLightning(m, *lightning);
            }
            else if (HasImpulse(m, op, 2))
            {
                if (!paused)
                    paused = true, passed = Now(m, state) - now.Get<float>(u"StartTime");
            }
            else if (HasImpulse(m, op, 3) && paused)
                paused = false, now.Get<float>(u"StartTime") = Now(m, state) - passed;
        }

        void GoOn(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82C10ED8
        {
            const int32_t levels = Field<int32_t>(m, op, u"WeatherLevelsNum");
            if (levels <= 0 || !HasLevel(m, op))
                return;
            const Members now = LevelsNow(m, op);
            ScriptObject& level = LevelOf(m, op);
            uint8_t& passing = Field<uint8_t>(m, op, u"WeatherState");
            float& start = now.Get<float>(u"StartTime");
            if (const float until = Field<float>(m, level, u"SceneRainTime") + Field<float>(m, level, u"SceneRainBlendInTime") + start; until < Now(m, state) && passing == kStaying)
                passing = kEnding;
            if (passing != kBeginning)
                return;
            int32_t& number = now.Get<int32_t>(u"LevelNum");
            number++;
            start = Now(m, state);
            int32_t& link = now.Get<int32_t>(u"LevelVariableLinkIndex");
            link = LinkOfLevel(m, op, number);
            now.Get<int32_t>(u"NextLevelVariableLinkIndex") = number + 1 < levels ? LinkOfLevel(m, op, number + 1) : link;
            FireIf(m, op, number);
        }

        void MakeWeather(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82C11240
        {
            if (!HasLevel(m, op))
                return;
            ScriptObject& level = LevelOf(m, op);
            ScriptObject& effects = EffectsOfGame(m, state);
            const auto number = [&](const char16_t* name) { return Field<float>(m, level, name); };
            const float in = number(u"SceneRainBlendInTime"), stays = number(u"SceneRainTime"), out = number(u"SceneRainBlendOutTime");
            const Loose rain = NoRain(m), wind = NoWind(m);
            rain.Times(in, stays, out);
            for (const char16_t* one : { u"RainStrength", u"Opacity", u"Intensity", u"OcclusionIntensity", u"UShift", u"VShift", u"AnimationSpeed", u"CharactersMaximumWetState" })
                rain->Get<float>(one) = number(one);
            rain->Get<int32_t>(u"MaxSplashCount") = Field<int32_t>(m, level, u"MaxSplashCount");
            rain->Get<bool>(u"bUseWaterEffect") = Field<bool>(m, op, u"bEnablePlayerWaterEffects");
            const Members settings = Inside(m, level, u"SceneRainLightningSettings");
            const Subjects subjects = SubjectsOf(m, op, settings.Get<float>(u"LightsIntensity"), true);
            StartRain(m, state, effects, Field<ScriptArray>(m, op, u"SceneRainPlanes"), *rain, subjects.camera);
            if (settings.Get<bool>(u"bEnabled"))
                StartLightning(m, state, effects, Field<ScriptArray>(m, level, u"SceneRainLightningTextures"), Field<ScriptObject*>(m, op, u"LightningSound"), settings.Get<float>(u"LightningDelayDuration"), subjects.lights);
            else
                StopLightning(m, state, effects);
            if (const float delay = number(u"LethalLightningDelay"); delay > 0.0f)
                StartLethalLightning(m, effects, { .range = 200.0f, .lasts = 1.0f, .damage = 0.0f, .delay = delay, .always_seen = false });
            else
                StopLethalLightning(m, state, effects);
            wind.Times(number(u"WindBlendInTimeRatio") * in, stays, out);
            wind->Get<float>(u"WindStrength") = number(u"WindStrength");
            StartWind(m, state, effects, *wind);
            RememberForAll(m, state, u"AI_WeatherLevel", float(Field<int32_t>(m, level, u"AILevel")));
        }
    }

    ScriptObject& EffectsOfGame(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const game = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"SHGame.SHGameInfo");
        ScriptObject* const effects = game ? m.Use(Field<ScriptObject*>(m, *game, u"SHSpecialEffects")) : nullptr;
        return effects ? *effects : throw ScriptError("a game without its effects of a picture");
    }

    void SwitchRainOrLightning(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        CallTargets(m, state, op);
        const auto change = Is(m, op, u"SHGame.SeqAct_ToggleSceneRain") ? SwitchRain : SwitchLightning;
        if (HasImpulse(m, op, 0))
            change(m, state, op, true);
        else if (HasImpulse(m, op, 1))
            change(m, state, op, false);
        else if (HasImpulse(m, op, 2))
            if (ScriptObject* const lightning = m.Use(Field<ScriptObject*>(m, EffectsOfGame(m, state), u"SceneRainLightning")))
                ForceLightning(m, *lightning);
    }

    void SwitchWeatherLevels(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        CallTargets(m, state, op);
        Begin(m, state, op);
    }

    bool PassWeatherLevels(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        Begin(m, state, op);
        if (Field<bool>(m, op, u"bPaused"))
            return false;
        uint8_t& passing = Field<uint8_t>(m, op, u"WeatherState");
        if (passing == kStaying)
        {
            if (float& last = Field<float>(m, op, u"LastUpdateTime"); last + 1.0f < Now(m, state)) // once in a second is enough
            {
                GoOn(m, state, op);
                last = Now(m, state);
            }
        }
        else if (passing == kBeginning)
        {
            GoOn(m, state, op);
            passing++;
            MakeWeather(m, state, op);
        }
        else if (passing == kEnding)
        {
            if (LevelsNow(m, op).Get<int32_t>(u"LevelNum") + 1 < Field<int32_t>(m, op, u"WeatherLevelsNum"))
            {
                GoOn(m, state, op); // nothing changes, as the state is not the one of a beginning yet
                passing++;
                return false;
            }
            ScriptObject& effects = EffectsOfGame(m, state);
            StopRain(m, state, effects);
            StopLightning(m, state, effects);
            StopWind(m, state, effects);
            StopLethalLightning(m, state, effects);
            RememberForAll(m, state, u"AI_WeatherLevel", 0.0f);
            return true;
        }
        return false;
    }
}
