// The surface of water (water.h), with a made-up pond and no game data. The comparison with the original is RunWaters in native/parity/frame_parity.inl.

#include "components.h"
#include "mind_world.h"
#include "water.h"

#include "../scene/ripple_steps.h"

#include <cmath>
#include <numeric>

namespace
{
    using namespace MindTest;

    // A pond of 200 by 200 at the height 100
    struct Test : MindWorld
    {
        ScriptObject *pond = nullptr, *surface = nullptr, *eyes = nullptr;

        Water& Now() { return *state.waters.at(surface); }
        float& Height(int32_t x, int32_t y) { return Now().heights[size_t(1 - Now().now)][size_t(y * Now().row + x)]; } // in the grid that was written last
        float Unrest() { return std::accumulate(Now().heights[size_t(1 - Now().now)].begin(), Now().heights[size_t(1 - Now().now)].end(), 0.0f, [](float a, float b) { return a + std::fabs(b); }); }
        void Tick(float seconds = 0.034f) { TickWater(machine, state, *surface, seconds); }
        void Strike(const Vector& at, float strength = 5, float radius = 25, bool once = true) { StrikeWater(machine, state, *surface, at, strength, radius, once); }
        size_t Waiting() { return Now().pushes[0].size() + Now().pushes[1].size(); }

        Test()
        {
            pond = &Make(u"Engine.FluidSurfaceActor"), surface = &Make(u"Engine.FluidSurfaceComponent");
            In(*pond, u"FluidComponent") = surface, In(*surface, u"Owner") = pond;
            Way(*pond, u"Location") = { 1000, 0, 100 }, Way(*pond, u"DrawScale3D") = { 1, 1, 1 }, Real(*pond, u"DrawScale") = 1;
            Of<Matrix>(*surface, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 1000, 0, 100 });
            for (const auto& [name, value] : { std::pair(u"FluidWidth", 200.0f), { u"FluidHeight", 200.0f }, { u"GridSpacing", 10.0f }, { u"GridSpacingLowRes", 800.0f }, { u"FluidUpdateRate", 30.0f }, { u"FluidDamping", 1.0f }, { u"FluidTravelSpeed", 1.0f },
                                               { u"DeactivationDistance", 3000.0f }, { u"DetailSize", 100.0f }, { u"TestRippleFrequency", 1.0f }, { u"TestRippleRadius", 30.0f }, { u"ForceImpact", -3.0f }, { u"ForceContinuous", -200.0f } })
                Real(*surface, name) = value;
            Whole(*surface, u"SimulationQuadsX") = Whole(*surface, u"SimulationQuadsY") = 200, Whole(*surface, u"DetailResolution") = 256, Whole(*engine, u"MaxFluidNumVerts") = 1 << 20;
            Yes(*surface, u"EnableSimulation") = Yes(*surface, u"bShowFluidSimulation") = true;
            eyes = reinterpret_cast<ScriptObject**>(List(*engine, u"GamePlayers").data)[0];
            Way(*eyes, u"LastViewLocation") = { 1000, 0, 200 };
        }

        void Making()
        {
            Yes(*surface, u"bShowDetailNormals") = true;
            MakeWater(machine, state, *surface, false);
            const bool still = !Now().waves && !Yes(*surface, u"bShowDetailNormals") && Now().all_points == Water::Place{ 5, 5 } && Now().step[0] == 40 && Real(*surface, u"FluidWidth") == 200;
            MakeWater(machine, state, *surface, true);
            Expect(still && Now().waves && Now().all_points == Water::Place{ 21, 21 } && Now().points == Water::Place{ 21, 21 } && Now().row == 24 && Real(*surface, u"FluidWidth") == 210, "still water has a coarse grid, and waves a fine one");
            const MeshBounds around = MeasureWater(machine, *surface);
            Expect(around.box.centre.x == 1000 && around.box.centre.z == 100 && around.box.extent.x == 105 && around.box.extent.z == 10, "how much room it takes");
            Whole(*engine, u"MaxFluidNumVerts") = 100, MakeWater(machine, state, *surface, true);
            const bool fewer = Now().points[0] < 21 && Now().wanted[0] == (Now().all_points[0] - Now().points[0]) / 2;
            Real(*surface, u"GridSpacingLowRes") = 0, Real(*surface, u"FluidWidth") = Real(*surface, u"FluidHeight") = 3000, MakeWater(machine, state, *surface, true);
            Expect(fewer && Real(*surface, u"GridSpacingLowRes") > 1, "no more points than the engine allows");
            Of<Matrix>(*surface, u"LocalToWorld") = {}, Of<Matrix>(*surface, u"LocalToWorld").m[3][3] = 1, Real(*surface, u"FluidWidth") = Real(*surface, u"FluidHeight") = 100, MakeWater(machine, state, *surface, true);
            Expect(Now().all_points[0] == 13, "one without a size in the world has its own");
        }

        void Spreading()
        {
            Strike({ 1000, 0, 100 });
            Expect(state.waters.empty(), "nothing is there to strike yet");
            MakeWater(machine, state, *surface, false), Tick();
            Strike({ 1500, 0, 100 });
            const bool beside = !Now().waves;
            Strike({ 1000, 0, 100 });
            const bool wakes = Now().waves && Waiting() == 1;
            Tick();
            const float middle = Height(10, 10);
            Expect(beside && wakes && middle != 0 && Height(1, 1) == 0 && Now().seen + Now().begun > 0, "whoever strikes still water makes waves in the middle of it");
            bool far = false, even = true;
            for (int i = 0; i < 20; i++)
            {
                Tick(), far |= Height(2, 10) != 0;
                even = even && std::fabs(Height(4, 10) - Height(10, 4)) < 1e-3f && Height(0, 10) == 0;
            }
            Expect(far && even && Now().unrest > 0, "they spread to all sides, and the edge stays at rest");
            Real(*surface, u"FluidDamping") = 100;
            for (int i = 0; i < 4; i++)
                Tick();
            Expect(Now().unrest < 5 && !Now().begun && Unrest() == 0, "they die down, and then nothing has to be done");
            Real(*surface, u"FluidDamping") = 0, Strike({ 1000, 0, 100 }, 100, 40, false), Tick(0.07f);
            const bool pushed = Unrest() > 0;
            Yes(*surface, u"bPause") = true;
            const std::vector<float> before = Now().heights[0];
            Tick();
            Expect(pushed && before == Now().heights[0], "something that pushes for a while; and none moves in a pause");
        }

        void Following()
        {
            Whole(*surface, u"SimulationQuadsX") = Whole(*surface, u"SimulationQuadsY") = 11;
            MakeWater(machine, state, *surface, true), Tick();
            const bool centred = Now().points[0] == 13 && Now().begins[0][0] == 4;
            Strike({ 1000, 0, 100 }), Tick();
            Way(*eyes, u"LastViewLocation") = { 1040, -500, 200 }, Tick(), Tick();
            Expect(centred && Now().wanted == Water::Place{ 8, 0 } && Unrest() > 0 && Real(*surface, u"ViewDistance") > 300, "the waves are where somebody looks, but only on the water");
            Way(*eyes, u"LastViewLocation") = { 960, 500, 200 }, Tick(), Tick();
            Expect(Now().wanted == Water::Place{ 0, 8 }, "and to the other side");
            In(*surface, u"TargetSimulation") = pond, Tick();
            Expect(Now().wanted == Water::Place{ 4, 4 }, "or around something");
            Way(*eyes, u"LastViewLocation") = { 90000, 0, 0 }, Tick(9.5f);
            const bool waits = Now().waves;
            Tick(1);
            const bool stops = !Now().waves && Real(*surface, u"DeactivationTimer") == 10;
            Strike({ 1000, 0, 100 });
            Expect(waits && stops && !Now().waves, "they stop when nobody has been near for ten seconds, and nothing wakes them");
        }

        void Trying()
        {
            MakeWater(machine, state, *surface, true);
            Yes(*surface, u"bTestRipple") = true, Real(*surface, u"TestRippleTime") = 0, Tick();
            const bool once = Waiting() == 1 && Real(*surface, u"TestRippleTime") == 1 && Now().pushes[size_t(Now().turn)][0].once;
            Real(*surface, u"TestRippleFrequency") = 0, Yes(*surface, u"bTestRippleCenterOnDetail") = true, Way(*surface, u"DetailPosition") = { 1000, 0, 100 }, Real(*surface, u"TestRippleTime") = 0, Tick();
            Expect(once && Waiting() == 1 && !Now().pushes[size_t(Now().turn)][0].once, "water that strikes itself, to try it");
        }

        void Fine()
        {
            Yes(*surface, u"EnableDetail") = true, Yes(*surface, u"EnableSimulation") = false;
            MakeWater(machine, state, *surface, false), Tick();
            PlaceRipples(machine, state, *surface, { 1500, -10, 100 });
            const bool kept = Now().ripples_near[0] == 50 && Now().ripples_near[1] == -10 && Now().ripples_at[1] > -10 && Way(*surface, u"DetailPosition").x == 1500;
            Strike({ 1050, -10, 100 }, 1, 5);
            Expect(kept && Now().ripples && !Now().waves && Waiting() == 1, "fine ripples stay on the water, and only where they are something is felt");
            Expect(Refused([&] { Tick(); }, "fine ripples"), "the graphics card works them out, which is not written, and says so");
        }

        // What the graphics card is told to do for the fine ripples. The comparison with the original is native/parity/fine_ripples_parity.inl
        void Steps()
        {
            using Scene::RippleStep;
            for (const auto& [name, value] : { std::pair(u"DetailUpdateRate", 20.0f), { u"DetailDamping", 3.0f }, { u"DetailTravelSpeed", 0.5f }, { u"DetailTransfer", 0.5f }, { u"DetailHeightScale", 2.0f } })
                Real(*surface, name) = value;
            Yes(*surface, u"EnableDetail") = true, Yes(*surface, u"EnableSimulation") = false;
            MakeWater(machine, state, *surface, false);
            Scene::WaitingRipples waiting;
            state.ripple = [&](ScriptObject& component, Water& water) { waiting.Move(machine, component, water); };
            Expect(waiting.Take(*surface).empty(), "nothing is to be done for water that nobody has heard of");
            // A turn works with the strokes and the time of the turn before it.
            const auto later = [&](float seconds) { return Tick(seconds), waiting.Take(*surface), Tick(0), waiting.Take(*surface); };
            Way(*eyes, u"LastViewLocation") = { 1010, 0, 200 }, Strike({ 1010, 0, 100 }, 1, 5);
            const std::vector<RippleStep> early = later(0.01f);
            Expect(early.size() == 1 && early[0].kind == RippleStep::Push && std::fabs(early[0].place[0] - 0.5f) < 0.01f && early[0].radius == 0.05f && early[0].within[2] > 20 && Now().ripples_begun, "a stroke is felt at once, even when there is no time for it to spread");
            Strike({ 1010, 0, 100 }, 1, 5), Strike({ 1012, 0, 100 }, 1, 5, false), Strike({ 1010, 44.9f, 100 }, 1, 5);
            const std::vector<RippleStep> steps = later(0.11f);
            std::vector<int> kinds;
            for (const RippleStep& step : steps)
                kinds.push_back(step.kind);
            Expect(kinds == std::vector<int>{ 0, 0, 0, 1, 0, 1, 2 }, "strokes come first, what goes on comes before each step, and in the end it is seen how steep they are");
            Expect(kinds.size() == 7 && steps[3].from == steps[0].into && steps[5].from == steps[3].into && steps[5].older == steps[3].from && steps[6].from == steps[5].into && std::fabs(steps[3].keeps - 0.9f) < 1e-6f && steps[6].scale == 2 && std::fabs(steps[1].within[1] + steps[1].within[3] - 255) < 0.01f, "each picture comes from the two before it");
            Expect(later(5).size() == 17 && waiting.Take(*surface).empty(), "no more than sixteen steps at once, and each is done once");
        }

        void Calls()
        {
            In(*surface, u"Owner") = nullptr, MakeWater(machine, state, *surface, true);
            Expect(Refused([&] { Tick(); }) && Refused([&] { Strike({ 1000, 0, 100 }); }), "water that belongs to nobody");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Making, &Test::Spreading, &Test::Following, &Test::Trying, &Test::Fine, &Test::Steps, &Test::Calls })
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
