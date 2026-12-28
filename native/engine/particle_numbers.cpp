#include "particle_numbers.h"

#include "curves.h"
#include "particles.h"
#include "scalar_math.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    namespace
    {
        // Of EDistributionVectorLockFlags: which numbers of a vector are the same.
        enum Lock : uint8_t { kFree, kXY, kXZ, kYZ, kAll };
        // Of EDistributionVectorMirrorFlags: the first vector's number is the second one's, or that with the other sign.
        enum Mirror : uint8_t { kSame, kDifferent, kOpposite };
        // Of DistributionParamMode
        enum ParameterMode : uint8_t { kScaled, kScaledSize, kDirect };

        void Fasten(Vector& v, uint8_t lock)
        {
            if (lock == kXY || lock == kAll)
                v.y = v.x;
            if (lock == kXZ || lock == kAll)
                v.z = v.x;
            if (lock == kYZ)
                v.z = v.y;
        }

        // How far between two vectors, each number with its own draw unless they are fastened to one another.
        Vector DrawEach(EngineState& state, uint8_t lock)
        {
            Vector r;
            r.x = NextFraction(state.light_seed);
            if (lock == kAll)
                return { r.x, r.x, r.x };
            if (lock == kXY)
            {
                r.y = r.x, r.z = NextFraction(state.light_seed);
                return r;
            }
            r.y = NextFraction(state.light_seed);
            r.z = lock == kXZ ? r.x : lock == kYZ ? r.y : NextFraction(state.light_seed);
            return r;
        }
        Vector Mix(const Vector& r, const Vector& one, const Vector& zero)
        {
            return { MulAdd(r.x, one.x - zero.x, zero.x), MulAdd(r.y, one.y - zero.y, zero.y), MulAdd(r.z, one.z - zero.z, zero.z) };
        }

        // What a curve was turned into when the game was made: numbers at even distances in time, after the least and the greatest one.
        class Table
        {
        public:
            Table(const Members& raw, float time)
            {
                const ScriptArray& list = raw.Get<ScriptArray>(u"LookupTable");
                const int32_t each = raw.Get<uint8_t>(u"LookupTableChunkSize");
                const float x = (time - raw.Get<float>(u"LookupTableStartTime")) * raw.Get<float>(u"LookupTableTimeScale"), from = x >= 0.0f ? x : 0.0f;
                const int32_t i = WholeNumber(from), last = list.count - each;
                m_t = from - float(i);
                const int32_t a = std::min(each * i + 2, last), b = std::min(each * i + 2 + each, last);
                if (a < 0 || b < 0)
                    throw ScriptError("a table without numbers");
                m_a = reinterpret_cast<const float*>(list.data) + a, m_b = reinterpret_cast<const float*>(list.data) + b;
                m_count = each;
            }
            float operator[](int32_t i) const
            {
                if (i >= m_count)
                    throw ScriptError("a table with fewer numbers");
                return MulAdd(m_b[i] - m_a[i], m_t, m_a[i]);
            }
            Vector Three(int32_t i) const { return { (*this)[i], (*this)[i + 1], (*this)[i + 2] }; }

        private:
            const float *m_a, *m_b;
            int32_t m_count;
            float m_t;
        };

        // A number that a script gave this effect under a name. 828C5B80
        const EffectParameter* Given(ScriptMachine& m, ScriptObject& distribution, ScriptObject* component, EffectParameter::Kind kind, EffectParameter& found)
        {
            return component && FindParameter(m, *component, Field<ScriptName>(m, distribution, u"ParameterName"), kind, found) ? &found : nullptr;
        }

        float Scaled(float value, uint8_t mode, float low, float high, float to_low, float to_high, bool two_steps)
        {
            if (mode == kDirect)
                return value;
            if (mode == kScaledSize)
                value = std::fabs(value);
            const float slope = high > low ? (to_high - to_low) / (high - low) : 0.0f;
            const float inside = value < low ? low : value < high ? value : high;
            return two_steps ? to_low + (inside - low) * slope : MulAdd(inside - low, slope, to_low);
        }

        struct Pair
        {
            float low = 0, high = 0;
        };
        struct TwoVectors
        {
            Vector low, high;
        };

        float FromObject(ScriptMachine& m, EngineState& state, ScriptObject& d, float time, ScriptObject* component) // function 292
        {
            switch (KindAmong(m, state, d, { u"Engine.DistributionFloatConstant", u"Engine.DistributionFloatUniform", u"Engine.DistributionFloatConstantCurve", u"Engine.DistributionFloatUniformCurve", u"Engine.DistributionFloatParticleParameter" }))
            {
            case 0:
                return Field<float>(m, d, u"Constant");
            case 1:
            {
                const float high = Field<float>(m, d, u"Max");
                return MulAdd(NextFraction(state.light_seed), Field<float>(m, d, u"Min") - high, high);
            }
            case 2:
                return At(CurveOf<float>(m, d, u"ConstantCurve"), time, 0.0f);
            case 3:
            {
                const Pair p = At(CurveOf<Pair>(m, d, u"ConstantCurve"), time, Pair{});
                return MulAdd(NextFraction(state.light_seed), p.high - p.low, p.low);
            }
            case 4: // 82559138
            {
                EffectParameter found;
                const float value = Given(m, d, component, EffectParameter::Kind::Number, found) ? found.number : Field<float>(m, d, u"Constant");
                return Scaled(value, Field<uint8_t>(m, d, u"ParamMode"), Field<float>(m, d, u"MinInput"), Field<float>(m, d, u"MaxInput"), Field<float>(m, d, u"MinOutput"), Field<float>(m, d, u"MaxOutput"), false);
            }
            default:
                throw NotWritten("a number of particles that comes from somewhere else");
            }
        }

        Vector VectorFromObject(ScriptMachine& m, EngineState& state, ScriptObject& d, float time, ScriptObject* component) // function 292
        {
            switch (KindAmong(m, state, d, { u"Engine.DistributionVectorConstant", u"Engine.DistributionVectorUniform", u"Engine.DistributionVectorConstantCurve", u"Engine.DistributionVectorUniformCurve", u"Engine.DistributionVectorParticleParameter" }))
            {
            case 0: // 825560E0
            {
                Vector v = Field<Vector>(m, d, u"Constant");
                Fasten(v, Field<uint8_t>(m, d, u"LockedAxes"));
                return v;
            }
            case 1: // 82556F08
            {
                const Vector high = Field<Vector>(m, d, u"Max");
                Vector low = Field<Vector>(m, d, u"Min");
                const uint8_t* mirror = &Field<uint8_t>(m, d, u"MirrorFlags"); // three of them
                for (int i = 0; i < 3; i++)
                {
                    constexpr float Vector::* kEach[] = { &Vector::x, &Vector::y, &Vector::z };
                    if (mirror[i] != kDifferent)
                        low.*kEach[i] = mirror[i] == kSame ? high.*kEach[i] : mirror[i] == kOpposite ? -(high.*kEach[i]) : low.*kEach[i];
                }
                const uint8_t lock = Field<uint8_t>(m, d, u"LockedAxes");
                if (Field<bool>(m, d, u"bUseExtremes"))
                {
                    Vector v = NextFraction(state.light_seed) > 0.5f ? high : low;
                    Fasten(v, lock);
                    return v;
                }
                Vector v = Mix(DrawEach(state, lock), low, high);
                Fasten(v, lock);
                return v;
            }
            case 2: // 82556420
            {
                Vector v = At(CurveOf<Vector>(m, d, u"ConstantCurve"), time, Vector{});
                Fasten(v, Field<uint8_t>(m, d, u"LockedAxes"));
                return v;
            }
            case 3: // 82557DE0
            {
                TwoVectors v = At(CurveOf<TwoVectors>(m, d, u"ConstantCurve"), time, TwoVectors{});
                const bool ends = Field<bool>(m, d, u"bUseExtremes"), first = ends && NextFraction(state.light_seed) > 0.5f;
                const uint8_t* mirror = &Field<uint8_t>(m, d, u"MirrorFlags"); // three of them, 82558E08
                for (int i = 0; i < 3; i++)
                {
                    constexpr float Vector::* kEach[] = { &Vector::x, &Vector::y, &Vector::z };
                    if (mirror[i] == kSame || mirror[i] == kOpposite)
                        v.high.*kEach[i] = mirror[i] == kSame ? v.low.*kEach[i] : -(v.low.*kEach[i]);
                }
                const uint8_t lock = Field<uint8_t>(m, d, u"LockedAxes");
                Fasten(v.low, lock), Fasten(v.high, lock);
                if (ends)
                    return first ? v.low : v.high;
                Vector r;
                r.z = NextFraction(state.light_seed), r.y = NextFraction(state.light_seed), r.x = NextFraction(state.light_seed);
                return Mix(r, v.high, v.low);
            }
            case 4: // 82559210
            {
                EffectParameter found;
                Vector v = Field<Vector>(m, d, u"Constant");
                if (Given(m, d, component, EffectParameter::Kind::Vector, found))
                    v = found.vector;
                else if (Given(m, d, component, EffectParameter::Kind::Number, found))
                    v = { found.number, found.number, found.number };
                const uint8_t* modes = &Field<uint8_t>(m, d, u"ParamModes"); // three of them
                const Vector low = Field<Vector>(m, d, u"MinInput"), high = Field<Vector>(m, d, u"MaxInput"), to_low = Field<Vector>(m, d, u"MinOutput"), to_high = Field<Vector>(m, d, u"MaxOutput");
                return { Scaled(v.x, modes[0], low.x, high.x, to_low.x, to_high.x, true), Scaled(v.y, modes[1], low.y, high.y, to_low.y, to_high.y, true), Scaled(v.z, modes[2], low.z, high.z, to_low.z, to_high.z, true) };
            }
            default:
                throw NotWritten("a vector of particles that comes from somewhere else");
            }
        }

        enum Operation : uint8_t { kNothing, kOne, kBetweenTwo, kOneOfTwo }; // of ERawDistributionOperation
        constexpr uint8_t kLocks = 0x80, kWhichLock = 7;                      // in `Type`: the vectors of the table are fastened, as the bits below say
    }

    int KindAmong(ScriptMachine& m, EngineState& state, ScriptObject& o, std::initializer_list<const char16_t*> classes)
    {
        auto& kinds = ParticlesOf(state).kinds;
        const ObjectType* type = m.Use(&o)->type;
        if (const auto it = kinds.find(type); it != kinds.end())
            return it->second;
        int kind = 0;
        for (const char16_t* name : classes)
        {
            if (const DefinitionId id = m.Program().Find(name); id && id == type->id)
                return kinds[type] = kind;
            kind++;
        }
        return kinds[type] = -1;
    }

    float NumberAt(ScriptMachine& m, EngineState& state, const Members& raw, float time, ScriptObject* component)
    {
        if (ScriptObject* object = raw.Get<ScriptObject*>(u"Distribution"))
            return FromObject(m, state, *object, time, component);
        switch (raw.Get<uint8_t>(u"Op"))
        {
        case kOne: // 8230DB10
            return Table(raw, time)[0];
        case kBetweenTwo: // 82301E88
        {
            const Table table(raw, time);
            const float low = table[0], high = table[1];
            return MulAdd(NextFraction(state.light_seed), high - low, low);
        }
        case kOneOfTwo: // 82301CB8
        {
            const Table table(raw, time);
            return table[NextFraction(state.light_seed) > 0.5f ? 1 : 0];
        }
        default:
            return 0.0f;
        }
    }

    Vector VectorAt(ScriptMachine& m, EngineState& state, const Members& raw, float time, ScriptObject* component)
    {
        if (ScriptObject* object = raw.Get<ScriptObject*>(u"Distribution"))
            return VectorFromObject(m, state, *object, time, component);
        switch (raw.Get<uint8_t>(u"Op"))
        {
        case kOne: // 8230D9D8
            return Table(raw, time).Three(0);
        case kBetweenTwo: // 82301F48
        {
            const Table table(raw, time);
            Vector low = table.Three(0);
            const Vector high = table.Three(3);
            const uint8_t type = raw.Get<uint8_t>(u"Type"), lock = type & kWhichLock;
            if (type & kLocks)
            {
                Fasten(low, lock);
                return Mix(DrawEach(state, kFree), high, low);
            }
            const Vector r = DrawEach(state, lock);
            Vector v = Mix(r, high, low);
            Fasten(v, lock);
            return v;
        }
        case kOneOfTwo: // 82301D80
        {
            const Table table(raw, time);
            return table.Three(NextFraction(state.light_seed) > 0.5f ? 3 : 0);
        }
        default: // the original leaves it as it is
            return {};
        }
    }
}
