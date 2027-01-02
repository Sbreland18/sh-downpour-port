#include "particles.h"

#include "components.h"
#include "scalar_math.h"
#include "sequences.h"

#include <algorithm>
#include <cmath>

// Trails: particles that are the points of a ribbon, which something that moves draws behind it. Engine.ParticleModuleTypeDataRibbon
// The newest point is the start. Every point knows the older one (`next`) and the newer one (`previous`).
namespace Native
{
    namespace
    {
        constexpr float kNearlyNothing = 1.0e-4f;
        enum From : uint8_t { kFromEffect, kFromParticle, kFromActor }; // ETrail2SourceMethod
        enum Axis : uint8_t { kToCamera, kUpOfEffect, kUpOfWorld };     // ETrailsRenderAxisOption

        Vector operator-(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        Vector operator*(const Vector& a, float b) { return { a.x * b, a.y * b, a.z * b }; }
        Vector operator*(const Vector& a, const Vector& b) { return { a.x * b.x, a.y * b.y, a.z * b.z }; }
        float Squared(const Vector& v) { return MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y)); }

        const Matrix& PlaceOfEffect(ScriptMachine& m, const Emitter& e) { return Field<Matrix>(m, *e.effect, u"LocalToWorld"); }
        Vector Row(const Matrix& a, int i) { return { a.m[i][0], a.m[i][1], a.m[i][2] }; }

        // The turn of a matrix, by way of angles as the original does it
        Quaternion TurnOf(const Matrix& a) { return ToQuaternion(Matrix::FromRotationAndOrigin(a.ToRotator(), {})); }

        Particle* Find(Emitter& e, int32_t number)
        {
            if (number < 0)
                return nullptr;
            for (Particle& p : e.particles)
                if (p.trail && p.trail->number == number)
                    return &p;
            throw ScriptError("a point of a trail whose neighbour is gone");
        }

        // The next older point that was not put between two others
        Particle* Older(Emitter& e, const Particle& p)
        {
            Particle* at = Find(e, p.trail->next);
            while (at && at->trail->between)
                at = Find(e, at->trail->next);
            return at;
        }
        Vector Slope(const Particle& to, const Particle& from) { return (to.place - from.place) * (1.0f / (to.trail->time - from.trail->time)); }

        // What draws the trail. 82892B60. The original also collects offsets that scripts may give with names like "TrailSourceOffset", which
        // nothing reads.
        void FindSource(ScriptMachine& m, EngineState& state, Emitter& e)
        {
            EmitterTrail& t = e.trail;
            if (!t.source)
                return;
            const ScriptName name = Field<ScriptName>(m, *t.source, u"SourceName");
            if (name == ScriptName{})
                return;
            const uint8_t from = Field<uint8_t>(m, *t.source, u"SourceMethod");
            if (from == kFromActor && !t.source_actor)
            {
                EffectParameter found;
                if (FindParameter(m, *e.effect, name, EffectParameter::Kind::None, found))
                    t.source_actor = found.object;
            }
            else if (from == kFromParticle)
            {
                const auto& all = ParticlesOf(state).emitters[e.effect];
                if (t.source_emitter && std::none_of(all.begin(), all.end(), [&](const auto& o) { return o.get() == t.source_emitter; }))
                    t.source_emitter = nullptr; // it is gone: the original would go on with what is left of it
                for (size_t i = 0; i < all.size() && !t.source_emitter; i++)
                    if (all[i] && all[i]->rules && Field<ScriptName>(m, *all[i]->rules, u"EmitterName") == name)
                        t.source_emitter = all[i].get();
            }
        }

        TrailPoint SourceNow(ScriptMachine& m, EngineState& state, Emitter& e) // 82893090
        {
            EmitterTrail& t = e.trail;
            TrailPoint r;
            FindSource(m, state, e);
            const uint8_t from = t.source ? Field<uint8_t>(m, *t.source, u"SourceMethod") : uint8_t(kFromEffect);
            const Matrix& place = PlaceOfEffect(m, e);
            if (from == kFromActor && t.source_actor)
            {
                const Matrix at = ActorToWorld(m, *t.source_actor);
                r.place = Row(at, 3), r.turn = TurnOf(at), r.up = Row(at, 2);
                r.way = Field<Vector>(m, *t.source_actor, u"Velocity");
            }
            else if (from == kFromParticle && t.source_emitter)
            {
                Emitter& other = *t.source_emitter;
                const int32_t count = int32_t(other.particles.size());
                if (t.chosen == -1)
                {
                    const uint8_t how = Field<uint8_t>(m, *t.source, u"SelectionMethod"); // EParticleSourceSelectionMethod
                    int32_t which = 0;
                    if (how == 0)
                        which = WholeNumber(float(m.random.Next()) * 0x1.0002p-15f * float(count));
                    else if (how == 1)
                        which = ++t.choices < count ? t.choices : 0;
                    t.chosen = which;
                }
                if (t.chosen >= 0 && t.chosen < count)
                {
                    const Particle& p = other.particles[size_t(t.chosen)];
                    r.place = p.place, r.way = p.place - p.old_place, t.source_age = p.age;
                }
                else
                    r.place = Row(PlaceOfEffect(m, other), 3), r.way = Field<Vector>(m, *e.effect, u"PartSysVelocity"), t.source_age = 0.0f;
                r.up = Row(PlaceOfEffect(m, other), 2);
            }
            else
            {
                r.place = Row(place, 3);
                if (t.source && Field<int32_t>(m, *t.source, u"SourceOffsetCount") > 0)
                {
                    const ScriptArray& all = Field<ScriptArray>(m, *t.source, u"SourceOffsetDefaults");
                    if (all.count > 0)
                    {
                        Vector v = *reinterpret_cast<const Vector*>(all.data);
                        if (e.detail && !Field<bool>(m, *m.Use(Field<ScriptObject*>(m, *e.detail, u"RequiredModule")), u"bUseLocalSpace"))
                        {
                            const auto one = [&](int k) { return MulAdd(place.m[0][k], v.x, MulAdd(place.m[1][k], v.y, place.m[2][k] * v.z)); };
                            v = { one(0), one(1), one(2) };
                        }
                        r.place = r.place + v;
                    }
                }
                r.turn = TurnOf(place), r.up = Row(place, 2);
                r.way = Field<Vector>(m, *e.effect, u"PartSysVelocity");
            }
            r.strength = Squared(r.way);
            return r;
        }

        // One point takes the place of the start. 828914A0
        void PutBefore(Particle& start, Particle& p)
        {
            ParticleTrail &old = *start.trail, &now = *p.trail;
            const bool alone = old.part == ParticleTrail::Start && old.next < 0;
            old.part = alone ? ParticleTrail::End : ParticleTrail::Middle;
            old.previous = now.number;
            now.part = ParticleTrail::Start, now.previous = -1, now.next = old.number;
        }

        // A point that is newer than one which goes away is the last one now.
        void BecomesEnd(Particle& p)
        {
            ParticleTrail& t = *p.trail;
            if (t.part == ParticleTrail::Dead)
                t.triangles = 0, t.pictured = 1;
            else if (t.part != ParticleTrail::Start)
                t.part = ParticleTrail::End;
            t.next = -1;
        }
        void Remove(Emitter& e, size_t i)
        {
            if (i + 1 != e.particles.size())
                std::swap(e.particles[i], e.particles.back());
            e.particles.pop_back();
        }
    }

    void PrepareTrail(ScriptMachine& m, EngineState& state, Emitter& e) // 82890770. What draws it, and its clock, stay as they were when it begins again.
    {
        ScriptObject& type = *Field<ScriptObject*>(m, *ObjectIn(m, *e.rules, u"LODLevels", 0), u"TypeDataModule");
        if (Field<bool>(m, type, u"bTangentRecalculationEveryFrame"))
            throw NotWritten("a trail that finds its slopes anew in every frame"); // 82890F30, which no effect uses
        Field<int32_t>(m, type, u"MaxTrailCount") = 1;
        EmitterTrail& t = e.trail;
        t.type = &type;
        t.now = t.before = {};
        t.now.turn = t.before.turn = { 0, 0, 0, 0 };
        t.spawned = t.length = t.source_age = t.source_age_before = 0.0f;
        t.chosen = -1;
        FindSource(m, state, e);
    }

    void PrepareOlderTrail(ScriptMachine& m, Emitter& e) // 8288D088
    {
        EmitterTrail& t = e.trail;
        t.type = Field<ScriptObject*>(m, *ObjectIn(m, *e.rules, u"LODLevels", 0), u"TypeDataModule");
        t.older = true, t.flat = Field<bool>(m, *t.type, u"bClearTangents");
        Field<int32_t>(m, *t.type, u"MaxTrailCount") = 1;
        if (int32_t& most = Field<int32_t>(m, *t.type, u"MaxParticleInTrailCount"); most == 0)
            most = 1;
        t.from = {}, t.travelled = 0;
    }

    void FindTrailRules(ScriptMachine& m, Emitter& e) // 828929F8: only of the finest level
    {
        const auto is = [&](ScriptObject& rule, const char16_t* name) { return m.Program().IsA(m.Use(&rule)->type->id, m.Program().Find(name)); };
        ScriptObject& finest = *ObjectIn(m, *e.rules, u"LODLevels", 0);
        for (int32_t i = 0; ScriptObject* rule = ObjectIn(m, finest, u"Modules", i); i++)
        {
            if (e.trail.older && (is(*rule, u"Engine.ParticleModuleTrailSpawn") || is(*rule, u"Engine.ParticleModuleTrailTaper")))
                throw NotWritten("a trail of the older kind that gets its points by distance, or thinner"); // which no effect uses
            if (!e.trail.older && is(*rule, u"Engine.ParticleModuleSpawnPerUnit"))
                throw NotWritten("a trail with points at even distances"); // 828911B8, which no effect uses
            if (!is(*rule, u"Engine.ParticleModuleTrailSource"))
                continue;
            e.trail.source = rule;
            if (e.trail.older && (Field<uint8_t>(m, *rule, u"SourceMethod") != kFromEffect || Field<int32_t>(m, *rule, u"SourceOffsetCount") > 0))
                throw NotWritten("a trail of the older kind that something else than its effect draws"); // which no effect uses either
            ForgetRule(m, finest, u"UpdateModules", rule);
            ForgetRule(m, finest, u"SpawnModules", rule);
        }
    }

    void FollowSource(ScriptMachine& m, EngineState& state, Emitter& e, bool first) // 82892E68
    {
        EmitterTrail& t = e.trail;
        const TrailPoint now = SourceNow(m, state, e);
        if (first)
            t.before = now, t.before.way = {}, t.spawned = t.time;
        const float each = 1.0f / (t.time - t.spawned); // without end at first, so the way is no number then
        t.now = now;
        t.now.way = (now.place - t.before.place) * each;
    }

    void KillTrail(ScriptMachine& m, EngineState& state, Emitter& e) // 8288FDD0, and 8288E158 of the older kind
    {
        ScriptObject* const info = Steps::WorldInfo(state);
        const float now = info ? Field<float>(m, *info, u"TimeSeconds") : 0.0f;
        for (size_t i = e.particles.size(); i-- > 0;)
        {
            const Particle& p = e.particles[i];
            if (!(p.age > 1.0f) && (e.trail.older || !(now != 0.0f && now - e.trail.last_turn > 1.0f / p.over_life))) // or nobody has looked for so long
                continue;
            const ParticleTrail gone = *p.trail;
            switch (gone.part)
            {
            case ParticleTrail::Start:
            case ParticleTrail::Dead:
                if (Particle* next = Find(e, gone.next))
                    next->trail->part = gone.part, next->trail->previous = -1;
                break;
            case ParticleTrail::End:
                if (Particle* newer = Find(e, gone.previous))
                    BecomesEnd(*newer);
                break;
            case ParticleTrail::Middle: // the older points belong to nothing any more
                if (Particle* newer = Find(e, gone.previous))
                {
                    if (newer->trail->part != ParticleTrail::Start)
                        newer->trail->part = ParticleTrail::End;
                    newer->trail->next = -1;
                }
                for (Particle* next = Find(e, gone.next); next; next = Find(e, next->trail->next))
                    next->trail->part = ParticleTrail::Loose;
                break;
            case ParticleTrail::Loose: break;
            }
            Remove(e, i);
        }
    }

    void KillOldest(Emitter& e, int32_t count) // 82890080
    {
        int32_t done = 0;
        for (size_t i = e.particles.size(); i-- > 0 && done < count;)
        {
            const ParticleTrail gone = *e.particles[i].trail;
            if (gone.part != ParticleTrail::End)
                continue;
            if (Particle* newer = Find(e, gone.previous))
                BecomesEnd(*newer);
            Remove(e, i);
            done++;
        }
    }

    TrailStep BeginTrailStep(ScriptMachine& m, Emitter& e) // in 82891530
    {
        EmitterTrail& t = e.trail;
        TrailStep step;
        for (const Particle& p : e.particles)
            if (p.trail->part == ParticleTrail::Start)
            {
                step.start = p.trail->number;
                break;
            }
        if (t.source_age_before > t.source_age) // the particle that draws it is another one now
        {
            if (Particle* start = Find(e, step.start))
                start->trail->part = ParticleTrail::Dead;
            step.start = -1;
            const float strength = t.before.strength;
            t.before = t.now, t.before.strength = strength;
            t.source_age_before = t.source_age;
        }
        step.up = {}; // kToCamera: whatever was there before, and whoever draws finds it out
        if (const uint8_t axis = Field<uint8_t>(m, *t.type, u"RenderAxis"); axis == kUpOfEffect)
            step.up = Row(PlaceOfEffect(m, e), 2);
        else if (axis == kUpOfWorld)
            step.up = { 0, 0, 1 };
        return step;
    }

    void TieToTrail(ScriptMachine& m, Emitter& e, TrailStep& step, float back, float into, float seconds) // in 82891530
    {
        EmitterTrail& t = e.trail;
        Particle& p = e.particles.back();
        ParticleTrail& own = p.trail.emplace();
        own.number = t.numbers++;
        own.time = into + t.time, own.back = back;
        own.slope = p.velocity * -1.0f * seconds;
        own.up = step.up;
        own.pictured = 1;
        const float tile = Field<float>(m, *t.type, u"TilingDistance");
        Particle* const start = Find(e, step.start);
        if (!start)
            own.part = ParticleTrail::Start, t.length = 0.0f;
        else
        {
            PutBefore(*start, p);
            if (tile > 0.0f)
            {
                const Vector d = p.place - start->place;
                t.length += std::sqrt(MulAdd(d.y, d.y, MulAdd(d.x, d.x, d.z * d.z)));
                own.tile = t.length / tile;
            }
        }
        step.start = own.number;

        Particle* const older = Older(e, p);
        const auto small = [](float v) { return std::fabs(v) < kNearlyNothing; };
        if (small(own.slope.x) && small(own.slope.y) && small(own.slope.z) && older)
            own.slope = Slope(p, *older);
        if (!older || !Field<bool>(m, *t.type, u"bEnablePreviousTangentRecalculation"))
            return;
        Particle* const oldest = Older(e, *older);
        older->trail->slope = Slope(p, oldest ? *oldest : *older);
    }

    // How far the effect has gone since the last point. In 8288D4C0
    void FollowEffect(ScriptMachine& m, Emitter& e)
    {
        EmitterTrail& t = e.trail;
        if (std::ranges::none_of(e.particles, [](const Particle& p) { return p.trail->part == ParticleTrail::Start; }))
            return;
        const Vector now = Row(PlaceOfEffect(m, e), 3), d = now - t.from;
        const float way = std::sqrt(MulAdd(d.x, d.x, MulAdd(d.z, d.z, d.y * d.y)));
        t.travelled += way;
        if (double(way) > 1.0e-4)
            t.from = now;
    }

    // The newest particle becomes the start of the trail. If older ones are left but none of them is a start, it goes away again. In 8288DAB8
    void TieToOlderTrail(ScriptMachine& m, Emitter& e, bool first)
    {
        EmitterTrail& t = e.trail;
        Particle& p = e.particles.back();
        ParticleTrail& own = p.trail.emplace();
        own.number = t.numbers++;
        t.travelled = 0, t.from = p.place;
        const Vector way = Row(PlaceOfEffect(m, e), 3) - e.old_place;
        own.slope = way;
        if (const float far_away = MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)); far_away > 0x1.5798eep-27f)
            own.slope = way * float(1.0 / std::sqrt(double(far_away)));
        if (first)
            own.part = ParticleTrail::Start;
        else
        {
            const auto start = std::ranges::find_if(e.particles, [&](const Particle& other) { return &other != &p && other.trail->part == ParticleTrail::Start; });
            if (start == e.particles.end())
            {
                e.particles.pop_back();
                return;
            }
            PutBefore(*start, p);
        }
        if (t.flat)
            own.slope = {};
    }

    void MoveTrail(ScriptMachine& m, EngineState& state, Emitter& e, const Vector& scale, float seconds) // 8288F968
    {
        const bool local = Field<bool>(m, *m.Use(Field<ScriptObject*>(m, *ObjectIn(m, *e.rules, u"LODLevels", 0), u"RequiredModule")), u"bUseLocalSpace");
        const Matrix& place = PlaceOfEffect(m, e);
        e.bounds = {};
        e.bounds.Add(local ? Vector{} : Row(place, 3));
        for (Particle& p : e.particles)
        {
            p.old_place = p.place;
            p.place = p.place + p.velocity * seconds;
            const Vector size = p.size * scale;
            e.bounds.Add(p.place + size), e.bounds.Add(p.place - size);
            p.turned = float(std::fmod(double(MulAdd(p.spin, seconds, p.turned)), 0x1.921fb6p+2));
        }
        if (local)
            e.bounds = e.bounds.In(place);
        if (e.trail.older)
            return;
        e.trail.time += seconds;
        ScriptObject* const info = Steps::WorldInfo(state);
        e.trail.last_turn = info ? Field<float>(m, *info, u"TimeSeconds") : 0.0f;
    }

    void EndTrail(ScriptMachine& m, Emitter& e) // 828901B0: what there is stays until it is too old, and what comes later is not tied to it
    {
        if (e.trail.type && !e.trail.older && Field<bool>(m, *e.trail.type, u"bDeadTrailsOnDeactivate"))
            for (Particle& p : e.particles)
                if (p.trail->part == ParticleTrail::Start)
                    p.trail->part = ParticleTrail::Dead;
    }
}
