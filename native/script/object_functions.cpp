// The functions of Core.Object that script code calls: operators, maths and text. Each does what the original's
// UObject::exec function of the same name does, in the same order of operations, since the last digits depend on it.
// A multiply-add rounds twice, as in the reference build (docs/phase8-baseline.md).

#include "machine.h"
#include "scalar_math.h"
#include "vector_math.h"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace Native
{
    namespace
    {
        constexpr float kSmall = 0x1.5798eep-27f; // 1e-8: shorter squared lengths count as nothing
        constexpr int32_t kNotFound = -1;

        int32_t Wrap(uint32_t v) { return int32_t(v); }
        int32_t Plus(int32_t a, int32_t b) { return Wrap(uint32_t(a) + uint32_t(b)); }
        int32_t Minus(int32_t a, int32_t b) { return Wrap(uint32_t(a) - uint32_t(b)); }

        Vector Scaled(const Vector& v, float f) { return { v.x * f, v.y * f, v.z * f }; }
        Vector Plus(const Vector& a, const Vector& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
        Rotator Plus(const Rotator& a, const Rotator& b) { return { Plus(a.pitch, b.pitch), Plus(a.yaw, b.yaw), Plus(a.roll, b.roll) }; }
        Rotator Minus(const Rotator& a, const Rotator& b) { return { Minus(a.pitch, b.pitch), Minus(a.yaw, b.yaw), Minus(a.roll, b.roll) }; }

        struct alignas(16) Quaternion
        {
            float x = 0, y = 0, z = 0, w = 0;
        };

        // The direction, or nothing for a vector that is too short. `square` is its squared length.
        Vector Direction(const Vector& v, float square)
        {
            if (square == 1.0f)
                return v;
            if (square < kSmall)
                return {};
            return Scaled(v, float(1.0 / std::sqrt(double(square))));
        }

        // sub_823438B8: each angle within half a turn of 0.
        int32_t Shortest(int32_t angle)
        {
            const int32_t a = angle & 0xFFFF;
            return a > 0x7FFF ? a - 0x10000 : a;
        }
        Rotator Shortest(const Rotator& r) { return { Shortest(r.pitch), Shortest(r.yaw), Shortest(r.roll) }; }

        Matrix Axes(const Rotator& r) { return Matrix::FromRotationAndOrigin(r, {}); }

        // sub_82343478
        Matrix ToMatrix(const Quaternion& q)
        {
            const float x2 = q.x * 2.0f, y2 = q.y * 2.0f, z2 = q.z * 2.0f;
            const float xx = q.x * x2, xy = q.x * y2, xz = q.x * z2, yy = q.y * y2, yz = q.y * z2, zz = q.z * z2;
            const float wx = q.w * x2, wy = q.w * y2, wz = q.w * z2;
            Matrix m;
            m.m[0] = { 1.0f - (zz + yy), wz + xy, xz - wy, 0.0f };
            m.m[1] = { xy - wz, 1.0f - (zz + xx), wx + yz, 0.0f };
            m.m[2] = { wy + xz, yz - wx, 1.0f - (yy + xx), 0.0f };
            m.m[3] = { 0.0f, 0.0f, 0.0f, 1.0f };
            return m;
        }

        // UObject::execQuatFromRotator, 82339210
        Quaternion ToQuaternion(const Matrix& a)
        {
            const auto& m = a.m;
            bool nothing = true;
            for (int i = 0; i < 9; i++)
                nothing = nothing && std::fabs(m[size_t(i) / 3][size_t(i) % 3]) < 0x1.a36e2ep-14f;
            if (nothing)
                return { 0, 0, 0, 1 };
            const float trace = (m[2][2] + m[1][1]) + m[0][0];
            std::array<float, 4> q{};
            if (trace > 0.0f)
            {
                const float inverse = float(1.0 / std::sqrt(double(trace + 1.0f)));
                const float s = inverse * 0.5f;
                q = { (m[1][2] - m[2][1]) * s, (m[2][0] - m[0][2]) * s, (m[0][1] - m[1][0]) * s, (1.0f / inverse) * 0.5f };
            }
            else
            {
                size_t i = m[1][1] > m[0][0] ? 1 : 0;
                if (m[2][2] > m[i][i])
                    i = 2;
                const size_t j = (i + 1) % 3, k = (j + 1) % 3;
                const float inverse = float(1.0 / std::sqrt(double(((m[i][i] - m[j][j]) - m[k][k]) + 1.0f)));
                const float s = inverse * 0.5f;
                q[i] = (1.0f / inverse) * 0.5f;
                q[3] = (m[j][k] - m[k][j]) * s;
                q[j] = (m[i][j] + m[j][i]) * s;
                q[k] = (m[i][k] + m[k][i]) * s;
            }
            return { q[0], q[1], q[2], q[3] };
        }

        // Text. sub_8230CD50 and sub_8230CBA8: the letters of Windows' western code page.
        char16_t Capital(char16_t c)
        {
            if (c == 156)
                return 140;
            if (c == 255)
                return 159;
            if (c == 240 || c == 247 || c == 208 || c == 223)
                return c;
            return (c >= u'a' && c <= u'z') || (c > 223 && c < 255) ? char16_t(c - 32) : c;
        }
        char16_t Small(char16_t c)
        {
            if (c == 140)
                return 156;
            if (c == 159)
                return 255;
            if (c == 208 || c == 223)
                return c;
            return (c >= u'A' && c <= u'Z') || (c >= 192 && c < 223) ? char16_t(c + 32) : c;
        }
        std::u16string Capitals(std::u16string s)
        {
            std::transform(s.begin(), s.end(), s.begin(), Capital);
            return s;
        }

        std::u16string First(const std::u16string& s, int32_t count) { return s.substr(0, size_t(std::clamp<int64_t>(count, 0, int64_t(s.size())))); }
        // sub_8230D750: without signs, so that a negative start is past the end.
        std::u16string Middle(const std::u16string& s, int32_t start, int32_t count)
        {
            const uint32_t size = uint32_t(s.size()), from = std::min(uint32_t(start), size);
            const uint32_t to = std::clamp(uint32_t(start) + uint32_t(count), from, size);
            return s.substr(from, to - from);
        }

        // sub_8230CE48
        int32_t Find(const std::u16string& text, const std::u16string& what, bool from_right, bool any_case, int32_t start)
        {
            const int32_t size = int32_t(text.size());
            if (any_case && !what.empty())
                return Find(Capitals(text), Capitals(what), from_right, false, start);
            if (!from_right)
            {
                if (size == 0 && start >= 0)
                    return kNotFound; // 8230CEC8: the search begins one character before the text, at a zero
                if (any_case)
                    return kNotFound; // nothing cannot be found without regard to capitals
                const size_t at = text.find(what, start == -1 ? 0 : size_t(std::clamp(start, 0, std::max(size - 1, 0))));
                return at == std::u16string::npos ? kNotFound : int32_t(at);
            }
            for (int32_t i = (start == -1 ? size : start) - std::max(int32_t(what.size()), 1); i >= 0; i--)
                if (what.empty() || (i <= size && text.compare(size_t(i), what.size(), what) == 0))
                    return i;
            return kNotFound;
        }

        void NeedsText(const std::u16string& what)
        {
            if (what.empty())
                throw ScriptError("a search for nothing, which never ends in the original");
        }

        // The original's comparison: -1, 0 or 1 by the characters' numbers (sub_82FE5368).
        int Order(const std::u16string& a, const std::u16string& b) { return a.compare(b); }

        // A class or one of its parents has the name.
        bool HasClass(NativeCall& call, ScriptName name)
        {
            for (const ObjectType* t = call.self->type; t; t = t->parent)
            {
                const auto& package = call.machine.Program().PackageAt(t->id.package);
                if (call.machine.World().Name(t->id.package, package.Exports()[size_t(t->id.object) - 1].name) == name)
                    return true;
            }
            return false;
        }

        // UObject::GetPathName, 8236AE28: a dot between the names, and a colon where the inside of an object begins.
        std::u16string FullPath(ScriptMachine& machine, const ScriptObject* object)
        {
            if (!object)
                return u"None";
            std::vector<std::u16string> names;
            for (size_t from = 0;;)
            {
                const size_t dot = object->path.find(u'.', from);
                NameTable& table = machine.World().Names();
                names.push_back(table.Text({ table.Index(object->path.substr(from, dot - from)), 0 }));
                if (dot == std::u16string::npos)
                    break;
                from = dot + 1;
            }
            if (names.size() < 3)
                return names.size() == 1 ? names[0] : names[0] + u"." + names[1];
            if (!object->stored)
                throw NotWritten("the path of an object that no package has");
            std::vector<bool> is_package(names.size(), false);
            is_package[0] = true;
            const Package& package = machine.Program().PackageAt(object->stored.package);
            ObjectReference at = object->stored.object;
            for (size_t i = names.size(); i-- > 1 && at > 0; at = package.Exports()[size_t(at) - 1].outer)
                is_package[i] = package.ClassName(package.Exports()[size_t(at) - 1]) == u"Package";
            std::u16string path = names[0];
            for (size_t i = 1; i < names.size(); i++)
                path += (i >= 2 && !is_package[i - 1] && is_package[i - 2] ? u":" : u".") + names[i];
            return path;
        }

        // Registers a function that is written as an ordinary one: a parameter by reference is one that the script gets back.
        class Registrar
        {
        public:
            explicit Registrar(ScriptMachine& machine) : m_machine(machine) {}

            template <typename F> void operator()(const char* name, F f)
            {
                Add(name, f, &F::operator());
            }

        private:
            template <typename F, typename R, typename... P> void Add(const char* name, F f, R (F::*)(P...) const)
            {
                m_machine.Register(u"Core.Object." + WideText(name), [f](NativeCall& call) { Run<R, P...>(call, f, std::index_sequence_for<P...>()); });
            }
            template <typename R, typename... P, typename F, size_t... I> static void Run(NativeCall& call, const F& f, std::index_sequence<I...>)
            {
                if (call.function.parameters.size() != sizeof...(P) - 1)
                    throw ScriptError("a function of the engine with other parameters than its script says");
                if constexpr (std::is_void_v<R>)
                    f(Parameter<P, I>(call)...);
                else
                    call.Return<R>(f(Parameter<P, I>(call)...));
            }
            // The first is the call itself.
            template <typename P, size_t I> static decltype(auto) Parameter(NativeCall& call)
            {
                if constexpr (I == 0)
                    return (call);
                else
                    return (call.Get<std::remove_cvref_t<P>>(I - 1));
            }

            ScriptMachine& m_machine;
        };

        using Call = NativeCall&;
        using Text = std::u16string;

        void Truths(Registrar& add)
        {
            add("Not_PreBool", [](Call, bool a) { return !a; });
            add("EqualEqual_BoolBool", [](Call, bool a, bool b) { return a == b; });
            add("NotEqual_BoolBool", [](Call, bool a, bool b) { return a != b; });
            add("XorXor_BoolBool", [](Call, bool a, bool b) { return a != b; });
            // && and || are instructions of their own (ScriptMachine::Evaluate); these are for calls from outside.
            add("AndAnd_BoolBool", [](Call, bool a, bool b) { return a && b; });
            add("OrOr_BoolBool", [](Call, bool a, bool b) { return a || b; });
        }

        void Numbers(Registrar& add)
        {
            const auto divided_by_zero = [](NativeCall& call) { call.machine.Warn("Divide by zero"); };

            add("AddAdd_Byte", [](Call, uint8_t& a) { return a++; });
            add("AddEqual_ByteByte", [](Call, uint8_t& a, uint8_t b) { return a = uint8_t(a + b); });
            add("SubtractEqual_ByteByte", [](Call, uint8_t& a, uint8_t b) { return a = uint8_t(a - b); });
            add("MultiplyEqual_ByteFloat", [](Call, uint8_t& a, float b) { return a = uint8_t(WholeNumber(float(a) * b)); });

            add("Add_IntInt", [](Call, int32_t a, int32_t b) { return Plus(a, b); });
            add("Subtract_IntInt", [](Call, int32_t a, int32_t b) { return Minus(a, b); });
            add("Multiply_IntInt", [](Call, int32_t a, int32_t b) { return Wrap(uint32_t(a) * uint32_t(b)); });
            add("Divide_IntInt", [=](Call call, int32_t a, int32_t b) {
                if (b == 0)
                    divided_by_zero(call);
                return b == 0 ? 0 : b == -1 ? Minus(0, a) : a / b;
            });
            add("Percent_IntInt", [](Call call, int32_t a, int32_t b) {
                if (b == 0)
                    call.machine.Warn("Modulo by zero");
                return b == 0 || b == -1 ? 0 : a % b;
            });
            add("Subtract_PreInt", [](Call, int32_t a) { return Minus(0, a); });
            add("AddAdd_Int", [](Call, int32_t& a) { return std::exchange(a, Plus(a, 1)); });
            add("AddAdd_PreInt", [](Call, int32_t& a) { return a = Plus(a, 1); });
            add("SubtractSubtract_Int", [](Call, int32_t& a) { return std::exchange(a, Minus(a, 1)); });
            add("SubtractSubtract_PreInt", [](Call, int32_t& a) { return a = Minus(a, 1); });
            add("AddEqual_IntInt", [](Call, int32_t& a, int32_t b) { return a = Plus(a, b); });
            add("SubtractEqual_IntInt", [](Call, int32_t& a, int32_t b) { return a = Minus(a, b); });
            add("MultiplyEqual_IntFloat", [](Call, int32_t& a, float b) { return a = WholeNumber(float(a) * b); });
            add("And_IntInt", [](Call, int32_t a, int32_t b) { return a & b; });
            add("Or_IntInt", [](Call, int32_t a, int32_t b) { return a | b; });
            add("Xor_IntInt", [](Call, int32_t a, int32_t b) { return a ^ b; });
            // The console's shifts look at six bits of the distance.
            add("LessLess_IntInt", [](Call, int32_t a, int32_t b) { return (b & 63) > 31 ? 0 : Wrap(uint32_t(a) << (b & 63)); });
            add("GreaterGreater_IntInt", [](Call, int32_t a, int32_t b) { return a >> std::min(b & 63, 31); });
            add("Less_IntInt", [](Call, int32_t a, int32_t b) { return a < b; });
            add("Greater_IntInt", [](Call, int32_t a, int32_t b) { return a > b; });
            add("LessEqual_IntInt", [](Call, int32_t a, int32_t b) { return a <= b; });
            add("GreaterEqual_IntInt", [](Call, int32_t a, int32_t b) { return a >= b; });
            add("EqualEqual_IntInt", [](Call, int32_t a, int32_t b) { return a == b; });
            add("NotEqual_IntInt", [](Call, int32_t a, int32_t b) { return a != b; });
            add("Min", [](Call, int32_t a, int32_t b) { return std::min(a, b); });
            add("Max", [](Call, int32_t a, int32_t b) { return std::max(a, b); });
            add("Clamp", [](Call, int32_t v, int32_t a, int32_t b) { return v < a ? a : v < b ? v : b; });
            add("Rand", [](Call call, int32_t n) { // sub_82343E20
                return n > 0 ? WholeNumber(float(call.machine.random.Next()) * float(n) * 0x1p-15f) : 0;
            });

            add("Add_FloatFloat", [](Call, float a, float b) { return a + b; });
            add("Subtract_FloatFloat", [](Call, float a, float b) { return a - b; });
            add("Multiply_FloatFloat", [](Call, float a, float b) { return a * b; });
            add("Divide_FloatFloat", [=](Call call, float a, float b) {
                if (b == 0.0f)
                    divided_by_zero(call);
                return a / b;
            });
            add("Subtract_PreFloat", [](Call, float a) { return -a; });
            add("AddEqual_FloatFloat", [](Call, float& a, float b) { return a = a + b; });
            add("SubtractEqual_FloatFloat", [](Call, float& a, float b) { return a = a - b; });
            add("MultiplyEqual_FloatFloat", [](Call, float& a, float b) { return a = a * b; });
            add("DivideEqual_FloatFloat", [=](Call call, float& a, float b) {
                if (b == 0.0f)
                    divided_by_zero(call);
                return a = a / b;
            });
            add("Less_FloatFloat", [](Call, float a, float b) { return a < b; });
            add("Greater_FloatFloat", [](Call, float a, float b) { return a > b; });
            // "Not greater" and "not less": both are true for a number that is none.
            add("LessEqual_FloatFloat", [](Call, float a, float b) { return !(a > b); });
            add("GreaterEqual_FloatFloat", [](Call, float a, float b) { return !(a < b); });
            add("EqualEqual_FloatFloat", [](Call, float a, float b) { return a == b; });
            add("NotEqual_FloatFloat", [](Call, float a, float b) { return a != b; });
            add("ComplementEqual_FloatFloat", [](Call, float a, float b) { return double(std::fabs(a - b)) < 0x1.a36e2eb1c432dp-14; });
            add("MultiplyMultiply_FloatFloat", [](Call, float a, float b) { return float(Exp(double(float(Log(a))) * double(b))); });
            add("Abs", [](Call, float a) { return std::fabs(a); });
            add("Cos", [](Call, float a) { return float(Cos(a)); });
            add("Sin", [](Call, float a) { return float(Sin(a)); });
            add("Acos", [](Call, float a) { return float(Acos(a < -1.0f ? -1.0f : a < 1.0f ? a : 1.0f)); });
            add("Sqrt", [](Call call, float a) {
                if (a > 0.0f)
                    return std::sqrt(a);
                if (a < 0.0f)
                    call.machine.Warn("Attempt to take Sqrt() of negative number - returning 0.");
                return 0.0f;
            });
            add("Square", [](Call, float a) { return a * a; });
            add("FMin", [](Call, float a, float b) { return a - b >= 0.0f ? b : a; });
            add("FMax", [](Call, float a, float b) { return a - b >= 0.0f ? a : b; });
            add("FClamp", [](Call, float v, float a, float b) { return v < a ? a : v < b ? v : b; });
            add("Lerp", [](Call, float a, float b, float alpha) { return MulAdd(b - a, alpha, a); });
            add("Round", [](Call, float a) { return WholeNumber(float(Floor(double(a + 0.5f)))); });
            add("FRand", [](Call call) { return float(call.machine.random.Next()) * 0x1.0002p-15f; });
            add("FInterpTo", [](Call, float current, float target, float time, float speed) {
                if (speed == 0.0f)
                    return target;
                const float distance = target - current;
                if (double(distance * distance) < 0x1.5798ee2308c3ap-27)
                    return target;
                const float part = speed * time;
                return MulAdd(part < 0.0f ? 0.0f : part < 1.0f ? part : 1.0f, distance, current);
            });
            add("FCubicInterp", [](Call, float p0, float t0, float p1, float t1, float a) {
                const float a2 = a * a, a3 = a2 * a, b = a2 * 3.0f;
                const float first = MulSub(a3, 2.0f, b) + 1.0f, second = -MulSub(a2, 2.0f, a3) + a, third = MulAdd(a3, -2.0f, b), fourth = a3 - a2;
                return MulAdd(fourth, t1, MulAdd(third, p1, MulAdd(second, t0, first * p0)));
            });
            add("FInterpEaseInOut", [](Call, float a, float b, float alpha, float power) { // sub_82353370
                const auto raised = [&](float v) { return float(Exp(double(float(Log(v))) * double(power))); };
                const float part = alpha < 0.5f ? raised(alpha * 2.0f) * 0.5f : -MulSub(raised((1.0f - alpha) * 2.0f), 0.5f, 1.0f);
                return MulAdd(b - a, part, a);
            });
        }

        void Vectors(Registrar& add)
        {
            const auto square = [](const Vector& v) { return MulAdd(v.x, v.x, MulAdd(v.y, v.y, v.z * v.z)); };

            add("Add_VectorVector", [](Call, Vector a, Vector b) { return Plus(a, b); });
            add("Subtract_VectorVector", [](Call, Vector a, Vector b) { return Vector{ a.x - b.x, a.y - b.y, a.z - b.z }; });
            add("Multiply_VectorVector", [](Call, Vector a, Vector b) { return Vector{ a.x * b.x, a.y * b.y, a.z * b.z }; });
            add("Multiply_VectorFloat", [](Call, Vector a, float b) { return Scaled(a, b); });
            add("Multiply_FloatVector", [](Call, float a, Vector b) { return Scaled(b, a); });
            add("Divide_VectorFloat", [](Call call, Vector a, float b) {
                if (b == 0.0f)
                    call.machine.Warn("Divide by zero");
                return Scaled(a, 1.0f / b);
            });
            add("Subtract_PreVector", [](Call, Vector a) { return Vector{ -a.x, -a.y, -a.z }; });
            add("AddEqual_VectorVector", [](Call, Vector& a, Vector b) { return a = Plus(a, b); });
            add("MultiplyEqual_VectorFloat", [](Call, Vector& a, float b) { return a = Scaled(a, b); });
            add("DivideEqual_VectorFloat", [](Call call, Vector& a, float b) {
                if (b == 0.0f)
                    call.machine.Warn("Divide by zero");
                return a = Scaled(a, 1.0f / b);
            });
            add("EqualEqual_VectorVector", [](Call, Vector a, Vector b) { return a.x == b.x && a.y == b.y && a.z == b.z; });
            add("NotEqual_VectorVector", [](Call, Vector a, Vector b) { return a.x != b.x || a.y != b.y || a.z != b.z; });
            add("Dot_VectorVector", [](Call, Vector a, Vector b) { return MulAdd(b.z, a.z, MulAdd(a.y, b.y, b.x * a.x)); });
            add("Cross_VectorVector", [](Call, Vector a, Vector b) {
                return Vector{ MulSub(b.z, a.y, a.z * b.y), MulSub(a.z, b.x, a.x * b.z), MulSub(a.x, b.y, b.x * a.y) };
            });
            add("IsZero", [](Call, Vector a) { return a.x == 0.0f && a.y == 0.0f && a.z == 0.0f; });
            add("VSize", [=](Call, Vector a) { return std::sqrt(square(a)); });
            add("VSizeSq", [=](Call, Vector a) { return square(a); });
            add("VSize2D", [](Call, Vector a) { return std::sqrt(MulAdd(a.y, a.y, a.x * a.x)); });
            add("VSizeSq2D", [](Call, Vector a) { return MulAdd(a.y, a.y, a.x * a.x); });
            add("Normal", [](Call, Vector a) { return Direction(a, MulAdd(a.y, a.y, MulAdd(a.x, a.x, a.z * a.z))); });
            add("VLerp", [](Call, Vector a, Vector b, float alpha) {
                return Vector{ (b.x - a.x) * alpha + a.x, (b.y - a.y) * alpha + a.y, (b.z - a.z) * alpha + a.z };
            });
            add("VRand", [](Call call) { // sub_82343920: a point in the ball, moved to its surface
                const auto next = [&] { return MulSub(float(call.machine.random.Next()), 0x1.0002p-14f, 1.0f); };
                for (;;)
                {
                    Vector v;
                    v.x = next();
                    v.y = next();
                    v.z = next();
                    const float length = MulAdd(v.x, v.x, MulAdd(v.z, v.z, v.y * v.y));
                    if (!(length > 1.0f))
                        return Scaled(v, float(1.0 / std::sqrt(double(length))));
                }
            });
            add("PointDistToLine", [](Call, Vector point, Vector line, Vector origin, Vector& closest) { // sub_82351AD8
                const Vector d = Direction(line, MulAdd(line.z, line.z, MulAdd(line.x, line.x, line.y * line.y)));
                const float along = MulAdd(point.y - origin.y, d.y, MulAdd(point.z - origin.z, d.z, (point.x - origin.x) * d.x));
                closest = Plus(origin, Scaled(d, along));
                const float x = closest.x - point.x, y = closest.y - point.y, z = closest.z - point.z;
                return std::sqrt(MulAdd(x, x, MulAdd(z, z, y * y)));
            });

            add("Add_RotatorRotator", [](Call, Rotator a, Rotator b) { return Plus(a, b); });
            add("Subtract_RotatorRotator", [](Call, Rotator a, Rotator b) { return Minus(a, b); });
            add("AddEqual_RotatorRotator", [](Call, Rotator& a, Rotator b) { return a = Plus(a, b); });
            add("EqualEqual_RotatorRotator", [](Call, Rotator a, Rotator b) { return a.pitch == b.pitch && a.yaw == b.yaw && a.roll == b.roll; });
            add("Normalize", [](Call, Rotator a) { return Shortest(a); });
            add("NormalizeRotAxis", [](Call, int32_t a) { return Shortest(a); });
            add("RLerp", [](Call, Rotator a, Rotator b, float alpha, bool shortest) {
                const Rotator way = shortest ? Shortest(Minus(b, a)) : Minus(b, a);
                const auto part = [&](int32_t v) { return WholeNumber(float(v) * alpha); };
                return Plus(Rotator{ part(way.pitch), part(way.yaw), part(way.roll) }, a);
            });
            add("RotRand", [](Call call, bool roll) {
                const auto next = [&] { return WholeNumber(float(call.machine.random.Next()) * 2.0f); };
                Rotator r;
                r.yaw = next();
                r.pitch = next();
                r.roll = roll ? next() : 0;
                return r;
            });
            add("GetAxes", [](Call, Rotator a, Vector& x, Vector& y, Vector& z) {
                const Matrix m = Axes(a);
                x = { m.m[0][0], m.m[0][1], m.m[0][2] };
                y = { m.m[1][0], m.m[1][1], m.m[1][2] };
                z = { m.m[2][0], m.m[2][1], m.m[2][2] };
            });
            // Turned by the rotation. The origin is added as in the original, which makes a -0 a 0.
            add("GreaterGreater_VectorRotator", [](Call, Vector v, Rotator r) {
                const auto m = Axes(r).m;
                return Vector{ MulAdd(m[2][0], v.z, MulAdd(m[0][0], v.x, m[1][0] * v.y)) + 0.0f, MulAdd(m[1][1], v.y, MulAdd(m[0][1], v.x, m[2][1] * v.z)) + 0.0f,
                               MulAdd(m[1][2], v.y, MulAdd(m[0][2], v.x, m[2][2] * v.z)) + 0.0f };
            });
            add("LessLess_VectorRotator", [](Call, Vector v, Rotator r) {
                const auto m = Axes(r).m;
                const auto along = [&](size_t i) { return MulAdd(m[i][0], v.x, MulAdd(m[i][2], v.z, m[i][1] * v.y)) + 0.0f; };
                return Vector{ along(0), along(1), along(2) };
            });
            add("MakeRotationMatrix", [](Call, Rotator r) { return Axes(r); });

            add("QuatToRotator", [](Call, Quaternion q) { return ToMatrix(q).ToRotator(); });
            add("QuatFromRotator", [](Call, Rotator r) { return ToQuaternion(Axes(r)); });
            add("QuatProduct", [](Call, Quaternion a, Quaternion b) {
                return Quaternion{ ((a.x * b.w + a.w * b.x) + a.y * b.z) - a.z * b.y, ((a.w * b.y - a.x * b.z) + a.y * b.w) + a.z * b.x,
                                   ((a.x * b.y + a.w * b.z) - a.y * b.x) + a.z * b.w, ((a.w * b.w - a.x * b.x) - a.y * b.y) - a.z * b.z };
            });
        }

        void Texts(Registrar& add)
        {
            add("Concat_StrStr", [](Call, const Text& a, const Text& b) { return a + b; });
            add("At_StrStr", [](Call, const Text& a, const Text& b) { return a + u" " + b; });
            add("ConcatEqual_StrStr", [](Call, Text& a, const Text& b) { return a = a + b; });
            add("Less_StrStr", [](Call, const Text& a, const Text& b) { return Order(a, b) < 0; });
            add("Greater_StrStr", [](Call, const Text& a, const Text& b) { return Order(a, b) > 0; });
            add("LessEqual_StrStr", [](Call, const Text& a, const Text& b) { return Order(a, b) <= 0; });
            add("GreaterEqual_StrStr", [](Call, const Text& a, const Text& b) { return Order(a, b) >= 0; });
            add("EqualEqual_StrStr", [](Call, const Text& a, const Text& b) { return a == b; });
            add("NotEqual_StrStr", [](Call, const Text& a, const Text& b) { return a != b; });
            add("ComplementEqual_StrStr", [](Call, const Text& a, const Text& b) { return CompareText(a, b) == 0; });
            add("Len", [](Call, const Text& a) { return int32_t(a.size()); });
            add("InStr", [](Call call, const Text& a, const Text& b, bool from_right, bool any_case, int32_t) {
                return Find(a, b, from_right, any_case, call.Get<int32_t>(4, -1));
            });
            add("Mid", [](Call call, const Text& a, int32_t start, int32_t) { return Middle(a, start, call.Get<int32_t>(2, INT32_MAX)); });
            add("Left", [](Call, const Text& a, int32_t count) { return First(a, count); });
            add("Right", [](Call, const Text& a, int32_t count) { return a.substr(a.size() - First(a, count).size()); });
            add("Caps", [](Call, const Text& a) { return Capitals(a); });
            add("Locs", [](Call, Text& a) {
                Text s = a;
                std::transform(s.begin(), s.end(), s.begin(), Small);
                return s;
            });
            add("Chr", [](Call, int32_t a) { return char16_t(a) ? Text(1, char16_t(a)) : Text(); });
            add("Asc", [](Call, const Text& a) { return int32_t(a.empty() ? 0 : a[0]); });
            add("Repl", [](Call, const Text& from, const Text& what, const Text& with, bool case_matters) {
                Text rest = from, result;
                NeedsText(what);
                for (int32_t at; (at = Find(rest, what, false, !case_matters, -1)) != kNotFound; rest = rest.substr(size_t(at) + what.size()))
                    result += rest.substr(0, size_t(at)) + with;
                return result + rest;
            });
            add("ParseStringIntoArray", [](Call call, const Text& from, ScriptArray& pieces, const Text& delimiter, bool cull) { // sub_82356DD8
                const ObjectVariable& element = *call.function.parameters[1]->element;
                Text rest = from;
                RemoveFromArray(element, pieces, 0, pieces.count);
                const auto keep = [&](const Text& piece) {
                    if (cull && piece.empty())
                        return;
                    InsertInArray(element, pieces, pieces.count, 1);
                    reinterpret_cast<Text*>(pieces.data)[pieces.count - 1] = piece;
                };
                NeedsText(delimiter);
                for (size_t at; (at = rest.find(delimiter)) != Text::npos; rest = rest.substr(at + delimiter.size()))
                    keep(rest.substr(0, at));
                keep(rest);
            });
        }

        void Objects(Registrar& add)
        {
            add("EqualEqual_NameName", [](Call, ScriptName a, ScriptName b) { return a == b; });
            add("NotEqual_NameName", [](Call, ScriptName a, ScriptName b) { return a != b; });
            for (const char* name : { "EqualEqual_ObjectObject", "EqualEqual_InterfaceInterface" })
                add(name, [](Call, ScriptObject* a, ScriptObject* b) { return a == b; });
            for (const char* name : { "NotEqual_ObjectObject", "NotEqual_InterfaceInterface" })
                add(name, [](Call, ScriptObject* a, ScriptObject* b) { return a != b; });
            add("IsA", [](Call call, ScriptName name) { return HasClass(call, name); });
            add("ClassIsChildOf", [](Call call, ScriptObject* a, ScriptObject* b) {
                if (!a || !b)
                    return false;
                if (!a->stored || !b->stored)
                    throw NotWritten("the parents of a class that no package has");
                return call.machine.Program().IsA(a->stored, b->stored);
            });
            add("PathName", [](Call call, ScriptObject* a) { return FullPath(call.machine, a); });
            add("IsPendingKill", [](Call call) { return call.self->pending_kill; });
        }
    }

    namespace
    {
        // 8236FA18, 82372B78: the object at a path, in any letters, if it is of a class. It may be written with that class, as Class'Path'.
        // `in_packages`: not those inside of other objects.
        ScriptObject* FindObject(ScriptMachine& m, std::u16string path, ScriptObject* cls, bool in_packages)
        {
            std::u16string small = path;
            for (char16_t& c : small)
                c = c >= u'A' && c <= u'Z' ? char16_t(c + 32) : c;
            for (const char16_t* ini : { u"engine-ini:", u"game-ini:", u"input-ini:", u"editor-ini:", u"ui-ini:" })
                if (small.starts_with(ini) && small.find(u'.') != std::u16string::npos)
                    throw NotWritten("the name of an object from the settings");
            if (const size_t first = path.find(u'\''), last = path.rfind(u'\''); first != std::u16string::npos && last > first)
                path = path.substr(first + 1, last - first - 1);
            for (char16_t& c : path)
                c = c == u':' ? u'.' : c;
            if (path.empty() || path.find(u"..") != std::u16string::npos || path.starts_with(u'.') || path.ends_with(u'.'))
                return nullptr;
            if (const size_t dot = path.rfind(u'.'); in_packages && dot == std::u16string::npos)
                return nullptr;
            else if (in_packages && path.find(u'.') != dot)
                if (const DefinitionId outer = m.Program().FindObject(path.substr(0, dot)); !outer || m.Program().Kind(outer) != u"Package")
                    return nullptr;
            for (size_t end = path.find(u'.'); end != std::u16string::npos; end = path.find(u'.', end + 1))
                if (m.Program().IsShared(path.substr(0, end)))
                    throw NotWritten("which one of two objects of the same name has another inside");
            if (m.Program().IsShared(path))
                throw NotWritten("which one of two objects of the same name");
            ScriptObject* object = m.World().Find(path);
            if (!object || !cls || cls->path == u"Core.Object")
                return object;
            const bool is_class = object->stored && m.Program().Resolve(object->stored.package, object->stored.object) && std::holds_alternative<ClassDefinition>(m.Program().Get(object->stored).what);
            if (is_class || cls->path == u"Core.Class")
                return is_class && cls->path == u"Core.Class" ? object : nullptr;
            if (!cls->stored)
                throw NotWritten("finding an object of a class that no package has");
            if (!m.Use(object)->type)
                throw NotWritten("finding an object without variables");
            return m.Program().IsA(object->type->id, cls->stored) ? object : nullptr;
        }
    }

    std::u16string PathOf(ScriptMachine& machine, const ScriptObject* object) { return FullPath(machine, object); }

    void RegisterObjectFunctions(ScriptMachine& machine)
    {
        RegisterSettingsFunctions(machine);
        machine.Register(u"Core.Object.FindObject", [](NativeCall& call) { // 8233E720
            call.Return(FindObject(call.machine, call.Get<std::u16string>(0), call.Get<ScriptObject*>(1), false));
        });
        // 8233E270. While the game plays its packages are loaded as wholes, and this only finds what is there.
        machine.Register(u"Core.Object.DynamicLoadObject", [](NativeCall& call) {
            call.Return(FindObject(call.machine, call.Get<std::u16string>(0), call.Get<ScriptObject*>(1), true));
        });
        // 8233D1C8
        machine.Register(u"Core.Object.GotoState", [](NativeCall& call) {
            ScriptMachine& m = call.machine;
            const ScriptObject& o = *call.self;
            const ScriptName old = o.state && o.state->state && !o.state->state->is_class ? o.state->state->name : ScriptName{};
            const ScriptName name = call.Get<ScriptName>(0, old), label = call.Get<ScriptName>(1);
            const bool force = call.Get<bool>(2), keep = call.Get<bool>(3);
            const auto change = name == old && !force ? ScriptMachine::StateChange::Done : m.GotoState(*call.self, name, force, keep);
            if (change == ScriptMachine::StateChange::Done)
            {
                if (!m.GotoLabel(*call.self, label != ScriptName{} ? label : ScriptName{ m.World().Names().Index(u"Begin"), 0 }) && label != ScriptName{})
                    m.Warn("GotoState: label not found");
            }
            else if (change == ScriptMachine::StateChange::NotFound && name != ScriptName{} && name != ScriptName{ m.World().Names().Index(u"Auto"), 0 })
                m.Warn("GotoState: state not found");
        });
        machine.Register(u"Core.Object.PushState", [](NativeCall& call) { call.machine.PushState(*call.self, call.Get<ScriptName>(0), call.Get<ScriptName>(1)); }); // 8233D7A0
        machine.Register(u"Core.Object.PopState", [](NativeCall& call) { call.machine.PopState(*call.self, call.Get<bool>(0)); }); // 8233DA68
        machine.Register(u"Core.Object.IsInState", [](NativeCall& call) { call.Return(call.machine.IsInState(*call.self, call.Get<ScriptName>(0), call.Get<bool>(1))); }); // 8233E808
        machine.Register(u"Core.Object.GetStateName", [](NativeCall& call) { call.Return(call.machine.StateName(*call.self)); }); // 8233E9C0
        machine.Register(u"Core.Object.IsChildState", [](NativeCall& call) { // 8233E8D0
            const ScriptState* parent = call.machine.FindState(*call.self, call.Get<ScriptName>(1));
            const ScriptState* s = parent ? call.machine.FindState(*call.self, call.Get<ScriptName>(0)) : nullptr;
            while (s && s != parent)
                s = s->parent;
            call.Return(s != nullptr);
        });
        machine.Register(u"Core.Object.Enable", [](NativeCall& call) { call.machine.SetProbe(*call.self, call.Get<ScriptName>(0), true); }); // 8233DB18
        machine.Register(u"Core.Object.Disable", [](NativeCall& call) { call.machine.SetProbe(*call.self, call.Get<ScriptName>(0), false); }); // 8233DC40

        Registrar add(machine);
        Truths(add);
        Numbers(add);
        Vectors(add);
        Texts(add);
        Objects(add);
    }
}
