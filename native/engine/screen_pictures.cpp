#include "screen_pictures.h"

#include "level_steps.h"
#include "scalar_math.h"
#include "sequences.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Native
{
    using namespace Steps;
    namespace
    {
        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("something is missing of the pictures over the screen");
            return *one;
        }
        const ScriptArray& Effects(ScriptMachine& m, ScriptObject& chain) { return Field<ScriptArray>(m, chain, u"Effects"); }
        // Function 296 of an effect: one of the two kinds that the settings of the view come from
        bool HasSettings(ScriptMachine& m, ScriptObject* effect) { return effect && (Is(m, *effect, u"Engine.UberPostProcessEffect") || Is(m, *effect, u"OurEngine.OurUberPostProcessEffect")); }
        ScriptObject* SettingsIn(ScriptMachine& m, ScriptObject& chain) // the first of them, or null
        {
            for (int32_t i = 0; i < Effects(m, chain).count; i++)
                if (ScriptObject* const one = At(Effects(m, chain), i); HasSettings(m, one))
                    return one;
            return nullptr;
        }
        int32_t CountSettings(ScriptMachine& m, ScriptObject& chain) // 82A0F918
        {
            int32_t count = 0;
            for (int32_t i = 0; i < Effects(m, chain).count; i++)
                count += HasSettings(m, At(Effects(m, chain), i));
            return count;
        }

        // 82A103B0: from now on the view goes over to what an effect says.
        void TakeSettings(ScriptMachine& m, EngineState& state, ScriptObject& pictures, ScriptObject& effect, float seconds)
        {
            const Members last = Inside(m, pictures, u"LastUberPostProcessSettings"), now = Inside(m, pictures, u"CurrentUberPostProcessSettings"), to = Inside(m, pictures, u"DesiredUberPostProcessSettings");
            CopyValues(last.Type(), last.Data(), now.Data());
            const float time = state.world ? Field<float>(m, *WorldInfo(state), u"TimeSeconds") : 0.0f; // function 352, 82A0F780
            Field<float>(m, pictures, u"UberPostProcessSettingsBlendStarTime") = time >= 0.0f ? time : 0.0f;
            const bool own = !Is(m, effect, u"Engine.UberPostProcessEffect"); // the title's own kind
            Field<uint8_t>(m, pictures, u"PprType") = own ? 2 : 1;
            to.Get<bool>(u"HQDOFEnabled") = !own && Field<bool>(m, effect, u"bEnableDepthOfFieldHQ");
            const Members all = to.Inside(u"UPPSettings");
            for (const auto& [name, from] : { std::pair{ u"Bloom_Scale", u"BloomScale" }, { u"Bloom_Threshold", u"BloomThreshold" }, { u"Bloom_ScreenBlendThreshold", u"BloomScreenBlendThreshold" }, { u"DOF_FalloffExponent", u"FalloffExponent" },
                     { u"DOF_BlurKernelSize", u"BlurKernelSize" }, { u"DOF_BlurBloomKernelSize", u"BlurBloomKernelSize" }, { u"DOF_MaxNearBlurAmount", u"MaxNearBlurAmount" }, { u"DOF_MaxFarBlurAmount", u"MaxFarBlurAmount" },
                     { u"DOF_FocusInnerRadius", u"FocusInnerRadius" }, { u"DOF_FocusDistance", u"FocusDistance" }, { u"Scene_Desaturation", u"SceneDesaturation" } })
                all.Get<float>(name) = Field<float>(m, effect, from);
            all.Get<uint32_t>(u"Bloom_Tint") = Field<uint32_t>(m, effect, u"BloomTint");
            all.Get<uint32_t>(u"DOF_ModulateBlurColor") = Field<uint32_t>(m, effect, u"ModulateBlurColor");
            all.Get<uint8_t>(u"DOF_FocusType") = Field<uint8_t>(m, effect, u"FocusType");
            all.Get<Vector>(u"DOF_FocusPosition") = Field<Vector>(m, effect, u"FocusPosition");
            all.Get<Vector>(u"Scene_HighLights") = Field<Vector>(m, effect, u"SceneHighLights");
            all.Get<Vector>(u"Scene_MidTones") = Field<Vector>(m, effect, u"SceneMidTones");
            all.Get<Vector>(u"Scene_Shadows") = Field<Vector>(m, effect, u"SceneShadows");
            to.Get<bool>(u"bEnabledHDR") = Field<bool>(m, effect, u"bEnableHDRTonemapper");
            if (own)
            {
                to.Get<bool>(u"bEnabledDOF") = Field<bool>(m, effect, u"bEnableDOF"), to.Get<bool>(u"bEnabledBloom") = Field<bool>(m, effect, u"bEnableBloom");
                to.Get<bool>(u"bEnabledColorCorrections") = Field<bool>(m, effect, u"bEnableColorCorrections");
                to.Get<float>(u"BorderDarkeningStrength") = Field<float>(m, effect, u"DarkeningStrength"), to.Get<float>(u"BorderDarkeningSize") = Field<float>(m, effect, u"DarkeningSize");
            }
            to.Get<float>(u"BlendTime") = seconds; // by those who ask for it
        }

        ScriptName NameOf(ScriptMachine& m, ScriptObject& chain) { return Field<ScriptName>(m, *m.Use(&chain), u"Name"); }
        Members Shown(ScriptMachine& m, ScriptObject& pictures, int32_t i) { return InList(m, pictures, u"DesiredState", Field<ScriptArray>(m, pictures, u"DesiredState"), i); }
        int32_t PlaceOf(ScriptMachine& m, ScriptObject& pictures, ScriptObject& chain) // 82A0F660: by its name
        {
            for (int32_t i = 0; i < Field<ScriptArray>(m, pictures, u"DesiredState").count; i++)
                if (ScriptObject* const one = Shown(m, pictures, i).Get<ScriptObject*>(u"ProcessChain"); (one ? NameOf(m, *one) : ScriptName{}) == NameOf(m, chain))
                    return i;
            return -1;
        }

        char16_t Small(char16_t c) { return c >= u'A' && c <= u'Z' ? char16_t(c + 32) : c; }

        // Function 328 of an OurEngine.WetLensPostProcessEffect, 82A147A8: the drops on the lens grow faint, and new ones come.
        void TickDrops(ScriptMachine& m, EngineState& state, ScriptObject& effect)
        {
            constexpr float kGone = 0x1.0624dep-10f, kPart = 0x1.0002p-15f, kHalfPart = 0x1.0002p-16f;
            if (!Field<ScriptObject*>(m, effect, u"RenderTarget"))
                return;
            SetMaterialNumber(m, Needed(Field<ScriptObject*>(m, effect, u"TexApplyMaterial")), m.NameFrom(u"3DTV"), 0.0f);
            ScriptArray& drops = Field<ScriptArray>(m, effect, u"WaterSplashes");
            const float passed = Field<float>(m, Needed(WorldInfo(state)), u"TimeSeconds") - Field<float>(m, effect, u"LastUpdateTime");
            const auto less = [&](float& of, const char16_t* time) {
                const float left = of - passed / Field<float>(m, effect, time);
                return of = left >= 0.0f ? left : 0.0f;
            };
            for (int32_t i = 0; i < drops.count;)
            {
                const Members one = InList(m, effect, u"WaterSplashes", drops, i);
                if (less(one.Get<float>(u"Intensity"), u"DecayTime") > kGone)
                    less(one.Get<float>(u"SecondaryIntensity"), u"SecondaryDecayTime"), i++;
                else
                    RemoveFromArray(ElementOf(m, effect, u"WaterSplashes"), drops, i, 1);
            }
            const float strength = Field<float>(m, effect, u"LastSplashStrength");
            if (!(strength > 0.0f))
                return;
            for (int32_t left = std::min(WholeNumber(std::floor(strength * 10.0f)), 2); left > 0; left--)
            {
                const float y = float(m.random.Next()) * kPart, x = float(m.random.Next()) * kPart;
                const float strong = MulAdd(float(m.random.Next()), kHalfPart, 0.25f), more = float(m.random.Next()) * kPart + 1.0f;
                const float size = more * 0.5f * float(Field<int32_t>(m, Needed(Field<ScriptObject*>(m, effect, u"SplashTex")), u"SizeX"));
                InsertInArray(ElementOf(m, effect, u"WaterSplashes"), drops, drops.count, 1);
                const Members one = InList(m, effect, u"WaterSplashes", drops, drops.count - 1);
                one.Get<Vector>(u"Position") = { x, y, 0.0f }, one.Get<float>(u"Intensity") = strong, one.Get<float>(u"SecondaryIntensity") = 1.0f, one.Get<float>(u"Size") = size;
            }
        }

    }

    ScriptObject* PicturesOnScreen(ScriptMachine& m, EngineState& state)
    {
        const ScriptArray* const players = state.engine ? &Field<ScriptArray>(m, *state.engine, u"GamePlayers") : nullptr;
        return players && players->count > 0 && At(*players, 0) ? PicturesOf(m, *m.Use(At(*players, 0))) : nullptr;
    }

    ScriptObject* PicturesOf(ScriptMachine& m, ScriptObject& player)
    {
        ScriptObject* const view = Field<ScriptObject*>(m, player, u"ViewportClient");
        return view && Is(m, *view, u"OurEngine.OurEngineViewportClient") ? Field<ScriptObject*>(m, *view, u"PostProcessManager") : nullptr;
    }

    ScriptObject* PictureNamed(ScriptMachine& m, ScriptObject& pictures, const std::u16string& name)
    {
        for (int32_t i = 0; i < Field<ScriptArray>(m, pictures, u"DesiredState").count; i++)
            if (ScriptObject* const one = Shown(m, pictures, i).Get<ScriptObject*>(u"ProcessChain"))
                if (std::ranges::equal(m.World().Names().Text(NameOf(m, *one)), name, [](char16_t a, char16_t b) { return Small(a) == Small(b); }))
                    return one;
        return nullptr;
    }

    int32_t ShowPicture(ScriptMachine& m, EngineState& state, ScriptObject& pictures, ScriptObject* chain, float seconds, bool own_effects, bool stays, int32_t priority)
    {
        if (!chain || priority < 0 || Field<bool>(m, pictures, u"bEngineShuttingDown"))
            return -1;
        if (PlaceOf(m, pictures, *chain) != -1)
            return 0;
        const int32_t settings = CountSettings(m, *chain);
        if (settings > 1)
            return 0;
        for (int32_t i = 0; i < Effects(m, *chain).count; i++)
            if (ScriptObject* const one = At(Effects(m, *chain), i); one && Is(m, *one, u"Engine.MaterialEffect") && Field<ScriptObject*>(m, *one, u"Material"))
                throw NotWritten("a picture with a material of its own"); // 82A10A18
        ScriptArray& all = Field<ScriptArray>(m, pictures, u"DesiredState");
        const int32_t place = all.count;
        InsertInArray(ElementOf(m, pictures, u"DesiredState"), all, place, 1);
        const Members one = Shown(m, pictures, place);
        one.Get<ScriptObject*>(u"ProcessChain") = chain, one.Get<float>(u"BlendTime") = seconds, one.Get<int32_t>(u"Priority") = priority;
        one.Get<bool>(u"EffectsDuplicationRequested") = own_effects, one.Get<bool>(u"Persistent") = stays;
        for (int32_t i = Effects(m, *chain).count; i-- > 0;) // each effect that is there gets ready to be drawn: function 308, the renderer's
            if (!At(Effects(m, *chain), i))
                RemoveFromArray(ElementOf(m, *chain, u"Effects"), Field<ScriptArray>(m, *chain, u"Effects"), i, 1);
        Field<bool>(m, pictures, u"bPostProcessChanged") = true;
        if (settings)
            TakeSettings(m, state, pictures, *SettingsIn(m, *chain), seconds);
        return place;
    }

    void SwapPicture(ScriptMachine& m, EngineState& state, ScriptObject& pictures, ScriptObject& chain, float seconds)
    {
        ScriptObject*& shown = Field<ScriptObject*>(m, pictures, u"KismetPostProcessChain");
        if (shown && PlaceOf(m, pictures, *shown) != -1)
            EndPicture(m, state, pictures, shown);
        ShowPicture(m, state, pictures, &chain, seconds, false, true, 0);
        shown = &chain;
    }

    bool EndPicture(ScriptMachine& m, EngineState& state, ScriptObject& pictures, ScriptObject* chain)
    {
        if (!chain || Field<bool>(m, pictures, u"bEngineShuttingDown"))
            return false;
        const int32_t place = PlaceOf(m, pictures, *chain);
        if (place == -1)
            return false;
        if (Field<ScriptArray>(m, pictures, u"MaterialInstances").count)
            throw NotWritten("the end of pictures with materials of their own");
        ScriptArray& all = Field<ScriptArray>(m, pictures, u"DesiredState");
        RemoveFromArray(ElementOf(m, pictures, u"DesiredState"), all, place, 1);
        Field<uint8_t>(m, pictures, u"PprType") = 0;
        for (int32_t i = all.count; i-- > 0;) // so that the first one counts
        {
            const Members one = Shown(m, pictures, i);
            if (ScriptObject* const settings = SettingsIn(m, Needed(one.Get<ScriptObject*>(u"ProcessChain"))))
                TakeSettings(m, state, pictures, *settings, one.Get<float>(u"BlendTime"));
        }
        Field<bool>(m, pictures, u"bPostProcessChanged") = true;
        return true;
    }

    void WetLens(ScriptMachine& m, EngineState& state, ScriptObject& lens)
    {
        ScriptObject& pictures = Needed(PicturesOnScreen(m, state));
        const std::u16string name = Field<std::u16string>(m, lens, u"WetLensPostProcessName");
        ScriptObject*& effect = Field<ScriptObject*>(m, lens, u"PPEffect");
        if (ScriptObject* const chain = PictureNamed(m, pictures, name))
        {
            const ScriptArray& effects = Effects(m, *chain);
            effect = effects.count ? As(m, At(effects, 0), u"OurEngine.WetLensPostProcessEffect") : nullptr;
        }
        else
        {
            ScriptObject& made = Needed(m.MakeObject(m.Program().Find(u"Engine.PostProcessChain"), state.transient, name, nullptr));
            effect = m.MakeObject(m.Program().Find(u"OurEngine.WetLensPostProcessEffect"), state.transient, {}, nullptr);
            AppendNew(m, made, u"Effects", effect);
            ShowPicture(m, state, pictures, &made, 0.0f, false, false, 0);
        }
        Field<int32_t>(m, Needed(effect), u"ComponentRefCount")++; // function 320, 82A14740
        TickDrops(m, state, *effect);
    }

    void DryLens(ScriptMachine& m, EngineState& state, ScriptObject& lens)
    {
        ScriptObject*& effect = Field<ScriptObject*>(m, lens, u"PPEffect");
        if (!effect)
            return;
        if (--Field<int32_t>(m, *effect, u"ComponentRefCount") <= 0) // function 324, 82A14758
        {
            ScriptObject* const pictures = PicturesOnScreen(m, state);
            if (!pictures)
                return;
            if (ScriptObject* const chain = PictureNamed(m, *pictures, Field<std::u16string>(m, lens, u"WetLensPostProcessName")))
                EndPicture(m, state, *pictures, chain);
        }
        effect = nullptr;
    }

    void Splash(ScriptMachine& m, ScriptObject& lens, float strength)
    {
        float& now = Field<float>(m, Needed(Field<ScriptObject*>(m, lens, u"PPEffect")), u"LastSplashStrength"); // function 316, 82A14770
        const float most = strength - 1.0f >= 0.0f ? 1.0f : strength, to = most >= 0.0f ? most : 0.0f;
        if (now < to)
            now = to;
    }
}
