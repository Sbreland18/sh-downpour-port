// What scripts can say, one instruction after the other, with a small package made here and no game data: conversions, lists, structures, delegates,
// things that are not there, parameters that are left out. machine_test.cpp has whole functions and states; the comparison with the original is
// NativeScriptTest.

#include "machine.h"
#include "test_words.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        g_failures += !ok;
    }

    constexpr uint32_t kAndNumber = 130, kOrNumber = 132, kSingular = 0x20;
    constexpr uint64_t kMayBeLeftOut = 0x10;

    struct Script : Code // code with more words
    {
        Script& Of(Op op, int32_t object) { return Variable(op, object), *this; }
        Script& Real(float v) { return Do(Op::FloatConstant), bytes.U32(std::bit_cast<uint32_t>(v)), *this; }
        Script& Small(uint32_t v) { return Do(Op::ByteConstant), bytes.U8(v), *this; }
        Script& Vector(float x, float y, float z)
        {
            Do(Op::VectorConstant);
            for (const float v : { x, y, z })
                bytes.U32(std::bit_cast<uint32_t>(v));
            return *this;
        }
        Script& Turn(int32_t pitch, int32_t yaw, int32_t roll)
        {
            Do(Op::RotationConstant);
            for (const int32_t v : { pitch, yaw, roll })
                bytes.U32(uint32_t(v));
            return *this;
        }
        Script& Member(int32_t member, int32_t structure, uint32_t copy_and_changed = 0)
        {
            Do(Op::StructMember), bytes.U32(uint32_t(member)), bytes.U32(uint32_t(structure)), bytes.U16(copy_and_changed), objects += 2;
            return *this;
        }
        // What follows Op::Context and its object
        Script& Value(int32_t variable, uint32_t kind) { return bytes.U16(0), bytes.U32(uint32_t(variable)), bytes.U8(kind), objects++, *this; }
        Script& Delegate(int32_t variable, const char* name, bool local = false) // the parameters and their end follow
        {
            Do(Op::DelegateCall), bytes.U8(local), bytes.U32(uint32_t(variable)), objects++, maker.PutName(bytes, name);
            return *this;
        }
        Script& Function(int32_t f) { return Of(Op::FinalFunction, f); }
        Script& End() { return Do(Op::EndOfParameters), *this; }
        Script& Also(Op op) { return Do(op), *this; }
        Script& Number(uint32_t v) { return Int(v), *this; }
        Script& Called(const char* n) { return Name(n), *this; }
        Script& Says(const char* t) { return Text(t), *this; }
        Script& Short(uint32_t v) { return bytes.U16(v), *this; }
        Script& Byte(uint32_t v) { return bytes.U8(v), *this; }
    };

    struct Test
    {
        Maker m;
        Builder build{ m };
        int32_t root = m.Add("Class", "Object", 0), base = 0, cls = 0;
        Types t{ m, build, root };
        Words words{ t, {} };
        std::vector<Member> pair, own;
        int32_t pair_type = 0;
        std::vector<std::pair<const char*, int32_t>> functions;
        ScriptProgram program;
        std::unique_ptr<ObjectWorld> world;
        std::unique_ptr<ScriptMachine> machine;
        ScriptObject *self = nullptr, *other = nullptr;

        int32_t Own(const std::string& name) const
        {
            for (const Member& v : own)
                if (name == v.name)
                    return v.object;
            throw std::runtime_error("the test has no variable " + name);
        }
        using Write = std::function<void(Script&, const std::vector<Member>&)>;
        int32_t Add(const char* name, const std::string& result, const Write& write, const std::string& given = "", const std::string& locals = "", uint32_t number = 0, uint32_t more = 0, uint64_t of_given = 0)
        {
            std::vector<Member> all = words(given);
            for (Member& v : all)
                v.flags |= kParameter | of_given;
            for (Member& v : words(result))
                v.flags |= kParameter | kResult, all.push_back(v);
            for (const Member& v : words(locals))
                all.push_back(v);
            const Builder::Function f = build.Add(cls, name, number, (write ? kDefined : kNative) | more, all, [&](Code& c, const std::vector<Member>& v) {
                Script s{ { c.maker, {} } };
                if (write)
                    write(s, v);
                c.bytes = s.bytes, c.objects = s.objects;
            });
            functions.push_back({ name, f.object });
            return f.object;
        }
        // A function that only gives back a value
        int32_t Gives(const char* name, const std::string& result, const std::function<void(Script&)>& what)
        {
            return Add(name, result, [&](Script& s, const std::vector<Member>&) { s.Do(Op::Return), what(s); });
        }
        int32_t Does(const char* name, const std::function<void(Script&)>& what)
        {
            return Add(name, "", [&](Script& s, const std::vector<Member>&) { what(s), s.Do(Op::Return).Do(Op::Nothing); });
        }

        // The language's own functions come first, so that the numbers are known; then `write` adds what is tested
        explicit Test(const std::function<void(Test&)>& write)
        {
            std::vector<Member> basics;
            const Builder::Class object = build.AddClass("Object", 0, basics, {}, 0, "None", root);
            m.PutName(m.Data(object.defaults), "None");
            words.Usual();
            pair = { Whole("A"), Real("B") };
            pair_type = m.Add("ScriptStruct", "Pair", 0);
            const int32_t first = build.Variables(pair_type, pair, 0);
            Code none{ m, {} };
            build.Begin(pair_type, false, first, &none), m.Data(pair_type).U32(0), m.PutName(m.Data(pair_type), "None");
            words.structures["Pair"] = pair_type;
            base = m.Add("Class", "Base", 0), cls = m.Add("Class", "Test", 0);
            own = words("whole: Count real: Much text: Label flag: Yes byte: Letter name: Tag wholes: Numbers list-Pair: Pairs Pair: Two Same one: Other delegate: Told Vector: Place things: Things");
            own.push_back({ "Three", "IntProperty", 0, 0, 0, 3 });
            const Builder::Class b = build.AddClass("Base", root, own, {}, 0, "None", base);
            m.PutName(m.Data(b.defaults), "None");
            Add("AndAnd_BoolBool", "flag: ReturnValue", {}, "flag: A B", "", kAndNumber), Add("OrOr_BoolBool", "flag: ReturnValue", {}, "flag: A B", "", kOrNumber);
            write(*this);
            std::vector<Member> no_more;
            const Builder::Class c = build.AddClass("Test", base, no_more, functions, 0, "None", cls);
            m.PutName(m.Data(c.defaults), "None");
            std::string error;
            auto package = Package::Parse(m.Finish(), error);
            if (!package || !program.Add(u"Core", std::move(*package), error))
                throw std::runtime_error(error);
            world = std::make_unique<ObjectWorld>(program), machine = std::make_unique<ScriptMachine>(program, *world);
            self = world->Create(program.Find(u"Core.Test"), u"Self"), other = world->Create(program.Find(u"Core.Test"), u"Other");
        }

        ScriptName Name(const char16_t* n) { return machine->NameFrom(n); }
        template <typename T> T& At(ScriptObject& o, const char16_t* n) { return *reinterpret_cast<T*>(o.data + o.type->by_name.at(Name(n))->offset); }
        template <typename T> T* List(const char16_t* n) { return reinterpret_cast<T*>(At<ScriptArray>(*self, n).data); }
        int32_t Count(const char16_t* n) { return At<ScriptArray>(*self, n).count; }
        template <typename T, typename... P> T Get(const char16_t* n, P... given)
        {
            const ScriptFunction* const f = machine->FindFunction(*self, Name(n));
            if (!f)
                throw std::runtime_error("the test has no such function");
            alignas(16) std::byte block[256]{};
            size_t i = 0;
            ((std::memcpy(block + f->parameters[i++]->offset, &given, sizeof(P))), ...);
            T result{};
            machine->ClearWarnings();
            machine->Call(*self, *f, block, f->result ? reinterpret_cast<std::byte*>(&result) : nullptr);
            return result;
        }
        void Run(const char16_t* n) { Get<int32_t>(n); }
        size_t Warned() const { return machine->Warnings().size(); }
        bool Refuses(const char16_t* n, const char* why)
        {
            try
            {
                Run(n);
            }
            catch (const std::exception& e)
            {
                if (std::strstr(e.what(), why))
                    return true;
                std::printf("      it says: %s\n", e.what());
            }
            return false;
        }
    };

    void Conversions()
    {
        std::deque<std::string> names;
        Test t([&](Test& a) {
            const auto cast = [&](const char* name, uint32_t kind, const char* result, const std::function<void(Script&)>& from) {
                a.Gives(name, std::string(result) + ": ReturnValue", [&](Script& s) { s.Also(Op::Cast).Byte(kind), from(s); });
            };
            const auto letter = [](uint32_t v) { return [v](Script& s) { s.Small(v); }; };
            const auto whole = [](int32_t v) { return [v](Script& s) { s.Number(uint32_t(v)); }; };
            const auto real = [](float v) { return [v](Script& s) { s.Real(v); }; };
            const auto text = [](const char* v) { return [v](Script& s) { s.Says(v); }; };
            const auto yes = [](Script& s) { s.Also(Op::True); };
            const auto me = [](Script& s) { s.Also(Op::Self); };
            const auto nothing = [](Script& s) { s.Also(Op::NoObject); };
            const auto called = [](const char* v) { return [v](Script& s) { s.Called(v); }; };
            const auto place = [](float x) { return [x](Script& s) { s.Vector(x, 2.5f, -1); }; };
            const auto turn = [](int32_t yaw) { return [yaw](Script& s) { s.Turn(0, yaw, 0x10000); }; };
            cast("Interface", 0x36, "one", me), cast("InterfaceYes", 0x38, "flag", me), cast("TurnVector", 0x39, "Vector", turn(0x4000));
            cast("ByteInt", 0x3A, "whole", letter(200)), cast("ByteYes", 0x3B, "flag", letter(2)), cast("ByteReal", 0x3C, "real", letter(3));
            cast("IntByte", 0x3D, "byte", whole(0x1FF)), cast("IntYes", 0x3E, "flag", whole(-4)), cast("IntReal", 0x3F, "real", whole(-4));
            cast("YesByte", 0x40, "byte", yes), cast("YesInt", 0x41, "whole", yes), cast("YesReal", 0x42, "real", yes);
            cast("RealByte", 0x43, "byte", real(65.9f)), cast("RealInt", 0x44, "whole", real(-2.9f)), cast("RealYes", 0x45, "flag", real(0.5f));
            cast("ObjectYes", 0x47, "flag", nothing), cast("NameYes", 0x48, "flag", called("Tree"));
            cast("TextByte", 0x49, "byte", text("12")), cast("TextInt", 0x4A, "whole", text("-12x")), cast("TextYes", 0x4B, "flag", text("yes")), cast("TextNo", 0x4B, "flag", text("FALSE")), cast("TextOne", 0x4B, "flag", text("1")), cast("TextReal", 0x4C, "real", text("2.5"));
            cast("VectorYes", 0x4F, "flag", place(0)), cast("TurnYes", 0x51, "flag", turn(5)), cast("TurnNo", 0x51, "flag", turn(0x20000));
            cast("ByteText", 0x52, "text", letter(7)), cast("IntText", 0x53, "text", whole(-7)), cast("YesText", 0x54, "text", yes), cast("RealText", 0x55, "text", real(1.25f));
            cast("ObjectText", 0x56, "text", nothing), cast("SelfText", 0x56, "text", me), cast("NameText", 0x57, "text", called("Tree#3")), cast("VectorText", 0x58, "text", place(1)), cast("TurnText", 0x59, "text", turn(-9));
            cast("TextName", 0x60, "name", text("Door_4")), cast("Unknown", 0x7F, "whole", whole(1));
        });
        const auto text = [&](const char16_t* n) { return t.Get<std::u16string>(n); };
        const std::array<float, 3> way = t.Get<std::array<float, 3>>(u"TurnVector");
        Expect(t.Get<ScriptObject*>(u"Interface") == t.self && t.Get<bool>(u"InterfaceYes") && std::fabs(way[0]) < 1e-4f && way[1] == 1, "an interface, and a turn as a way");
        Expect(t.Get<int32_t>(u"ByteInt") == 200 && t.Get<bool>(u"ByteYes") && t.Get<float>(u"ByteReal") == 3 && t.Get<uint8_t>(u"IntByte") == 0xFF && t.Get<bool>(u"IntYes") && t.Get<float>(u"IntReal") == -4, "from bytes and whole numbers");
        Expect(t.Get<uint8_t>(u"YesByte") == 1 && t.Get<int32_t>(u"YesInt") == 1 && t.Get<float>(u"YesReal") == 1 && t.Get<uint8_t>(u"RealByte") == 65 && t.Get<int32_t>(u"RealInt") == -2 && t.Get<bool>(u"RealYes"), "from yes and real numbers");
        Expect(!t.Get<bool>(u"ObjectYes") && t.Get<bool>(u"NameYes") && t.Get<uint8_t>(u"TextByte") == 12 && t.Get<int32_t>(u"TextInt") == -12 && t.Get<float>(u"TextReal") == 2.5f, "from names and texts");
        Expect(t.Get<bool>(u"TextYes") && !t.Get<bool>(u"TextNo") && t.Get<bool>(u"TextOne") && t.Get<bool>(u"VectorYes") && t.Get<bool>(u"TurnYes") && !t.Get<bool>(u"TurnNo"), "to yes or no; whole turns are none");
        Expect(text(u"ByteText") == u"7" && text(u"IntText") == u"-7" && text(u"YesText") == u"True" && text(u"RealText") == u"1.2500" && text(u"ObjectText") == u"None" && text(u"NameText") == u"Tree_2", "to texts");
        Expect(text(u"VectorText") == u"1.00,2.50,-1.00" && text(u"TurnText") == u"0,-9,65536" && !text(u"SelfText").empty() && t.Get<ScriptName>(u"TextName") == t.Name(u"Door_4"), "places, turns and names");
        Expect(t.Refuses(u"Unknown", "conversion 127"), "one that nobody knows");
    }

    void Structures()
    {
        Test t([](Test& a) {
            const int32_t two = a.Own("Two"), three = a.Own("Three"), member = a.pair[0].object;
            const auto mine = [](Script& s, int32_t v) -> Script& { return s.Of(Op::InstanceVariable, v); };
            a.Gives("Reads", "whole: ReturnValue", [&](Script& s) { mine(s.Member(member, a.pair_type), two); });
            a.Gives("ReadsCopy", "real: ReturnValue", [&](Script& s) { mine(s.Member(a.pair[1].object, a.pair_type, 0x100), two); });
            a.Does("Writes", [&](Script& s) { mine(s.Also(Op::Let).Member(member, a.pair_type, 1), two).Number(9); });
            a.Does("WritesInList", [&](Script& s) { mine(s.Also(Op::Let).Member(member, a.pair_type, 1).Also(Op::DynamicArrayElement).Number(1), a.Own("Pairs")).Number(5); });
            a.Gives("Same", "flag: ReturnValue", [&](Script& s) { mine(mine(s.Of(Op::StructEqual, a.pair_type), two), a.Own("Same")); });
            a.Gives("Differs", "flag: ReturnValue", [&](Script& s) { mine(mine(s.Of(Op::StructNotEqual, a.pair_type), two), a.Own("Same")); });
            a.Gives("Second", "whole: ReturnValue", [&](Script& s) { mine(s.Also(Op::ArrayElement).Number(1), three); });
            a.Gives("Far", "whole: ReturnValue", [&](Script& s) { mine(s.Also(Op::ArrayElement).Number(9), three); });
            a.Does("SetsBefore", [&](Script& s) { mine(s.Also(Op::Let).Also(Op::ArrayElement).Number(uint32_t(-1)), three).Number(70); });
            a.Gives("Usual", "whole: ReturnValue", [&](Script& s) { s.Of(Op::DefaultVariable, a.Own("Count")); });
            a.Does("SetsFlag", [&](Script& s) { mine(s.Also(Op::LetBool).Also(Op::BoolVariable), a.Own("Yes")).Also(Op::True); });
            a.Gives("Chooses", "whole: ReturnValue", [&](Script& s) { mine(s.Also(Op::Conditional).Also(Op::BoolVariable), a.Own("Yes")).Short(0).Number(1).Short(0).Number(2); });
            a.Gives("Small", "whole: ReturnValue", [&](Script& s) { s.Also(Op::SmallIntConstant).Byte(44); });
        });
        struct Pair
        {
            int32_t a;
            float b;
        };
        t.At<Pair>(*t.self, u"Two") = { 3, 1.5f }, t.At<Pair>(*t.self, u"Same") = { 3, 1.5f };
        Expect(t.Get<int32_t>(u"Reads") == 3 && t.Get<float>(u"ReadsCopy") == 1.5f && t.Get<bool>(u"Same") && !t.Get<bool>(u"Differs"), "a member of a structure");
        t.Run(u"Writes");
        Expect(t.At<Pair>(*t.self, u"Two").a == 9 && !t.Get<bool>(u"Same") && t.Get<bool>(u"Differs"), "changed");
        t.Run(u"WritesInList");
        Expect(t.Count(u"Pairs") == 0, "a member in a list does not make it longer");
        int32_t* const three = &t.At<int32_t>(*t.self, u"Three");
        three[0] = 5, three[1] = 6, three[2] = 7;
        const bool second = t.Get<int32_t>(u"Second") == 6 && t.Warned() == 0, far = t.Get<int32_t>(u"Far") == 7 && t.Warned() == 1;
        t.Run(u"SetsBefore");
        Expect(second && far && three[0] == 70 && t.Warned() == 1, "several values in one; outside it is the nearest");
        t.At<int32_t>(*t.self, u"Count") = 12, t.At<int32_t>(*t.machine->Use(t.machine->DefaultObject(t.world->Refer(t.self->type->id.package, t.self->type->id.object))), u"Count") = 4;
        Expect(t.Get<int32_t>(u"Usual") == 4, "the usual value");
        const bool before = t.Get<int32_t>(u"Chooses") == 2;
        t.Run(u"SetsFlag");
        Expect(before && t.Get<int32_t>(u"Chooses") == 1 && t.Get<int32_t>(u"Small") == 44, "one of two");
    }

    void Lists()
    {
        Test t([](Test& a) {
            const int32_t numbers = a.Own("Numbers"), pairs = a.Own("Pairs");
            const auto mine = [](Script& s, int32_t v) -> Script& { return s.Of(Op::InstanceVariable, v); };
            const auto length = [&](const char* name, int32_t to) { a.Does(name, [&](Script& s) { mine(s.Also(Op::Let).Also(Op::DynamicArrayLength), numbers).Number(uint32_t(to)); }); };
            length("Longer", 4), length("Shorter", 1), length("Negative", -1), length("Endless", 0x7FFFFFFF);
            const auto change = [&](const char* name, Op op, std::vector<int32_t> with) {
                a.Does(name, [&](Script& s) {
                    mine(s.Also(op), numbers);
                    for (const int32_t v : with)
                        s.Number(uint32_t(v));
                    s.End();
                });
            };
            change("AddNone", Op::DynamicArrayAdd, { 0 }), change("AddLess", Op::DynamicArrayAdd, { -2 }), change("InsertNone", Op::DynamicArrayInsert, { 0, 0 }), change("InsertLess", Op::DynamicArrayInsert, { 0, -1 });
            change("InsertFar", Op::DynamicArrayInsert, { 50, 1 }), change("InsertBefore", Op::DynamicArrayInsert, { -5, 1 }), change("RemoveNone", Op::DynamicArrayRemove, { 0, 0 }), change("RemoveLess", Op::DynamicArrayRemove, { 0, -3 });
            const auto item = [&](const char* name, int32_t at) {
                a.Gives(name, "whole: ReturnValue", [&](Script& s) { mine(s.Also(Op::DynamicArrayInsertItem), numbers).Short(0).Number(uint32_t(at)).Number(77).End(); });
            };
            item("Item", 1), item("ItemFar", 9);
            const auto find = [&](const char* name, const char* member, int32_t what) {
                a.Gives(name, "whole: ReturnValue", [&](Script& s) { mine(s.Also(Op::DynamicArrayFindStruct), pairs).Short(0).Called(member).Number(uint32_t(what)).End(); });
            };
            find("FindTwo", "A", 2), find("FindNine", "A", 9), find("FindOdd", "C", 1);
            // foreach Numbers(each, index) { Count += index * 0 + each } with the index in the variable Letter's place
            a.Add("Each", "whole: ReturnValue", [&](Script& s, const std::vector<Member>& v) {
                mine(s.Also(Op::DynamicArrayIterator), numbers).Of(Op::LocalVariable, v[1].object).Byte(1).Of(Op::LocalVariable, v[2].object).Short(0);
                const size_t end = s.bytes.data.size() - 2;
                s.Also(Op::Let).Of(Op::InstanceVariable, a.Own("Count")).Of(Op::LocalVariable, v[2].object);
                s.Do(Op::IteratorNext), s.Land(end), s.Do(Op::IteratorPop);
                s.Also(Op::Return).Of(Op::LocalVariable, v[1].object);
            }, "", "whole: Each Index");
            a.Add("EachReturns", "whole: ReturnValue", [&](Script& s, const std::vector<Member>& v) {
                mine(s.Also(Op::DynamicArrayIterator), numbers).Of(Op::LocalVariable, v[1].object).Byte(0).Also(Op::EmptyParameter).Short(0);
                const size_t end = s.bytes.data.size() - 2;
                s.Also(Op::Return).Of(Op::LocalVariable, v[1].object), s.Do(Op::IteratorNext), s.Land(end), s.Do(Op::IteratorPop), s.Also(Op::Return).Number(0);
            }, "", "whole: Each");
            a.Does("Falls", [&](Script& s) { s.Do(Op::IteratorNext); });
            a.Gives("OfNobody", "whole: ReturnValue", [&](Script& s) { mine(s.Also(Op::DynamicArrayFind).Also(Op::Context), a.Own("Other")).Value(numbers, 0).Of(Op::InstanceVariable, numbers).Short(0).Number(1).End(); });
            a.Does("AddsToNobody", [&](Script& s) { mine(s.Also(Op::DynamicArrayAdd).Also(Op::Context), a.Own("Other")).Value(numbers, 0).Of(Op::InstanceVariable, numbers).Number(1).End(); });
            a.Does("InsertsAtNobody", [&](Script& s) { mine(s.Also(Op::DynamicArrayInsert).Also(Op::Context), a.Own("Other")).Value(numbers, 0).Of(Op::InstanceVariable, numbers).Number(1).Number(1).End(); });
        });
        const auto numbers = [&] { return t.List<int32_t>(u"Numbers"); };
        t.Run(u"Longer");
        const bool longer = t.Count(u"Numbers") == 4 && numbers()[3] == 0;
        t.Run(u"Shorter");
        Expect(longer && t.Count(u"Numbers") == 1 && t.Refuses(u"Negative", "negative length") && t.Refuses(u"Endless", "impossible length"), "a list of another length");
        const auto quiet = [&](const char16_t* n, size_t warnings, int32_t count) { return t.Run(n), t.Warned() == warnings && t.Count(u"Numbers") == count; };
        Expect(quiet(u"AddNone", 0, 1) && quiet(u"AddLess", 1, 1) && quiet(u"InsertNone", 0, 1) && quiet(u"InsertLess", 1, 1) && quiet(u"RemoveNone", 0, 1) && quiet(u"RemoveLess", 1, 1), "nothing, and less than that");
        numbers()[0] = 5;
        Expect(quiet(u"InsertFar", 1, 2) && numbers()[0] == 5 && quiet(u"InsertBefore", 1, 3) && numbers()[1] == 5, "outside it is the end that is nearer");
        Expect(t.Get<int32_t>(u"Item") == 1 && numbers()[1] == 77 && t.Count(u"Numbers") == 4 && t.Refuses(u"ItemFar", "outside the list"), "an item between others");
        Expect(t.Get<int32_t>(u"Each") == 0 && t.At<int32_t>(*t.self, u"Count") == 3 && t.Refuses(u"Falls", "instruction 49"), "each item with its number");
        Expect(t.Refuses(u"EachReturns", "a return inside a loop"), "a loop that is left without its end");
        ScriptArray& pairs = t.At<ScriptArray>(*t.self, u"Pairs");
        ResizeArray(*t.self->type->by_name.at(t.Name(u"Pairs"))->element, pairs, 3);
        for (int32_t i = 0; i < 3; i++)
            reinterpret_cast<int32_t*>(pairs.data)[i * 2] = i;
        Expect(t.Get<int32_t>(u"FindTwo") == 2 && t.Get<int32_t>(u"FindNine") == -1 && t.Refuses(u"FindOdd", "does not have"), "found by one member");
        Expect(t.Get<int32_t>(u"OfNobody") == -1 && t.Warned() == 1 && (t.Run(u"AddsToNobody"), t.Warned()) == 1 && (t.Run(u"InsertsAtNobody"), t.Warned()) == 1, "the list of nobody");
    }

    void Nobody()
    {
        Test t([](Test& a) {
            const int32_t nobody = a.Own("Other");
            const auto read = [&](const char* name, const char* result, const char* variable, uint32_t kind, bool by_kind) {
                a.Gives(name, std::string(result) + ": ReturnValue", [&](Script& s) { s.Also(Op::Context).Of(Op::InstanceVariable, nobody).Value(by_kind ? 0 : a.Own(variable), kind).Of(Op::InstanceVariable, a.Own(variable)); });
            };
            read("Count1", "whole", "Count", 0, false), read("Letter1", "byte", "Letter", 1, true), read("Count2", "whole", "Count", 2, true), read("Yes3", "flag", "Yes", 3, true), read("Much4", "real", "Much", 4, true);
            read("Tag6", "name", "Tag", 6, true), read("None0", "whole", "Count", 0, true), read("Odd", "whole", "Count", 5, true);
            a.Does("Sets", [&](Script& s) { s.Also(Op::Let).Also(Op::Context).Of(Op::InstanceVariable, nobody).Value(a.Own("Count"), 0).Of(Op::InstanceVariable, a.Own("Count")).Number(6); });
            a.Gives("UsualOf", "whole: ReturnValue", [&](Script& s) { s.Also(Op::ClassContext).Of(Op::ObjectConstant, a.cls).Value(a.Own("Count"), 0).Of(Op::DefaultVariable, a.Own("Count")); });
            a.Gives("IsTest", "one: ReturnValue", [&](Script& s) { s.Of(Op::DynamicCast, a.cls).Of(Op::InstanceVariable, nobody); });
            a.Gives("IsStructure", "one: ReturnValue", [&](Script& s) { s.Of(Op::MetaCast, a.cls).Of(Op::ObjectConstant, a.base); });
            a.Gives("IsClass", "one: ReturnValue", [&](Script& s) { s.Of(Op::MetaCast, a.base).Of(Op::ObjectConstant, a.cls); });
            a.Gives("NewOfNothing", "one: ReturnValue", [&](Script& s) { s.Also(Op::New).Also(Op::NoObject).Also(Op::NoObject).Also(Op::IntZero).Also(Op::NoObject).Also(Op::NoObject); });
            a.Does("Missing", [&](Script& s) { s.Do(Op::VirtualFunction), s.maker.PutName(s.bytes, "NoSuchThing"), s.End(); });
        });
        t.At<int32_t>(*t.self, u"Count") = 5, t.At<int32_t>(*t.other, u"Count") = 8;
        const auto zero = [&]<typename T>(const char16_t* n, T) { return t.Get<T>(n) == T{} && t.Warned() == 1; };
        Expect(zero(u"Count1", int32_t{}) && zero(u"Letter1", uint8_t{}) && zero(u"Count2", int32_t{}) && zero(u"Yes3", false) && zero(u"Much4", 0.0f) && zero(u"Tag6", ScriptName{}) && zero(u"None0", int32_t{}), "what nobody has is nothing");
        t.Run(u"Sets");
        Expect(t.Warned() >= 1 && t.Refuses(u"Odd", "of kind 5"), "and can't be set");
        const bool none = !t.Get<ScriptObject*>(u"IsTest");
        t.At<ScriptObject*>(*t.self, u"Other") = t.other;
        const bool is = t.Get<ScriptObject*>(u"IsTest") == t.other;
        t.Run(u"Sets");
        Expect(none && is && t.At<int32_t>(*t.other, u"Count") == 6 && t.At<int32_t>(*t.self, u"Count") == 5 && t.Get<int32_t>(u"Count1") == 6, "somebody else");
        Expect(t.Get<int32_t>(u"UsualOf") == 0 && !t.Get<ScriptObject*>(u"IsStructure") && t.Get<ScriptObject*>(u"IsClass"), "classes");
        Expect(!t.Get<ScriptObject*>(u"NewOfNothing") && t.Warned() == 1 && t.Refuses(u"Missing", "no function NoSuchThing"), "what there is not");
        t.At<ScriptObject*>(*t.self, u"Other") = t.machine->Use(t.machine->DefaultObject(t.world->Refer(t.self->type->id.package, t.self->type->id.object)));
        Expect(t.Get<ScriptObject*>(u"IsTest") != nullptr, "a pattern is one, too");
    }

    void Delegates()
    {
        Test t([](Test& a) {
            const int32_t told = a.Own("Told");
            const auto mine = [&](Script& s) -> Script& { return s.Of(Op::InstanceVariable, told); };
            const auto instance = [](Script& s, const char* name) -> Script& { return s.Do(Op::InstanceDelegate), s.maker.PutName(s.bytes, name), s; };
            a.Gives("First", "whole: ReturnValue", [](Script& s) { s.Number(1); });
            a.Gives("Second", "whole: ReturnValue", [](Script& s) { s.Number(2); });
            a.Does("Sets", [&](Script& s) { instance(mine(s.Also(Op::LetDelegate)), "First"); });
            a.Does("Clears", [&](Script& s) { mine(s.Also(Op::LetDelegate)).Also(Op::EmptyDelegate); });
            a.Gives("Calls", "whole: ReturnValue", [&](Script& s) { s.Delegate(told, "Second").End(); });
            a.Gives("IsFirst", "flag: ReturnValue", [&](Script& s) { instance(mine(s.Also(Op::DelegateEqualsFunction)), "First").End(); });
            a.Gives("IsNotFirst", "flag: ReturnValue", [&](Script& s) { instance(mine(s.Also(Op::DelegatesNotEqual)), "First").End(); });
            a.Gives("Value", "delegate: ReturnValue", [&](Script& s) { s.Do(Op::DelegateProperty), s.maker.PutName(s.bytes, "Second"), s.bytes.U32(uint32_t(told)), s.objects++; });
            a.Gives("Missing", "whole: ReturnValue", [&](Script& s) { s.Delegate(told, "NoSuchThing").End(); });
        });
        Expect(t.Get<int32_t>(u"Calls") == 2 && t.Refuses(u"Missing", "for a delegate"), "without one it is the function of its own");
        const ScriptDelegate own = t.Get<ScriptDelegate>(u"Value");
        t.Run(u"Sets");
        const ScriptDelegate given = t.Get<ScriptDelegate>(u"Value");
        Expect(own.object == t.self && own.function == t.Name(u"Second") && given.object == t.self && given.function == t.Name(u"First"), "what is called");
        Expect(t.Get<int32_t>(u"Calls") == 1 && t.Get<bool>(u"IsFirst") && !t.Get<bool>(u"IsNotFirst"), "a function given to it");
        t.At<ScriptDelegate>(*t.self, u"Told").object = nullptr;
        Expect(t.Get<bool>(u"IsFirst") && t.Get<int32_t>(u"Calls") == 1, "one of the object itself");
        t.At<ScriptDelegate>(*t.self, u"Told").object = t.other;
        const bool others = !t.Get<bool>(u"IsFirst") && t.Get<int32_t>(u"Calls") == 1;
        t.other->pending_kill = true;
        Expect(others && t.Get<int32_t>(u"Calls") == 2 && t.At<ScriptDelegate>(*t.self, u"Told").function == ScriptName{}, "one of somebody who is gone");
        t.Run(u"Sets"), t.Run(u"Clears");
        Expect(t.At<ScriptDelegate>(*t.self, u"Told").function == ScriptName{}, "taken away");
    }

    void Flow()
    {
        Test t([](Test& a) {
            const auto count = [&](Script& s) -> Script& { return s.Of(Op::InstanceVariable, a.Own("Count")); };
            // switch (Count) { case 1: return 10; case 2: case 3: return 20; default: return 30; }
            const auto choose = [&](const char* name, uint32_t kind, const char* variable, const std::function<void(Script&, int32_t)>& value) {
                a.Add(name, "whole: ReturnValue", [&](Script& s, const std::vector<Member>&) {
                    s.Do(Op::Switch), s.bytes.U32(0), s.objects++, s.Byte(kind).Of(Op::InstanceVariable, a.Own(variable));
                    const auto next = [&](int32_t v) {
                        const size_t jump = s.Jump(Op::Case);
                        value(s, v);
                        return jump;
                    };
                    const size_t first = next(1);
                    s.Also(Op::Return).Number(10), s.Land(first);
                    const size_t second = next(2), third = 0;
                    (void)third;
                    s.Also(Op::Return).Number(20), s.Land(second);
                    s.Do(Op::Case), s.Short(0xFFFF), s.Also(Op::Return).Number(30);
                });
            };
            choose("Whole", 2, "Count", [](Script& s, int32_t v) { s.Number(uint32_t(v)); }), choose("Letter", 1, "Letter", [](Script& s, int32_t v) { s.Small(uint32_t(v)); });
            choose("Much", 4, "Much", [](Script& s, int32_t v) { s.Real(float(v)); }), choose("Named", 6, "Tag", [](Script& s, int32_t v) { s.Called(v == 1 ? "One" : "Two"); });
            choose("Odd", 9, "Count", [](Script& s, int32_t v) { s.Number(uint32_t(v)); });
            a.Does("Checks", [&](Script& s) { s.Do(Op::Assert), s.Short(12).Byte(0).Also(Op::BoolVariable).Of(Op::InstanceVariable, a.Own("Yes")); });
            a.Does("Goes", [](Script& s) { s.Also(Op::GotoLabel).Called("Nowhere"); });
            a.Add("Nothing", "whole: ReturnValue", [](Script& s, const std::vector<Member>& v) { s.Also(Op::Return).Of(Op::ReturnNothing, v[0].object); });
            const auto both = [&](const char* name, uint32_t number, Op left) {
                a.Gives(name, "flag: ReturnValue", [&](Script& s) { s.Native(number).Do(left).Do(Op::Skip), s.Short(0).Also(Op::BoolVariable).Of(Op::InstanceVariable, a.Own("Yes")).End(); });
            };
            both("And", kAndNumber, Op::True), both("AndNot", kAndNumber, Op::False), both("Or", kOrNumber, Op::False), both("OrYes", kOrNumber, Op::True);

            // int Left(optional int A = 7, optional int B) { return A; }
            const auto left = [&](const char* name, uint32_t which) {
                return a.Add(name, "whole: ReturnValue", [&](Script& s, const std::vector<Member>& v) {
                    s.Do(Op::DefaultParameter), s.Short(0).Number(7).Do(Op::EndOfDefaultParameter), s.Do(Op::Nothing);
                    s.Also(Op::Return).Of(Op::LocalVariable, v[which].object);
                }, "whole: A B", "", 0, 0, kMayBeLeftOut);
            };
            const int32_t one = left("Left", 0), two = left("LeftB", 1);
            const auto call = [&](const char* name, int32_t f, const std::function<void(Script&)>& with) { a.Gives(name, "whole: ReturnValue", [&](Script& s) { with(s.Function(f)), s.End(); }); };
            call("Neither", one, [](Script& s) { s.Also(Op::EmptyParameter).Also(Op::EmptyParameter); }), call("Fewer", one, [](Script&) {}), call("Other", two, [](Script& s) { s.Also(Op::EmptyParameter).Also(Op::EmptyParameter); });
            call("Given", one, [](Script& s) { s.Number(3).Also(Op::EmptyParameter); }), call("Many", one, [](Script& s) { s.Number(3).Number(3).Number(3); });
            const int32_t strict = a.Add("Strict", "whole: ReturnValue", [](Script& s, const std::vector<Member>& v) { s.Also(Op::Return).Of(Op::LocalVariable, v[0].object); }, "whole: A");
            call("TooFew", strict, [](Script&) {});
            // One that does not run while it runs
            a.Add("Once", "whole: ReturnValue", [&](Script& s, const std::vector<Member>&) {
                count(s.Also(Op::Let)).Also(Op::SmallIntConstant).Byte(1);
                s.Also(Op::Return), s.Do(Op::VirtualFunction), s.maker.PutName(s.bytes, "Once"), s.End();
            }, "", "", 0, kSingular);
            a.Add("NoEnd", "", [&](Script& s, const std::vector<Member>&) { count(s.Also(Op::Let)).Number(1); });
        });
        const auto set = [&](int32_t v) { t.At<int32_t>(*t.self, u"Count") = v, t.At<uint8_t>(*t.self, u"Letter") = uint8_t(v), t.At<float>(*t.self, u"Much") = float(v), t.At<ScriptName>(*t.self, u"Tag") = t.Name(v == 1 ? u"One" : v == 2 ? u"Two" : u"More"); };
        for (const auto& [value, result] : { std::pair(1, 10), std::pair(2, 20), std::pair(3, 30) })
        {
            set(value);
            bool all = true;
            for (const char16_t* n : { u"Whole", u"Letter", u"Much", u"Named" })
                all &= t.Get<int32_t>(n) == result;
            Expect(all, "one of several cases");
        }
        Expect(t.Refuses(u"Odd", "of kind 9"), "a choice between things of no kind");
        t.Run(u"Checks");
        const size_t wrong = t.Warned();
        const bool ands = !t.Get<bool>(u"And") && !t.Get<bool>(u"AndNot") && !t.Get<bool>(u"Or") && t.Get<bool>(u"OrYes");
        t.At<bool>(*t.self, u"Yes") = true, t.Run(u"Checks");
        Expect(wrong == 2 && t.Warned() == 0 && ands && t.Get<bool>(u"And") && !t.Get<bool>(u"AndNot") && t.Get<bool>(u"Or"), "what has to be so; and, or");
        t.Run(u"Goes");
        const size_t nowhere = t.Warned();
        Expect(nowhere == 1 && t.Get<int32_t>(u"Nothing") == 0 && t.Warned() == 1, "a label that is not there, and a function without a value");
        Expect(t.Get<int32_t>(u"Neither") == 7 && t.Get<int32_t>(u"Other") == 0 && t.Get<int32_t>(u"Given") == 3, "parameters that are left out");
        Expect(t.Get<int32_t>(u"Fewer") == 7 || t.Refuses(u"Fewer", ""), "all of them");
        Expect(t.Refuses(u"Many", "too many parameters") && t.Refuses(u"TooFew", "too few parameters"), "too many, and too few");
        Expect(t.Get<int32_t>(u"Once") == 0, "one that does not call itself");
        t.machine->limit = 100;
        Expect(t.Refuses(u"NoEnd", "without an end"), "one without a return");
    }
}

int main()
{
    for (void (*const part)() : { &Conversions, &Structures, &Lists, &Nobody, &Delegates, &Flow })
        try
        {
            part();
        }
        catch (const std::exception& e)
        {
            Expect(false, e.what());
        }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}
