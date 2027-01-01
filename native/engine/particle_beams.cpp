#include "particles.h"

#include "components.h"
#include "curves.h"
#include "poses.h"
#include "scalar_math.h"

#include <algorithm>
#include <cmath>

// Beams: particles that are lines from one place to another, such as lightning. Engine.ParticleModuleTypeDataBeam2
namespace Native
{
    namespace
    {
        constexpr float kTiny = 1.0e-8f, kNearlyNothing = 1.0e-4f;
        enum Method : uint8_t { kByDistance, kToTarget, kFromBranch };                                       // EBeam2Method
        enum Where : uint8_t { kWhereAsGiven, kWhereUserSet, kWhereEffect, kWhereParticle, kWhereActor };     // Beam2SourceTargetMethod
        enum Way : uint8_t { kWayOfEffect, kWayUserSet, kWayAsGiven, kWayOfEmitter };                         // Beam2SourceTargetTangentMethod

        Vector operator-(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        Vector operator*(const Vector& a, float b) { return { a.x * b, a.y * b, a.z * b }; }
        Vector operator*(const Vector& a, const Vector& b) { return { a.x * b.x, a.y * b.y, a.z * b.z }; }
        float Larger(float a, float b) { return a - b >= 0.0f ? a : b; }

        struct Rules
        {
            ScriptMachine& m;
            EngineState& state;
            Emitter& e;
            ScriptObject& type = *e.beams.type;

            const Matrix& ToWorld() const { return Field<Matrix>(m, *e.effect, u"LocalToWorld"); }
            Vector Origin() const { return { ToWorld().m[3][0], ToWorld().m[3][1], ToWorld().m[3][2] }; }
            Vector Ahead() const { return { ToWorld().m[0][0], ToWorld().m[0][1], ToWorld().m[0][2] }; }
            Vector UnitAhead() const
            {
                Vector r = Ahead();
                r.Normalize(kTiny);
                return r;
            }
            Vector Turned(const Vector& v) const
            {
                const auto one = [&](int k) { return MulAdd(ToWorld().m[0][k], v.x, MulAdd(ToWorld().m[2][k], v.z, ToWorld().m[1][k] * v.y)); };
                return { one(0), one(1), one(2) };
            }
            Vector TurnedForTarget(const Vector& v) const // the same, added up in another order: 828A59D8
            {
                const auto one = [&](int k) { return MulAdd(ToWorld().m[1][k], v.y, MulAdd(ToWorld().m[0][k], v.x, ToWorld().m[2][k] * v.z)); };
                return { Turned(v).x, one(1), one(2) };
            }
            float Number(ScriptObject& rule, const char16_t* name, float time) const { return NumberAt(m, state, Inside(m, rule, name), time, e.effect); }
            Vector Three(ScriptObject& rule, const char16_t* name, float time) const { return VectorAt(m, state, Inside(m, rule, name), time, e.effect); }
            bool Is(Method method) const { return e.beams.method == method; }
            bool HasNoise() const { return e.beams.noise && Field<bool>(m, *e.beams.noise, u"bLowFreq_Enabled"); }
            int32_t Sections() const // of each part between two places that tremble
            {
                const int32_t n = Field<int32_t>(m, *e.beams.noise, u"NoiseTessellation");
                return n ? n : 1;
            }
        };

        bool IsEnabled(ScriptMachine& m, ScriptObject* rule) { return rule && Field<bool>(m, *rule, u"bEnabled"); }

        // What a script set for the beam `i`, or for the first one
        template <typename T> const T* Given(const std::vector<T>& all, size_t i) { return all.empty() ? nullptr : &all[i < all.size() ? i : 0]; }

        // Where an actor is that a script told the effect about. 82867E70, 82867FB0
        std::optional<Vector> PlaceOfActor(const Rules& r, ScriptObject& rule, const char16_t* name, ScriptObject*& known)
        {
            const ScriptName wanted = Field<ScriptName>(r.m, rule, name);
            if (wanted == ScriptName{})
                return {};
            EffectParameter found;
            if (FindParameter(r.m, *r.e.effect, wanted, EffectParameter::Kind::None, found))
                known = found.object;
            if (!known)
                return {};
            const Matrix at = ActorToWorld(r.m, *known);
            return Vector{ at.m[3][0], at.m[3][1], at.m[3][2] };
        }

        struct Names
        {
            const char16_t *place, *is_absolute, *tangent, *strength, *tangent_method;
        };
        constexpr Names kSource{ u"Source", u"bSourceAbsolute", u"SourceTangent", u"SourceStrength", u"SourceTangentMethod" };
        constexpr Names kTarget{ u"Target", u"bTargetAbsolute", u"TargetTangent", u"TargetStrength", u"TargetTangentMethod" };

        Vector PlaceGiven(const Rules& r, ScriptObject& rule, const Names& names)
        {
            const Vector v = r.Three(rule, names.place, r.e.time);
            return Field<bool>(r.m, rule, names.is_absolute) ? v : r.Turned(v) + r.Origin();
        }
        Vector WayOf(const Rules& r, ScriptObject& rule, const Names& names, const std::vector<Vector>& given, size_t i, float age)
        {
            const uint8_t method = Field<uint8_t>(r.m, rule, names.tangent_method);
            if (method == kWayOfEffect || method == kWayOfEmitter)
                return r.Ahead();
            if (method == kWayUserSet)
                if (const Vector* set = Given(given, i))
                    return *set;
            const Vector v = r.Three(rule, names.tangent, age);
            return method == kWayAsGiven || Field<bool>(r.m, rule, names.is_absolute) ? v : &names == &kTarget ? r.TurnedForTarget(v) : r.Turned(v);
        }
        float StrengthOf(const Rules& r, ScriptObject& rule, const Names& names, const std::vector<float>& given, size_t i, float age)
        {
            if (Field<uint8_t>(r.m, rule, names.tangent_method) == kWayUserSet)
                if (const float* set = Given(given, i))
                    return *set;
            return r.Number(rule, names.strength, age);
        }

        // Where a beam begins: as it is made, and later what is not locked. 828A5110
        void FindSource(const Rules& r, ScriptObject& rule, Particle& p, size_t i, bool made)
        {
            EmitterBeams& b = r.e.beams;
            const auto wanted = [&](const char16_t* lock) { return made || !Field<bool>(r.m, rule, lock); };
            if (wanted(u"bLockSource"))
            {
                std::optional<Vector> at;
                switch (Field<uint8_t>(r.m, rule, u"SourceMethod"))
                {
                case kWhereUserSet:
                    if (const Vector* set = Given(b.sources, i))
                        at = *set;
                    break;
                case kWhereEffect: at = r.Origin(); break;
                case kWhereParticle:
                    if (r.Is(kFromBranch))
                        throw NotWritten("a beam that grows out of another one");
                    break;
                case kWhereActor: at = PlaceOfActor(r, rule, u"SourceName", b.source_actor); break;
                default: break;
                }
                p.beam->source = at ? *at : PlaceGiven(r, rule, kSource);
            }
            if (wanted(u"bLockSourceTangent"))
                p.beam->source_way = WayOf(r, rule, kSource, b.source_ways, i, p.age);
            if (wanted(u"bLockSourceStength"))
                p.beam->source_strength = StrengthOf(r, rule, kSource, b.source_strengths, i, p.age);
        }

        // Where it ends. 828A59D8
        void FindTarget(const Rules& r, ScriptObject& rule, Particle& p, size_t i, bool made)
        {
            EmitterBeams& b = r.e.beams;
            const auto wanted = [&](const char16_t* lock) { return made || !Field<bool>(r.m, rule, lock); };
            if (wanted(u"bLockTarget"))
            {
                std::optional<Vector> at;
                if (r.Is(kByDistance))
                {
                    float far = r.Number(r.type, u"Distance", p.age);
                    if (double(std::fabs(far)) < 1.0e-4)
                        far = 0.001f;
                    at = p.beam->source + r.UnitAhead() * far;
                }
                else if (const uint8_t method = Field<uint8_t>(r.m, rule, u"TargetMethod"); method == kWhereUserSet)
                {
                    if (const Vector* set = Given(b.targets, i))
                        at = *set;
                }
                else if (method == kWhereActor)
                    at = PlaceOfActor(r, rule, u"TargetName", b.target_actor);
                p.beam->target = at ? *at : PlaceGiven(r, rule, kTarget);
            }
            if (wanted(u"bLockTargetTangent"))
                p.beam->target_way = WayOf(r, rule, kTarget, b.target_ways, i, p.age);
            if (wanted(u"bLockTargetStength"))
                p.beam->target_strength = StrengthOf(r, rule, kTarget, b.target_strengths, i, p.age);
        }

        // How a beam trembles: how far each of its places is pushed aside. 828A44B0
        void MakeNoise(const Rules& r, ParticleBeam& b)
        {
            ScriptObject& rule = *r.e.beams.noise;
            int32_t count = Field<int32_t>(r.m, rule, u"Frequency");
            if (!r.HasNoise() || !count)
                return;
            if (const int32_t low = Field<int32_t>(r.m, rule, u"Frequency_LowRange"); low > 0)
                count = WholeNumber(MulAdd(NextFraction(r.state.light_seed), float(count - low), float(low)));
            b.most_noise = count & 0xFFF;
            const bool smooth = Field<bool>(r.m, rule, u"bSmooth");
            const float step = 1.0f / float(count + 1);
            for (int32_t i = 0; i < count + 1; i++)
            {
                b.noise.at(size_t(i)) = r.Three(rule, u"NoiseRange", float(i) * step);
                if (smooth)
                    b.next_noise.at(size_t(i)) = r.Three(rule, u"NoiseRange", float(i) * step);
            }
        }
        void GoOnWithNoise(const Rules& r, ParticleBeam& b, float seconds) // 828A4798
        {
            ScriptObject& rule = *r.e.beams.noise;
            const float keep = Field<float>(r.m, rule, u"NoiseLockTime");
            if (!r.HasNoise() || !Field<int32_t>(r.m, rule, u"Frequency") || keep < 0.0f)
                return;
            std::vector<Vector>* to = &b.noise;
            if (double(keep) > 1.0e-4)
            {
                b.noise_step = seconds;
                b.noise_time += seconds;
                if (!(b.noise_time > keep))
                    return;
                b.noise_time = 0.0f;
                if (Field<bool>(r.m, rule, u"bSmooth"))
                    to = &b.next_noise;
            }
            const int32_t count = b.most_noise + 1;
            const float step = 1.0f / float(count);
            for (int32_t i = 0; i < count; i++)
                to->at(size_t(i)) = r.Three(rule, u"NoiseRange", float(i) * step);
        }

        // What a modifier changes. 828A3E58, 828A3FE8
        void FindChange(const Rules& r, ScriptObject& rule, BeamChange& c, bool made)
        {
            const auto one = [&](const char16_t* options, BeamChange::Kind& kind, const auto& renew) {
                const Members o = Inside(r.m, rule, options);
                kind.changes = o.Get<bool>(u"bModify");
                if (!kind.changes || (!made && o.Get<bool>(u"bLockCaseFix")))
                    return;
                renew();
                kind.scales = o.Get<bool>(u"bScale");
            };
            one(u"PositionOptions", c.place_kind, [&] { c.place = r.Three(rule, u"Position", r.e.time); });
            one(u"TangentOptions", c.way_kind, [&] { c.way = r.Three(rule, u"Tangent", r.e.time); });
            one(u"StrengthOptions", c.strength_kind, [&] { c.strength = r.Number(rule, u"Strength", r.e.time); });
        }

        void Change(const Rules& r, ScriptObject* rule, const BeamChange& c, Vector& place, Vector& way, float& strength, bool made_target)
        {
            if (!rule)
                return;
            if (c.place_kind.changes)
                place = c.place_kind.scales ? c.place * place : c.place + place;
            if (c.way_kind.changes)
            {
                Vector by = c.way;
                if (!Field<bool>(r.m, *rule, u"bAbsoluteTangent"))
                {
                    const Matrix a = ToMatrix(TurnBetween({ 1.0f, 0.0f, 0.0f }, way));
                    const auto through = [&](int k) { return MulAdd(a.m[1][k], by.y, MulAdd(a.m[0][k], by.x, a.m[2][k] * by.z)); };
                    // The target's way is added up in another order as the beam is made (828A2208)
                    const auto other = [&](int k) { return MulAdd(a.m[0][k], by.x, MulAdd(a.m[2][k], by.z, a.m[1][k] * by.y)); };
                    by = { through(0), made_target ? other(1) : through(1), made_target ? other(2) : through(2) };
                }
                way = c.way_kind.scales ? by * way : by + way;
            }
            if (c.strength_kind.changes)
                strength = c.strength_kind.scales ? c.strength * strength : c.strength + strength;
        }

        // What has no rule of its own: the beam begins where the effect is, and goes ahead.
        void WithoutRules(const Rules& r, const Particle& p, ParticleBeam& b, bool made)
        {
            if (!r.e.beams.source)
            {
                b.source = r.Origin(), b.source_way = r.Ahead();
                if (made)
                    b.source_strength = 1.0f;
            }
            if (!r.e.beams.target && r.Is(kByDistance))
            {
                const float far = r.Number(r.type, u"Distance", p.age);
                const Vector ahead = r.UnitAhead();
                b.target = b.source + ahead * far, b.target_way = { -ahead.x, -ahead.y, -ahead.z };
                if (made)
                    b.target_strength = 1.0f;
            }
            Change(r, r.e.beams.source_change, b.source_change, b.source, b.source_way, b.source_strength, false);
            Change(r, r.e.beams.target_change, b.target_change, b.target, b.target_way, b.target_strength, made);
        }

        void MakeRoomInBeam(const Rules& r, ParticleBeam& b) // 828A3AB0
        {
            b.points.resize(size_t(std::max(0, Field<int32_t>(r.m, r.type, u"InterpolationPoints"))));
            size_t taper = b.points.empty() ? 2 : b.points.size() + 1;
            if (r.HasNoise())
            {
                const size_t room = size_t(std::max(0, Field<int32_t>(r.m, *r.e.beams.noise, u"Frequency") + 1));
                b.noise.resize(room);
                if (Field<bool>(r.m, *r.e.beams.noise, u"bSmooth"))
                    b.next_noise.resize(room);
                taper = (room + 1) * size_t(r.Sections());
            }
            if (Field<uint8_t>(r.m, r.type, u"TaperMethod"))
                b.taper.resize(taper);
        }

        void MakeTaper(const Rules& r, ParticleBeam& b)
        {
            if (!Field<uint8_t>(r.m, r.type, u"TaperMethod"))
                return;
            const int32_t points = Field<int32_t>(r.m, r.type, u"InterpolationPoints");
            const int32_t count = r.HasNoise() ? (b.most_noise + 1) * r.Sections() : points ? points + 1 : 2;
            const float step = 1.0f / float(count - 1);
            for (int32_t i = 0; i < count; i++)
            {
                const float t = float(i) * step, factor = r.Number(r.type, u"TaperFactor", t);
                b.taper.at(size_t(i)) = factor * r.Number(r.type, u"TaperScale", t);
            }
        }

        float SquareZxy(const Vector& v) { return MulAdd(v.y, v.y, MulAdd(v.x, v.x, v.z * v.z)); }
        float SquareYxz(const Vector& v) { return MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y)); }

        // Lets the front of a beam fly to its end; there it stays. 828A2BF8
        void Fly(const Rules& r, Particle& p, ParticleBeam& b, float seconds, float near)
        {
            if (const float speed = Field<float>(r.m, r.type, u"Speed"); speed != 0.0f && !b.arrived)
            {
                if (p.place.x == b.target.x && p.place.y == b.target.y && p.place.z == b.target.z)
                    return;
                Vector way = b.target - p.place;
                way.Normalize(kTiny);
                const Vector next = way * speed * seconds + p.place, left = next - b.target;
                if (!(std::fabs(left.x) < near && std::fabs(left.y) < near && std::fabs(left.z) < near))
                {
                    p.place = next;
                    return;
                }
            }
            p.place = b.target;
            b.arrived = true;
        }

        // How many parts of the beam can be seen, and how much of the one after them.
        int32_t Divide(const Rules& r, Particle& p, ParticleBeam& b, float length, int32_t parts)
        {
            const auto whole = [](float v) { return WholeNumber(float(Floor(double(v)))); };
            if (!r.HasNoise())
            {
                const float flown = b.arrived ? 0.0f : std::sqrt(SquareZxy(p.place - b.source));
                b.step = length / float(parts);
                if (b.arrived || flown > length)
                {
                    if (!b.arrived)
                        p.place = b.target, b.arrived = true;
                    b.steps = parts, b.part = 0.0f;
                }
                else
                {
                    b.steps = whole(flown / length * float(parts));
                    b.part = LessMul(float(b.steps), b.step, flown) / b.step;
                }
                return b.steps;
            }

            ScriptObject& noise = *r.e.beams.noise;
            int32_t count = b.most_noise;
            const float each = Field<float>(r.m, noise, u"FrequencyDistance");
            if (each > 0.0f)
                count = std::min(count, WholeNumber(length / each));
            b.step = length / float(count + 1);
            if (b.arrived)
                b.steps = count, b.part = 0.0f;
            else
            {
                const float flown = std::sqrt(SquareZxy(p.place - b.source));
                b.steps = std::min(whole(flown / length * float(count + 1)), count);
                const float done = b.step * float(b.steps);
                b.part = b.steps == count ? (flown - done) / (length - done) : LessMul(float(b.steps), b.step, flown) / b.step;
            }
            if (Field<bool>(r.m, noise, u"bApplyNoiseScale"))
            {
                float scale = 1.0f;
                if (each > 0.0f)
                    scale = NumberAt(r.m, r.state, Inside(r.m, noise, u"NoiseScale"), float(count) / float(b.most_noise), nullptr);
                b.noise_scale = b.arrived ? scale : 1.0f; // one that still flies: found and then forgotten, as in the original
            }
            return parts;
        }

        void Bend(const Rules& r, ParticleBeam& b, int32_t parts)
        {
            const auto ends = [&](const Vector& way, float strength) {
                const bool none = std::fabs(way.x) < kNearlyNothing && std::fabs(way.y) < kNearlyNothing && std::fabs(way.z) < kNearlyNothing;
                return (none ? r.Ahead() : way) * strength;
            };
            const Vector leave = ends(b.source_way, b.source_strength), arrive = ends(b.target_way, b.target_strength);
            const float step = 1.0f / float(b.points.size());
            for (int32_t i = 0; i < parts; i++)
                b.points.at(size_t(i)) = Between<Vector>({ 0.0f, b.source, {}, leave, 1 }, { 1.0f, b.target, arrive, {}, 1 }, 1.0f, true, float(i + 1) * step);
        }

        void GoOn(const Rules& r, Particle& p, float seconds, float near) // 828A2438
        {
            ParticleBeam& b = *p.beam;
            WithoutRules(r, p, b, false);
            const int32_t points = Field<int32_t>(r.m, r.type, u"InterpolationPoints");
            Fly(r, p, b, seconds, near);
            b.way = b.target - b.source;
            const float squared = SquareYxz(b.way), length = std::sqrt(squared);
            if (squared > kTiny)
                b.way = b.way * float(1.0 / std::sqrt(double(squared)));
            b.bends = Divide(r, p, b, length, points ? points : 1);
            if (points > 0)
                Bend(r, b, b.bends);
            else
                b.bends = 0;
            if (r.HasNoise())
            {
                const int32_t each = r.Sections();
                b.triangles = b.steps * each * 2;
                if (b.arrived)
                    b.triangles += each * 2;
                else if (points > 0 && double(b.part) > 1.0e-4)
                    b.triangles += WholeNumber(float(Floor(double(float(each) * b.part)))) * 2;
            }
            else
                b.triangles = points > 0 ? b.steps * 2 : 2;
        }

        // Every particle that is not frozen, from the last to the first
        template <typename F> void Each(Emitter& e, const F& what)
        {
            for (size_t i = e.particles.size(); i-- > 0;)
                if (!(e.particles[i].flags & Particle::kFrozen))
                    what(e.particles[i], i);
        }

        void TakeOut(ScriptMachine& m, ScriptObject& detail, const char16_t* name, const ScriptObject* rule)
        {
            ScriptArray& list = Field<ScriptArray>(m, detail, name);
            for (int32_t i = 0; i < list.count; i++)
                if (ObjectIn(m, detail, name, i) == rule)
                    return RemoveFromArray(ElementOf(m, detail, name), list, i, 1);
        }
    }

    void PrepareBeams(ScriptMachine& m, Emitter& e) // 82865CC8
    {
        ScriptObject& finest = *ObjectIn(m, *e.rules, u"LODLevels", 0);
        e.beams = {};
        ScriptObject& type = *Field<ScriptObject*>(m, finest, u"TypeDataModule");
        e.beams.type = &type;
        if (ScriptObject* required = Field<ScriptObject*>(m, finest, u"RequiredModule"))
            Field<bool>(m, *required, u"bUseLocalSpace") = false;
        if (int32_t& most = Field<int32_t>(m, type, u"MaxBeamCount"); !most)
            most = 1;
        e.beams.most = Field<int32_t>(m, type, u"MaxBeamCount");
        e.beams.method = Field<uint8_t>(m, type, u"BeamMethod");
    }

    // The rules of beams come before all others, so they leave the lists of those. 828678C8, 82867BE8
    void FindBeamRules(ScriptMachine& m, Emitter& e)
    {
        const auto is = [&](ScriptObject& rule, const char16_t* name) { return m.Program().IsA(m.Use(&rule)->type->id, m.Program().Find(name)); };
        EmitterBeams& b = e.beams;
        b.rules.clear();
        for (int32_t level = 0; ScriptObject* detail = ObjectIn(m, *e.rules, u"LODLevels", level); level++)
        {
            BeamRules& found = b.rules.emplace_back();
            found.type = Field<ScriptObject*>(m, *detail, u"TypeDataModule");
            for (int32_t i = 0; ScriptObject* rule = ObjectIn(m, *detail, u"Modules", i); i++)
            {
                ScriptObject** to = nullptr;
                if (is(*rule, u"Engine.ParticleModuleBeamModifier"))
                {
                    const auto changes = [&](const char16_t* options) { return Inside(m, *rule, options).Get<bool>(u"bModify"); };
                    const uint8_t which = Field<uint8_t>(m, *rule, u"ModifierType");
                    if (which > 1 || !(changes(u"PositionOptions") || changes(u"TangentOptions") || changes(u"StrengthOptions")))
                        continue;
                    (which ? found.target_change : found.source_change) = rule; // the last one counts
                }
                else if (!Field<bool>(m, *rule, u"bEnabled"))
                    continue;
                else if (is(*rule, u"Engine.ParticleModuleBeamSource"))
                    to = &found.source;
                else if (is(*rule, u"Engine.ParticleModuleBeamTarget"))
                    to = &found.target;
                else if (is(*rule, u"Engine.ParticleModuleBeamNoise"))
                    to = &found.noise;
                else
                    continue;
                if (to && !*to)
                    *to = rule;
                TakeOut(m, *detail, u"UpdateModules", rule);
                TakeOut(m, *detail, u"SpawnModules", rule);
            }
        }
        if (!b.rules.empty())
            static_cast<BeamRules&>(b) = b.rules[0];
    }

    void ChooseBeamRules(Emitter& e, int32_t level) { static_cast<BeamRules&>(e.beams) = e.beams.rules.at(size_t(level)); } // 82866618

    void MakeBeam(ScriptMachine& m, EngineState& state, Emitter& e, Particle& p, bool thrown) // in 828671B8
    {
        const Rules r{ m, state, e };
        EmitterBeams& b = e.beams;
        const size_t i = e.particles.size();
        p.beam.emplace();
        MakeRoomInBeam(r, *p.beam);
        const bool own = !thrown; // the rules of beams are only asked for those that the emitter itself spawns, not in 8286CA78
        if (own && IsEnabled(m, b.source)) // 828A4BE0
        {
            FindSource(r, *b.source, p, i, true);
            p.place = p.beam->source;
        }
        if (own && IsEnabled(m, b.source_change))
            FindChange(r, *b.source_change, p.beam->source_change, true);
        if (own && IsEnabled(m, b.target))
            FindTarget(r, *b.target, p, i, true);
        if (own && IsEnabled(m, b.target_change))
            FindChange(r, *b.target_change, p.beam->target_change, true);
        if (own && IsEnabled(m, b.noise))
            MakeNoise(r, *p.beam);
        WithoutRules(r, p, *p.beam, true); // 828A1C18
        MakeTaper(r, *p.beam);
    }

    void GoOnWithBeams(ScriptMachine& m, EngineState& state, Emitter& e, float seconds) // 82866440
    {
        const Rules r{ m, state, e };
        EmitterBeams& b = e.beams;
        const auto all_locked = [&](ScriptObject& rule, std::initializer_list<const char16_t*> locks) {
            return std::all_of(locks.begin(), locks.end(), [&](const char16_t* lock) { return Field<bool>(m, rule, lock); });
        };
        if (IsEnabled(m, b.source) && !all_locked(*b.source, { u"bLockSource", u"bLockSourceTangent", u"bLockSourceStength" })) // 828A4D40
            Each(e, [&](Particle& p, size_t i) { FindSource(r, *b.source, p, i, false); });
        if (IsEnabled(m, b.source_change))
            Each(e, [&](Particle& p, size_t) { FindChange(r, *b.source_change, p.beam->source_change, false); });
        if (IsEnabled(m, b.target) && !all_locked(*b.target, { u"bLockTarget", u"bLockTargetTangent", u"bLockTargetStength" })) // 828A57C0
            Each(e, [&](Particle& p, size_t i) { FindTarget(r, *b.target, p, i, false); });
        if (IsEnabled(m, b.target_change))
            Each(e, [&](Particle& p, size_t) { FindChange(r, *b.target_change, p.beam->target_change, false); });
        if (IsEnabled(m, b.noise))
            Each(e, [&](Particle& p, size_t) { GoOnWithNoise(r, *p.beam, seconds); });
        const float near = b.target ? Field<float>(m, *b.target, u"LockRadius") : 1.0f;
        Each(e, [&](Particle& p, size_t) { GoOn(r, p, seconds, near); });
    }

    void MoveBeams(ScriptMachine& m, EngineState& state, Emitter& e, const Vector& scale, float seconds) // 82866698
    {
        const Rules r{ m, state, e };
        float low = 0.0f, high = 0.0f;
        if (e.beams.noise)
        {
            const Members raw = Inside(m, *e.beams.noise, u"NoiseRange");
            const ScriptArray& table = raw.Get<ScriptArray>(u"LookupTable");
            if (!table.count)
                throw NotWritten("how far a beam may tremble");
            const float* ends = reinterpret_cast<const float*>(table.data);
            low = ends[0], high = table.count > 1 ? ends[1] : ends[0];
        }
        e.bounds = {};
        e.bounds.Add(r.Origin());
        const auto add = [&](const Vector& v) {
            e.bounds.Add(v);
            e.bounds.Add(v + Vector{ low, low, low });
            e.bounds.Add(v + Vector{ high, high, high });
        };
        float wide = 1.0f;
        for (Particle& p : e.particles)
        {
            p.old_place = p.place;
            p.place = p.velocity * seconds + p.place;
            add(p.place), add(p.beam->source), add(p.beam->target);
            p.turned = float(std::fmod(double(MulAdd(p.spin, seconds, p.turned)), 0x1.921fb6p+2));
            const Vector size = p.size * scale;
            wide = Larger(wide, Larger(Larger(std::fabs(size.x), std::fabs(size.y)), std::fabs(size.z)));
        }
        const Vector all{ wide, wide, wide };
        e.bounds.low = e.bounds.low - all, e.bounds.high = e.bounds.high + all;
    }
}
