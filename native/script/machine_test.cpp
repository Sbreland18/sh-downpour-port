// The script machine on a small package made here (no game data): a loop with a list, text, a state with its events, a stored
// state, and calls that must end with an error. The comparison with the original is NativeScriptTest.

#include "machine.h"
#include "test_types.h"
#include "value_text.h"

#include <cstdio>
#include <cstring>
#include <utility>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
}

int main()
{
    Maker m;
    Builder build{ m };
    const int32_t cls = m.Add("Class", "Object", 0);
    const int32_t defaults = m.Add("Object", "Default__Object", 0, 0x200);

    // Links the members of one owner, and writes the variables among them. Gives the first one.
    const auto link = [&](const std::vector<int32_t>& members) {
        return [members](size_t i) { return i + 1 < members.size() ? members[i + 1] : 0; };
    };
    // struct QWord { int A, B; }
    const int32_t flags_type = m.Add("ScriptStruct", "QWord", cls);
    std::vector<Member> words{ { "A", "IntProperty" }, { "B", "IntProperty" } };
    const int32_t first_word = build.Variables(flags_type, words, 0);
    build.Begin(flags_type, false, first_word, nullptr);
    m.Data(flags_type).U32(0), m.PutName(m.Data(flags_type), "None");

    const int32_t element = m.Add("IntProperty", "Numbers_Element", cls);
    m.Data(element).U32(0), m.PutName(m.Data(element), "None"), m.Data(element).U32(0), m.Data(element).U32(1), m.Data(element).U32(0), m.Data(element).U32(0);
    std::vector<Member> own{ { "ObjectFlags", "StructProperty", 0, flags_type }, { "Count", "IntProperty" }, { "Label", "StrProperty" }, { "Numbers", "ArrayProperty", 0, element }, { "Outer", "ObjectProperty", 0, cls }, { "Name", "NameProperty" } };

    const std::vector<Member> two_ints{ { "A", "IntProperty", kParameter }, { "B", "IntProperty", kParameter }, { "ReturnValue", "IntProperty", kParameter | kResult } };
    std::vector<Member> two_texts = two_ints, compare = two_ints;
    for (Member& v : two_texts)
        v.kind = "StrProperty";
    compare[2].kind = "BoolProperty";
    constexpr uint32_t kAdd = 146, kLess = 150, kConcat = 112, kGotoState = 113;
    std::vector<int32_t> members{ flags_type };
    const auto member = [&](const Builder::Function& f) { return members.push_back(f.object), f; };
    member(build.Add(cls, "Add_IntInt", kAdd, kNative, two_ints, nullptr));
    member(build.Add(cls, "Less_IntInt", kLess, kNative, compare, nullptr));
    member(build.Add(cls, "Concat_StrStr", kConcat, kNative, two_texts, nullptr));
    member(build.Add(cls, "GotoState", kGotoState, kNative,
                    { { "NewState", "NameProperty", kParameter | 0x10 }, { "Label", "NameProperty", kParameter | 0x10 }, { "bForceEvents", "BoolProperty", kParameter | 0x10 }, { "bKeepStack", "BoolProperty", kParameter | 0x10 } },
                    nullptr));
    member(build.Add(cls, "BeginState", 0, kDefined, { { "Previous", "NameProperty", kParameter } }, [](Code& c, const auto&) { c.Do(Op::Return).Do(Op::Nothing); }));
    member(build.Add(cls, "EndState", 0, kDefined, { { "Next", "NameProperty", kParameter } }, [](Code& c, const auto&) { c.Do(Op::Return).Do(Op::Nothing); }));

    build.Variables(cls, own, 0);
    const int32_t count = own[1].object, label = own[2].object, numbers = own[3].object;

    // int Sum(int N) { while (i < N) { s = s + i; Numbers[Numbers.Length] = i; i = i + 1; } Label = Label $ "x"; return s; }
    member(build.Add(cls, "Sum", 0, kDefined, { { "N", "IntProperty", kParameter }, { "ReturnValue", "IntProperty", kParameter | kResult }, { "i", "IntProperty" }, { "s", "IntProperty" } },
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
    member(build.Add(cls, "Deep", 0, kDefined, {}, [&](Code& c, const auto&) {
        c.Do(Op::VirtualFunction), m.PutName(c.bytes, "Deep"), c.Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing);
    }));
    member(build.Add(cls, "Enter", 0, kDefined, { { "To", "NameProperty", kParameter } }, [&](Code& c, const std::vector<Member>& v) {
        c.Native(kGotoState).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing);
    }));
    member(build.Add(cls, "Read", 0, kDefined, { { "ReturnValue", "IntProperty", kParameter | kResult } }, [&](Code& c, const auto&) {
        c.Do(Op::Return).Do(Op::DynamicArrayElement).Int(~0u).Variable(Op::InstanceVariable, numbers);
    }));

    for (const char* event : { "PausedState", "PushedState", "PoppedState", "ContinuedState" })
        member(build.Add(cls, event, 0, kDefined, {}, [](Code& c, const auto&) { c.Do(Op::Return).Do(Op::Nothing); }));

    // int Lists(): Numbers of its own are added, inserted, removed, looked for and summed; the sum goes through text.
    const Builder::Function lists = member(build.Add(cls, "Lists", 0, kDefined, { { "ReturnValue", "IntProperty", kParameter | kResult }, { "Each", "IntProperty" }, { "s", "IntProperty" } }, [&](Code& c, const std::vector<Member>& v) {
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
    const Builder::Function make = member(build.Add(cls, "Make", 0, kDefined, { { "ReturnValue", "ObjectProperty", kParameter | kResult, cls } }, [&](Code& c, const auto&) {
        c.Do(Op::Return).Variable(Op::DynamicCast, cls).Do(Op::New).Do(Op::Self).Text("Made_4").Do(Op::IntZero).Variable(Op::ObjectConstant, cls).Do(Op::NoObject);
    }));
    const Builder::Function finder = member(build.Add(cls, "FindObject", 0, kNative, { { "ObjectName", "StrProperty", kParameter }, { "ObjectClass", "ObjectProperty", kParameter, cls }, { "ReturnValue", "ObjectProperty", kParameter | kResult, cls } }, nullptr));

    // state Busy { BeginState: Count = Count + 10; EndState: Count = Count + 100; Begin: Count = 7; }
    const int32_t busy = m.Add("State", "Busy", cls);
    members.push_back(busy);
    std::vector<int32_t> events;
    for (const auto& [name, amount] : { std::pair{ "BeginState", 10u }, std::pair{ "EndState", 100u } })
        events.push_back(build.Add(busy, name, 0, kDefined, { { "Other", "NameProperty", kParameter } }, [&, a = amount](Code& c, const auto&) {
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
    build.Begin(busy, false, events[0], &body);
    const auto state_part = [&](int32_t object, uint32_t labels, const std::vector<std::pair<const char*, int32_t>>& functions) {
        Bytes& b = m.Data(object);
        b.U32(kBeginAndEnd), b.U16(labels), b.U32(0), b.U32(uint32_t(functions.size()));
        for (const auto& [name, f] : functions)
            m.PutName(b, name), b.U32(uint32_t(f));
    };
    state_part(busy, label_table + 1, { { "BeginState", events[0] }, { "EndState", events[1] } });

    build.Begin(cls, true, members[0], nullptr);
    state_part(cls, 0xFFFF, { { "Add_IntInt", members[1] }, { "BeginState", members[5] }, { "EndState", members[6] }, { "Sum", members[7] }, { "Deep", members[8] }, { "Enter", members[9] }, { "Read", members[10] },
                               { "PausedState", members[11] }, { "PushedState", members[12] }, { "PoppedState", members[13] }, { "ContinuedState", members[14] }, { "Lists", lists.object }, { "Make", make.object }, { "FindObject", finder.object } });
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

    // class Holder { Object Shared; and copied with it: Holder Own, array<Holder> Several; int Number; }
    constexpr uint64_t kCopied = 0x400000;
    Types kinds{ m, build, cls };
    Member own_one = One("Own", cls);
    own_one.flags = kCopied;
    const auto holder = kinds.Class("Holder", cls, { One("Shared", cls), own_one, kinds.List("Several", "ObjectProperty", cls, kCopied), Whole("Number") });
    // Another with the name of the sleeper, as a material and its picture can have the same
    stored(m.AddOf(holder, "Sleeper", 0), 70);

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
        const DefinitionId sleeps = program.FindObject(u"Core.Sleeper", u"object"), twin = program.FindObject(u"core.sleeper", u"Holder");
        Expect(sleeps && twin && !(sleeps == twin) && sleeps == program.FindObject(u"Core.Sleeper") && !program.FindObject(u"Core.Sleeper", u"Class"), "two with one name, of different classes");
        ScriptObject *const asleep = world.Refer(sleeps.package, sleeps.object), *const two = world.Refer(twin.package, twin.object);
        world.Load(*asleep), world.Load(*two);
        Expect(asleep != two && world.Refer(twin.package, twin.object) == two && asleep->path == two->path && number(*asleep) == 50 && number(*two) == 70, "each stays itself");
        Expect(world.Find(u"core.sleeper", u"Object") == asleep && world.Find(u"Core.Sleeper", u"holder") == two && !world.Find(u"Core.Sleeper", u"Class") && !world.Find(u"Core.Nobody", u"Object"), "and is found by its class");
        ScriptObject& other = *world.Create(program.Find(u"Core.Object"), u"Other");
        machine.ClearWarnings();
        Expect(call(other, u"Lists", 0) == 48 && value(other, u"Numbers", static_cast<ScriptArray*>(nullptr)).count == 2 && machine.Warnings().size() == 1, "lists: added, inserted, removed, looked for and summed");
        ScriptObject* made = nullptr;
        std::byte none[16]{};
        machine.Call(other, *machine.FindFunction(other, name(u"Make")), none, reinterpret_cast<std::byte*>(&made));
        Expect(made && made->path == u"Other.Made_4" && number(*made) == 0 && world.Made().size() == 1, "a new object, which takes nothing from its template that the root class declares");
        const auto find = [&](std::u16string path, ScriptObject* of) -> ScriptObject* {
            const ScriptFunction& f = *machine.FindFunction(o, name(u"FindObject"));
            alignas(16) std::byte block[256]{};
            auto* text = ::new (block + f.parameters[0]->offset) std::u16string(std::move(path));
            std::memcpy(block + f.parameters[1]->offset, &of, sizeof(of));
            ScriptObject* found = nullptr;
            machine.Call(o, f, block, reinterpret_cast<std::byte*>(&found));
            std::destroy_at(text);
            return found;
        };
        ScriptObject* defaults_of = world.Load(u"Core.Default__Object");
        Expect(find(u"core.default__object", nullptr) == defaults_of && find(u"Object'Core.Default__Object'", nullptr) == defaults_of && find(u"Core:Default__Object", nullptr) == defaults_of, "a script finds an object, however it writes the path");
        Expect(!find(u"Core.Nothing", nullptr) && !find(u"", nullptr) && !find(u"Core..Default__Object", nullptr) && !find(u"Core.", nullptr), "and nothing where there is none");

        // Values as text.
        ValueReader reader(program, world, &o);
        const auto variable = [&](const char16_t* n) -> const ObjectVariable& { return *other.type->by_name.at(name(n)); };
        const auto read = [&](const char16_t* n, const char16_t* text) { return reader.Read(variable(n), text, other.data + variable(n).offset) != nullptr; };
        const auto shown = [&](const char16_t* n) { return ValueText(machine, variable(n), other.data + variable(n).offset, false); };
        Expect(read(u"Count", u"-12") && number(other) == -12 && shown(u"Count") == u"-12" && read(u"Count", u"0x1F") && number(other) == 31 && read(u"Count", u"010") && number(other) == 8 &&
                   read(u"Count", u"99999999999") && number(other) == -1 && !read(u"Count", u"x"),
               "numbers from text, as the console's library reads them");
        Expect(read(u"Numbers", u"(1, 2,,4 )") && shown(u"Numbers") == u"(1,2,0,4)" && read(u"Numbers", u"()") && shown(u"Numbers").empty() && !read(u"Numbers", u"(1") && !read(u"Numbers", u"1"), "lists from text and back");
        Expect(read(u"ObjectFlags", u"( B = 7, Unknown=(\"a)\",(1)), A=3)") && shown(u"ObjectFlags") == u"(A=3,B=7)" && !read(u"ObjectFlags", u"(A=1") && !read(u"ObjectFlags", u"(A 1)") && !read(u"ObjectFlags", u"(A[1]=1)"),
               "structures from text and back; members that do not exist are passed over");
        Expect(read(u"Label", u"\"a, b") && shown(u"Label") == u"\"a, b", "a text by itself stays as it is");
        std::u16string word;
        const std::u16string quoted = u"\"a\\n\\\\\\\"\\41\" rest";
        const char16_t* rest = ReadWord(quoted.c_str(), word, false);
        Expect(rest && std::u16string(rest) == u" rest" && word == u"a\n\\\"A" && !ReadWord(u"\"open", word, false), "quoted words");
        Expect(world.Names().Text(world.Names().Split(u"Door_2")) == u"Door_2" && world.Names().Split(u"Door_2").number == 3 && world.Names().Split(u"Door_02").number == 0 && world.Names().Split(u"Door_").number == 0, "names and their numbers");
        value(other, u"Numbers", static_cast<ScriptArray*>(nullptr)).count = 0;

        size_t types = 0;
        for (const auto& [id, d] : program.All())
            if (std::holds_alternative<ClassDefinition>(d.what) || std::holds_alternative<FunctionDefinition>(d.what) || std::holds_alternative<StructureDefinition>(d.what))
                types += program.Layout(id).size > 0 || program.Variables(id).empty();
        const TypeLayout& class_layout = program.Layout(program.Find(u"Core.Object"));
        Expect(types >= 20 && class_layout.size == 8 + 4 + 12 + 12 + 4 + 8 && class_layout.variables.size() == 6, "types laid out as in the original's memory");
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
        machine.RunStateCode(o, [] { return true; });
        Expect(number(o) == 15 && o.state->next == 0, "the code of one that is gone does not run");
        machine.RunStateCode(o, [] { return false; });
        Expect(number(o) == 7 && o.state->next == StateFrame::kNoCode, "a state's code runs to its end");
        number(o) = 15;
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

        // Things that have things of their own
        const DefinitionId holders = program.Find(u"Core.Holder");
        const auto one = [&](ScriptObject& at, const char16_t* n) -> ScriptObject*& { return value(at, n, static_cast<ScriptObject**>(nullptr)); };
        const auto several = [&](ScriptObject& at) -> ScriptArray& { return value(at, u"Several", static_cast<ScriptArray*>(nullptr)); };
        const auto of_several = [&](ScriptObject& at, int32_t i) -> ScriptObject*& { return reinterpret_cast<ScriptObject**>(several(at).data)[i]; };
        const auto in = [](const ScriptObject& what, const ScriptObject& outer) { return what.path.starts_with(outer.path + u"."); };
        const auto mark = [&](ScriptObject& at) -> int32_t& { return value(at, u"Number", static_cast<int32_t*>(nullptr)); };
        const auto holder = [&](const char16_t* n, int32_t number_of) -> ScriptObject& {
            ScriptObject& made_one = *world.Create(holders, n);
            mark(made_one) = number_of;
            return made_one;
        };
        ScriptObject &first = holder(u"First", 1), &inner = holder(u"Inner", 2), &deep = holder(u"Deep", 3), &listed = holder(u"Listed", 4), &shared = holder(u"Shared", 5);
        one(first, u"Own") = &inner, one(inner, u"Own") = &deep, one(first, u"Shared") = &shared;
        ResizeArray(*first.type->by_name.at(name(u"Several"))->element, several(first), 3);
        of_several(first, 0) = &listed, of_several(first, 2) = &inner; // and nothing between them
        ScriptObject& copy = *machine.MakeObject(holders, &other, u"Copy", &first);
        ScriptObject *const own_copy = one(copy, u"Own"), *const deep_copy = own_copy ? one(*own_copy, u"Own") : nullptr;
        Expect(own_copy && own_copy != &inner && mark(*own_copy) == 2 && in(*own_copy, copy) && deep_copy && deep_copy != &deep && mark(*deep_copy) == 3 && in(*deep_copy, *own_copy),
               "what an object has for itself is made with it, and what that has in turn");
        Expect(one(copy, u"Shared") == &shared && one(first, u"Own") == &inner && mark(copy) == 1, "what it only refers to is not");
        Expect(several(copy).count == 3 && of_several(copy, 0) != &listed && mark(*of_several(copy, 0)) == 4 && in(*of_several(copy, 0), copy) && !of_several(copy, 1) && mark(*of_several(copy, 2)) == 2 &&
                   of_several(copy, 2) != &inner && of_several(first, 0) == &listed,
               "the same in a list, where a place may be empty");
        mark(*own_copy) = 20;
        Expect(mark(inner) == 2, "each has its own values");
        uint32_t& of_other = reinterpret_cast<uint32_t*>(other.data + other.type->by_name.at(name(u"ObjectFlags"))->offset)[1];
        for (ScriptObject* const o : { &inner, &listed })
            value(*o, u"Name", static_cast<ScriptName*>(nullptr)) = name(o->path.c_str());
        const uint32_t before = std::exchange(of_other, of_other | 0x200); // as in a class's default object
        ScriptObject& named = *machine.MakeObject(holders, &other, u"Named", &first);
        of_other = before;
        Expect(one(named, u"Own")->path == named.path + u".Inner" && of_several(named, 0)->path == named.path + u".Listed", "in a default object it is called like the one that it is made from");
        Expect(of_several(named, 2)->path.starts_with(named.path + u".Inner_") && !own_copy->path.ends_with(u".Inner"), "with a number if that name is taken, and elsewhere like its class");
        const auto refuses = [&](const ScriptObject& from, ScriptObject* outer, uint64_t flags, const char* why) {
            try
            {
                machine.MakeObject(holders, outer, {}, &from, flags);
                return false;
            }
            catch (const std::exception& e)
            {
                return std::strstr(e.what(), why) != nullptr;
            }
        };
        Expect(refuses(first, &other, 0x400, "a new template with others of its own"), "a new template with things of its own is refused");
        one(deep, u"Own") = &first;
        Expect(refuses(first, &other, 0, "contain each other"), "things that contain each other end with an error");
        one(deep, u"Own") = nullptr;
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
