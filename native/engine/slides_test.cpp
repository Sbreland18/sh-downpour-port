// Somebody who slides down a slope full of water, with people and things made here (no game data): SHGame.AnimStateSlide, and the drops on the screen.

#include "solid_people.h"

#include "bone_meshes.h"
#include "blow_hits.h"
#include "level_steps.h"
#include "world_checks.h"
#include "player_turn.h"
#include "screen_pictures.h"
#include "meetings.h"
#include "slides.h"
#include "sounds.h"

#include <numbers>

namespace
{
    using namespace Native::Persons;
    struct SlidingTests : Solids
    {
        using Solids::Solids;

        static constexpr float kPart = 0.70710678f;
        static Vector Row(const Matrix& a, size_t i) { return { a.m[i][0], a.m[i][1], a.m[i][2] }; }

        // ---- What lies over the view ----

        ScriptObject &pictures = make(u"OurEngine.OurPostProcessManager"), &view = make(u"OurEngine.OurEngineViewportClient"), &player = make(u"Engine.LocalPlayer");
        auto with_view(EngineState& state)
        {
            if (!state.engine)
                state.engine = &make(u"Engine.GameEngine");
            put(*state.engine, u"GamePlayers", &player), in(player, u"ViewportClient") = &view, in(view, u"PostProcessManager") = &pictures;
            Field<std::u16string>(machine, *machine.DefaultObject(kind(u"SHGame.WetLensCameraComponent")), u"WetLensPostProcessName") = u"DropsOnLens";
        }
        auto chain(const char16_t* called, std::initializer_list<ScriptObject*> effects) -> ScriptObject&
        {
            ScriptObject& one = make(u"Engine.PostProcessChain");
            named(one, u"Name") = name(called);
            for (ScriptObject* effect : effects)
                put(one, u"Effects", effect);
            return one;
        }
        auto over_view() { return list(pictures, u"DesiredState").count; }

        void Pictures()
        {
            EngineState state;
            Expect(!PicturesOnScreen(machine, state), "no screen, no pictures over it");
            state.engine = &make(u"Engine.GameEngine");
            Expect(!PicturesOnScreen(machine, state), "nor without a player");
            put(*state.engine, u"GamePlayers", &player);
            Expect(!PicturesOnScreen(machine, state), "nor without their view");
            in(player, u"ViewportClient") = &make(u"Engine.Object");
            Expect(!PicturesOnScreen(machine, state), "which must be the title's");
            list(*state.engine, u"GamePlayers").count = 0, with_view(state);
            Expect(PicturesOnScreen(machine, state) == &pictures, "but with all of this there are some");

            ScriptObject &info = make(u"Engine.WorldInfo"), &own = make(u"OurEngine.OurUberPostProcessEffect"), &usual = make(u"Engine.UberPostProcessEffect"), &other = make(u"Engine.PostProcessEffect");
            state.levels.resize(1), state.levels[0].actors = { &info }, state.world = &make(u"Engine.Object"), real(info, u"TimeSeconds") = 12;
            for (ScriptObject* one : { &own, &usual })
            {
                float v = one == &own ? 100.0f : 200.0f;
                for (const char16_t* n : { u"BloomScale", u"BloomThreshold", u"BloomScreenBlendThreshold", u"FalloffExponent", u"BlurKernelSize", u"BlurBloomKernelSize", u"MaxNearBlurAmount", u"MaxFarBlurAmount", u"FocusInnerRadius", u"FocusDistance", u"SceneDesaturation" })
                    real(*one, n) = v++;
                count(*one, u"BloomTint") = int32_t(v++), count(*one, u"ModulateBlurColor") = int32_t(v++), byte(*one, u"FocusType") = uint8_t(one == &own ? 1 : 2);
                for (const char16_t* n : { u"FocusPosition", u"SceneHighLights", u"SceneMidTones", u"SceneShadows" })
                    vector(*one, n) = { v++, 1, 2 };
                yes(*one, u"bEnableHDRTonemapper") = yes(*one, u"bEnableDepthOfFieldHQ") = true;
            }
            for (const char16_t* n : { u"bEnableDOF", u"bEnableBloom", u"bEnableColorCorrections" })
                yes(own, n) = true;
            real(own, u"DarkeningStrength") = 7, real(own, u"DarkeningSize") = 8;
            const Members last = Inside(machine, pictures, u"LastUberPostProcessSettings"), now = Inside(machine, pictures, u"CurrentUberPostProcessSettings"), wanted = Inside(machine, pictures, u"DesiredUberPostProcessSettings");
            now.Get<float>(u"BorderDarkeningSize") = 55;
            const auto looks = [&](float from) {
                const Members all = wanted.Inside(u"UPPSettings");
                float v = from;
                bool same = true;
                for (const char16_t* n : { u"Bloom_Scale", u"Bloom_Threshold", u"Bloom_ScreenBlendThreshold", u"DOF_FalloffExponent", u"DOF_BlurKernelSize", u"DOF_BlurBloomKernelSize", u"DOF_MaxNearBlurAmount", u"DOF_MaxFarBlurAmount", u"DOF_FocusInnerRadius", u"DOF_FocusDistance", u"Scene_Desaturation" })
                    same &= all.Get<float>(n) == v++;
                same &= all.Get<int32_t>(u"Bloom_Tint") == int32_t(v++) && all.Get<int32_t>(u"DOF_ModulateBlurColor") == int32_t(v++);
                for (const char16_t* n : { u"DOF_FocusPosition", u"Scene_HighLights", u"Scene_MidTones", u"Scene_Shadows" })
                    same &= all.Get<Vector>(n) == Vector{ v++, 1, 2 };
                return same;
            };
            const auto show = [&](ScriptObject* one, float seconds = 0, int32_t priority = 0) { return ShowPicture(machine, state, pictures, one, seconds, true, false, priority); };

            ScriptObject &first = chain(u"First", { &other, nullptr, &own }), &second = chain(u"Second", { &usual }), &third = chain(u"Third", {});
            Expect(show(&first, 3, 4) == 0 && over_view() == 1 && list(first, u"Effects").count == 2 && yes(pictures, u"bPostProcessChanged"), "a picture comes over the view, without the gaps in it");
            const Members entry = at(pictures, u"DesiredState", 0);
            Expect(entry.Get<ScriptObject*>(u"ProcessChain") == &first && entry.Get<float>(u"BlendTime") == 3 && entry.Get<int32_t>(u"Priority") == 4 && entry.Get<bool>(u"EffectsDuplicationRequested") && !entry.Get<bool>(u"Persistent"), "as somebody asks for it");
            Expect(looks(100) && byte(pictures, u"PprType") == 2 && last.Get<float>(u"BorderDarkeningSize") == 55 && real(pictures, u"UberPostProcessSettingsBlendStarTime") == 12 && wanted.Get<float>(u"BlendTime") == 3, "and the view goes over to what it says");
            Expect(!wanted.Get<bool>(u"HQDOFEnabled") && wanted.Get<bool>(u"bEnabledHDR") && wanted.Get<bool>(u"bEnabledDOF") && wanted.Get<bool>(u"bEnabledBloom") && wanted.Get<bool>(u"bEnabledColorCorrections") && wanted.Get<float>(u"BorderDarkeningStrength") == 7 &&
                       wanted.Get<float>(u"BorderDarkeningSize") == 8 && wanted.Inside(u"UPPSettings").Get<uint8_t>(u"DOF_FocusType") == 1,
                   "all of it");
            Expect(show(&first) == 0 && over_view() == 1 && show(nullptr) == -1 && show(&second, 0, -1) == -1 && over_view() == 1, "once only, and not without a place");
            state.world = nullptr;
            Expect(show(&second, 1) == 1 && looks(200) && byte(pictures, u"PprType") == 1 && wanted.Get<bool>(u"HQDOFEnabled") && real(pictures, u"UberPostProcessSettingsBlendStarTime") == 0 && wanted.Get<float>(u"BorderDarkeningStrength") == 7, "the usual kind says less");
            state.world = &info, real(info, u"TimeSeconds") = -1;
            Expect(show(&third) == 2 && looks(200), "and some say nothing about it");
            Expect(show(&chain(u"Two", { &own, &usual })) == 0 && over_view() == 3, "two that say something are too many");
            ScriptObject& painted = make(u"Engine.MaterialEffect");
            Expect(show(&chain(u"Bare", { &painted })) == 3, "one may have a material");
            Expect(PictureNamed(machine, pictures, u"sEcOnD") == &second && !PictureNamed(machine, pictures, u"Secon") && !PictureNamed(machine, pictures, u"Painted"), "they are known by their names");

            yes(pictures, u"bPostProcessChanged") = false;
            Expect(!EndPicture(machine, state, pictures, nullptr) && !EndPicture(machine, state, pictures, &chain(u"Fourth", {})) && over_view() == 4, "what is not there does not go");
            Expect(EndPicture(machine, state, pictures, &second) && over_view() == 3 && looks(100) && byte(pictures, u"PprType") == 2 && wanted.Get<float>(u"BlendTime") == 3 && yes(pictures, u"bPostProcessChanged") && real(pictures, u"UberPostProcessSettingsBlendStarTime") == 0,
                   "and when one goes, those that stay say how it looks");
            Expect(EndPicture(machine, state, pictures, &first) && byte(pictures, u"PprType") == 0 && looks(100), "or nobody does");
            yes(pictures, u"bEngineShuttingDown") = true;
            Expect(!EndPicture(machine, state, pictures, &third) && show(&second) == -1, "at the very end nothing changes");
            yes(pictures, u"bEngineShuttingDown") = false, list(pictures, u"MaterialInstances").count = 0, list(pictures, u"DesiredState").count = 0;
        }

        // The one chain that is drawn, and how the view looks, from turn to turn
        void Turns()
        {
            EngineState state;
            with_view(state);
            ScriptObject &info = make(u"Engine.WorldInfo"), &game_player = make(u"Engine.PlayerController"), &material = make(u"Engine.MaterialInstanceConstant"), &over_all = make(u"Engine.RenderEffectToTexture");
            state.levels.resize(1), state.levels[0].actors = { &info }, state.world = &info, state.transient = &make(u"Engine.Object");
            real(info, u"TimeSeconds") = real(info, u"RealTimeSeconds") = 10;
            in(pictures, u"LocalPlayer") = &player, in(player, u"Actor") = &game_player, yes(player, u"bOverridePostProcessSettings") = true, put(player, u"PlayerPostProcessChains", &info);
            byte(pictures, u"PprType") = 0, yes(pictures, u"bPostProcessChanged") = false;
            const auto turn = [&] { TickScreenPictures(machine, state, pictures); };
            const auto names = [&] {
                std::string all;
                const ScriptArray& effects = list(*in(pictures, u"GlobalPostProcessChain"), u"Effects");
                for (int32_t i = 0; i < effects.count; i++)
                {
                    const std::u16string path = machine.Program().Path(reinterpret_cast<ScriptObject**>(effects.data)[i]->type->id);
                    for (const char16_t letter : path.substr(path.rfind(u'.') + 1) + u" ")
                        all += char(letter);
                }
                return all;
            };
            turn();
            ScriptObject& drawn = *in(pictures, u"GlobalPostProcessChain");
            Expect(names().empty() && in(player, u"PlayerPostProcess") != &drawn, "at first a chain with nothing in it");

            const auto painted = [&](const char16_t* cls, uint8_t goes, ScriptObject* one) {
                const Members entry = more(pictures, u"MaterialInstances");
                ScriptObject& effect = make(cls);
                entry.Get<ScriptObject*>(u"Effect") = &effect, entry.Get<ScriptObject*>(u"Instance") = one, entry.Get<ScriptName>(u"ParameterName") = name(u"Shows");
                entry.Get<float>(u"BlendStartTime") = 8, entry.Get<float>(u"BlendDuration") = 4, entry.Get<uint8_t>(u"BlendState") = goes;
                return &effect;
            };
            ScriptObject& at_end = *painted(u"Engine.MaterialEffect", 0, &material);
            yes(at_end, u"bForceRenderLast") = true;
            ScriptObject& deep = *painted(u"Engine.DepthSimulationPostProcess", 0, nullptr);
            painted(u"Engine.UITexturePostProcess", 0, nullptr), painted(u"Engine.MaterialEffect", 0, nullptr);
            const auto shows = [&](std::initializer_list<ScriptObject*> effects) {
                const Members one = more(pictures, u"DesiredState");
                one.Get<ScriptObject*>(u"ProcessChain") = &chain(u"Some", effects), one.Get<bool>(u"EffectsDuplicationRequested") = true;
            };
            yes(over_all, u"bFirstPass") = yes(over_all, u"bShouldApplyUI") = true;
            shows({ &over_all, &make(u"Engine.MaterialEffect"), &make(u"Engine.UberPostProcessEffect") }), shows({ &make(u"OurEngine.WetLensPostProcessEffect"), &make(u"Engine.FXAA3PostProcess") });
            real(pictures, u"MaximumStereoscopy") = 0.5f, yes(pictures, u"bPostProcessChanged") = true, byte(pictures, u"PprType") = 2;
            turn();
            Expect(names() == "MaterialEffect RenderEffectToTexture MaterialEffect WetLensPostProcessEffect OurUberPostProcessEffect DepthSimulationPostProcess UITexturePostProcess FXAA3PostProcess ", "all that is shown, in the order in which it is drawn");
            Expect(count(pictures, u"GlobalPostProcessPosition") == 4 && !yes(pictures, u"bPostProcessChanged") && yes(pictures, u"bNeedsEffectDuplication") && !yes(over_all, u"bFirstPass") && !yes(over_all, u"bShouldApplyUI") && real(deep, u"MaxStereoscopy") == 0.5f, "each told what it needs");
            Expect(in(player, u"PlayerPostProcess") == &drawn && !yes(player, u"bOverridePostProcessSettings") && !list(player, u"PlayerPostProcessChains").count, "and the player sees it");
            ScriptObject& looks = *reinterpret_cast<ScriptObject**>(list(drawn, u"Effects").data)[4];
            Expect(yes(looks, u"ShouldApplyWetLensTexture") && at(material, u"ScalarParameterValues", 0).Get<float>(u"ParameterValue") == 0.5f, "with drops, and a picture that is half there");

            // From one look to another
            const Members last = Inside(machine, pictures, u"LastUberPostProcessSettings"), now = Inside(machine, pictures, u"CurrentUberPostProcessSettings"), wanted = Inside(machine, pictures, u"DesiredUberPostProcessSettings");
            const Members from = last.Inside(u"UPPSettings"), to = wanted.Inside(u"UPPSettings");
            for (const char16_t* on : { u"bEnabledBloom", u"bEnabledDOF", u"bEnabledColorCorrections", u"bEnabledHDR", u"HQDOFEnabled" })
                wanted.Get<bool>(on) = true, last.Get<bool>(on) = now.Get<bool>(on) = false;
            from.Get<float>(u"Bloom_Scale") = 9, to.Get<float>(u"Bloom_Scale") = 4, from.Get<float>(u"Bloom_Threshold") = 2, to.Get<float>(u"Bloom_Threshold") = 6, to.Get<float>(u"DOF_MaxFarBlurAmount") = 1;
            from.Get<Vector>(u"Scene_MidTones") = { 7, 7, 7 }, to.Get<Vector>(u"Scene_MidTones") = { 2, 3, 5 }, last.Get<float>(u"BorderDarkeningSize") = 1, wanted.Get<float>(u"BorderDarkeningSize") = 3;
            from.Get<uint8_t>(u"DOF_FocusType") = 0, to.Get<uint8_t>(u"DOF_FocusType") = 2;
            const auto tint = [](const Members& of, const char16_t* what, uint8_t r, uint8_t a) { of.Inside(what).Get<uint8_t>(u"R") = r, of.Inside(what).Get<uint8_t>(u"A") = a; };
            tint(from, u"Bloom_Tint", 200, 200), tint(to, u"Bloom_Tint", 255, 100), tint(from, u"DOF_ModulateBlurColor", 40, 255), tint(to, u"DOF_ModulateBlurColor", 40, 255);
            wanted.Get<float>(u"BlendTime") = 2, real(pictures, u"UberPostProcessSettingsBlendStarTime") = 9;
            turn();
            Expect(real(looks, u"BloomScale") == 2 && real(looks, u"BloomThreshold") == 4 && real(looks, u"MaxFarBlurAmount") == 0.5f && vector(looks, u"SceneMidTones") == Vector{ 1.5f, 2, 3 } && real(looks, u"DarkeningSize") == 2 && byte(looks, u"FocusType") == 1,
                   "half the way, where what was switched off counts for nothing");
            Expect(yes(looks, u"bEnableBloom") && yes(looks, u"bEnableDOF") && yes(looks, u"bEnableColorCorrections") && !yes(looks, u"bEnableHDRTonemapper") && !yes(looks, u"bEnableDepthOfFieldHQ"), "and what comes is on from the beginning");
            const auto part = [&](const char16_t* tint, size_t i) { return int32_t(reinterpret_cast<const uint8_t*>(&count(looks, tint))[i]); }; // alpha, red, green, blue
            Expect(std::abs(part(u"BloomTint", 1) - 186) <= 1 && std::abs(part(u"BloomTint", 0) - 50) <= 1 && std::abs(part(u"ModulateBlurColor", 1) - 40) <= 1, "colours go by their light");
            real(info, u"TimeSeconds") = 30, turn();
            Expect(real(looks, u"BloomScale") == 4 && yes(looks, u"bEnableHDRTonemapper") && yes(looks, u"bEnableDepthOfFieldHQ") && byte(looks, u"FocusType") == 2, "until it is there");

            // A camera with a look of its own
            ScriptObject &seeing = make(u"OurEngine.SeeingCamera"), &shown = make(u"OurEngine.ShownCamera");
            in(game_player, u"PlayerCamera") = &seeing, Inside(machine, seeing, u"ViewTarget").Get<ScriptObject*>(u"Target") = &shown;
            const Members own = Inside(machine, shown, u"CamOverridePostProcess");
            own.Get<float>(u"Bloom_Scale") = 11, own.Get<float>(u"Bloom_Threshold") = 12, own.Get<Vector>(u"Scene_Shadows") = { 1, 2, 3 }, own.Get<uint8_t>(u"DOF_FocusType") = 1, tint(own, u"Bloom_Tint", 3, 4);
            for (const char16_t* one : { u"bOverride_Bloom_Scale", u"bOverride_Scene_Shadows", u"bOverride_DOF_FocusType", u"bOverride_Bloom_Tint", u"bOverride_EnableBloom", u"bOverride_EnableDOF", u"bOverride_EnableSceneEffect" })
                own.Get<bool>(one) = true;
            turn();
            Expect(real(looks, u"BloomScale") == 4, "which does not count yet");
            real(shown, u"CamOverridePostProcessAlpha") = 1, turn();
            Expect(real(looks, u"BloomScale") == 11 && real(looks, u"BloomThreshold") == 6 && vector(looks, u"SceneShadows") == Vector{ 1, 2, 3 } && byte(looks, u"FocusType") == 1 && part(u"BloomTint", 1) == 3 && !yes(looks, u"bEnableBloom") && !yes(looks, u"bEnableDOF") &&
                       !yes(looks, u"bEnableColorCorrections") && now.Inside(u"UPPSettings").Get<float>(u"Bloom_Scale") == 4,
                   "says how it looks, but only as long as it is seen");
            in(game_player, u"PlayerCamera") = nullptr;

            // A picture that goes, the engine's own kind of look, and pictures that nothing here can draw
            at(pictures, u"MaterialInstances", 0).Get<uint8_t>(u"BlendState") = 2, turn();
            Expect(list(pictures, u"MaterialInstances").count == 4 && at(material, u"ScalarParameterValues", 0).Get<float>(u"ParameterValue") == 0.5f, "a picture goes slowly");
            real(info, u"RealTimeSeconds") = 12, turn();
            Expect(list(pictures, u"MaterialInstances").count == 3 && yes(pictures, u"bPostProcessChanged"), "and is taken away in the end");
            list(pictures, u"DesiredState").count = 1, byte(pictures, u"PprType") = 1, turn();
            Expect(names() == "MaterialEffect RenderEffectToTexture UberPostProcessEffect DepthSimulationPostProcess UITexturePostProcess " && real(*reinterpret_cast<ScriptObject**>(list(drawn, u"Effects").data)[2], u"BloomScale") == 4, "the engine's own look");
            shows({ &make(u"Engine.RenderPostProcessToTexture") }), yes(pictures, u"bPostProcessChanged") = true;
            Expect(fails([&] { turn(); }, "draws into a picture"), "what draws into another picture is not there yet");
            for (const char16_t* one : { u"DesiredState", u"MaterialInstances" })
                list(pictures, one).count = 0;
            in(pictures, u"GlobalPostProcessChain") = nullptr, count(pictures, u"GlobalPostProcessPosition") = 0, byte(pictures, u"PprType") = 0, yes(pictures, u"bPostProcessChanged") = false;
        }

        void Drops()
        {
            EngineState state;
            with_view(state);
            ScriptObject &info = make(u"Engine.WorldInfo"), &lens = make(u"SHGame.WetLensCameraComponent"), &again = make(u"SHGame.WetLensCameraComponent");
            state.levels.resize(1), state.levels[0].actors = { &info }, state.transient = &info;
            for (ScriptObject* one : { &lens, &again })
                Field<std::u16string>(machine, *one, u"WetLensPostProcessName") = u"DropsOnLens";
            WetLens(machine, state, lens);
            ScriptObject& effect = *in(lens, u"PPEffect");
            Expect(over_view() == 1 && count(effect, u"ComponentRefCount") == 1 && PictureNamed(machine, pictures, u"DropsOnLens"), "drops on the lens are a picture of their own");
            WetLens(machine, state, again);
            Expect(over_view() == 1 && in(again, u"PPEffect") == &effect && count(effect, u"ComponentRefCount") == 2, "one for all who want them");
            DryLens(machine, state, again), DryLens(machine, state, again);
            Expect(over_view() == 1 && !in(again, u"PPEffect") && count(effect, u"ComponentRefCount") == 1, "as long as somebody does");

            const auto splash = [&](float strength) { return Splash(machine, lens, strength), real(effect, u"LastSplashStrength"); };
            Expect(splash(0.25f) == 0.25f && splash(0.125f) == 0.25f && splash(0.5f) == 0.5f && splash(7) == 1 && (real(effect, u"LastSplashStrength") = 0, splash(-1)) == 0, "the strongest splash counts, up to 1");
            Expect(fails([&] { Splash(machine, again, 1); }, "pictures over the screen"), "a dry lens has none");

            // New drops, and old ones that go
            ScriptObject& paint = make(u"Engine.MaterialInstanceConstant");
            in(effect, u"RenderTarget") = &info, in(effect, u"TexApplyMaterial") = &paint, in(effect, u"SplashTex") = &make(u"Engine.Texture2D"), count(*in(effect, u"SplashTex"), u"SizeX") = 64;
            real(info, u"TimeSeconds") = 10, real(effect, u"LastUpdateTime") = 9.5f, real(effect, u"DecayTime") = 2, real(effect, u"SecondaryDecayTime") = 4;
            const auto drop = [&](int32_t i) { return at(effect, u"WaterSplashes", i); };
            for (const float strong : { 1.0f, 0.2f, 0.75f })
                more(effect, u"WaterSplashes").Get<float>(u"Intensity") = strong;
            drop(0).Get<float>(u"SecondaryIntensity") = 1, drop(2).Get<float>(u"SecondaryIntensity") = 0.0625f;
            WetLens(machine, state, again);
            const ScriptArray& drops = list(effect, u"WaterSplashes");
            Expect(drops.count == 2 && drop(0).Get<float>(u"Intensity") == 0.75f && drop(1).Get<float>(u"Intensity") == 0.5f && drop(0).Get<float>(u"SecondaryIntensity") == 0.875f && drop(1).Get<float>(u"SecondaryIntensity") == 0, "drops grow faint and go");
            Expect(list(paint, u"ScalarParameterValues").count == 1 && at(paint, u"ScalarParameterValues", 0).Get<ScriptName>(u"ParameterName") == name(u"3DTV"), "none is seen in depth");
            const auto comes = [&](float strength) {
                list(effect, u"WaterSplashes").count = 0, real(effect, u"LastSplashStrength") = strength, WetLens(machine, state, again);
                return drops.count;
            };
            Expect(comes(0) == 0 && comes(0.05f) == 0 && comes(0.15f) == 1 && comes(1) == 2, "a stronger splash brings more, but two at most");
            bool fits = true;
            for (int i = 0; i < 50; i++)
            {
                comes(1);
                for (int32_t k = 0; k < 2; k++)
                {
                    const Vector& where = drop(k).Get<Vector>(u"Position");
                    const float strong = drop(k).Get<float>(u"Intensity"), size = drop(k).Get<float>(u"Size");
                    fits &= where.x >= 0 && where.x <= 1.001f && where.y >= 0 && where.y <= 1.001f && where.z == 0 && strong >= 0.25f && strong <= 0.751f && drop(k).Get<float>(u"SecondaryIntensity") == 1 && size >= 32 && size <= 64.01f;
                }
            }
            Expect(fits, "somewhere on it, and not all of them alike");

            count(effect, u"ComponentRefCount") = 1;
            DryLens(machine, state, lens);
            Expect(over_view() == 0 && !in(lens, u"PPEffect"), "when nobody wants them any more the picture goes");
            in(lens, u"PPEffect") = &effect, in(view, u"PostProcessManager") = nullptr;
            DryLens(machine, state, lens);
            Expect(in(lens, u"PPEffect") == &effect, "without pictures nothing happens");
            Expect(fails([&] { WetLens(machine, state, lens); }, "pictures over the screen"), "nor does one get wet");
            in(view, u"PostProcessManager") = &pictures;
        }

        // ---- Somebody who slides ----

        struct Sliding
        {
            Actor a;
            Branch slide = {}, things = {};
            ScriptObject *ways = nullptr, *straight = nullptr, *own = nullptr, *before = nullptr, *action = nullptr, *mind = nullptr, *input = nullptr;
            Person& p() { return *a.p; }
            ScriptObject& state() { return *a.body; }
        };
        auto sliding(bool begins = true)
        {
            Sliding s{ able(u"SHGame.AnimStateSlide", u"SHGame.PawnActionSlideStart") };
            Person& p = s.p();
            ScriptObject& mesh = with_bones(p);
            with_view(p.state), list(pictures, u"DesiredState").count = 0;
            Skeleton& skeleton = p.state.skeletons[in(mesh, u"SkeletalMesh")];
            count(mesh, u"bForceRefpose") = count(mesh, u"bIgnoreControllers") = 1; // these animations hold nothing
            skeleton.details = { { { 0, 1, 2 }, {}, false } }, skeleton.rest = { { { 0, 0, 0, 1 }, {} }, { { 0, 0, 0, 1 }, { 0, 0, kHipsUp } }, { { 0, 0, 0, 1 }, { 0, 0, 50 } } };
            list(*p.state.engine, u"GamePlayers").count = 1;
            s.slide = grow(p, *p.body, u"Slide", { u"SlideStart", u"Slide", u"SlideFalling" }), s.things = grow(p, *p.arms, u"Items_ADD", { u"None" });
            s.ways = &node(p, u"Engine.AnimNodeBlendList");
            for (int i = 0; i < 3; i++)
                below(*s.ways, animation(p, 1)), InsertInArray(ElementOf(machine, *s.ways, u"TargetWeight"), list(*s.ways, u"TargetWeight"), i, 1);
            at(*s.slide.node, u"Children", 1).Get<ScriptObject*>(u"Anim") = s.ways, put(*s.ways, u"ParentNodes", s.slide.node);

            // Other solid bodies while they slide: only the hips
            ScriptObject &own = *(s.own = &make(u"Engine.PhysicsAsset")), &like = *(in(own, u"DefaultInstance") = &make(u"Engine.PhysicsAssetInstance")), &one = make(u"Engine.RB_BodyInstance"), &state = s.state();
            s.before = in(mesh, u"PhysicsAsset"), put(own, u"BodySetup", &hips_setup), yes(one, u"bEnableCollisionResponse") = true, put(like, u"Bodies", &one), yes(like, u"bInitBodies") = true;
            in(state, u"PhysicsAsset") = &own;

            ScriptObject &skin = *in(mesh, u"SkeletalMesh"), &spray = make(u"Engine.ParticleSystem");
            for (const char16_t* n : { u"Slide", u"SlideLH", u"SlideRH" })
            {
                ScriptObject& socket = make(u"Engine.SkeletalMeshSocket");
                named(socket, u"SocketName") = name(n), named(socket, u"BoneName") = name(n[5] ? u"Head" : u"Hips"), put(skin, u"Sockets", &socket);
            }
            in(state, u"SlideParticle") = in(state, u"SlideLHParticle") = in(state, u"SlideRHParticle") = &spray;
            for (const auto& [n, value] : { std::pair{ u"DamageTestDelay", 0.5f }, { u"SplashGenMinDelayTime", 2.0f }, { u"SplashGenMaxDelayTime", 3.0f }, { u"SplashGenMinAmount", 0.25f }, { u"SplashGenMaxAmount", 0.5f }, { u"SlideStartVelocity", 100.0f },
                     { u"ImpulseScale", 2.0f }, { u"DelayBetweenImpulses", 0.75f }, { u"MaxImpactSounds", 2.0f }, { u"AutoDestructionSpeed", -100000.0f } })
                real(state, n) = value;
            ScriptObject &mind = *(s.mind = p.mind = in(*p.person, u"Controller") = &make(u"SHGame.SHPlayerController")), &input = *(s.input = in(mind, u"PlayerInput") = &make(u"Engine.PlayerInput"));
            (void)input;
            in(mind, u"Pawn") = p.person, in(player, u"Actor") = &mind;
            s.action = &make(u"SHGame.PawnActionSlideStart");
            if (begins)
                ask(p, *s.action);
            return s;
        }
        auto hips(Person& p) { return HipsOf(machine, p.state, *p.mesh); }
        auto sound(const char16_t* cls = u"Engine.AudioComponent") -> ScriptObject&
        {
            ScriptObject &one = make(cls), &cue = *(in(one, u"SoundCue") = &make(u"Engine.SoundCue"));
            in(cue, u"FirstNode") = &make(u"Engine.Object"), real(cue, u"Duration") = 2, real(one, u"VolumeMultiplier") = real(one, u"PitchMultiplier") = 1;
            return one;
        }
        auto joints(Sliding& s) -> std::array<SolidWorld::Id, 3>
        {
            const auto known = s.p().state.solid->slides.find(&s.state());
            return known == s.p().state.solid->slides.end() ? std::array<SolidWorld::Id, 3>{} : known->second;
        }
        auto joined(Sliding& s)
        {
            int n = 0;
            for (const SolidWorld::Id one : joints(s))
                n += one && solid(s.p()).AreJoined(one);
            return n;
        }

        void Slopes()
        {
            const auto row = [](const Matrix& a, size_t i) { return Vector{ a.m[i][0], a.m[i][1], a.m[i][2] }; };
            const Matrix level = SlopeAt({ 0, 0, 1 }, { 1, 2, 3 }), steep = SlopeAt({ kPart, 0, kPart }, { 1, 2, 3 }), wall = SlopeAt({ 0, 1, 0 }, {});
            Expect(row(level, 0) == Vector{ 1, 0, 0 } && row(level, 3) == Vector{} && level.m[3][3] == 1, "where it is level there is no slope");
            Expect(Near(row(steep, 0), { kPart, 0, -kPart }) && Near(row(steep, 1), { 0, 1, 0 }) && row(steep, 2) == Vector{ kPart, 0, kPart } && row(steep, 3) == Vector{ 1, 2, 3 }, "a slope goes down, across and up");
            Expect(Near(row(wall, 0), { 0, 0, -1 }) && Near(row(wall, 1), { -1, 0, 0 }), "a wall goes down only");
            Matrix body;
            body.m[0][1] = 1, body.m[1][2] = -1, body.m[2][0] = 1, body.m[3][0] = 5, body.m[3][3] = 1;
            const Matrix up = UprightOf(body);
            Expect(row(up, 0) == Vector{ 0, -1, 0 } && row(up, 2) == Vector{ 0, 0, 1 } && row(up, 1) == Vector{ 1, 0, 0 } && row(up, 3) == Vector{ 5, 0, 0 } && up.m[3][3] == 1, "hips look backwards, and their y is down");
        }

        void Beginning()
        {
            Sliding s = sliding(false);
            Person& p = s.p();
            const Members in_hand = more(*p.arms, u"ActiveChild");
            in_hand.Get<float>(u"TargetWeight") = 1, in_hand.Get<float>(u"BlendTime") = 3, ask(p, *s.action);
            ScriptObject &state = s.state(), &mesh = *p.mesh, &man = *p.person;
            Expect(on_way(*p.body) == &state && status(*s.action) == ActionStatus::Done && yes(state, u"bInRagdoll") && !yes(state, u"bTransitionFinished") && held(p, 26), "somebody slides");
            Expect(in(mesh, u"PhysicsAsset") == s.own && in(state, u"OrigPhysicsAsset") == s.before && list(bones(p), u"Bodies").count == 1 && byte(man, u"Physics") == 10, "with other solid bodies than before, as a doll");
            Expect(joined(s) == 3 && hips(p) && solid(p).IsFree(hips(p)) && Near(solid(p).VelocityOf(hips(p)), { 100, 0, 0 }, 0.01f) && real(state, u"GlobalMass") == solid(p).MassOf(hips(p)) && real(state, u"GlobalMass") > 0, "kept upright, and at least this fast");
            Expect(yes(mesh, u"bNotifyRigidBodyCollision") && yes(man, u"bBlockActors") && yes(man, u"bCollideWorld") && yes(man, u"bCollideActors"), "they hear of what they run into");
            Expect(count(*s.slide.node, u"ActiveChildIndex") == 1 && in(state, u"SlideTree") == s.slide.node, "it is seen");
            for (const auto& [effect, bone] : { std::pair{ u"Slide_PSC", u"Hips" }, { u"SlideLH_PSC", u"Head" }, { u"SlideRH_PSC", u"Head" } })
            {
                ScriptObject* const one = in(state, effect);
                Expect(one && !yes(*one, u"bAutoActivate") && yes(*one, u"AbsoluteRotation") && !yes(*one, u"bIsActive") && in(*one, u"Template") == in(state, u"SlideParticle"), "water is ready to fly up");
                bool there = false;
                for (int32_t i = 0; i < list(mesh, u"Attachments").count; i++)
                    there |= at(mesh, u"Attachments", i).Get<ScriptObject*>(u"Component") == one && at(mesh, u"Attachments", i).Get<ScriptName>(u"BoneName") == name(bone);
                Expect(there, "where it belongs");
            }
            ScriptObject* const lens = in(state, u"WetLensCameraComponent");
            Expect(lens && in(*lens, u"PPEffect") && in(*lens, u"Owner") == &man && over_view() == 1 && real(state, u"SplashGenDelay") >= 2 && real(state, u"SplashGenDelay") <= 3, "and the lens is wet");
            const ScriptArray& on_arms = list(*p.arms, u"ActiveChild");
            for (int32_t i = 0; i < on_arms.count; i++)
                Expect(at(*p.arms, u"ActiveChild", i).Get<float>(u"TargetWeight") == 0 && at(*p.arms, u"ActiveChild", i).Get<float>(u"BlendTime") == 0, "nothing is in their hands");
            Expect(on_arms.count > 0 && SlideForbids(machine, state) == 1872 && (yes(state, u"bTransitionFinished") = true, SlideForbids(machine, state)) == 336, "less is allowed until it is over");
            yes(state, u"bTransitionFinished") = false;

            ScriptObject &hurt = make(u"SHGame.PawnActionDamage"), &use = make(u"SHGame.PawnActionActionPointUse"), &go = make(u"SHGame.PawnActionMove");
            Expect(SlideTakes(machine, p.state, state, &hurt) && status(hurt) == ActionStatus::Done && !yes(state, u"bTransitionFinished"), "nobody is seen to be hurt");
            Expect(!SlideTakes(machine, p.state, state, &go) && !SlideTakes(machine, p.state, state, nullptr) && !yes(state, u"bTransitionFinished"), "nothing else is taken");
            Expect(!SlideTakes(machine, p.state, state, &use) && yes(state, u"bTransitionFinished"), "but a place to act at ends it");
        }

        void Ending()
        {
            Sliding s = sliding();
            Person& p = s.p();
            ScriptObject &state = s.state(), &mesh = *p.mesh, &man = *p.person;
            const auto kept = joints(s);
            for (const char16_t* n : { u"AudioComp_SlideOnWetSurface", u"AudioComp_SlideOnDrySurface", u"AudioComp_HitWetSurface", u"AudioComp_HitDrySurface", u"AudioComp_Dying" })
                AttachToActor(machine, p.state, man, in(state, n) = &sound());
            ScriptObject &wet = *in(state, u"AudioComp_SlideOnWetSurface"), &hit_dry = *in(state, u"AudioComp_HitDrySurface"), &impact = sound();
            StartSound(machine, p.state, wet), AttachToActor(machine, p.state, man, &impact), StartSound(machine, p.state, impact);
            put(state, u"ImpactSoundsPlaying", &impact), put(state, u"ImpactSoundsPlaying", nullptr), put(state, u"ImpactSoundsFree", &wet), in(state, u"WetSurfacePhysMaterial") = in(state, u"DrySurfacePhysMaterial") = &matter;
            ScriptObject &later = *(in(*p.body, u"m_ActiveAction") = &make(u"SHGame.PawnActionSlideStart")), &lens = *in(state, u"WetLensCameraComponent");
            yes(state, u"bTransitionFinished") = true, LeaveSlide(machine, p.state, state);
            Expect(status(later) == ActionStatus::Done && !in(lens, u"Owner"), "what they do is done");
            Expect(!held(p, 26) && in(mesh, u"PhysicsAsset") == s.before && !in(state, u"OrigPhysicsAsset") && list(bones(p), u"Bodies").count == 2 && held_fast(p) && byte(man, u"Physics") == 2, "then they are as before, and fall");
            Expect(!p.state.solid->slides.contains(&state) && !solid(p).AreJoined(kept[0]) && real(mesh, u"PhysicsWeight") == 0 && yes(mesh, u"bUpdateKinematicBonesFromAnimation") && !yes(mesh, u"bNotifyRigidBodyCollision"), "nothing holds them");
            Expect(!in(state, u"Slide_PSC") && !in(state, u"SlideLH_PSC") && !in(state, u"SlideRH_PSC") && !list(mesh, u"Attachments").count && !in(state, u"WetLensCameraComponent") && over_view() == 0, "the water is gone");
            Expect(!IsPlaying(machine, &wet) && !IsPlaying(machine, &impact) && !in(wet, u"Owner") && !in(impact, u"Owner") && in(hit_dry, u"Owner") == &man && !in(state, u"AudioComp_SlideOnWetSurface") && !in(state, u"AudioComp_HitDrySurface") && !in(state, u"AudioComp_Dying"), "nothing is heard");
            Expect(!in(state, u"WetSurfacePhysMaterial") && !in(state, u"DrySurfacePhysMaterial") && !list(state, u"ImpactSoundsPlaying").count && !list(state, u"ImpactSoundsFree").count, "or remembered");
            Expect(count(*s.things.node, u"ActiveChildIndex") == 0, "and the things in the hands are seen again");
        }

        void Dying()
        {
            Sliding s = sliding();
            Person& p = s.p();
            EndStates(machine, p.state, *p.mesh);
            Expect(in(*p.mesh, u"PhysicsAsset") == s.before && byte(*p.person, u"Physics") == 10 && real(*p.mesh, u"PhysicsWeight") == 1 && free(p) && joined(s) == 0 && over_view() == 0, "the dead go on as a doll that nothing holds");
        }

        void Without()
        {
            {
                Sliding s = sliding(false);
                in(s.state(), u"PhysicsAsset") = nullptr;
                ask(s.p(), *s.action);
                Expect(real(s.state(), u"GlobalMass") == 70 && !yes(s.state(), u"bInRagdoll") && yes(s.state(), u"bTransitionFinished") && !held(s.p(), 26) && over_view() == 0, "without other solid bodies nobody slides");
                TickSlide(machine, s.p().state, s.state(), 0.1f);
                Expect(real(s.state(), u"SlideDurationTime") == 0, "and no time passes");
                EndSliding(machine, s.p().state, s.state(), true);
                Expect(byte(*s.p().person, u"Physics") == 1, "nor does it end");
            }
            {
                // The animation of the beginning is over
                Sliding s = sliding(false);
                Person& p = s.p();
                ScriptObject* const own = std::exchange(in(s.state(), u"PhysicsAsset"), nullptr);
                EnterSlide(machine, p.state, s.state());
                in(s.state(), u"PhysicsAsset") = own;
                const auto hears = [&](ScriptObject& stage, int32_t which) { SlideHearsOfEnd(machine, p.state, s.state(), stage, *s.slide.node, *at(*s.slide.node, u"Children", which).Get<ScriptObject*>(u"Anim")); };
                hears(*p.arms, 0), hears(*p.body, 1), SlideHearsOfEnd(machine, p.state, s.state(), *p.body, *p.on_way, *p.passage);
                const bool none = !yes(s.state(), u"bInRagdoll");
                hears(*p.body, 0);
                Expect(none && yes(s.state(), u"bInRagdoll") && !yes(s.state(), u"bTransitionFinished") && count(*s.slide.node, u"ActiveChildIndex") == 1, "after the animation of the beginning they slide too");
                in(s.state(), u"PhysicsAsset") = nullptr, hears(*p.body, 0);
                Expect(yes(s.state(), u"bTransitionFinished"), "or it is over");
            }
        }

        void Impacts()
        {
            Sliding s = sliding();
            Person& p = s.p();
            ScriptObject &state = s.state(), &man = *p.person, &cue = *in(sound(), u"SoundCue");
            const ScriptArray &playing = list(state, u"ImpactSoundsPlaying"), &spare = list(state, u"ImpactSoundsFree");
            const auto hear = [&] { return HearImpact(machine, p.state, state, &cue, { 1, 2, 3 }), playing.count; };
            const auto one = [&](const ScriptArray& all, int32_t i) -> ScriptObject& { return *reinterpret_cast<ScriptObject**>(all.data)[i]; };
            HearImpact(machine, p.state, state, nullptr, {});
            Expect(!playing.count && hear() == 1 && in(one(playing, 0), u"SoundCue") == &cue && in(one(playing, 0), u"Owner") == &man && IsPlaying(machine, &one(playing, 0)) && vector(one(playing, 0), u"Location") == Vector{ 1, 2, 3 } && real(one(playing, 0), u"AdjustVolumeTargetVolume") == 1,
                   "a blow is heard");
            ScriptObject &first = one(playing, 0);
            Expect(hear() == 2 && hear() == 2, "as many at once as there may be");
            ScriptObject& second = one(playing, 1);
            ClearImpacts(machine, p.state, state);
            Expect(playing.count == 2 && !spare.count, "they stay as long as they last");
            yes(second, u"bFinished") = true, ClearImpacts(machine, p.state, state);
            Expect(playing.count == 1 && spare.count == 1 && &one(spare, 0) == &second && !in(second, u"Owner"), "then they wait for the next");
            real(second, u"PlaybackTime") = 4;
            Expect(hear() == 2 && !spare.count && &one(playing, 1) == &second && in(second, u"Owner") == &man && real(second, u"AdjustVolumeStartTime") == 0 && real(second, u"AdjustVolumeStopTime") == 0, "and are heard again");
            yes(first, u"bFinished") = yes(second, u"bFinished") = true, ClearImpacts(machine, p.state, state);
            Expect(playing.count == 1 && spare.count == 1 && &one(playing, 0) == &second, "the first one that comes to its place waits, as in the original");
            real(state, u"MaxImpactSounds") = 0, list(state, u"ImpactSoundsPlaying").count = 0;
            Expect(hear() == 0, "or there are none at all");
            real(state, u"MaxImpactSounds") = 2, real(cue, u"Duration") = 0.5f, real(cue, u"MaxAudibleDistance") = 100, vector(*s.mind, u"Location") = { 1, 2, 200 };
            Expect(hear() == 0 && (vector(*s.mind, u"Location").z = 102, hear()) == 1, "a short one only for ears that are near");
            list(state, u"ImpactSoundsPlaying").count = 0;
            in(*s.mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera");
            Expect((vector(*s.mind, u"Location").z = 500, hear()) == 1, "which are where the camera is");
            Inside(machine, *in(*s.mind, u"PlayerCamera"), u"CameraCache").Inside(u"POV").Get<Vector>(u"Location") = { 1, 102.5f, 3 }, list(state, u"ImpactSoundsPlaying").count = 0;
            Expect(hear() == 0, "not where the player is");
            real(cue, u"Duration") = 0, in(cue, u"FirstNode") = nullptr;
            Expect((hear(), real(cue, u"Duration")) == 0, "one without a file has no length");
        }

        void Meetings()
        {
            Sliding s = sliding();
            Person& p = s.p();
            ScriptObject &state = s.state(), &man = *p.person, &wall = make(u"Engine.Actor"), &rock = make(u"Engine.PhysicalMaterial"), &skin = make(u"Engine.PhysicalMaterial"), &moss = make(u"Engine.PhysicalMaterial");
            real(state, u"MinimalImpactVelocity") = 50, real(state, u"MaximalImpactVelocity") = 250, count(state, u"MinimalImpactDamage") = 10, count(state, u"MaximalImpactDamage") = 30, real(state, u"IgnoreContactAngle") = 45;
            real(state, u"MaxSpeedReduction") = 0.5f, real(state, u"GenSoundMinImpactVelocity") = 20, real(state, u"SlideDurationTime") = 1;
            ScriptObject &cue = *in(sound(), u"SoundCue"), &special = *in(sound(), u"SoundCue"), &surface = make(u"SHGame.SHSemanticMaterial2_Standard"), &about = make(u"SHGame.SHSemanticMaterial2Def_Standard");
            p.state.surfaces = &make(u"SHGame.SHSemanticMaterial2Manager"), in(*p.state.surfaces, u"m_DefMaterialStandard") = &surface, put(surface, u"m_Definitions", &about);
            Inside(machine, about, u"m_Melee").Get<ScriptObject*>(u"m_Sound") = &cue;
            const ScriptArray& heard = list(state, u"ImpactSoundsPlaying");
            const auto hurts = [&](Vector v, Vector n, std::array<ScriptObject*, 2> matter, Vector there = {}, int32_t body = 0, ScriptObject* other = nullptr) {
                solid(p).SetVelocity(hips(p), v, {});
                ScriptObject& ears = told_of_harm(p);
                const SolidTouch touch{ { 7, 8, 9 }, n, 0, { there, Vector{} }, matter };
                SlideMeets(machine, p.state, state, { &man, p.mesh, body }, { other ? other : &wall, nullptr, 0 }, { &touch, 1 });
                in(man, u"Controller") = p.mind = s.mind;
                return list(ears, u"m_OtherRequests").count ? harm_in(ears, 0).Get<int32_t>(u"m_Damage") : 0;
            };
            Expect(hurts({ 150, 0, 0 }, { -1, 0, 0 }, { &skin, &rock }) == 20, "running into something hurts, the more the faster they are");
            Expect(hurts({ 300, 0, 0 }, { -1, 0, 0 }, { &skin, &rock }) == 30 && hurts({ 50, 0, 0 }, { -1, 0, 0 }, { &skin, &rock }) == 0 && hurts({ -150, 0, 0 }, { -1, 0, 0 }, { &skin, &rock }) == 20, "up to a limit, and not when they are slow");
            {
                solid(p).SetVelocity(hips(p), { 150, 0, 0 }, {});
                ScriptObject& ears = told_of_harm(p);
                const std::array<SolidTouch, 3> many{ SolidTouch{ { 1, 0, 0 }, { -0.5f, 0, 0 }, 0, {}, { &skin, &rock } }, { { 2, 0, 0 }, { -1, 0, 0 }, 0, {}, { &skin, &rock } }, { { 3, 0, 0 }, { -0.5f, 0, 0 }, 0, {}, { &skin, &rock } } };
                HearMeeting(machine, p.state, man, { &man, p.mesh, 0 }, { &wall, nullptr, 0 }, many);
                in(man, u"Controller") = p.mind = s.mind;
                const Members news = harm_in(ears, 0);
                Expect(list(ears, u"m_OtherRequests").count == 1 && news.Get<int32_t>(u"m_Damage") == 20 && news.Get<Vector>(u"m_Location") == Vector{ 2, 0, 0 } && Near(news.Get<Vector>(u"m_Momentum"), { 150, 0, 0 }) && news.Get<ScriptObject*>(u"m_Instigator") == &man &&
                           news.Get<ScriptObject*>(u"m_DamageType") == kind(u"SHGame.SHDamageType_NoAnimReactionNoCamera"),
                       "the worst of all counts, and they did it themselves");
            }
            Expect(hurts({ 0, 0, -150 }, { 0, 0, 1 }, { &skin, &rock }) == 0 && hurts({ 0, 0, -150 }, { 0, 0.72f, 0.69f }, { &skin, &rock }) == 20 - 5, "what they slide on does not");
            Expect(hurts({ 150, 0, 0 }, { -1, 0, 0 }, { nullptr, &rock }) == 0 && hurts({ 150, 0, 0 }, { -1, 0, 0 }, { &skin, nullptr }) == 0 && hurts({ 150, 0, 0 }, { -1, 0, 0 }, { &rock, &rock }) == 0, "nor what is made of nothing, or of the same");
            put(state, u"IgnoredPhysicalMaterials", nullptr), put(state, u"IgnoredPhysicalMaterials", &moss);
            Expect(hurts({ 150, 0, 0 }, { -1, 0, 0 }, { &skin, &moss }) == 0 && hurts({ 150, 0, 0 }, { -1, 0, 0 }, { &moss, &rock }) == 0, "nor what is soft");
            Expect(hurts({ 150, 0, 0 }, { -1, 0, 0 }, { &skin, &rock }, {}, 0, &man) == 0 && hurts({ 150, 0, 0 }, { -1, 0, 0 }, { &skin, &rock }, {}, 1) == 0 && hurts({ 150, 0, 0 }, { -1, 0, 0 }, { &skin, &rock }, {}, -1) == 0, "nor they themselves");
            real(state, u"SlideDurationTime") = 0.5f;
            Expect(hurts({ 150, 0, 0 }, { -1, 0, 0 }, { &skin, &rock }) == 0, "nor anything at the very beginning"), real(state, u"SlideDurationTime") = 1;
            real(state, u"MaximalImpactVelocity") = 50;
            Expect(hurts({ 150, 0, 0 }, { -1, 0, 0 }, { &skin, &rock }) == 0, "limits must be apart"), real(state, u"MaximalImpactVelocity") = 250;

            // Some bones do not feel it, unless it holds them up
            ScriptArray& tough = list(state, u"IgnoredBones");
            InsertInArray(ElementOf(machine, state, u"IgnoredBones"), tough, 0, 2), reinterpret_cast<ScriptName*>(tough.data)[1] = name(u"Hips");
            Expect(hurts({ 150, 0, 0 }, { -1, 0, 0 }, { &skin, &rock }) == 20 && hurts({ 150, 150, 0 }, { 0, -1, 0 }, { &skin, &rock }) == 0 && hurts({ 0, 150, 0 }, { 0, -1, 0 }, { &skin, &rock }) == 0, "some parts of them feel only what stops them");
            in(state, u"WetSurfacePhysMaterial") = &rock, in(state, u"DrySurfacePhysMaterial") = &moss;
            hurts({}, { -1, 0, 0 }, { &skin, &rock });
            Expect(!yes(state, u"bContactWithWetSurface"), "and not what they slide on"), tough.count = 0;
            hurts({}, { -1, 0, 0 }, { &skin, &rock });
            Expect(yes(state, u"bContactWithWetSurface") && !yes(state, u"bContactWithDrySurface"), "something wet");
            yes(state, u"bContactWithWetSurface") = false, hurts({}, { -1, 0, 0 }, { &moss, &skin });
            Expect(!yes(state, u"bContactWithWetSurface") && yes(state, u"bContactWithDrySurface"), "or dry");

            // It is heard
            Expect(!heard.count && (hurts({}, { 1, 0, 0 }, { &skin, &rock }, { 20, 0, 0 }), !heard.count), "nothing is heard of what is gentle");
            hurts({}, { 1, 0, 0 }, { &skin, &rock }, { 21, 0, 0 });
            const auto last = [&] { return heard.count ? in(*reinterpret_cast<ScriptObject**>(heard.data)[heard.count - 1], u"SoundCue") : nullptr; };
            Expect(heard.count == 1 && last() == &cue, "a blow sounds as what they hit");
            more(about, u"m_MeleeSpec").Get<ScriptObject*>(u"m_Sound") = &cue;
            const Members own = more(about, u"m_MeleeSpec");
            own.Get<uint8_t>(u"m_ID") = 3, own.Get<ScriptObject*>(u"m_Sound") = &special, hurts({}, { 1, 0, 0 }, { &skin, &rock }, { 21, 0, 0 });
            Expect(heard.count == 2 && last() == &special, "when a body hits it");
            p.state.surfaces = nullptr, list(state, u"ImpactSoundsPlaying").count = 0;

            ScriptObject& dying = *(in(state, u"AudioComp_Dying") = &sound());
            count(man, u"Health") = 21, hurts({ 150, 0, 0 }, { -1, 0, 0 }, { &skin, &rock });
            const bool lives = !IsPlaying(machine, &dying);
            count(man, u"Health") = 20, hurts({ 150, 0, 0 }, { -1, 0, 0 }, { &skin, &rock });
            Expect(lives && IsPlaying(machine, &dying), "and whoever dies of it cries out");

            const SolidTouch touch{ {}, { -1, 0, 0 }, 0, {}, { &skin, &rock } };
            solid(p).SetVelocity(hips(p), { 150, 0, 0 }, {});
            ScriptObject& ears = told_of_harm(p);
            SlideMeets(machine, p.state, state, { &man, nullptr, 0 }, { &wall, nullptr, 0 }, { &touch, 1 }), SlideMeets(machine, p.state, state, { &wall, p.mesh, 0 }, { nullptr, nullptr, 0 }, { &touch, 1 });
            Expect(!list(ears, u"m_OtherRequests").count, "only people with bones are hurt");

            // What a script says happens to them
            RegisterPlayerTurns(machine, p.state);
            const Members told = Inside(machine, make(u"SHGameAI.SHAIDamageInfo"), u"m_PawnDamageInfo");
            told.Get<int32_t>(u"m_Damage") = 17;
            const ScriptFunction& tells = *machine.FindFunction(man, name(u"GetDamage"));
            machine.Event(man, tells, [&](std::byte* block) { CopyValues(told.Type(), block + tells.parameters[0]->offset, told.Data()); });
            Expect(list(ears, u"m_OtherRequests").count == 1 && harm_in(ears, 0).Get<int32_t>(u"m_Damage") == 17, "scripts hurt somebody in the same way");
        }

        void Settings()
        {
            Sliding s = sliding();
            Person& p = s.p();
            ScriptObject &state = s.state(), &op = make(u"SHGame.SeqAct_SetSlideParams"), &before = sound(), &other = make(u"Engine.PlayerController");
            more(op, u"InputLinks"), more(op, u"OutputLinks");
            in(*p.info, u"ControllerList") = &other, in(other, u"NextController") = s.mind;
            const auto names = { std::pair{ u"AudioComp_SlideOnWetSurface", u"SlideOnWetSurface" }, { u"AudioComp_SlideOnDrySurface", u"SlideOnDrySurface" }, { u"AudioComp_HitWetSurface", u"HitWetSurface" }, { u"AudioComp_HitDrySurface", u"HitDrySurface" }, { u"AudioComp_Dying", u"Dying" } };
            for (const auto& [to, from] : names)
                in(op, from) = &sound();
            in(op, u"WetSurfacePhysicalMaterial") = &matter, in(op, u"DrySurfacePhysicalMaterial") = &before;
            AttachToActor(machine, p.state, *p.person, in(state, u"AudioComp_SlideOnWetSurface") = &before);
            const auto fired = [&] { return at(op, u"OutputLinks", 0).Get<bool>(u"bHasImpulse"); };
            SetSlideParameters(machine, p.state, op);
            Expect(!fired() && in(state, u"AudioComp_SlideOnWetSurface") == &before, "nobody asks for it");
            at(op, u"InputLinks", 0).Get<bool>(u"bHasImpulse") = true;
            Expect(ActivateLevelStep(machine, p.state, op, 0x82C0E950), "it is one of the steps of a level");
            bool all = true;
            for (const auto& [to, from] : names)
                all &= in(state, to) == in(op, from) && in(*in(op, from), u"Owner") == p.person;
            Expect(fired() && all && !in(before, u"Owner") && in(state, u"WetSurfacePhysMaterial") == &matter && in(state, u"DrySurfacePhysMaterial") == &before, "a level says how it sounds and what is wet");
            at(op, u"OutputLinks", 0).Get<bool>(u"bHasImpulse") = false, in(op, u"HitDrySurface") = nullptr, SetSlideParameters(machine, p.state, op);
            Expect(fired() && !in(state, u"AudioComp_HitDrySurface"), "or that nothing is heard");
            at(op, u"OutputLinks", 0).Get<bool>(u"bHasImpulse") = false, in(*p.body, u"m_TransitionState") = p.stand, SetSlideParameters(machine, p.state, op);
            Expect(!fired(), "only for somebody who slides");
            in(*p.body, u"m_TransitionState") = &state, in(*p.mesh, u"Animations") = nullptr, SetSlideParameters(machine, p.state, op), in(*p.mesh, u"Animations") = p.tree;
            Expect(!fired(), "with animations");
            in(*p.info, u"ControllerList") = &other, in(other, u"NextController") = nullptr, SetSlideParameters(machine, p.state, op);
            Expect(!fired(), "and a player");
        }

        void Stretching()
        {
            Sliding s = sliding(false);
            Person& p = s.p();
            ScriptObject &state = s.state(), &mesh = *p.mesh;
            in(state, u"PhysicsAsset") = in(mesh, u"PhysicsAsset"), ask(p, *s.action); // both bones have solid bodies
            const auto put_at = [&](float hips_z, float head_z) {
                for (int32_t i = 0; i < 2; i++)
                    solid(p).Put(body(p, i), place({ 0, 0, 42.19f + (i ? head_z : hips_z) }));
                yes(mesh, u"bHasHadPhysicsBlendedIn") = false, BeforeMeshMoves(machine, p.state, mesh);
            };
            const auto up = [&](const char16_t* which, int32_t bone) { return at(mesh, which, bone).Get<Vector>(u"Translation").z; };
            put_at(kHipsUp, kHipsUp + 50);
            const ScriptArray& lengths = list(state, u"BoneLengths");
            Expect(yes(state, u"bBoneLengthsSet") && lengths.count == 2 && std::abs(reinterpret_cast<float*>(lengths.data)[0] - kHipsUp) < 0.1f && std::abs(reinterpret_cast<float*>(lengths.data)[1] - 50) < 0.1f, "how long their bones are");
            yes(state, u"bInRagdoll") = yes(state, u"bBoneLengthsSet") = false, PlaceBySlide(machine, p.state, state);
            Expect(yes(state, u"bBoneLengthsSet"), "also of somebody who doesn't lie on the slope"), yes(state, u"bInRagdoll") = true;
            put_at(kHipsUp, kHipsUp + 51.5f);
            Expect(std::abs(up(u"SpaceBases", 2) - kHipsUp - 51.5f) < 0.05f, "a little longer is as well");
            put_at(kHipsUp, kHipsUp + 80);
            Expect(std::abs(up(u"SpaceBases", 2) - kHipsUp - 52) < 0.05f && std::abs(up(u"LocalAtoms", 2) - 52) < 0.05f && std::abs(Row(solid(p).PlaceOf(body(p, 1)), 3).z - 42.19f - kHipsUp - 52) < 0.05f && std::abs(up(u"SpaceBases", 1) - kHipsUp) < 0.05f, "but nobody gets longer than that");
            put_at(kHipsUp + 30, kHipsUp + 80);
            Expect(std::abs(up(u"SpaceBases", 1) - kHipsUp - 2) < 0.05f && std::abs(up(u"SpaceBases", 2) - kHipsUp - 52) < 0.05f && std::abs(Row(solid(p).PlaceOf(body(p, 1)), 3).z - 42.19f - kHipsUp - 52) < 0.05f, "and what is further out comes along");
            put_at(kHipsUp, kHipsUp + 10);
            Expect(std::abs(up(u"SpaceBases", 2) - kHipsUp - 10) < 0.05f, "shorter they may be");
            lengths.count ? void(list(state, u"BoneLengths").count = 1) : void();
            Expect(fails([&] { PlaceBySlide(machine, p.state, state); }, "more solid parts"), "their parts must be known");
            yes(state, u"bBoneLengthsSet") = false, named(head_setup, u"BoneName") = name(u"Tail");
            Expect(fails([&] { PlaceBySlide(machine, p.state, state); }, "none of their bones"), "each of them is a bone"), named(head_setup, u"BoneName") = name(u"Head");
            in(mesh, u"PhysicsAsset") = nullptr;
            Expect(fails([&] { PlaceBySlide(machine, p.state, state); }, "without solid bones"), "and there must be some");
        }

        void Steering()
        {
            Sliding s = sliding();
            Person& p = s.p();
            ScriptObject &state = s.state(), &man = *p.person;
            const float mass = real(state, u"GlobalMass");
            const auto goes = [&](float seconds) { TickSlide(machine, p.state, state, seconds); return solid(p).VelocityOf(hips(p)); };
            const auto stands = [&](const Vector& v = {}) { solid(p).SetVelocity(hips(p), v, {}); };
            stands();
            Expect(goes(0.1f) == Vector{} && real(state, u"SlideDurationTime") == 0.1f && real(state, u"ImpulseDelayTime") == 0 && mass > 0, "they do not steer");
            real(*s.input, u"RawJoyRight") = 0.5f;
            Expect(Near(goes(0.1f), { 0, 1, 0 }, 0.01f) && real(state, u"ImpulseDelayTime") == 0.75f, "they push themselves to a side");
            Expect(Near(goes(0.25f), { 0, 1, 0 }, 0.01f) && real(state, u"ImpulseDelayTime") == 0.5f, "but not all the time");
            Field<Rotator>(machine, man, u"ViewRotation") = { 500, 16384, 0 }, stands();
            Expect(Near(goes(0.5f), { -1, 0, 0 }, 0.01f), "to the side as they see it");
            Expect(count(*s.ways, u"ActiveChildIndex") == 0, "straight ahead, where their body goes");
            // The body looks to -x of the hips
            Field<Rotator>(machine, man, u"ViewRotation") = {}, real(*s.input, u"RawJoyRight") = 0;
        }

        void OnTheWay()
        {
            Sliding s = sliding();
            Person& p = s.p();
            ScriptObject &state = s.state(), &man = *p.person, &lens = *in(*in(state, u"WetLensCameraComponent"), u"PPEffect");
            for (const char16_t* n : { u"AudioComp_SlideOnWetSurface", u"AudioComp_SlideOnDrySurface", u"AudioComp_HitWetSurface", u"AudioComp_HitDrySurface" })
                in(state, n) = &sound();
            const auto heard = [&] {
                int r = 0;
                for (const char16_t* n : { u"AudioComp_SlideOnWetSurface", u"AudioComp_SlideOnDrySurface", u"AudioComp_HitWetSurface", u"AudioComp_HitDrySurface" })
                    r = r * 2 + IsPlaying(machine, in(state, n));
                return r;
            };
            const auto put_hips = [&](const Vector& where) { // upright, and looking to x
                Matrix at;
                at.m[0][0] = -1, at.m[1][2] = -1, at.m[2][1] = -1, at.m[3][0] = where.x, at.m[3][1] = where.y, at.m[3][2] = where.z, at.m[3][3] = 1;
                solid(p).Put(hips(p), at), solid(p).SetVelocity(hips(p), {}, {});
            };
            const auto goes = [&](float seconds) { TickSlide(machine, p.state, state, seconds); };
            at(*p.mesh, u"SpaceBases", 1).Get<Vector>(u"Translation").z = -20, put_hips({ 5, 6, 40 }), real(lens, u"LastSplashStrength") = 0, real(state, u"SplashGenDelay") = 10, goes(0.125f);
            const float stands = 0.2f + 40 + 0x1.133334p+1f; // people stand a little above the ground
            Expect(Near(vector(man, u"Location"), { 5, 6, stands }, 0.05f) && Near(vector(man, u"Velocity"), { 40, 48, (stands - 42.19f) * 8 }, 0.5f), "the person comes along with their hips");
            Expect(Near(vector(*in(state, u"AudioComp_HitDrySurface"), u"Location"), vector(man, u"Location")) && real(state, u"SplashGenDelay") == 9.875f && real(lens, u"LastSplashStrength") == 0 && !yes(state, u"bFalling"), "and what is heard of them");
            Expect(yes(*in(state, u"Slide_PSC"), u"bIsActive") && !yes(*in(state, u"SlideLH_PSC"), u"bIsActive") && Field<Rotator>(machine, *in(state, u"Slide_PSC"), u"Rotation").pitch == 16384, "water flies up");
            at(*p.mesh, u"SpaceBases", 1).Get<Vector>(u"Translation").z = 5, goes(0.03125f);
            Expect(yes(*in(state, u"Slide_PSC"), u"bSuppressSpawning"), "only from the ground"), at(*p.mesh, u"SpaceBases", 1).Get<Vector>(u"Translation").z = -20;
            const auto joined_before = joints(s);
            ScriptObject& over = sound();
            put(state, u"ImpactSoundsPlaying", &over), yes(over, u"bFinished") = true, goes(0.03125f);
            Expect(list(state, u"ImpactSoundsFree").count == 1 && joined(s) == 3 && joints(s)[0] != joined_before[0] && joints(s)[1] != joined_before[1] && joints(s)[2] == joined_before[2], "they are kept upright anew each time");
            put_hips({ 5, 6, 140 }), goes(0.125f);
            const bool on_ground = Near(vector(man, u"Location"), { 5, 6, stands }, 0.05f);
            put_hips({ 5, 6, 160 }), goes(0.125f);
            Expect(on_ground && Near(vector(man, u"Location"), { 5, 6, 200 + 0x1.133334p+1f }, 0.05f), "their feet are on the ground if it is not far"), put_hips({ 5, 6, 40 }), goes(0.125f), real(state, u"NoContactTimer") = 0;

            yes(state, u"bContactWithWetSurface") = true, goes(0.125f);
            Expect(heard() == 8 && !yes(state, u"bContactWithWetSurface") && real(state, u"NoContactTimer") == 0, "something wet is heard");
            yes(state, u"bContactWithDrySurface") = true, goes(0.125f);
            Expect(heard() == 4 && !yes(state, u"bContactWithDrySurface"), "or something dry");
            goes(0.125f);
            Expect(heard() == 4 && real(state, u"NoContactTimer") == 0.125f && (goes(0.125f), heard()) == 0, "until they do not touch it for a while");
            yes(state, u"bContactWithWetSurface") = true, goes(0.125f);
            Expect(heard() == 10 && real(lens, u"LastSplashStrength") == 1, "coming down again splashes");
            goes(0.25f), yes(state, u"bContactWithDrySurface") = true, goes(0.125f);
            Expect(heard() == 5, "or not");

            real(lens, u"LastSplashStrength") = 0, real(state, u"SplashGenDelay") = 0.0625f, goes(0.125f);
            Expect(real(lens, u"LastSplashStrength") >= 0.25f && real(lens, u"LastSplashStrength") <= 0.5f && real(state, u"SplashGenDelay") >= 2 && real(state, u"SplashGenDelay") <= 3, "now and then there is a splash");

            // Leaning on a hand
            Expect(real(state, u"SlideDurationTime") > 0.5f && count(*s.ways, u"ActiveChildIndex") == 0, "they sit straight");
            real(*s.input, u"RawJoyRight") = 1, put_hips({ 5, 6, 40 }), real(state, u"ImpulseDelayTime") = 9, goes(0.125f);
            Expect(count(*s.ways, u"ActiveChildIndex") == 2 && real(state, u"ImpulseDelayTime") == 0, "somebody who steers leans on a hand");
            real(*s.input, u"RawJoyRight") = -1, put_hips({ 5, 6, 40 }), goes(0.125f);
            Expect(count(*s.ways, u"ActiveChildIndex") == 1, "or on the other");
            real(*s.input, u"RawJoyRight") = 0.2f, goes(0.125f);
            Expect(count(*s.ways, u"ActiveChildIndex") == 0, "but not for a little"), real(*s.input, u"RawJoyRight") = 0;

            // In the air
            const auto child = [&] { return count(*s.slide.node, u"ActiveChildIndex"); };
            put_hips({ 5, 6, 90 }), goes(0.125f);
            const bool not_yet = !yes(state, u"bFalling") && child() == 1;
            put_hips({ 5, 6, 110 }), goes(0.125f);
            Expect(not_yet && yes(state, u"bFalling") && child() == 2, "high above the ground they fall");
            put_hips({ 5, 6, 60 }), goes(0.125f);
            Expect(yes(state, u"bFalling") && child() == 2, "until they are near it");
            put_hips({ 5, 6, 45 }), goes(0.125f);
            Expect(!yes(state, u"bFalling") && child() == 1, "again");

            // Never too slow
            real(state, u"MinimalSlideVelocity") = 80, put_hips({ 5, 6, 40 }), goes(0.125f);
            const Vector pushed = solid(p).VelocityOf(hips(p));
            solid(p).SetVelocity(hips(p), { 100, 0, 0 }, {}), goes(0.125f);
            Expect(Near(pushed, { 80, 0, 0 }, 0.1f) && Near(solid(p).VelocityOf(hips(p)), { 100, 0, 0 }, 0.1f), "they never slide too slowly");
            real(state, u"MinimalSlideVelocity") = 0, real(state, u"AutoDestructionSpeed") = 30, solid(p).SetVelocity(hips(p), { 31, 0, 0 }, {}), goes(0.125f);
            const bool alive = !count(man, u"ToldAmount");
            put_hips({ 5, 6, 40 }), goes(0.125f);
            Expect(alive && count(man, u"ToldAmount") == 100 && in(man, u"ToldBy") == s.mind && Near(vector(man, u"ToldAt"), { 5, 6, 40 }, 0.1f), "or it is their end");
            count(man, u"ToldAmount") = 0, put_hips({ 5000, 6, 40 }), goes(0.125f);
            Expect(!count(man, u"ToldAmount") && joined(s) == 3 && Near(Row(matrix(state, u"FloorMatrix"), 2), { 0, 0, 1 }) && Near(Row(matrix(state, u"FloorMatrix"), 3), { 5000, 6, 0 }, 0.3f), "above nothing they go on as before");
            matrix(state, u"FloorMatrix") = Matrix::FromRotationAndOrigin({ 0, 3000, 0 }, { 5, 6, 30 }), put_hips({ 5, 6, 40 }), goes(0.125f);
            Expect(Near(Row(matrix(state, u"FloorMatrix"), 2), { 0, 0, 1 }) && std::abs(matrix(state, u"FloorMatrix").m[3][2]) < 2, "the slope is that of what is below them");
        }

        void Run()
        {
            Pictures(), Turns(), Drops(), Slopes(), Beginning(), Ending(), Dying(), Without();
            Impacts(), Meetings(), Settings(), Stretching(), Steering(), OnTheWay();
        }
    };
}

int main() { return RunTest<SlidingTests>(); }
