#include "particles.h"

#include "poses.h"
#include "scalar_math.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    namespace
    {
        Vector operator-(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        Vector operator*(const Vector& a, float b) { return { a.x * b, a.y * b, a.z * b }; }
        Vector operator*(const Vector& a, const Vector& b) { return { a.x * b.x, a.y * b.y, a.z * b.z }; }
        float Larger(float a, float b) { return a - b >= 0.0f ? a : b; }
        float Smaller(float a, float b) { return a - b >= 0.0f ? b : a; }

        constexpr uint8_t kAlongVelocity = 2;      // PSA_Velocity
        constexpr double kTurn = 0x1.921fb6p+2;    // 2 pi as the original has it
        constexpr float kDegrees = 0x1.68p-8f;     // 360 / 65,536

        ScriptObject& Needed(ScriptObject* o)
        {
            if (!o)
                throw ScriptError("an emitter without one of its rules");
            return *o;
        }
        ScriptObject& RequiredOf(ScriptMachine& m, ScriptObject& detail) { return Needed(Field<ScriptObject*>(m, detail, u"RequiredModule")); }

        // How a mesh is turned that flies with its nose first, in degrees. 82350A58
        Vector NoseFirst(const Vector& velocity)
        {
            Vector to = velocity;
            to.Normalize(1.0e-8f);
            const Rotator r = ToMatrix(TurnBetween({ 1.0f, 0.0f, 0.0f }, to)).ToRotator();
            return { float(r.roll) * kDegrees, float(r.pitch) * kDegrees, float(r.yaw) * kDegrees };
        }

        Vector ScaleOf(ScriptMachine& m, ScriptObject& effect)
        {
            Vector s = Field<Vector>(m, effect, u"Scale3D") * Field<float>(m, effect, u"Scale");
            if (ScriptObject* owner = Field<ScriptObject*>(m, effect, u"Owner"); owner && !Field<bool>(m, effect, u"AbsoluteScale"))
                s = Field<Vector>(m, *owner, u"DrawScale3D") * Field<float>(m, *owner, u"DrawScale") * s;
            return s;
        }
        Vector OriginOf(ScriptMachine& m, ScriptObject& effect)
        {
            const Matrix& a = Field<Matrix>(m, effect, u"LocalToWorld");
            return { a.m[3][0], a.m[3][1], a.m[3][2] };
        }

        // 8286A388: makes room for more particles; false if there may not be as many. `remember`: the next such effect has that much room at once.
        bool Resize(ScriptMachine& m, EngineState& state, Emitter& e, int32_t room, bool remember)
        {
            if (!state.engine)
                throw ScriptError("particles without an engine");
            if (const int32_t most = Field<int32_t>(m, *state.engine, u"MaxParticleResize"); most > 0 && (room < 0 || room > most))
                return false;
            e.room = std::max(e.room, room);
            if (remember)
            {
                int32_t& peak = Field<int32_t>(m, Needed(ObjectIn(m, *e.rules, u"LODLevels", 0)), u"PeakActiveParticles");
                peak = std::max(peak, e.room);
            }
            return true;
        }

        void MakeRoomForBursts(ScriptMachine& m, Emitter& e, int32_t level)
        {
            if (size_t(level) >= e.burst.size())
                e.burst.resize(size_t(level) + 1);
            const ScriptObject& spawn = Needed(Field<ScriptObject*>(m, Needed(ObjectIn(m, *e.rules, u"LODLevels", level)), u"SpawnModule"));
            const int32_t count = Field<ScriptArray>(m, const_cast<ScriptObject&>(spawn), u"BurstList").count;
            if (e.burst[size_t(level)].size() < size_t(count))
                e.burst[size_t(level)].resize(size_t(count));
        }

        // Goes on with the clocks; how long the emitter still waits. 8286A628
        float SetTime(ScriptMachine& m, Emitter& e, float seconds)
        {
            const Vector at = OriginOf(m, *e.effect);
            e.old_place = Field<bool>(m, *e.effect, u"bJustAttached") ? at : e.place;
            e.place = at;
            e.seconds += seconds;
            ScriptObject& required = RequiredOf(m, *e.detail);
            const bool legacy = Field<bool>(m, required, u"bUseLegacyEmitterTime");
            bool again = false;
            if (!legacy)
            {
                e.time = seconds + e.time;
                again = e.duration > 0.0f && !(e.time < e.duration);
            }
            else
            {
                e.time = e.seconds;
                if (double(e.duration) > 1.0e-4)
                {
                    e.time = float(std::fmod(double(e.time), double(e.duration)));
                    again = !(LessMul(float(e.rounds), e.duration, e.seconds) < e.duration);
                }
            }
            float delay = e.delay;
            const bool only_first = Field<bool>(m, required, u"bDelayFirstLoopOnly");
            if (again)
            {
                e.rounds++;
                ForgetBursts(e);
                if (!legacy)
                    e.time -= e.duration;
                if (Field<bool>(m, required, u"bDurationRecalcEachLoop") || (only_first && e.rounds == 1))
                    SetDurations(m, e);
            }
            if (only_first && e.rounds > 0)
                delay = 0.0f;
            e.time -= delay;
            return delay;
        }

        void Kill(Emitter& e) // function 132, 8286E2A0
        {
            for (size_t i = e.particles.size(); i-- > 0;)
                if (e.particles[i].age > 1.0f)
                {
                    if (i + 1 != e.particles.size())
                        std::swap(e.particles[i], e.particles.back());
                    e.particles.pop_back();
                }
        }

        // Bursts that are due: how many particles come at once. 8286B478
        int32_t Bursts(ScriptMachine& m, EngineState& state, Emitter& e, float& seconds, float& rate)
        {
            ScriptObject& spawn = Needed(Field<ScriptObject*>(m, *e.detail, u"SpawnModule"));
            const ScriptArray& list = Field<ScriptArray>(m, spawn, u"BurstList");
            const int32_t level = Field<int32_t>(m, *e.detail, u"Level");
            int32_t all = 0;
            rate = 0.0f;
            for (int32_t i = 0; i < list.count; i++)
            {
                if (level < 0 || size_t(level) >= e.burst.size() || size_t(i) >= e.burst[size_t(level)].size() || e.burst[size_t(level)][size_t(i)])
                    continue;
                const Members one = InList(m, spawn, u"BurstList", list, i);
                if (e.time < one.Get<float>(u"Time"))
                    continue;
                if (seconds < 0x1.4f8b58p-17f)
                    seconds = 0x1.4f8b58p-17f;
                int32_t count = one.Get<int32_t>(u"Count");
                if (const int32_t low = one.Get<int32_t>(u"CountLow"); low > -1)
                    count = low + WholeNumber(float(Floor(double(NextFraction(state.light_seed) * float(count - low) + 0.5f))));
                all += count;
                rate = float(count) / seconds + rate;
                e.burst[size_t(level)][size_t(i)] = true;
            }
            return all;
        }

        // One particle more. `part`: how much of the frame the emitter's own way has yet to go
        void SpawnOne(ScriptMachine& m, EngineState& state, Emitter& e, float part, float time, const Vector* place, const Vector* velocity)
        {
            Particle p; // function 120, 8286D288
            p.orbits.resize(e.orbits), p.pushes.resize(e.pushes), p.clocks.resize(e.clocks), p.movies.resize(e.movies);
            if (e.trail.type)
                p.trail.emplace();
            ScriptObject& required = RequiredOf(m, *e.detail);
            const bool local = Field<bool>(m, required, u"bUseLocalSpace");
            if (!local)
                p.place = e.place;
            if (place)
                p.place = *place, p.velocity = p.start_velocity = *velocity;
            if (e.mesh)
                ApplyAtStart(m, state, e, Needed(Field<ScriptObject*>(m, *e.detail, u"TypeDataModule")), nullptr, p, time);
            ScriptObject& finest = Needed(ObjectIn(m, *e.rules, u"LODLevels", 0));
            ScriptObject& rules = e.trail.type && !place ? finest : *e.detail; // points of trails are made by the finest level (82891530), unless forced
            for (int32_t i = 0; ScriptObject* rule = ObjectIn(m, rules, u"SpawnModules", i); i++)
                if (Field<bool>(m, *rule, u"bEnabled"))
                    ApplyAtStart(m, state, e, *rule, ObjectIn(m, finest, u"SpawnModules", i), p, time);
            if (e.beams.type)
                MakeBeam(m, state, e, p, place != nullptr);
            if (e.trail.older && !place) // 8288DAB8, 828DD090
            {
                if (1.0f / p.over_life < 0.001f)
                    p.over_life = 0x1.f3fffep+9f;
                if (e.trail.source)
                    p.place = OriginOf(m, *e.effect);
            }
            // 8286D3C0
            if (!local)
            {
                const Vector way = e.place - e.old_place;
                if (MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)) > 1.0f)
                    p.place = p.place + (e.old_place - e.place) * part;
            }
            p.old_place = p.place;
            p.place = p.place + p.velocity * time;
            if (e.mesh && Field<uint8_t>(m, required, u"ScreenAlignment") == kAlongVelocity) // 8286F560
                p.mesh_turned = p.mesh_turned + NoseFirst(p.velocity);
            e.particles.push_back(std::move(p));
        }

        // As many as there are now and twice the root of the root of that; more than that would not be needed soon.
        bool MakeRoom(ScriptMachine& m, EngineState& state, Emitter& e, int32_t total, float seconds)
        {
            if (total < e.room)
                return true;
            return Resize(m, state, e, total + WholeNumber(std::sqrt(float(std::sqrt(double(total)))) + 1.0f), seconds < 0x1.99999ap-5f);
        }

        // 8286C2D0: the part of a particle that is left over
        float Spawn(ScriptMachine& m, EngineState& state, Emitter& e, float seconds)
        {
            ScriptObject& spawn = Needed(Field<ScriptObject*>(m, *e.detail, u"SpawnModule"));
            const float before = e.unspawned;
            const float scale = NumberAt(m, state, Inside(m, spawn, u"RateScale"), e.time, e.effect);
            const float rate = MulAdd(NumberAt(m, state, Inside(m, spawn, u"Rate"), e.time, e.effect), scale < 0.0f ? 0.0f : scale, 0.0f);
            float burst_rate;
            int32_t burst = Bursts(m, state, e, seconds, burst_rate);
            if (!(rate > 0.0f) && burst <= 0)
                return e.unspawned;
            const float all = MulAdd(rate, seconds, before);
            int32_t count = WholeNumber(float(Floor(double(all))));
            const float each = rate > 0.0f ? 1.0f / rate : 0.0f, first = MulAdd(each, before, seconds) - each, left = all - float(count);
            const int32_t active = int32_t(e.particles.size());
            int32_t total = active + count + burst;
            if (Field<int32_t>(m, *state.engine, u"MaxParticleVertexMemory") > 0 && !Field<bool>(m, *e.effect, u"bSkipSpawnCountCheck"))
            {
                const bool images = Field<uint8_t>(m, RequiredOf(m, *e.detail), u"InterpolationMethod") != 0;
                const int32_t most = Field<int32_t>(m, *state.engine, images ? u"MaxParticleSubUVCount" : u"MaxParticleSpriteCount");
                if (total > most)
                {
                    int32_t room = most - active;
                    total = most;
                    burst = room > 0 ? std::clamp(burst, 0, room) : 0;
                    room -= burst;
                    count = room > 0 ? std::clamp(count, 0, room) : 0;
                }
            }
            if (!MakeRoom(m, state, e, total, seconds))
                return before;
            for (int32_t i = 0; i < count; i++)
                SpawnOne(m, state, e, 1.0f - float(i + 1) / float(count), LessMul(float(i), each, first), nullptr, nullptr);
            for (int32_t i = 0; i < burst; i++)
                SpawnOne(m, state, e, 0.0f, 0.0f, nullptr, nullptr);
            return left;
        }

        // There is always at least one beam while the emitter runs, and never more than its rules allow. 828661A8, 828671B8
        void SpawnBeams(ScriptMachine& m, EngineState& state, Emitter& e, float& seconds) // a burst makes a very short step longer, for all that follows too
        {
            const int32_t active = int32_t(e.particles.size()), most = e.beams.most;
            float rate = NumberAt(m, state, Inside(m, Needed(Field<ScriptObject*>(m, *e.detail, u"SpawnModule")), u"Rate"), e.time, e.effect), burst_rate;
            int32_t burst = Bursts(m, state, e, seconds, burst_rate);
            rate = burst_rate + rate;
            if (active < most)
            {
                if (!(rate > 0.0f))
                    rate = 1.0f / seconds;
                if (Field<bool>(m, *e.beams.type, u"bAlwaysOn"))
                {
                    burst = most;
                    if (double(seconds) > 1.0e-4)
                        burst_rate = float(most) / seconds, rate = burst_rate + rate;
                }
            }
            if (!(rate > 0.0f))
                return;

            const float before = e.unspawned, all = MulAdd(rate, seconds, before), each = 1.0f / rate;
            int32_t count = WholeNumber(float(Floor(double(all))));
            const float first = MulAdd(each, before, seconds) - each;
            float left = all - float(count);
            count = std::max(count, burst);
            if (double(burst_rate) > 1.0e-4)
            {
                left -= burst_rate / float(burst);
                if (left < 0.0f)
                    left = 0.0f;
            }
            if (active == 0 && count == 0)
                count = 1;
            if (active + count > most)
                count = most - active;
            if (const int32_t total = active + count; total >= e.room && !Resize(m, state, e, total + WholeNumber(float(std::sqrt(double(total)))) + 1, seconds < 0.25f))
                return;
            for (int32_t i = 0; i < count; i++)
                SpawnOne(m, state, e, 1.0f - float(i + 1) / float(count), LessMul(float(i), each, first), nullptr, nullptr);
            e.unspawned = left;
        }

        // The points of a trail: no bursts, and when there are too many the oldest go. 82891530
        float SpawnTrail(ScriptMachine& m, EngineState& state, Emitter& e, float seconds)
        {
            ScriptObject& spawn = Needed(Field<ScriptObject*>(m, Needed(ObjectIn(m, *e.rules, u"LODLevels", 0)), u"SpawnModule"));
            const float before = e.unspawned;
            const float scale = NumberAt(m, state, Inside(m, spawn, u"RateScale"), e.time, e.effect);
            const float rate = NumberAt(m, state, Inside(m, spawn, u"Rate"), e.time, e.effect) * (scale < 0.0f ? 0.0f : scale);
            const float all = MulAdd(rate, seconds, before);
            const int32_t count = WholeNumber(float(Floor(double(all))));
            e.unspawned = all - float(count);
            if (const int32_t most = Field<int32_t>(m, *e.trail.type, u"MaxParticleInTrailCount"), over = int32_t(e.particles.size()) - most + count; most > 0 && over > 0)
                KillOldest(e, over);
            if (const int32_t total = int32_t(e.particles.size()) + count; total >= e.room)
                if (!Resize(m, state, e, total + WholeNumber(float(std::sqrt(double(total)))) + 1, seconds < 0.25f))
                    return before;
            TrailStep step = BeginTrailStep(m, e);
            if (!(rate > 0.0f) || count <= 0)
                return e.unspawned;
            const float each = 1.0f / rate, first = MulAdd(each, before, seconds) - each, part = 1.0f / float(count);
            for (int32_t i = 0; i < count; i++)
            {
                const float back = float(i) * each, into = std::clamp(part * float(i + 1), 0.0f, 1.0f) * seconds;
                SpawnOne(m, state, e, 1.0f - float(i + 1) / float(count), first - back, nullptr, nullptr);
                TieToTrail(m, e, step, back, into, seconds);
            }
            return e.unspawned;
        }

        // The points of a trail of the older kind. The newest waits until the effect has moved. 8288D4C0, 8288DAB8
        void SpawnOlderTrail(ScriptMachine& m, EngineState& state, Emitter& e, float& seconds) // longer after a burst, as with beams
        {
            const int32_t active = int32_t(e.particles.size()), most = Field<int32_t>(m, *e.trail.type, u"MaxTrailCount") * Field<int32_t>(m, *e.trail.type, u"MaxParticleInTrailCount");
            ScriptObject& spawn = Needed(Field<ScriptObject*>(m, Needed(ObjectIn(m, *e.rules, u"LODLevels", 0)), u"SpawnModule"));
            float rate = NumberAt(m, state, Inside(m, spawn, u"Rate"), e.time, e.effect), burst_rate;
            const int32_t burst = Bursts(m, state, e, seconds, burst_rate);
            rate = burst_rate + rate;
            if (active < Field<int32_t>(m, *e.trail.type, u"MaxTrailCount") && !(double(rate) > 1.0e-4))
                rate = 1.0f / seconds;
            if ((active > 0 && e.trail.travelled == 0.0f) || !(rate > 0.0f))
                return;
            const float before = e.unspawned, all = MulAdd(rate, seconds, before), each = 1.0f / rate;
            int32_t count = WholeNumber(float(Floor(double(all))));
            const float first = MulAdd(each, before, seconds) - each;
            float left = all - float(count);
            count = std::max(count, burst);
            if (double(burst_rate) > 1.0e-4)
            {
                left -= burst_rate / float(burst);
                if (left < 0.0f)
                    left = 0.0f;
            }
            if (active == 0 && count == 0)
                count = 1;
            if (active + count > most)
                count = std::max(most - active - 1, 0);
            if (const int32_t total = active + count; total >= e.room && !Resize(m, state, e, total + WholeNumber(float(std::sqrt(double(total)))) + 1, seconds < 0.25f))
                return;
            for (int32_t i = 0; i < count && int32_t(e.particles.size()) + 1 < most; i++)
            {
                SpawnOne(m, state, e, 1.0f - float(i + 1) / float(count), LessMul(float(i), each, first), nullptr, nullptr);
                TieToOlderTrail(m, e, active == 0 && i == 0);
            }
            e.unspawned = left;
        }

        // A step of a circle: puts together what the rules before it gave. 8286B818
        Vector Circle(ParticleOrbit& o, ParticleOrbit& sum, float seconds, Matrix& matrix)
        {
            sum.turned = sum.turned + sum.rate * seconds;
            o.turned = sum.turned;
            const Vector r = sum.turned, v = sum.offset;
            constexpr float kLeast = 0x1.a36e2ep-14f;
            sum = {};
            if (std::fabs(r.x) < kLeast && std::fabs(r.y) < kLeast && std::fabs(r.z) < kLeast)
                return v;
            const auto& a = matrix.m;
            const Vector t{ MulAdd(a[3][0], 0.0f, MulAdd(a[2][0], r.z, MulAdd(a[1][0], r.y, a[0][0] * r.x))),
                            MulAdd(a[3][1], 0.0f, MulAdd(a[2][1], r.z, MulAdd(a[0][1], r.x, a[1][1] * r.y))),
                            MulAdd(a[3][2], 0.0f, MulAdd(a[1][2], r.y, MulAdd(a[0][2], r.x, a[2][2] * r.z))) };
            const auto units = [](float turns) { return WholeNumber(turns * 360.0f * 0x1.6c16c2p+7f); };
            matrix = matrix * Matrix::FromRotationAndOrigin({ units(t.y), units(t.z), units(t.x) }, {});
            return { MulAdd(a[2][0], v.z, MulAdd(a[0][0], v.x, a[1][0] * v.y)) + a[3][0],
                     MulAdd(a[0][1], v.x, MulAdd(a[1][1], v.y, a[2][1] * v.z)) + a[3][1],
                     MulAdd(a[1][2], v.y, MulAdd(a[0][2], v.x, a[2][2] * v.z)) + a[3][2] };
        }

        void Orbits(ScriptMachine& m, Emitter& e, float seconds) // function 100, 8286BB68
        {
            enum Chain : uint8_t { kAdd, kScale, kLink }; // EOrbitChainMode
            struct Rule
            {
                int32_t place;
                bool enabled;
                uint8_t mode;
            };
            std::vector<Rule> rules;
            ScriptObject& finest = Needed(ObjectIn(m, *e.rules, u"LODLevels", 0));
            for (int32_t i = 0; ScriptObject* rule = ObjectIn(m, *e.detail, u"OrbitModules", i); i++)
            {
                const auto place = e.places.find(ObjectIn(m, finest, u"OrbitModules", i));
                rules.push_back({ place == e.places.end() ? -1 : place->second, Field<bool>(m, *rule, u"bEnabled"), Field<uint8_t>(m, *rule, u"ChainMode") });
            }
            if (rules.empty())
                return;
            std::vector<Vector> found;
            for (size_t at = e.particles.size(); at-- > 0;)
            {
                Particle& p = e.particles[at];
                if (p.flags & Particle::kFrozen)
                    continue;
                found.clear();
                ParticleOrbit sum, *before = nullptr, *last = nullptr;
                uint8_t mode_before = kAdd;
                Matrix matrix;
                for (int i = 0; i < 4; i++)
                    matrix.m[i][i] = 1.0f;
                for (size_t i = 0; i < rules.size(); i++)
                {
                    const Rule& rule = rules[i];
                    if (rule.place < 0)
                        continue;
                    ParticleOrbit& o = p.orbits.at(size_t(rule.place));
                    if (rule.mode == kAdd && rule.enabled)
                        sum.offset = o.offset + sum.offset, sum.turned = o.turned + sum.turned, sum.rate = o.rate + sum.rate;
                    else if (rule.mode == kScale && rule.enabled)
                        sum.offset = o.offset * sum.offset, sum.turned = o.turned * sum.turned, sum.rate = o.rate * sum.rate;
                    else if (rule.mode == kLink)
                    {
                        if (i > 0 && mode_before == kLink && before)
                            found.push_back(Circle(*before, sum, seconds, matrix));
                        if (rule.enabled)
                            sum.offset = o.offset, sum.turned = o.turned, sum.rate = o.rate;
                    }
                    if (i + 1 == rules.size())
                    {
                        last = &o;
                        found.push_back(Circle(o, sum, seconds, matrix));
                    }
                    if (rule.enabled)
                        mode_before = rule.mode, before = &o;
                }
                if (!last)
                    continue;
                last->offset = {};
                for (const Vector& v : found)
                    last->offset = v + last->offset;
            }
        }

        // Moves the particles, and finds the space that they take. 8286ADC0, 8286F098 for meshes
        void Move(ScriptMachine& m, EngineState& state, Emitter& e, float seconds)
        {
            const Vector scale = ScaleOf(m, *e.effect);
            const bool warming = Field<bool>(m, *e.effect, u"bWarmingUp");
            const int32_t orbits = Field<ScriptArray>(m, *e.detail, u"OrbitModules").count;
            int32_t circle = -1;
            if (orbits > 0)
                if (const auto it = e.places.find(ObjectIn(m, Needed(ObjectIn(m, *e.rules, u"LODLevels", 0)), u"OrbitModules", orbits - 1)); it != e.places.end())
                    circle = it->second;
            Vector half;
            if (e.mesh && !warming)
                if (ScriptObject* mesh = Field<ScriptObject*>(m, *e.mesh, u"Mesh"))
                {
                    const auto shape = state.meshes.find(mesh);
                    if (shape == state.meshes.end())
                        throw NotWritten("particles with a mesh whose form is not known");
                    const Vector centre = shape->second.bounds.box.centre, extent = shape->second.bounds.box.extent;
                    half = ((extent + centre) - (centre - extent)) * 0.5f;
                }
            e.bounds = {};
            for (Particle& p : e.particles)
            {
                p.old_place = p.place;
                if (!(p.flags & Particle::kFrozen))
                {
                    if (!(p.flags & Particle::kStaysThere))
                        p.place = p.place + p.velocity * seconds;
                    if (!(p.flags & Particle::kDoesNotTurn))
                        p.turned = MulAdd(p.spin, seconds, p.turned);
                }
                p.turned = float(std::fmod(double(p.turned), kTurn));
                if (warming)
                    continue;
                if (e.mesh)
                {
                    const Vector size = p.size * half * scale;
                    Extremes one;
                    one.low = p.place - size, one.high = size + p.place, one.any = true;
                    e.bounds.Add(one);
                }
                else if (orbits > 0)
                {
                    if (circle < 0)
                        continue;
                    const Vector& o = p.orbits.at(size_t(circle)).offset;
                    const float r = Larger(Larger(std::fabs(o.x), std::fabs(o.y)), std::fabs(o.z));
                    e.bounds.Add(p.place + Vector{ r, r, r });
                    e.bounds.Add(p.place - Vector{ r, r, r });
                }
                else
                {
                    const Vector size = p.size * scale;
                    const float r = Larger(Larger(std::fabs(size.x), std::fabs(size.y)), std::fabs(size.z)) * 0.5f;
                    Extremes one;
                    one.low = p.place - Vector{ r, r, r }, one.high = p.place + Vector{ r, r, r }, one.any = true;
                    e.bounds.Add(one);
                }
            }
            if (!warming && Field<bool>(m, RequiredOf(m, *e.detail), u"bUseLocalSpace"))
                e.bounds = e.bounds.In(Field<Matrix>(m, *e.effect, u"LocalToWorld"));
        }

        // What changes from its first value on in every frame. 8286B640
        void Reset(Emitter& e, float seconds)
        {
            for (Particle& p : e.particles)
            {
                p.age = MulAdd(p.over_life, seconds, p.age);
                p.spin = p.start_spin, p.velocity = p.start_velocity, p.size = p.start_size, p.colour = p.start_colour;
                for (ParticleOrbit& o : p.orbits)
                {
                    if (&o != &p.orbits.back())
                        o.before = o.offset;
                    o.offset = o.start, o.rate = o.start_rate;
                }
            }
        }
    }

    void Extremes::Add(const Vector& v)
    {
        if (!any)
            low = high = v, any = true;
        else
        {
            low = { Smaller(low.x, v.x), Smaller(low.y, v.y), Smaller(low.z, v.z) };
            high = { Larger(high.x, v.x), Larger(high.y, v.y), Larger(high.z, v.z) };
        }
    }
    void Extremes::Add(const Extremes& other)
    {
        if (!any || !other.any)
        {
            if (other.any)
                *this = other;
            return;
        }
        low = { Smaller(low.x, other.low.x), Smaller(low.y, other.low.y), Smaller(low.z, other.low.z) };
        high = { Larger(high.x, other.high.x), Larger(high.y, other.high.y), Larger(high.z, other.high.z) };
    }
    Extremes Extremes::In(const Matrix& to) const
    {
        Extremes r;
        if (!any)
            return r;
        for (int i = 0; i < 8; i++)
        {
            const Vector c{ i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z };
            const auto one = [&](int k) { return ((c.x * to.m[0][k] + c.y * to.m[1][k]) + c.z * to.m[2][k]) + to.m[3][k]; };
            r.Add(Vector{ one(0), one(1), one(2) });
        }
        return r;
    }
    bool Extremes::Holds(const Vector& v) const { return v.x > low.x && v.x < high.x && v.y > low.y && v.y < high.y && v.z > low.z && v.z < high.z; }

    void SetDurations(ScriptMachine& m, Emitter& e)
    {
        const int32_t levels = Field<ScriptArray>(m, *e.rules, u"LODLevels").count;
        if (e.durations.size() != size_t(levels))
            e.durations.assign(size_t(levels), 0.0f);
        const auto chance = [&] { return float(m.random.Next()) * 0x1.0002p-15f; };
        for (int32_t i = 0; i < levels; i++)
        {
            ScriptObject& detail = Needed(ObjectIn(m, *e.rules, u"LODLevels", i));
            ScriptObject& r = RequiredOf(m, detail);
            const auto number = [&](const char16_t* name) { return Field<float>(m, r, name); };
            const float wait = Field<float>(m, *e.effect, u"EmitterDelay");
            e.delay = wait + number(u"EmitterDelay");
            if (Field<bool>(m, r, u"bEmitterDelayUseRange"))
            {
                const float low = number(u"EmitterDelayLow");
                e.delay = MulAdd(number(u"EmitterDelay") - low, chance(), wait) + low;
            }
            float& duration = e.durations.at(size_t(Field<int32_t>(m, detail, u"Level")));
            if (Field<bool>(m, r, u"bEmitterDurationUseRange"))
            {
                const float low = number(u"EmitterDurationLow");
                duration = MulAdd(number(u"EmitterDuration") - low, chance(), low) + e.delay;
            }
            else
                duration = number(u"EmitterDuration") + e.delay;
            if (e.rounds == 1 && Field<bool>(m, r, u"bDelayFirstLoopOnly"))
                if (const int32_t rounds = Field<int32_t>(m, r, u"EmitterLoops"); rounds == 0 || rounds > 1)
                    duration -= e.delay;
        }
        e.duration = e.durations.at(size_t(e.detail_level));
    }

    void MakeEmitter(ScriptMachine& m, EngineState& state, Emitter& e, ScriptObject& rules, ScriptObject& effect) // 8288F758, 8286E7D8
    {
        e.rules = &rules, e.effect = &effect;
        SetDurations(m, e);
        ScriptObject& finest = Needed(ObjectIn(m, rules, u"LODLevels", 0));
        e.mesh = nullptr, e.mesh_turns = false;
        if (ScriptObject* type = Field<ScriptObject*>(m, finest, u"TypeDataModule"))
        {
            const auto is = [&](const char16_t* name) { return m.Program().IsA(m.Use(type)->type->id, m.Program().Find(name)); };
            if (is(u"Engine.ParticleModuleTypeDataBeam2"))
                return PrepareBeams(m, e);
            if (is(u"Engine.ParticleModuleTypeDataRibbon"))
                return PrepareTrail(m, state, e);
            if (is(u"Engine.ParticleModuleTypeDataTrail2"))
                return PrepareOlderTrail(m, e);
            if (!is(u"Engine.ParticleModuleTypeDataMesh"))
                throw NotWritten("trails of particles that follow an animation"); // and two kinds that no effect uses
            e.mesh = type;
            e.mesh_turns = Field<uint8_t>(m, RequiredOf(m, finest), u"ScreenAlignment") == kAlongVelocity;
            for (int32_t i = 0; ScriptObject* rule = ObjectIn(m, finest, u"Modules", i); i++)
                e.mesh_turns |= TurnsMeshes(m, state, *rule);
        }
    }

    // 82869BC8. The original also makes a component for each mesh, which only holds the mesh and its materials for the picture (8286E890): here
    // whoever draws takes them from the emitter.
    void BeginEmitter(ScriptMachine& m, EngineState& state, Emitter& e)
    {
        const int32_t levels = Field<ScriptArray>(m, *e.rules, u"LODLevels").count;
        for (int32_t i = 0; i < levels; i++)
        {
            ScriptObject& detail = Needed(ObjectIn(m, *e.rules, u"LODLevels", i));
            if (Field<ScriptObject*>(m, detail, u"EventGenerator") || Field<ScriptArray>(m, detail, u"EventReceiverModules").count)
                throw NotWritten("particles that tell of what happens to them");
            if (Field<ScriptArray>(m, detail, u"SpawningModules").count)
                throw NotWritten("particles that come in another way");
        }
        e.counters.clear();
        e.meshes = 0;
        PlaceRules(m, state, e);
        e.has_images = false; // 8286B2F0
        for (int32_t i = 0; i < levels && !e.has_images; i++)
            e.has_images = Field<uint8_t>(m, RequiredOf(m, *ObjectIn(m, *e.rules, u"LODLevels", i)), u"InterpolationMethod") != 0;
        e.unspawned = e.seconds = 0.0f;
        e.place = e.old_place = OriginOf(m, *e.effect);
        e.bounds = {};
        ScriptObject& detail = DetailOf(m, state, e);
        ScriptObject& required = RequiredOf(m, detail);
        e.material = Field<ScriptObject*>(m, required, u"Material");
        const int32_t changes = Field<int32_t>(m, required, u"RandomImageChanges");
        Field<float>(m, required, u"RandomImageTime") = changes == 0 ? 1.0f : 0x1.fae148p-1f / float(changes + 1);
        const int32_t given = Field<int32_t>(m, *e.rules, u"InitialAllocationCount"), peak = Field<int32_t>(m, detail, u"PeakActiveParticles");
        Resize(m, state, e, given > 0 ? std::min(given, 100) : peak > 0 ? std::min(peak, 100) : 10, true);
        e.rounds = 0;
        e.ends_when_stopped = Field<bool>(m, required, u"bKillOnDeactivate");
        e.ends_when_done = Field<bool>(m, required, u"bKillOnCompleted");
        e.sort_mode = Field<uint8_t>(m, required, u"SortMode");
        for (int32_t i = 0; i < levels; i++)
            MakeRoomForBursts(m, e, i);
        ForgetBursts(e);
        e.changed = true;
        if (e.beams.type)
            FindBeamRules(m, e); // 82865F30
        if (e.trail.type)
            FindTrailRules(m, e);
    }

    void SetDetail(ScriptMachine& m, Emitter& e, int32_t level, bool whole)
    {
        if (!e.rules)
            return;
        if (level >= Field<ScriptArray>(m, *e.rules, u"LODLevels").count)
            level = 0;
        e.detail_level = level;
        e.detail = ObjectIn(m, *e.rules, u"LODLevels", level);
        e.duration = e.durations.at(size_t(level));
        if (e.beams.type)
            ChooseBeamRules(e, level);
        if (!whole)
            return;
        ScriptObject& required = RequiredOf(m, Needed(e.detail));
        e.ends_when_stopped = Field<bool>(m, required, u"bKillOnDeactivate");
        e.ends_when_done = Field<bool>(m, required, u"bKillOnCompleted");
        MakeRoomForBursts(m, e, level);
        ScriptObject& spawn = Needed(Field<ScriptObject*>(m, *e.detail, u"SpawnModule"));
        const ScriptArray& list = Field<ScriptArray>(m, spawn, u"BurstList");
        for (int32_t i = 0; i < list.count; i++)
            if (InList(m, spawn, u"BurstList", list, i).Get<float>(u"Time") < e.time)
                e.burst[size_t(level)][size_t(i)] = true;
    }

    void ForgetBursts(Emitter& e)
    {
        for (auto& level : e.burst)
            level.assign(level.size(), false);
    }

    void RewindEmitter(Emitter& e) // 8286AD70
    {
        e.rounds = 0;
        e.seconds = e.time = 0.0f;
        ForgetBursts(e);
    }

    bool IsDone(ScriptMachine& m, EngineState& state, Emitter& e) // 8286D308
    {
        if (!e.rules)
            return true;
        const int32_t rounds = Field<int32_t>(m, RequiredOf(m, DetailOf(m, state, e)), u"EmitterLoops");
        return rounds != 0 && !(e.seconds < e.duration * float(rounds)) && e.particles.empty();
    }

    void ForceSpawn(ScriptMachine& m, EngineState& state, Emitter& e, float seconds, int32_t count, int32_t burst, const Vector& place, const Vector& velocity) // 8286CA78
    {
        if (count <= 0 && burst <= 0)
            return;
        DetailOf(m, state, e);
        const float each = count > 0 ? seconds / float(count) : 0.0f;
        if (!MakeRoom(m, state, e, int32_t(e.particles.size()) + count + burst, seconds))
            return;
        for (int32_t i = 0; i < count; i++)
            SpawnOne(m, state, e, 1.0f - float(i + 1) / float(count), LessMul(float(i), each, seconds), &place, &velocity);
        for (int32_t i = 0; i < burst; i++)
            SpawnOne(m, state, e, 0.0f, 0.0f, &place, &velocity);
    }

    void TickEmitter(ScriptMachine& m, EngineState& state, Emitter& e, float seconds, bool stop) // 8286A490, 8286EE88
    {
        ScriptObject& detail = DetailOf(m, state, e);
        ScriptObject& finest = Needed(ObjectIn(m, *e.rules, u"LODLevels", 0));
        ScriptObject& rules = e.trail.older ? finest : detail;
        ScriptObject& required = RequiredOf(m, rules);
        if (e.mesh && e.mesh_turns)
            for (Particle& p : e.particles)
            {
                p.mesh_spin = p.mesh_start_spin;
                if (Field<uint8_t>(m, required, u"ScreenAlignment") == kAlongVelocity)
                    p.mesh_turned = NoseFirst(p.velocity);
            }

        const bool first = !(e.seconds > 0.0f);
        const float delay = SetTime(m, e, seconds);
        if (e.trail.type)
        {
            if (!e.trail.older)
                FollowSource(m, state, e, first);
            KillTrail(m, state, e);
            if (e.trail.older)
                FollowEffect(m, e);
        }
        else
            Kill(e);
        if (const int32_t rounds = Field<int32_t>(m, required, u"EmitterLoops"); e.trail.older)
        {
            if (!e.halted && !stop && (rounds == 0 || e.rounds < rounds || e.seconds < e.duration * float(rounds)))
                SpawnOlderTrail(m, state, e, seconds);
        }
        else if (e.beams.type)
        {
            if (!e.halted && !stop && !(e.time < 0.0f) && (rounds == 0 || e.rounds < rounds || e.seconds < e.duration * float(rounds)))
                SpawnBeams(m, state, e, seconds);
        }
        else if (!e.halted && !stop && !(e.time < 0.0f)) // 8286A858
            if (rounds == 0 || e.rounds < rounds || e.seconds < e.duration * float(rounds) || first)
                e.unspawned = e.trail.type ? SpawnTrail(m, state, e, seconds) : Spawn(m, state, e, seconds);
        Reset(e, seconds);
        if (!e.trail.older)
            e.material = Field<ScriptObject*>(m, required, u"Material");
        for (int32_t i = 0; ScriptObject* rule = ObjectIn(m, rules, u"UpdateModules", i); i++) // 8286A978
            if (Field<bool>(m, *rule, u"bEnabled"))
            {
                if (Field<bool>(m, *rule, u"bFinalUpdateModule"))
                    throw NotWritten("a rule of particles that comes last");
                if (Field<bool>(m, *rule, u"bUpdateModule"))
                    ApplyInTime(m, state, e, *rule, ObjectIn(m, finest, u"UpdateModules", i), seconds);
            }
        if (e.beams.type)
        {
            GoOnWithBeams(m, state, e, seconds);
            MoveBeams(m, state, e, ScaleOf(m, *e.effect), seconds);
        }
        else if (e.trail.type)
            MoveTrail(m, state, e, ScaleOf(m, *e.effect), seconds);
        else
        {
            Orbits(m, e, seconds);
            Move(m, state, e, seconds);
        }
        e.changed = true;
        e.time += e.beams.type || e.trail.type ? e.delay : delay; // 82866408, 8288F768: of beams and trails the whole delay, also in rounds that had none

        if (e.mesh && e.mesh_turns)
            for (Particle& p : e.particles)
                if (!(p.flags & Particle::kDoesNotTurn))
                    p.mesh_turned = p.mesh_turned + p.mesh_spin * seconds;
    }
}
