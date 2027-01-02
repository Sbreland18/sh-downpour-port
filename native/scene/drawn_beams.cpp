#include "drawn_beams.h"

#include "components.h"
#include "curves.h"
#include "particle_numbers.h"
#include "poses.h"
#include "scalar_math.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_map>
#include <utility>

namespace Native::Scene
{
    namespace
    {
        constexpr float kTiny = 1e-8f;
        constexpr double kSmall = 1.0e-4;

        Vector operator-(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        Vector operator*(const Vector& v, float by) { return { v.x * by, v.y * by, v.z * by }; }

        // x * x + y * y + z * z. The original rounds it in many orders: each name tells which part is added last, before, and first
        enum class Order : uint8_t { Yxz, Xzy, Zxy, Zyx };
        float Sum(Order order, const Vector& a, const Vector& b)
        {
            switch (order)
            {
            case Order::Yxz: return MulAdd(a.y, b.y, MulAdd(a.x, b.x, a.z * b.z));
            case Order::Xzy: return MulAdd(a.x, b.x, MulAdd(a.z, b.z, a.y * b.y));
            case Order::Zyx: return MulAdd(a.z, b.z, MulAdd(a.y, b.y, a.x * b.x));
            default: return MulAdd(a.z, b.z, MulAdd(a.x, b.x, a.y * b.y));
            }
        }
        bool Shorten(Vector& v, Order order = Order::Zxy) // to a length of 1. False: it has none, and stays as it is
        {
            const float square = Sum(order, v, v);
            if (!(square > kTiny))
                return false;
            v = v * float(1 / std::sqrt(double(square)));
            return true;
        }
        Vector Across(const Vector& a, const Vector& b) // a x b
        {
            return { MulSub(a.y, b.z, a.z * b.y), MulSub(a.z, b.x, a.x * b.z), MulSub(a.x, b.y, a.y * b.x) };
        }

        template <typename T> T& At(std::vector<T>& list, size_t i)
        {
            if (i >= list.size())
                throw ScriptError("a beam is longer than what is known of it");
            return list[i];
        }

        void PutPair(Strips& strips, ParticleCorner& corner, const Vector& place, const Vector& side, float u)
        {
            corner.place = place + side, corner.on_picture = { u, 0, u, 0 };
            strips.corners.push_back(corner);
            corner.place = place - side, corner.on_picture = { u, 1, u, 1 };
            strips.corners.push_back(corner);
        }

        // In which order the original adds up each of these sums: for beams with one section between two places that tremble, with more, and for bent ones
        struct Rounding
        {
            Order start, start_side;
            Order glide;                        // of the first of the two that are moved on at each place
            std::array<Order, 3> here, ahead;   // the places that tremble, along X, Y and Z
            Order glide_ahead, way, inner, inner_side;
            std::array<Order, 3> end;
            Order end_way, end_inner, end_side;
        };
        constexpr std::array<Order, 3> kYxz{ Order::Yxz, Order::Yxz, Order::Yxz }, kXzy{ Order::Xzy, Order::Xzy, Order::Xzy };
        constexpr Rounding kPlain{ Order::Zxy, Order::Zxy, Order::Yxz, kYxz, { Order::Yxz, Order::Xzy, Order::Xzy }, Order::Zxy, Order::Xzy, Order::Yxz, Order::Yxz, kYxz, Order::Xzy, Order::Yxz, Order::Yxz };
        constexpr Rounding kSections{ Order::Zxy, Order::Zxy, Order::Yxz, { Order::Yxz, Order::Xzy, Order::Xzy }, { Order::Xzy, Order::Yxz, Order::Yxz }, Order::Zxy, Order::Xzy, Order::Xzy, Order::Xzy, kYxz, Order::Xzy, Order::Yxz, Order::Zxy };
        constexpr Rounding kBent{ Order::Xzy, Order::Xzy, Order::Xzy, kXzy, kXzy, Order::Yxz, Order::Xzy, Order::Xzy, Order::Xzy, kXzy, Order::Yxz, Order::Yxz, Order::Yxz };

        struct Drawer
        {
            const BeamLook& look;
            const Onlooker& eye;
            Strips& strips;
            Vector side; // kept from one beam to the next
            int32_t sheet = 0, sheets = 1;

            bool FindSide(const Vector& way, const Vector& from, Order order = Order::Zxy)
            {
                Vector found = Across(way, from - eye.place);
                const bool is = Shorten(found, order);
                side = is ? found : eye.beside;
                return is;
            }
            Vector TurnedSide(const Vector& way) const
            {
                return sheet ? Turned(TurnAbout(way, std::numbers::pi_v<float> / float(sheets) * float(sheet)), side) : side;
            }
            void Start(const Vector& way, const Vector& from, size_t number, Order order = Order::Zxy)
            {
                if (look.up_step == 0 || (look.up_step == 1 && number == 0))
                    FindSide(way, from, order);
            }
        };

        ParticleCorner CornerOf(const Particle& p, float width)
        {
            ParticleCorner corner;
            corner.size = { width, width, width }, corner.turned = p.turned, corner.color = p.colour;
            return corner;
        }

        // How often a picture is repeated from end to end
        float Tiles(const BeamLook& look, const ParticleBeam& beam, float usual)
        {
            if (!(double(look.tile_distance) > kSmall))
                return usual;
            const Vector way = beam.target - beam.source;
            return float(std::sqrt(Sum(Order::Yxz, way, way))) / look.tile_distance;
        }

        // 828CE680: from its end to its start
        void Straight(Drawer& to, Particle& p, size_t number)
        {
            ParticleBeam& beam = *p.beam;
            const BeamLook& look = to.look;
            const float width = p.size.x * look.width;
            ParticleCorner corner = CornerOf(p, width);
            Vector way = beam.source - p.place;
            Shorten(way);
            to.Start(way, beam.source, number);
            float tiles = Tiles(look, beam, 1);
            if (double(beam.part) > kSmall)
                tiles = beam.part * tiles;
            for (to.sheet = 0; to.sheet < to.sheets; to.sheet++)
            {
                const Vector side = to.TurnedSide(way) * width;
                corner.old_place = beam.source;
                PutPair(to.strips, corner, beam.source, side * (look.tapers ? At(beam.taper, 0) : 1.0f), 0);
                corner.old_place = p.old_place;
                PutPair(to.strips, corner, p.place, side * (look.tapers ? At(beam.taper, 1) : 1.0f), tiles);
                to.strips.End();
            }
        }
        void Bent(Drawer& to, Particle& p)
        {
            ParticleBeam& beam = *p.beam;
            const BeamLook& look = to.look;
            if (look.up_step != 0)
                throw NotWritten("the side of a bent beam that is not found anew"); // the original takes what its memory happens to hold
            const float width = p.size.x * look.width, parts = float(look.points);
            ParticleCorner corner = CornerOf(p, width);
            const float step = double(look.tile_distance) > kSmall ? Tiles(look, beam, 1) / parts : 1 / parts;
            for (to.sheet = 0; to.sheet < to.sheets; to.sheet++)
            {
                Vector last = beam.source, way = last - At(beam.points, 0);
                Shorten(way, Order::Yxz);
                const auto put = [&](const Vector& place, size_t i, float u) {
                    to.FindSide(way, last, Order::Yxz);
                    corner.old_place = place;
                    PutPair(to.strips, corner, place, to.TurnedSide(way) * width * (look.tapers ? At(beam.taper, i) : 1.0f), u);
                    last = place;
                };
                float u = 0;
                put(beam.source, 0, u);
                for (int32_t i = 0; i < beam.steps; i++)
                    put(At(beam.points, size_t(i)), size_t(i) + 1, u += step);
                to.strips.End();
            }
        }

        // 828CF480, 828D2A88
        class Trembling
        {
        public:
            Trembling(Drawer& to, Particle& p) : m_to(to), m_look(to.look), m_beam(*p.beam), m_width(p.size.x * to.look.width), m_corner(CornerOf(p, m_width)),
                m_bent(to.look.points > 0), m_order(m_bent ? kBent : to.look.sections > 1 ? kSections : kPlain) {}

            void Draw(size_t number)
            {
                const Matrix inverse = m_look.place.Inverse();
                Vector leaves = m_look.source_known ? m_beam.source_way : Vector{ inverse.m[0][0], inverse.m[0][1], inverse.m[0][2] };
                if (!m_bent)
                    Shorten(leaves);
                m_leaves = leaves * (m_look.source_known && !m_bent ? m_beam.source_strength : m_look.strength);
                m_strength = m_look.strength;
                if (m_bent)
                    CountPoints();
                const size_t steps = size_t(std::max(m_beam.steps, 0)), sections = size_t(m_look.sections), last_place = size_t(m_look.frequency);
                for (m_to.sheet = 0; m_to.sheet < m_to.sheets; m_to.sheet++)
                {
                    m_from = m_beam.source, m_u = 0;
                    Vector base = m_beam.source, next = m_bent ? Mixed(Point(m_whole), m_part, Point(m_whole + 1), 1 - m_part) : base + m_beam.way * m_beam.step;
                    Glide(0, Order::Zxy);
                    Vector way = m_from - (next + Carried(0, m_order.end));
                    Shorten(way, m_order.start);
                    m_to.Start(way, m_from, number, m_order.start_side);
                    Put(m_from, way, 0, true);

                    for (size_t i = 0; i < steps; i++)
                    {
                        const bool last = i + 1 == steps;
                        if (m_bent)
                            base = last ? Mixed(Point(m_whole * i), 1 - m_part, m_beam.target, m_part) : Mixed(Point(m_whole * i), 1 - m_part, Point(m_whole * i + 1), m_part);
                        else
                            base = next;
                        Glide(i, m_order.glide);
                        const Vector to = base + Carried(i, m_order.here);
                        next = !m_bent ? base + m_beam.way * m_beam.step
                               : last  ? Mixed(Point(m_whole * (i + 1)), m_part, m_beam.target, 1 - m_part)
                                       : Mixed(Point(m_whole * (i + 1)), m_part, Point(m_whole * (i + 1) + 1), 1 - m_part);
                        Vector arrives;
                        if (m_beam.arrived && last && !m_bent)
                        {
                            if (m_look.end_trembles)
                                Glide(last_place, Order::Zxy);
                            arrives = m_beam.target_way, m_strength = m_beam.target_strength;
                        }
                        else
                        {
                            Vector after;
                            if (m_beam.arrived && last)
                            {
                                after = m_beam.target;
                                if (m_look.end_trembles)
                                    Glide(last_place, Order::Zxy), after = after + Carried(last_place, kXzy);
                            }
                            else
                                Glide(i + 1, m_order.glide_ahead), after = next + Carried(i + 1, m_order.ahead);
                            arrives = (after - m_from) * ((1 - m_look.tension) * 0.5f);
                        }
                        Shorten(arrives, m_order.way);
                        Curve(to, arrives * m_strength, i * sections, m_order.inner, m_order.inner_side);
                    }

                    if (m_beam.arrived)
                    {
                        Vector to = m_beam.target;
                        if (m_look.end_trembles)
                            Glide(last_place, Order::Zxy), to = to + Carried(last_place, m_order.end);
                        Vector arrives = m_beam.target_way;
                        if (!m_look.target_known)
                            arrives = ((m_bent ? m_beam.target : next) - m_from) * ((1 - m_look.tension) * 0.5f);
                        if (!m_bent || !m_look.target_known)
                            Shorten(arrives, m_order.end_way);
                        const Vector leaves_still = m_leaves; // the next sheet leaves as this one did before its end
                        Curve(to, arrives * m_strength, steps * sections, m_order.end_inner, m_order.end_side);
                        m_leaves = leaves_still;
                    }
                    m_to.strips.End();
                }
            }

        private:
            Drawer& m_to;
            const BeamLook& m_look;
            ParticleBeam& m_beam;
            float m_width, m_strength = 0, m_u = 0, m_part = 0;
            ParticleCorner m_corner;
            bool m_bent;
            const Rounding& m_order;
            size_t m_whole = 0;
            Vector m_from, m_leaves;

            // A beam with fewer places that tremble than it has points takes some of these, and parts of the next. The original looks behind the last one too, at
            // what it keeps there.
            void CountPoints()
            {
                const float each = float(m_beam.bends) / float(m_beam.steps);
                m_whole = size_t(std::max(int32_t(each), 0)), m_part = each - std::trunc(each);
            }
            Vector Point(size_t i)
            {
                const std::vector<Vector>& points = m_beam.points;
                if (i < points.size())
                    return points[i];
                const Vector& first = At(m_beam.noise, 0); // as it is now
                if (i == points.size())
                    return { m_beam.noise_time, m_beam.noise_step, first.x };
                if (i == points.size() + 1 && m_beam.noise.size() > 1)
                    return { first.y, first.z, m_beam.noise[1].x };
                throw ScriptError("a beam is longer than what is known of it");
            }
            static Vector Mixed(const Vector& a, float of_a, const Vector& b, float of_b) { return { a.x * of_a + b.x * of_b, a.y * of_a + b.y * of_b, a.z * of_a + b.z * of_b }; }

            // Towards where it goes next
            void Glide(size_t i, Order order)
            {
                if (!m_look.glides || !(m_look.lock_time >= 0))
                    return;
                Vector& now = At(m_beam.noise, i);
                const Vector to = At(m_beam.next_noise, i);
                Vector way = to - now;
                Shorten(way, order);
                const float time = m_beam.noise_time;
                const Vector next{ now.x + way.x * m_look.speed.x * time, now.y + way.y * m_look.speed.y * time, now.z + way.z * m_look.speed.z * time };
                const float near_by = m_look.lock_radius;
                now = std::fabs(next.x - to.x) < near_by && std::fabs(next.y - to.y) < near_by && std::fabs(next.z - to.z) < near_by ? to : next;
            }
            Vector Carried(size_t i, const std::array<Order, 3>& order) // how far it trembles
            {
                const Vector by = At(m_beam.noise, i) * (m_look.scales ? m_beam.noise_scale : 1.0f);
                const auto& m = m_look.place.m;
                const auto part = [&](size_t k) { return Sum(order[k], by, { m[0][k], m[1][k], m[2][k] }) * m_look.range; };
                return { part(0), part(1), part(2) };
            }
            void Put(const Vector& place, const Vector& way, size_t i, bool first = false)
            {
                const float taper = m_look.tapers ? At(m_beam.taper, i) : 1.0f;
                const Vector side = m_to.TurnedSide(way);
                m_corner.old_place = place;
                const Vector out = &m_order != &kSections ? side * m_width * taper : first ? side * (taper * m_width) : side * taper * m_width;
                PutPair(m_to.strips, m_corner, place, out, m_u);
                m_u += 1 / float(m_look.frequency * m_look.sections);
            }
            void Curve(const Vector& to, const Vector& arrives, size_t first, Order inner, Order side)
            {
                Vector last = m_from;
                for (int32_t k = 0; k < m_look.sections; k++)
                {
                    const float t = float(k + 1) * (1 / float(m_look.sections));
                    const Vector place = Native::Between<Vector>({ 0, m_from, {}, m_leaves, 1 }, { 1, to, arrives, {}, 1 }, 1, true, t);
                    Vector way = last - place;
                    Shorten(way, inner);
                    if (m_look.up_step == 0)
                        m_to.FindSide(way, last, side);
                    Put(place, way, first + size_t(k));
                    last = place;
                }
                m_from = to, m_leaves = arrives;
            }
        };
    }

    Strips CornersOfBeams(std::vector<Particle>& particles, const BeamLook& look, const Onlooker& eye)
    {
        Strips strips;
        Drawer to{ look, eye, strips, {}, 0, std::max(look.sheets, 1) };
        for (size_t i = 0; i < particles.size(); i++)
        {
            Particle& p = particles[i];
            if (!p.beam || p.beam->triangles == 0)
                continue;
            if (look.trembles)
            {
                if (p.beam->noise.empty() || (look.points > 0 && p.beam->steps == 0))
                    continue;
                Trembling(to, p).Draw(i);
            }
            else if (look.points <= 1)
                Straight(to, p, i);
            else
                Bent(to, p);
        }
        return strips;
    }

    bool CountTrail(std::vector<Particle>& particles, const TrailLook& look)
    {
        std::unordered_map<int32_t, Particle*> numbers;
        for (Particle& p : particles)
            if (p.trail)
                numbers[p.trail->number] = &p;
        int32_t trails = 0, triangles = 0;
        for (Particle& end : particles)
        {
            if (!end.trail)
                continue;
            if (end.trail->part == ParticleTrail::Start && end.trail->next < 0)
                end.trail->pictured = 0, end.trail->triangles = 0;
            if (end.trail->part != ParticleTrail::End || end.trail->previous < 0)
                continue;
            int32_t count = 0;
            Particle* p = &end;
            while (p->trail->previous >= 0)
            {
                const auto it = numbers.find(p->trail->previous);
                if (it == numbers.end())
                    throw ScriptError("a trail has a hole");
                Particle& newer = *it->second;
                const Vector way = p->place - newer.place;
                const float far_away = std::sqrt(Sum(Order::Zyx, way, way));
                Vector a = p->trail->slope, b = newer.trail->slope;
                Shorten(a, Order::Xzy), Shorten(b, Order::Xzy);
                const float bend = (Sum(Order::Xzy, a, b) - 1) * -0.5f;
                int32_t between = WholeNumber(far_away / look.step) + WholeNumber(look.bend * bend);
                between = between > 0 ? between : 1;
                p->trail->pictured = uint8_t(between);
                count += between * 2;
                p = &newer;
            }
            p->trail->pictured = 1, p->trail->triangles = count;
            triangles += count + 2, trails++;
        }
        return trails > 0 && triangles + (trails - 2) * 2 > 0;
    }

    Strips CornersOfTrail(const std::vector<Particle>& particles, const TrailLook& look, const Onlooker& eye)
    {
        std::unordered_map<int32_t, const Particle*> numbers;
        int32_t pairs = 0;
        for (const Particle& p : particles)
            if (p.trail)
            {
                numbers[p.trail->number] = &p;
                if ((p.trail->part == ParticleTrail::Start || p.trail->part == ParticleTrail::Dead) && p.trail->next >= 0)
                    pairs += p.trail->triangles / 2 + 1;
            }
        const float step = 1 / float(pairs);
        Strips strips;
        for (const Particle& start : particles)
        {
            if (!start.trail || (start.trail->part != ParticleTrail::Start && start.trail->part != ParticleTrail::Dead) || start.trail->next < 0)
                continue;
            float u = 0;
            Vector side_before;
            const Particle* before = nullptr;
            for (const Particle* p = &start; p;)
            {
                const ParticleTrail& trail = *p->trail;
                Vector side = trail.up;
                if (look.faces)
                {
                    Vector away = p->place - eye.place, slope = trail.slope;
                    Shorten(away, before ? Order::Yxz : Order::Zxy), Shorten(slope, before ? Order::Yxz : Order::Zxy);
                    side = Across(slope, away);
                    if (std::fabs(side.x) < 1e-4f && std::fabs(side.y) < 1e-4f && std::fabs(side.z) < 1e-4f)
                        side = eye.beside;
                }
                ParticleCorner corner;
                corner.turned = p->turned;
                const float width = p->size.x * look.width;
                const auto put = [&](const Vector& place, const Vector& out, float wide, float tile) {
                    corner.size = { wide, wide, wide };
                    const float u_next = look.tiles ? tile : u;
                    corner.place = place + out, corner.on_picture = { u, 0, u_next, 0 };
                    if (before && trail.pictured > 1)
                        corner.old_place = corner.place;
                    strips.corners.push_back(corner);
                    corner.place = place - out, corner.on_picture = { u, 1, u_next, 1 };
                    if (before && trail.pictured > 1)
                        corner.old_place = corner.place;
                    strips.corners.push_back(corner);
                    u += step;
                };
                if (trail.pictured > 1 && before)
                {
                    const ParticleTrail& older = *before->trail;
                    const float part = 1 / float(trail.pictured), width_before = before->size.x * look.width;
                    const auto mixed = [](float from, float to, float t) { return (to - from) * t + from; };
                    for (int32_t i = trail.pictured - 1; i >= 0; i--)
                    {
                        const float t = float(i) * part;
                        const Vector place = Native::Between<Vector>({ 0, p->place, {}, trail.slope, 1 }, { 1, before->place, older.slope, {}, 1 }, 1, true, t);
                        const float wide = MulAdd(width_before - width, t, width);
                        for (size_t k = 0; k < 4; k++)
                        {
                            corner.color[k] = mixed(p->colour[k], before->colour[k], t);
                            if (look.has_parameters)
                                corner.parameters[k] = mixed(p->parameters[k], before->parameters[k], t);
                        }
                        const Vector out{ mixed(side.x, side_before.x, t), mixed(side.y, side_before.y, t), mixed(side.z, side_before.z, t) };
                        put(place, out * wide, wide, MulAdd(older.tile - trail.tile, t, trail.tile));
                    }
                }
                else
                {
                    corner.old_place = p->old_place, corner.color = p->colour;
                    if (look.has_parameters)
                        corner.parameters = p->parameters;
                    put(p->place, side * width, width, trail.tile);
                }
                before = p, side_before = side;
                if (trail.next < 0)
                    break;
                const auto it = numbers.find(trail.next);
                if (it == numbers.end())
                    throw ScriptError("a trail has a hole");
                p = it->second;
            }
            strips.End();
        }
        return strips;
    }

    Strips CornersOfOlderTrail(const std::vector<Particle>& particles, const OlderTrailLook& look, const Onlooker& eye)
    {
        std::unordered_map<int32_t, const Particle*> numbers;
        for (const Particle& p : particles)
            if (p.trail)
                numbers[p.trail->number] = &p;
        const float step = 1.0f / float(int32_t(particles.size()) * look.steps + 1), strength = float(look.strength);
        Strips strips;
        for (const Particle& start : particles)
        {
            if (!start.trail || start.trail->part != ParticleTrail::Start)
                continue;
            const size_t before = strips.corners.size();
            float u = 0;
            ParticleCorner corner;
            const auto pair = [&](const Vector& place, Vector way, float width) { // `way`: from here to the place before
                Shorten(way, Order::Yxz);
                Vector side = Across(way, place - eye.place);
                if (!Shorten(side, Order::Yxz))
                    side = eye.beside;
                corner.old_place = place, corner.size = { width, width, width };
                PutPair(strips, corner, place, side * width, u);
            };
            const Particle* p = &start;
            float width = p->size.x * look.width;
            corner.turned = p->turned, corner.color = p->colour;
            if (!look.begins_at_start)
            {
                Vector ahead = look.ahead;
                Shorten(ahead, Order::Zxy);
                const Vector there = Native::Between<Vector>({ 0, look.from, {}, ahead * strength, 1 }, { 1, p->place, p->trail->slope * strength, {}, 1 }, 1, true, 1);
                pair(look.from, look.from - there, width);
                u += step;
                pair(there, look.from - there, width);
                u += step;
            }
            while (p->trail->next >= 0)
            {
                const auto it = numbers.find(p->trail->next);
                if (it == numbers.end())
                    throw ScriptError("a trail has a hole");
                const Particle& older = *it->second;
                Vector last = p->place;
                width = older.size.x * look.width, corner.turned = older.turned;
                for (int32_t i = 1; i <= look.steps; i++)
                {
                    const float t = float(i) * (1.0f / float(look.steps));
                    const Vector there = Native::Between<Vector>({ 0, p->place, {}, p->trail->slope * strength, 1 }, { 1, older.place, older.trail->slope * strength, {}, 1 }, 1, true, t);
                    for (size_t k = 0; k < 4; k++)
                        corner.color[k] = (older.colour[k] - p->colour[k]) * t + p->colour[k];
                    pair(there, last - there, width);
                    u += step, last = there;
                }
                p = &older;
            }
            if (strips.corners.size() < before + 4) // one place alone
                strips.corners.resize(before);
            else
                strips.End();
        }
        return strips;
    }

    std::vector<uint16_t> TrianglesOf(const Strips& strips)
    {
        if (strips.corners.size() > 65536)
            throw NotWritten("beams with more corners than can be counted");
        std::vector<uint16_t> order;
        size_t first = 0;
        for (const size_t end : strips.ends)
        {
            for (size_t i = first; i + 2 < end; i++)
            {
                const bool odd = (i - first) % 2;
                order.push_back(uint16_t(i)), order.push_back(uint16_t(i + (odd ? 2 : 1))), order.push_back(uint16_t(i + (odd ? 1 : 2)));
            }
            first = end;
        }
        return order;
    }

    bool IsBeamOrTrail(const Emitter& emitter) { return emitter.beams.type || emitter.trail.type; }

    DrawnParticles ReadDrawnBeams(ScriptMachine& m, EngineState& state, Emitter& emitter, const Onlooker& eye)
    {
        DrawnParticles drawn;
        if (emitter.particles.empty() || !emitter.detail || !Field<bool>(m, *emitter.detail, u"bEnabled"))
            return drawn;
        ScriptObject& effect = *emitter.effect;
        const float width = SizeOfEffect(m, effect).x;
        Strips strips;
        drawn.world = Matrix::FromRotationAndOrigin({}, {});
        drawn.strips = true;
        drawn.stand.shape = Field<uint8_t>(m, *m.Use(Field<ScriptObject*>(m, *emitter.detail, u"RequiredModule")), u"ScreenAlignment");
        if (ScriptObject* const older = emitter.trail.older ? emitter.trail.type : nullptr)
        {
            if (Field<int32_t>(m, *older, u"Sheets") > 1)
                throw NotWritten("a trail of the older kind with more than one sheet"); // which no effect has
            const Matrix& place = Field<Matrix>(m, effect, u"LocalToWorld");
            if (Field<bool>(m, *m.Use(Field<ScriptObject*>(m, *ObjectIn(m, *emitter.rules, u"LODLevels", 0), u"RequiredModule")), u"bUseLocalSpace"))
                drawn.world = place;
            OlderTrailLook look;
            look.width = width, look.steps = std::max(Field<int32_t>(m, *older, u"TessellationFactor"), 1), look.strength = WholeNumber(Field<float>(m, *older, u"TessellationStrength"));
            look.begins_at_start = Field<bool>(m, *older, u"bClipSourceSegement");
            look.from = emitter.trail.from, look.ahead = { place.m[0][0], place.m[0][1], place.m[0][2] };
            strips = CornersOfOlderTrail(emitter.particles, look, eye);
        }
        else if (ScriptObject* const form = emitter.trail.type)
        {
            if (!Field<bool>(m, *form, u"bRenderGeometry"))
                return drawn;
            TrailLook look;
            look.width = width, look.step = Field<float>(m, *form, u"DistanceTessellationStepSize"), look.bend = Field<float>(m, *form, u"TangentTessellationScalar");
            look.tiles = Field<float>(m, *form, u"TilingDistance") > 0, look.faces = Field<uint8_t>(m, *form, u"RenderAxis") == 0;
            look.has_parameters = emitter.has_parameters;
            if (!CountTrail(emitter.particles, look))
                return drawn;
            strips = CornersOfTrail(emitter.particles, look, eye);
        }
        else
        {
            const EmitterBeams& rules = emitter.beams;
            if (!Field<bool>(m, *rules.type, u"RenderGeometry"))
                return drawn;
            if (Field<bool>(m, effect, u"bDeferredBeamUpdate"))
                throw NotWritten("beams whose ends are changed when they are drawn");
            BeamLook look;
            look.width = width, look.place = Field<Matrix>(m, effect, u"LocalToWorld");
            if (Field<bool>(m, *m.Use(Field<ScriptObject*>(m, *emitter.detail, u"RequiredModule")), u"bUseLocalSpace"))
                drawn.world = look.place;
            look.sheets = Field<int32_t>(m, *rules.type, u"Sheets"), look.up_step = Field<int32_t>(m, *rules.type, u"UpVectorStepSize");
            look.points = Field<int32_t>(m, *rules.type, u"InterpolationPoints"), look.tile_distance = Field<float>(m, *rules.type, u"TextureTileDistance");
            look.tapers = Field<uint8_t>(m, *rules.type, u"TaperMethod") != 0;
            look.source_known = rules.source, look.target_known = rules.target;
            if (ScriptObject* const noise = rules.noise; noise && Field<bool>(m, *noise, u"bLowFreq_Enabled"))
            {
                const auto number = [&](const char16_t* name, ScriptObject* of) { return NumberAt(m, state, Inside(m, *noise, name), emitter.time, of); };
                look.trembles = true;
                look.glides = Field<bool>(m, *noise, u"bSmooth"), look.end_trembles = Field<bool>(m, *noise, u"bTargetNoise"), look.scales = Field<bool>(m, *noise, u"bApplyNoiseScale");
                look.frequency = std::max(Field<int32_t>(m, *noise, u"Frequency"), 1), look.sections = std::max(Field<int32_t>(m, *noise, u"NoiseTessellation"), 1);
                look.strength = number(u"NoiseTangentStrength", nullptr), look.range = number(u"NoiseRangeScale", &effect);
                look.speed = VectorAt(m, state, Inside(m, *noise, u"NoiseSpeed"), emitter.time, nullptr);
                look.lock_time = Field<float>(m, *noise, u"NoiseLockTime"), look.lock_radius = Field<float>(m, *noise, u"NoiseLockRadius"), look.tension = Field<float>(m, *noise, u"NoiseTension");
            }
            strips = CornersOfBeams(emitter.particles, look, eye);
        }
        drawn.order = TrianglesOf(strips);
        drawn.corners = std::move(strips.corners);
        return drawn;
    }
}
