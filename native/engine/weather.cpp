// The title's own effects of a whole picture.

#include "weather.h"

#include "character_parts.h"
#include "level_steps.h"
#include "player_settings.h"
#include "graded_sounds.h"
#include "lightning.h"
#include "notices.h"
#include "passing.h"
#include "screen_pictures.h"
#include "sequences.h"

#include <array>
#include <cmath>
#include <ranges>

namespace Native
{
    namespace
    {
        using Four = std::array<float, 4>;

        bool Is(ScriptMachine& m, ScriptObject& o, const KnownWord& cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }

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
            const float strength = Passing(now, start, float(double(lasts + 1.0f) + 1e-8), current.Get<float>(u"WindStrength"), desired.Get<float>(u"WindStrength"));
            ForMaterials(m, effects, 2) = { 0.0f, 0.0f, 0.0f, strength };
            if (now > start + lasts + 1.0f)
            {
                current.Get<Vector>(u"Blends") = desired.Get<Vector>(u"Blends"), current.Get<float>(u"WindStrength") = desired.Get<float>(u"WindStrength");
                start = lasts = 0.0f;
            }
        }

        // 82C45600: the sounds of the wind follow its strength
        void SoundOfWind(ScriptMachine& m, EngineState& state, float strength, float seconds)
        {
            for (ScriptObject* const one : Steps::ActorsOf(m, state, u"SHGame.SHDynamicWindSound"))
                ChangeDynamicSound(m, state, *one, strength, seconds);
        }

        // It passes to the strength that is wanted, in the time that this takes to come. Functions 292 and 296 of the wind, 82C45310 and 82C45418, with 0
        void TurnWind(ScriptMachine& m, EngineState& state, ScriptObject& wind)
        {
            const Members desired = Inside(m, wind, u"DesiredState");
            const float takes = desired.Inside(u"Blends").Get<float>(u"BlendInDuration");
            Field<float>(m, wind, u"CurrentTransitionStartTime") = Field<float>(m, *Steps::WorldInfo(state), u"TimeSeconds");
            Field<float>(m, wind, u"TransitionBlendDuration") = takes;
            SoundOfWind(m, state, desired.Get<float>(u"WindStrength"), takes);
        }
        ScriptObject& WindOf(ScriptMachine& m, ScriptObject& effects)
        {
            ScriptObject* const wind = m.Use(Field<ScriptObject*>(m, effects, u"SceneWindEffect"));
            return wind ? *wind : throw ScriptError("the effects of a picture have no wind");
        }

        // 82C470C8: how high the surface of some water is in the picture. What is shown below it gets the water's colours.
        float WaterAbove(ScriptMachine& m, ScriptObject& camera, ScriptObject& volume, ScriptObject* chain)
        {
            const Members view = Inside(m, camera, u"CameraCache").Inside(u"POV"), box = Inside(m, *m.Use(Field<ScriptObject*>(m, volume, u"BrushComponent")), u"Bounds");
            const float middle = box.Get<Vector>(u"Origin").z, half = box.Get<Vector>(u"BoxExtent").z, low = middle - half, high = middle + half; // 823D2888
            const float above = ((view.Get<Vector>(u"Location").z - MulAdd(high - low, 0.5f, (high + low) * 0.5f)) + 5.0f) * 0.1f;
            const Vector to = Persons::Ahead(view.Get<Rotator>(u"Rotation"));
            const float height = MulAdd(to.y + to.x, 0.0f, to.z) + above;
            if (!chain)
                throw ScriptError("nothing is shown below the water");
            const ScriptArray& effects = Field<ScriptArray>(m, *chain, u"Effects");
            if (ScriptObject* const effect = effects.count == 1 ? Steps::As(m, Steps::At(effects, 0), u"Engine.MaterialEffect") : nullptr)
                if (ScriptObject* const material = Steps::As(m, Field<ScriptObject*>(m, *effect, u"Material"), u"Engine.MaterialInstanceConstant"))
                {
                    SetMaterialColour(m, *material, m.NameFrom(u"AmbientColor"), Field<std::array<float, 4>>(m, volume, u"UnderWaterCameraAmbientColor"));
                    SetMaterialColour(m, *material, m.NameFrom(u"FogColor"), Field<std::array<float, 4>>(m, volume, u"UnderWaterCameraFogColor"));
                }
            return height;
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
                ScriptObject *volume = nullptr, *const shown = Field<ScriptObject*>(m, water, u"WaterPostprocess1");
                m.Event(*camera, *m.FindFunction(*camera, m.NameFrom(u"GetTouchingSHWaterVolume")), {}, {}, reinterpret_cast<std::byte*>(&volume)); // 82C3FCB0
                if (volume && Field<bool>(m, *m.Use(volume), u"bUseUnderWaterCameraEffect"))
                {
                    const float height = WaterAbove(m, *camera, *volume, shown);
                    if (height < 1.0f)
                        ShowPicture(m, state, *pictures, shown, Field<float>(m, water, u"BlendTime"), false, false, 0);
                    ScriptObject* const surface = Field<ScriptObject*>(m, water, u"WaterheightMaterial");
                    if (!surface)
                        throw ScriptError("nothing shows how high the water is");
                    return SetMaterialNumber(m, *surface, m.NameFrom(u"WaterHeight"), height);
                }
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
        if (ScriptObject* lightning = part(u"SceneRainLightning"))
            TickLightning(m, state, *lightning, seconds);
        if (ScriptObject* water = part(u"WaterCameraEffect"))
            TickWater(m, state, *water);
        if (ScriptObject* const lightning = part(u"LethalLightning"))
            TickLethalLightning(m, state, *lightning);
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

    void StartWind(ScriptMachine& m, EngineState& state, ScriptObject& effects, const Members& info)
    {
        ScriptObject& wind = WindOf(m, effects);
        for (const char16_t* which : { u"LastDesiredStateRequest", u"DesiredState" })
        {
            const Members to = Inside(m, wind, which);
            CopyValues(to.Type(), to.Data(), info.Data());
        }
        TurnWind(m, state, wind);
        Field<bool>(m, wind, u"bEffectEnabled") = true;
    }
    void StopWind(ScriptMachine& m, EngineState& state, ScriptObject& effects)
    {
        ScriptObject& wind = WindOf(m, effects);
        if (!Field<bool>(m, wind, u"bEffectEnabled"))
            return;
        Inside(m, wind, u"DesiredState").Get<float>(u"WindStrength") = Field<float>(m, effects, u"DefaultWindStrength"); // function 364
        TurnWind(m, state, wind);
        Field<bool>(m, wind, u"bEffectEnabled") = false;
    }

    bool ActivateDissolveStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        if (function != 0x82C71EA0)
            return false;
        const bool goes = Steps::HasImpulse(m, op, 0);
        if (!goes && !Steps::HasImpulse(m, op, 1))
            return true;
        // 82C71DE0
        ScriptObject* const game = GameOf(m, state);
        ScriptObject* const effects = game ? m.Use(Field<ScriptObject*>(m, *game, u"SHSpecialEffects")) : nullptr;
        if (!effects)
            return true;
        const float from = Field<float>(m, op, goes ? u"DissolveOut_StartValue" : u"DissolveIn_StartValue"), to = Field<float>(m, op, goes ? u"DissolveOut_EndValue" : u"DissolveIn_EndValue");
        const float seconds = Field<float>(m, op, goes ? u"DissolveOut_Time" : u"DissolveIn_Time");
        // Function 440, 82C4B718: from where they are now, if that lies in between, in as much of the time as is left then
        Field<float>(m, *effects, u"Dissolve_StartValue") = from, Field<float>(m, *effects, u"Dissolve_EndValue") = to;
        float& now = ForMaterials(m, *effects, 0)[3];
        const float was = now;
        float left = 0.0f, whole = 0.0f;
        if (from < to)
        {
            const float above = was - from >= 0.0f ? was : from;
            now = above - to >= 0.0f ? to : above;
            left = to - was, whole = to - from;
        }
        else
        {
            const float below = was - from >= 0.0f ? from : was;
            now = below - to >= 0.0f ? below : to;
            left = was - to, whole = from - to;
        }
        Field<float>(m, *effects, u"Dissolve_Time") = (left >= 0.0f ? left : 0.0f) / whole * seconds;
        const Vector& origin = Field<Vector>(m, op, u"MaterialBlendOrigin");
        ForMaterials(m, *effects, 1) = { origin.x, origin.y, origin.z, Field<float>(m, op, u"MaterialBlendRadius") };
        return true;
    }

    void RegisterEffects(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHSpecialEffectsManager.Tick", [&state](NativeCall& call) { TickEffects(call.machine, state, *call.self, call.Get<float>(0)); });
        // 82B8D040, function 432 (82C49EF0): how the picture is made for a screen that shows depth, by setting 49. A deliberate difference: this version has no such pictures, and says so.
        machine.Register(u"SHGame.SHSpecialEffectsManager.Set3DMode", [&state](NativeCall& call) {
            ScriptObject* const game = call.machine.Use(call.Get<ScriptObject*>(0));
            if (!PicturesOnScreen(call.machine, state))
                return;
            if (!game || !Steps::Is(call.machine, *game, u"SHGame.SHGameInfo")) // whom the original asks for it
                throw ScriptError("settings without a game");
            if (uint8_t(PlayerSetting(call.machine, state, int32_t(Setting::Depth))) != 0) // otherwise as it is: function 324 of the pictures over the screen (82A10E20) does nothing
                call.machine.Warn("the picture stays flat: pictures for a screen that shows depth are not made");
        });
        // 82B8D0D0, function 436 (82C49F68): how much depth, by setting 57; kept for when there is a screen for it
        machine.Register(u"SHGame.SHSpecialEffectsManager.SetMaximumStereoscopy", [&state](NativeCall& call) {
            ScriptMachine& m = call.machine;
            ScriptObject* const pictures = PicturesOnScreen(m, state);
            if (!pictures)
                return;
            ScriptObject* const game = m.Use(call.Get<ScriptObject*>(0));
            if (!game || !Steps::Is(m, *game, u"SHGame.SHGameInfo"))
                throw ScriptError("settings without a game");
            const float depth = PlayerFraction(m, SettingsOfPlayer(m, state), int32_t(Setting::EyeSeparation));
            ScriptObject* const all = m.Use(Field<ScriptObject*>(m, *pictures, u"GlobalPostProcessChain")); // function 328, 82A113A8
            if (!all)
                return;
            Field<float>(m, *pictures, u"MaximumStereoscopy") = depth;
            for (const ScriptArray& effects = Field<ScriptArray>(m, *all, u"Effects"); const int32_t i : std::views::iota(0, effects.count))
                if (ScriptObject* const one = Steps::As(m, Steps::At(effects, i), u"Engine.DepthSimulationPostProcess"))
                    Field<float>(m, *one, u"MaxStereoscopy") = depth; // function 316, 823B8180
        });
    }
}
