// The functions that every object has in scripts (object_functions.cpp): numbers, places, turns, texts and objects, with a small package made here and
// no game data. The comparison with the original is NativeScriptTest.

#include "machine.h"
#include "test_words.h"
#include "vector_math.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;
    using Text = std::u16string;

    template <typename T> struct Changed // a parameter that the function may change
    {
        T& value;
    };
    template <typename T> Changed(T&) -> Changed<T>;

    template <typename T> constexpr const char* kWord = nullptr;
    template <> constexpr const char* kWord<int32_t> = "whole: ";
    template <> constexpr const char* kWord<float> = "real: ";
    template <> constexpr const char* kWord<bool> = "flag: ";
    template <> constexpr const char* kWord<uint8_t> = "byte: ";
    template <> constexpr const char* kWord<ScriptName> = "name: ";
    template <> constexpr const char* kWord<Text> = "text: ";
    template <> constexpr const char* kWord<ScriptArray> = "texts: ";
    template <> constexpr const char* kWord<ScriptObject*> = "one: ";
    template <> constexpr const char* kWord<Vector> = "Vector: ";
    template <> constexpr const char* kWord<Rotator> = "Rotator: ";
    template <> constexpr const char* kWord<Quaternion> = "Quat: ";

    // What the checks call, and with what, is noted when it is called for the first time; then they begin anew with a package that has it
    struct Noted
    {
        std::map<std::string, std::vector<std::pair<std::string, uint64_t>>> functions;
        struct Again {};
    };
    class Library
    {
    public:
        Noted& noted;
        int failures = 0;
        std::string said;
        std::unique_ptr<ScriptMachine> machine;
        std::unique_ptr<ObjectWorld> world;
        ScriptProgram program;
        ScriptObject* self = nullptr;

        void Expect(bool ok, const char* what)
        {
            said += std::string(ok ? "ok  : " : "FAIL: ") + what + "\n";
            failures += !ok;
        }
        template <typename R, typename... P> R Get(const char* name, P... given)
        {
            const ScriptFunction* const f = machine->FindFunction(*self, machine->NameFrom(Text(name, name + std::strlen(name))));
            if (!f)
                Note<R, P...>(name);
            alignas(16) std::byte block[512]{};
            size_t i = 0;
            (Put(block + f->parameters[i++]->offset, given), ...);
            R result{};
            machine->ClearWarnings();
            {
                struct AtEnd // also when the function refuses them
                {
                    std::function<void()> take_back;
                    ~AtEnd() { take_back(); }
                } const at_end{ [&] { i = 0, (Take(block + f->parameters[i++]->offset, given), ...); } };
                machine->Call(*self, *f, block, reinterpret_cast<std::byte*>(&result));
            }
            return result;
        }
        bool Yes(const char* name, auto... given) { return Get<bool>(name, given...); }
        template <typename... P> bool Refuses(const char* why, const char* name, P... given)
        {
            try
            {
                Get<Text>(name, given...);
            }
            catch (const std::exception& e)
            {
                return std::strstr(e.what(), why) != nullptr;
            }
            return false;
        }
        size_t Warned() const { return machine->Warnings().size(); }

        explicit Library(Noted& n) : noted(n)
        {
            Maker m;
            Builder build{ m };
            const int32_t root = m.Add("Class", "Object", 0);
            Types t{ m, build, root };
            Words words{ t, {} };
            words.Usual(), words.Structure("Quat", "real: X Y Z W");
            std::vector<std::pair<const char*, int32_t>> functions;
            for (const auto& [name, all] : noted.functions)
            {
                std::vector<Member> members;
                for (const auto& [text, flags] : all)
                    for (Member& v : words(text))
                        v.flags = flags, members.push_back(v);
                functions.push_back({ name.c_str(), build.Add(root, name.c_str(), 0, kDefined | kNative, members, nullptr).object });
            }
            std::vector<Member> none, no_more;
            const Builder::Class object = build.AddClass("Object", 0, none, functions, 0, "None", root), child = build.AddClass("Child", root, no_more);
            m.PutName(m.Data(object.defaults), "None"), m.PutName(m.Data(child.defaults), "None");
            std::string error;
            auto package = Package::Parse(m.Finish(), error);
            if (!package || !program.Add(u"Core", std::move(*package), error))
                throw std::runtime_error(error);
            world = std::make_unique<ObjectWorld>(program), machine = std::make_unique<ScriptMachine>(program, *world);
            RegisterObjectFunctions(*machine);
            self = world->Create(program.Find(u"Core.Child"), u"Self");
        }

    private:
        template <typename T> struct Plain { using Type = T; };
        template <typename T> struct Plain<Changed<T>> { using Type = T; };
        template <typename T> static constexpr bool kIsChanged = !std::is_same_v<typename Plain<T>::Type, T>;

        template <typename R, typename... P> [[noreturn]] void Note(const char* name)
        {
            auto& all = noted.functions[name];
            int i = 0;
            ((all.push_back({ std::string(kWord<typename Plain<P>::Type>) + char('A' + i++), kParameter | (kIsChanged<P> ? kChanged : 0) })), ...);
            all.push_back({ std::string(kWord<R>) + "ReturnValue", kParameter | kResult });
            throw Noted::Again{};
        }
        template <typename T> static void Put(std::byte* to, const T& value)
        {
            if constexpr (kIsChanged<T>)
                Put(to, value.value);
            else
                ::new (to) T(value);
        }
        template <typename T> static void Take(std::byte* from, T& value)
        {
            if constexpr (kIsChanged<T>)
                value.value = *reinterpret_cast<decltype(&value.value)>(from), Take(from, value.value);
            else if constexpr (std::is_same_v<T, Text>)
                std::destroy_at(reinterpret_cast<Text*>(from));
        }
    };

    void Whole(Library& l)
    {
        const auto of = [&](const char* name, int32_t a, int32_t b) { return l.Get<int32_t>(name, a, b); };
        l.Expect(of("Add_IntInt", 0x7FFFFFFF, 1) == INT32_MIN && of("Subtract_IntInt", INT32_MIN, 1) == 0x7FFFFFFF && of("Multiply_IntInt", 0x10000, 0x10000) == 0 && l.Get<int32_t>("Subtract_PreInt", 5) == -5, "whole numbers go round");
        const bool parts = of("Divide_IntInt", -7, 2) == -3 && of("Divide_IntInt", INT32_MIN, -1) == INT32_MIN && of("Percent_IntInt", -7, 2) == -1 && of("Percent_IntInt", 7, -1) == 0;
        const bool none = of("Divide_IntInt", 7, 0) == 0 && l.Warned() == 1 && of("Percent_IntInt", 7, 0) == 0 && l.Warned() == 1;
        l.Expect(parts && none, "divided, also by nothing");
        l.Expect(of("And_IntInt", 12, 10) == 8 && of("Or_IntInt", 12, 10) == 14 && of("Xor_IntInt", 12, 10) == 6, "bits");
        l.Expect(of("LessLess_IntInt", 1, 4) == 16 && of("LessLess_IntInt", 1, 32) == 0 && of("LessLess_IntInt", 1, 65) == 2 && of("GreaterGreater_IntInt", -16, 2) == -4 && of("GreaterGreater_IntInt", -16, 40) == -1, "moved bits");
        const auto is = [&](const char* name, int32_t a, int32_t b) { return l.Yes(name, a, b); };
        l.Expect(is("Less_IntInt", -1, 0) && is("Greater_IntInt", 1, 0) && is("LessEqual_IntInt", 1, 1) && is("GreaterEqual_IntInt", 1, 1) && is("EqualEqual_IntInt", 1, 1) && !is("NotEqual_IntInt", 1, 1), "which is more");
        const auto clamp = [&](int32_t v) { return l.Get<int32_t>("Clamp", v, 2, 5); };
        l.Expect(of("Min", 3, 4) == 3 && of("Max", 3, 4) == 4 && clamp(1) == 2 && clamp(3) == 3 && clamp(9) == 5, "between two");
        int32_t a = 5;
        Changed c{ a };
        const bool after = l.Get<int32_t>("AddAdd_Int", c) == 5 && a == 6, before = l.Get<int32_t>("AddAdd_PreInt", c) == 7, less = l.Get<int32_t>("SubtractSubtract_Int", c) == 7 && a == 6, least = l.Get<int32_t>("SubtractSubtract_PreInt", c) == 5;
        l.Expect(after && before && less && least, "one more, one less");
        const bool sum = l.Get<int32_t>("AddEqual_IntInt", c, 10) == 15, rest = l.Get<int32_t>("SubtractEqual_IntInt", c, 5) == 10, product = l.Get<int32_t>("MultiplyEqual_IntFloat", c, 0.55f) == 5 && a == 5;
        l.Expect(sum && rest && product, "changed where they are");
        uint8_t b = 250;
        Changed d{ b };
        const bool byte = l.Get<uint8_t>("AddAdd_Byte", d) == 250 && l.Get<uint8_t>("AddEqual_ByteByte", d, uint8_t(10)) == 5 && l.Get<uint8_t>("SubtractEqual_ByteByte", d, uint8_t(6)) == 255 && l.Get<uint8_t>("MultiplyEqual_ByteFloat", d, 0.5f) == 127;
        l.Expect(byte && b == 127, "bytes");
        bool all = l.Get<int32_t>("Rand", 0) == 0;
        for (int i = 0; i < 50; i++)
            if (const int32_t r = l.Get<int32_t>("Rand", 6); r < 0 || r >= 6)
                all = false;
        l.Expect(all && !l.Yes("Not_PreBool", true) && l.Yes("EqualEqual_BoolBool", true, true) && !l.Yes("NotEqual_BoolBool", true, true) && l.Yes("XorXor_BoolBool", true, false) && !l.Yes("AndAnd_BoolBool", true, false) && l.Yes("OrOr_BoolBool", true, false), "chance; yes and no");
    }

    void RealNumbers(Library& l)
    {
        const auto of = [&](const char* name, float a, float b) { return l.Get<float>(name, a, b); };
        const auto one = [&](const char* name, float a) { return l.Get<float>(name, a); };
        const auto near_to = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
        l.Expect(of("Add_FloatFloat", 1, 2) == 3 && of("Subtract_FloatFloat", 1, 2) == -1 && of("Multiply_FloatFloat", 3, 2) == 6 && of("Divide_FloatFloat", 3, 2) == 1.5f && one("Subtract_PreFloat", 3) == -3, "real numbers");
        l.Expect(std::isinf(of("Divide_FloatFloat", 3, 0)) && l.Warned() == 1, "divided by nothing");
        float a = 8;
        Changed c{ a };
        const bool changed = l.Get<float>("AddEqual_FloatFloat", c, 2.0f) == 10 && l.Get<float>("SubtractEqual_FloatFloat", c, 4.0f) == 6 && l.Get<float>("MultiplyEqual_FloatFloat", c, 2.0f) == 12 && l.Get<float>("DivideEqual_FloatFloat", c, 4.0f) == 3 && a == 3;
        l.Get<float>("DivideEqual_FloatFloat", c, 0.0f);
        l.Expect(changed && l.Warned() == 1, "changed where they are");
        const float odd = std::numeric_limits<float>::quiet_NaN();
        const auto is = [&](const char* name, float x, float y) { return l.Yes(name, x, y); };
        l.Expect(is("Less_FloatFloat", 1, 2) && !is("Greater_FloatFloat", 1, 2) && is("LessEqual_FloatFloat", odd, 2) && is("GreaterEqual_FloatFloat", odd, 2) && is("EqualEqual_FloatFloat", 2, 2) && !is("NotEqual_FloatFloat", 2, 2) && is("ComplementEqual_FloatFloat", 2, 2.00005f),
            "which is more, also with one that is no number");
        l.Expect(near_to(of("MultiplyMultiply_FloatFloat", 2, 10), 1024) && one("Abs", -2) == 2 && near_to(one("Cos", 0), 1) && near_to(one("Sin", 1.5707964f), 1) && near_to(one("Acos", 5), 0) && near_to(one("Acos", -5), 3.14159265f) && near_to(one("Acos", 0), 1.5707964f), "powers and angles");
        const bool root = one("Sqrt", 9) == 3 && one("Sqrt", 0) == 0 && l.Warned() == 0 && one("Sqrt", -9) == 0 && l.Warned() == 1;
        l.Expect(root && one("Square", 3) == 9 && of("FMin", 3, 4) == 3 && of("FMax", 3, 4) == 4 && l.Get<int32_t>("Round", 2.5f) == 3 && l.Get<int32_t>("Round", -2.6f) == -3, "roots and whole parts");
        const auto clamp = [&](float v) { return l.Get<float>("FClamp", v, 2.0f, 5.0f); };
        const auto follow = [&](float from, float time, float speed) { return l.Get<float>("FInterpTo", from, 10.0f, time, speed); };
        l.Expect(clamp(1) == 2 && clamp(3) == 3 && clamp(9) == 5 && l.Get<float>("Lerp", 2.0f, 4.0f, 0.25f) == 2.5f, "between two");
        l.Expect(follow(0, 0.1f, 0) == 10 && follow(10, 0.1f, 1) == 10 && follow(0, 0.5f, 1) == 5 && follow(0, 5, 1) == 10 && follow(0, -1, 1) == 0, "towards something");
        const auto curve = [&](float at) { return l.Get<float>("FCubicInterp", 1.0f, 0.0f, 3.0f, 0.0f, at); };
        const auto ease = [&](float at) { return l.Get<float>("FInterpEaseInOut", 0.0f, 8.0f, at, 2.0f); };
        l.Expect(curve(0) == 1 && near_to(curve(1), 3) && near_to(curve(0.5f), 2) && near_to(ease(0.25f), 1) && near_to(ease(0.75f), 7), "along a curve");
        const float chance = l.Get<float>("FRand");
        l.Expect(chance >= 0 && chance <= 1, "chance");
    }

    void Places(Library& l)
    {
        const Vector a{ 1, 2, 2 }, b{ 3, 4, 0 }, x{ 1, 0, 0 }, y{ 0, 1, 0 };
        const auto of = [&](const char* name, const Vector& p, const Vector& q) { return l.Get<Vector>(name, p, q); };
        l.Expect(of("Add_VectorVector", a, b) == Vector{ 4, 6, 2 } && of("Subtract_VectorVector", a, b) == Vector{ -2, -2, 2 } && of("Multiply_VectorVector", a, b) == Vector{ 3, 8, 0 } && of("Cross_VectorVector", x, y) == Vector{ 0, 0, 1 }, "two places");
        const bool scaled = l.Get<Vector>("Multiply_VectorFloat", a, 2.0f) == Vector{ 2, 4, 4 } && l.Get<Vector>("Multiply_FloatVector", 2.0f, a) == Vector{ 2, 4, 4 } && l.Get<Vector>("Divide_VectorFloat", a, 2.0f) == Vector{ 0.5f, 1, 1 } && l.Get<Vector>("Subtract_PreVector", a) == Vector{ -1, -2, -2 };
        l.Get<Vector>("Divide_VectorFloat", a, 0.0f);
        l.Expect(scaled && l.Warned() == 1, "longer and shorter");
        Vector v = a;
        Changed c{ v };
        const bool changed = l.Get<Vector>("AddEqual_VectorVector", c, b) == Vector{ 4, 6, 2 } && l.Get<Vector>("MultiplyEqual_VectorFloat", c, 2.0f) == Vector{ 8, 12, 4 } && l.Get<Vector>("DivideEqual_VectorFloat", c, 4.0f) == Vector{ 2, 3, 1 } && v == Vector{ 2, 3, 1 };
        l.Get<Vector>("DivideEqual_VectorFloat", c, 0.0f);
        l.Expect(changed && l.Warned() == 1, "changed where they are");
        l.Expect(l.Yes("EqualEqual_VectorVector", a, a) && l.Yes("NotEqual_VectorVector", a, b) && !l.Yes("IsZero", a) && l.Yes("IsZero", Vector{}) && l.Get<float>("Dot_VectorVector", a, b) == 11, "the same, and nothing");
        l.Expect(l.Get<float>("VSize", a) == 3 && l.Get<float>("VSizeSq", a) == 9 && l.Get<float>("VSize2D", b) == 5 && l.Get<float>("VSizeSq2D", b) == 25, "how long");
        const auto way = [&](const Vector& p) { return l.Get<Vector>("Normal", p); };
        l.Expect(way(x) == x && way({}) == Vector{} && std::fabs(way(b).x - 0.6f) < 1e-6f && l.Get<Vector>("VLerp", x, y, 0.25f) == Vector{ 0.75f, 0.25f, 0 }, "a way of length one");
        const Vector any = l.Get<Vector>("VRand");
        Vector nearest;
        const float far = l.Get<float>("PointDistToLine", Vector{ 5, 3, 4 }, Vector{ 2, 0, 0 }, Vector{}, Changed{ nearest });
        l.Expect(std::fabs(std::sqrt(any.x * any.x + any.y * any.y + any.z * any.z) - 1) < 1e-4f && far == 5 && nearest == Vector{ 5, 0, 0 }, "any way; how far from a line");
    }

    void Turns(Library& l)
    {
        const Rotator a{ 100, 0x4000, 0 }, b{ -200, 0x10, 7 };
        const auto same = [](const Rotator& p, const Rotator& q) { return p.pitch == q.pitch && p.yaw == q.yaw && p.roll == q.roll; };
        Rotator v = a;
        const bool sum = same(l.Get<Rotator>("AddEqual_RotatorRotator", Changed{ v }, b), { -100, 0x4010, 7 }) && same(v, { -100, 0x4010, 7 });
        l.Expect(sum && same(l.Get<Rotator>("Add_RotatorRotator", a, b), v) && same(l.Get<Rotator>("Subtract_RotatorRotator", v, b), a) && l.Yes("EqualEqual_RotatorRotator", a, a) && !l.Yes("EqualEqual_RotatorRotator", a, b), "two turns");
        l.Expect(same(l.Get<Rotator>("Normalize", Rotator{ 0x18000, 0x7FFF, 0x10001 }), { -0x8000, 0x7FFF, 1 }) && l.Get<int32_t>("NormalizeRotAxis", 0xFFFF) == -1, "without whole turns");
        const auto between = [&](bool shortest) { return l.Get<Rotator>("RLerp", Rotator{ 0, 0x1000, 0 }, Rotator{ 0, 0xF000, 0 }, 0.5f, shortest).yaw; };
        l.Expect(between(false) == 0x8000 && between(true) == 0, "the short way and the long one");
        const Rotator flat = l.Get<Rotator>("RotRand", false);
        l.Get<Rotator>("RotRand", true);
        Vector x, y, z;
        const Vector turned = l.Get<Vector>("GreaterGreater_VectorRotator", Vector{ 1, 0, 0 }, Rotator{ 0, 0x4000, 0 }), back = l.Get<Vector>("LessLess_VectorRotator", turned, Rotator{ 0, 0x4000, 0 });
        l.Expect(flat.roll == 0 && std::fabs(turned.y - 1) < 1e-4f && std::fabs(back.x - 1) < 1e-4f, "a way that is turned, and back");
        l.Get<bool>("GetAxes", Rotator{ 0, 0x4000, 0 }, Changed{ x }, Changed{ y }, Changed{ z });
        const auto close = [](const Vector& p, const Vector& q) { return std::fabs(p.x - q.x) + std::fabs(p.y - q.y) + std::fabs(p.z - q.z) < 1e-3f; };
        l.Expect(close(x, { 0, 1, 0 }) && close(y, { -1, 0, 0 }) && close(z, { 0, 0, 1 }), "its three ways");
        const Quaternion quarter = l.Get<Quaternion>("QuatFromRotator", Rotator{ 0, 0x4000, 0 }), half = l.Get<Quaternion>("QuatProduct", quarter, quarter);
        l.Expect(std::fabs(std::fabs(half.z) - 1) < 1e-3f && std::fabs(half.w) < 1e-3f && std::abs(l.Get<Rotator>("QuatToRotator", quarter).yaw - 0x4000) < 3, "as four numbers");
    }

    void Words_(Library& l)
    {
        const auto of = [&](const char* name, const Text& a, const Text& b) { return l.Get<Text>(name, a, b); };
        const auto is = [&](const char* name, const Text& a, const Text& b) { return l.Yes(name, a, b); };
        Text t = u"ab";
        const bool joined = l.Get<Text>("ConcatEqual_StrStr", Changed{ t }, Text(u"c")) == u"abc" && t == u"abc";
        l.Expect(joined && of("Concat_StrStr", u"a", u"b") == u"ab" && of("At_StrStr", u"a", u"b") == u"a b", "one after the other");
        l.Expect(is("Less_StrStr", u"a", u"b") && !is("Greater_StrStr", u"a", u"b") && is("LessEqual_StrStr", u"a", u"a") && is("GreaterEqual_StrStr", u"a", u"a") && is("EqualEqual_StrStr", u"a", u"a") && is("NotEqual_StrStr", u"a", u"A") && is("ComplementEqual_StrStr", u"a", u"A"),
            "in order");
        const auto in = [&](const Text& a, const Text& b, bool right, bool any, int32_t from) { return l.Get<int32_t>("InStr", a, b, right, any, from); };
        l.Expect(in(u"banana", u"an", false, false, -1) == 1 && in(u"banana", u"an", false, false, 2) == 3 && in(u"banana", u"an", true, false, -1) == 3 && in(u"banana", u"an", true, false, 4) == 1 && in(u"baNAna", u"nA", false, true, -1) == 2, "a text in another");
        l.Expect(in(u"banana", u"x", false, false, -1) == -1 && in(u"", u"x", false, false, 0) == -1 && in(u"a", u"", false, true, -1) == -1 && in(u"a", u"b", true, false, -1) == -1, "or not");
        l.Expect(l.Get<Text>("Mid", Text(u"banana"), 2, 3) == u"nan" && l.Get<Text>("Mid", Text(u"banana"), 9, 3).empty() && l.Get<Text>("Left", Text(u"banana"), 2) == u"ba" && l.Get<Text>("Left", Text(u"a"), -2).empty() && l.Get<Text>("Right", Text(u"banana"), 2) == u"na"
                     && l.Get<int32_t>("Len", Text(u"abc")) == 3,
            "parts of it");
        l.Expect(l.Get<Text>("Caps", Text(u"a\u00e9\u00f7\u009c\u00ff1")) == Text{ u'A', char16_t(0xC9), char16_t(0xF7), char16_t(140), char16_t(159), u'1' }, "in large letters");
        Text large{ u'A', char16_t(0xC9), char16_t(0xD0), char16_t(140), char16_t(159), u'1' };
        l.Expect(l.Get<Text>("Locs", Changed{ large }) == Text{ u'a', char16_t(0xE9), char16_t(0xD0), char16_t(156), char16_t(255), u'1' }, "and in small ones");
        l.Expect(l.Get<Text>("Chr", 65) == u"A" && l.Get<Text>("Chr", 0).empty() && l.Get<int32_t>("Asc", Text(u"A")) == 65 && l.Get<int32_t>("Asc", Text()) == 0, "one letter");
        const auto change = [&](bool matters) { return l.Get<Text>("Repl", Text(u"one ONE"), Text(u"one"), Text(u"two"), matters); };
        l.Expect(change(true) == u"two ONE" && change(false) == u"two two" && l.Refuses("never ends", "Repl", Text(u"a"), Text(), Text(u"b"), true), "one word for another");
        struct Pieces // gone at the end, also when the checks begin anew
        {
            Library& l;
            ScriptArray all;
            ~Pieces()
            {
                if (const ScriptFunction* const f = l.machine->FindFunction(*l.self, l.machine->NameFrom(u"ParseStringIntoArray")))
                    DestroyValue(*f->parameters[1], reinterpret_cast<std::byte*>(&all));
            }
        } held{ l, {} };
        ScriptArray& pieces = held.all;
        const auto split = [&](bool cull) {
            l.Get<bool>("ParseStringIntoArray", Text(u"a,,b"), Changed{ pieces }, Text(u","), cull);
            Text all;
            for (int32_t i = 0; i < pieces.count; i++)
                all += reinterpret_cast<const Text*>(pieces.data)[i] + u"|";
            return all;
        };
        l.Expect(split(false) == u"a||b|" && split(true) == u"a|b|", "in pieces");
    }

    void Things(Library& l)
    {
        ScriptObject* const me = l.self;
        const auto called = [&](const char16_t* n) { return l.machine->NameFrom(n); };
        const auto load = [&](const char16_t* n) { return l.world->Load(n); };
        ScriptObject *const object = load(u"Core.Object"), *const child = load(u"Core.Child"), *const nobody = nullptr;
        l.Expect(l.Yes("EqualEqual_NameName", called(u"a"), called(u"A")) && l.Yes("NotEqual_NameName", called(u"a"), called(u"b")), "names");
        l.Expect(l.Yes("EqualEqual_ObjectObject", me, me) && !l.Yes("NotEqual_ObjectObject", me, me) && l.Yes("NotEqual_InterfaceInterface", me, nobody) && !l.Yes("EqualEqual_InterfaceInterface", me, nobody), "the same or not");
        l.Expect(l.Yes("IsA", called(u"Child")) && l.Yes("IsA", called(u"Object")) && !l.Yes("IsA", called(u"Other")) && !l.Yes("IsPendingKill"), "what it is");
        l.Expect(l.Yes("ClassIsChildOf", child, object) && !l.Yes("ClassIsChildOf", object, child) && !l.Yes("ClassIsChildOf", nobody, object), "a class of a class");
        l.Expect(l.Get<Text>("PathName", child) == u"Core.Child" && l.Get<Text>("PathName", nobody) == u"None", "where it is");
        const auto find = [&](const char* how, const char16_t* path, ScriptObject* of) { return l.Get<ScriptObject*>(how, Text(path), of); };
        l.Expect(find("FindObject", u"Core.Child", nobody) == child && find("DynamicLoadObject", u"Core.Child", object) == child && !find("DynamicLoadObject", u"Child", nobody) && !find("FindObject", u"Core.Child", child), "found by its path");
        l.Expect(l.Refuses("from the settings", "DynamicLoadObject", Text(u"engine-ini:A.B"), nobody), "or by a setting");
    }

    void All(Library& l) { Whole(l), RealNumbers(l), Places(l), Turns(l), Words_(l), Things(l); }
}

int main()
{
    Noted noted;
    for (;;)
        try
        {
            Library l(noted);
            All(l);
            std::printf("%s%d failures\n", l.said.c_str(), l.failures);
            return l.failures ? 1 : 0;
        }
        catch (const Noted::Again&)
        {
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n1 failures\n", e.what());
            return 1;
        }
}
