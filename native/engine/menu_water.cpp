#include "menu_water.h"

#include "bone_meshes.h"
#include "level_steps.h"
#include "lightning.h"
#include "particles.h"
#include "player_turn.h"
#include "scalar_math.h"
#include "sequences.h"
#include "water.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    using namespace Steps;
    namespace
    {
        struct Drop // SHMenuFluidSurfaceActor.FluidImpulseData
        {
            Vector place;
            float radius, strength, since;
        };
        static_assert(sizeof(Drop) == 24);

        float Now(ScriptMachine& m, EngineState& state) { return Field<float>(m, *WorldInfo(state), u"TimeSeconds"); }

        // 82C49FE0, 82C4BB58: the effects of a picture, if a game is on
        ScriptObject* EffectsOf(ScriptMachine& m, EngineState& state)
        {
            ScriptObject* const game = m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"Game"));
            return game && Is(m, *game, u"SHGame.SHGameInfo") ? m.Use(Field<ScriptObject*>(m, *game, u"SHSpecialEffects")) : nullptr;
        }

        ScriptObject& WaterOf(ScriptMachine& m, ScriptObject& actor)
        {
            ScriptObject* const c = m.Use(Field<ScriptObject*>(m, actor, u"FluidComponent"));
            return c ? *c : throw ScriptError("water without a surface");
        }

        void Add(ScriptMachine& m, ScriptObject& actor, const Drop& drop)
        {
            ScriptArray& all = Field<ScriptArray>(m, actor, u"Impulses");
            InsertInArray(ElementOf(m, actor, u"Impulses"), all, all.count, 1);
            reinterpret_cast<Drop*>(all.data)[all.count - 1] = drop;
        }

        // 82C31B60: where the next drop falls
        Vector WhereItRains(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            if (Field<bool>(m, actor, u"LinkRainDropSimulationToCameraPosition"))
            {
                ScriptObject* const effects = EffectsOf(m, state);
                if (!effects)
                    return {};
                const float reach = Field<float>(m, actor, u"LinkedCameraSimulationRadius"), now = Now(m, state);
                const float x = ToAndFro(float(double(now * 0.1f) + 0.75)) * reach, y = ToAndFro(float(double(now) + 1.5)) * reach;
                ScriptObject* const eye = EyeOfEffects(m, state, *effects);
                if (!eye)
                    return { x, y, 0.0f };
                const Vector at = Field<Vector>(m, *eye, u"Location");
                return { at.x + x, at.y + y, Field<Vector>(m, actor, u"Location").z };
            }
            m.random.Next(); // which nobody looks at
            const auto part = [&] { return (float(m.random.Next()) * 0x1.0002p-15f - 0.5f) * 2.0f; };
            const float y = part(), x = part();
            ScriptObject& water = WaterOf(m, actor);
            const Matrix& to_world = Field<Matrix>(m, water, u"LocalToWorld");
            const float radius = Inside(m, water, u"Bounds").Get<float>(u"SphereRadius");
            return { to_world.m[3][0] + x * radius * 0x1.51eb86p-1f, to_world.m[3][1] + y * radius * 0x1.51eb86p-1f, to_world.m[3][2] };
        }

        // Function 900, 82C31D90
        void Rain(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            const float now = Now(m, state);
            if (Field<float>(m, actor, u"RainDropDelay") + Field<float>(m, actor, u"LastTimeDropGenerated") < now)
            {
                const Vector place = WhereItRains(m, state, actor);
                Add(m, actor, { place, Field<float>(m, actor, u"RaindropRadius"), Field<float>(m, actor, u"RaindropStrength"), now });
                Field<float>(m, actor, u"LastTimeDropGenerated") = now;
                if (ScriptObject* const pool = m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"MyEmitterPool")); pool && Is(m, *pool, u"SHGame.SHEmitterPool"))
                    SpawnEffect(m, state, *pool, m.Use(Field<ScriptObject*>(m, actor, u"SplashParticle")), place, {});
            }
            ScriptArray& all = Field<ScriptArray>(m, actor, u"Impulses");
            const float falls = Field<float>(m, actor, u"RainDropFallDelay");
            for (int32_t i = 0; i < all.count; i++)
            {
                Drop* const drops = reinterpret_cast<Drop*>(all.data);
                const float arrives = drops[i].since + falls;
                if (!(arrives < now))
                    continue;
                StrikeWater(m, state, WaterOf(m, actor), drops[i].place, drops[i].strength, drops[i].radius, false);
                if (!(arrives + 0.5f < now)) // it presses for half a second
                    continue;
                drops[i] = drops[all.count - 1]; // the last one comes in its place
                RemoveFromArray(ElementOf(m, actor, u"Impulses"), all, all.count - 1, 1);
                i--;
            }
        }

        // 82C31FF8: each wave goes from one side to the other within a second, as three drops next to each other
        void Cross(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
        {
            constexpr double kPi = 3.141592653589793;
            ScriptArray& waves = Field<ScriptArray>(m, actor, u"WavesState");
            for (int32_t i = 0; i < waves.count; i++)
            {
                const float at = reinterpret_cast<const float*>(waves.data)[i];
                for (int32_t k = 0; k < 3; k++)
                {
                    ScriptObject& water = WaterOf(m, actor);
                    const Matrix& to_world = Field<Matrix>(m, water, u"LocalToWorld");
                    const Vector size = Inside(m, water, u"Bounds").Get<Vector>(u"BoxExtent");
                    const Vector place{ to_world.m[3][0] + LessMul(at * size.x, 2.0f, size.x), to_world.m[3][1] + size.y * 0x1.555556p-2f * (float(k) - 1.5f), to_world.m[3][2] };
                    const float radius = Field<float>(m, actor, u"RaindropRadius") * float(Sin(float(double(at) * kPi))) * 20.0f;
                    const float strength = std::fabs(float(Sin(float(double(at) * (2.0 * kPi))))) * Field<float>(m, actor, u"WaveStrength") * 0.05f;
                    Add(m, actor, { place, radius, strength, Now(m, state) });
                }
                if (at < 1.0f)
                    reinterpret_cast<float*>(waves.data)[i] = at + seconds;
                else // the last one comes in its place
                {
                    reinterpret_cast<float*>(waves.data)[i--] = reinterpret_cast<const float*>(waves.data)[waves.count - 1];
                    RemoveFromArray(ElementOf(m, actor, u"WavesState"), waves, waves.count - 1, 1);
                }
            }
        }
    }

    ScriptObject* PlayerOfEffects(ScriptMachine& m, const EngineState& state, ScriptObject& effects)
    {
        if (!As(m, Field<ScriptObject*>(m, effects, u"Outer"), u"Engine.Actor"))
            return nullptr;
        const ScriptArray& players = Field<ScriptArray>(m, *m.Use(state.engine), u"GamePlayers");
        ScriptObject* const first = players.count ? m.Use(reinterpret_cast<ScriptObject* const*>(players.data)[0]) : nullptr;
        return first ? m.Use(Field<ScriptObject*>(m, *first, u"Actor")) : throw ScriptError("a game that nobody plays");
    }

    ScriptObject* EyeOfEffects(ScriptMachine& m, const EngineState& state, ScriptObject& effects)
    {
        ScriptObject* const player = PlayerOfEffects(m, state, effects);
        if (!player)
            return nullptr;
        ScriptObject* const camera = m.Use(Field<ScriptObject*>(m, *player, u"PlayerCamera"));
        // Function 992, 82BF8C08
        ScriptObject* const seen = camera ? m.Use(Inside(m, *camera, u"ViewTarget").Get<ScriptObject*>(u"Target")) : player;
        return seen && Is(m, *seen, u"Engine.CameraActor") ? seen : camera;
    }

    bool TickMenuWater(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
    {
        Rain(m, state, actor);
        Cross(m, state, actor, seconds);
        return TickAsActor(m, state, actor, seconds);
    }

    void PaintShaft(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        ScriptObject* const effects = EffectsOf(m, state);
        ScriptObject* const player = effects ? PlayerOfEffects(m, state, *effects) : nullptr;
        ScriptObject* const seen = player ? m.Use(Field<ScriptObject*>(m, *player, u"ViewTarget")) : nullptr;
        uint8_t& mode = Field<uint8_t>(m, actor, u"CurrentDetailMode");
        mode = Field<uint8_t>(m, actor, seen && Is(m, *seen, u"Engine.CameraActor") ? u"CutsceneDetailMode" : u"GameDetailMode");

        // 82C50688
        ScriptObject*& paint = Field<ScriptObject*>(m, actor, u"CurrentMaterialInstance");
        ScriptObject* const sprite = m.Use(Field<ScriptObject*>(m, actor, u"VolumetricSprite"));
        if (!sprite)
            throw ScriptError("a shaft of light without a picture");
        if (uint8_t& painted = Field<uint8_t>(m, actor, u"CurrentMaterialInstanceDetailMode"); painted != mode)
        {
            const ObjectVariable& materials = VariableOf(m, *actor.type, u"VolumetricMaterials");
            if (mode >= materials.count)
                throw ScriptError("a shaft of light with more detail than there is");
            paint = m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), &actor, {}, nullptr);
            Field<ScriptObject*>(m, *paint, u"Parent") = reinterpret_cast<ScriptObject* const*>(actor.data + materials.offset)[mode];
            painted = mode;
            PaintMesh(m, state, *sprite, 0, paint);
        }
        if (!m.Use(paint))
            throw ScriptError("a shaft of light without a material");
        const auto name = [&](const char16_t* word) { return ScriptName{ m.World().Names().Index(word), 0 }; };
        const Vector colour = Field<Vector>(m, actor, u"GlowColor");
        const float size = Field<float>(m, actor, u"GlowSize");
        SetMaterialColour(m, *paint, name(u"codeGlowColor"), { colour.x, colour.y, colour.z, 1.0f });
        SetMaterialNumber(m, *paint, name(u"codeShaftsIntensity"), Field<float>(m, actor, u"ShadowsIntensity"));
        SetMaterialNumber(m, *paint, name(u"codeGlowSize"), size * 1.5f);
        SetMaterialNumber(m, *paint, name(u"codeGradientPower"), Field<float>(m, actor, u"GradientPower") * 0.8f);
        Field<float>(m, *sprite, u"Scale") = size * 0x1.111112p-4f * 0x1.ccccccp-1f;
    }

    void RegisterMenuWater(ScriptMachine& machine)
    {
        // Functions 888, 892 and 896: 82C31D50, 82C32C80, 82C32260
        machine.Register(u"SHGame.SHMenuFluidSurfaceActor.Init", [](NativeCall& call) {
            Field<float>(call.machine, *call.self, u"LastTimeDropGenerated") = 0.0f;
            ResizeArray(ElementOf(call.machine, *call.self, u"Impulses"), Field<ScriptArray>(call.machine, *call.self, u"Impulses"), 0);
        });
        machine.Register(u"SHGame.SHMenuFluidSurfaceActor.SetRaindropDelay", [](NativeCall& call) { Field<float>(call.machine, *call.self, u"RainDropDelay") = call.Get<float>(0); });
        machine.Register(u"SHGame.SHMenuFluidSurfaceActor.ActivateWaveSimulation", [](NativeCall& call) {
            ScriptArray& waves = Field<ScriptArray>(call.machine, *call.self, u"WavesState");
            InsertInArray(ElementOf(call.machine, *call.self, u"WavesState"), waves, waves.count, 1);
            reinterpret_cast<float*>(waves.data)[waves.count - 1] = 0.0f;
        });
    }
}
