#include "screen_clouds.h"

#include "interface_films.h"
#include "level_steps.h"
#include "notices.h"
#include "sequences.h"

#include <array>
#include <cmath>
#include <string>

// Texts over the screen, such as the name of a place: a film paints one into a picture, an effect lets it come
// and go, and a cloud of the player's SHGame.OnScreenTextManager carries it.
namespace Native
{
    using namespace Steps;

    namespace
    {
        float Now(const EngineState& state, ScriptMachine& m) { return Field<float>(m, *WorldInfo(state), u"RealTimeSeconds"); }
        bool Blurs(ScriptMachine& m, ScriptObject& effect) { return Is(m, effect, u"SHGame.OnScreenHorizontalBlurTextEffect"); }
        bool Fades(ScriptMachine& m, ScriptObject& effect) { return Is(m, effect, u"SHGame.OnScreenHorizontalFadeTextEffect"); }
        ScriptObject& Existing(ScriptMachine& m, ScriptObject* object, const char* what) { return object ? *m.Use(object) : throw ScriptError(what); }
        ScriptObject& MaterialOf(ScriptMachine& m, ScriptObject& effect) { return Existing(m, Field<ScriptObject*>(m, effect, u"MaterialInstance"), "a text over the screen without a material"); }
        ScriptObject& PictureOf(ScriptMachine& m, ScriptObject& effect) { return Existing(m, Field<ScriptObject*>(m, effect, u"RenderTarget"), "a text over the screen without a picture"); }

        // How far a text has come, and how far it has gone again, from 0 to 1
        std::array<float, 2> Passage(ScriptMachine& m, const EngineState& state, ScriptObject& effect)
        {
            const float began = Field<float>(m, effect, u"EffectStartTime"), stays = Field<float>(m, effect, u"TextDuration"), comes = Field<float>(m, effect, u"FadeInDuration"), goes = Field<float>(m, effect, u"FadeOutDuration");
            const float now = Now(state, m), since = now - began, over = now - (stays + began + comes);
            constexpr double kBend = 0.0; // 0 for a straight line
            const auto part = [](float seconds, float all) {
                const double share = double((seconds - all >= 0.0f ? all : seconds) / all);
                return float((1.0 - share) * kBend + share);
            };
            const float gone = part(over, goes);
            return { part(since, comes), gone >= 0.0f ? gone : 0.0f };
        }

        void Paint(ScriptMachine& m, ScriptObject& effect, ScriptObject& material)
        {
            const ObjectVariable& v = VariableOf(m, *effect.type, u"TextColor");
            const Members colour(m, *v.structure, effect.data + v.offset);
            const auto light = [&](const char16_t* part) { return float(std::pow(double(colour.Get<uint8_t>(part)) / 255.0, 2.2)); }; // the table at 83736DD8
            SetMaterialColour(m, material, m.NameFrom(u"TextColor"), { light(u"R"), light(u"G"), light(u"B"), float(colour.Get<uint8_t>(u"A")) * 0x1.010102p-8f });
        }

        // Function 284, 82AE5888 and 82C408F8
        void Begin(ScriptMachine& m, EngineState& state, ScriptObject& effect, ScriptName cloud)
        {
            ScriptObject* const material = m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), state.transient, {}, nullptr, 0, nullptr, true);
            Field<ScriptObject*>(m, effect, u"MaterialInstance") = material;
            Field<ScriptObject*>(m, *material, u"Parent") = Field<ScriptObject*>(m, effect, u"MaterialInstanceTemplate");
            Field<ScriptName>(m, effect, u"PairedDrawerName") = cloud;
            if (!Blurs(m, effect))
                return;
            ScriptObject& from = PictureOf(m, effect);
            ScriptObject& to = *m.MakeObject(m.Program().Find(u"Engine.TextureRenderTarget2D"), &effect, {}, nullptr, 0, nullptr, true);
            Field<ScriptObject*>(m, effect, u"UniqueRenderTarget") = &to;
            Field<int32_t>(m, to, u"SizeX") = Field<int32_t>(m, from, u"SizeX"), Field<int32_t>(m, to, u"SizeY") = Field<int32_t>(m, from, u"SizeY");
            Field<uint8_t>(m, to, u"Format") = 2, Field<bool>(m, to, u"bForceLinearGamma") = true;
            Field<std::array<float, 4>>(m, to, u"ClearColor") = {};
            if (state.clear_picture)
                state.clear_picture(from);
            SetMaterialTexture(m, *material, m.NameFrom(u"RenderTarget"), &to);
        }

        // Function 288, 82C40CC8 and 82C41350
        void Update(ScriptMachine& m, EngineState& state, ScriptObject& effect)
        {
            const bool blurs = Blurs(m, effect);
            if (!blurs && !Fades(m, effect))
                return;
            const auto [come, gone] = Passage(m, state, effect);
            ScriptObject& material = MaterialOf(m, effect);
            const auto number = [&](const char16_t* name, float value) { SetMaterialNumber(m, material, m.NameFrom(name), value); };
            const float there = come - gone;
            if (!blurs)
            {
                const float place = there >= 0.0f ? there : 0.0f;
                number(u"FadePosition", place - 1.0f >= 0.0f ? 1.0f : place);
                number(u"Opacity", 1.0f);
                Paint(m, effect, material);
                return number(u"FadeDirection", float(Field<uint8_t>(m, effect, u"Direction")));
            }
            number(u"Opacity", there);
            Paint(m, effect, material);
            const bool goes = gone > 0.0f;
            number(u"FadePosition", goes ? -1.0f : 1.0f);
            if (state.blur_picture)
                state.blur_picture(PictureOf(m, effect), Existing(m, Field<ScriptObject*>(m, effect, u"UniqueRenderTarget"), "a blurred text without its own picture"), (1.0f - there) * Field<float>(m, effect, u"MaxBlurAmmount"),
                    goes ? Field<float>(m, effect, u"BlurFilterScale") : 0.25f, Field<float>(m, effect, u"OuterBlurDarkeningAmmount"));
        }

        bool HasEnded(ScriptMachine& m, const EngineState& state, ScriptObject& effect) // function 304, 82C41560
        {
            return (Blurs(m, effect) || Fades(m, effect)) &&
                Field<float>(m, effect, u"FadeOutDuration") + Field<float>(m, effect, u"TextDuration") + Field<float>(m, effect, u"FadeInDuration") + Field<float>(m, effect, u"EffectStartTime") < Now(state, m);
        }

        void Restart(ScriptMachine& m, const EngineState& state, ScriptObject& effect) { Field<float>(m, effect, u"EffectStartTime") = Now(state, m); } // function 292, 82AE5910

        template <typename F> void RemoveTexts(ScriptMachine& m, const EngineState& state, ScriptObject& clouds, const F& which)
        {
            ScriptArray& all = Field<ScriptArray>(m, clouds, u"ActiveTexts");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, clouds, u"ActiveTexts", all, i); which(one))
                {
                    ReleaseCloud(m, state, clouds, one.Get<ScriptName>(u"CommonName"));
                    RemoveFromArray(ElementOf(m, clouds, u"ActiveTexts"), all, i--, 1);
                }
        }
    }

    void AddText(ScriptMachine& m, EngineState& state, ScriptObject& clouds, ScriptName name, ScriptObject& effect, bool goes_by_itself)
    {
        ScriptObject* const cloud = AddCloud(m, state, clouds, name, { 0.0f, 0.0f }, { 1.0f, 0.0f }, u"SHGame.ViewportCloudComponent"); // 82AF7358
        Restart(m, state, effect);
        if (!cloud)
            throw ScriptError("a text over the screen without a name"); // the original looks for its cloud before the list of them
        // Its function 372, 82C3FE68
        ScriptObject* const material = Field<ScriptObject*>(m, effect, u"MaterialInstance");
        Field<ScriptObject*>(m, *cloud, u"CloudMatInst") = material;
        ScriptObject* const paint = m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), cloud, {}, nullptr);
        Field<ScriptObject*>(m, *paint, u"Parent") = material, Field<ScriptObject*>(m, *cloud, u"UniqueCloudMat") = paint;
        ScriptArray& all = Field<ScriptArray>(m, clouds, u"ActiveTexts");
        InsertInArray(ElementOf(m, clouds, u"ActiveTexts"), all, all.count, 1);
        const Members one = InList(m, clouds, u"ActiveTexts", all, all.count - 1);
        one.Get<ScriptObject*>(u"Effect") = &effect, one.Get<ScriptObject*>(u"Cloud") = cloud, one.Get<ScriptName>(u"CommonName") = name, one.Get<bool>(u"DestroyableAfterEffect") = goes_by_itself;
    }

    void RemoveText(ScriptMachine& m, const EngineState& state, ScriptObject& clouds, ScriptName name)
    {
        RemoveTexts(m, state, clouds, [&](const Members& one) { return one.Get<ScriptName>(u"CommonName") == name; });
    }

    void RemoveText(ScriptMachine& m, const EngineState& state, ScriptObject& clouds, const ScriptObject& effect)
    {
        RemoveTexts(m, state, clouds, [&](const Members& one) { return one.Get<ScriptObject*>(u"Effect") == &effect; });
    }

    void TickTexts(ScriptMachine& m, EngineState& state, ScriptObject& clouds, float seconds)
    {
        TickClouds(m, state, clouds, seconds);
        const ScriptArray& all = Field<ScriptArray>(m, clouds, u"ActiveTexts");
        for (int32_t i = 0; i < all.count; i++)
        {
            const Members one = InList(m, clouds, u"ActiveTexts", all, i);
            ScriptObject& effect = Existing(m, one.Get<ScriptObject*>(u"Effect"), "a text over the screen without an effect");
            Update(m, state, effect);
            if (one.Get<bool>(u"DestroyableAfterEffect") && HasEnded(m, state, effect))
                RemoveText(m, state, clouds, ScriptName(one.Get<ScriptName>(u"CommonName"))), i--;
        }
    }

    namespace
    {
        ScriptObject* CloudsOf(ScriptMachine& m, ScriptObject* player)
        {
            return player && Is(m, *player, u"SHGame.SHPlayerController") ? &Existing(m, Field<ScriptObject*>(m, *player, u"OnScreenTextManager"), "a player without texts over the screen") : nullptr;
        }

        void ShowText(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AE5CC0
        {
            ScriptObject*& movie = Field<ScriptObject*>(m, op, u"Movie");
            if (movie)
                return;
            ScriptObject& film = *(movie = m.MakeObject(m.Program().Find(u"SHGame.SHMovie"), &op, {}, nullptr, 0, nullptr, true));
            ScriptObject* const picture = Field<ScriptObject*>(m, op, u"RenderTarget");
            Field<ScriptObject*>(m, film, u"MovieInfo") = Field<ScriptObject*>(m, op, u"MovieInfo"), Field<ScriptObject*>(m, film, u"RenderTexture") = picture, Field<ScriptObject*>(m, film, u"ExternalInterface") = &op;
            Field<uint8_t>(m, film, u"RenderTextureMode") = 2, Field<uint8_t>(m, film, u"ScaleMode") = 3, Field<uint8_t>(m, film, u"Align") = 0, Field<uint8_t>(m, film, u"TimingMode") = 1;
            for (const char16_t* const flag : { u"bAllowInput", u"bAllowFocus", u"bCaptureInput" })
                Field<bool>(m, film, flag) = false;
            StartMovie(m, state, film, false);

            const ScriptName name = m.NameFrom(u"Cloud_from::" + m.NameOf(&op));
            ScriptObject* const effect = Field<ScriptObject*>(m, op, u"Effect");
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            if (ScriptObject* const clouds = effect && players.count > 0 ? CloudsOf(m, Field<ScriptObject*>(m, *At(players, 0), u"Actor")) : nullptr) // 82AE5E98
            {
                Field<ScriptObject*>(m, *effect, u"RenderTarget") = picture;
                Begin(m, state, *effect, name);
                AddText(m, state, *clouds, name, *effect, Field<bool>(m, op, u"bSelfTerminateAfterEffect"));
                const ScriptObject& shown = PictureOf(m, *effect);
                const auto side = [&](const char16_t* which) { return float(Field<int32_t>(m, const_cast<ScriptObject&>(shown), which)); };
                const Members place = Inside(m, op, u"ScreenPosition");
                const std::array<float, 2> middle = place.Get<std::array<float, 2>>(u"Position");
                std::array<float, 2>& size = place.Get<std::array<float, 2>>(u"Scale");
                size[1] = side(u"SizeY") / side(u"SizeX") * size[1]; // kept, so that each time makes it lower
                const float across = size[0] * 0.5f, down = size[1] * 0.5f;
                ChangeCloud(m, *clouds, name, { middle[0] - across, middle[1] - down }, { middle[0] + across, middle[1] + down }, 1.0f, 0.0f);
            }
            if (const ScriptArray& groups = Field<ScriptArray>(m, op, u"Groups"); groups.count > 0)
                if (const Members first = InList(m, op, u"Groups", groups, 0); first.Get<int32_t>(u"m_OLinksNum") > 0)
                    FireIf(m, op, first.Get<int32_t>(u"m_OLinkFirst"));
        }

        void EndText(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject*& movie = Field<ScriptObject*>(m, op, u"Movie");
            if (!movie)
                return;
            CloseMovie(m, state, *movie, true);
            for (const char16_t* const what : { u"ExternalInterface", u"RenderTexture", u"MovieInfo" })
                Field<ScriptObject*>(m, *movie, what) = nullptr;
            movie = nullptr;
            ScriptObject* const effect = Field<ScriptObject*>(m, op, u"Effect");
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers"); // 82AE5FB0
            for (int32_t i = 0; effect && i < players.count; i++)
                if (ScriptObject* const clouds = CloudsOf(m, Field<ScriptObject*>(m, *At(players, i), u"Actor")))
                    RemoveText(m, state, *clouds, *effect);
        }
    }

    bool ActivateTextStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        if (function != 0x82AE5948)
            return false;
        // The original goes through the step's groups of links first (82BFA390), where this class does nothing (function 444: 82A0BD40).
        if (!Field<ScriptObject*>(m, op, u"MovieInfo"))
            return true;
        const int32_t inputs = Links(m, op, u"InputLinks").count;
        ScriptObject* const effect = Field<ScriptObject*>(m, op, u"Effect");
        if (inputs > 0 && HasImpulse(m, op, 0))
            ShowText(m, state, op);
        else if (inputs > 1 && HasImpulse(m, op, 1))
            EndText(m, state, op);
        else if (effect && HasImpulseIn(m, op, u"Effects", m.NameOf(effect)))
            ShowText(m, state, op);
        return true;
    }

    void RegisterScreenTexts(ScriptMachine& machine, EngineState& state)
    {
        using C = NativeCall;
        machine.Register(u"SHGame.SeqAct_OnScreenText.Translate", [&state](C& call) { // 82B5C3D0, function 448: 82AE5A58
            const int32_t which = call.Get<int32_t>(0);
            const ScriptArray& all = Field<ScriptArray>(call.machine, *call.self, u"TextIDs");
            call.Return(which < 1 || which > all.count ? u"!" + WideText(std::to_string(which)) + u"!Invalid Index!" : TextOf(call.machine, state, reinterpret_cast<const ScriptName*>(all.data)[which - 1]));
        });
        const auto manager = [&](const char16_t* name, auto body) { machine.Register(std::u16string(u"SHGame.OnScreenTextManager.") + name, [&state, body](C& call) { body(call, call.machine, state, *call.self); }); };
        manager(u"CreateOnScreenText", [](C& call, ScriptMachine& m, EngineState& s, ScriptObject& self) { // 82AEDBB8
            AddText(m, s, self, call.Get<ScriptName>(0), Existing(m, call.Get<ScriptObject*>(1), "a text over the screen without an effect"), call.Get<bool>(2));
        });
        manager(u"RemoveOnScreenText", [](C& call, ScriptMachine& m, EngineState& s, ScriptObject& self) { RemoveText(m, s, self, call.Get<ScriptName>(0)); });
        manager(u"Tick", [](C& call, ScriptMachine& m, EngineState& s, ScriptObject& self) { TickTexts(m, s, self, call.Get<float>(0)); });
        for (const char16_t* const kind : { u"SHGame.OnScreenTextEffect.", u"SHGame.OnScreenHorizontalBlurTextEffect.", u"SHGame.OnScreenHorizontalFadeTextEffect." })
        {
            const auto effect = [&](const char16_t* name, auto body) { machine.Register(std::u16string(kind) + name, [&state, body](C& call) { body(call, call.machine, state, *call.self); }); };
            effect(u"Initialize", [](C& call, ScriptMachine& m, EngineState& s, ScriptObject& self) { Begin(m, s, self, call.Get<ScriptName>(0)); });
            effect(u"Update", [](C&, ScriptMachine& m, EngineState& s, ScriptObject& self) { Update(m, s, self); });
            effect(u"HasEnded", [](C& call, ScriptMachine& m, EngineState& s, ScriptObject& self) { call.Return(HasEnded(m, s, self)); });
        }
        const auto any = [&](const char16_t* name, auto body) { machine.Register(std::u16string(u"SHGame.OnScreenTextEffect.") + name, [&state, body](C& call) { body(call, call.machine, state, *call.self); }); };
        any(u"Reset", [](C&, ScriptMachine& m, EngineState& s, ScriptObject& self) { Restart(m, s, self); });
        any(u"GetMaterialInstance", [](C& call, ScriptMachine& m, EngineState&, ScriptObject& self) { call.Return(Field<ScriptObject*>(m, self, u"MaterialInstance")); });
        any(u"GetPairedDrawerName", [](C& call, ScriptMachine& m, EngineState&, ScriptObject& self) { call.Return(Field<ScriptName>(m, self, u"PairedDrawerName")); });
        machine.Register(u"SHGame.OnScreenHorizontalBlurTextEffect.UpdateMaterialInstances", [](C&) {}); // VERIFIED_NOOP: 82A0BD40 is a bare return
    }
}
