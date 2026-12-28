#pragma once
// Curves: values at times, and how to come from one to the next.

#include "fields.h"
#include "scalar_math.h"

#include <array>
#include <bit>

namespace Native
{
    // The entries of a list of plain structures, as the structure here that has the same members.
    template <typename T> struct Entries
    {
        const T* data = nullptr;
        int32_t count = 0;
        const T& operator[](int32_t i) const { return data[i]; }
        const T& Last() const { return data[count - 1]; }
    };
    template <typename T> Entries<T> EntriesOf(const ObjectVariable& list, const std::byte* at)
    {
        if (list.type != VariableType::Array || list.element->element_size != sizeof(T))
            throw NotWritten("a track with other keys");
        const auto& a = *reinterpret_cast<const ScriptArray*>(at);
        return { reinterpret_cast<const T*>(a.data), a.count };
    }
    template <typename T> Entries<T> Keys(ScriptMachine& m, ScriptObject& track, const char16_t* list)
    {
        const ScriptArray& a = Field<ScriptArray>(m, track, list);
        if (ElementOf(m, track, list).element_size != sizeof(T))
            throw NotWritten("a track with other keys");
        return { reinterpret_cast<const T*>(a.data), a.count };
    }

    // Curves: values at times, and how to come from one to the next.
    template <typename T> struct CurvePoint
    {
        float time;
        T value, arrive, leave;
        uint8_t mode;
    };
    constexpr uint8_t kLinear = 0, kConstant = 2; // of EInterpCurveMode; the others are curves
    constexpr uint8_t kTangentsAreWhole = 2;      // of EInterpMethodType: they do not depend on the time between two points

    template <typename T> struct Curve
    {
        Entries<CurvePoint<T>> points;
        bool whole = false;
    };
    template <typename T> Curve<T> CurveOf(ScriptMachine& m, ScriptObject& track, const char16_t* name)
    {
        const Members c = Inside(m, track, name);
        const ObjectVariable& points = *c.Type().by_name.at({ m.World().Names().Index(u"Points"), 0 });
        return { EntriesOf<CurvePoint<T>>(points, c.Data() + points.offset), c.Get<uint8_t>(u"InterpMethod") == kTangentsAreWhole };
    }

    inline float Between(const CurvePoint<float>& a, const CurvePoint<float>& b, float gap, bool whole, float t) // 82341140
    {
        if (a.mode == kLinear)
            return MulAdd(b.value - a.value, t, a.value);
        const float t2 = t * t, t3 = t2 * t, three = t2 * 3.0f;
        const float leave = MulAdd(t2, -2.0f, t3) + t, from = MulSub(t3, 2.0f, three) + 1.0f, arrive = t3 - t2, to = MulAdd(t3, -2.0f, three);
        if (whole)
            return MulAdd(arrive, b.arrive, MulAdd(to, b.value, MulAdd(leave, a.leave, from * a.value)));
        return MulAdd(to, b.value, MulAdd(from, a.value, MulAdd(leave, a.leave * gap, arrive * (b.arrive * gap))));
    }

    // Any other value is a row of numbers, and each is found by itself. 823412F8, 82342EE0; of two numbers 82342FD8, of two vectors 82583230
    template <typename T> T Between(const CurvePoint<T>& a, const CurvePoint<T>& b, float gap, bool whole, float t)
    {
        using Numbers = std::array<float, sizeof(T) / sizeof(float)>;
        const auto av = std::bit_cast<Numbers>(a.value), bv = std::bit_cast<Numbers>(b.value), al = std::bit_cast<Numbers>(a.leave), ba = std::bit_cast<Numbers>(b.arrive);
        Numbers result;
        if (a.mode == kLinear)
        {
            for (size_t i = 0; i < result.size(); i++)
                result[i] = av[i] + (bv[i] - av[i]) * t;
            return std::bit_cast<T>(result);
        }
        const float t2 = t * t, t3 = t2 * t, three = t2 * 3.0f;
        const float leave = MulAdd(t2, -2.0f, t3) + t, from = MulSub(t3, 2.0f, three) + 1.0f, arrive = t3 - t2, to = MulAdd(t3, -2.0f, three);
        for (size_t i = 0; i < result.size(); i++)
        {
            const float out = whole ? al[i] : al[i] * gap, in = whole ? ba[i] : ba[i] * gap;
            result[i] = ((av[i] * from + out * leave) + in * arrive) + bv[i] * to;
        }
        return std::bit_cast<T>(result);
    }

    template <typename T> T At(const Curve<T>& curve, float time, const T& otherwise)
    {
        const auto& p = curve.points;
        if (p.count == 0)
            return otherwise;
        if (p.count < 2 || time <= p[0].time)
            return p[0].value;
        if (!(time < p.Last().time))
            return p.Last().value;
        int32_t i = 1;
        while (!(time < p[i].time))
            i++;
        const float gap = p[i].time - p[i - 1].time;
        if (gap <= 0.0f || p[i - 1].mode == kConstant)
            return p[i - 1].value;
        return Between(p[i - 1], p[i], gap, curve.whole, (time - p[i - 1].time) / gap);
    }
}
