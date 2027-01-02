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
            const bool pushed = !world.IsGhost(ignores);
            world.SetGhost(ignores, true), world.Wake(ignores);
            Pass(world, 1);
            Expect(pushed && world.IsGhost(ignores) && PlaceOf(world, ignores).z < -100, "or become a ghost");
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
            world.SetFree(slows, false);
            const bool rests = Near(world.VelocityOf(slows).y, 0, 0.01f);
            world.Put(slows, At({ 0, 800, 0 })), world.Lead(slows, At({ 0, 801, 0 }, { 0, 100, 0 })), world.Step(1.0f / 60, 1.0f / 60, 4);
            const Vector led = world.VelocityOf(slows), turned = world.SpinOf(slows);
            world.SetFree(slows, true);
            Expect(rests && Near(led.y, 60, 0.1f) && Near(turned.z, float(100.0 / 65536 * 6.283185 * 60), 0.02f) && Near(world.VelocityOf(slows).y, 60, 0.1f) && Near(world.SpinOf(slows).z, turned.z, 0.001f), "one that is let go goes on as fast as it was led");
            world.SetFree(slows, false), world.Lead(slows, At({ 0, 810, 0 })), world.Step(1.0f / 60, 1.0f / 60, 4), world.Step(1.0f / 60, 1.0f / 60, 4), world.SetFree(slows, true);
            Expect(Near(world.VelocityOf(slows).y, 0, 0.01f), "unless it stood still since");
            SolidBody carried = Body(Ball(10), At({ 0, 3000, 0 }), Kind::Led);
            carried.velocity = { 5, 6, 7 }, carried.spin = { 1, 2, 3 };
            const auto lands = *world.Add(carried);
            world.SetFree(lands, true);
            Expect(Near(world.VelocityOf(lands).z, 7, 0.01f) && Near(world.SpinOf(lands).y, 2, 0.01f), "which one may have from the start");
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
        {
            // A chain: the first is held by the world, and each further one by the one before
            const auto turned = [](const SolidWorld& world, SolidWorld::Id joint) { return world.BendOf(joint); };
            const auto across = [&](float swing, float twist) { // a bar that lies along X, held at its near end
                SolidJoint joint;
                joint.way_along = joint.way_side = joint.way_other = 0.0f;
                joint.first = { { -20, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
                joint.second = { { 0, 0, 100 }, { 1, 0, 0 }, { 0, 1, 0 } };
                joint.swing_side = joint.swing_other = swing, joint.twist = twist;
                return joint;
            };
            const SolidBody bar = Body(Block({ 20, 3, 3 }), At({ 20, 0, 100 }), Kind::Free);
            const auto held_end = [&](const SolidWorld& world, SolidWorld::Id id, float x) {
                const Matrix at = world.PlaceOf(id);
                return Vector{ at.m[3][0] + at.m[0][0] * x, at.m[3][1] + at.m[0][1] * x, at.m[3][2] + at.m[0][2] * x };
            };
            SolidWorld world;
            world.SetGravity({ 0, 0, -520 });
            const auto one = *world.Add(bar);
            const auto joint = world.Join(one, 0, across(4.0f, 4.0f));
            Pass(world, 0.5f);
            Vector end = held_end(world, one, -20);
            Expect(Near(end.x, 0, 0.5f) && Near(end.y, 0, 0.5f) && Near(end.z, 100, 0.5f), "one end stays where it is held");
            Expect(held_end(world, one, 20).z < 90, "... and the other falls");
            Expect(world.AreJoined(joint) && world.Joints() == 1, "... a joint is there");

            SolidWorld stiff;
            stiff.SetGravity({ 0, 0, -520 });
            const auto two = *stiff.Add(bar);
            const auto tight = stiff.Join(two, 0, across(0.0f, 0.0f));
            Pass(stiff, 1.0f);
            Expect(Near(held_end(stiff, two, 20).z, 100, 2.0f) && std::fabs(turned(stiff, tight).w) > 0.999f, "a joint that lets nothing turn");

            SolidWorld some;
            some.SetGravity({ 0, 0, -520 });
            auto damped = bar;
            damped.angular_damping = 5;
            const auto three = *some.Add(damped);
            some.Join(three, 0, across(0.5f, 0.0f));
            Pass(some, 4.0f);
            const Vector far_end = held_end(some, three, 20);
            Expect(Near(std::asin((100 - far_end.z) / 40), 0.5f, 0.06f), "how far it may swing");

            // Only around one of the axes: `side` is Y here, and what falls turns around it
            SolidWorld one_way;
            one_way.SetGravity({ 0, 0, -520 });
            SolidJoint way = across(0.0f, 0.0f);
            way.swing_other = 1.0f;
            const auto four = *one_way.Add(damped);
            const auto fourth = one_way.Join(four, 0, way);
            Pass(one_way, 2.0f);
            Expect(Near(held_end(one_way, four, 20).z, 100, 2.0f), "it does not swing around `side`");
            one_way.Part(fourth);
            way.swing_side = 1.0f, way.swing_other = 0.0f;
            one_way.Join(four, 0, way);
            one_way.Wake(four);
            Pass(one_way, 2.0f);
            Expect(held_end(one_way, four, 20).z < 80, "... now it does");

            // Twisting
            SolidWorld spins;
            spins.SetGravity({});
            const auto five = *spins.Add(bar);
            const auto fifth = spins.Join(five, 0, across(0.0f, 0.4f));
            spins.SetVelocity(five, {}, { 6, 0, 0 });
            float most = 0;
            for (int i = 0; i < 60; i++)
                Pass(spins, 1.0f / 60), most = std::max(most, 2 * std::fabs(turned(spins, fifth).x));
            Expect(most > 0.3f && most < 0.5f, "how far it may twist");

            // A way to go along an axis
            SolidWorld slides;
            slides.SetGravity({ 0, 0, -520 });
            SolidJoint rail = across(0.0f, 0.0f);
            rail.way_other = 10.0f;
            const auto six = *slides.Add(bar);
            slides.Join(six, 0, rail);
            Pass(slides, 1.0f);
            Expect(Near(PlaceOf(slides, six).z, 90, 1.0f) && Near(PlaceOf(slides, six).x, 20, 1.0f), "how far it may go");
            slides.Remove(six);
            rail.way_other.reset();
            const auto seven = *slides.Add(bar);
            slides.Join(seven, 0, rail);
            Pass(slides, 1.0f);
            Expect(PlaceOf(slides, seven).z < -50, "... without end");

            // Springs that turn it towards a goal
            SolidWorld springs;
            springs.SetGravity({});
            const auto eight = *springs.Add(damped);
            const auto eighth = springs.Join(eight, 0, across(4.0f, 4.0f));
            const Quaternion goal{ 0, 0.38268343f, 0, 0.92387953f };
            springs.SetGoal(eighth, goal);
            springs.SetDrive(eighth, { true, true, false, 0.0f, 0.0f, 0.0f });
            springs.Wake(eight);
            Pass(springs, 1.0f);
            Expect(turned(springs, eighth).w > 0.9999f, "a spring without strength does nothing");
            springs.SetDrive(eighth, { true, true, false, 5000.0f, 200.0f, 0.0f });
            springs.Wake(eight);
            Pass(springs, 2.0f);
            Expect(Near(turned(springs, eighth).y, goal.y, 0.02f) && Near(turned(springs, eighth).w, goal.w, 0.02f), "a spring turns it to where it should be");
            springs.SetDrive(eighth, { true, false, false, 5000.0f, 200.0f, 0.0f });
            springs.SetGoal(eighth, { 0, 0, 0, 1 });
            springs.Wake(eight);
            Pass(springs, 1.0f);
            Expect(Near(turned(springs, eighth).y, goal.y, 0.03f), "... only the ways that it is for");
            springs.SetDrive(eighth, { true, true, false, 5000.0f, 200.0f, 0.001f });
            springs.Wake(eight);
            Pass(springs, 0.2f);
            Expect(turned(springs, eighth).y > goal.y * 0.8f, "... and no stronger than it may be");

            // ... and take it there
            SolidWorld pulls;
            pulls.SetGravity({});
            SolidJoint loose = across(4.0f, 4.0f);
            loose.way_along.reset(), loose.way_side.reset(), loose.way_other.reset(), loose.twist.reset(), loose.swing_side.reset(), loose.swing_other.reset();
            loose.first.place = loose.second.place = {};
            auto rests = bar;
            rests.awake = false;
            const auto ninth_body = *pulls.Add(rests);
            const auto pull = pulls.Join(ninth_body, 0, loose);
            pulls.SetDrive(pull, { false, false, true, 0, 0, 0, 1000.0f, 100.0f });
            Expect(!pulls.IsAwake(ninth_body), "a spring alone wakes nobody");
            pulls.SetGoal(pull, { 0, 0, 0, 1 }, { 70, -30, 50 });
            Expect(pulls.IsAwake(ninth_body), "... a new goal does");
            Pass(pulls, 3.0f);
            const Vector there = PlaceOf(pulls, ninth_body);
            Expect(Near(there.x, 70, 1) && Near(there.y, -30, 1) && Near(there.z, 50, 1), "a spring takes it to its place");

            // Two bodies, of which the game leads one
            SolidWorld pair;
            pair.SetGravity({});
            const auto leads = *pair.Add(Body(Ball(3), At({ 0, 0, 100 }), Kind::Led)), follows = *pair.Add(bar);
            SolidJoint rope = across(4.0f, 4.0f);
            rope.second.place = {};
            const auto ninth = pair.Join(follows, leads, rope);
            for (int i = 1; i <= 60; i++)
                pair.Lead(leads, At({ 0, float(i), 100 })), Pass(pair, 1.0f / 60);
            end = held_end(pair, follows, -20);
            Expect(Near(end.y, 60, 2.0f) && Near(end.x, 0, 2.0f), "it is pulled along");
            Expect(Refused([&] { pair.Join(follows, follows, rope); }), "nothing holds itself");
            pair.Remove(leads);
            Expect(!pair.AreJoined(ninth) && !pair.Joints() && Refused([&] { pair.Part(ninth); }), "a joint ends with its body");
            Pass(pair, 0.1f);
        }
        {
            // Cloth: five by five corners, 20 units apart, that hang from the upper row
            const auto sheet = [](bool lies) {
                SolidCloth c;
                for (int row = 0; row < 5; row++)
                    for (int i = 0; i < 5; i++)
                        c.points.push_back(lies ? Vector{ 20.0f * float(i) - 40, 20.0f * float(row) - 40, 100 } : Vector{ 20.0f * float(i), 0, 200 - 20.0f * float(row) });
                for (uint32_t row = 0; row < 4; row++)
                    for (uint32_t i = 0; i < 4; i++)
                        for (const uint32_t k : { 0u, 1u, 5u, 1u, 6u, 5u })
                            c.corners.push_back(row * 5 + i + k);
                c.is = c.meets = 1, c.thickness = 1;
                return c;
            };
            const auto far = [](const Vector& a, const Vector& b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); };
            SolidWorld world;
            world.SetGravity(down);
            SolidCloth nothing = sheet(false);
            nothing.corners.resize(2);
            Expect(!world.AddCloth(nothing) && !world.Cloths(), "a cloth without a triangle is none");
            SolidCloth torn = sheet(false);
            torn.corners[0] = 25;
            Expect(Refused([&] { world.AddCloth(torn); }), "nor is one with corners that it lacks");

            const SolidCloth curtain = sheet(false);
            const auto hangs = *world.AddCloth(curtain);
            Expect(world.Cloths() == 1 && world.ClothSleeps(hangs), "one sleeps at first");
            Pass(world, 0.5f);
            Expect(Near(world.PointsOf(hangs)[24].z, 120, 0.01f), "and stays where it is");
            const auto hold = [&](const Vector& by) {
                for (size_t i = 0; i < 5; i++)
                    world.HoldCorner(hangs, i, { curtain.points[i].x + by.x, curtain.points[i].y + by.y, curtain.points[i].z + by.z });
            };
            hold({});
            Expect(!world.ClothSleeps(hangs), "holding a corner wakes it");
            Pass(world, 2.0f);
            auto at = world.PointsOf(hangs);
            bool kept = true, long_enough = true;
            for (size_t i = 0; i < 5; i++)
                kept = kept && far(at[i], curtain.points[i]) < 0.01f;
            for (size_t i = 5; i < 25; i++)
                long_enough = long_enough && Near(far(at[i], at[i - 5]), 20, 1.0f);
            Expect(kept && long_enough && Near(at[22].z, 120, 2), "it hangs from what is held, and is as long as before");
            for (int i = 1; i <= 60; i++)
                hold({ 0, float(i), 0 }), Pass(world, 1.0f / 60);
            at = world.PointsOf(hangs);
            Expect(Near(at[2].y, 60, 0.05f) && at[22].y > 20, "and goes along with that");

            // By itself
            Pass(world, 2.0f);
            world.SpeedUp(hangs, { 0, 520, 0 }), Pass(world, 4.0f);
            at = world.PointsOf(hangs);
            Expect(at[22].y - at[2].y > 30 && at[22].z < at[2].z, "a wind takes it along");
            world.SpeedUp(hangs, {});
            world.StopCloth(hangs, true), hold({});
            const auto before = world.PointsOf(hangs);
            Pass(world, 0.5f);
            at = world.PointsOf(hangs);
            Expect(far(at[22], before[22]) < 0.001f && world.ClothSleeps(hangs), "one that is stopped stays, whatever holds it");
            world.WakeCloth(hangs);
            Expect(world.ClothSleeps(hangs), "and nobody wakes it");
            world.StopCloth(hangs, false), world.PutCloth(hangs, curtain.points);
            Expect(far(world.PointsOf(hangs)[22], curtain.points[22]) < 0.001f && far(world.SpeedsOf(hangs)[22], {}) == 0 && !world.ClothSleeps(hangs), "put somewhere it is there at once, and at rest");
            world.PushCorner(hangs, 22, { 0, 50, 0 }, true);
            Expect(Near(world.SpeedsOf(hangs)[22].y, 50, 0.01f) && world.SpeedsOf(hangs)[21].y == 0, "a push makes one corner faster");
            world.PushCorner(hangs, 22, { 0, 1, 0 }, false);
            Expect(world.SpeedsOf(hangs)[22].y > 51, "or as much as its weight lets it");
            world.SetSpeeds(hangs, std::vector<Vector>(25, Vector{ 1, 2, 3 }));
            Expect(Near(world.SpeedsOf(hangs)[22].z, 3, 0.001f) && world.SpeedsOf(hangs)[2].z != 3, "what is held has the speed of what holds it");
            world.SleepCloth(hangs);
            Expect(world.ClothSleeps(hangs) && world.SpeedsOf(hangs)[22].z == 0, "sent to sleep it rests");
            Expect(Refused([&] { world.HoldCorner(hangs, 25, {}); }) && Refused([&] { world.PushCorner(hangs, 25, {}, true); }) && Refused([&] { world.PutCloth(hangs, {}); }) && Refused([&] { world.SetSpeeds(hangs, {}); }) &&
                       Refused([&] { world.PointsOf(hangs + 1); }),
                   "corners and cloths that are not there");

            // On something, which it does not push
            SolidWorld table;
            table.SetGravity(down);
            const auto block = *table.Add(Body(Block({ 30, 30, 20 }), At({ 0, 0, 50 }), Kind::Still));
            const auto lies = *table.AddCloth(sheet(true));
            auto deaf = sheet(true);
            deaf.is = 2, deaf.meets = 0;
            const auto falls = *table.AddCloth(deaf);
            table.WakeCloth(lies), table.WakeCloth(falls);
            Pass(table, 1.0f);
            const float top = table.PointsOf(lies)[12].z;
            Expect(table.Has(block) && top > 60 && top < 90 && table.PointsOf(lies)[0].z < top - 5, "a cloth lies on a block, and its edges hang down");
            Expect(table.PointsOf(falls)[12].z < 0, "one that meets nothing falls through");
            table.RemoveCloth(lies);
            Expect(table.Cloths() == 1 && Refused([&] { table.PointsOf(lies); }), "a cloth that is gone");

            // Something that comes near wakes it, and goes on as if there were nothing
            SolidWorld door;
            door.SetGravity({});
            const auto sleeps = *door.AddCloth(sheet(false));
            const auto ball = *door.Add(Body(Ball(10), At({ 40, -60, 160 }), Kind::Free));
            door.SetVelocity(ball, { 0, 200, 0 }, {});
            Pass(door, 0.5f);
            Expect(!door.ClothSleeps(sleeps) && door.PointsOf(sleeps)[12].y > 1, "something that flies into a cloth takes it along");
            Expect(Near(door.VelocityOf(ball).y, 200, 2), "and is not held up");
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
