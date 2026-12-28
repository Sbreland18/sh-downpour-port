// The title's own effects of a whole picture.

#include "weather.h"

#include "screen_pictures.h"
#include "sequences.h"

#include <array>
#include <cmath>

namespace Native
{
    namespace
    {
        using Four = std::array<float, 4>;

        bool Is(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }

        // One of the numbers that all materials get: 0 where the camera looks, and how far things have dissolved; 2 the wind
        Four& ForMaterials(ScriptMachine& m, ScriptObject& effects, int32_t which)
        {
            const ScriptArray& all = Field<ScriptArray>(m, effects, u"GlobalParameterValues");
            if (which >= all.count)
                throw ScriptError("the numbers for all materials are not there");
            return InList(m, effects, u"GlobalParameterValues", all, which).Get<Four>(u"Data");
        }

        // 82C4B600: the camera of the first player
        ScriptObject* CameraOf(ScriptMachine& m, EngineState& state)
        {
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            ScriptObject* player = players.count > 0 ? m.Use(*reinterpret_cast<ScriptObject**>(players.data)) : nullptr;
            if (!player)
                throw ScriptError("the effects of a picture without a player");
            ScriptObject* controller = Field<ScriptObject*>(m, *player, u"Actor");
            ScriptObject* camera = controller ? Field<ScriptObject*>(m, *controller, u"PlayerCamera") : nullptr;
            return camera && Is(m, *camera, u"SHGame.SHPlayerCamera") ? camera : nullptr;
        }

        // 82C45150: from one strength to another
        void TickWind(ScriptMachine& m, EngineState& state, ScriptObject& effects, ScriptObject& wind)
        {
            float &lasts = Field<float>(m, wind, u"TransitionBlendDuration"), &start = Field<float>(m, wind, u"CurrentTransitionStartTime");
            if (!(lasts > 0.0f))
                return;
            const float now = Field<float>(m, *Steps::WorldInfo(state), u"TimeSeconds");
            const Members current = Inside(m, wind, u"CurrentState"), desired = Inside(m, wind, u"DesiredState");
            float strength = 0.0f;
            if (now != 0.0f) // 82A0EB20
            {
                const auto whole = float(double(lasts + 1.0f) + 1e-8);
                const float passed = now - start, part = (passed - whole >= 0.0f ? whole : passed) / whole;
                strength = float(std::fma(1.0 - double(part), double(current.Get<float>(u"WindStrength")), double(desired.Get<float>(u"WindStrength") * part)));
            }
            ForMaterials(m, effects, 2) = { 0.0f, 0.0f, 0.0f, strength };
            if (now > start + lasts + 1.0f)
            {
                current.Get<Vector>(u"Blends") = desired.Get<Vector>(u"Blends"), current.Get<float>(u"WindStrength") = desired.Get<float>(u"WindStrength");
                start = lasts = 0.0f;
            }
        }

        // 82C46F88: what is seen below the water
        void TickWater(ScriptMachine& m, EngineState& state, ScriptObject& water)
        {
            if (!Field<bool>(m, water, u"bEnabled"))
                return;
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers"); // 82C4B528
            ScriptObject* view = players.count > 0 ? Field<ScriptObject*>(m, *m.Use(*reinterpret_cast<ScriptObject**>(players.data)), u"ViewportClient") : nullptr;
            ScriptObject* pictures = view && Is(m, *view, u"SHGame.SHViewportClient") ? Field<ScriptObject*>(m, *view, u"PostProcessManager") : nullptr;
            if (!pictures)
                return;
            if (ScriptObject* camera = CameraOf(m, state)) // 82C470C8
            {
                ScriptObject* volume = nullptr;
                m.Event(*camera, *m.FindFunction(*camera, m.NameFrom(u"GetTouchingSHWaterVolume")), {}, {}, reinterpret_cast<std::byte*>(&volume)); // 82C3FCB0
                if (volume && Field<bool>(m, *m.Use(volume), u"bUseUnderWaterCameraEffect"))
                    throw NotWritten("a camera below the water");
            }
            // 82A0FAF0: the picture of what is below the water goes
            ScriptObject* chain = Field<ScriptObject*>(m, water, u"WaterPostprocess1");
            if (!chain || Field<bool>(m, *m.Use(pictures), u"bEngineShuttingDown"))
                return;
            const ScriptArray& shown = Field<ScriptArray>(m, *pictures, u"DesiredState");
            for (int32_t i = 0; i < shown.count; i++)
                if (ScriptObject* one = InList(m, *pictures, u"DesiredState", shown, i).Get<ScriptObject*>(u"ProcessChain"); one && Field<ScriptName>(m, *m.Use(one), u"Name") == Field<ScriptName>(m, *m.Use(chain), u"Name"))
                    return void(EndPicture(m, state, *pictures, chain));
        }

        // 82C4A150: where the camera looks, and how far things have dissolved
        void ShowView(ScriptMachine& m, EngineState& state, ScriptObject& effects, float seconds)
        {
            Vector towards;
            if (ScriptObject* camera = CameraOf(m, state))
            {
                const auto axis = Matrix::FromRotationAndOrigin(Inside(m, *camera, u"CameraCache").Inside(u"POV").Get<Rotator>(u"Rotation"), {}).m[0]; // 82B46758
                towards = { axis[0], axis[1], axis[2] };
                if (const float square = MulAdd(towards.z, towards.z, MulAdd(towards.x, towards.x, towards.y * towards.y)); square > 1e-8f) // 82343A08
                {
                    const auto by = float(1.0 / std::sqrt(double(square)));
                    towards = { towards.x * by, towards.y * by, towards.z * by };
                }
            }
            float& left = Field<float>(m, effects, u"Dissolve_Time");
            const float from = Field<float>(m, effects, u"Dissolve_StartValue"), to = Field<float>(m, effects, u"Dissolve_EndValue");
            const float part = seconds / left;
            left -= seconds;
            Four& values = ForMaterials(m, effects, 0);
            const float now = MulAdd(part - 1.0f >= 0.0f ? 1.0f : part, to - values[3], values[3]);
            float dissolved;
            if (from < to)
            {
                const float below = now - to >= 0.0f ? to : now;
                dissolved = below - from >= 0.0f ? below : from;
            }
            else
            {
                const float above = now - to >= 0.0f ? now : to;
                dissolved = above - from >= 0.0f ? from : above;
            }
            values = { towards.x, towards.y, towards.z, dissolved };
        }
    }

    void TickEffects(ScriptMachine& m, EngineState& state, ScriptObject& effects, float seconds)
    {
        Field<float>(m, effects, u"FrameTime") = seconds;
        const auto part = [&](const char16_t* name) { return m.Use(Field<ScriptObject*>(m, effects, name)); };
        const auto needed = [&](const char16_t* name) -> ScriptObject& {
            ScriptObject* one = part(name);
            return one ? *one : throw ScriptError("the effects of a picture are not there");
        };
        // 82C4A088
        ScriptObject& screen = needed(u"ScreenRainEffect"); // 82C45760
        Field<float>(m, screen, u"FrameTime") = seconds;
        if (Field<bool>(m, screen, u"bEnable") || Field<ScriptArray>(m, screen, u"RainSprites").count)
            throw NotWritten("rain on the screen");
        TickWind(m, state, effects, needed(u"SceneWindEffect"));
        if (ScriptObject* lightning = part(u"SceneRainLightning"); lightning && (Field<bool>(m, *lightning, u"bEnabled") || Field<int32_t>(m, *lightning, u"ForceLightning"))) // 82C42AB8
            throw NotWritten("lightning");
        if (ScriptObject* water = part(u"WaterCameraEffect"))
            TickWater(m, state, *water);
        if (part(u"LethalLightning")) // 82C417A0
            throw NotWritten("lightning that strikes the player");
        ShowView(m, state, effects, seconds);
        // 82C4B7C0: all of the numbers go to the renderer, and may be asked for again
        const ScriptArray& all = Field<ScriptArray>(m, effects, u"GlobalParameterValues");
        for (int32_t i = 0; i < 3 && i < all.count; i++)
            InList(m, effects, u"GlobalParameterValues", all, i).Get<int32_t>(u"NumAttemptsToChange") = 0;
    }

    void SetUsualWind(ScriptMachine& m, ScriptObject& effects, float strength)
    {
        ForMaterials(m, effects, 2) = { 0.0f, 0.0f, 0.0f, strength };
        Field<float>(m, effects, u"DefaultWindStrength") = strength;
    }

    void RegisterEffects(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHSpecialEffectsManager.Tick", [&state](NativeCall& call) { TickEffects(call.machine, state, *call.self, call.Get<float>(0)); });
    }
}
