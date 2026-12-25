// The script machine on a small package made here (no game data): a loop with a list, text, a state with its events, a stored
// state, and calls that must end with an error. The comparison with the original is NativeScriptTest.

#include "machine.h"

#include <cstdio>
#include <cstring>
#include <functional>

namespace
{
    using namespace Native;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    struct Bytes
    {
        std::vector<uint8_t> data;
        void U8(uint32_t v) { data.push_back(uint8_t(v)); }
        void U16(uint32_t v) { U8(v >> 8), U8(v); }
        void U32(uint32_t v) { U16(v >> 16), U16(v); }
        void Set32(size_t at, uint32_t v)
        {
            for (int i = 0; i < 4; i++)
                data[at + size_t(i)] = uint8_t(v >> (24 - 8 * i));
        }
        void Text(const std::string& s)
        {
            U32(uint32_t(s.size() + 1));
            data.insert(data.end(), s.begin(), s.end());
            U8(0);
        }
        void Add(const Bytes& b) { data.insert(data.end(), b.data.begin(), b.data.end()); }
    };

    // Makes the package. Objects are added first, so that code can refer to them by name; their data comes afterwards.
    class Maker
    {
    public:
        struct Object
        {
            std::string kind, name;
            int32_t outer = 0;
            uint64_t flags = 0;
            Bytes data;
        };

        uint32_t Name(const std::string& n)
        {
            for (size_t i = 0; i < m_names.size(); i++)
                if (m_names[i] == n)
                    return uint32_t(i);
            m_names.push_back(n);
            return uint32_t(m_names.size() - 1);
        }
        int32_t Add(const std::string& kind, const std::string& name, int32_t outer, uint64_t flags = 0)
        {
            m_objects.push_back({ kind, name, outer, flags, {} });
            return int32_t(m_objects.size());
        }
        Bytes& Data(int32_t object) { return m_objects[size_t(object) - 1].data; }
        void PutName(Bytes& b, const std::string& n) { b.U32(Name(n)), b.U32(0); }

        std::vector<uint8_t> Finish()
        {
            std::vector<std::string> kinds;
            const auto kind = [&](const std::string& k) -> int32_t { // -1 is the package Core, the classes follow
                for (size_t i = 0; i < kinds.size(); i++)
                    if (kinds[i] == k)
                        return -2 - int32_t(i);
                kinds.push_back(k);
                return -1 - int32_t(kinds.size());
            };
            Bytes exports;
            std::vector<size_t> places;
            for (const Object& o : m_objects)
            {
                int32_t cls = o.kind == "Class" ? 0 : 1; // an object of the class Object, which is the first
                if (o.kind != "Class" && o.kind != "Object")
                    cls = kind(o.kind);
                exports.U32(uint32_t(cls)), exports.U32(0), exports.U32(uint32_t(o.outer)), PutName(exports, o.name), exports.U32(0);
                exports.U32(uint32_t(o.flags >> 32)), exports.U32(uint32_t(o.flags));
                exports.U32(uint32_t(o.data.data.size()));
                places.push_back(exports.data.size());
                for (int i = 0; i < 1 + 1 + 1 + 4 + 1; i++)
                    exports.U32(0);
            }
            Bytes imports;
            for (int32_t i = -1; i < int32_t(kinds.size()); i++)
                PutName(imports, "Core"), PutName(imports, i < 0 ? "Package" : "Class"), imports.U32(uint32_t(i < 0 ? 0 : -1)), PutName(imports, i < 0 ? "Core" : kinds[size_t(i)]);

            Bytes w;
            w.U32(0x9E2A83C1), w.U32(756), w.U32(0), w.Text("None"), w.U32(0x8);
            const size_t tables = w.data.size();
            for (int i = 0; i < 6 + 5 + 4; i++)
                w.U32(0);
            w.U32(1);
            for (int i = 0; i < 3 + 2 + 1 + 1; i++)
                w.U32(0);
            const auto table = [&](size_t index, size_t count) {
                w.Set32(tables + index * 8, uint32_t(count));
                w.Set32(tables + index * 8 + 4, uint32_t(w.data.size()));
            };
            table(0, m_names.size());
            for (const std::string& n : m_names)
                w.Text(n), w.U32(0), w.U32(0);
            table(2, kinds.size() + 1);
            w.Add(imports);
            table(1, m_objects.size());
            const size_t start = w.data.size();
            w.Add(exports);
            for (size_t i = 0; i < m_objects.size(); i++)
            {
                w.Set32(start + places[i], uint32_t(w.data.size()));
                w.Add(m_objects[i].data);
            }
            return w.data;
        }

    private:
        std::vector<std::string> m_names{ "None" };
        std::vector<Object> m_objects;
    };

    // Script code; objects take 8 bytes in the original's memory and 4 in the package.
    struct Code
    {
        Maker& maker;
        Bytes bytes;
        uint32_t objects = 0;

        uint32_t At() const { return uint32_t(bytes.data.size()) + objects * 4; }
        Code& Do(Op op) { return bytes.U8(uint32_t(op)), *this; }
        Code& Native(uint32_t number) { return bytes.U8(number), *this; }
        Code& Variable(Op op, int32_t object) { return Do(op), bytes.U32(uint32_t(object)), objects++, *this; }
        Code& Int(uint32_t v) { return Do(Op::IntConstant), bytes.U32(v), *this; }
        Code& Name(const char* n) { return Do(Op::NameConstant), maker.PutName(bytes, n), *this; }
        Code& Text(const char* t)
        {
            Do(Op::StringConstant);
            bytes.data.insert(bytes.data.end(), t, t + std::strlen(t) + 1);
            return *this;
        }
        size_t Jump(Op op) { return Do(op), bytes.U16(0), bytes.data.size() - 2; }
        void Land(size_t jump) { bytes.data[jump] = uint8_t(At() >> 8), bytes.data[jump + 1] = uint8_t(At()); }
    };

    constexpr uint64_t kParameter = 0x80, kResult = 0x400;
    constexpr uint32_t kDefined = 0x2, kNative = 0x400;

    struct Member
    {
        const char* name;
        const char* kind;
        uint64_t flags = 0;
        int32_t detail = 0;
        int32_t object = 0;
    };
}

int main()
{
    Maker m;
    const int32_t cls = m.Add("Class", "Object", 0);
    const int32_t defaults = m.Add("Object", "Default__Object", 0, 0x200);

    // Links the members of one owner, and writes the variables among them. Gives the first one.
    const auto link = [&](const std::vector<int32_t>& members) {
        return [members](size_t i) { return i + 1 < members.size() ? members[i + 1] : 0; };
    };
    const auto variables = [&](int32_t owner, std::vector<Member>& list, int32_t after) {
        for (Member& v : list)
            v.object = m.Add(v.kind, v.name, owner);
        for (size_t i = 0; i < list.size(); i++)
        {
            Bytes& b = m.Data(list[i].object);
            b.U32(0), m.PutName(b, "None"), b.U32(uint32_t(i + 1 < list.size() ? list[i + 1].object : after));
            b.U32(1), b.U32(uint32_t(list[i].flags >> 32)), b.U32(uint32_t(list[i].flags)); // one of it
            if (list[i].detail)
                b.U32(uint32_t(list[i].detail));
        }
        return list.empty() ? after : list[0].object;
    };
    struct Function
    {
        int32_t object = 0;
        std::vector<Member> variables;
    };
    // What a function, a state and a class begin with. `next` is filled in at offset 12, or 4 for the class.
    const auto begin = [&](int32_t object, bool is_class, int32_t first_child, const Code* code) {
        Bytes& b = m.Data(object);
        b.U32(0);
        if (!is_class)
            m.PutName(b, "None");
        b.U32(0), b.U32(0), b.U32(uint32_t(first_child));
        b.U32(code ? code->At() : 0), b.U32(code ? uint32_t(code->bytes.data.size()) : 0);
        if (code)
            b.Add(code->bytes);
    };
    const auto function = [&](int32_t owner, const char* name, uint32_t number, uint32_t flags, std::vector<Member> list, const std::function<void(Code&, const std::vector<Member>&)>& write) {
        Function f{ m.Add("Function", name, owner), std::move(list) };
        const int32_t first = variables(f.object, f.variables, 0);
        Code code{ m, {} };
        if (write)
            write(code, f.variables);
        code.Do(Op::EndOfScript);
        begin(f.object, false, first, &code);
        Bytes& b = m.Data(f.object);
        b.U16(number), b.U8(0), b.U32(flags);
        return f;
    };

    // struct QWord { int A, B; }
    const int32_t flags_type = m.Add("ScriptStruct", "QWord", cls);
    std::vector<Member> words{ { "A", "IntProperty" }, { "B", "IntProperty" } };
    const int32_t first_word = variables(flags_type, words, 0);
    begin(flags_type, false, first_word, nullptr);
    m.Data(flags_type).U32(0), m.PutName(m.Data(flags_type), "None");

    const int32_t element = m.Add("IntProperty", "Numbers_Element", cls);
    m.Data(element).U32(0), m.PutName(m.Data(element), "None"), m.Data(element).U32(0), m.Data(element).U32(1), m.Data(element).U32(0), m.Data(element).U32(0);
    std::vector<Member> own{ { "ObjectFlags", "StructProperty", 0, flags_type }, { "Count", "IntProperty" }, { "Label", "StrProperty" }, { "Numbers", "ArrayProperty", 0, element } };

    const std::vector<Member> two_ints{ { "A", "IntProperty", kParameter }, { "B", "IntProperty", kParameter }, { "ReturnValue", "IntProperty", kParameter | kResult } };
    std::vector<Member> two_texts = two_ints, compare = two_ints;
    for (Member& v : two_texts)
        v.kind = "StrProperty";
    compare[2].kind = "BoolProperty";
    constexpr uint32_t kAdd = 146, kLess = 150, kConcat = 112, kGotoState = 113;
    std::vector<int32_t> members{ flags_type };
    const auto member = [&](const Function& f) { return members.push_back(f.object), f; };
    member(function(cls, "Add_IntInt", kAdd, kNative, two_ints, nullptr));
    member(function(cls, "Less_IntInt", kLess, kNative, compare, nullptr));
    member(function(cls, "Concat_StrStr", kConcat, kNative, two_texts, nullptr));
    member(function(cls, "GotoState", kGotoState, kNative,
                    { { "NewState", "NameProperty", kParameter | 0x10 }, { "Label", "NameProperty", kParameter | 0x10 }, { "bForceEvents", "BoolProperty", kParameter | 0x10 }, { "bKeepStack", "BoolProperty", kParameter | 0x10 } },
                    nullptr));
    member(function(cls, "BeginState", 0, kDefined, { { "Previous", "NameProperty", kParameter } }, [](Code& c, const auto&) { c.Do(Op::Return).Do(Op::Nothing); }));
    member(function(cls, "EndState", 0, kDefined, { { "Next", "NameProperty", kParameter } }, [](Code& c, const auto&) { c.Do(Op::Return).Do(Op::Nothing); }));

    variables(cls, own, 0);
    const int32_t count = own[1].object, label = own[2].object, numbers = own[3].object;

    // int Sum(int N) { while (i < N) { s = s + i; Numbers[Numbers.Length] = i; i = i + 1; } Label = Label $ "x"; return s; }
    member(function(cls, "Sum", 0, kDefined, { { "N", "IntProperty", kParameter }, { "ReturnValue", "IntProperty", kParameter | kResult }, { "i", "IntProperty" }, { "s", "IntProperty" } },
                    [&](Code& c, const std::vector<Member>& v) {
                        const int32_t n = v[0].object, i = v[2].object, s = v[3].object;
                        const uint32_t top = c.At();
                        const size_t out = c.Jump(Op::JumpIfNot);
                        c.Native(kLess).Variable(Op::LocalVariable, i).Variable(Op::LocalVariable, n).Do(Op::EndOfParameters);
                        c.Do(Op::Let).Variable(Op::LocalVariable, s).Native(kAdd).Variable(Op::LocalVariable, s).Variable(Op::LocalVariable, i).Do(Op::EndOfParameters);
                        c.Do(Op::Let).Do(Op::DynamicArrayElement).Do(Op::DynamicArrayLength).Variable(Op::InstanceVariable, numbers).Variable(Op::InstanceVariable, numbers).Variable(Op::LocalVariable, i);
                        c.Do(Op::Let).Variable(Op::LocalVariable, i).Native(kAdd).Variable(Op::LocalVariable, i).Do(Op::IntOne).Do(Op::EndOfParameters);
                        c.Do(Op::Jump), c.bytes.U16(top);
                        c.Land(out);
                        c.Do(Op::Let).Variable(Op::InstanceVariable, label).Native(kConcat).Variable(Op::InstanceVariable, label).Text("x").Do(Op::EndOfParameters);
                        c.Do(Op::Return).Variable(Op::LocalVariable, s);
                    }));
    // Sum(N) for ever; Enter(To) { GotoState(To); }; Read() { return Numbers[-1]; }
    member(function(cls, "Deep", 0, kDefined, {}, [&](Code& c, const auto&) {
        c.Do(Op::VirtualFunction), m.PutName(c.bytes, "Deep"), c.Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing);
    }));
    member(function(cls, "Enter", 0, kDefined, { { "To", "NameProperty", kParameter } }, [&](Code& c, const std::vector<Member>& v) {
        c.Native(kGotoState).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing);
    }));
    member(function(cls, "Read", 0, kDefined, { { "ReturnValue", "IntProperty", kParameter | kResult } }, [&](Code& c, const auto&) {
        c.Do(Op::Return).Do(Op::DynamicArrayElement).Int(~0u).Variable(Op::InstanceVariable, numbers);
    }));

    for (const char* event : { "PausedState", "PushedState", "PoppedState", "ContinuedState" })
        member(function(cls, event, 0, kDefined, {}, [](Code& c, const auto&) { c.Do(Op::Return).Do(Op::Nothing); }));

    // int Lists(): Numbers of its own are added, inserted, removed, looked for and summed; the sum goes through text.
    const Function lists = member(function(cls, "Lists", 0, kDefined, { { "ReturnValue", "IntProperty", kParameter | kResult }, { "Each", "IntProperty" }, { "s", "IntProperty" } }, [&](Code& c, const std::vector<Member>& v) {
        const int32_t each = v[1].object, s = v[2].object;
        const auto list = [&](Op op) -> Code& { return c.Do(op).Variable(Op::InstanceVariable, numbers); };
        const auto item = [&](Op op, uint32_t value) {
            list(op), c.bytes.U16(0);
            c.Int(value).Do(Op::EndOfParameters);
        };
        list(Op::DynamicArrayAdd).Int(3).Do(Op::EndOfParameters);                   // 0 0 0
        item(Op::DynamicArrayAddItem, 40);                                         // 0 0 0 40
        list(Op::DynamicArrayInsert).Int(1).Int(2).Do(Op::EndOfParameters);         // 0 0 0 0 0 40
        list(Op::DynamicArrayRemove).Int(0).Int(4).Do(Op::EndOfParameters);         // 0 40
        item(Op::DynamicArrayAddItem, 7);                                          // 0 40 7
        item(Op::DynamicArrayRemoveItem, 0);                                       // 40 7
        list(Op::DynamicArrayRemove).Int(5).Int(1).Do(Op::EndOfParameters);         // past the end: a warning
        list(Op::DynamicArrayIterator).Variable(Op::LocalVariable, each).bytes.U8(0);
        c.Do(Op::EmptyParameter);
        c.bytes.U16(0);
        const size_t end = c.bytes.data.size() - 2;
        c.Do(Op::Let).Variable(Op::LocalVariable, s).Native(kAdd).Variable(Op::LocalVariable, s).Variable(Op::LocalVariable, each).Do(Op::EndOfParameters);
        c.Do(Op::IteratorNext);
        c.Land(end);
        c.Do(Op::IteratorPop);
        // s = s + Numbers.Find(7)
        c.Do(Op::Let).Variable(Op::LocalVariable, s).Native(kAdd).Variable(Op::LocalVariable, s);
        item(Op::DynamicArrayFind, 7);
        c.Do(Op::EndOfParameters);
        // return int(string(s))
        c.Do(Op::Return).Do(Op::Cast).bytes.U8(0x4A);
        c.Do(Op::Cast).bytes.U8(0x53);
        c.Variable(Op::LocalVariable, s);
    }));
    // Object Make() { return Object(new(self, "Made_4", 0) class'Object'); }
    const Function make = member(function(cls, "Make", 0, kDefined, { { "ReturnValue", "ObjectProperty", kParameter | kResult, cls } }, [&](Code& c, const auto&) {
        c.Do(Op::Return).Variable(Op::DynamicCast, cls).Do(Op::New).Do(Op::Self).Text("Made_4").Do(Op::IntZero).Variable(Op::ObjectConstant, cls).Do(Op::NoObject);
    }));

    // state Busy { BeginState: Count = Count + 10; EndState: Count = Count + 100; Begin: Count = 7; }
    const int32_t busy = m.Add("State", "Busy", cls);
    members.push_back(busy);
    std::vector<int32_t> events;
    for (const auto& [name, amount] : { std::pair{ "BeginState", 10u }, std::pair{ "EndState", 100u } })
        events.push_back(function(busy, name, 0, kDefined, { { "Other", "NameProperty", kParameter } }, [&, a = amount](Code& c, const auto&) {
                             c.Do(Op::Let).Variable(Op::InstanceVariable, count).Native(kAdd).Variable(Op::InstanceVariable, count).Int(a).Do(Op::EndOfParameters);
                             c.Do(Op::Return).Do(Op::Nothing);
                         }).object);
    constexpr uint32_t kBeginAndEnd = 1 << 9 | 1 << 10;
    Code body{ m, {} };
    const uint32_t first_label = body.At();
    body.Do(Op::Let).Variable(Op::InstanceVariable, count).Int(7).Do(Op::Stop);
    const uint32_t label_table = body.At();
    body.Do(Op::LabelTable), m.PutName(body.bytes, "Begin"), body.bytes.U32(first_label), m.PutName(body.bytes, "None"), body.bytes.U32(~0u);
    body.Do(Op::EndOfScript);
    begin(busy, false, events[0], &body);
    const auto state_part = [&](int32_t object, uint32_t labels, const std::vector<std::pair<const char*, int32_t>>& functions) {
        Bytes& b = m.Data(object);
        b.U32(kBeginAndEnd), b.U16(labels), b.U32(0), b.U32(uint32_t(functions.size()));
        for (const auto& [name, f] : functions)
            m.PutName(b, name), b.U32(uint32_t(f));
    };
    state_part(busy, label_table + 1, { { "BeginState", events[0] }, { "EndState", events[1] } });

    begin(cls, true, members[0], nullptr);
    state_part(cls, 0xFFFF, { { "Add_IntInt", members[1] }, { "BeginState", members[5] }, { "EndState", members[6] }, { "Sum", members[7] }, { "Deep", members[8] }, { "Enter", members[9] }, { "Read", members[10] },
                               { "PausedState", members[11] }, { "PushedState", members[12] }, { "PoppedState", members[13] }, { "ContinuedState", members[14] }, { "Lists", lists.object }, { "Make", make.object } });
    Bytes& c = m.Data(cls);
    c.U32(0), c.U32(0), m.PutName(c, "None"), c.U32(0), c.U32(0), m.PutName(c, "None"), c.U32(uint32_t(defaults));
    // The chain of members: these, then the variables.
    const auto next = link(members);
    for (size_t i = 0; i < members.size(); i++)
        m.Data(members[i]).Set32(12, uint32_t(i + 1 < members.size() ? next(i) : own[0].object));
    m.Data(events[0]).Set32(12, uint32_t(events[1]));

    // The default object has Count = 5; another is stored in the state Busy, at its label.
    const auto stored = [&](int32_t object, uint32_t value) {
        Bytes& b = m.Data(object);
        b.U32(0), m.PutName(b, "Count"), m.PutName(b, "IntProperty"), b.U32(4), b.U32(0), b.U32(value), m.PutName(b, "None");
    };
    stored(defaults, 5);
    const int32_t sleeper = m.Add("Object", "Sleeper", 0, uint64_t(1) << 57);
    m.Data(sleeper).U32(uint32_t(busy)), m.Data(sleeper).U32(uint32_t(busy)), m.Data(sleeper).U32(kBeginAndEnd), m.Data(sleeper).U16(0), m.Data(sleeper).U32(0), m.Data(sleeper).U32(first_label);
    stored(sleeper, 50);

    std::string error;
    auto package = Package::Parse(m.Finish(), error);
    ScriptProgram program;
    if (!package || !program.Add(u"Core", std::move(*package), error))
    {
        std::printf("FAIL: %s\n", error.c_str());
        return 1;
    }
    try
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        RegisterObjectFunctions(machine);
        const auto name = [&](const char16_t* n) { return ScriptName{ world.Names().Index(n), 0 }; };
        const auto value = [&]<typename T>(ScriptObject& o, const char16_t* n, T*) -> T& { return *reinterpret_cast<T*>(o.data + o.type->by_name.at(name(n))->offset); };
        const auto number = [&](ScriptObject& o) -> int32_t& { return value(o, u"Count", static_cast<int32_t*>(nullptr)); };
        const auto call = [&]<typename T>(ScriptObject& o, const char16_t* n, T argument) {
            const ScriptFunction* f = machine.FindFunction(o, name(n));
            if (!f)
                throw ScriptError("the test's function is not there");
            alignas(16) std::byte block[256]{};
            if (!f->parameters.empty())
                std::memcpy(block + f->parameters[0]->offset, &argument, sizeof(T));
            int32_t result = 0;
            machine.Call(o, *f, block, f->result ? reinterpret_cast<std::byte*>(&result) : nullptr);
            return result;
        };

        ScriptObject& o = *world.Create(program.Find(u"Core.Object"), u"Test");
        Expect(number(o) == 5, "a new object starts from the default object");
        const ScriptArray& list = value(o, u"Numbers", static_cast<ScriptArray*>(nullptr));
        Expect(call(o, u"Sum", int32_t(100)) == 4950 && list.count == 100 && reinterpret_cast<const int32_t*>(list.data)[99] == 99, "a loop, and a list that grows");
        Expect(value(o, u"Label", static_cast<std::u16string*>(nullptr)) == u"x" && machine.Warnings().empty(), "text is joined");
        Expect(call(o, u"Read", 0) == 0 && machine.Warnings().size() == 1, "a bad index gives nothing and a warning");
        ScriptObject& other = *world.Create(program.Find(u"Core.Object"), u"Other");
        machine.ClearWarnings();
        Expect(call(other, u"Lists", 0) == 48 && value(other, u"Numbers", static_cast<ScriptArray*>(nullptr)).count == 2 && machine.Warnings().size() == 1, "lists: added, inserted, removed, looked for and summed");
        ScriptObject* made = nullptr;
        std::byte none[16]{};
        machine.Call(other, *machine.FindFunction(other, name(u"Make")), none, reinterpret_cast<std::byte*>(&made));
        Expect(made && made->path == u"Other.Made_4" && number(*made) == 0 && world.Made().size() == 1, "a new object, which takes nothing from its template that the root class declares");
        size_t types = 0;
        for (const auto& [id, d] : program.All())
            if (std::holds_alternative<ClassDefinition>(d.what) || std::holds_alternative<FunctionDefinition>(d.what) || std::holds_alternative<StructureDefinition>(d.what))
                types += program.Layout(id).size > 0 || program.Variables(id).empty();
        const TypeLayout& class_layout = program.Layout(program.Find(u"Core.Object"));
        Expect(types >= 20 && class_layout.size == 8 + 4 + 12 + 12 && class_layout.variables.size() == 4, "types laid out as in the original's memory");
        const auto fails = [&](const char16_t* f, int32_t argument) {
            try
            {
                call(o, f, argument);
                return false;
            }
            catch (const ScriptError&)
            {
                return true;
            }
        };
        Expect(fails(u"Deep", 0), "calls without an end are stopped");
        machine.limit = 1000;
        Expect(fails(u"Sum", 1000000), "so is a long loop");
        machine.limit = ~0ull;

        call(o, u"Enter", name(u"Busy"));
        Expect(number(o) == 5 && !o.state, "an object without states stays in none");
        machine.StartStates(o);
        call(o, u"Enter", name(u"Busy"));
        Expect(number(o) == 15 && machine.StateName(o) == name(u"Busy") && o.state->next == 0, "a state begins, at its label");
        call(o, u"Enter", name(u"Busy"));
        Expect(number(o) == 15 && machine.IsInState(o, name(u"Busy"), false) && !machine.IsInState(o, name(u"Object"), false), "the same state does not begin again");
        machine.ClearWarnings();
        call(o, u"Enter", name(u"Nowhere"));
        Expect(number(o) == 115 && machine.StateName(o) == name(u"Object") && machine.Warnings().size() == 1, "an unknown state ends it, with a warning");
        machine.PushState(o, name(u"Busy"), {});
        Expect(o.state->stack.size() == 1 && machine.StateName(o) == name(u"Busy"), "a state on top of another");
        machine.PopState(o, false);
        Expect(o.state->stack.empty() && o.state->continued && machine.StateName(o) == name(u"Object"), "and back");

        ScriptObject& sleeper_object = *world.Load(u"Core.Sleeper");
        call(sleeper_object, u"Enter", name(u"Busy"));
        Expect(number(sleeper_object) == 50 && machine.StateName(sleeper_object) == name(u"Busy") && sleeper_object.state->probe_mask == kBeginAndEnd,
               "an object that is stored in a state");
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
