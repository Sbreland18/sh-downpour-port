// A level's built walls (walls.h): a block whose six sides are written here, without game data.

#include "walls.h"

#include "mind_world.h"
#include "solid_bodies.h"

#include <bit>
#include <cmath>

namespace
{
    using namespace MindTest;

    struct Test : MindWorld
    {
        static constexpr float kHalf = 100;
        ScriptObject &stone = Make(u"Engine.Object"), &matter = Make(u"Engine.PhysicalMaterial");

        // A block around the middle. Its first side is in two pieces.
        BrushTree Block()
        {
            BrushTree r;
            const Vector sides[]{ { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
            const auto side = [&](const Vector& n, float low, float high) { // from `low` to `high` along its second axis
                const Vector a{ n.y, n.z, n.x }, b{ n.y * a.z - n.z * a.y, n.z * a.x - n.x * a.z, n.x * a.y - n.y * a.x };
                BrushTree::Node& node = r.nodes.emplace_back(BrushTree::Node{ n, kHalf });
                node.is_wall = true, node.surface = int32_t(r.surfaces.size()), node.first = uint32_t(r.corners.size()), node.count = 4;
                for (const auto& [u, v] : { std::pair{ -kHalf, low }, { kHalf, low }, { kHalf, high }, { -kHalf, high } })
                    r.corners.push_back({ n.x * kHalf + a.x * u + b.x * v, n.y * kHalf + a.y * u + b.y * v, n.z * kHalf + a.z * u + b.z * v });
                r.surfaces.push_back({ &stone, false, n });
            };
            for (size_t i = 0; i < 6; i++)
                side(sides[i], i ? -kHalf : 0, kHalf), r.nodes[i].back = i < 5 ? int32_t(i) + 1 : -1, r.hulls.push_back(uint32_t(i));
            side(sides[0], -kHalf, 0), r.nodes[0].next = 6;
            r.nodes[5].hull = 0, r.hulls.push_back(0xFFFFFFFF);
            for (const float x : { -kHalf, -kHalf, -kHalf, kHalf, kHalf, kHalf })
                r.hulls.push_back(std::bit_cast<uint32_t>(x));
            return r;
        }
        static bool Near(float a, float b, float by = 0.01f) { return std::fabs(a - b) < by; }

        void Lines()
        {
            BrushTree block = Block();
            const auto hit = LineThroughWalls(block, { 300, 20, 30 }, { -300, 20, 30 }, {}, kTraceMaterial);
            Expect(hit && Near(hit->location.x, 100.5f) && hit->normal == Vector{ 1, 0, 0 } && hit->material == &stone && Near(hit->time, 199.5f / 600, 0.0001f), "a line meets a wall a little before it");
            const auto other = LineThroughWalls(block, { 300, 20, -30 }, { -300, 20, -30 }, {}, kTraceMaterial), third = LineThroughWalls(block, { 300, -20, 30 }, { -300, -20, 30 }, {}, kTraceMaterial);
            Expect(hit && other && third && (hit->item == 6 || other->item == 6 || third->item == 6) && (hit->item == 0 || other->item == 0 || third->item == 0), "and the piece of it that is there");
            Expect(!LineThroughWalls(block, { 300, 120, 0 }, { -300, 120, 0 }, {}, 0) && !LineThroughWalls(block, { 300, 0, 0 }, { 200, 0, 0 }, {}, 0), "past it, and not as far");
            const auto inside = LineThroughWalls(block, { 0, 0, 0 }, { 0, 0, 300 }, {}, 0);
            Expect(inside && inside->time == 0 && inside->location == Vector{}, "one that starts in it");
            for (BrushTree::Node& node : block.nodes)
                node.lets_shots_through = true;
            Expect(LineThroughWalls(block, { 300, 0, 0 }, { -300, 0, 0 }, {}, 0) && !LineThroughWalls(block, { 300, 0, 0 }, { -300, 0, 0 }, {}, 0x1000), "what a shot goes through");

            const auto box = LineThroughWalls(block, { 300, 0, 0 }, { -300, 0, 0 }, { 20, 30, 40 }, 0), exact = LineThroughWalls(block, { 300, 0, 0 }, { -300, 0, 0 }, { 20, 30, 40 }, kTraceExactTime);
            Expect(box && exact && Near(exact->location.x, 119.9f) && box->time < exact->time && box->normal == Vector{ 1, 0, 0 }, "a box stops further out");
            Expect(!LineThroughWalls(block, { 300, 131, 0 }, { -300, 131, 0 }, { 20, 30, 40 }, 0) && LineThroughWalls(block, { 300, 129, 0 }, { -300, 129, 0 }, { 20, 30, 40 }, 0), "or goes past it");
            Expect(LineThroughWalls(block, { 0, 0, 0 }, { 0, 0, 300 }, { 20, 30, 40 }, 0)->time == 0, "one that starts in it");
            block.hulls.resize(4);
            Expect(Refused([&] { LineThroughWalls(block, { 300, 0, 0 }, { -300, 0, 0 }, { 20, 30, 40 }, 0); }, "without an end"), "a part without an end");
            block.nodes[0].back = 70;
            Expect(Refused([&] { LineThroughWalls(block, { 300, 0, 0 }, { -300, 0, 0 }, {}, 0); }, "do not belong together"), "planes that lack something");
            BrushTree nothing;
            Expect(!LineThroughWalls(nothing, {}, { 1, 0, 0 }, {}, 0) && !BoxInWalls(nothing, {}, {}), "no walls");
            nothing.outside_is_free = false;
            Expect(LineThroughWalls(nothing, {}, { 1, 0, 0 }, {}, 0)->time == 1 && BoxInWalls(nothing, {}, {}), "or nothing else");
        }

        void Places()
        {
            const BrushTree block = Block();
            Expect(BoxInWalls(block, { 50, 0, 0 }, {}) && !BoxInWalls(block, { 101, 0, 0 }, {}), "a place");
            const auto box = BoxInWalls(block, { 110, 0, 0 }, { 20, 20, 20 });
            Expect(box && box->time == 0 && box->normal == Vector{ 1, 0, 0 } && Near(box->location.x, 120.2f) && box->item == 0, "a box, and where it would be free");
            Expect(!BoxInWalls(block, { 121, 0, 0 }, { 20, 20, 20 }) && BoxInWalls(block, {}, { 20, 20, 20 })->location == Vector{}, "one beside it, and one within");
            // A roof: two planes that meet in an edge
            BrushTree roof;
            const float s = std::sqrt(0.5f);
            roof.nodes = { { { s, 0, s }, 0, -1, 1, true }, { { -s, 0, s }, 0, -1, 2, true }, { { 0, 0, -1 }, 100, -1, -1, true } };
            roof.nodes[2].hull = 0, roof.hulls = { 0, 1, 2, 0xFFFFFFFF };
            for (const float x : { -100.0f, -500.0f, -100.0f, 100.0f, 500.0f, 0.0f })
                roof.hulls.push_back(std::bit_cast<uint32_t>(x));
            Expect(!BoxInWalls(roof, { 0, 0, 11 }, { 50, 10, 10 }) && BoxInWalls(roof, { 0, 0, 9 }, { 50, 10, 10 }), "nothing touches a roof before its edge does");
            const auto falls = LineThroughWalls(roof, { 0, 0, 200 }, { 0, 0, -50 }, { 50, 10, 10 }, kTraceExactTime);
            Expect(falls && falls->normal == Vector{ 0, 0, 1 } && falls->location.z > 9.9f && falls->location.z < 10.2f, "a box that falls on it lies on its edge");
        }

        void Levels()
        {
            ScriptObject &model = Make(u"Engine.Object"), &thing = Make(u"Engine.Actor");
            RegisterSolidBodies(machine, state);
            Level& level = state.levels.at(0);
            level.has_walls = true, level.model = &model;
            const auto line = [&](uint32_t flags, float y = 0) { return WorldLine(machine, state, &thing, { 300, y, 0 }, { -300, y, 0 }, {}, flags); };
            Expect(Refused([&] { line(kTraceLevel); }, "not read") && Refused([&] { MakeWalls(machine, state, level); }, "not read") == state.bodies, "walls without their file");
            state.walls[&model] = Block();
            const LineHit hit = line(kTraceLevel);
            Expect(hit.actor == info && hit.level == 0 && Near(hit.location.x, 100.5f), "what one meets is the world itself");
            Expect(!line(kTraceMovers).actor && !line(kTraceLevel, 150).actor, "if one asks for it");
            const auto all = WorldHits(machine, state, &thing, { 300, 0, 0 }, { -300, 0, 0 }, {}, kTraceLevel | kTraceMovers);
            Expect(all.size() == 1 && all[0].actor == info, "all there is");
            Expect(WorldPlaces(machine, state, {}, { 5, 5, 5 }, kTraceLevel).size() == 1 && WorldPlaces(machine, state, {}, {}, kTraceLevel | kTraceStopAtAnyHit).size() == 1 && WorldPlaces(machine, state, {}, { 5, 5, 5 }, kTraceMovers).empty(), "a place");

            state.bodies = true, In(*engine, u"DefaultPhysMaterial") = &matter;
            EndWalls(state, level);
            MakeWalls(machine, state, level), MakeWalls(machine, state, level);
            Expect(state.solid && state.solid->walls.size() == 1, "one solid body");
            SolidBody ball;
            ball.shape.balls.push_back({ {}, 10 }), ball.place = Matrix::FromRotationAndOrigin({}, { 0, 0, 150 }), ball.kind = SolidBody::Kind::Free, ball.mass = 1, ball.meets = 0x80000000;
            SolidWorld& world = state.solid->world;
            world.SetGravity({ 0, 0, -1000 });
            const SolidWorld::Id id = *world.Add(ball);
            for (int i = 0; i < 120; i++)
                world.Step(1.0f / 60, 1.0f / 60, 1);
            Expect(Near(world.PlaceOf(id).m[3][2], 110, 3), "on which a ball comes to rest");
            EndWalls(state, level), EndWalls(state, level);
            Expect(state.solid->walls.empty(), "and which goes with its level");
            for (BrushTree::Surface& surface : state.walls[&model].surfaces)
                surface.not_solid = true;
            MakeWalls(machine, state, level);
            Expect(state.solid->walls.empty(), "walls that are not solid");
        }
    };
}

int main()
{
    Test t;
    try
    {
        t.Lines(), t.Places(), t.Levels();
    }
    catch (const std::exception& e)
    {
        t.Expect(false, e.what());
    }
    std::printf("%d failures\n", t.failures);
    return t.failures != 0;
}
