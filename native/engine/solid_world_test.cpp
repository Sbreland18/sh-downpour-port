// Solid bodies: how they fall, rest, push and ignore each other. The original's are PhysX's, so there is nothing to compare number by number;
// what is checked is what has to hold for any (no game data).

#include "solid_world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace
{
    using namespace Native;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
    bool Near(float a, float b, float by) { return std::fabs(a - b) <= by; }
    Matrix At(const Vector& place, const Rotator& turn = {}) { return Matrix::FromRotationAndOrigin(turn, place); }
    Vector PlaceOf(const SolidWorld& world, SolidWorld::Id id)
    {
        const Matrix at = world.PlaceOf(id);
        return { at.m[3][0], at.m[3][1], at.m[3][2] };
    }
    bool Refused(const std::function<void()>& what)
    {
        try
        {
            what();
        }
        catch (const std::runtime_error&)
        {
            return true;
        }
        return false;
    }
    SolidShape Block(const Vector& extent, const Matrix& place = At({}))
    {
        SolidShape s;
        s.blocks.push_back({ place, extent });
        return s;
    }
    SolidShape Ball(float radius, const Vector& centre = {})
    {
        SolidShape s;
        s.balls.push_back({ centre, radius });
        return s;
    }
    void Pass(SolidWorld& world, float seconds)
    {
        for (int i = 0; i < int(seconds * 60.0f + 0.5f); i++)
            world.Step(1.0f / 60.0f, 1.0f / 60.0f, 4);
    }
    using Kind = SolidBody::Kind;
    SolidBody Body(SolidShape shape, const Matrix& place, Kind kind)
    {
        SolidBody b;
        b.shape = std::move(shape), b.place = place, b.kind = kind;
        b.is = 1, b.meets = 1, b.friction = 0.7f;
        return b;
    }
}

int main()
{
    try
    {
        const Vector down{ 0, 0, -520 };
        {
            const SolidSteps one = StepsFor(0.01f, 0.02f, 4), three = StepsFor(0.05f, 0.02f, 4), few = StepsFor(0.5f, 0.02f, 4), tiny = StepsFor(0.0001f, 0.02f, 4);
            Expect(one.count == 1 && one.seconds == 0.01f && three.count == 3 && Near(three.seconds, 0.05f / 3, 1e-6f) && few.count == 4 && few.seconds == 0.02f && tiny.count == 1 && Near(tiny.seconds, 0.0025f, 1e-6f), "how time is cut into steps");
        }
        {
            SolidWorld world;
            world.SetGravity(down);
            const auto floor = *world.Add(Body(Block({ 500, 500, 10 }), At({ 0, 0, -10 }), Kind::Still));
            const auto box = *world.Add(Body(Block({ 20, 20, 20 }), At({ 0, 0, 120 }), Kind::Free));
            Pass(world, 0.25f);
            Expect(Near(PlaceOf(world, box).z, 120 - 0.5f * 520 * 0.0625f, 2.0f) && Near(world.VelocityOf(box).z, -130, 5), "it falls as fast as it should");
            Pass(world, 4);
            Expect(Near(PlaceOf(world, box).z, 20, 1.5f) && Near(PlaceOf(world, box).x, 0, 1) && !world.IsAwake(box), "and comes to rest on the floor");
            world.Push(box, { world.MassOf(box) * 200, 0, 0 });
            Expect(world.IsAwake(box) && Near(world.VelocityOf(box).x, 200, 1), "a push gives it speed");
            Pass(world, 3);
            const float slid = PlaceOf(world, box).x;
            Expect(slid > 15 && slid < 90, "which friction takes");
            world.SetFree(box, false);
            Expect(!world.IsFree(box), "it can be led now");
            const bool nowhere = !world.GoalOf(box);
            world.Lead(box, At({ 100, 0, 60 }, { 0, 16384, 0 }));
            const auto goal = world.GoalOf(box);
            Expect(nowhere && goal && Near(goal->m[3][0], 100, 0.01f) && Near(goal->m[3][2], 60, 0.01f) && Near(goal->m[0][1], 1, 0.001f), "where it is led to");
            world.Step(1.0f / 60, 1.0f / 60, 4);
            const Matrix there = world.PlaceOf(box);
            Expect(!world.GoalOf(box) && Near(there.m[3][0], 100, 0.01f) && Near(there.m[3][2], 60, 0.01f) && Near(there.m[0][1], 1, 0.001f) && Near(there.m[0][0], 0, 0.001f), "to a place and a turn");
            Pass(world, 1);
            Expect(Near(PlaceOf(world, box).z, 60, 0.01f), "where it stays");
            world.SetFree(box, true);
            Pass(world, 2);
            Expect(Near(PlaceOf(world, box).z, 20, 1.5f), "until it is free again");
            world.Remove(floor);
            Pass(world, 0.5f);
            Expect(PlaceOf(world, box).z < 0 && !world.Has(floor) && world.Count() == 1, "without the floor it falls on");
            Expect(Refused([&] { world.PlaceOf(floor); }) && Refused([&] { world.Lead(box, At({})); }), "mistakes are noticed");
        }
        {
            // Whom it meets
            SolidWorld world;
            world.SetGravity(down);
            SolidBody floor = Body(Block({ 500, 500, 10 }), At({ 0, 0, -10 }), Kind::Still), ball = Body(Ball(10), At({ 0, 0, 30 }), Kind::Free);
            floor.is = 2, floor.meets = 0;
            world.Add(floor);
            ball.is = 4, ball.meets = 2;
            const auto wants = *world.Add(ball);
            ball.meets = 1, ball.place = At({ 100, 0, 30 });
            const auto ignores = *world.Add(ball);
            ball.is = 8, ball.meets = 0, ball.place = At({ 200, 0, 30 });
            const auto neither = *world.Add(ball);
            SolidBody plate = Body(Block({ 20, 20, 5 }), At({ 200, 0, -100 }), Kind::Still);
            plate.is = 0, plate.meets = 8;
            world.Add(plate);
            plate.place = At({ 300, 0, 0 }), plate.ghost = true;
            world.Add(plate);
            ball.place = At({ 300, 0, 30 });
            const auto through = *world.Add(ball);
            Pass(world, 1.5f);
            Expect(Near(PlaceOf(world, wants).z, 10, 1.5f), "it is enough if one of two wants to meet the other");
            Expect(PlaceOf(world, ignores).z < -200, "otherwise they pass through each other");
            Expect(Near(PlaceOf(world, neither).z, -85, 1.5f), "also when it is the other one that wants to");
            Expect(PlaceOf(world, through).z < -100, "a ghost pushes nothing");
            Expect(world.IsSolid(wants), "it is solid");
            Expect(world.KindOf(ignores) == std::pair(4u, 1u), "its kind");
            world.SetKind(ignores, 4, 2), world.Put(ignores, At({ 100, 0, 30 }));
            world.SetSolid(neither, false), world.Put(neither, At({ 200, 0, -50 }));
            world.Wake(wants), world.SetSolid(wants, false);
            Pass(world, 1);
            Expect(Near(PlaceOf(world, ignores).z, 10, 1.5f), "it can become another kind");
            Expect(PlaceOf(world, neither).z < -200 && PlaceOf(world, wants).z < -100 && !world.IsSolid(wants), "and lose its firmness");
        }
        {
            // Every shape rests at its own height, and mass comes from the volume
            SolidWorld world;
            world.SetGravity(down);
            world.Add(Body(Block({ 5000, 500, 10 }), At({ 0, 0, -10 }), Kind::Still));
            SolidShape capsule, hull;
            capsule.capsules.push_back({ At({}), 10, 40 });
            for (const float x : { -20.0f, 20.0f })
                for (const float y : { -20.0f, 20.0f })
                    for (const float z : { -5.0f, 5.0f })
                        hull.hulls.resize(1), hull.hulls[0].push_back({ x, y, z });
            SolidShape two = Block({ 10, 10, 10 });
            two.balls.push_back({ { 0, 0, -30 }, 20 }); // stands on its ball, and tips over
            const auto up = *world.Add(Body(capsule, At({ 0, 0, 40 }), Kind::Led));
            const auto lying = *world.Add(Body(capsule, At({ 200, 0, 40 }, { 16384, 0, 0 }), Kind::Free));
            const auto flat = *world.Add(Body(hull, At({ 400, 0, 40 }), Kind::Free));
            const auto pair = *world.Add(Body(two, At({ 600, 0, 60 }, { 1000, 0, 0 }), Kind::Free));
            SolidBody low = Body(Block({ 10, 10, 30 }), At({ 800, 0, 40 }, { 0, 0, 5500 }), Kind::Free);
            const auto tips = *world.Add(low);
            low.place = At({ 1000, 0, 40 }, { 0, 0, 5500 }), low.mass_centre = { 0, 0, -29 };
            const auto stands = *world.Add(low);
            SolidBody heavy = Body(Block({ 50, 50, 50 }), At({ 1200, 0, 60 }), Kind::Free);
            heavy.density = 16, heavy.mass_scale = 2;
            const auto big = *world.Add(heavy);
            heavy.mass = 7, heavy.place = At({ 1400, 0, 60 });
            const auto told = *world.Add(heavy);
            const auto volume = [](float mass) { return std::pow(mass, 4.0f / 3.0f); };
            Expect(Near(world.MassOf(big), std::pow(16.0f * 2.05f * 2.05f * 2.05f, 0.75f) * 2, 0.02f) && Near(world.MassOf(told), 7, 0.001f), "what it weighs, with a skin of 25 mm");
            Expect(Near(volume(world.MassOf(flat)), 0.85f * 0.85f * 0.25f, 0.002f) && Near(volume(world.MassOf(lying)), 3.14159f * (0.225f * 0.225f * 0.8f + 4.0f / 3 * 0.225f * 0.225f * 0.225f), 0.003f), "hulls and capsules too");
            Pass(world, 6);
            Expect(Near(PlaceOf(world, up).z, 40, 0.01f) && Near(PlaceOf(world, lying).z, 10, 1.5f) && Near(PlaceOf(world, flat).z, 5, 1.5f), "capsules and hulls");
            const Matrix fallen = world.PlaceOf(pair);
            Expect(fallen.m[2][2] < 0.9f && PlaceOf(world, pair).z > 5, "several shapes in one body");
            Expect(std::fabs(world.PlaceOf(tips).m[2][2]) < 0.1f && world.PlaceOf(stands).m[2][2] > 0.99f, "a low centre of mass keeps it upright");
        }
        {
            // Triangles, from one side only
            SolidWorld world;
            world.SetGravity(down);
            SolidShape ground;
            ground.triangles.points = { { -200, -200, 0 }, { 200, -200, 0 }, { 200, 200, 0 }, { -200, 200, 0 } };
            ground.triangles.corners = { 0, 1, 2, 0, 2, 3 };
            world.Add(Body(ground, At({}), Kind::Still));
            ground.triangles.corners = { 0, 2, 1, 0, 3, 2 };
            world.Add(Body(ground, At({ 1000, 0, 0 }), Kind::Still));
            const auto rests = *world.Add(Body(Ball(10), At({ 50, 0, 40 }), Kind::Free)), falls = *world.Add(Body(Ball(10), At({ 1050, 0, 40 }), Kind::Free));
            Pass(world, 1);
            Expect(Near(PlaceOf(world, rests).z, 10, 1.5f) && PlaceOf(world, falls).z < -50, "the ground holds from above");
            Expect(Refused([&] { world.Add(Body(ground, At({}), Kind::Free)); }) && !world.Add(Body({}, At({}), Kind::Still)) && !world.Add(Body(Ball(0), At({}), Kind::Still)), "what cannot be made");
            ground.triangles.corners[1] = 9;
            Expect(Refused([&] { world.Add(Body(ground, At({}), Kind::Still)); }), "corners that are not there");
        }
        {
            // Led bodies push others; those of one family may not
            SolidWorld world;
            world.SetGravity({});
            SolidBody hand = Body(Block({ 10, 50, 50 }), At({ -100, 0, 0 }), Kind::Led), ball = Body(Ball(10), At({ 0, 0, 0 }), Kind::Free);
            hand.family = ball.family = 7, hand.member = 1, ball.member = 2;
            const auto pusher = *world.Add(hand);
            const auto passes = *world.Add(ball);
            ball.member = 3, ball.place = At({ 0, 35, 0 });
            const auto pushed = *world.Add(ball);
            world.Ignore(7, 2, 1);
            for (int i = 1; i <= 60; i++)
                world.Lead(pusher, At({ -100 + 2.0f * float(i), 0, 0 })), world.Step(1.0f / 60, 1.0f / 60, 4);
            Expect(Near(PlaceOf(world, pusher).x, 20, 0.01f) && PlaceOf(world, pushed).x > 25 && Near(PlaceOf(world, passes).x, 0, 0.01f), "one that is led pushes, unless the two ignore each other");
            world.Ignore(7, 1, 2, false), world.Ignore(8, 1, 2);
            world.Put(pusher, At({ -100, 0, 0 }));
            for (int i = 1; i <= 60; i++)
                world.Lead(pusher, At({ -100 + 2.0f * float(i), 0, 0 })), world.Step(1.0f / 60, 1.0f / 60, 4);
            Expect(PlaceOf(world, passes).x > 25, "for as long as they do");
            world.Ignore(7, 1, 2), world.Forget(8), world.Put(passes, At({})), world.SetVelocity(passes, {}, {});
            const auto again = [&] {
                world.Put(pusher, At({ -100, 0, 0 }));
                for (int i = 1; i <= 60; i++)
                    world.Lead(pusher, At({ -100 + 2.0f * float(i), 0, 0 })), world.Step(1.0f / 60, 1.0f / 60, 4);
            };
            again();
            const bool passed = Near(PlaceOf(world, passes).x, 0, 0.01f);
            world.Forget(7), again();
            Expect(passed && PlaceOf(world, passes).x > 25, "a family can be forgotten");
            world.SetVelocity(pushed, { 0, 0, 50 }, { 0, 3, 0 });
            Expect(Near(world.VelocityOf(pushed).z, 50, 0.01f) && Near(world.SpinOf(pushed).y, 3, 0.001f), "speed and spin");
            world.Wake(pushed, false);
            const float before = PlaceOf(world, pushed).z;
            world.Step(0.1f, 0.02f, 4);
            Expect(!world.IsAwake(pushed) && PlaceOf(world, pushed).z == before, "what sleeps does not move");
        }
        {
            // Where each shape is within its body
            SolidWorld world;
            world.SetGravity({});
            const auto full = [&](const Vector& where) { // a small ball that is put into something has to go
                const auto it = *world.Add(Body(Ball(2), At(where), Kind::Free));
                Pass(world, 0.2f);
                const Vector now = PlaceOf(world, it);
                world.Remove(it);
                return !(Near(now.x, where.x, 0.02f) && Near(now.y, where.y, 0.02f) && Near(now.z, where.z, 0.02f));
            };
            SolidShape s = Block({ 50, 10, 10 }, At({ 0, 100, 0 }, { 0, 16384, 0 }));
            world.Add(Body(s, At({}), Kind::Still));
            Expect(full({ 0, 145, 0 }) && !full({ 0, 155, 0 }) && !full({ 40, 100, 0 }), "a block that is turned in its body");
            s = {}, s.capsules.push_back({ At({ 200, 0, 0 }, { 16384, 0, 0 }), 10, 80 });
            world.Add(Body(s, At({}), Kind::Still));
            Expect(full({ 248, 0, 0 }) && !full({ 255, 0, 0 }) && !full({ 200, 0, 35 }), "a capsule, its ends included");
            s = {}, s.capsules.push_back({ At({ 400, 0, 0 }), 10, 0 }), s.balls.push_back({ { 500, 0, 0 }, 10 });
            world.Add(Body(s, At({}), Kind::Still));
            Expect(full({ 409, 0, 0 }) && !full({ 414, 0, 0 }) && full({ 509, 0, 0 }) && !full({ 514, 0, 0 }), "and one without a length, and a ball");
            const auto ball = *world.Add(Body(Ball(23.75f), At({ 900, 0, 0 }), Kind::Free));
            Expect(Near(world.MassOf(ball), std::pow(4.0f / 3 * 3.14159f * 0.125f, 0.75f), 0.001f), "what a ball weighs");
            world.Push(ball, { 0, 0, world.MassOf(ball) * 10 }, Vector{ 910, 0, 0 });
            Expect(Near(world.VelocityOf(ball).z, 10, 0.01f) && world.SpinOf(ball).y < -0.1f, "a push beside its middle turns it");
            SolidBody slow = Body(Ball(10), At({ 0, 900, 0 }), Kind::Free);
            slow.velocity = { 100, 0, 0 }, slow.linear_damping = 1, slow.angular_damping = 2;
            const auto slows = *world.Add(slow);
            world.SetVelocity(slows, { 100, 0, 0 }, { 0, 0, 3 });
            Pass(world, 1);
            Expect(Near(world.VelocityOf(slows).x, 100 * std::exp(-1.0f), 2) && Near(world.SpinOf(slows).z, 3 * std::exp(-2.0f), 0.1f), "what is slowed down");
            world.SetFree(slows, false);
            const float stopped = PlaceOf(world, slows).x;
            Pass(world, 0.2f);
            Expect(Near(PlaceOf(world, slows).x, stopped, 0.001f), "one that is held stops");
            world.Lead(slows, At({ 0, 950, 0 })), world.Step(1.0f / 60, 1.0f / 60, 4), Pass(world, 0.2f);
            Expect(Near(PlaceOf(world, slows).y, 950, 0.01f) && Near(world.VelocityOf(slows).y, 0, 0.01f), "one that was led stays there");
            world.Lead(slows, At({ 0, 990, 0 })), world.Put(slows, At({ 0, 800, 0 }));
            const bool put = !world.GoalOf(slows);
            world.Lead(slows, At({ 0, 990, 0 })), world.SetFree(slows, true);
            Expect(put && !world.GoalOf(slows), "a goal ends when it is put elsewhere or set free");
            SolidBody still = Body(Ball(10), At({ 0, 1500, 0 }), Kind::Still);
            const auto rock = *world.Add(still);
            Expect(Refused([&] { world.SetFree(rock, true); }) && Refused([&] { world.Lead(rock, At({})); }), "what never moves stays so");
        }
        {
            SolidWorld world;
            world.SetGravity(down);
            SolidBody floor = Body(Block({ 500, 500, 10 }), At({ 0, 0, -10 }), Kind::Still), ball = Body(Ball(10), At({ 0, 0, 110 }), Kind::Free);
            world.Add(floor);
            ball.bounce = 0.9f;
            const auto bounces = *world.Add(ball);
            ball.bounce = 0, ball.place = At({ 100, 0, 110 });
            const auto drops = *world.Add(ball);
            ball.awake = false, ball.place = At({ 200, 0, 110 });
            const auto sleeps = *world.Add(ball);
            float highest = 0, other = 0;
            for (int i = 0; i < 100; i++)
            {
                world.Step(1.0f / 60, 1.0f / 60, 4);
                if (i > 45)
                    highest = std::max(highest, PlaceOf(world, bounces).z), other = std::max(other, PlaceOf(world, drops).z);
            }
            Expect(highest > 60 && other < 15, "how high it bounces");
            Expect(PlaceOf(world, sleeps).z == 110, "one that begins asleep hangs in the air");
        }
        {
            // Fast things do not jump through walls
            SolidWorld world;
            world.SetGravity({});
            world.Add(Body(Block({ 1, 100, 100 }), At({}), Kind::Still));
            SolidBody bullet = Body(Ball(3), At({ -200, 0, 0 }), Kind::Free);
            bullet.velocity = { 9000, 0, 0 };
            const auto slips = *world.Add(bullet);
            bullet.fast = true, bullet.place = At({ -200, 50, 0 });
            const auto stops = *world.Add(bullet);
            Pass(world, 0.5f);
            Expect(PlaceOf(world, slips).x > 100 && PlaceOf(world, stops).x < 5, "a fast body looks along its way");
        }
    }
    catch (const std::exception& e)
    {
        if (std::string_view(e.what()).starts_with("built without"))
            return std::puts(e.what()), 77; // left out
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}
