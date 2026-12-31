#include "player_pictures.h"

#include "character_parts.h"
#include "gadgets.h"
#include "level_steps.h"
#include "player_camera.h"
#include "reach.h"
#include "scalar_math.h"
#include "screen_pictures.h"
#include "sequences.h"

#include <cmath>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr uint8_t kEndsByItself = 1, kStays = 2; // Usage

        ScriptObject& PicturesHere(ScriptMachine& m, EngineState& state) // 82C30FF0
        {
            ScriptObject* const pictures = m.Use(PicturesOnScreen(m, state));
            return pictures ? *pictures : throw ScriptError("the player's pictures without a screen");
        }
        bool& IsOn(ScriptMachine& m, ScriptObject& one) { return Field<bool>(m, one, u"Active"); }
        uint8_t UsageOf(ScriptMachine& m, ScriptObject& one) { return Field<uint8_t>(m, one, u"Usage"); }

        Members Entry(ScriptMachine& m, ScriptObject& pictures, int32_t which)
        {
            const ScriptArray& all = Field<ScriptArray>(m, pictures, u"PlayerPostProcesses");
            return which < all.count ? InList(m, pictures, u"PlayerPostProcesses", all, which) : throw ScriptError("a body without all its pictures");
        }
        ScriptObject& PictureAt(ScriptMachine& m, ScriptObject& pictures, int32_t which)
        {
            ScriptObject* const one = m.Use(Entry(m, pictures, which).Get<ScriptObject*>(u"PlayerPostProcess"));
            return one ? *one : throw ScriptError("a picture effect that is missing");
        }

        ScriptObject* EffectOf(ScriptMachine& m, ScriptObject& one, int32_t which, const char16_t* kind) // of its chain, or null if it is another kind
        {
            ScriptObject* const chain = m.Use(Field<ScriptObject*>(m, one, u"Chain"));
            const ScriptArray* const effects = chain ? &Field<ScriptArray>(m, *chain, u"Effects") : nullptr;
            if (!effects || which >= effects->count) // the original takes whatever is there
                throw ScriptError("a picture effect without its parts");
            return As(m, m.Use(At(*effects, which)), kind);
        }

        // How much of its time is over, 82C50F10. Before the world's first moment nothing is.
        float HowFar(ScriptMachine& m, EngineState& state, ScriptObject& one, float& left)
        {
            constexpr double kNothing = 0x1.5798ee2308c3ap-27; // 1e-8
            const float now = Now(m, state), lasts = float(Field<float>(m, one, u"Duration") + kNothing), passed = now - Field<float>(m, one, u"StartTime");
            const float part = (passed - lasts >= 0.0f ? lasts : passed) / lasts;
            left = now == 0.0f ? 0.0f : float((1.0 - part) + part * 0.0f);
            return now == 0.0f ? 0.0f : part;
        }

        void Darken(ScriptMachine& m, ScriptObject& lamp) // 82C510A8
        {
            ScriptObject* const of = m.Use(Field<ScriptObject*>(m, lamp, u"MaterialInstance1"));
            if (!of)
                throw ScriptError("a picture effect without its material");
            SetMaterialNumber(m, *of, m.NameFrom(u"codeFlashlightIntensity"), 0.0f);
        }

        // Function 304 of each
        void ShowPart(ScriptMachine& m, EngineState& state, ScriptObject& one, float value)
        {
            float left;
            const float over = HowFar(m, state, one, left);
            const auto f = [&](const char16_t* name) { return Field<float>(m, one, name); };
            const auto show = [&](const char16_t* material, const char16_t* name, float number) {
                ScriptObject* const of = m.Use(Field<ScriptObject*>(m, one, material));
                if (!of)
                    throw ScriptError("a picture effect without its material");
                SetMaterialNumber(m, *of, m.NameFrom(name), number);
            };
            if (Is(m, one, u"SHGame.PlayerPostProcessHit")) // 82C51468
            {
                const float strength = f(u"HitEffectStrength"), pale = MulSub(left, 2.0f, 1.0f);
                show(u"MaterialInstance1", u"BloodTexStrength", f(u"BloodTexStrengthFactor") * strength * left);
                show(u"MaterialInstance1", u"SceneSaturationStrength", (pale >= 0.0f ? pale : 0.0f) * strength);
                show(u"MaterialInstance1", u"codeFlashbackBlendStrength", strength * left);
            }
            else if (Is(m, one, u"SHGame.PlayerPostProcessScreamer")) // 82C51750
            {
                show(u"MaterialInstance1", u"BloodTexStrength", f(u"ScreamerBloodTexStrengthFactor") * left);
                show(u"MaterialInstance1", u"SceneSaturationStrength", float(left * 0.75));
                show(u"MaterialInstance1", u"codeFlashbackBlendStrength", left);
            }
            else if (Is(m, one, u"SHGame.PlayerPostProcessBleedOut")) // 82C50FF0
            {
                const float much = value - 0.666f;
                show(u"MaterialInstance1", u"codeBleedOutStrength", value < 0.666 ? 0.0f : (much >= 0.0f ? much : 0.0f) * 3.0f * f(u"BleedOutEffectIntensity"));
            }
            else if (Is(m, one, u"SHGame.PlayerPostProcessBalancing")) // 82C50E18
                show(u"MaterialInstance1", u"codePulseIntensity", f(u"PulseIncreaseCoeff") * value);
            else if (Is(m, one, u"SHGame.PlayerPostProcessJPTentacleHit")) // 82C51640
            {
                const float late = over - 0.2f, fast = over * 20.0f, slow = (late >= 0.0f ? late : 0.0f) * 1.25f;
                show(u"Material", u"BlendBlurParameter", (fast - 1.0f >= 0.0f ? 1.0f : fast) - (slow - 1.0f >= 0.0f ? 1.0f : slow));
            }
            else if (Is(m, one, u"SHGame.PlayerPostProcessFlashlight")) // 82C511A0
            {
                ScriptObject* const player = PlayerCameraOf(m, state) ? m.Use(Field<ScriptObject*>(m, *PlayerCameraOf(m, state), u"PCOwner")) : nullptr;
                ScriptObject* const body = player ? As(m, m.Use(Field<ScriptObject*>(m, *player, u"Pawn")), u"SHGame.SHPlayerPawn") : nullptr;
                bool in_hand = false;
                ScriptObject* const lamp = body ? LampOf(m, *body, in_hand) : nullptr;
                float bright = 0.0f;
                if (lamp && Field<bool>(m, *lamp, u"m_Enabled") && Field<bool>(m, *lamp, u"GlowOn"))
                {
                    const Matrix at = FrontOfLamp(m, state, *lamp);
                    const Vector shines = Persons::Ahead(at.ToRotator()), eyes = ViewpointOf(m, *player).at;
                    Vector way{ eyes.x - at.m[3][0], eyes.y - at.m[3][1], eyes.z - at.m[3][2] };
                    way.Normalize();
                    if (const double into = MulAdd(way.x, shines.x, MulAdd(shines.z, way.z, shines.y * way.y)); into > 0.9)
                        bright = float((into - 0.9) * f(u"FlashlightPostProcessStrength") * 10.0);
                }
                show(u"MaterialInstance1", u"codeFlashlightIntensity", bright);
            }
            else if (!Is(m, one, u"SHGame.PlayerPostProcessAddUber") && !Is(m, one, u"SHGame.PlayerPostProcessDeath")) // 82A0BD40
                throw NotWritten("another picture effect");
        }

        void Leave(ScriptMachine& m, EngineState& state, ScriptObject& one) // function 312 of each, once it is off
        {
            IsOn(m, one) = false;
            if (Is(m, one, u"SHGame.PlayerPostProcessBleedOut"))
                return;
            if (Is(m, one, u"SHGame.PlayerPostProcessFlashlight")) // 82C510A8
                return Darken(m, one);
            if (Is(m, one, u"SHGame.PlayerPostProcessBalancing")) // 82C50E98
                Field<float>(m, one, u"StartTime") = Now(m, state);
            EndPicture(m, state, PicturesHere(m, state), Field<ScriptObject*>(m, one, u"Chain")); // 82C51088
        }

        void Enter(ScriptMachine& m, EngineState& state, ScriptObject& one)
        {
            ScriptObject& pictures = PicturesHere(m, state);
            IsOn(m, one) = true;
            Field<float>(m, one, u"StartTime") = Now(m, state);
            // Function 308 of each
            if (Is(m, one, u"SHGame.PlayerPostProcessBleedOut") || Is(m, one, u"SHGame.PlayerPostProcessFlashlight"))
                return;
            const bool hit = Is(m, one, u"SHGame.PlayerPostProcessHit");
            if (hit || Is(m, one, u"SHGame.PlayerPostProcessScreamer")) // 82C515D8, 82C518A0
            {
                if (ScriptObject* const to_texture = EffectOf(m, one, hit ? 1 : 0, u"Engine.RenderEffectToTexture"))
                    Field<bool>(m, *to_texture, u"bFirstPass") = false;
            }
            else if (Is(m, one, u"SHGame.PlayerPostProcessJPTentacleHit")) // 82C516E8
                if (ScriptObject* const effect = EffectOf(m, one, 0, u"Engine.MaterialEffect"))
                    Field<ScriptObject*>(m, one, u"Material") = As(m, m.Use(Field<ScriptObject*>(m, *effect, u"Material")), u"Engine.MaterialInstanceConstant");
            ShowPicture(m, state, pictures, Field<ScriptObject*>(m, one, u"Chain"), Field<float>(m, one, u"BlendDuration"), false, UsageOf(m, one) >= kStays, 0); // 82C50F90
        }

        // 82C31240: only one of those that end by themselves is there at a time
        void Start(ScriptMachine& m, EngineState& state, ScriptObject& pictures, ScriptObject& one)
        {
            if (IsOn(m, one))
                return;
            if (UsageOf(m, one) == kEndsByItself)
                for (int32_t i = 0; i < Field<ScriptArray>(m, pictures, u"PlayerPostProcesses").count; i++)
                    if (ScriptObject& other = PictureAt(m, pictures, i); UsageOf(m, other) == kEndsByItself && IsOn(m, other))
                        Leave(m, state, other);
            Enter(m, state, one);
        }
        void End(ScriptMachine& m, EngineState& state, ScriptObject& one) // 82C31428
        {
            if (IsOn(m, one) && UsageOf(m, one) != kStays)
                Leave(m, state, one);
        }

        void BeginPictures(ScriptMachine& m, EngineState& state, ScriptObject& pictures) // 82C310F8, function 284
        {
            PicturesHere(m, state);
            for (const char16_t* kind : { u"AddUber", u"Hit", u"Screamer", u"BleedOut", u"Flashlight", u"Balancing", u"JPTentacleHit", u"Death" }) // 82C315B0
            {
                ScriptObject* const made = m.MakeObject(m.Program().Find(u"SHGame.PlayerPostProcess" + std::u16string(kind)), &pictures, {}, nullptr);
                ScriptArray& all = Field<ScriptArray>(m, pictures, u"PlayerPostProcesses");
                ResizeArray(ElementOf(m, pictures, u"PlayerPostProcesses"), all, all.count + 1);
                InList(m, pictures, u"PlayerPostProcesses", all, all.count - 1).Get<ScriptObject*>(u"PlayerPostProcess") = made;
            }
            const int32_t count = Field<ScriptArray>(m, pictures, u"PlayerPostProcesses").count;
            for (int32_t i = 0; i < count; i++)
                if (ScriptObject& one = PictureAt(m, pictures, i); UsageOf(m, one) != kStays)
                    Leave(m, state, one);
            for (int32_t i = 0; i < count; i++)
                if (ScriptObject& one = PictureAt(m, pictures, i); UsageOf(m, one) == kStays)
                    Start(m, state, pictures, one);
        }

        // 82C314B0, function 288: what the player sees of wounds, a lamp in the eyes and so on. Each has a strength, and time to end by itself.
        void TickPictures(ScriptMachine& m, EngineState& state, ScriptObject& pictures)
        {
            for (int32_t i = 0; i < Field<ScriptArray>(m, pictures, u"PlayerPostProcesses").count; i++)
            {
                ScriptObject& one = PictureAt(m, pictures, i);
                if (!IsOn(m, one))
                    continue;
                if (float left; UsageOf(m, one) == kEndsByItself && HowFar(m, state, one, left) == 1.0f)
                    Leave(m, state, one);
                ShowPart(m, state, one, Entry(m, pictures, i).Get<float>(u"Value"));
            }
        }

        void ForgetPictures(ScriptMachine& m, EngineState& state, ScriptObject& pictures) // 82C31040, function 324
        {
            for (int32_t i = 0; i < Field<ScriptArray>(m, pictures, u"PlayerPostProcesses").count; i++)
                if (ScriptObject& one = PictureAt(m, pictures, i); IsOn(m, one))
                {
                    if (Is(m, one, u"SHGame.PlayerPostProcessFlashlight")) // function 300, 82C510A8
                        Darken(m, one);
                    else // 82C50EE0
                        ShowPart(m, state, one, 0.0f);
                    End(m, state, one);
                }
        }
    }

    void SetPictureStrength(ScriptMachine& m, ScriptObject& pictures, PlayerPicture which, float strength) { Entry(m, pictures, int32_t(which)).Get<float>(u"Value") = strength; }

    void ShowPlayerPicture(ScriptMachine& m, EngineState& state, ScriptObject& pictures, PlayerPicture which) { Start(m, state, pictures, PictureAt(m, pictures, int32_t(which))); }

    void EndPlayerPicture(ScriptMachine& m, EngineState& state, ScriptObject& pictures, PlayerPicture which) { End(m, state, PictureAt(m, pictures, int32_t(which))); }

    void ShowDeath(ScriptMachine& m, EngineState& state, ScriptObject& pictures, float health)
    {
        ScriptObject& death = PictureAt(m, pictures, int32_t(PlayerPicture::Death));
        if (health > 0.0f)
            End(m, state, death);
        else
            Start(m, state, pictures, death);
    }

    void RegisterPlayerPictures(ScriptMachine& machine, EngineState& state)
    {
        const auto is = [&](const char16_t* name, void (*what)(ScriptMachine&, EngineState&, NativeCall&)) {
            machine.Register(std::u16string(u"SHGame.SHPlayerPostProcess.") + name, [&state, what](NativeCall& call) { what(call.machine, state, call); });
        };
        is(u"Init", [](ScriptMachine& m, EngineState& s, NativeCall& call) { BeginPictures(m, s, *call.self); });
        is(u"Tick", [](ScriptMachine& m, EngineState& s, NativeCall& call) { TickPictures(m, s, *call.self); });
        is(u"HandlePostProcessHit", [](ScriptMachine& m, EngineState& s, NativeCall& call) { // 82C31858
            const float strength = call.Get<float>(0);
            ShowPlayerPicture(m, s, *call.self, PlayerPicture::Hit);
            SetPictureStrength(m, *call.self, PlayerPicture::Hit, strength - 1.0f >= 0.0f ? 1.0f : strength);
        });
        is(u"HandlePostProcessScreamer", [](ScriptMachine& m, EngineState& s, NativeCall& call) { ShowPlayerPicture(m, s, *call.self, PlayerPicture::Screamer); }); // 82C318B8
        is(u"HandlePostProcessBleedOut", [](ScriptMachine& m, EngineState&, NativeCall& call) { SetPictureStrength(m, *call.self, PlayerPicture::Bleeding, call.Get<float>(0)); });
        is(u"HandlePostProcessDeath", [](ScriptMachine& m, EngineState& s, NativeCall& call) { ShowDeath(m, s, *call.self, call.Get<float>(0)); });
        is(u"SetBalancingPositionParameter", [](ScriptMachine& m, EngineState&, NativeCall& call) { SetPictureStrength(m, *call.self, PlayerPicture::Balance, call.Get<float>(0)); }); // 82C318C8
        is(u"StartPostProcessBalancing", [](ScriptMachine& m, EngineState& s, NativeCall& call) { ShowPlayerPicture(m, s, *call.self, PlayerPicture::Balance); }); // 82C318D8
        is(u"EndPostProcessBalancing", [](ScriptMachine& m, EngineState& s, NativeCall& call) { End(m, s, PictureAt(m, *call.self, int32_t(PlayerPicture::Balance))); }); // 82C318E8
        is(u"HandlePostProcessJPTentacleHit", [](ScriptMachine& m, EngineState& s, NativeCall& call) { // 82B824F0, 82C318F8
            if (call.Get<bool>(0, false))
                ShowPlayerPicture(m, s, *call.self, PlayerPicture::Tentacle);
        });
        is(u"ResetPlayerPostProcesses", [](ScriptMachine& m, EngineState& s, NativeCall& call) { ForgetPictures(m, s, *call.self); });
    }
}
