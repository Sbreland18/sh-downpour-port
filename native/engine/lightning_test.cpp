// Lightning, the wind of the weather and the sounds that follow it, with things made here (no game data).
// The comparison with the original is native/parity/script_test.cpp.

#include "things_people.h"

#include "graded_sounds.h"
#include "level_steps.h"
#include "lightning.h"
#include "particles.h"
#include "screen_pictures.h"
#include "sequences.h"
#include "sounds.h"
#include "weather.h"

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
            const std::u16string rain = u"SHGame.SeqAct_ToggleSceneRain";
            Expect(fails([&] { ActivateGameStep(machine, s.p().state, make(rain), kToggle); }, "rain"), "rain is another matter");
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

        void Run() { Switching(), Deciding(), Flashing(), Bolts(), Ending(), Sounds(), Wind(), Called(); }
    };
}

int main() { return RunTest<Lightnings>(); }
