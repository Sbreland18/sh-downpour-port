// Whether somebody can walk or jump straight to a place, and how fast they jump off (walkable.h). With a made-up level of round plates and pillars
// and no game data. The comparison with the original is native/parity/script_test.cpp.

#include "mind_world.h"
#include "walkable.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace
{
    using namespace MindTest;

    struct Test : BehavingWorld
    {
        enum Physics : uint8_t { kNone = 0, kWalking = 1, kFlying = 4, kSpider = 8 };
        static constexpr uint32_t kNo = 0, kYes = kOnFoot, kJumps = kOnFoot | kByJumping;
        static constexpr float kTall = 40; // half of what somebody measures

        Test()
        {
            Yes(*info, u"bBegunPlay") = true, Real(*info, u"WorldGravityZ") = -500;
            Stand(*murphy, { 0, 0, kTall + 1 }, 20, kTall), In(*murphy, u"CylinderComponent") = In(*murphy, u"CollisionComponent"), In(*murphy, u"Class") = Class(u"SHGame.SHPlayerPawn");
            ScriptObject &plain = Default(u"SHGame.SHPlayerPawn"), &cylinder = Make(u"Engine.CylinderComponent"), &wide = Make(u"Engine.CylinderComponent");
            In(plain, u"CylinderComponent") = &cylinder, Real(cylinder, u"CollisionRadius") = 20, Real(cylinder, u"CollisionHeight") = kTall;
            In(Default(u"Engine.NavigationPoint"), u"CylinderComponent") = &wide, Real(wide, u"CollisionRadius") = 50;
            ScriptObject& everywhere = Make(u"Engine.DefaultPhysicsVolume");
            In(*info, u"PhysicsVolume") = In(*murphy, u"PhysicsVolume") = &everywhere, In(everywhere, u"WorldInfo") = info;
            Byte(*murphy, u"Physics") = kWalking;
            Real(*murphy, u"MaxStepHeight") = 25, Real(*murphy, u"MaxJumpHeight") = 80, Real(*murphy, u"WalkableFloorZ") = 0.7f, Real(*murphy, u"GroundSpeed") = 300, Real(*murphy, u"JumpZ") = 400;
            Real(*murphy, u"MaxFallSpeed") = 1000, Real(*murphy, u"AIMaxFallSpeedFactor") = 1, Real(*murphy, u"BaseEyeHeight") = 30, Real(*murphy, u"LedgeCheckThreshold") = 4;
        }
        ScriptObject& Plate(const Vector& top, float radius, float thick = 20) // a round floor
        {
            ScriptObject& floor = Make(u"Engine.Actor");
            Stand(floor, { top.x, top.y, top.z - thick }, radius, thick), Yes(floor, u"bWorldGeometry") = true, Byte(floor, u"CollisionType") = 3;
            return floor;
        }
        uint32_t To(const Vector& place) { return CanWalkTo(machine, state, *murphy, place); }
        void Is(uint32_t found, uint32_t wanted, const char* what)
        {
            if (found != wanted)
                std::printf("      found %u instead of %u\n", found, wanted);
            Expect(found == wanted, what);
        }

        void Walking()
        {
            Is(To({ 500, 0, 41 }), kNo, "over nothing");
            Plate({ 0, 0, 0 }, 1000);
            Is(To({ 10, 0, 41 }), kYes, "where somebody stands already");
            Is(To({ 500, 0, 41 }), kYes, "over a floor");
            Is(To({ 1300, 0, 41 }), kNo, "too far");
            const Vector here = Way(*murphy, u"Location");
            Expect(here == Vector{ 0, 0, kTall + 1 }, "nobody has moved meanwhile");
            Plate({ 300, 0, 20 }, 60);
            Is(To({ 500, 0, 41 }), kYes, "over a step");
            Is(To({ 300, 0, 61 }), kYes, "onto it");
            Plate({ -300, 0, 60 }, 60, 40);
            Is(To({ -300, 0, 101 }), kNo, "not onto something high");
            Yes(*murphy, u"bJumpCapable") = true;
            Is(To({ -300, 0, 101 }), kJumps, "but with a jump");
            Yes(*murphy, u"bJumpCapable") = false;
            Plate({ 0, 300, 200 }, 30, 200);
            Is(To({ 0, 600, 41 }), kNo, "behind a pillar");
            Yes(*murphy, u"bCanCrouch") = true, Real(*murphy, u"CrouchRadius") = 5, Real(*murphy, u"CrouchHeight") = 10;
            Is(To({ 500, 0, 41 }), kYes, "crouching");
        }

        void Edges()
        {
            Plate({ 0, 0, 0 }, 200), Plate({ 600, 0, -100 }, 300);
            Is(To({ 600, 0, -59 }), kNo, "down from an edge");
            Yes(*murphy, u"bJumpCapable") = true;
            Is(To({ 600, 0, -59 }), kJumps, "with a jump");
            Is(To({ -600, 0, -59 }), kNo, "but not into nothing");
        }
        void Others()
        {
            Plate({ 0, 0, 0 }, 1000);
            Byte(*murphy, u"Physics") = kNone;
            Is(To({ 300, 0, 41 }), 1, "somebody who does not walk, but could stand there");
            Is(To({ 1100, 0, 41 }), kNo, "or not");
            Yes(*murphy, u"bCanFly") = true;
            Is(To({ 1100, 0, 41 }), 1, "unless they fly");
            Byte(*murphy, u"Physics") = kFlying;
            Expect(Refused([&] { To({ 300, 0, 41 }); }, "somebody who flies"), "flying is not written");
            Yes(*murphy, u"bCanFly") = false;
            const auto surrounds = [&](const char16_t* kind) -> ScriptObject& {
                ScriptObject& volume = Make(kind);
                return Stand(volume, {}, 5000, 5000), Yes(volume, u"bBlockActors") = Yes(*In(volume, u"CollisionComponent"), u"BlockActors") = false, volume;
            };
            Whole(*In(*info, u"PhysicsVolume"), u"Priority") = -10, Byte(*murphy, u"Physics") = kNone;
            surrounds(u"Engine.LadderVolume");
            Is(To({ 1100, 0, 41 }), kNo, "from a ladder one walks");
            ScriptObject& sea = surrounds(u"Engine.PhysicsVolume");
            Yes(sea, u"bWaterVolume") = true, Whole(sea, u"Priority") = 5;
            Expect(Refused([&] { To({ 300, 0, 41 }); }, "somebody in water"), "swimming is not written");
            Yes(*info, u"bBegunPlay") = false;
            Expect(Refused([&] { To({ 300, 0, 41 }); }, "has not begun"), "a level that has not begun");
        }
        void Ceilings()
        {
            Plate({ 0, 0, 122 }, 1000), Byte(*murphy, u"Physics") = kSpider, Way(*murphy, u"Floor") = { 0, 0, -1 };
            Is(To({ 300, 0, 41 }), kYes, "along a ceiling");
            Is(To({ 1150, 0, 41 }), kNo, "until it ends");
        }
        void Volumes() // that begin somewhere on the way
        {
            Plate({ 0, 0, 0 }, 1000), Whole(*In(*info, u"PhysicsVolume"), u"Priority") = -10;
            ScriptObject& fire = Make(u"Engine.PhysicsVolume");
            Stand(fire, { 300, 0, 0 }, 100, 200), Yes(fire, u"bBlockActors") = Yes(*In(fire, u"CollisionComponent"), u"BlockActors") = false;
            Is(To({ 500, 0, 41 }), kYes, "through another volume");
            Yes(fire, u"bPainCausing") = true, Real(fire, u"DamagePerSec") = 5;
            Is(To({ 500, 0, 41 }), kNo, "not through fire");
            Yes(fire, u"bAIShouldIgnorePain") = true;
            Is(To({ 500, 0, 41 }), kYes, "unless it does not matter");
            Yes(fire, u"bWaterVolume") = true;
            Is(To({ 500, 0, 41 }), kNo, "nor through water");
            Yes(*murphy, u"bCanSwim") = true;
            Expect(Refused([&] { To({ 500, 0, 41 }); }, "somebody who swims"), "swimming is not written");
        }

        void Jumping()
        {
            Vector speed;
            Real(*murphy, u"JumpZ") = 600;
            const auto jump = [&](const Vector& to, bool falling = false) { return SuggestJump(machine, state, *murphy, to, {}, falling, speed); };
            const auto off = [&](float x, float y, float z) { return std::abs(speed.x - x) + std::abs(speed.y - y) + std::abs(speed.z - z) < 0.1f; };
            Expect(!jump({ 0, 0, 100 }) && off(0, 0, 600), "straight up");
            Expect(jump({ 0, 300, 0 }) && off(0, 300, 500), "far");
            Expect(!jump({ 600, 0, 0 }) && off(300, 0, 600), "too far: as strongly as they can");
            Expect(jump({ 300, 0, -600 }) && off(238.9f, 0, 150), "down: a small hop");
            Expect(jump({ 30, 0, 150 }) && off(75, 0, 575), "up: slower, so that there is time");
            Expect(!jump({ 30, 0, 200 }) && off(300, 0, 600), "too high");
            Expect(!jump({ 30, 0, 150 }, true) && jump({ 300, 0, 0 }, true) && off(300, 0, 500), "coming down at the end");
            Expect(Refused([&] { jump({ 1e9f, 0, 0 }); jump({ 1e9f, 0, 1e9f }, true); }, "never ends"), "a jump without an end");
            Real(*murphy, u"JumpZ") = 0;
            Expect(!jump({ 300, 0, 0 }) && off(0, 0, 0), "somebody who can't jump");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Walking, &Test::Edges, &Test::Others, &Test::Ceilings, &Test::Volumes, &Test::Jumping })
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
