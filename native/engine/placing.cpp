// Whether an actor has room somewhere: a free place close by, and pushing away others who are in the way.

#include "components.h"
#include "scalar_math.h"
#include "world_checks.h"

#include <cmath>

namespace Native
{
    namespace
    {
        constexpr uint32_t kFixed = kTraceMovers | kTraceLevel | kTraceLevelGeometry | kTraceTerrain;

        bool IsZero(const Vector& v) { return v.x == 0.0f && v.y == 0.0f && v.z == 0.0f; }

        // 825FAF40: whether something of the level is there. The components are asked as for no actor, so that only its fixed parts count.
        bool Taken(ScriptMachine& m, EngineState& state, const Vector& place, const Vector& extent, bool complex)
        {
            return WorldPlace(m, state, place, extent, kFixed | kTraceBlocking | kTraceStopAtAnyHit | (complex ? uint32_t(kTraceComplex) : 0)).actor != nullptr;
        }

        // 825F8148: up or down from a place that is taken. `hopeless`: it would not even do for something flat.
        bool MoveUpOrDown(ScriptMachine& m, EngineState& state, Vector& place, const Vector& extent, bool& hopeless)
        {
            const Vector flat{ extent.x, extent.y, 1.0f };
            hopeless = Taken(m, state, place, flat, false);
            if (hopeless)
                return false;
            const LineHit below = WorldLine(m, state, nullptr, place, { place.x, place.y, place.z - extent.z * 2.0f }, flat, kFixed);
            const Vector away = below.normal;
            const auto aside = [&] {
                place = { extent.x * away.x + place.x, away.y * extent.x + place.y, extent.x * 0.0f + place.z };
                return !Taken(m, state, place, extent, false);
            };
            if (!below.actor)
                place.z -= extent.z;
            else if (!(below.time > 0.5f))
            {
                const float part = (0.5f - below.time) * 2.0f;
                place = { place.x + part * 0.0f, place.y + part * 0.0f, (place.z + extent.z * part) + 1.0f };
                return !Taken(m, state, place, extent, false) || aside();
            }
            else
            {
                const float part = MulSub(below.time, 2.0f, 1.0f);
                place = { place.x - part * 0.0f, place.y - part * 0.0f, (place.z - extent.z * part) + 1.0f };
            }
            if (Taken(m, state, place, extent, false))
                return aside();
            if (const LineHit above = WorldLine(m, state, nullptr, place, { place.x, place.y, place.z + extent.z }, extent, kFixed); above.actor)
                place = above.location;
            return true;
        }
    }

    bool FindSpot(ScriptMachine& m, EngineState& state, const Vector& extent, Vector& place, bool complex)
    {
        if (!Taken(m, state, place, extent, complex))
            return true;
        if (IsZero(extent))
            return false;
        const Vector wanted = place;
        bool hopeless = false;
        if (MoveUpOrDown(m, state, place, extent, hopeless))
            return true;
        if (!hopeless)
            return false;

        // Which of its quarters are free
        place = wanted;
        const Vector quarter{ extent.x * 0.5f, extent.y * 0.5f, 1.0f };
        int free = 0;
        for (const float x : { -1.0f, 1.0f })
            for (const float y : { -1.0f, 1.0f })
            {
                if (free >= 2)
                    continue;
                const float by_x = x * extent.x * 0x1.19999ap-1f, by_y = y * extent.y * 0x1.19999ap-1f; // 0.55
                if (Taken(m, state, { wanted.x + by_x, wanted.y + by_y, wanted.z }, quarter, complex))
                    continue;
                place.x += by_x * 0x1.19999ap+0f;
                place.y += by_y * 0x1.19999ap+0f;
                free++;
            }
        if (free == 0)
            return false;
        if (free == 1)
            place = { place.x * 2.0f - wanted.x, place.y * 2.0f - wanted.y, place.z * 2.0f - wanted.z };
        if (WorldLine(m, state, nullptr, wanted, place, {}, kFixed).actor)
            return false;
        if (Taken(m, state, place, extent, complex) && !MoveUpOrDown(m, state, place, extent, hopeless))
            return false;
        const Vector back{ (wanted.x - place.x) * 0x1.99999ap-3f + wanted.x, (wanted.y - place.y) * 0x1.99999ap-3f + wanted.y, (wanted.z - place.z) * 0x1.99999ap-3f + wanted.z };
        if (const LineHit hit = WorldLine(m, state, nullptr, place, back, extent, kFixed); hit.actor)
            place = hit.location;
        return true;
    }

    namespace
    {
        // The part of 825FA338 that moves another out of the way. `move`: how far the actor came. Whether they still share a place.
        bool PushAway(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& other, Vector move)
        {
            bool& blocks = Field<bool>(m, actor, u"bBlockActors");
            const bool blocked = blocks;
            blocks = false;
            SlideActor(m, state, other, move);
            LineHit hit;
            bool still = ActorsOverlap(m, state, other, actor, hit, nullptr, nullptr, {});
            if (still && m.Program().IsA(m.Use(&other)->type->id, m.Program().Find(u"Engine.Pawn")))
            {
                // 824AB6D0: from the pawn to the actor's middle
                LineHit side;
                const ScriptArray components = Field<ScriptArray>(m, actor, u"Components");
                for (int32_t i = 0; i < components.count; i++)
                    if (ScriptObject* c = reinterpret_cast<ScriptObject**>(components.data)[i];
                        c && m.Program().IsA(m.Use(c)->type->id, m.Program().Find(u"Engine.PrimitiveComponent")) && Field<bool>(m, *c, u"CollideActors"))
                        if (ScriptObject* owner = Field<ScriptObject*>(m, *c, u"Owner");
                            (!owner || Field<bool>(m, *owner, u"bCollideActors")) && ComponentLine(m, state, *c, Field<Vector>(m, other, u"Location"), Field<Vector>(m, actor, u"Location"), {}, 0x209F, side))
                            break;
                if (side.time < 1.0f)
                {
                    ScriptObject* cylinder = Field<ScriptObject*>(m, other, u"CylinderComponent");
                    if (!cylinder)
                        throw ScriptError("a pawn without a cylinder that is pushed");
                    const float radius = Field<float>(m, *cylinder, u"CollisionRadius");
                    const Vector push{ side.normal.x * radius, side.normal.y * radius, (side.normal.z + 0x1.99999ap-4f) * radius };
                    SlideActor(m, state, other, push);
                    move = { push.x + move.x, push.y + move.y, push.z + move.z };
                    still = ActorsOverlap(m, state, other, actor, hit, nullptr, nullptr, {});
                }
            }
            blocks = blocked;
            if (!still)
                MoveActor(m, state, other, { move.x * -1.0f, move.y * -1.0f, move.z * -1.0f }, Field<Rotator>(m, other, u"Rotation"), 0, hit); // back towards the actor
            if (m.Program().IsA(m.Use(&other)->type->id, m.Program().Find(u"Engine.Pawn"))) // function 572: 826870F0
                Field<bool>(m, other, u"bForceFloorCheck") = true;
            return still;
        }
    }

    bool Encroaches(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& at, const Rotator& turned, bool touch)
    {
        if (!Field<bool>(m, actor, u"bCollideActors"))
            return false;
        Vector& location = Field<Vector>(m, actor, u"Location");
        Rotator& rotation = Field<Rotator>(m, actor, u"Rotation");
        const Vector from = location;
        const Rotator before = rotation;
        const bool pushes = Pushes(m, actor);
        Matrix to_own, to_world;
        if (pushes)
        {
            to_own = WorldToActor(m, actor);
            if (!(location == at && rotation == turned))
            {
                location = at;
                rotation = turned;
                FollowActor(m, state, actor, state.ticking);
            }
            to_world = ActorToWorld(m, actor);
        }
        float radius = 0, height = 0;
        BoundingCylinder(m, actor, radius, height);
        const char16_t* blocks = radius == 0.0f && height == 0.0f ? u"BlockZeroExtent" : u"BlockNonZeroExtent";
        const std::vector<LineHit> hits = WorldOverlaps(m, state, actor, at, 0x201F);
        const auto counts = [&](const LineHit& hit) {
            return !Field<bool>(m, *hit.actor, u"bWorldGeometry") && !StandsOn(m, hit.actor, &actor) && (!hit.component || Field<bool>(m, *hit.component, blocks));
        };
        for (const LineHit& hit : hits)
        {
            ScriptObject& other = *hit.actor;
            if (!counts(hit) || !Stops(m, state, actor, other, hit.component))
                continue;
            bool still = true;
            if (Pushes(m, actor) && !Pushes(m, other) && Field<bool>(m, other, u"bPushedByEncroachers"))
            {
                Vector move{ at.x - from.x, at.y - from.y, at.z - from.z };
                if (!(turned == before)) // it goes round with the actor, and a little more
                {
                    const Vector p = Field<Vector>(m, other, u"Location");
                    const auto through = [](const Matrix& t, const Vector& v) {
                        const auto along = [&](size_t i) { return MulAdd(t.m[0][i], v.x, MulAdd(t.m[2][i], v.z, t.m[1][i] * v.y)) + t.m[3][i]; };
                        return Vector{ along(0), along(1), along(2) };
                    };
                    const Vector own = through(to_own, p);
                    const auto along = [&](size_t i) { return MulAdd(to_world.m[0][i], own.x, MulAdd(to_world.m[2][i], own.z, to_world.m[1][i] * own.y)) + to_world.m[3][i]; };
                    move = { (along(0) - p.x) * 1.5f + move.x, (along(1) - p.y) * 1.5f + move.y, (along(2) - p.z) * 1.5f + move.z };
                }
                still = PushAway(m, state, actor, other, move);
            }
            if (still && m.Ask(actor, u"EncroachingOn", &other)) // 826059C0
            {
                rotation = before;
                location = from;
                FollowActor(m, state, actor, state.ticking);
                return true;
            }
            m.Event(actor, u"RanInto", &other);
        }
        if (touch)
            EndTouches(m, state, actor);
        ScriptObject* world = state.levels.empty() || state.levels[0].actors.empty() ? nullptr : state.levels[0].actors[0];
        for (const LineHit& hit : hits)
        {
            ScriptObject& other = *hit.actor;
            if (&other == world || !counts(hit))
                continue;
            if (Stops(m, state, actor, other, hit.component))
            {
                m.Event(other, u"EncroachedBy", &actor);
                continue;
            }
            if (!touch)
                continue;
            const Vector place = IsZero(hit.location) ? at : hit.location;
            Vector normal = hit.normal;
            if (IsZero(normal))
                normal = { at.x - location.x, at.y - location.y, at.z - location.z };
            if (IsZero(normal))
            {
                const Vector p = Field<Vector>(m, other, u"Location");
                normal = { at.x - p.x, at.y - p.y, at.z - p.z };
            }
            normal.Normalize(0x1.5798eep-27f);
            if (BeginTouch(m, state, actor, other, hit.component, place, normal))
                BeginTouch(m, state, other, actor, hit.own ? hit.own : Field<ScriptObject*>(m, actor, u"CollisionComponent"), place, normal);
        }
        return false;
    }
}
