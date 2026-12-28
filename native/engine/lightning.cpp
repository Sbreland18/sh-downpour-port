// Lightning.

#include "lightning.h"

#include "bone_meshes.h"
#include "components.h"
#include "level_steps.h"
#include "passing.h"
#include "screen_pictures.h"
#include "sequences.h"
#include "sounds.h"

#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        float Fraction(ScriptMachine& m) { return float(m.random.Next()) * 0x1.0002p-15f; } // 8230EFF8

        ScriptObject* PartOf(ScriptMachine& m, ScriptObject& effects) { return m.Use(Field<ScriptObject*>(m, effects, u"SceneRainLightning")); }

        std::vector<ScriptObject*> BoltsOf(ScriptMachine& m, ScriptObject& rain)
        {
            std::vector<ScriptObject*> found;
            const ScriptArray& parts = Field<ScriptArray>(m, rain, u"Components");
            for (int32_t i = 0; i < parts.count; i++)
                if (ScriptObject* const bolt = As(m, At(parts, i), u"SHGame.SHFxLightningBoltComponent"))
                    found.push_back(bolt);
            return found;
        }

        // Function 284, 82C42858
        void Enable(ScriptMachine& m, EngineState& state, ScriptObject& lightning, ScriptObject& effects, float delay)
        {
            Field<float>(m, lightning, u"LightningDelayDuration") = delay;
            Field<bool>(m, lightning, u"bEnabled") = true;
            Field<float>(m, lightning, u"StartTime") = Field<float>(m, *WorldInfo(state), u"RealTimeSeconds");
            Field<ScriptObject*>(m, lightning, u"RainActor") = RainOf(m, effects);
            Field<ScriptObject*>(m, lightning, u"LightningChain") = Field<ScriptObject*>(m, lightning, u"LC_NotUsingLights");
            for (ScriptObject* const volume : ActorsOf(m, state, u"SHGame.SHLightningBoltVolume"))
            {
                const Corner where = WhereBoltsAre(m, *volume);
                ScriptArray& all = Field<ScriptArray>(m, lightning, u"LightningVolumes");
                InsertInArray(ElementOf(m, lightning, u"LightningVolumes"), all, all.count, 1);
                const Members one = InList(m, lightning, u"LightningVolumes", all, all.count - 1);
                one.Get<Corner>(u"Position") = where;
                one.Get<float>(u"BoltAnimTime") = Field<float>(m, *volume, u"BoltAnimationTime");
            }
        }

        // Function 288, 82C429D8
        void Disable(ScriptMachine& m, EngineState& state, ScriptObject& lightning)
        {
            if (ScriptObject* const pictures = PicturesOnScreen(m, state))
                EndPicture(m, state, *pictures, Field<ScriptObject*>(m, lightning, u"LightningChain"));
            if (ScriptObject* const rain = m.Use(Field<ScriptObject*>(m, lightning, u"RainActor")))
            {
                const ScriptArray& parts = Field<ScriptArray>(m, *rain, u"Components");
                for (int32_t i = 0; i < parts.count; i++) // the one that takes the place of what goes is passed over
                    if (ScriptObject* const bolt = As(m, At(parts, i), u"SHGame.SHFxLightningBoltComponent"))
                        DetachFrom(m, state, *rain, *bolt);
                Field<ScriptObject*>(m, lightning, u"RainActor") = nullptr;
            }
            Field<bool>(m, lightning, u"bEnabled") = false;
        }

        // Function 296, 82C42B40
        void SetBolts(ScriptMachine& m, ScriptObject& lightning, const ScriptArray& pictures)
        {
            if (pictures.count == 0)
                return;
            const ObjectVariable& element = ElementOf(m, lightning, u"BoltTextures");
            ScriptArray& own = Field<ScriptArray>(m, lightning, u"BoltTextures");
            ResizeArray(element, own, pictures.count);
            for (int32_t i = 0; i < own.count; i++)
                CopyValue(element, own.data + size_t(i) * element.element_size, pictures.data + size_t(i) * element.element_size);
        }

        // Function 300, 82C42BB8: these lights flash, and are dark until then. What was known of others before stays in front, as in the original.
        void SetLights(ScriptMachine& m, ScriptObject& lightning, const std::vector<ScriptObject*>& lights)
        {
            if (lights.empty())
                return;
            Field<ScriptObject*>(m, lightning, u"LightningChain") = Field<ScriptObject*>(m, lightning, u"LC_UsingLights");
            ScriptArray &own = Field<ScriptArray>(m, lightning, u"Lights"), &usual = Field<ScriptArray>(m, lightning, u"OriginalLightIntensity");
            ResizeArray(ElementOf(m, lightning, u"Lights"), own, 0);
            for (ScriptObject* const light : lights)
            {
                Append(m, lightning, u"Lights", light);
                if (!light)
                    throw ScriptError("lightning with a light that is not there");
                float& bright = Field<float>(m, *m.Use(light), u"Brightness");
                InsertInArray(ElementOf(m, lightning, u"OriginalLightIntensity"), usual, usual.count, 1);
                reinterpret_cast<float*>(usual.data)[usual.count - 1] = bright;
                bright = 0.0f;
            }
        }
        void SetThunder(ScriptMachine& m, ScriptObject& lightning, ScriptObject* cue) // function 304, 82C429C8
        {
            if (cue)
                Field<ScriptObject*>(m, lightning, u"SoundFlash1") = cue;
        }

        // 82C42CF8: whether it strikes in this frame
        bool Decide(ScriptMachine& m, ScriptObject& lightning)
        {
            int32_t& forced = Field<int32_t>(m, lightning, u"ForceLightning");
            bool& strikes = Field<bool>(m, lightning, u"bLightningStrikes");
            if (forced % 2 == 1) // each that is forced takes two frames: one strikes, the next does not
            {
                forced--;
                return strikes = false;
            }
            if (forced > 0)
            {
                forced--;
                return strikes = true;
            }
            const float now = Field<float>(m, lightning, u"TickTime"), lasts = Field<float>(m, lightning, u"LightningStrikingDuration");
            float& since = Field<float>(m, lightning, u"LightingStartTime");
            bool& may = Field<bool>(m, lightning, u"bLightningShouldStrike");
            if (may && now - since > lasts && Fraction(m) > 0.75f)
            {
                may = false;
                return strikes;
            }
            if (!may && now - since > lasts + Field<float>(m, lightning, u"LightningDelayDuration"))
                since = now, may = true;
            const bool often = Fraction(m) > 0.9 && may, half = Fraction(m) > 0.5f;
            return strikes = often && half;
        }

        // Each light, but for those that are gone: they leave the list
        template <typename T> void ForLights(ScriptMachine& m, ScriptObject& lightning, const T& what)
        {
            ScriptArray& lights = Field<ScriptArray>(m, lightning, u"Lights");
            for (int32_t i = 0; i < lights.count; i++)
                if (ScriptObject* const light = m.Use(At(lights, i)))
                {
                    what(i, Field<float>(m, *light, u"Brightness"));
                    Field<bool>(m, *light, u"bNeedsReattach") = true;
                }
                else
                    RemoveFromArray(ElementOf(m, lightning, u"Lights"), lights, i--, 1);
        }

        // Where the camera is, as rain sees it. 82C48430
        Vector CameraPlace(ScriptMachine& m, EngineState& state, ScriptObject& rain)
        {
            ScriptObject* camera = m.Use(Field<ScriptObject*>(m, rain, u"TargetCamera"));
            if (camera)
                return Field<Vector>(m, *camera, u"Location");
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers"); // 82C4B650
            ScriptObject* const seat = players.count > 0 ? m.Use(At(players, 0)) : nullptr;
            ScriptObject* const player = seat ? m.Use(Field<ScriptObject*>(m, *seat, u"Actor")) : nullptr;
            if (!player)
                throw ScriptError("lightning that nobody sees");
            camera = Field<ScriptObject*>(m, *player, u"PlayerCamera");
            ScriptObject* const seen = camera ? m.Use(Inside(m, *camera, u"ViewTarget").Get<ScriptObject*>(u"Target")) : player;
            if (ScriptObject* const still = As(m, seen, u"Engine.CameraActor"))
                return Field<Vector>(m, *still, u"Location");
            if (!As(m, camera, u"SHGame.SHPlayerCamera"))
                throw ScriptError("lightning without a camera");
            return Inside(m, *camera, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location"); // 82B46758
        }

        // 82C42E98: the nearest volume, and the one that was the nearest before it was found
        std::pair<int32_t, int32_t> Nearest(ScriptMachine& m, EngineState& state, ScriptObject& lightning, ScriptObject& rain)
        {
            const Vector from = CameraPlace(m, state, rain);
            const auto away = [](float a, float b, float at) { // from what is in reach there
                const float half = (a - b) * 0.5f, middle = half + b, reach = std::fabs(half), d = at - middle;
                return middle + (d < -reach ? -reach : d > reach ? reach : d) - at;
            };
            const ScriptArray& all = Field<ScriptArray>(m, lightning, u"LightningVolumes");
            int32_t first = -1, before = -1;
            float best = 3.4028234663852886e+38f;
            for (int32_t i = 0; i < all.count; i++)
            {
                const Corner where = InList(m, lightning, u"LightningVolumes", all, i).Get<Corner>(u"Position");
                const float x = away(where.high.x, where.low.x, from.x), y = away(where.high.y, where.low.y, from.y), z = away(where.high.z, where.low.z, from.z);
                const float d = std::sqrt(MulAdd(x, x, MulAdd(z, z, y * y)));
                if (d < best)
                    before = first, first = i, best = d;
            }
            return { first, before < 0 ? first : before };
        }

        // 82C28298: goes from 0 to 1 and back in two seconds
        float ToAndFro(float at)
        {
            const auto part = float(std::fmod(double(at), 2.0));
            return (part >= 1.0f ? 1.0f : part) - (float(part >= 1.0f ? part : 1.0) - 1.0f);
        }

        // Function 632 of a mesh without bones, 82745870: its own material, or that of the part with this number
        ScriptObject* PaintOf(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, int32_t i)
        {
            const ScriptArray& own = Field<ScriptArray>(m, mesh, u"Materials");
            if (ScriptObject* const one = i < own.count ? m.Use(At(own, i)) : nullptr)
                return one;
            if (const auto shape = state.meshes.find(Field<ScriptObject*>(m, mesh, u"StaticMesh")); shape != state.meshes.end())
                for (const MeshPart& part : shape->second.parts)
                    if (part.number == i)
                        return part.material;
            return nullptr;
        }

        // 82C42680: a bolt is seen for that long, unless it is seen already
        bool EnableBolt(ScriptMachine& m, EngineState& state, ScriptObject& bolt, float seconds)
        {
            if (Field<bool>(m, bolt, u"bEffectInProgress"))
                return false;
            Field<float>(m, bolt, u"EffectDuration") = seconds;
            Field<bool>(m, bolt, u"bEffectInProgress") = true;
            Field<float>(m, bolt, u"EffectStartTime") = Field<float>(m, *WorldInfo(state), u"RealTimeSeconds");
            if (!Field<ScriptObject*>(m, bolt, u"BoltMaterialInstance"))
            {
                ScriptObject* const made = m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), &bolt, {}, nullptr);
                Field<ScriptObject*>(m, bolt, u"BoltMaterialInstance") = made;
                Field<ScriptObject*>(m, *made, u"Parent") = Field<ScriptObject*>(m, bolt, u"BoltMaterial");
            }
            ScriptObject& own = *m.Use(Field<ScriptObject*>(m, bolt, u"BoltMaterialInstance"));
            ScriptObject* const shown = PaintOf(m, state, bolt, 0);
            if (!shown || Field<ScriptName>(m, *m.Use(shown), u"Name") != Field<ScriptName>(m, own, u"Name"))
                PaintMesh(m, state, bolt, 0, &own);
            return true;
        }
        void SetBoltPicture(ScriptMachine& m, ScriptObject& bolt, ScriptObject* picture) // 82C42618
        {
            ScriptObject* const own = m.Use(Field<ScriptObject*>(m, bolt, u"BoltMaterialInstance"));
            if (!own)
                return;
            Field<ScriptObject*>(m, bolt, u"BoltTexture") = picture;
            SetMaterialTexture(m, *own, m.NameFrom(u"Texture"), picture);
        }

        // 82C43230: a bolt in one of the volumes near the camera
        void MakeBolt(ScriptMachine& m, EngineState& state, ScriptObject& lightning)
        {
            ScriptObject* const rain = m.Use(Field<ScriptObject*>(m, lightning, u"RainActor"));
            if (!rain)
                return;
            std::vector<ScriptObject*> free = BoltsOf(m, *rain);
            std::erase_if(free, [&](ScriptObject* bolt) { return Field<bool>(m, *bolt, u"bEffectInProgress"); });

            // 82C43078: where
            const ScriptArray& volumes = Field<ScriptArray>(m, lightning, u"LightningVolumes");
            if (volumes.count == 0)
                return;
            const float now = Field<float>(m, *WorldInfo(state), u"RealTimeSeconds");
            const auto [nearest, other] = Nearest(m, state, lightning, *rain);
            const int32_t which = Fraction(m) > 0.5f ? nearest : other;
            if (which < 0)
                throw ScriptError("lightning at no place"); // the original reads in front of the list
            const Members volume = InList(m, lightning, u"LightningVolumes", volumes, which);
            const Corner where = volume.Get<Corner>(u"Position");
            const float scale = std::fabs((where.low.z - where.high.z) * 0.0062500000931322575f);
            const Vector place{ where.high.x + (where.low.x - where.high.x) * ToAndFro(float(double(now * 0.1f) + 0.75)), where.high.y + (where.low.y - where.high.y) * ToAndFro(float(double(now) + 1.5)),
                                where.high.z > where.low.z ? where.high.z : where.low.z };

            // How long
            const float usual = volume.Get<float>(u"BoltAnimTime"), chance = float(m.random.Next());
            const float seconds = usual == 0.0f ? float(double(chance * 1.5259254723787308e-05f) + 0.75) : float((double(chance * 0x1.0002p-15f * 0.5f) + 0.75) * double(usual));

            const ScriptArray& pictures = Field<ScriptArray>(m, lightning, u"BoltTextures");
            if (pictures.count == 0)
                throw ScriptError("lightning without a picture"); // a division by zero in the original
            int32_t& last = Field<int32_t>(m, lightning, u"LastBoltTexture");
            last = (last + 1) % pictures.count;
            if (last < 0)
                throw ScriptError("lightning without a picture");
            ScriptObject* const picture = At(pictures, last);
            const bool made = free.empty();
            ScriptObject& bolt = made ? *m.MakeObject(m.Program().Find(u"SHGame.SHFxLightningBoltComponent"), state.transient, {}, nullptr) : *free[0];
            Field<Vector>(m, bolt, u"Translation") = place;
            Field<float>(m, bolt, u"Scale") = scale;
            if (made)
            {
                EnableBolt(m, state, bolt, seconds);
                SetBoltPicture(m, bolt, picture);
                AttachToActor(m, state, *rain, &bolt);
                return;
            }
            SetBoltPicture(m, bolt, picture);
            EnableBolt(m, state, bolt, seconds);
            Field<bool>(m, bolt, u"bNeedsUpdateTransform") = true;
            if (free.size() > 1)
                DetachFrom(m, state, *rain, *free[1]); // one that is not needed
        }

        // 82C43590
        void Flash(ScriptMachine& m, EngineState& state, ScriptObject& lightning, bool strikes, float seconds)
        {
            ScriptObject* const pictures = PicturesOnScreen(m, state);
            if (!pictures)
                return;
            ScriptObject* const chain = Field<ScriptObject*>(m, lightning, u"LightningChain");
            const float fades = Field<float>(m, lightning, u"FlashInterpolationDuration");
            if (!strikes)
            {
                float& since = Field<float>(m, lightning, u"LightsUpdateDuration");
                since += seconds;
                if (since < fades)
                    return;
                EndPicture(m, state, *pictures, chain);
                ForLights(m, lightning, [&](int32_t, float& bright) {
                    const float left = LessMul(since, 12.5f, bright);
                    bright = left >= 0.0f ? left : 0.0f;
                });
                since = 0.0f;
                return;
            }
            ShowPicture(m, state, *pictures, chain, fades, false, false, 0);
            const ScriptArray& usual = Field<ScriptArray>(m, lightning, u"OriginalLightIntensity");
            ForLights(m, lightning, [&](int32_t i, float& bright) {
                if (i >= usual.count)
                    throw ScriptError("a light whose brightness is not known");
                bright = reinterpret_cast<const float*>(usual.data)[i] * MulAdd(float(m.random.Next()) * 0x1.0002p-15f, 0.3f, 0.7f);
            });
            if (ScriptObject* const thunder = Field<ScriptObject*>(m, lightning, u"SoundFlash1"))
                if (ScriptObject* const game = m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"Game")))
                    PlayFor(m, state, *game, thunder, Field<Vector>(m, *game, u"Location"), false, false);
            MakeBolt(m, state, lightning);
        }
    }

    ScriptObject* RainOf(ScriptMachine& m, ScriptObject& effects) { return Field<ScriptObject*>(m, effects, u"SceneRainEffect"); } // 82AB7980

    Corner WhereBoltsAre(ScriptMachine& m, ScriptObject& volume)
    {
        ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, volume, u"BrushComponent"));
        if (!shape)
            throw ScriptError("a volume for lightning without a shape");
        const Members bounds = Inside(m, *shape, u"Bounds");
        const Vector at = bounds.Get<Vector>(u"Origin"), reach = bounds.Get<Vector>(u"BoxExtent");
        const auto along = [](float middle, float extent) { // 823D4B88: from corners to a middle and back again
            const float low = middle - extent, high = extent + middle, half = (high - low) * 0.5f, again = half + low;
            return std::pair(half + again, again - half);
        };
        const auto x = along(at.x, reach.x), y = along(at.y, reach.y), z = along(at.z, reach.z);
        return { { x.first, y.first, z.first }, { x.second, y.second, z.second } };
    }

    void StartLightning(ScriptMachine& m, EngineState& state, ScriptObject& effects, const ScriptArray& bolts, ScriptObject* thunder, float delay, const std::vector<ScriptObject*>& lights)
    {
        ScriptObject*& own = Field<ScriptObject*>(m, effects, u"SceneRainLightning");
        if (!own)
            own = m.MakeObject(m.Program().Find(u"SHGame.SHFxSceneRainLightning"), state.transient, {}, nullptr);
        ScriptObject& lightning = *m.Use(own);
        Enable(m, state, lightning, effects, delay);
        SetBolts(m, lightning, bolts);
        SetLights(m, lightning, lights);
        SetThunder(m, lightning, thunder);
        Field<int32_t>(m, effects, u"EnabledEffectsMask") |= 2;
    }
    void StopLightning(ScriptMachine& m, EngineState& state, ScriptObject& effects)
    {
        int32_t& known = Field<int32_t>(m, effects, u"EnabledEffectsMask");
        if (ScriptObject* const lightning = PartOf(m, effects); lightning && known & 2) // function 328, 82C4A2C0
            Disable(m, state, *lightning);
        Field<ScriptObject*>(m, effects, u"SceneRainLightning") = nullptr;
        known &= 0x7FFFFFFD;
    }

    void StartLethalLightning(ScriptMachine& m, ScriptObject& effects, const Strikes& how)
    {
        ScriptObject*& own = Field<ScriptObject*>(m, effects, u"LethalLightning");
        if (int32_t& known = Field<int32_t>(m, effects, u"EnabledEffectsMask"); !(known & 4)) // functions 340 and 412
        {
            own = m.MakeObject(m.Program().Find(u"SHGame.SHFxLethalLightning"), &effects, {}, nullptr);
            known |= 4;
        }
        ScriptObject* const lightning = m.Use(own); // its function 288, 82C41750
        if (!lightning)
            throw ScriptError("deadly lightning that is not there");
        Field<float>(m, *lightning, u"RangeAroundPlayer") = how.range;
        Field<float>(m, *lightning, u"Time_AverageLightningDuration") = how.lasts;
        Field<float>(m, *lightning, u"AverageDamage") = how.damage;
        Field<float>(m, *lightning, u"Time_AverageLightningDelay") = how.delay;
        Field<bool>(m, *lightning, u"bGenerateRandomLightning") = true;
        Field<bool>(m, *lightning, u"bAlwaysVisible") = how.always_seen;
    }
    void StopLethalLightning(ScriptMachine& m, EngineState& state, ScriptObject& effects)
    {
        int32_t& known = Field<int32_t>(m, effects, u"EnabledEffectsMask");
        if (!(known & 4))
            return;
        known &= 0x7FFFFFFB;
        ScriptObject*& own = Field<ScriptObject*>(m, effects, u"LethalLightning");
        ScriptObject* const lightning = m.Use(own); // its function 300, 82C41E00
        if (!lightning)
            throw ScriptError("deadly lightning that is not there");
        for (int32_t i = 0; i < Field<ScriptArray>(m, *lightning, u"ActiveLightnings").count; i++)
            if (ScriptObject* const seen = m.Use(InList(m, *lightning, u"ActiveLightnings", Field<ScriptArray>(m, *lightning, u"ActiveLightnings"), i).Get<ScriptObject*>(u"SpawnedLightning")))
                RemoveActor(m, state, *seen);
        ResizeArray(ElementOf(m, *lightning, u"ActiveLightnings"), Field<ScriptArray>(m, *lightning, u"ActiveLightnings"), 0);
        own = nullptr;
    }

    void ForceLightning(ScriptMachine& m, ScriptObject& lightning)
    {
        if (Field<bool>(m, lightning, u"bEnabled"))
            Field<int32_t>(m, lightning, u"ForceLightning") += 2;
    }

    void TickLightning(ScriptMachine& m, EngineState& state, ScriptObject& lightning, float seconds)
    {
        if (!Field<bool>(m, lightning, u"bEnabled") && !Field<int32_t>(m, lightning, u"ForceLightning"))
            return;
        Field<float>(m, lightning, u"DeltaTime") = seconds;
        Field<float>(m, lightning, u"TickTime") = Field<float>(m, *WorldInfo(state), u"RealTimeSeconds");
        Flash(m, state, lightning, Decide(m, lightning), seconds);
    }

    void TickBolt(ScriptMachine& m, EngineState& state, ScriptObject& bolt)
    {
        bool& seen = Field<bool>(m, bolt, u"bEffectInProgress");
        if (!seen)
            return;
        ScriptObject* const paint = m.Use(Field<ScriptObject*>(m, bolt, u"BoltMaterialInstance"));
        if (!paint)
            throw ScriptError("lightning without a material");
        const float now = Field<float>(m, *WorldInfo(state), u"RealTimeSeconds"), since = Field<float>(m, bolt, u"EffectStartTime");
        const auto lasts = float(double(Field<float>(m, bolt, u"EffectDuration")) + 1e-8);
        const float dim = Passing(now, since, lasts, 1.0f, 0.0f), part = Passing(now, since, lasts, 0.0f, 1.0f); // 82A0EB90
        SetMaterialNumber(m, *paint, m.NameFrom(u"Intensity"), dim);
        SetMaterialNumber(m, *paint, m.NameFrom(u"VMask"), part);
        if (part == 1.0f)
            seen = false;
    }

    void RegisterLightning(ScriptMachine& machine, EngineState& state)
    {
        const auto lightning = [&machine](const std::u16string& name, std::function<void(NativeCall&)> what) { machine.Register(u"SHGame.SHFxSceneRainLightning." + name, std::move(what)); };
        lightning(u"EnableLightning", [&state](NativeCall& call) {
            ScriptObject* const effects = call.Get<ScriptObject*>(0);
            if (!effects)
                throw ScriptError("lightning without the effects of a picture");
            Enable(call.machine, state, *call.self, *effects, call.Get<float>(1));
        });
        lightning(u"DisableLightning", [&state](NativeCall& call) { Disable(call.machine, state, *call.self); });
        lightning(u"ForceDoLightning", [](NativeCall& call) { ForceLightning(call.machine, *call.self); });
        lightning(u"SetBoltTextureArray", [](NativeCall& call) { SetBolts(call.machine, *call.self, call.Get<ScriptArray>(0)); });
        lightning(u"SetAffectedLights", [](NativeCall& call) {
            const ScriptArray given = call.Get<ScriptArray>(0);
            const auto* const all = reinterpret_cast<ScriptObject* const*>(given.data);
            SetLights(call.machine, *call.self, { all, all + given.count });
        });
        lightning(u"SetSoundCue", [](NativeCall& call) { SetThunder(call.machine, *call.self, call.Get<ScriptObject*>(0)); });
        const auto bolt = [&machine](const std::u16string& name, std::function<void(NativeCall&)> what) { machine.Register(u"SHGame.SHFxLightningBoltComponent." + name, std::move(what)); };
        bolt(u"IsEffectInProgress", [](NativeCall& call) { call.Return(Field<bool>(call.machine, *call.self, u"bEffectInProgress")); }); // 82C424A0
        bolt(u"EnableEffect", [&state](NativeCall& call) { call.Return(EnableBolt(call.machine, state, *call.self, call.Get<float>(0))); });
        bolt(u"UpdateEffect", [&state](NativeCall& call) { TickBolt(call.machine, state, *call.self); });
    }
}
