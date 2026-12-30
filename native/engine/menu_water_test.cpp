// The water behind the main menu and shafts of light (menu_water.h), with things made here and no game data. The comparison with the original is
// native/parity/menu_water_parity.inl.

#include "components.h"
#include "menu_water.h"
#include "mind_world.h"
#include "water.h"

#include <cmath>
#include <cstring>

namespace
{
    using namespace MindTest;

    struct Test : MindWorld
    {
        struct Drop
        {
            Vector place;
            float radius, strength, since;
        };
        ScriptObject *pond = nullptr, *surface = nullptr, *effects = nullptr, *camera = nullptr, *film = nullptr;

        Drop& DropAt(int32_t i) { return reinterpret_cast<Drop*>(List(*pond, u"Impulses").data)[i]; }
        float& Time() { return Real(*info, u"TimeSeconds"); }
        void Tick(float seconds = 0.034f) { TickMenuWater(machine, state, *pond, seconds); }

        Test()
        {
            RegisterMenuWater(machine);
            // A pond of 200 by 200 around (1000, 0) at the height 100
            pond = &Make(u"SHGame.SHMenuFluidSurfaceActor"), surface = &Make(u"Engine.FluidSurfaceComponent");
            In(*pond, u"FluidComponent") = surface, In(*surface, u"Owner") = pond, In(*pond, u"WorldInfo") = info;
            Way(*pond, u"Location") = { 1000, 0, 100 }, Way(*pond, u"DrawScale3D") = { 1, 1, 1 }, Real(*pond, u"DrawScale") = 1;
            Of<Matrix>(*surface, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 1000, 0, 100 });
            for (const auto& [name, value] : { std::pair(u"FluidWidth", 200.0f), { u"FluidHeight", 200.0f }, { u"GridSpacing", 10.0f }, { u"GridSpacingLowRes", 800.0f }, { u"FluidUpdateRate", 30.0f }, { u"DeactivationDistance", 3000.0f } })
                Real(*surface, name) = value;
            Whole(*surface, u"SimulationQuadsX") = Whole(*surface, u"SimulationQuadsY") = 200, Whole(*engine, u"MaxFluidNumVerts") = 1 << 20;
            Yes(*surface, u"EnableSimulation") = Yes(*surface, u"bShowFluidSimulation") = true;
            const Members bounds = Inside(machine, *surface, u"Bounds");
            bounds.Get<Vector>(u"Origin") = { 1000, 0, 100 }, bounds.Get<Vector>(u"BoxExtent") = { 100, 90, 10 }, bounds.Get<float>(u"SphereRadius") = 150;
            MakeWater(machine, state, *surface, true);
            Real(*pond, u"RainDropDelay") = 1, Real(*pond, u"RainDropFallDelay") = 0.2f, Real(*pond, u"RaindropRadius") = 20, Real(*pond, u"RaindropStrength") = 3, Real(*pond, u"WaveStrength") = 40;

            effects = &Make(u"SHGame.SHSpecialEffectsManager"), camera = &Make(u"SHGame.SHPlayerCamera"), film = &Make(u"Engine.CameraActor");
            In(*game, u"SHSpecialEffects") = effects, In(*effects, u"Outer") = game, In(*player, u"PlayerCamera") = camera;
        }

        void Raining()
        {
            machine.Tell(*pond, u"Init");
            Tick();
            const Drop first = Count(*pond, u"Impulses") == 1 ? DropAt(0) : Drop{};
            Expect(Count(*pond, u"Impulses") == 1 && first.radius == 20 && first.strength == 3 && first.since == 10 && first.place.z == 100 && std::fabs(first.place.x - 1000) <= 99.1f && std::fabs(first.place.y) <= 99.1f, "a drop falls somewhere on the water");
            Expect(state.waters.at(surface)->pushes[0].empty() && state.waters.at(surface)->pushes[1].empty(), "it is on its way");
            Time() = 10.3f, Tick();
            const Water& water = *state.waters.at(surface);
            Expect(water.pushes[0].size() + water.pushes[1].size() == 1 && Count(*pond, u"Impulses") == 1, "it strikes the water, and no other falls before its time");
            Time() = 10.9f, Tick();
            Expect(Count(*pond, u"Impulses") == 0, "after half a second it is over");
            machine.Tell(*pond, u"SetRaindropDelay", 0.25f);
            Tick();
            Expect(Real(*pond, u"RainDropDelay") == 0.25f && Count(*pond, u"Impulses") == 1, "it can rain harder");
            In(*info, u"MyEmitterPool") = &Make(u"Engine.Object"), Time() = 11.2f, Tick();
            Expect(Count(*pond, u"Impulses") == 2, "without splashes where nothing makes them");
            machine.Tell(*pond, u"Init");
            Expect(Count(*pond, u"Impulses") == 0 && Real(*pond, u"LastTimeDropGenerated") == 0, "and begin anew");
            In(*pond, u"FluidComponent") = nullptr;
            Expect(Refused([&] { Tick(); }, "without a surface"), "there has to be water");
        }

        void Around() // where somebody looks
        {
            Yes(*pond, u"LinkRainDropSimulationToCameraPosition") = true, Real(*pond, u"LinkedCameraSimulationRadius") = 50;
            Way(*camera, u"Location") = { 5000, 600, 300 }, Way(*film, u"Location") = { -5000, 0, 0 };
            const auto next = [&] { return Time() += 2, ResizeArray(ElementOf(machine, *pond, u"Impulses"), List(*pond, u"Impulses"), 0), Tick(), DropAt(0).place; };
            Vector at = next();
            Expect(std::fabs(at.x - 5000) <= 50 && std::fabs(at.y - 600) <= 50 && at.z == 100, "the rain follows the camera");
            Inside(machine, *camera, u"ViewTarget").Get<ScriptObject*>(u"Target") = film, at = next();
            Expect(std::fabs(at.x + 5000) <= 50, "or that of a film");
            In(*player, u"PlayerCamera") = nullptr, at = next();
            Expect(std::fabs(at.x) <= 50 && at.z == 0, "or stays in the middle of the world");
            In(*info, u"Game") = nullptr, at = next();
            Expect(at == Vector{}, "or in one place");
            Expect(!PlayerOfEffects(machine, state, *pond) && PlayerOfEffects(machine, state, *effects) == player, "whose effects they are");
            Put(*engine, u"GamePlayers", {});
            Expect(Refused([&] { PlayerOfEffects(machine, state, *effects); }, "nobody plays"), "somebody has to play");
        }

        void Waves()
        {
            Real(*pond, u"RainDropDelay") = 1000, Real(*pond, u"RainDropFallDelay") = 1000;
            machine.Tell(*pond, u"ActivateWaveSimulation"), machine.Tell(*pond, u"ActivateWaveSimulation");
            const auto wave = [&](int32_t i) -> float& { return reinterpret_cast<float*>(List(*pond, u"WavesState").data)[i]; };
            wave(1) = 0.25f;
            Tick(0.5f);
            Expect(Count(*pond, u"Impulses") == 6 && DropAt(0).place.x == 1105 && DropAt(0).radius == 0 && DropAt(3).place.x == 1052.5f && DropAt(3).place.y < DropAt(4).place.y && DropAt(4).place.y < DropAt(5).place.y, "two waves of three drops each");
            Expect(std::fabs(DropAt(3).strength - 2) < 1e-4f && std::fabs(DropAt(3).radius - 282.8427f) < 1e-2f, "strongest after a quarter of the way");
            Expect(wave(0) == 0.5f && wave(1) == 0.75f, "they go on");
            Tick(0.5f);
            Expect(Count(*pond, u"WavesState") == 2 && wave(0) == 1, "until they are on the other side");
            Tick(0.5f);
            Expect(Count(*pond, u"WavesState") == 0, "and then no more");
        }

        void Shafts()
        {
            ScriptObject &shaft = Make(u"SHGame.SHVolumetricActor"), &sprite = Make(u"OurGameFramework.BillboardMeshComponent");
            Byte(shaft, u"GameDetailMode") = 1, Byte(shaft, u"CutsceneDetailMode") = 2, Real(shaft, u"GlowSize") = 10, Real(shaft, u"GradientPower") = 2, Real(shaft, u"ShadowsIntensity") = 0.5f, Way(shaft, u"GlowColor") = { 1, 2, 3 };
            Expect(Refused([&] { PaintShaft(machine, state, shaft); }, "without a picture"), "a shaft of light is a picture");
            In(shaft, u"VolumetricSprite") = &sprite;
            ScriptObject* const paints[] = { &Make(u"Engine.MaterialInstanceConstant"), &Make(u"Engine.MaterialInstanceConstant"), &Make(u"Engine.MaterialInstanceConstant") };
            std::memcpy(shaft.data + VariableOf(machine, *shaft.type, u"VolumetricMaterials").offset, paints, sizeof(paints));
            PaintShaft(machine, state, shaft);
            ScriptObject* const first = In(shaft, u"CurrentMaterialInstance");
            Expect(first && In(*first, u"Parent") == paints[1] && Count(*first, u"ScalarParameterValues") == 3 && Count(*first, u"VectorParameterValues") == 1 && At(sprite, u"Materials") == first, "it is painted for the game");
            const auto number = [&](int32_t i) { return InList(machine, *first, u"ScalarParameterValues", List(*first, u"ScalarParameterValues"), i).Get<float>(u"ParameterValue"); };
            Expect(first && number(0) == 0.5f && number(1) == 15 && std::fabs(number(2) - 1.6f) < 1e-6f && std::fabs(Real(sprite, u"Scale") - 0.6f) < 1e-5f, "with its size and strength");
            PaintShaft(machine, state, shaft);
            const bool same = In(shaft, u"CurrentMaterialInstance") == first;
            In(*player, u"ViewTarget") = film, PaintShaft(machine, state, shaft);
            Expect(same && In(shaft, u"CurrentMaterialInstance") != first && In(*In(shaft, u"CurrentMaterialInstance"), u"Parent") == paints[2], "and anew only when a film begins");
            Byte(shaft, u"CutsceneDetailMode") = 3;
            Expect(Refused([&] { PaintShaft(machine, state, shaft); }, "more detail"), "there are three materials");
            Byte(shaft, u"CurrentMaterialInstanceDetailMode") = 3, In(shaft, u"CurrentMaterialInstance") = nullptr;
            Expect(Refused([&] { PaintShaft(machine, state, shaft); }, "without a material"), "one of which it needs");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Raining, &Test::Around, &Test::Waves, &Test::Shafts })
        try
        {
            Test t; // each begins anew
            (t.*part)();
            failures += t.failures;
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n", e.what());
            failures++;
        }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
