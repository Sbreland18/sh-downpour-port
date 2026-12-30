#include "gadgets.h"

#include "aims.h"
#include "bone_meshes.h"
#include "character_parts.h"
#include "components.h"
#include "level_steps.h"
#include "particles.h"
#include "reach.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sounds.h"
#include "statistics.h"
#include "weapon_breaks.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace Native
{
    using namespace Steps;
    using Persons::Ahead;
    void TurnOnLight(ScriptMachine& m, EngineState& state, ScriptObject& light, bool on)
    {
        if (bool& now = Field<bool>(m, light, u"bEnabled"); now != on)
            now = on, MarkComponent(m, state, light, Change::Everything);
    }

    namespace
    {
        constexpr const char16_t *kLamp = u"SHGame.SHInventory_GadgetFlashUV", *kLighter = u"SHGame.SHInventory_GadgetLighter", *kRecorder = u"SHGame.SHInventory_GadgetRecorder",
                                 *kRadio = u"SHGame.SHInventory_GadgetWalkieTalkie";
        constexpr const char16_t *kOn = u"m_Enabled", *kCone = u"SmConeComponent", *kLight = u"SpotLightComponent";
        enum Light : uint8_t // LightState: what shines
        {
            kDark = 0,
            kPlain = 1,
            kUltraviolet = 2,
        };
        enum Kind : uint8_t // LightType: what it can do
        {
            kOnlyPlain = 0,
            kOnlyUltraviolet = 1,
            kBoth = 2,
        };
        enum Parts : uint32_t // FLUVComponentFlags
        {
            kSpot = 0x80000000,
            kShownCone = 0x20000000,
            kFlare = 0x10000000,
            kGlow = 0x08000000,
        };

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("a lamp, lighter or radio without something that it needs");
            return *one;
        }
        ScriptObject& Part(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Needed(m.Use(Field<ScriptObject*>(m, o, name))); }
        ScriptObject* Carrier(ScriptMachine& m, ScriptObject& item) { return m.Use(Field<ScriptObject*>(m, Part(m, item, u"m_Mesh"), u"Owner")); } // whose mesh it hangs on

        ScriptObject& PlayerHere(ScriptMachine& m, const EngineState& state) // 826C3D38
        {
            if (!state.engine)
                throw ScriptError("a lamp without a game");
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            for (int32_t i = 0; i < players.count; i++)
                if (ScriptObject* player = At(players, i))
                    if (ScriptObject* actor = m.Use(Field<ScriptObject*>(m, *m.Use(player), u"Actor")))
                        return *actor;
            throw ScriptError("a lamp without a player who sees it");
        }

        void SetFlare(ScriptMachine& m, EngineState& state, ScriptObject& flare, ScriptObject* what)
        {
            ScriptObject*& now = Field<ScriptObject*>(m, flare, u"Template");
            if (now == what)
                return;
            now = what;
            if (m.Use(what))
            {
                for (const char16_t* name : { u"OuterCone", u"InnerCone", u"ConeFudgeFactor", u"Radius" })
                    Field<float>(m, flare, name) = Field<float>(m, *what, name);
                if (Field<bool>(m, flare, u"bAutoActivate"))
                    Field<bool>(m, flare, u"bIsActive") = true;
            }
            FillFlare(m, flare, true);
            MarkComponent(m, state, flare, Change::Everything);
        }
        // 82C4C550, 82C4C560: what it brings out in the level
        void SetUltraviolet(ScriptMachine& m, ScriptObject& light, bool on)
        {
            Field<bool>(m, light, u"bEnabled") = on;
            for (const char16_t* list : { u"UVLightActors", u"UVLightMaterialVolumes" })
                if (Field<ScriptArray>(m, light, list).count > 0 && !(on && Field<float>(m, light, u"MaxLightDistance") == 0.0f))
                    throw NotWritten("what UV light brings out");
        }

        void PartsOff(ScriptMachine& m, EngineState& state, ScriptObject& lamp, uint32_t which) // 82B024D8
        {
            if (which & kSpot)
                TurnOnLight(m, state, Part(m, lamp, kLight), false);
            if (which & kFlare)
                SetFlare(m, state, Part(m, lamp, u"FlareComponent"), nullptr);
            if (which & kShownCone)
                Hide(m, state, Part(m, lamp, kCone), true);
            if (which & kGlow)
                Field<bool>(m, lamp, u"GlowOn") = false;
        }
        void PartsOn(ScriptMachine& m, EngineState& state, ScriptObject& lamp) // 82B02598, for all of them
        {
            TurnOnLight(m, state, Part(m, lamp, kLight), true);
            SetFlare(m, state, Part(m, lamp, u"FlareComponent"), Field<ScriptObject*>(m, lamp, u"Flare"));
            if (Field<uint8_t>(m, lamp, u"LightState") == kPlain)
                Hide(m, state, Part(m, lamp, kCone), false);
            Field<bool>(m, lamp, u"GlowOn") = true;
        }

        // 82B01A18
        void ReadyLamp(ScriptMachine& m, EngineState& state, ScriptObject& lamp)
        {
            ScriptObject &mesh = Part(m, lamp, u"m_Mesh"), &cone = Part(m, lamp, kCone);
            for (const char16_t* part : { kLight, kCone, u"FlareComponent", u"AudioComponent" })
                Field<ScriptObject*>(m, Part(m, lamp, part), u"Owner") = Field<ScriptObject*>(m, mesh, u"Owner");
            if (Field<bool>(m, lamp, u"bInitialized"))
                return;
            SetLightType(m, state, lamp, Field<uint8_t>(m, lamp, u"PrevLightStateON"));
            SetLightType(m, state, lamp, Field<uint8_t>(m, lamp, u"LightState"));
            for (const char16_t* part : { kLight, u"AudioComponent" })
                HangOnBone(m, state, cone, Part(m, lamp, part), m.NameFrom(u"Bone01"), {}, {}, { 1, 1, 1 });
            const ScriptName front = m.NameFrom(u"ConeAndLight"), glow = m.NameFrom(u"Glow");
            HangOnSocket(m, state, mesh, Part(m, lamp, u"FlareComponent"), front);
            HangOnSocket(m, state, mesh, Part(m, lamp, u"LightMeshComponent"), front);
            HangOnSocket(m, state, mesh, Part(m, lamp, u"UVLight"), glow);
            HangOnSocket(m, state, mesh, cone, front);
            HangOnSocket(m, state, mesh, Part(m, lamp, u"BillboardMesh"), glow);
            SwitchLamp(m, state, lamp, Field<bool>(m, lamp, u"SwitchOnImmediately"), false);
            Field<bool>(m, lamp, u"bInitialized") = true;
            PartsOff(m, state, lamp, 0x50000000);
            for (const char16_t* which : { u"LF_Normal", u"LF_Blood" })
            {
                ScriptObject*& paint = Field<ScriptObject*>(m, Part(m, lamp, which), u"SourceMaterial");
                if (!paint || !Is(m, *m.Use(paint), u"Engine.MaterialInstanceConstant"))
                    continue; // each lamp sets values of its own
                ScriptObject& own = *m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), &lamp, {}, nullptr);
                Field<ScriptObject*>(m, own, u"Parent") = paint, paint = &own;
            }
            LitBy(m, mesh, { u"bInitialized", u"Dynamic", u"Unnamed_1", u"Unnamed_2", u"Unnamed_3", u"Unnamed_4", u"Unnamed_5", u"Unnamed_6" }); // 0x93F00000
            MarkComponent(m, state, mesh, Change::Everything);
        }

        // ---- Each frame ----

        void SetTurn(ScriptMachine& m, EngineState& state, ScriptObject& cone, const Rotator& turn)
        {
            if (Rotator& now = Field<Rotator>(m, cone, u"Rotation"); now != turn)
                now = turn, MarkComponent(m, state, cone, Change::Place);
        }

        // 82B02F78: a lamp that the player does not hold in the hand shines where the player looks. A quick turn takes a moment.
        void TurnCone(ScriptMachine& m, EngineState& state, ScriptObject& lamp, ScriptObject* player, float seconds)
        {
            ScriptObject* const controller = player ? As(m, m.Use(Field<ScriptObject*>(m, *player, u"Controller")), u"Engine.PlayerController") : nullptr;
            if (!controller)
                return;
            ScriptObject* const camera = As(m, m.Use(Field<ScriptObject*>(m, *controller, u"PlayerCamera")), u"SHGame.SHPlayerCamera");
            ScriptObject& cone = Part(m, lamp, kCone);
            if (camera)
            {
                const ScriptArray& others = Field<ScriptArray>(m, *camera, u"CameraActors");
                if ((others.count > 0 && InList(m, *camera, u"CameraActors", others, others.count - 1).Get<ScriptObject*>(u"CameraActor")) || Field<ScriptArray>(m, *camera, u"CameraPaths").count > 0)
                    return SetTurn(m, state, cone, {});
            }
            if (bool in_hand = false; !LampOf(m, *player, in_hand) || in_hand)
                return;

            const Vector to = camera ? Ahead(Field<Rotator>(m, *camera, u"Rotation")) : Field<Vector>(m, *player, u"AimDirection");
            const Matrix back = FrontOfLamp(m, state, lamp).Inverse();
            const auto along = [&](size_t i) { return MulAdd(back.m[3][i], 0.0f, MulAdd(back.m[1][i], to.y, MulAdd(back.m[2][i], to.z, back.m[0][i] * to.x))); };
            Rotator turn = ToRotator(Vector{ along(0), along(1), along(2) });
            int32_t most = 10012, yaw = turn.yaw;
            if (camera && Field<ScriptObject*>(m, Part(m, *camera, u"ActiveCameraMode"), u"NormalMode"))
                most = 16383;
            else // somebody who looks back lights the way ahead
            {
                constexpr float kSide = 16383.75f;
                if (const float now = float(yaw); now > kSide)
                    yaw = WholeNumber(LessMul(now - kSide, 2.0f, now));
                else if (now < -kSide)
                    yaw = WholeNumber(MulAdd(float(int32_t(0u - uint32_t(yaw))) - kSide, 2.0f, now));
            }
            yaw = yaw > most ? most : yaw < -most ? -most : yaw;

            constexpr float kQuick = 1820.416748f, kTakes = 0.2f;
            EngineState::LampTurn& way = state.lamp_turn;
            const auto apart = [](int32_t a, int32_t b) { return int32_t(uint32_t(a) - uint32_t(b)); };
            if (!way.turns && std::fabs(float(apart(way.last, yaw))) > kQuick)
                way.turns = true, way.time = 0.0f;
            if (way.turns && !((way.time += seconds) > kTakes))
            {
                const float each = 1.0f / seconds;
                yaw = int32_t(uint32_t(way.last) + uint32_t(WholeNumber(float(apart(yaw, way.last)) / (each * kTakes) * (each * way.time))));
            }
            else
                way.turns = false, way.last = yaw;
            turn.yaw = yaw;
            SetTurn(m, state, cone, turn);
        }

        // 82B03930, 82B04A60: another brightness now and then; none if it is not time for that yet
        std::optional<float> Flickers(EngineState::Flicker& way, float seconds, int32_t times, float most, float factor, float least)
        {
            way.since += seconds;
            if (way.since < 1.0f / (float(times) + 0.0001f))
                return std::nullopt;
            if (!way.range) // of the first one that flickers, for all that do later
                way.range = (2.0f - most >= 0.0f ? most : 2.0f) * factor;
            way.since = 0.0f;
            uint32_t n = way.count++;
            n ^= n << 13;
            const uint32_t noise = (n * (n * n * 15731 + 789221) + 1376312589) & 0x7FFFFFFF;
            return MulAdd(float(1.0 - double(noise) * 0x1p-30), *way.range, least);
        }

        // 82B03470: one that somebody else carries is not seen from far away
        void HideFar(ScriptMachine& m, EngineState& state, ScriptObject& lamp, ScriptObject& carrier)
        {
            const Vector eyes = ViewpointOf(m, PlayerHere(m, state)).at, &at = Field<Vector>(m, carrier, u"Location");
            const Vector way{ at.x - eyes.x, at.y - eyes.y, at.z - eyes.z };
            const float reach = Field<float>(m, Part(m, lamp, kLight), u"Radius");
            bool& far_away = Field<bool>(m, lamp, u"bMaxDistReached");
            if (const bool now = MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)) > reach * reach * 4.0f; now != far_away)
                far_away = now, ShowItem(m, state, lamp, !now);
        }

        // 82B03AC8: waves in the light under water
        void LightWaves(ScriptMachine& m, EngineState& state, ScriptObject& lamp)
        {
            ScriptObject* const paints[] = { Field<ScriptObject*>(m, Part(m, lamp, u"LF_Normal"), u"SourceMaterial"), Field<ScriptObject*>(m, Part(m, lamp, u"LF_Blood"), u"SourceMaterial") };
            const auto set = [&](const char16_t* name, float value) {
                for (ScriptObject* paint : paints)
                    if (ScriptObject* one = As(m, paint, u"Engine.MaterialInstance"))
                        SetMaterialNumber(m, *one, m.NameFrom(name), value);
            };
            const Matrix& place = Field<Matrix>(m, Part(m, lamp, u"m_Mesh"), u"LocalToWorld");
            const Vector at{ place.m[3][0], place.m[3][1], place.m[3][2] };
            const LineHit hit = WorldLine(m, state, nullptr, { at.x, at.y, at.z + 300.0f }, { at.x, at.y, at.z - 10.0f }, {}, kTraceVolumes);
            ScriptObject* const water = As(m, hit.actor, u"SHGame.SHWaterVolume");
            if (!water)
                return set(u"codeCaustics", 0.0f);
            const Box box = BoundsOf(m, Part(m, *water, u"BrushComponent"));
            const float high = box.centre.z + box.extent.z, low = box.centre.z - box.extent.z;
            const float depth = (MulAdd(high - low, 0.5f, (high + low) * 0.5f) - at.z) * 0.02f, some = depth - 1.0f >= 0.0f ? 1.0f : depth;
            set(u"codeCaustics", some >= 0.0f ? some : 0.0f);
            // 82B03388: where the cone points to
            const Matrix front = FrontOfLamp(m, state, lamp);
            const Vector cone = Ahead(Field<Rotator>(m, Part(m, lamp, kCone), u"Rotation"));
            const auto along = [&](size_t i) { return MulAdd(front.m[3][i], 0.0f, MulAdd(cone.x, front.m[0][i], MulAdd(cone.z, front.m[2][i], cone.y * front.m[1][i]))); };
            const Rotator way = ToRotator(Vector{ along(0), along(1), along(2) });
            const auto share = [](int32_t a) { return (a < 0 ? float(a + 32768) + 32768.0f : float(a)) * 0x1p-16f; };
            set(u"codeCausticsRotX", share(way.yaw)), set(u"codeCausticsRotY", share(way.pitch));
        }

        // 82B03EF8: who looks into the lamp is dazzled for a moment
        void Glow(ScriptMachine& m, EngineState& state, ScriptObject& lamp)
        {
            const auto shine = [&](float strength) { SetMaterialNumber(m, Part(m, lamp, u"GlowMaterialInstance"), m.NameFrom(u"Intensity"), strength); };
            if (!Field<bool>(m, lamp, kOn) || !Field<bool>(m, lamp, u"GlowOn") || !As(m, Carrier(m, lamp), u"SHGame.SHPlayerPawn"))
                return shine(0.0f);
            const Vector eyes = ViewpointOf(m, PlayerHere(m, state)).at;
            Matrix socket;
            if (!SocketOnMesh(m, state, Part(m, lamp, u"m_Mesh"), u"Glow", socket))
                throw ScriptError("a lamp without a place where it glows");
            const Vector at{ socket.m[3][0], socket.m[3][1], socket.m[3][2] };
            const Rotator turned = socket.ToRotator();
            const Matrix place = Matrix::FromRotationAndOrigin(turned, at);
            Vector way{ at.x - eyes.x, at.y - eyes.y, at.z - eyes.z };
            const float size = std::sqrt(MulAdd(way.y, way.y, MulAdd(way.x, way.x, way.z * way.z))) * 0.0125f;
            way.Normalize();
            Vector side{ way.z * 0.0f - way.y, way.x - way.z * 0.0f, MulSub(way.y, 0.0f, way.x * 0.0f) };
            side.Normalize();
            Vector up{ MulSub(side.z, way.y, side.y * way.z), MulSub(way.z, side.x, side.z * way.x), MulSub(side.y, way.x, way.y * side.x) };
            up.Normalize();
            Matrix faces;
            faces.m = { { { way.x, way.y, way.z, 0 }, { side.x, side.y, side.z, 0 }, { up.x, up.y, up.z, 0 }, { at.x, at.y, at.z, 1 } } };
            ScriptObject& picture = Part(m, lamp, u"BillboardMesh");
            Field<float>(m, picture, u"Scale") = size - 10.0f >= 0.0f ? 10.0f : size;
            Rotator& now = Field<Rotator>(m, picture, u"Rotation");
            const Rotator to_eyes = (faces * place.Inverse()).ToRotator();
            now.pitch = to_eyes.pitch, now.yaw = to_eyes.yaw;

            Vector shines = Ahead(turned);
            shines.Normalize();
            bool& began = Field<bool>(m, lamp, u"bGlowInProgress");
            const float into = MulAdd(-way.z, shines.z, MulAdd(-way.x, shines.x, -way.y * shines.y));
            if (!(into > 0.9f))
            {
                began = false;
                return shine(0.0f);
            }
            const float time = Field<float>(m, Needed(m.Use(WorldInfo(state))), u"RealTimeSeconds"), lasts = Field<float>(m, lamp, u"GlowDuration");
            float& start = Field<float>(m, lamp, u"GlowStartTime");
            if (!began)
                began = true, start = time;
            const float gone = time - start;
            SetMaterialColour(m, Part(m, lamp, u"GlowMaterialInstance"), m.NameFrom(u"UVPosition"), { 0.5f, 0.5f, 0.0f, 1.0f });
            shine((1.0f - (gone - lasts >= 0.0f ? lasts : gone) / lasts) * (into - 0.9f) * 9.0f);
        }

        void CountTime(ScriptMachine& m, EngineState& state, ScriptObject& item, const char16_t* what, float seconds) // 82AFB998
        {
            ScriptObject* const person = As(m, m.Use(Field<ScriptObject*>(m, item, u"m_Owner")), u"SHGame.SHPawn");
            if (!person || !As(m, m.Use(Field<ScriptObject*>(m, *person, u"Controller")), u"Engine.PlayerController"))
                return;
            if (ScriptObject* const all = Statistics(m, state))
                AddToStatistic(m, *all, m.NameFrom(what), seconds, true);
        }

        void TickLamp(ScriptMachine& m, EngineState& state, ScriptObject& lamp, float seconds) // 82B02DB0
        {
            ScriptObject* const carrier = Carrier(m, lamp);
            ScriptObject* const player = As(m, carrier, u"SHGame.SHPlayerPawn");
            if (carrier && Field<ScriptObject*>(m, PlayerHere(m, state), u"Pawn") == carrier)
            {
                TurnCone(m, state, lamp, player, seconds);
                const uint8_t shines = Field<uint8_t>(m, lamp, u"LightState");
                if (Field<bool>(m, lamp, kOn) && (shines == kPlain || shines == kUltraviolet))
                    CountTime(m, state, lamp, shines == kPlain ? u"gadgets.used.flashlight" : u"gadgets.used.uvlight", seconds);
            }
            else if (carrier && !Is(m, *carrier, u"SHGame.PlayerSkeletalMeshActor"))
                HideFar(m, state, lamp, *carrier);

            ScriptObject& light = Part(m, lamp, kLight);
            if (Field<bool>(m, lamp, u"bFlicker"))
            {
                const float bright = Field<float>(m, lamp, u"Brightness");
                if (float& left = Field<float>(m, lamp, u"FlickerRemainingTime"); left > 0.0f)
                {
                    left -= seconds;
                    const auto now = Flickers(state.lamp_flicker, seconds, Field<int32_t>(m, lamp, u"FlickerCurrentFrequency"), bright, 0.5f, bright * 0.5f);
                    if (now && !Field<bool>(m, light, u"bAttached"))
                        throw ScriptError("a lamp flickers whose light is nowhere"); // the original asks the scene that it is in
                    if (now)
                        Field<float>(m, light, u"Brightness") = *now;
                }
                else
                    StopFlicker(m, lamp);
            }
            LightWaves(m, state, lamp);
            if (Field<bool>(m, lamp, u"EnableGlow"))
                Glow(m, state, lamp);
            if (!player)
                return;
            // Blood on the glass
            ScriptObject& pattern = Part(m, lamp, Field<int32_t>(m, *player, u"Health") < Field<int32_t>(m, lamp, u"BloodHealth") ? u"LF_Blood" : u"LF_Normal");
            if (Field<ScriptObject*>(m, Part(m, light, u"Function"), u"SourceMaterial") != Field<ScriptObject*>(m, pattern, u"SourceMaterial"))
            {
                Field<ScriptObject*>(m, light, u"Function") = &pattern;
                MarkComponent(m, state, light, Change::Everything);
            }
        }

        // ---- The lighter ----

        void PlayOwn(ScriptMachine& m, EngineState& state, ScriptObject& item, const char16_t* what)
        {
            ScriptObject& sound = Part(m, item, u"AudioComponent");
            HaltSound(m, state, sound);
            Field<ScriptObject*>(m, sound, u"SoundCue") = Field<ScriptObject*>(m, item, what);
            StartSound(m, state, sound);
        }
        void CalmFlame(ScriptMachine& m, ScriptObject& lighter) // 82B047D8
        {
            if (bool& flickers = Field<bool>(m, lighter, u"bFlicker"); flickers)
                flickers = false, Field<float>(m, lighter, u"FlickerRemainingTime") = 0.0f, Field<float>(m, Part(m, lighter, u"OmniLightComponent"), u"Brightness") = Field<float>(m, lighter, u"Brightness");
        }
        void Burn(ScriptMachine& m, EngineState& state, ScriptObject& lighter, bool on, bool sound) // 82B046C8
        {
            bool& burns = Field<bool>(m, lighter, u"FireOn");
            if (burns == on)
                return;
            burns = on, Field<bool>(m, lighter, u"bExtinguishOnEnd") = false;
            TurnOnLight(m, state, Part(m, lighter, u"OmniLightComponent"), on);
            ScriptObject& flame = Part(m, lighter, u"ParticleComponent");
            if (on)
                Field<float>(m, lighter, u"RunTime") = 0.0f, ActivateEffect(m, state, flame, false);
            else
                CalmFlame(m, lighter), DeactivateEffect(m, state, flame);
            if (sound)
                PlayOwn(m, state, lighter, on ? u"LightSound" : u"CloseSound");
        }
        void ShakeFlame(ScriptMachine& m, ScriptObject& lighter, float seconds, float dims, bool goes_out) // 82B047A0
        {
            if (bool& last = Field<bool>(m, lighter, u"bExtinguishOnEnd"); !last)
            {
                last = goes_out, Field<bool>(m, lighter, u"bFlicker") = true;
                Field<float>(m, lighter, u"FlickerRemainingTime") = seconds, Field<float>(m, lighter, u"DimValue") = dims, Field<int32_t>(m, lighter, u"FlickerCurrentFrequency") = 20;
            }
        }
        void ReadyLighter(ScriptMachine& m, EngineState& state, ScriptObject& lighter) // 82B04500
        {
            ScriptObject& mesh = Part(m, lighter, u"m_Mesh");
            constexpr const char16_t* kParts[] = { u"OmniLightComponent", u"AudioComponent", u"ParticleComponent" };
            for (const char16_t* part : kParts)
                Field<ScriptObject*>(m, Part(m, lighter, part), u"Owner") = Field<ScriptObject*>(m, mesh, u"Owner");
            if (Field<bool>(m, lighter, u"bInitialized"))
                return;
            ScriptObject& light = Part(m, lighter, kParts[0]);
            Field<uint32_t>(m, light, u"LightColor") = Field<uint32_t>(m, lighter, u"LightColor");
            for (const char16_t* same : { u"Brightness", u"Radius" })
                Field<float>(m, light, same) = Field<float>(m, lighter, same);
            for (const char16_t* part : kParts)
                HangOnSocket(m, state, mesh, Part(m, lighter, part), m.NameFrom(u"Link01"));
            Burn(m, state, lighter, false, false);
            Field<bool>(m, lighter, u"bInitialized") = true;
        }
        float Fraction(ScriptMachine& m) { return float(m.random.Next()) * 0x1.0002p-15f; } // 8230EFF8

        void TickLighter(ScriptMachine& m, EngineState& state, ScriptObject& lighter, float seconds) // 82B04830
        {
            const bool& burns = Field<bool>(m, lighter, u"FireOn");
            const bool& flickers = Field<bool>(m, lighter, u"bFlicker");
            if (!flickers)
            {
                if (float& wait = Field<float>(m, lighter, u"RandomFlickerRemainingTime"); wait > 0.0f)
                    wait -= seconds;
                else
                {
                    wait = MulAdd(Fraction(m), 8.0f, 2.0f);
                    ShakeFlame(m, lighter, float(double(Fraction(m)) * 1.5 + 0.5), 0.2f, false);
                }
            }
            if (burns && flickers) // 82B04A60
            {
                const float bright = Field<float>(m, lighter, u"Brightness"), dims = Field<float>(m, lighter, u"DimValue");
                if (float& left = Field<float>(m, lighter, u"FlickerRemainingTime"); left > 0.0f)
                {
                    left -= seconds;
                    if (const auto now = Flickers(state.flame_flicker, seconds, Field<int32_t>(m, lighter, u"FlickerCurrentFrequency"), bright, dims, (1.0f - dims) * bright))
                        Field<float>(m, Part(m, lighter, u"OmniLightComponent"), u"Brightness") = *now;
                }
                else
                {
                    CalmFlame(m, lighter);
                    if (Field<bool>(m, lighter, u"bExtinguishOnEnd"))
                        Burn(m, state, lighter, false, false);
                }
            }
            ScriptObject* const carrier = burns ? Carrier(m, lighter) : nullptr;
            if (carrier && Field<ScriptObject*>(m, PlayerHere(m, state), u"Pawn") == carrier) // 82B04930: wind blows it out
            {
                const Vector& moves = Field<Vector>(m, *carrier, u"Velocity");
                const float fast = MulAdd(moves.z, moves.z, MulAdd(moves.x, moves.x, moves.y * moves.y)), most = Field<float>(m, lighter, u"MaxSpeed");
                if (fast > most * most)
                {
                    if (float& runs = Field<float>(m, lighter, u"RunTime"); (runs += seconds) > 3.0f)
                        runs = 0.0f, ShakeFlame(m, lighter, 1.0f, 0.3f, true);
                }
                else if (float& before = Field<float>(m, lighter, u"PrevSpeed"); std::fabs(before - fast) > 4900.0f)
                    before = fast, ShakeFlame(m, lighter, 0.5f, 0.1f, false);
            }
            if (burns) // 82B04C50: no light of its own beside the lamp on a weapon, which nobody has
                if (ScriptObject* const player = As(m, Carrier(m, lighter), u"SHGame.SHPlayerPawn"))
                {
                    if (HasLampOnWeapon(m, *player))
                        throw NotWritten("a lamp on a weapon beside a lighter");
                    if (bool& dark = Field<bool>(m, lighter, u"bOptimized"); dark)
                        dark = false, TurnOnLight(m, state, Part(m, lighter, u"OmniLightComponent"), true);
                }
            if (Field<int32_t>(m, lighter, u"m_AttachPointIndex") != -1)
                CountTime(m, state, lighter, u"gadgets.used.lighter", seconds);
        }
        void Strike(ScriptMachine& m, EngineState& state, ScriptObject& lighter) // 82B04630: one time of two
        {
            if (m.random.Next() % 2 == 0)
                Burn(m, state, lighter, true, true);
            else
                PlayOwn(m, state, lighter, u"SparkSound");
        }

        void NoLampOnWeapon(ScriptMachine& m, ScriptObject& item)
        {
            if (Is(m, item, u"SHGame.SHInventory_WeaponFlashlight"))
                throw NotWritten("a lamp on a weapon");
        }
    }

    // ---- The lamps ----

    Matrix FrontOfLamp(ScriptMachine& m, EngineState& state, ScriptObject& lamp)
    {
        Matrix at;
        if (!SocketOnMesh(m, state, Part(m, lamp, u"m_Mesh"), u"ConeAndLight", at))
            return Matrix::FromRotationAndOrigin({}, {});
        return Matrix::FromRotationAndOrigin(at.ToRotator(), { at.m[3][0], at.m[3][1], at.m[3][2] }); // by way of whole angles
    }

    bool IsInLampLight(ScriptMachine& m, EngineState& state, ScriptObject& person, float least, uint8_t light)
    {
        ScriptObject* const player = FirstPlayer(m, state);
        ScriptObject* const carrier = player ? As(m, Field<ScriptObject*>(m, *player, u"Pawn"), u"SHGame.SHPlayerPawn") : nullptr;
        bool in_hand = false;
        ScriptObject* const lamp = carrier ? LampOf(m, *carrier, in_hand) : nullptr;
        if (!lamp || Field<uint8_t>(m, *lamp, u"LightState") != light)
            return false;
        Matrix socket; // function 420, 82B026B8
        if (!SocketOnMesh(m, state, Part(m, *lamp, u"m_Mesh"), u"ConeAndLight", socket))
            throw ScriptError("a lamp without a place where its light begins");
        const Vector from{ socket.m[3][0], socket.m[3][1], socket.m[3][2] };
        Vector ahead; // function 428, 82B03388
        {
            const Matrix front = FrontOfLamp(m, state, *lamp);
            const Vector cone = Ahead(Field<Rotator>(m, Part(m, *lamp, kCone), u"Rotation"));
            const auto along = [&](size_t i) { return MulAdd(front.m[3][i], 0.0f, MulAdd(cone.x, front.m[0][i], MulAdd(cone.z, front.m[2][i], cone.y * front.m[1][i]))); };
            ahead = { along(0), along(1), along(2) };
        }
        ahead.Normalize();
        const float shrinks = Field<float>(m, *lamp, u"VisualConeReductionCoefficient"); // function 432, 82B021D0
        float angle = 0, radius = 0;
        if (light == kPlain)
            angle = Field<float>(m, *lamp, u"InnerConeAngle") * shrinks, radius = Field<float>(m, *lamp, u"Radius") * shrinks;
        else if (light == kUltraviolet)
            angle = Field<float>(m, Part(m, *lamp, u"UVLight"), u"ConeAngle") * 0.5f * shrinks, radius = Field<float>(m, *lamp, u"UV_Radius") * shrinks;
        else
            throw ScriptError("the light of a lamp that is off"); // the original has no radius for it

        const Vector at = Field<Vector>(m, person, u"Location");
        Vector to{ at.x - from.x, at.y - from.y, at.z - from.z };
        if (std::sqrt(MulAdd(to.y, to.y, MulAdd(to.x, to.x, to.z * to.z))) > radius)
            return false;
        const Vector size = ActorExtent(m, person);
        to.Normalize();
        // Five places of the person: the middle, both sides as the lamp sees them, above and below
        const float up = size.z * 0.9f;
        const Vector side{ (to.y - to.z * 0.0f) * size.x, (to.z * 0.0f - to.x) * size.x, MulSub(to.x, 0.0f, to.y * 0.0f) * size.x };
        const auto seen = [&](const Vector& place) {
            Vector way{ place.x - from.x, place.y - from.y, place.z - from.z };
            way.Normalize();
            return MulAdd(way.x, ahead.x, MulAdd(way.y, ahead.y, way.z * ahead.z));
        };
        float best = seen({ side.x + at.x, side.y + at.y, side.z + at.z });
        for (const Vector& place : { Vector{ at.x - side.x, at.y - side.y, at.z - side.z }, { at.x, at.y, at.z + up }, { at.x, at.y, at.z - up }, at })
            if (const float now = seen(place); !(best - now >= 0.0f))
                best = now;
        const float edge = std::fabs(float(std::cos(double(float(double(angle * 0.0055555556900799274f) * 3.141592653589793)))));
        const float into = best - edge, part = (into >= 0.0f ? into : 0.0f) / (1.0f - edge);
        return (part - 1.0f >= 0.0f ? 1.0f : part) > least;
    }

    ScriptObject* FirstCarried(ScriptMachine& m, ScriptObject& person, const char16_t* cls, bool& in_hand, const char16_t* held_as)
    {
        if (ScriptObject* const hands = m.Use(Field<ScriptObject*>(m, person, u"m_InventoryController")))
            if (const ScriptArray& held = Field<ScriptArray>(m, *hands, u"m_AttachPoints"); held.count > 0)
                if (ScriptObject* one = As(m, InList(m, *hands, u"m_AttachPoints", held, 0).Get<ScriptObject*>(held_as), cls))
                {
                    in_hand = true;
                    return one;
                }
        if (ScriptObject* const bag = m.Use(Field<ScriptObject*>(m, person, u"m_InventoryManager")))
        {
            const ScriptArray& slots = Field<ScriptArray>(m, *bag, u"m_Slots");
            for (int32_t i = 0; i < slots.count; i++)
                if (ScriptObject* one = As(m, InList(m, *bag, u"m_Slots", slots, i).Get<ScriptObject*>(u"m_Item"), cls))
                    return one;
        }
        return nullptr;
    }

    ScriptObject* LampOf(ScriptMachine& m, ScriptObject& person, bool& in_hand) { return FirstCarried(m, person, kLamp, in_hand); }

    bool HasLampOnWeapon(ScriptMachine& m, ScriptObject& person)
    {
        bool in_hand = false;
        return FirstCarried(m, person, u"SHGame.SHInventory_WeaponFlashlight", in_hand, u"m_Weapon") != nullptr;
    }

    bool SetLightType(ScriptMachine& m, EngineState& state, ScriptObject& lamp, uint8_t type)
    {
        uint8_t &now = Field<uint8_t>(m, lamp, u"LightState"), &before = Field<uint8_t>(m, lamp, u"PrevLightStateON");
        if (now == type)
            return true;
        if (type == kDark)
        {
            before = now, now = kDark;
            return true;
        }
        const uint8_t kind = Field<uint8_t>(m, lamp, u"LightType");
        const bool plain = type == kPlain;
        if (type > kUltraviolet || (kind != kBoth && kind != (plain ? kOnlyPlain : kOnlyUltraviolet)))
            return false;
        if (plain)
            SetUltraviolet(m, Part(m, lamp, u"UVLight"), false);
        else if (Field<bool>(m, lamp, kOn))
            SetUltraviolet(m, Part(m, lamp, u"UVLight"), true);
        ScriptObject& light = Part(m, lamp, kLight);
        Field<uint32_t>(m, light, u"LightColor") = Field<uint32_t>(m, lamp, plain ? u"LightColor" : u"UV_LightColor");
        constexpr std::pair<const char16_t*, const char16_t*> kSame[] = { { u"Brightness", u"UV_Brightness" },         { u"FalloffExponent", u"UV_FalloffExponent" }, { u"InnerConeAngle", u"UV_InnerConeAngle" },
                                                                          { u"OuterConeAngle", u"UV_OuterConeAngle" }, { u"Radius", u"UV_Radius" },                   { u"ShadowFalloffExponent", u"UV_ShadowFalloffExponent" } };
        for (const auto& [own, ultraviolet] : kSame)
            Field<float>(m, light, own) = Field<float>(m, lamp, plain ? own : ultraviolet);
        Field<bool>(m, light, u"CastShadows") = Field<bool>(m, light, u"bCastCompositeShadow") = plain;
        Field<bool>(m, light, u"bAffectCompositeShadowDirection") = false;
        MarkComponent(m, state, light, Change::Everything);
        before = now = type;
        return true;
    }

    bool SwitchLampOf(ScriptMachine& m, EngineState& state, ScriptObject& person, uint8_t how)
    {
        enum : uint8_t
        {
            kOn,
            kOff, // the others: what comes next
        };
        bool in_hand = false;
        if (ScriptObject* const lamp = LampOf(m, person, in_hand); lamp && how <= kOff)
            SwitchLamp(m, state, *lamp, how == kOn, true);
        else if (lamp)
            ToggleLamp(m, state, *lamp, true);
        else if (HasLampOnWeapon(m, person))
            throw NotWritten("a lamp on a weapon");
        return in_hand;
    }

    void SwitchLamp(ScriptMachine& m, EngineState& state, ScriptObject& lamp, bool on, bool sound)
    {
        uint8_t& shines = Field<uint8_t>(m, lamp, u"LightState");
        shines = on ? Field<uint8_t>(m, lamp, u"PrevLightStateON") : uint8_t(kDark);
        Field<bool>(m, lamp, kOn) = Field<bool>(m, lamp, u"GlowOn") = on;
        TurnOnLight(m, state, Part(m, lamp, kLight), on);
        SetFlare(m, state, Part(m, lamp, u"FlareComponent"), on ? Field<ScriptObject*>(m, lamp, u"Flare") : nullptr);
        Hide(m, state, Part(m, lamp, kCone), !on || shines == kUltraviolet);
        Hide(m, state, Part(m, lamp, u"LightMeshComponent"), !on);
        if (sound)
            PlayOwn(m, state, lamp, on ? u"SoundOn" : u"SoundOff");
        SetUltraviolet(m, Part(m, lamp, u"UVLight"), on && shines == kUltraviolet);
    }

    void ToggleLamp(ScriptMachine& m, EngineState& state, ScriptObject& lamp, bool sound)
    {
        const uint8_t kind = Field<uint8_t>(m, lamp, u"LightType");
        uint8_t& shines = Field<uint8_t>(m, lamp, u"LightState");
        bool on = false;
        if (kind == kOnlyPlain || kind == kOnlyUltraviolet)
        {
            on = !Field<bool>(m, lamp, kOn);
            SetLightType(m, state, lamp, !on ? kDark : kind == kOnlyPlain ? kPlain : kUltraviolet);
        }
        else if (kind == kBoth && shines < kUltraviolet)
            on = true, SetLightType(m, state, lamp, shines == kDark ? kPlain : kUltraviolet);
        else if (kind == kBoth && shines == kUltraviolet)
            Field<uint8_t>(m, lamp, u"PrevLightStateON") = shines, shines = kDark;
        SwitchLamp(m, state, lamp, on, sound);
    }

    void StartFlicker(ScriptMachine& m, ScriptObject& lamp, float seconds, int32_t times)
    {
        if (Field<bool>(m, lamp, kOn))
            Field<bool>(m, lamp, u"bFlicker") = true, Field<float>(m, lamp, u"FlickerRemainingTime") = seconds, Field<int32_t>(m, lamp, u"FlickerCurrentFrequency") = times;
    }
    void StopFlicker(ScriptMachine& m, ScriptObject& lamp)
    {
        Field<bool>(m, lamp, u"bFlicker") = false, Field<float>(m, lamp, u"FlickerRemainingTime") = 0.0f;
        Field<float>(m, Part(m, lamp, kLight), u"Brightness") = Field<float>(m, lamp, u"Brightness");
    }

    // ---- All of them ----

    bool IsGadget(ScriptMachine& m, ScriptObject& item) { return Is(m, item, u"SHGame.SHInventory_Gadget") || Is(m, item, u"SHGame.SHInventory_WeaponFlashlight"); }

    void ReadyGadget(ScriptMachine& m, EngineState& state, ScriptObject& item)
    {
        NoLampOnWeapon(m, item);
        if (Is(m, item, kLamp)) // 82B04E20
            ReadyLamp(m, state, item);
        else if (Is(m, item, kLighter))
            ReadyLighter(m, state, item);
        else if (Is(m, item, kRecorder) || Is(m, item, kRadio))
            ReadyBlinking(m, item);
    }

    void TickGadget(ScriptMachine& m, EngineState& state, ScriptObject& item, float seconds)
    {
        NoLampOnWeapon(m, item);
        if (Is(m, item, kLamp))
            TickLamp(m, state, item, seconds);
        else if (Is(m, item, kLighter))
            TickLighter(m, state, item, seconds);
        else if (Is(m, item, kRecorder))
            TickRecorder(m, state, item, seconds);
        else if (Is(m, item, kRadio))
            TickRadio(m, state, item, seconds);
    }

    bool IsGadgetOn(ScriptMachine& m, ScriptObject& item) // 82B037A0, 82B04E20, 82B0E7F0
    {
        NoLampOnWeapon(m, item);
        return Is(m, item, kLighter) ? Field<bool>(m, item, u"FireOn") : Field<bool>(m, item, kOn);
    }

    void SwitchGadget(ScriptMachine& m, EngineState& state, ScriptObject& item, bool on)
    {
        NoLampOnWeapon(m, item);
        if (Is(m, item, kLamp)) // 82B02110, 82B02128
            SwitchLamp(m, state, item, on, false);
        else if (Is(m, item, kRecorder))
            SwitchRecorder(m, state, item, on);
        else if (Is(m, item, kRadio))
            SwitchRadio(m, state, item, on);
        else
            Field<bool>(m, item, kOn) = on; // 82B0F000, 82B0E800
    }

    void UseGadget(ScriptMachine& m, EngineState& state, ScriptObject& item)
    {
        NoLampOnWeapon(m, item);
        if (!Is(m, item, kLighter)) // 82B00148
            SwitchGadget(m, state, item, !Field<bool>(m, item, kOn));
        else if (!Field<bool>(m, item, u"FireOn")) // 82B04DC8
            Strike(m, state, item);
    }

    void GadgetOfPerson(ScriptMachine& m, EngineState& state, ScriptObject& item, ScriptObject& person)
    {
        NoLampOnWeapon(m, item);
        if (Is(m, item, kLamp)) // 82B036A0
        {
            ReadyLamp(m, state, item);
            if (Field<bool>(m, item, kOn)) // 82B03470
                PartsOn(m, state, item);
            ScriptObject& light = Part(m, item, kLight);
            Field<bool>(m, light, u"bForceDynamicLight") = Field<bool>(m, light, u"CastDynamicShadows") = true;
        }
        else if (Is(m, item, kRecorder) || Is(m, item, kRadio))
            SoundsOfPerson(m, state, item, person);
    }

    void MoveItem(ScriptMachine& m, EngineState& state, ScriptObject& item, Goes where, int32_t hand, bool in_holster)
    {
        NoLampOnWeapon(m, item);
        if (Is(m, item, kRecorder) && where == Goes::Bag) // 82B052D0
            SwitchRecorder(m, state, item, false);
        Field<int32_t>(m, item, u"m_AttachPointIndex") = where == Goes::Hand ? hand : -1; // 82AFFEB8, 82AFFED0, 82AFFEE8
        Field<bool>(m, item, u"m_InHolster") = where == Goes::Bag && in_holster;
        if (Is(m, item, kLamp) && where == Goes::Down) // 82B03718
            PartsOff(m, state, item, 0x50000000);
        else if (Is(m, item, kLamp) && where == Goes::Hand) // 82B03768
        {
            ScriptObject& cone = Part(m, item, kCone);
            Field<Rotator>(m, cone, u"Rotation") = {};
            MarkComponent(m, state, cone, Change::Place);
        }
        else if (Is(m, item, kLighter) && (where == Goes::Hand || where == Goes::Bag)) // 82B04D70, 82B04D98
            Burn(m, state, item, where == Goes::Hand, true);
        else if ((Is(m, item, kRecorder) && where == Goes::Down) || (Is(m, item, kRadio) && where == Goes::Away)) // 82B05148, 82B06078
            SoundsGo(m, state, item);
    }

    void ShowItem(ScriptMachine& m, EngineState& state, ScriptObject& item, bool shown)
    {
        NoLampOnWeapon(m, item);
        ScriptObject& mesh = Part(m, item, u"m_Mesh");
        if (Is(m, item, kLighter)) // 82B04E30
        {
            if (Field<bool>(m, mesh, u"HiddenGame") == !shown)
                return;
            Hide(m, state, mesh, !shown);
            bool& burned = Field<bool>(m, item, u"WasFireOn");
            if (!shown)
                burned = Field<bool>(m, item, u"FireOn"), Burn(m, state, item, false, false);
            else if (burned)
                Burn(m, state, item, true, false);
            return;
        }
        Hide(m, state, mesh, !shown); // 82AFFF28
        if (!Is(m, item, kLamp))
            return;
        bool& on = Field<bool>(m, item, u"bShouldBeOn"); // 82B037C8
        if (!shown)
            on = Field<bool>(m, item, kOn);
        SwitchLamp(m, state, item, shown && on, false);
    }
}
