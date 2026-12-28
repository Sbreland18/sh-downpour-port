// The weather: rain, lightning, wind, the sounds that follow them and the steps of level scripts that change them, with things made here (no game data).
// The comparison with the original is native/parity/script_test.cpp.

#include "things_people.h"

#include "graded_sounds.h"
#include "level_steps.h"
#include "lightning.h"
#include "particles.h"
#include "rain.h"
#include "screen_pictures.h"
#include "sequences.h"
#include "sounds.h"
#include "weather.h"
#include "weather_steps.h"

namespace
{
    constexpr uint32_t kToggle = 0x82BFE808;

    struct Lightnings : Things
    {
        using Things::Things;

        // A level with a player who looks from a place, a screen, rain, and the effects of a picture
        struct Sky : Holder
        {
            ScriptObject *mind = nullptr, *camera = nullptr, *pictures = nullptr, *effects = nullptr, *rain = nullptr, *wind = nullptr, *game = nullptr;
        };
        auto sky() -> Sky
        {
            Sky one{ holder() };
            Person& p = world_of(one);
            one.mind = &make(u"SHGame.PlayerWithEars"), one.camera = &make(u"SHGame.SHPlayerCamera"), one.pictures = &make(u"OurEngine.OurPostProcessManager");
            in(*one.mind, u"PlayerCamera") = one.camera, look(one, { 0, 0, 500 });
            ScriptObject &seat = make(u"Engine.LocalPlayer"), &view = make(u"OurEngine.OurEngineViewportClient");
            in(seat, u"Actor") = one.mind, in(seat, u"ViewportClient") = &view, in(view, u"PostProcessManager") = one.pictures;
            p.state.engine = &make(u"Engine.GameEngine"), yes(*p.state.engine, u"bUseSound") = true, put(*p.state.engine, u"GamePlayers", &seat);
            one.game = in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo"), one.effects = in(*one.game, u"SHSpecialEffects") = &make(u"SHGame.WeatherEffects");
            one.rain = in(*one.effects, u"SceneRainEffect") = &make(u"SHGame.SHSceneRainActor"), one.wind = in(*one.effects, u"SceneWindEffect") = &make(u"SHGame.SHFxSceneWind");
            real(*one.rain, u"DrawScale") = 1, vector(*one.rain, u"DrawScale3D") = { 1, 1, 1 };
            real(*p.info, u"RealTimeSeconds") = 10, real(*p.info, u"TimeSeconds") = 30;
            ScriptObject& usual = *machine.DefaultObject(kind(u"SHGame.SHFxSceneRainLightning"));
            usual_chain = in(usual, u"LC_NotUsingLights") = &chain(), lit_chain = in(usual, u"LC_UsingLights") = &chain();
            real(usual, u"LightningStrikingDuration") = 1, real(usual, u"FlashInterpolationDuration") = 0.15f, count(usual, u"LastBoltTexture") = 0;
            in(*machine.DefaultObject(kind(u"SHGame.SHFxLightningBoltComponent")), u"BoltMaterial") = bolt_paint = &make(u"Engine.MaterialInterface");
            return one;
        }
        ScriptObject *usual_chain = nullptr, *lit_chain = nullptr, *bolt_paint = nullptr;
        uint32_t chains = 0;
        auto chain() -> ScriptObject&
        {
            ScriptObject& one = make(u"Engine.PostProcessChain");
            put(one, u"Effects", &make(u"OurEngine.OurUberPostProcessEffect")), named(one, u"Name") = { world.Names().Index(u"Flash"), ++chains };
            return one;
        }
        void look(Sky& s, const Vector& from) { Inside(machine, *s.camera, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location") = from; }
        auto shows(Sky& s, ScriptObject* chain)
        {
            for (int32_t i = 0; i < list(*s.pictures, u"DesiredState").count; i++)
                if (at(*s.pictures, u"DesiredState", i).Get<ScriptObject*>(u"ProcessChain") == chain)
                    return true;
            return false;
        }
        auto place(Sky& s, const Vector& middle, const Vector& reach, float lasts = 0) -> ScriptObject&
        {
            ScriptObject &one = make(u"SHGame.SHLightningBoltVolume"), &shape = *(in(one, u"BrushComponent") = &make(u"Engine.StaticMeshComponent"));
            const Members bounds = Inside(machine, shape, u"Bounds");
            bounds.Get<Vector>(u"Origin") = middle, bounds.Get<Vector>(u"BoxExtent") = reach, real(one, u"BoltAnimationTime") = lasts;
            s.p().state.levels[0].actors.push_back(&one);
            return one;
        }
        auto lamp(std::initializer_list<float> brightness) -> ScriptObject&
        {
            ScriptObject& one = make(u"Engine.Light");
            put(one, u"Components", nullptr), put(one, u"Components", &make(u"Engine.StaticMeshComponent"));
            for (const float x : brightness)
            {
                ScriptObject& light = make(u"Engine.PointLightComponent");
                real(light, u"Brightness") = x, put(one, u"Components", &light);
            }
            return one;
        }
        auto light_of(ScriptObject& lamp, int32_t i = 0) -> ScriptObject& { return *ObjectIn(machine, lamp, u"Components", 2 + i); }
        auto toggle(int32_t pictures = 2) -> ScriptObject&
        {
            ScriptObject& op = make(u"SHGame.SeqAct_ToggleSceneLightning");
            for (int i = 0; i < 3; i++)
                more(op, u"InputLinks");
            more(op, u"OutputLinks");
            for (int32_t i = 0; i < pictures; i++)
                put(op, u"SceneRainLightningTextures", &make(u"Engine.Texture2D"));
            return op;
        }
        void press(Sky& s, ScriptObject& op, int32_t input)
        {
            for (int32_t i = 0; i < 3; i++)
                at(op, u"InputLinks", i).Get<bool>(u"bHasImpulse") = i == input;
            yes(op, u"bCallHandler") = true, named(op, u"HandlerName") = {}; // whoever tells its targets finds the name of their function
            Expect(ActivateGameStep(machine, s.p().state, op, kToggle) && !at(op, u"OutputLinks", 0).Get<bool>(u"bHasImpulse") && !(named(op, u"HandlerName") == ScriptName{}), "  (the step was there, and leads nowhere)");
        }
        auto lightning(Sky& s) -> ScriptObject* { return in(*s.effects, u"SceneRainLightning"); }
        auto tick(Sky& s, float seconds)
        {
            real(*s.p().info, u"RealTimeSeconds") += seconds, real(*s.p().info, u"TimeSeconds") += seconds;
            TickLightning(machine, s.p().state, *lightning(s), seconds);
        }
        // The numbers that come next are such: each is larger than the first of its pair and at most the second
        void next(std::initializer_list<std::pair<float, float>> wanted)
        {
            for (uint32_t seed = 1; seed < 10'000'000; seed++)
            {
                RandomNumbers trial(seed);
                bool fits = true;
                for (const auto& [low, high] : wanted)
                    if (const float x = float(trial.Next()) / 32767; !(x > low && x <= high))
                        fits = false;
                if (fits)
                {
                    machine.random = RandomNumbers(seed);
                    return;
                }
            }
            throw ScriptError("the test wants numbers that do not come");
        }
        auto close(float a, float b) { return std::fabs(a - b) < 0.001f; }
        auto bolts(Sky& s) { return list(*s.rain, u"Components").count; }
        auto bolt(Sky& s, int32_t i = 0) -> ScriptObject& { return *ObjectIn(machine, *s.rain, u"Components", i); }
        auto number(ScriptObject& paint, const char16_t* called) -> float
        {
            for (int32_t i = 0; i < list(paint, u"ScalarParameterValues").count; i++)
                if (const Members one = at(paint, u"ScalarParameterValues", i); one.Get<ScriptName>(u"ParameterName") == name(called))
                    return one.Get<float>(u"ParameterValue");
            return -1;
        }
        static constexpr float kNever = -1, kAll = 1; // bounds of numbers that may be any

        void Switching()
        {
            Sky s = sky();
            ScriptObject& op = toggle();
            Inside(machine, op, u"SceneRainLightningSettings").Get<float>(u"LightningDelayDuration") = 7;
            place(s, { 1000, 0, 500 }, { 200, 100, 320 }, 3), press(s, op, 2);
            Expect(!lightning(s), "none can strike before it began");
            press(s, op, 0);
            ScriptObject& one = *lightning(s);
            Expect(yes(one, u"bEnabled") && real(one, u"LightningDelayDuration") == 7 && real(one, u"StartTime") == 10 && in(one, u"RainActor") == s.rain && in(one, u"LightningChain") == usual_chain && count(*s.effects, u"EnabledEffectsMask") == 2,
                   "a script lets lightning begin");
            const Members where = at(one, u"LightningVolumes", 0);
            Expect(list(one, u"LightningVolumes").count == 1 && where.Get<Corner>(u"Position").high == Vector{ 1200, 100, 820 } && where.Get<Corner>(u"Position").low == Vector{ 800, -100, 180 } && where.Get<float>(u"BoltAnimTime") == 3,
                   "where bolts can be");
            Expect(list(one, u"BoltTextures").count == 2 && ObjectIn(machine, one, u"BoltTextures", 1) == ObjectIn(machine, op, u"SceneRainLightningTextures", 1) && !in(one, u"SoundFlash1") && !list(one, u"Lights").count, "with the step's pictures");
            press(s, op, 2), press(s, op, 2);
            Expect(count(one, u"ForceLightning") == 4, "each time that it has to strike");
            ShowPicture(machine, s.p().state, *s.pictures, usual_chain, 0, false, false, 0);
            const bool shown = shows(s, usual_chain);
            press(s, op, 1);
            Expect(shown && !shows(s, usual_chain) && !lightning(s) && !yes(one, u"bEnabled") && !in(one, u"RainActor") && count(*s.effects, u"EnabledEffectsMask") == 0, "and lets it end");
            press(s, op, 1), ForceLightning(machine, one);
            Expect(count(one, u"ForceLightning") == 4, "what ended strikes no more");

            // with lamps
            ScriptObject &post = lamp({ 5, 6 }), &other = lamp({ 7 }), &empty = toggle(0);
            Inside(machine, empty, u"SceneRainLightningSettings").Get<float>(u"LightsIntensity") = 20;
            ScriptObject* const cue = in(empty, u"SceneRainLightningSound") = &make(u"Engine.SoundCue");
            put(empty, u"Targets", nullptr), put(empty, u"Targets", s.mind), put(empty, u"Targets", &post), put(empty, u"Targets", &other), press(s, empty, 0);
            ScriptObject& two = *lightning(s);
            const auto usual = [&](int32_t i) { return reinterpret_cast<float*>(list(two, u"OriginalLightIntensity").data)[i]; };
            Expect(&two != &one && in(two, u"LightningChain") == lit_chain && in(two, u"SoundFlash1") == cue && list(two, u"Lights").count == 3 && list(two, u"OriginalLightIntensity").count == 3 && usual(0) == 20 && usual(2) == 20,
                   "the lights of lamps flash as bright as the step says");
            Expect(real(light_of(post), u"Brightness") == 0 && real(light_of(post, 1), u"Brightness") == 0 && real(light_of(other), u"Brightness") == 0 && ObjectIn(machine, two, u"Lights", 1) == &light_of(post, 1), "and are dark until then");
            Expect(fails([&] { StartLightning(machine, s.p().state, *s.effects, {}, nullptr, 0, { nullptr }); }, "not there"), "a light that is not there");
            in(place(s, {}, {}), u"BrushComponent") = nullptr;
            Expect(fails([&] { press(s, op, 0); }, "without a shape"), "a place without a shape");
            in(*s.p().info, u"Game") = nullptr;
            Expect(fails([&] { press(s, op, 0); }, ""), "a level without effects");
        }

        void Deciding()
        {
            Sky s = sky();
            press(s, toggle(), 0);
            ScriptObject& one = *lightning(s);
            const auto strikes = [&] { return yes(one, u"bLightningStrikes"); };
            real(one, u"LightningDelayDuration") = 2, real(one, u"LightingStartTime") = 10;
            next({ { 0.95f, kAll }, { 0.6f, kAll } }), tick(s, 1); // 11
            Expect(!strikes() && !yes(one, u"bLightningShouldStrike") && real(one, u"TickTime") == 11 && real(one, u"DeltaTime") == 1, "it waits");
            next({ { 0.95f, kAll }, { 0.6f, kAll } }), tick(s, 2.5f); // 13.5: longer than striking and waiting take
            Expect(strikes() && yes(one, u"bLightningShouldStrike") && real(one, u"LightingStartTime") == 13.5f && shows(s, usual_chain), "then it may strike for a time");
            next({ { 0.8f, 0.9f }, { 0.6f, kAll } }), tick(s, 0.1f);
            const bool seldom = !strikes();
            next({ { 0.95f, kAll }, { kNever, 0.5f } }), tick(s, 0.1f);
            Expect(seldom && !strikes() && yes(one, u"bLightningShouldStrike"), "but in few of the frames");
            next({ { kNever, 0.75f }, { 0.95f, kAll }, { 0.6f, kAll } }), tick(s, 1);
            Expect(strikes() && yes(one, u"bLightningShouldStrike"), "after that time it may go on");
            next({ { 0.8f, kAll }, { kNever, 0.5f } }), tick(s, 0.1f);
            Expect(strikes() && !yes(one, u"bLightningShouldStrike"), "or wait again, and is then as it was");
            next({ { 0.95f, kAll }, { 0.6f, kAll } }), tick(s, 0.1f);
            const bool waits = !strikes();
            ForceLightning(machine, one), tick(s, 0.1f);
            const bool forced = strikes() && count(one, u"ForceLightning") == 1;
            tick(s, 0.1f);
            Expect(waits && forced && !strikes() && count(one, u"ForceLightning") == 0, "one that is forced strikes in a frame and not in the next");
            yes(one, u"bEnabled") = false, real(one, u"DeltaTime") = 9, tick(s, 0.1f);
            const bool still = real(one, u"DeltaTime") == 9;
            count(one, u"ForceLightning") = 1, tick(s, 0.1f);
            Expect(still && real(one, u"DeltaTime") == 0.1f && count(one, u"ForceLightning") == 0, "what was forced before it ended still comes");
        }

        void Flashing()
        {
            Sky s = sky();
            ScriptObject &op = toggle(), &post = lamp({ 0, 0, 0 });
            Inside(machine, op, u"SceneRainLightningSettings").Get<float>(u"LightsIntensity") = 10;
            ScriptObject& thunder = *(in(op, u"SceneRainLightningSound") = &make(u"Engine.SoundCue"));
            real(thunder, u"MaxAudibleDistance") = 5000, put(op, u"Targets", &post), press(s, op, 0);
            ScriptObject &one = *lightning(s), &light = light_of(post), &last = light_of(post, 2);
            const auto bright = [&](ScriptObject& of) { return real(of, u"Brightness"); };
            const auto numbers = [&](uint32_t seed) { machine.random = RandomNumbers(seed); };
            numbers(5), ForceLightning(machine, one), tick(s, 0.1f);
            RandomNumbers same(5);
            const float a = 10 * (0.7f + 0.3f * float(same.Next()) / 32767), b = 10 * (0.7f + 0.3f * float(same.Next()) / 32767);
            Expect(close(bright(light), a) && close(bright(light_of(post, 1)), b) && a != b && yes(light, u"bNeedsReattach") && shows(s, lit_chain) && !shows(s, usual_chain), "lamps flash, each a little less than it could");
            Expect(in(*s.mind, u"Heard") == in(op, u"SceneRainLightningSound"), "it thunders");
            yes(light, u"bNeedsReattach") = false, tick(s, 0.1f);
            Expect(close(bright(light), a) && !yes(light, u"bNeedsReattach") && shows(s, lit_chain) && close(real(one, u"LightsUpdateDuration"), 0.1f), "a moment later nothing has changed");
            yes(one, u"bEnabled") = false, count(one, u"ForceLightning") = 1, tick(s, 0.1f);
            Expect(close(bright(light), a - 12.5f * 0.2f) && yes(light, u"bNeedsReattach") && !shows(s, lit_chain) && real(one, u"LightsUpdateDuration") == 0, "then they lose their light");
            count(one, u"ForceLightning") = 1, tick(s, 5);
            Expect(bright(light) == 0, "until they are dark");
            reinterpret_cast<ScriptObject**>(list(one, u"Lights").data)[0] = nullptr, yes(one, u"bEnabled") = true, numbers(5), ForceLightning(machine, one), tick(s, 0.1f);
            Expect(list(one, u"Lights").count == 2 && ObjectIn(machine, one, u"Lights", 1) == &last && close(bright(last), b), "one that is gone leaves the list");
            list(one, u"OriginalLightIntensity").count = 1, count(one, u"ForceLightning") = 2;
            Expect(fails([&] { tick(s, 0.1f); }, "not known"), "a light of which too little is known");
            list(one, u"OriginalLightIntensity").count = 3, count(one, u"ForceLightning") = 2, in(*s.p().info, u"Game") = nullptr;
            tick(s, 0.1f);
            Expect(bright(last) > 0, "nobody hears thunder without a game");
            put(*s.p().state.engine, u"GamePlayers", nullptr), list(*s.p().state.engine, u"GamePlayers").count = 0, real(last, u"Brightness") = 3;
            count(one, u"ForceLightning") = 2, tick(s, 0.1f), tick(s, 1);
            Expect(bright(last) == 3 && !count(one, u"ForceLightning"), "or sees it without a screen");
            StopLightning(machine, s.p().state, *s.effects);
            Expect(!yes(one, u"bEnabled"), "and it ends there too");
        }

        void Bolts()
        {
            Sky s = sky();
            const float now = 20;
            const auto strike = [&](ScriptObject& one, std::initializer_list<std::pair<float, float>> numbers) {
                next(numbers), real(*s.p().info, u"RealTimeSeconds") = now, count(one, u"ForceLightning") = 2, tick(s, 0);
            };
            ScriptObject& op = toggle();
            press(s, op, 0), strike(*lightning(s), { { kNever, kAll } });
            Expect(bolts(s) == 0, "no bolts without places for them");
            press(s, op, 1);
            place(s, { 9000, 0, 500 }, { 200, 100, 320 }, 2), place(s, { 1000, 0, 500 }, { 200, 100, 320 }), press(s, op, 0);
            ScriptObject& one = *lightning(s);
            strike(one, { { 0.6f, kAll }, { 0.5f, 0.501f } });
            // at 20 seconds: 2.75 and 21.5 go from 0 to 1 and back in two seconds
            ScriptObject& first = bolt(s);
            Expect(bolts(s) == 1 && close(vector(first, u"Translation").x, 1200 - 400 * 0.75f) && close(vector(first, u"Translation").y, 100 - 200 * 0.5f) && vector(first, u"Translation").z == 820 && close(real(first, u"Scale"), 4), "a bolt in the nearest place, as large as that is high");
            Expect(yes(first, u"bEffectInProgress") && real(first, u"EffectStartTime") == 20 && close(real(first, u"EffectDuration"), 1) && in(first, u"Owner") == s.rain, "for a time");
            ScriptObject& paint = *in(first, u"BoltMaterialInstance");
            const auto painted = [&](ScriptObject& of) { return at(*in(of, u"BoltMaterialInstance"), u"TextureParameterValues", 0); };
            Expect(in(paint, u"Parent") == bolt_paint && ObjectIn(machine, first, u"Materials", 0) == &paint && in(first, u"BoltTexture") == ObjectIn(machine, op, u"SceneRainLightningTextures", 1) &&
                       painted(first).Get<ScriptObject*>(u"ParameterValue") == in(first, u"BoltTexture") && painted(first).Get<ScriptName>(u"ParameterName") == name(u"Texture"),
                   "with the next picture on a material of its own");
            strike(one, { { kNever, 0.5f }, { 0.5f, 0.501f } });
            ScriptObject& second = bolt(s, 1);
            Expect(bolts(s) == 2 && close(vector(second, u"Translation").x, 9200 - 400 * 0.75f) && close(real(second, u"EffectDuration"), 2) && in(second, u"BoltTexture") == ObjectIn(machine, op, u"SceneRainLightningTextures", 0),
                   "another beside it, in the place that was the nearest before");
            look(s, { 9000, 0, 500 }), strike(one, { { kNever, 0.5f }, { kNever, kAll } });
            Expect(bolts(s) == 3 && close(vector(bolt(s, 2), u"Translation").x, 9200 - 400 * 0.75f), "or the nearest, if there was none");

            // Those that are over
            yes(first, u"bEffectInProgress") = yes(second, u"bEffectInProgress") = false, yes(first, u"bNeedsUpdateTransform") = false, real(*s.p().info, u"RealTimeSeconds") = now;
            strike(one, { { 0.6f, kAll }, { 0.9f, kAll } });
            Expect(bolts(s) == 2 && &bolt(s) == &first && yes(first, u"bEffectInProgress") && yes(first, u"bNeedsUpdateTransform") && close(vector(first, u"Translation").x, 9200 - 400 * 0.75f) && in(first, u"BoltMaterialInstance") == &paint && !in(second, u"Owner"),
                   "one that is over is used again, and a second one goes");

            // Each frame of one
            const auto after = [&](float t) { real(*s.p().info, u"RealTimeSeconds") = t, TickBolt(machine, s.p().state, first); };
            real(first, u"EffectDuration") = 2, after(20.5f);
            Expect(close(number(paint, u"Intensity"), 0.75f) && close(number(paint, u"VMask"), 0.25f) && yes(first, u"bEffectInProgress"), "it runs down and grows dim");
            after(0);
            Expect(number(paint, u"Intensity") == 0 && number(paint, u"VMask") == 0 && yes(first, u"bEffectInProgress"), "at the very beginning it is not seen");
            after(23);
            Expect(number(paint, u"Intensity") == 0 && number(paint, u"VMask") == 1 && !yes(first, u"bEffectInProgress"), "until it is over");
            after(20.5f);
            Expect(number(paint, u"VMask") == 1, "then nothing changes");
            in(first, u"BoltMaterialInstance") = nullptr, yes(first, u"bEffectInProgress") = true;
            Expect(fails([&] { after(21); }, "without a material"), "one without a material");

            // From where it is seen
            ScriptObject& still = make(u"Engine.Actor");
            vector(still, u"Location") = { 1000, 0, 500 }, in(*s.rain, u"TargetCamera") = &still;
            const auto nearest = [&](const char* what, bool first_place) {
                put(*s.rain, u"Components", nullptr), list(*s.rain, u"Components").count = 0, strike(one, { { 0.6f, kAll }, { kNever, kAll } });
                Expect(bolts(s) == 1 && close(vector(bolt(s), u"Translation").x, (first_place ? 9200 : 1200) - 400 * 0.75f), what);
            };
            nearest("the rain has a camera of its own", false);
            in(*s.rain, u"TargetCamera") = nullptr, nearest("or it is seen as the player sees", true);
            ScriptObject& film = make(u"Engine.CameraActor");
            vector(film, u"Location") = { 1000, 0, 500 }, Inside(machine, *s.camera, u"ViewTarget").Get<ScriptObject*>(u"Target") = &film;
            nearest("or as the camera of a film", false);
            // 3 metres to the side of one are further than 1.5 above the other
            vector(film, u"Location") = { 5000, 0, 500 }, in(*s.rain, u"TargetCamera") = nullptr;
            Members apart = at(one, u"LightningVolumes", 0);
            apart.Get<Corner>(u"Position") = { { 5100, 500, 600 }, { 4900, 400, 400 } }, at(one, u"LightningVolumes", 1).Get<Corner>(u"Position") = { { 5100, 100, 1000 }, { 4900, -100, 800 } };
            strike(one, { { 0.6f, kAll }, { kNever, kAll } });
            Expect(vector(bolt(s, bolts(s) - 1), u"Translation").z == 1000, "how far a place is counts in all directions");

            count(one, u"LastBoltTexture") = -6;
            Expect(fails([&] { strike(one, { { kNever, kAll } }); }, "without a picture"), "a picture before the first");
            list(one, u"BoltTextures").count = 0;
            Expect(fails([&] { strike(one, { { kNever, kAll } }); }, "without a picture"), "or none");
            Inside(machine, *s.camera, u"ViewTarget").Get<ScriptObject*>(u"Target") = nullptr, in(*s.mind, u"PlayerCamera") = nullptr;
            Expect(fails([&] { strike(one, { { kNever, kAll } }); }, "without a camera"), "a player without a camera");
            in(*ObjectIn(machine, *s.p().state.engine, u"GamePlayers", 0), u"Actor") = nullptr;
            Expect(fails([&] { strike(one, { { kNever, kAll } }); }, "nobody sees"), "or no player");
            in(one, u"RainActor") = nullptr, strike(one, { { kNever, kAll } });
            Expect(yes(one, u"bLightningStrikes"), "without rain there are no bolts");
        }

        void Ending()
        {
            Sky s = sky();
            press(s, toggle(), 0);
            ScriptObject& kept = make(u"Engine.StaticMeshComponent");
            put(*s.rain, u"Components", &kept);
            for (int i = 0; i < 4; i++)
                AttachToActor(machine, s.p().state, *s.rain, &make(u"SHGame.SHFxLightningBoltComponent"));
            StopLightning(machine, s.p().state, *s.effects);
            Expect(bolts(s) == 3 && &bolt(s) == &kept, "at the end every second bolt goes, as in the original");
            count(*s.effects, u"EnabledEffectsMask") = 5, in(*s.effects, u"SceneRainLightning") = &make(u"SHGame.SHFxSceneRainLightning"), yes(*lightning(s), u"bEnabled") = true;
            ScriptObject& unknown = *lightning(s);
            StopLightning(machine, s.p().state, *s.effects);
            Expect(yes(unknown, u"bEnabled") && !lightning(s) && count(*s.effects, u"EnabledEffectsMask") == 5, "one that never began is forgotten");
        }

        // ---- Sounds for each strength ----

        auto grades(Sky& s, bool with_owner = true) -> ScriptObject&
        {
            ScriptObject& one = make(u"SHGame.SHGradedAudioComponent");
            in(one, u"Owner") = with_owner ? s.p().person : nullptr;
            float until = 0;
            for (int i = 1; i <= 3; i++)
            {
                const Members grade = more(one, u"Grades");
                grade.Get<float>(u"GradeValue") = until += 0.3f, grade.Get<float>(u"Volume") = 0.5f * float(i), grade.Get<float>(u"Pitch") = 1 + 0.1f * float(i);
                grade.Get<ScriptObject*>(u"SoundCue") = &make(u"Engine.SoundCue");
            }
            for (const char16_t* which : { u"ActualGrade", u"LastGrade" })
                Inside(machine, one, which).Get<int32_t>(u"GradeIndex") = -1;
            return one;
        }
        void Sounds()
        {
            Sky s = sky();
            EngineState& state = s.p().state;
            ScriptObject& one = grades(s);
            const Members now = Inside(machine, one, u"ActualGrade"), last = Inside(machine, one, u"LastGrade");
            const auto sound = [&](const Members& of) { return of.Get<ScriptObject*>(u"Sound"); };
            const auto cue = [&](int32_t i) { return at(one, u"Grades", i).Get<ScriptObject*>(u"SoundCue"); };
            ChangeGrade(machine, state, one, -3, 1);
            const bool low = real(one, u"CurrentGradeValue") == 0;
            ChangeGrade(machine, state, one, 7, 1);
            const bool high = real(one, u"CurrentGradeValue") == 1;
            PlayGrades(machine, state, one, 0);
            Expect(low && high && !sound(now) && !yes(one, u"bIsPlaying"), "a strength that has no sound");
            ChangeGrade(machine, state, one, 0.2f, 1);
            Expect(!sound(now), "it is silent until it is to be heard");
            PlayGrades(machine, state, one, 0);
            ScriptObject& first = *sound(now);
            Expect(yes(one, u"bIsPlaying") && in(first, u"SoundCue") == cue(0) && real(first, u"VolumeMultiplier") == 0.5f && real(first, u"PitchMultiplier") == 1.1f && now.Get<int32_t>(u"GradeIndex") == 0 && now.Get<float>(u"RemainingBlendTime") == 0 && yes(first, u"bWasPlaying"),
                   "the sound for a strength, as loud and high as it says");
            Expect(in(first, u"Owner") == s.p().person && yes(first, u"bUseOwnerLocation") && yes(first, u"bAllowSpatialization") && yes(first, u"bAutoDestroy") && !yes(first, u"bStopWhenOwnerDestroyed"), "at whoever makes it");
            PlayGrades(machine, state, one, 5), ChangeGrade(machine, state, one, 0.25f, 1);
            Expect(sound(now) == &first && now.Get<float>(u"RemainingBlendTime") == 0 && !sound(last), "the same goes on for a strength that is near");
            ChangeGrade(machine, state, one, 0.5f, 2);
            ScriptObject& second = *sound(now);
            Expect(&second != &first && in(second, u"SoundCue") == cue(1) && real(second, u"VolumeMultiplier") == 0 && now.Get<float>(u"FinalBlendVolume") == 1 && now.Get<float>(u"RemainingBlendTime") == 2 && sound(last) == &first &&
                       last.Get<float>(u"FinalBlendVolume") == 0 && last.Get<float>(u"RemainingBlendTime") == 2 && last.Get<bool>(u"bFadeOutAnhdStop") && !yes(first, u"bFinished"),
                   "another strength has another sound, which comes as the first goes");
            TickGrades(machine, state, one, 0.5f);
            Expect(close(real(second, u"VolumeMultiplier"), 0.25f) && close(real(first, u"VolumeMultiplier"), 0.375f) && now.Get<float>(u"RemainingBlendTime") == 1.5f, "one grows louder, the other softer");
            TickGrades(machine, state, one, 1.6f);
            Expect(real(second, u"VolumeMultiplier") == 1 && real(first, u"VolumeMultiplier") == 0 && yes(first, u"bFinished") && !yes(second, u"bFinished") && !last.Get<bool>(u"bFadeOutAnhdStop") && last.Get<float>(u"RemainingBlendTime") == 0, "until only that one is heard");
            TickGrades(machine, state, one, 1);
            ChangeGrade(machine, state, one, 0.85f, 1);
            ChangeGrade(machine, state, one, 0.1f, 0);
            Expect(yes(second, u"bFinished") && in(*sound(now), u"SoundCue") == cue(0) && real(*sound(now), u"VolumeMultiplier") == 0.5f && sound(last) && in(*sound(last), u"SoundCue") == cue(2) && yes(*sound(last), u"bFinished"), "without time, one stops as the other starts");
            ChangeGrade(machine, state, one, 0.95f, 1);
            Expect(real(one, u"CurrentGradeValue") == 0.95f && now.Get<int32_t>(u"GradeIndex") == 0, "above all of them the last one stays");

            ScriptObject& slow = grades(s);
            PlayGrades(machine, state, slow, 4);
            const Members rising = Inside(machine, slow, u"ActualGrade");
            Expect(real(*sound(rising), u"VolumeMultiplier") == 0 && rising.Get<float>(u"RemainingBlendTime") == 4 && rising.Get<float>(u"FinalBlendVolume") == 0.5f, "the first can take its time too");
            ScriptObject& silent = grades(s);
            at(silent, u"Grades", 0).Get<ScriptObject*>(u"SoundCue") = nullptr, PlayGrades(machine, state, silent, 1), TickGrades(machine, state, silent, 0.5f);
            Expect(yes(silent, u"bIsPlaying") && !sound(Inside(machine, silent, u"ActualGrade")) && Inside(machine, silent, u"ActualGrade").Get<float>(u"RemainingBlendTime") == 1, "a grade can be silent");
            Expect(fails([&] { PlayGrades(machine, state, grades(s, false), 1); }, "without an actor"), "somebody has to make the sound");
            yes(*state.engine, u"bUseSound") = false;
            ScriptObject& off = grades(s);
            PlayGrades(machine, state, off, 1);
            Expect(yes(off, u"bIsPlaying") && Inside(machine, off, u"ActualGrade").Get<int32_t>(u"GradeIndex") == -1, "without sound there is none");
        }

        void Wind()
        {
            Sky s = sky();
            EngineState& state = s.p().state;
            const auto sounding = [&](bool at_once) -> ScriptObject& {
                ScriptObject& one = make(u"SHGame.SHDynamicWindSound");
                yes(one, u"bImmediateMode") = at_once, state.levels[0].actors.push_back(&one);
                return *(in(one, u"GradeAudioComponent") = &grades(s));
            };
            ScriptObject &a = sounding(false), &b = sounding(true), &like = make(u"SHGame.SHFxSceneWind");
            const Members wanted = Inside(machine, like, u"DesiredState"), now = Inside(machine, *s.wind, u"DesiredState"), asked = Inside(machine, *s.wind, u"LastDesiredStateRequest");
            wanted.Get<float>(u"WindStrength") = 0.5f, wanted.Inside(u"Blends").Get<float>(u"BlendInDuration") = 3, wanted.Inside(u"Blends").Get<float>(u"BlendOutDuration") = 4;
            StopWind(machine, state, *s.effects);
            Expect(now.Get<float>(u"WindStrength") == 0 && !yes(a, u"bIsPlaying"), "wind that did not begin does not end");
            StartWind(machine, state, *s.effects, wanted);
            Expect(yes(*s.wind, u"bEffectEnabled") && now.Get<float>(u"WindStrength") == 0.5f && asked.Get<float>(u"WindStrength") == 0.5f && now.Inside(u"Blends").Get<float>(u"BlendOutDuration") == 4 && real(*s.wind, u"CurrentTransitionStartTime") == 30 &&
                       real(*s.wind, u"TransitionBlendDuration") == 3,
                   "the wind of a level's weather comes");
            const auto left = [&](ScriptObject& of) { return Inside(machine, of, u"ActualGrade").Get<float>(u"RemainingBlendTime"); };
            const auto grade = [&](ScriptObject& of) { return Inside(machine, of, u"ActualGrade").Get<int32_t>(u"GradeIndex"); };
            Expect(yes(a, u"bIsPlaying") && yes(b, u"bIsPlaying") && grade(a) == 1 && grade(b) == 1 && left(a) == 3 && left(b) == 0, "and is heard, by some at once");
            real(*s.p().info, u"TimeSeconds") = 40, wanted.Get<float>(u"WindStrength") = 0.8f, wanted.Inside(u"Blends").Get<float>(u"BlendInDuration") = 5, StartWind(machine, state, *s.effects, wanted);
            Expect(grade(a) == 2 && left(a) == 5 && real(*s.wind, u"CurrentTransitionStartTime") == 40 && real(*s.wind, u"TransitionBlendDuration") == 5, "it can change");
            real(*s.effects, u"DefaultWindStrength") = 0.1f, StopWind(machine, state, *s.effects);
            Expect(!yes(*s.wind, u"bEffectEnabled") && now.Get<float>(u"WindStrength") == 0.1f && asked.Get<float>(u"WindStrength") == 0.8f && grade(a) == 0 && grade(b) == 0 && left(a) == 5, "and end: then it is as usual");
            in(*state.levels[0].actors.back(), u"GradeAudioComponent") = nullptr;
            Expect(fails([&] { StartWind(machine, state, *s.effects, wanted); }, "without its sounds"), "one that has no sounds");
            in(*s.effects, u"SceneWindEffect") = nullptr;
            Expect(fails([&] { StopWind(machine, state, *s.effects); }, "no wind"), "effects without wind");
        }

        // As a script calls them
        void Called()
        {
            Sky s = sky();
            RegisterLightning(machine, s.p().state);
            ScriptObject &one = make(u"SHGame.SHFxSceneRainLightning"), &light = make(u"Engine.PointLightComponent"), &bolt = make(u"SHGame.SHFxLightningBoltComponent"), &cue = make(u"Engine.SoundCue");
            real(light, u"Brightness") = 6;
            const auto call = [&](ScriptObject& of, const char16_t* called, auto... given) {
                const ScriptFunction& f = *machine.FindFunction(of, name(called));
                alignas(8) std::byte block[64]{}, result[8]{};
                size_t i = 0;
                ((std::memcpy(block + f.parameters[i++]->offset, &given, sizeof given)), ...);
                machine.Call(of, f, block, f.result ? result : nullptr);
                return result[0] != std::byte{};
            };
            call(one, u"EnableLightning", s.effects, 4.0f);
            Expect(yes(one, u"bEnabled") && real(one, u"LightningDelayDuration") == 4 && in(one, u"RainActor") == s.rain, "scripts begin it");
            put(*s.rain, u"Components", &light), call(one, u"SetAffectedLights", list(*s.rain, u"Components")), call(one, u"SetBoltTextureArray", list(*s.rain, u"Components")), call(one, u"SetSoundCue", &cue), call(one, u"ForceDoLightning");
            Expect(ObjectIn(machine, one, u"Lights", 0) == &light && real(light, u"Brightness") == 0 && ObjectIn(machine, one, u"BoltTextures", 0) == &light && in(one, u"SoundFlash1") == &cue && count(one, u"ForceLightning") == 2, "give it what it needs");
            call(one, u"SetSoundCue", static_cast<ScriptObject*>(nullptr)), call(one, u"DisableLightning");
            Expect(in(one, u"SoundFlash1") == &cue && !yes(one, u"bEnabled"), "and end it");
            Expect(fails([&] { call(one, u"EnableLightning", static_cast<ScriptObject*>(nullptr), 4.0f); }, "without the effects"), "for the effects of a picture");
            call(bolt, u"EnableEffect", 2.0f);
            const bool seen = yes(bolt, u"bEffectInProgress") && real(bolt, u"EffectDuration") == 2;
            call(bolt, u"EnableEffect", 9.0f);
            Expect(seen && real(bolt, u"EffectDuration") == 2, "a bolt that is seen does not begin anew");
            const bool goes_on = call(bolt, u"IsEffectInProgress");
            real(*s.p().info, u"RealTimeSeconds") = 50, call(bolt, u"UpdateEffect");
            Expect(goes_on && !yes(bolt, u"bEffectInProgress") && !call(bolt, u"IsEffectInProgress"), "and ends");
        }

        // ---- Rain ----

        // Rain as this title makes it: a camera that looks down, curtains, and a lens that gets wet
        struct Made
        {
            ScriptObject *depth, *curtains, *lens, *drop, *system;
        };
        Made cloud(Sky& s)
        {
            ScriptObject& like = *machine.DefaultObject(kind(u"SHGame.SHSceneRainActor"));
            const auto part = [&](const char16_t* cls, const char16_t* field) {
                ScriptObject& one = make(cls);
                in(one, u"Outer") = &like, in(like, field) = &one, named(one, u"Name") = name(field);
                return &one;
            };
            Made all{ part(u"Engine.SceneCaptureDepthComponent", u"DepthCaptureComponent"), part(u"SHGame.SHFxSceneRainSurfaceComponent", u"RainSurfacesComponent"), part(u"SHGame.WetLensCameraComponent", u"WetLensComponent"),
                      part(u"Engine.StaticMeshComponent", u"SplashMeshComponent"), &make(u"Engine.ParticleSystem") };
            list(like, u"Components").count = 0;
            for (ScriptObject* const one : { all.depth, all.curtains, all.lens })
                put(like, u"Components", one);
            ScriptObject &depth = *all.depth, &curtains = *all.curtains;
            for (const char16_t* flag : { u"bEnabled", u"bUpdateMatrices", u"bUseOrthogonalProjection" })
                yes(depth, flag) = true;
            real(depth, u"FrameRate") = 1, real(depth, u"NearPlane") = 10, real(depth, u"FarPlane") = 1010, count(depth, u"FrustumSize") = 1000, vector(depth, u"Translation") = { 0, 0, 500 };
            real(curtains, u"sizecoeff") = 1, real(curtains, u"Scale") = 1, vector(curtains, u"Scale3D") = { 1, 1, 1 };
            s.p().state.meshes[in(curtains, u"RainPlane") = &make(u"Engine.StaticMesh")].can_be_drawn = true;
            in(curtains, u"SceneRainMat") = &make(u"Engine.MaterialInterface"), in(curtains, u"SceneRainVMat") = &make(u"Engine.MaterialInterface");
            Field<std::u16string>(machine, *all.lens, u"WetLensPostProcessName") = u"Wet";
            in(like, u"SplashComponent") = &make(u"SHGame.InstancedComponent"), in(like, u"NearCameraRainParticleSystemTemplate") = all.system;
            count(like, u"NumSplashes") = 3, real(like, u"TEMP_SplashScale") = 2, yes(like, u"bMovable") = true, real(like, u"DrawScale") = 1, vector(like, u"DrawScale3D") = { 1, 1, 1 };
            Person& p = s.p();
            p.state.scene = 1, makes_effects(p), in(*s.effects, u"Outer") = s.game, in(*s.effects, u"SceneRainEffect") = nullptr;
            Inside(machine, *s.camera, u"CameraCache").Inside(u"POV").Get<float>(u"FOV") = 90.7f;
            return all;
        }
        auto plane(ScriptObject& op, uint8_t way, float along, float sheltered = 0, bool in_fog = false) -> Members
        {
            const Members one = more(op, u"SceneRainPlanes");
            one.Get<uint8_t>(u"Orientation") = way, one.Get<float>(u"RelativeFrustumPosition") = along, one.Get<float>(u"OcclusionIntensity") = sheltered, one.Get<bool>(u"AffectedByCameraFogVolumes") = in_fog;
            one.Get<float>(u"Intensity") = 0.6f, one.Get<float>(u"Opacity") = 0.7f, one.Get<ScriptObject*>(u"TextureParameter") = &make(u"Engine.Texture2D");
            return one;
        }
        auto rain_of(Sky& s) -> ScriptObject*& { return in(*s.effects, u"SceneRainEffect"); }
        auto wished(ScriptObject& rain) { return Inside(machine, rain, u"DesiredState"); }
        auto sounding(Sky& s, const char16_t* cls) -> ScriptObject&
        {
            ScriptObject& one = make(cls);
            s.p().state.levels[0].actors.push_back(&one);
            return *(in(one, u"GradeAudioComponent") = &grades(s));
        }
        static auto grade_of(ScriptMachine& m, ScriptObject& sounds) { return Inside(m, sounds, u"ActualGrade").Get<int32_t>(u"GradeIndex"); }

        void Raining()
        {
            Sky s = sky();
            EngineState& state = s.p().state;
            const Made like = cloud(s);
            ScriptObject &op = make(u"SHGame.SeqAct_ToggleSceneRain"), &wind = sounding(s, u"SHGame.SHDynamicWindSound"), &patter = sounding(s, u"SHGame.SHDynamicRainSound"), &thunder = sounding(s, u"SHGame.SHDynamicThunderSound");
            for (int i = 0; i < 3; i++)
                more(op, u"InputLinks");
            more(op, u"OutputLinks");
            plane(op, 0, 0.5f, 0.3f), plane(op, 1, 1, 0, true);
            ScriptObject& own = *(plane(op, 2, -1).Get<ScriptObject*>(u"RainMaterialInstance") = &make(u"Engine.MaterialInstanceConstant"));
            real(op, u"SceneRainBlendInTime") = 4, real(op, u"SceneRainBlendOutTime") = 6;
            ScriptObject &fog = make(u"SHGame.SHCameraFogVolume"), &roof = make(u"SHGame.SHRainOcclusionActor"), &shape = *(in(fog, u"BrushComponent") = &make(u"Engine.StaticMeshComponent")), &view = make(u"Engine.CameraActor");
            Inside(machine, shape, u"Bounds").Get<Vector>(u"Origin") = { 100, 200, 300 }, Inside(machine, shape, u"Bounds").Get<Vector>(u"BoxExtent") = { 10, 20, 30 };
            real(fog, u"BlendSpeed") = 3, real(fog, u"MaximumRadialFogIntensity") = 5, yes(fog, u"UseRadialFogIntensity") = true, state.levels[0].actors.push_back(&fog);
            yes(roof, u"bHidden") = true, put(*s.effects, u"SHRainOcclusionActors", nullptr), put(*s.effects, u"SHRainOcclusionActors", &roof), put(op, u"Targets", &view);

            press(s, op, 0);
            Expect(rain_of(s), "a script lets it rain");
            ScriptObject &rain = *rain_of(s), &depth = *in(rain, u"DepthCaptureComponent"), &curtains = *in(rain, u"RainSurfacesComponent"), &lens = *in(rain, u"WetLensComponent");
            Expect(&depth != like.depth && in(depth, u"Outer") == &rain && in(depth, u"Owner") == &rain && yes(depth, u"bAttached") && named(depth, u"TemplateName") == ScriptName{} && ObjectIn(machine, rain, u"Components", 0) == &depth &&
                       ObjectIn(machine, rain, u"Components", 1) == &curtains && !yes(*like.depth, u"bAttached") && real(depth, u"FarPlane") == 1010,
                   "each rain has parts of its own");
            Expect(in(rain, u"TargetCamera") == &view && in(op, u"LinkedCamera") == &view, "it is seen by the camera that the step says");
            // The camera under the clouds
            const Matrix &shown = Field<Matrix>(machine, depth, u"ProjMatrix"), &from = Field<Matrix>(machine, depth, u"ViewMatrix");
            const auto seen = [&](const Vector& at, int k) { return at.x * from.m[0][k] + at.y * from.m[1][k] + at.z * from.m[2][k] + from.m[3][k]; };
            Expect(close(seen({ 100, 20, 530 }, 0), 20) && close(seen({ 100, 20, 530 }, 1), 30) && close(seen({ 100, 20, 530 }, 2), 100), "its camera sees what is right, above and before it");
            Expect(shown.m[0][0] == 0.001f && shown.m[1][1] == 0.001f && shown.m[2][2] == 0.001f && std::fabs(shown.m[3][2] + 1e-5f) < 1e-9f && shown.m[3][3] == 1 && real(depth, u"LastUpdateTime") == 10 && real(depth, u"FrameRate") == 1,
                   "all as large, however far away");
            // The curtains
            const auto curtain = [&](int32_t i) { return at(curtains, u"RainSurfaces", i); };
            const auto mesh = [&](int32_t i) -> ScriptObject& { return *ObjectIn(machine, rain, u"Components", 3 + i); };
            Expect(list(curtains, u"RainSurfaces").count == 3 && list(rain, u"Components").count >= 6 && yes(curtains, u"bIsInitialized") && real(curtains, u"FullDesiredStateTime") == 6, "it has a curtain for each that the step says");
            Expect(in(mesh(0), u"StaticMesh") == in(curtains, u"RainPlane") && real(mesh(0), u"Scale") == 1.25f && vector(mesh(0), u"Translation") == Vector{ 250, 0, 0 } && Field<Rotator>(machine, mesh(0), u"Rotation") == Rotator{} && yes(mesh(0), u"bAttached") &&
                       !yes(mesh(0), u"CastShadow") && count(mesh(0), u"TranslucencySortPriority") == 75,
                   "one across");
            Expect(vector(mesh(1), u"Translation") == Vector{ 0, -500, 0 } && Field<Rotator>(machine, mesh(1), u"Rotation").yaw == 16384 && count(mesh(1), u"TranslucencySortPriority") == 100 && vector(mesh(2), u"Translation") == Vector{ 0, 0, 0 }, "one along, and one of neither kind");
            const Vector small = vector(mesh(0), u"Scale3D"), large = vector(mesh(1), u"Scale3D");
            Expect(close(small.x, 10) && close(small.y, 10) && close(small.z, 10) && close(large.x, 12.5f) && close(large.y, 12.5f) && close(large.z, 12.5f), "large enough for what the player sees");
            ScriptObject& paint = *curtain(0).Get<ScriptObject*>(u"MatInst");
            Expect(in(paint, u"Parent") == in(curtains, u"SceneRainMat") && in(*curtain(1).Get<ScriptObject*>(u"MatInst"), u"Parent") == in(curtains, u"SceneRainVMat") && curtain(2).Get<ScriptObject*>(u"MatInst") == &own && ObjectIn(machine, mesh(2), u"Materials", 0) == &own,
                   "each with its material");
            Expect(close(number(paint, u"codeDepthMapV"), 0.25f) && number(paint, u"codeIntensity") == 0.6f && number(paint, u"codeOpacity") == 0.7f && number(paint, u"codeOcclusionIntensity") == 0.3f && number(paint, u"codeRainfallSpeedCoeff") >= 0.5f &&
                       number(paint, u"codeRainfallSpeedCoeff") <= 1.5f && number(paint, u"codeRainSpeedX") >= 0 && number(paint, u"codeRainSpeedX") <= 0.25f &&
                       at(paint, u"TextureParameterValues", 0).Get<ScriptObject*>(u"ParameterValue") == at(op, u"SceneRainPlanes", 0).Get<ScriptObject*>(u"TextureParameter") && close(number(own, u"codeFOV_TilingCorrection"), 1),
                   "that knows the curtain");
            const Members in_fog = at(curtains, u"FogVolumes", 0);
            Expect(list(curtains, u"FogSurfacesInfo").count == 1 && *reinterpret_cast<int32_t*>(list(curtains, u"FogSurfacesInfo").data) == 1 && curtain(1).Get<float>(u"DefinedFogIntensity") == 0.6f && curtain(0).Get<float>(u"DefinedFogIntensity") == 0 &&
                       in_fog.Get<Corner>(u"CenterAndExtents").high == Vector{ 100, 200, 300 } && in_fog.Get<Corner>(u"CenterAndExtents").low == Vector{ 10, 20, 30 } && in_fog.Get<float>(u"MaxIntensity") == 5 && in_fog.Get<float>(u"BlendSpeed") == 3 &&
                       in_fog.Get<bool>(u"bUseRadialIntensity"),
                   "and where fog is");
            // What is near the player
            const auto drops = effects(s.p());
            Expect(in(lens, u"PPEffect") && count(*in(lens, u"PPEffect"), u"ComponentRefCount") == 1 && drops.size() == 1 && in(*drops[0], u"Template") == like.system && in(rain, u"NearCameraRainParticleSystemComponent") == drops[0] && in(*drops[0], u"Owner") == &rain,
                   "water on the lens, and drops before it");
            Expect(!yes(roof, u"bHidden") && yes(roof, u"bOnlyOwnerSee") && in(roof, u"Owner") == &rain && yes(roof, u"bNetDirty"), "what keeps it off a place is there for the rain only");
            Expect(wished(rain).Get<int32_t>(u"MaxSplashCount") == 200 && wished(rain).Inside(u"Blends").Get<float>(u"BlendInDuration") == 6 && wished(rain).Inside(u"Blends").Get<float>(u"BlendOutDuration") == 4 && real(rain, u"TransitionBlendDuration") == 6 &&
                       real(rain, u"CurrentTransitionStartTime") == 30 && real(*s.effects, u"MaximumCharacterWatering") == 0 && count(*s.effects, u"EnabledEffectsMask") == 1,
                   "it comes little by little");
            Expect(yes(patter, u"bIsPlaying") && yes(thunder, u"bIsPlaying") && yes(wind, u"bIsPlaying") && grade_of(machine, patter) == 0 && yes(*s.wind, u"bEffectEnabled"), "and is heard");

            // It changes
            ScriptObject& other = make(u"SHGame.SHSceneRainActor");
            const Members now = wished(other);
            now.Get<int32_t>(u"MaxSplashCount") = 1, now.Get<float>(u"RainStrength") = 0.5f, now.Get<bool>(u"bUseWaterEffect") = true, now.Get<float>(u"CharactersMaximumWetState") = 0.8f, now.Inside(u"Blends").Get<float>(u"BlendInDuration") = 2;
            real(*s.p().info, u"TimeSeconds") = 33; // half of the way to 200 splashes, of which there are only three
            StartRain(machine, state, *s.effects, {}, now, nullptr);
            Expect(rain_of(s) == &rain && in(rain, u"TargetCamera") == &view && Inside(machine, rain, u"CurrentState").Get<int32_t>(u"MaxSplashCount") == 200 && wished(rain).Get<int32_t>(u"MaxSplashCount") == 1 && yes(rain, u"ArrayCleanup") &&
                       count(rain, u"ArrayCleanupSize") == 3 && real(*s.effects, u"MaximumCharacterWatering") == 0.8f && real(curtains, u"FullDesiredStateTime") == 2 && Inside(machine, curtains, u"DesiredStateInfo").Get<float>(u"RainStrength") == 0.5f,
                   "the same rain can become another");
            Expect(grade_of(machine, patter) == 1 && grade_of(machine, thunder) == 1 && grade_of(machine, wind) == 0, "and sounds like it");
            now.Get<int32_t>(u"MaxSplashCount") = 50, real(*s.p().info, u"TimeSeconds") = 35, StartRain(machine, state, *s.effects, {}, now, nullptr);
            Expect(!yes(rain, u"ArrayCleanup") && count(rain, u"ArrayCleanupSize") == 1, "with more splashes none have to go");

            // It ends
            const auto refuse = [&](const char* why) { return fails([&] { StopRain(machine, state, *s.effects); }, why); };
            Expect(refuse("missing"), "a roof that is not there");
            reinterpret_cast<ScriptObject**>(list(*s.effects, u"SHRainOcclusionActors").data)[0] = &make(u"SHGame.SHRainOcclusionActor");
            rain_of(s) = &rain, press(s, op, 1);
            Expect(!rain_of(s) && yes(rain, u"bIsInDeferredDestroyState") && wished(rain).Get<int32_t>(u"MaxSplashCount") == 0 && wished(rain).Get<float>(u"RainStrength") == 0 && wished(rain).Inside(u"Blends").Get<float>(u"Duration") == 1 &&
                       !(count(*s.effects, u"EnabledEffectsMask") & 1) && yes(roof, u"bHidden") && !yes(roof, u"bOnlyOwnerSee") && !in(roof, u"Owner") && grade_of(machine, patter) == 0 && !yes(*s.wind, u"bEffectEnabled"),
                   "and it ends, little by little too");
            press(s, op, 1), press(s, op, 2);
            Expect(!rain_of(s) && !lightning(s), "what ended does not end again");

            // Without roofs the camera above need not look often; with lightning
            list(op, u"SceneRainPlanes").count = 1, at(op, u"SceneRainPlanes", 0).Get<float>(u"OcclusionIntensity") = 0;
            ScriptObject& post = lamp({ 5 });
            list(op, u"Targets").count = 0, put(op, u"Targets", &post);
            const Members strikes = Inside(machine, op, u"SceneRainLightningSettings");
            strikes.Get<bool>(u"bEnabled") = true, strikes.Get<float>(u"LightsIntensity") = 9, strikes.Get<float>(u"LightningDelayDuration") = 3, press(s, op, 0);
            Expect(real(*in(*rain_of(s), u"DepthCaptureComponent"), u"FrameRate") == 0.01f && !in(op, u"LinkedCamera") && lightning(s) && real(*lightning(s), u"LightningDelayDuration") == 3 && ObjectIn(machine, *lightning(s), u"Lights", 0) == &light_of(post),
                   "rain with lightning, and nothing that keeps it off");
            press(s, op, 1), at(op, u"SceneRainPlanes", 0).Get<float>(u"RelativeFrustumPosition") = 1, in(*ObjectIn(machine, *state.engine, u"GamePlayers", 0), u"Actor") = nullptr, press(s, op, 0);
            const ScriptArray& hangs = list(*rain_of(s), u"Components");
            Expect(close(vector(*ObjectIn(machine, *rain_of(s), u"Components", 3), u"Scale3D").x, 12.5f) && hangs.count >= 4, "without a player it hangs as for one who sees a quarter of the way around");
            in(*ObjectIn(machine, *state.engine, u"GamePlayers", 0), u"Actor") = s.mind;
            press(s, op, 1), in(*s.p().info, u"MyEmitterPool") = nullptr;
            Expect(fails([&] { press(s, op, 0); }, "particles"), "rain needs a level's particles");
            rain_of(s) = nullptr, makes_effects(s.p()), yes(*like.depth, u"bUseOrthogonalProjection") = false;
            Expect(fails([&] { press(s, op, 0); }, "smaller"), "a camera that sees as an eye does");
        }

        // Rain in each frame
        void Falling()
        {
            Sky s = sky();
            EngineState& state = s.p().state;
            const Made like = cloud(s);
            ScriptObject &usual = *machine.DefaultObject(kind(u"SHGame.SHSceneRainActor")), &many = *in(usual, u"SplashComponent"), &view = make(u"Engine.CameraActor");
            byte(usual, u"Role") = 3, real(usual, u"SplashInnerDistance") = 100, real(usual, u"SplashOuterDistance") = 300, real(usual, u"TEMP_ZOffset") = 2, real(usual, u"NearCameraEffectsOcclusionBlend") = 1;
            real(*like.curtains, u"WORLDPLANEDISTCOEFF") = 1000, real(*like.curtains, u"UVMovementShiftCoeff") = 100;
            ScriptObject &drop = make(u"Engine.StaticMesh"), &wet = make(u"Engine.MaterialInterface"), &light = make(u"Engine.LightEnvironmentComponent"), &paint = make(u"Engine.MaterialInstanceConstant");
            in(*in(usual, u"SplashMeshComponent"), u"StaticMesh") = &drop, put(*in(usual, u"SplashMeshComponent"), u"Materials", &wet);
            state.meshes[&drop].can_be_drawn = true, state.meshes[&drop].bounds.radius = 7;
            real(many, u"DrawRadius") = 4000, real(many, u"StaticLightingScale") = 0.5f, vector(many, u"MaxScale") = { 3, 3, 3 }, yes(many, u"bNotInitialized") = true, in(many, u"lightEnv") = &light;
            // Drops with one emitter of two levels, of which one is not used
            ScriptObject &drops = make(u"Engine.ParticleEmitter"), &one = make(u"Engine.ParticleLODLevel"), &unused = make(u"Engine.ParticleLODLevel"), &module = make(u"Engine.ParticleModule");
            put(drops, u"LODLevels", &unused), put(drops, u"LODLevels", &one), yes(one, u"bEnabled") = true, in(one, u"RequiredModule") = &module, in(module, u"Material") = &paint, put(one, u"Modules", &module);

            ScriptObject& op = make(u"SHGame.SeqAct_ToggleSceneRain");
            for (int i = 0; i < 3; i++)
                more(op, u"InputLinks");
            more(op, u"OutputLinks"), plane(op, 0, 0.5f, 0.3f), plane(op, 1, 1, 0, true);
            put(op, u"Targets", &view), real(op, u"SceneRainBlendInTime") = 2, real(op, u"SceneRainBlendOutTime") = 2;
            vector(view, u"Location") = { 1000, 0, 100 }, vector(view, u"PrePivot") = { 30, 40, 0 };
            press(s, op, 0), put(*like.system, u"Emitters", &drops);
            ScriptObject &rain = *rain_of(s), &depth = *in(rain, u"DepthCaptureComponent"), &curtains = *in(rain, u"RainSurfacesComponent"), &splashes = *in(rain, u"SplashComponent"), &lens = *in(rain, u"WetLensComponent");
            alignas(8) std::byte nothing[16]{}, result[8]{};
            RegisterRain(machine, state), machine.Call(rain, *machine.FindFunction(rain, name(u"InitSplashes")), nothing, result);
            float& now = real(*s.p().info, u"TimeSeconds");
            const auto frame = [&](float seconds) { now += seconds, real(*s.p().info, u"RealTimeSeconds") += seconds, TickRain(machine, state, rain, seconds), TickCurtains(machine, state, curtains, seconds); };
            const auto splash = [&](int32_t i) { return at(splashes, u"geomInstances", i).Inside(u"InstanceData"); };
            const auto where = [&](int32_t i) { return splash(i).Get<Vector>(u"Location"); };

            // Above the ground: a pillar as large as a square
            state.levels[0].actors.push_back(&thing(s.p(), u"Engine.Actor", { 1000, 0, 0 }, 5000, 50));
            put(rain, u"Components", nullptr), put(rain, u"Components", &make(u"Engine.StaticMeshComponent"));
            const int32_t parts = list(rain, u"Components").count;
            now += 4, frame(0.25f);
            Expect(close(vector(rain, u"Location").x, 980) && close(vector(rain, u"Location").y, 40) && vector(rain, u"Location").z == 100, "it stays as far behind what is looked at as the camera is from it");
            const int32_t made = count(rain, u"LastFrameActiveSplashesNum");
            Expect(made == 3 && close(where(0).z, 52.9f) && splash(0).Get<Vector>(u"CustomParameter").y == 0.6f && splash(0).Get<Vector>(u"CustomParameter").z < 0.75f && where(1).z == 0, "an eighth of the splashes begin in a frame");
            const Vector at_first = where(0);
            const float far_off = std::hypot(at_first.x - 980, at_first.y - 40);
            Expect(far_off > 170 && far_off < 810 && splash(0).Get<Vector>(u"Scale").x == splash(0).Get<Vector>(u"Scale").y && close(splash(0).Get<Vector>(u"Scale").z, splash(0).Get<Vector>(u"Scale").x * 1.75f), "around the player, as large as they are to be");
            ScriptObject* const drawn = ObjectIn(machine, splashes, u"foliageActors", 0);
            Expect(drawn && list(*drawn, u"LitInstances").count == 3 && in(*drawn, u"InstanceStaticMesh") == &drop && in(*drawn, u"Material") == &wet && real(*drawn, u"MaxDrawRadius") == 4000 && !yes(splashes, u"bNotInitialized") &&
                       at(*drawn, u"LitInstances", 0).Get<Vector>(u"Location") == at_first && at(*drawn, u"LitInstances", 0).Get<bool>(u"bUseZRotationOnly") && !at(splashes, u"geomInstances", 0).Get<bool>(u"bChanged") &&
                       at(splashes, u"geomInstances", 2).Get<int32_t>(u"actorInstanceIndex") == 2,
                   "all of them are drawn as one");
            Expect(in(*drawn, u"LightEnvironment") == &light && ObjectIn(machine, light, u"AffectedComponents", 0) == drawn && yes(*drawn, u"bDontUseFoliageLCI") && Inside(machine, *drawn, u"SimpleStaticLightingScale").Get<float>(u"B") == 0.5f, "in a light of their own");
            Expect(list(rain, u"Components").count == parts && ObjectIn(machine, rain, u"Components", parts - 1) == drawn, "what is gone from its parts gives its place to the last");
            const bool not_yet = number(paint, u"Opacity") == 0;
            frame(0.25f), frame(0.25f);
            Expect(not_yet && number(paint, u"Opacity") == 1, "the drops before the camera are seen as well as the rain, once it has become what it was to be");
            Expect(close(where(1).z, 52.9f) && close(where(2).z, 52.9f) && where(0) == at_first && at(*drawn, u"LitInstances", 2).Get<Vector>(u"Location") == where(2), "then others begin");
            Expect(real(depth, u"LastUpdateTime") == real(rain, u"LastDepthCameraUpdateTime"), "it knows from where the camera above has looked");

            // The curtains
            ScriptObject& cloth = *at(curtains, u"RainSurfaces", 0).Get<ScriptObject*>(u"MatInst");
            Expect(real(curtains, u"LastCameraFOV") == 90 && number(cloth, u"codeCameraRotator") == 0 && number(cloth, u"codeOcclusionIntensity") == 1 && real(curtains, u"DepthComponentLastUpdateTime") == real(depth, u"LastUpdateTime"), "the curtains know the camera");
            const Members first = at(curtains, u"RainSurfaces", 0);
            const float aside = first.Get<float>(u"UShift"), up = first.Get<float>(u"VShift"), along = first.Get<float>(u"AnimationSpeed");
            vector(view, u"Location").y += 10, vector(view, u"Location").z += 20, vector(view, u"Location").x += 30, frame(0.25f);
            Expect(close(first.Get<float>(u"UShift"), aside + 0.1f) && close(first.Get<float>(u"VShift"), up - 0.2f) && close(first.Get<float>(u"AnimationSpeed"), along + 0.3f), "drops stay where they are when the camera moves");
            Inside(machine, curtains, u"CurrentStateInfo").Get<float>(u"Opacity") = Inside(machine, curtains, u"DesiredStateInfo").Get<float>(u"Opacity") = 0, frame(0.25f);
            Expect(yes(*ObjectIn(machine, rain, u"Components", 3), u"HiddenGame"), "a curtain that can hardly be seen is not drawn");
            yes(curtains, u"bIsInitialized") = false, real(curtains, u"LastCameraFOV") = 0, frame(0.25f);
            Expect(real(curtains, u"LastCameraFOV") == 0, "nor one that is not made yet");
            yes(curtains, u"bIsInitialized") = true;

            // Fog
            const int32_t foggy = *reinterpret_cast<int32_t*>(list(curtains, u"FogSurfacesInfo").data);
            const Members in_it = at(curtains, u"RainSurfaces", foggy), fog = more(curtains, u"FogVolumes");
            const auto thick = [&](const Vector& half, bool radial) {
                const auto& here = Field<Matrix>(machine, curtains, u"LocalToWorld").m[3];
                auto& [middle, reach] = fog.Get<Corner>(u"CenterAndExtents");
                middle = { here[0] + 30, here[1] + 40, here[2] }, reach = half, fog.Get<bool>(u"bUseRadialIntensity") = radial;
                fog.Get<float>(u"BlendSpeed") = 2, fog.Get<float>(u"MaxIntensity") = 8, in_it.Get<float>(u"Intensity") = 0;
                TickCurtains(machine, state, curtains, 0.25f);
                return in_it.Get<float>(u"Intensity");
            };
            Expect(close(thick({ 500, 500, 500 }, false), 4) && close(thick({ 500, 100, 500 }, true), 2) && close(thick({ 200, 500, 500 }, true), 3) && close(thick({ 45, 60, 500 }, true), 0) && thick({ 20, 500, 500 }, false) == 0,
                   "fog comes and goes, and is thinner towards its edge");
            in_it.Get<float>(u"Intensity") = 1, fog.Get<Corner>(u"CenterAndExtents").low = {}, TickCurtains(machine, state, curtains, 0.25f);
            Expect(close(in_it.Get<float>(u"Intensity"), 0.75f), "outside of it, little by little");

            // Water on the lens, for one who looks up; a roof
            float& on_lens = real(*in(lens, u"PPEffect"), u"LastSplashStrength");
            const float dry = on_lens = 0;
            Inside(machine, rain, u"CurrentState").Get<float>(u"Intensity") = 0.5f, frame(0.25f);
            const bool stays_dry = on_lens == dry;
            Field<Rotator>(machine, view, u"Rotation") = { 16384, 0, 0 }, frame(0.25f);
            Expect(stays_dry && on_lens == 0.5f, "who looks up gets water on the lens");
            Field<Rotator>(machine, view, u"Rotation") = {};
            ScriptObject& roof = thing(s.p(), u"Engine.Actor", { 1000, 0, 520 }, 5000, 20);
            state.levels[0].actors.push_back(&roof), frame(0.25f);
            Expect(real(rain, u"NearCameraEffectsOcclusionBlend") == 0.5f, "under a roof there are fewer drops");
            frame(0.25f), frame(0.25f);
            const bool none = real(rain, u"NearCameraEffectsOcclusionBlend") == 0;
            yes(roof, u"bCollideActors") = false, state.levels[0].actors.pop_back(), frame(0.25f);
            Expect(none && real(rain, u"NearCameraEffectsOcclusionBlend") == 0.5f, "and without it more again");

            // The camera above looks again at once if this one goes far away or turns around
            const float &seen = real(depth, u"LastUpdateTime"), &real_now = real(*s.p().info, u"RealTimeSeconds");
            const auto looks = [&] { return frame(0), frame(0), seen == real_now; };
            const auto calm = [&] { return frame(1.5f), frame(0.25f), frame(0), seen < real_now; };
            const bool waits = calm();
            vector(view, u"Location").x += 1900;
            const bool near_by = !looks();
            vector(view, u"Location").x += 200;
            const bool far_away = looks();
            vector(view, u"Location").x -= 2100;
            const bool rests = calm();
            Field<Rotator>(machine, view, u"Rotation").yaw = 15000;
            const bool still_ahead = !looks();
            Field<Rotator>(machine, view, u"Rotation").yaw = 16384;
            Expect(waits && near_by && far_away && rests && still_ahead && looks(), "the camera above looks again at once when it has to");
            Field<Rotator>(machine, view, u"Rotation").yaw = 0;

            // Over nothing, and over somebody who has no shape there
            const auto anew = [&] {
                for (int32_t i = 0; i < 3; i++)
                    reinterpret_cast<float*>(list(rain, u"SplashData").data)[i] = -100;
                frame(0.25f);
                return where(0).z;
            };
            ScriptObject& ground = *state.levels[0].actors.back();
            vector(view, u"Location").z = 3000;
            Expect(anew() == -99997.0f + -2.0f && std::fabs(where(0).z) > 9e4f, "over nothing they are far away");
            vector(view, u"Location").z = -300;
            Expect(anew() == -99999.0f, "nor are they on what is high above");
            vector(view, u"Location").z = 100, yes(ground, u"bBlockActors") = true;

            // One whose splashes are not known any more, though they are drawn
            list(splashes, u"geomInstances").count = list(splashes, u"foliageActors").count = 0, frame(0);
            Expect(list(splashes, u"foliageActors").count == 1 && ObjectIn(machine, splashes, u"foliageActors", 0) == drawn, "it finds what is drawn among its parts");
            list(splashes, u"geomInstances").count = 3;

            // Nobody looks
            in(rain, u"TargetCamera") = nullptr, in(*s.mind, u"PlayerCamera") = nullptr;
            const bool blind = fails([&] { frame(0); }, "nobody sees");
            in(*ObjectIn(machine, *state.engine, u"GamePlayers", 0), u"Actor") = nullptr;
            Expect(blind && fails([&] { frame(0); }, "nobody sees"), "rain needs somebody who sees it");
            in(rain, u"TargetCamera") = &view, TickCurtains(machine, state, curtains, 0);
            Expect(real(curtains, u"LastCameraFOV") == 90, "without a player its curtains hang as for a quarter of the way around");
            in(*ObjectIn(machine, *state.engine, u"GamePlayers", 0), u"Actor") = s.mind, in(*s.mind, u"PlayerCamera") = s.camera;

            // It becomes less, then ends
            const Members wants = wished(rain), is = Inside(machine, rain, u"CurrentState");
            wants.Get<int32_t>(u"MaxSplashCount") = 1, is.Get<int32_t>(u"MaxSplashCount") = 3, yes(rain, u"ArrayCleanup") = true, count(rain, u"ArrayCleanupSize") = 3, real(rain, u"TransitionBlendDuration") = 1, real(rain, u"CurrentTransitionStartTime") = now, wants.Get<float>(u"RainStrength") = 0.25f;
            now += 2, frame(0.25f);
            Expect(count(rain, u"LastFrameActiveSplashesNum") == 1 && where(1).z == -99999 && where(2).z == -99999 && close(where(0).z, 52.9f) && yes(rain, u"ArrayCleanup") && real(rain, u"TransitionBlendDuration") == 0 && is.Get<float>(u"RainStrength") == 0.25f && is.Get<int32_t>(u"MaxSplashCount") == 1,
                   "splashes that are too many go");
            wants.Get<int32_t>(u"MaxSplashCount") = 0, is.Get<int32_t>(u"MaxSplashCount") = 0, frame(1);
            Expect(!yes(rain, u"ArrayCleanup"), "until none is left over");
            press(s, op, 1), real(rain, u"TransitionBlendDuration") = 1, real(rain, u"CurrentTransitionStartTime") = now, frame(1);
            const bool still_there = !yes(rain, u"bDeleteMe") && !yes(rain, u"bHidden");
            frame(1.5f);
            Expect(still_there && yes(rain, u"bDeleteMe") && yes(rain, u"bHidden") && !yes(rain, u"bIsInDeferredDestroyState"), "and at last the rain itself");
        }

        // What scripts ask of rain, and splashes
        void Splashing()
        {
            Sky s = sky();
            cloud(s);
            RegisterRain(machine, s.p().state), RegisterDynamicSounds(machine, s.p().state);
            ScriptObject &rain = make(u"SHGame.SHSceneRainActor"), &view = make(u"Engine.CameraActor"), &many = *(in(rain, u"SplashComponent") = &make(u"SHGame.InstancedComponent"));
            const auto call = [&](ScriptObject& of, const char16_t* called, ScriptObject* given = nullptr) {
                const ScriptFunction& f = *machine.FindFunction(of, name(called));
                alignas(8) std::byte block[16]{}, result[8]{};
                std::memcpy(block, &given, sizeof given);
                machine.Call(of, f, block, f.result ? result : nullptr);
                return result[0] != std::byte{};
            };
            call(rain, u"DefineViewCamera", &view), call(rain, u"InitSplashes");
            const Members first = at(many, u"geomInstances", 0), like = first.Inside(u"InstanceData");
            Expect(in(rain, u"TargetCamera") == &view && list(many, u"geomInstances").count == 3 && list(rain, u"SplashData").count == 3 && close(real(rain, u"SplashFOV"), 81), "as many splashes as there can be");
            Expect(first.Get<ScriptObject*>(u"iMeshComponent") == in(rain, u"SplashMeshComponent") && first.Get<int32_t>(u"foliageActorIndex") == -1 && first.Get<bool>(u"bChanged") && like.Get<Vector>(u"Scale") == Vector{ 2, 2, 4 } && like.Get<Vector>(u"YAxis") == Vector{ 0, 1, 0 } &&
                       like.Get<float>(u"DistanceFactorSquared") == 0.1f && like.Get<bool>(u"bUseInstancedMeshAsBillboard") && like.Get<bool>(u"bUseZRotationOnly"),
                   "each turned to who looks at it");
            put(many, u"foliageActors", &view);
            Expect(fails([&] { call(rain, u"InitSplashes"); }, "drawn already"), "those that are drawn already");
            in(rain, u"SplashMeshComponent") = nullptr, list(many, u"geomInstances").count = 0, list(many, u"foliageActors").count = 0, yes(*s.camera, u"bLockedFOV") = true, real(*s.camera, u"LockedFOV") = 40, call(rain, u"InitSplashes");
            Expect(list(many, u"geomInstances").count == 0 && close(real(rain, u"SplashFOV"), 36), "none without a mesh; a camera can hold its angle");
            in(*s.mind, u"PlayerCamera") = nullptr, real(*s.mind, u"FOVAngle") = 50, count(rain, u"NumSplashes") = 0, call(rain, u"InitSplashes");
            Expect(close(real(rain, u"SplashFOV"), 45) && list(rain, u"SplashData").count == 0, "a player without a camera");
            in(*ObjectIn(machine, *s.p().state.engine, u"GamePlayers", 0), u"Actor") = s.p().mind, call(rain, u"InitSplashes");
            const bool same = close(real(rain, u"SplashFOV"), 45);
            list(*s.p().state.engine, u"GamePlayers").count = 0, call(rain, u"InitSplashes");
            Expect(same && close(real(rain, u"SplashFOV"), 45), "with nobody who looks it stays");
            in(rain, u"RainSurfacesComponent") = &make(u"SHGame.SHFxSceneRainSurfaceComponent");
            Expect(call(rain, u"InitiateDeferredDestroy") && yes(rain, u"bIsInDeferredDestroyState"), "a script can end it");

            // Sounds of the weather that a script switches
            ScriptObject &one = make(u"SHGame.SHDynamicRainSound"), &op = toggle(), &sounds = *(in(one, u"GradeAudioComponent") = &grades(s));
            const auto switched = [&](int32_t input) {
                for (int32_t i = 0; i < 3; i++)
                    at(op, u"InputLinks", i).Get<bool>(u"bHasImpulse") = i == input;
                call(one, u"OnToggle", &op);
                return yes(sounds, u"bIsPlaying");
            };
            Expect(!switched(1) && switched(2) && switched(2) && switched(1), "a script can begin such a sound but, as in the original, not end it");
            ScriptObject &another = make(u"SHGame.SHDynamicRainSound"), &silent = *(in(another, u"GradeAudioComponent") = &grades(s));
            at(op, u"InputLinks", 1).Get<bool>(u"bHasImpulse") = false, at(op, u"InputLinks", 0).Get<bool>(u"bHasImpulse") = true, call(another, u"OnToggle", &op);
            Expect(yes(silent, u"bIsPlaying"), "or begin it at once");
            Expect(fails([&] { call(one, u"OnToggle"); }, "nothing switches"), "somebody has to switch it");
        }

        // Sounds of the weather that come into a level, and leave it
        void Hearing()
        {
            Sky s = sky();
            EngineState& state = s.p().state;
            const auto comes = [&](const char16_t* cls, bool by_itself = true) -> ScriptObject& {
                ScriptObject &like = *machine.DefaultObject(kind(cls)), &part = grades(s, false);
                in(part, u"Outer") = &like, in(like, u"GradeAudioComponent") = &part, yes(like, u"bAutoPlay") = by_itself;
                list(like, u"Components").count = 0, put(like, u"Components", &part);
                return *MakeActor(machine, state, kind(cls), nullptr, {}, {}, {}, nullptr, false, nullptr);
            };
            const auto sounds = [&](ScriptObject& of) -> ScriptObject& { return *in(of, u"GradeAudioComponent"); };
            const auto left = [&](ScriptObject& of) { return Inside(machine, sounds(of), u"ActualGrade").Get<float>(u"RemainingBlendTime"); };
            Expect(!yes(sounds(comes(u"SHGame.SHDynamicRainSound", false)), u"bIsPlaying"), "one that waits for a script");
            Inside(machine, *s.wind, u"DesiredState").Get<float>(u"WindStrength") = 0.5f, real(*s.effects, u"DefaultWindStrength") = 0.8f;
            ScriptObject& usual = comes(u"SHGame.SHDynamicWindSound");
            Expect(yes(sounds(usual), u"bIsPlaying") && grade_of(machine, sounds(usual)) == 2 && left(usual) == 0.5f, "one that sounds as the wind usually is");
            yes(*s.wind, u"bEffectEnabled") = true, real(*s.wind, u"TransitionBlendDuration") = 9, real(*s.wind, u"CurrentTransitionStartTime") = 27;
            ScriptObject& windy = comes(u"SHGame.SHDynamicWindSound");
            Expect(grade_of(machine, sounds(windy)) == 1 && left(windy) == 3, "or as it is now, in as much time as it has been changing");
            wished(*s.rain).Get<float>(u"RainStrength") = 0.7f;
            Expect(grade_of(machine, sounds(comes(u"SHGame.SHDynamicThunderSound"))) == 2, "one that sounds like the rain");
            in(*s.effects, u"SceneRainEffect") = nullptr;
            Expect(grade_of(machine, sounds(comes(u"SHGame.SHDynamicRainSound"))) == 0, "or as if there were hardly any");
            in(*s.effects, u"SceneWindEffect") = nullptr;
            Expect(fails([&] { comes(u"SHGame.SHDynamicWindSound"); }, "no wind"), "a wind that is not there");
            in(*s.game, u"SHSpecialEffects") = nullptr;
            ScriptObject& alone = comes(u"SHGame.SHDynamicWindSound");
            Expect(yes(sounds(alone), u"bIsPlaying") && grade_of(machine, sounds(alone)) == 0 && left(alone) == 0, "in a game without effects it just begins");

            ScriptObject &part = sounds(windy), &heard = *Inside(machine, part, u"ActualGrade").Get<ScriptObject*>(u"Sound");
            DetachFrom(machine, state, windy, part);
            Expect(!yes(part, u"bIsPlaying") && !yes(part, u"bAttached") && !in(part, u"Owner") && yes(heard, u"bAutoDestroy") && list(windy, u"Components").count == 1 && ObjectIn(machine, windy, u"Components", 0) == &heard && real(heard, u"FadeOutTargetVolume") == 0 &&
                       close(real(heard, u"FadeOutStopTime") - real(heard, u"FadeOutStartTime"), 0.5f),
                   "one that leaves fades out in half a second");
        }

        // The step that goes from one level of weather to the next
        void Levels()
        {
            Sky s = sky();
            EngineState& state = s.p().state;
            cloud(s);
            ScriptObject &op = make(u"SHGame.SeqAct_ToggleWeatherSystem"), &post = lamp({ 5 }), &view = make(u"Engine.CameraActor");
            const auto level = [&](const char16_t* called, float strength) -> ScriptObject& {
                ScriptObject& one = make(u"SHGame.SeqVar_WeatherSystemLevelInfo");
                const Members link = more(op, u"VariableLinks");
                link.Get<std::u16string>(u"LinkDesc") = called;
                InsertInArray(link.ElementOf(u"LinkedVariables"), link.Get<ScriptArray>(u"LinkedVariables"), 0, 1), reinterpret_cast<ScriptObject**>(link.Get<ScriptArray>(u"LinkedVariables").data)[0] = &one;
                real(one, u"RainStrength") = strength, real(one, u"WindStrength") = strength / 2, real(one, u"WindBlendInTimeRatio") = 0.5f, real(one, u"SceneRainBlendInTime") = 4, real(one, u"SceneRainTime") = 10, real(one, u"SceneRainBlendOutTime") = 3;
                real(one, u"CharactersMaximumWetState") = 0.9f, real(one, u"UShift") = 0.1f, real(one, u"VShift") = 0.2f, count(one, u"MaxSplashCount") = 7;
                return one;
            };
            for (int i = 0; i < 6; i++)
                more(op, u"InputLinks");
            for (int i = 0; i < 3; i++)
                more(op, u"OutputLinks");
            plane(op, 0, 0), put(op, u"Targets", &view), put(op, u"Targets", &post);
            const auto now = Inside(machine, op, u"CurrentWLInfo");
            const auto press = [&](int32_t input) {
                for (int32_t i = 0; i < 6; i++)
                    at(op, u"InputLinks", i).Get<bool>(u"bHasImpulse") = i == input;
                yes(op, u"bCallHandler") = true, named(op, u"HandlerName") = {};
                Expect(ActivateGameStep(machine, state, op, 0x82C10D20) && !(named(op, u"HandlerName") == ScriptName{}), "  (the step was there)");
                for (int32_t i = 0; i < 6 && input != 4; i++) // the one for a level stays, as the step looks at it again
                    at(op, u"InputLinks", i).Get<bool>(u"bHasImpulse") = false;
            };
            const auto pass = [&](float seconds) { return real(*s.p().info, u"TimeSeconds") += seconds, PassWeatherLevels(machine, state, op); };
            const auto strength = [&] { return rain_of(s) ? wished(*rain_of(s)).Get<float>(u"RainStrength") : -1; };
            const auto fired = [&](int32_t i) { return at(op, u"OutputLinks", i).Get<bool>(u"bHasImpulse"); };
            now.Get<int32_t>(u"LevelVariableLinkIndex") = now.Get<int32_t>(u"NextLevelVariableLinkIndex") = -1;
            press(0);
            Expect(byte(op, u"WeatherState") == 0 && !yes(op, u"bLatentExecution"), "a step without levels does nothing");
            level(u"ws level 2", 0.7f), count(op, u"WeatherLevelsNum") = 2, press(0);
            Expect(now.Get<int32_t>(u"LevelVariableLinkIndex") == -1 && !pass(0) && !rain_of(s), "nor without the first of them"); // which is only noticed as the number moves on
            now.Get<int32_t>(u"LevelNum") = -1;
            ScriptObject& first = level(u"WS Level 1", 0.4f);
            real(first, u"LethalLightningDelay") = 6, Inside(machine, first, u"SceneRainLightningSettings").Get<bool>(u"bEnabled") = true, Inside(machine, first, u"SceneRainLightningSettings").Get<float>(u"LightningDelayDuration") = 8, yes(op, u"bEnablePlayerWaterEffects") = true;
            count(first, u"AILevel") = 3, press(0);
            Expect(byte(op, u"WeatherState") == 1 && yes(op, u"bLatentExecution") && now.Get<int32_t>(u"LevelVariableLinkIndex") == 1 && !rain_of(s), "it begins with the first level");
            Expect(!pass(0) && byte(op, u"WeatherState") == 2 && now.Get<int32_t>(u"LevelNum") == 0 && now.Get<int32_t>(u"NextLevelVariableLinkIndex") == 0 && fired(0) && !fired(1) && strength() == 0.4f, "which makes its rain");
            ScriptObject& rain = *rain_of(s);
            Expect(wished(rain).Get<float>(u"VShift") == 0.2f && wished(rain).Get<int32_t>(u"MaxSplashCount") == 7 && wished(rain).Inside(u"Blends").Get<float>(u"Duration") == 10 && real(*s.effects, u"MaximumCharacterWatering") == 0.9f && in(rain, u"TargetCamera") == &view,
                   "as it says");
            const Members blows = Inside(machine, *s.wind, u"DesiredState");
            ScriptObject& deadly = *in(*s.effects, u"LethalLightning");
            Expect(blows.Get<float>(u"WindStrength") == 0.2f && blows.Inside(u"Blends").Get<float>(u"BlendInDuration") == 2 && blows.Inside(u"Blends").Get<float>(u"BlendOutDuration") == 3 && lightning(s) && real(*lightning(s), u"LightningDelayDuration") == 8, "with wind and lightning");
            Expect(count(*s.effects, u"EnabledEffectsMask") == 7 && in(deadly, u"Outer") == s.effects && real(deadly, u"RangeAroundPlayer") == 200 && real(deadly, u"Time_AverageLightningDuration") == 1 && real(deadly, u"Time_AverageLightningDelay") == 6 &&
                       yes(deadly, u"bGenerateRandomLightning") && !yes(deadly, u"bAlwaysVisible"),
                   "some of it deadly");
            // Time passes
            pass(13);
            const float looked = real(op, u"LastUpdateTime");
            pass(0.9f);
            Expect(looked == 43 && real(op, u"LastUpdateTime") == 43 && byte(op, u"WeatherState") == 2, "it looks once in a second");
            press(5);
            Expect(count(*lightning(s), u"ForceLightning") == 2, "lightning can be asked for");
            press(2), pass(20), press(2);
            Expect(yes(op, u"bPaused") && close(real(op, u"CurrentLevelStartTimeToRealTimeDiff"), 13.9f) && byte(op, u"WeatherState") == 2, "a level can be made to last");
            press(3);
            Expect(!yes(op, u"bPaused") && close(now.Get<float>(u"StartTime"), 50), "as long as somebody wants");
            pass(1.1f); // 65: after 4 to come and 10 to stay
            Expect(byte(op, u"WeatherState") == 0 && strength() == 0.4f, "then it is over");
            Expect(!pass(0) && byte(op, u"WeatherState") == 1 && now.Get<int32_t>(u"LevelNum") == 0, "and another one is to begin");
            Expect(!pass(0) && strength() == 0.7f && rain_of(s) == &rain && now.Get<int32_t>(u"LevelNum") == 1 && now.Get<int32_t>(u"LevelVariableLinkIndex") == 0 && now.Get<int32_t>(u"NextLevelVariableLinkIndex") == 0 && fired(1), "the next");
            Expect(!lightning(s) && !in(*s.effects, u"LethalLightning") && count(*s.effects, u"EnabledEffectsMask") == 1, "without lightning");
            press(1);
            Expect(byte(op, u"WeatherState") == 0 && pass(0) && !rain_of(s) && !yes(*s.wind, u"bEffectEnabled") && count(*s.effects, u"EnabledEffectsMask") == 0, "a script can end the weather");

            // A certain level
            press(4);
            Expect(byte(op, u"WeatherState") == 0, "which one is not said");
            level(u"Level To Set", 0);
            Expect(fails([&] { press(4); }, "without a description"), "nor is it here");
            ScriptObject& which = make(u"Engine.SeqVar_Int");
            reinterpret_cast<ScriptObject**>(at(op, u"VariableLinks", 2).Get<ScriptArray>(u"LinkedVariables").data)[0] = &which;
            count(which, u"IntValue") = 0, press(4);
            const bool none = byte(op, u"WeatherState") == 0;
            count(which, u"IntValue") = 3, press(4);
            Expect(none && byte(op, u"WeatherState") == 0, "there are not that many");
            count(which, u"IntValue") = 2, press(4);
            Expect(byte(op, u"WeatherState") == 1 && now.Get<int32_t>(u"LevelNum") == 0 && now.Get<int32_t>(u"LevelVariableLinkIndex") == 0 && now.Get<int32_t>(u"NextLevelVariableLinkIndex") == 1, "it can go to one at once");
            at(op, u"InputLinks", 4).Get<bool>(u"bHasImpulse") = false;
            Expect(!pass(0) && strength() == 0.7f && now.Get<int32_t>(u"LevelNum") == 1, "and make it");

            // Deadly lightning takes away what it has made
            StartLethalLightning(machine, *s.effects, { .range = 1, .lasts = 2, .damage = 3, .delay = 4, .always_seen = true });
            ScriptObject &again = *in(*s.effects, u"LethalLightning"), &flash = thing(s.p(), u"Engine.Actor", { 400, 0, 42 }, 5, 30);
            state.levels[0].actors.push_back(&flash);
            more(again, u"ActiveLightnings").Get<ScriptObject*>(u"SpawnedLightning") = &flash, more(again, u"ActiveLightnings");
            StopLethalLightning(machine, state, *s.effects), StopLethalLightning(machine, state, *s.effects);
            Expect(yes(again, u"bAlwaysVisible") && real(again, u"AverageDamage") == 3 && yes(flash, u"bDeleteMe") && list(again, u"ActiveLightnings").count == 0 && !in(*s.effects, u"LethalLightning"), "deadly lightning takes along what is seen of it");
            in(*s.p().info, u"Game") = nullptr;
            Expect(fails([&] { EffectsOfGame(machine, state); }, "without its effects"), "a game without effects");
        }

        void Run() { Switching(), Deciding(), Flashing(), Bolts(), Ending(), Sounds(), Wind(), Called(), Raining(), Falling(), Splashing(), Hearing(), Levels(); }
    };
}

int main() { return RunTest<Lightnings>(); }
