// Settings of classes on a small package made here (no game data): read into default objects, changed by scripts' SaveConfig, and
// values of every kind as text and back. Also components that an object takes over from its template. The comparison with the original
// is NativeScriptTest and tools/check_defaults.py.

#include "machine.h"
#include "test_package.h"
#include "value_text.h"

#include <cstdio>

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
    constexpr uint64_t kSetting = 0x4000, kSettingOfOwner = 0x40000;
    constexpr uint32_t kHasSettings = 0x4;
    Maker m;
    Builder build{ m };
    const int32_t root = m.Add("Class", "Object", 0);
    const auto element = [&](const char* kind, const char* name, int32_t detail) {
        std::vector<Member> one{ { name, kind, 0, detail } };
        return build.Variables(root, one, 0);
    };
    const auto structure = [&](const char* name, std::vector<Member> members, bool has_defaults) {
        const int32_t object = m.Add("ScriptStruct", name, root);
        build.Begin(object, false, build.Variables(object, members, 0), nullptr);
        Bytes& b = m.Data(object);
        b.U32(0);
        if (has_defaults) // its first member, a whole number, starts with 9
            m.PutName(b, members[0].name), m.PutName(b, "IntProperty"), b.U32(4), b.U32(0), b.U32(9);
        m.PutName(b, "None");
        return object;
    };
    const int32_t colours = m.Add("Enum", "Colours", root);
    {
        Bytes& b = m.Data(colours);
        b.U32(0), m.PutName(b, "None"), b.U32(0), b.U32(3);
        for (const char* n : { "Red", "Green", "Colours_MAX" })
            m.PutName(b, n);
    }
    const int32_t whole = element("IntProperty", "Whole_Element", 0);
    const int32_t inner = structure("Inner", { { "Amount", "IntProperty" }, { "Note", "StrProperty" }, { "Tag", "NameProperty" }, { "Rows", "ArrayProperty", 0, whole } }, true);
    const int32_t inners = element("StructProperty", "Inner_Element", inner);

    // class Object { native function SaveConfig(); native static function StaticSaveConfig(); }
    const Builder::Function save = build.Add(root, "SaveConfig", 0, kNative | kDefined, {}, nullptr), save_static = build.Add(root, "StaticSaveConfig", 0, kNative | kDefined, {}, nullptr);
    std::vector<Member> of_root{ { "Outer", "ObjectProperty", 0, root } };
    const auto close = [&](const Builder::Class& c) { m.PutName(m.Data(c.defaults), "None"); };
    close(build.AddClass("Object", 0, of_root, { { "SaveConfig", save.object }, { "StaticSaveConfig", save_static.object } }, 0, "None", root));
    std::vector<Member> of_parent{ { "Size", "FloatProperty", kSetting }, { "Shared", "IntProperty", kSetting | kSettingOfOwner }, { "bOn", "BoolProperty", kSetting }, { "Colour", "ByteProperty", kSetting, colours }, { "Number", "ByteProperty", kSetting },
        { "Tag", "NameProperty", kSetting }, { "Text", "StrProperty", kSetting }, { "Thing", "ObjectProperty", kSetting, root }, { "Kind", "ClassProperty", kSetting, root }, { "List", "ArrayProperty", kSetting, whole }, { "Block", "StructProperty", kSetting, inner },
        { "Blocks", "ArrayProperty", kSetting, inners }, { "Private", "IntProperty" } };
    const Builder::Class parent = build.AddClass("Parent", root, of_parent, {}, kHasSettings, "Test");
    m.Data(of_parent[8].object).U32(uint32_t(root)); // classes of this one
    close(parent);
    std::vector<Member> nothing;
    close(build.AddClass("Child", parent.object, nothing, {}, kHasSettings, "Test"));
    close(build.AddClass("Plain", root, nothing));
    close(build.AddClass("Single", root, nothing, {}, kHasSettings | 0x400, "Test"));

    // class Component; class Holder { Component Part; array<Component> Parts; struct { ... } } whose default object has two parts.
    const int32_t part_class = build.AddClass("Component", root, nothing).object;
    m.PutName(m.Data(part_class + 1), "None");
    const int32_t parts = element("ComponentProperty", "Parts_Element", part_class);
    std::vector<Member> of_holder{ { "Part", "ComponentProperty", 0, part_class }, { "Parts", "ArrayProperty", 0, parts } };
    const Builder::Class holder = build.AddClass("Holder", root, of_holder);
    const auto component = [&](const char* name, int32_t outer, int32_t from) {
        const int32_t o = m.AddOf(part_class, name, outer, 0, from);
        Bytes& b = m.Data(o);
        b.U32(0); // whose default object's component it is
        if (outer == holder.defaults)
            m.PutName(b, name);
        b.U32(0), m.PutName(b, "None");
        return o;
    };
    const int32_t first = component("First", holder.defaults, 0), second = component("Second", holder.defaults, 0);
    {
        Bytes& b = m.Data(holder.defaults);
        m.PutName(b, "Part"), m.PutName(b, "ComponentProperty"), b.U32(4), b.U32(0), b.U32(uint32_t(first));
        m.PutName(b, "Parts"), m.PutName(b, "ArrayProperty"), b.U32(12), b.U32(0), b.U32(2), b.U32(uint32_t(second)), b.U32(uint32_t(first));
        m.PutName(b, "None");
    }
    const int32_t held = m.AddOf(holder.object, "Held", 0);
    m.Data(held).U32(0), m.PutName(m.Data(held), "None");
    component("Mine", held, first);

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
        SettingsFiles files;
        const std::u16string file = SettingsFiles::FileFor(u"Test");
        SettingsSection& of_parent_class = files.Make(file, u"Core.Parent");
        for (const auto& [key, text] : { std::pair{ u"Size", u"2.5" }, { u"Shared", u"4" }, { u"bOn", u"True" }, { u"Colour", u"green" }, { u"Number", u"200" }, { u"Tag", u"Door_2" }, { u"Text", u"one, \"two\"" }, { u"Thing", u"Object'Core.Default__Plain'" },
                                         { u"Kind", u"Class'Core.Plain'" }, { u"List", u"3" }, { u"List", u"1" }, { u"List", u"2" }, { u"Block", u"(Amount=1,Note=\"a\\nb\",Tag=Lamp,Rows[2]=5)" }, { u"Blocks[0]", u"(Note=x)" }, { u"Blocks[1]", u"(Amount=-3)" },
                                         { u"Private", u"8" } })
            of_parent_class.Add(key, text);
        files.Make(file, u"Core.Child").Add(u"bOn", u"no");

        ObjectWorld world(program);
        world.UseSettings(&files);
        ScriptMachine machine(program, world);
        RegisterObjectFunctions(machine);
        const auto name = [&](const char16_t* n) { return ScriptName{ world.Names().Index(n), 0 }; };
        const auto variable = [&](ScriptObject& o, const char16_t* n) -> const ObjectVariable& { return *o.type->by_name.at(name(n)); };
        const auto shown = [&](ScriptObject& o, const char16_t* n) { return ValueText(machine, variable(o, n), o.data + variable(o, n).offset, false); };
        const auto read = [&](ScriptObject& o, const char16_t* n, const char16_t* text) {
            ValueReader reader(program, world, &o);
            return reader.Read(variable(o, n), text, o.data + variable(o, n).offset) != nullptr;
        };
        const auto call = [&](ScriptObject& o, const char16_t* n) {
            alignas(16) std::byte none[16]{};
            machine.Call(o, *machine.FindFunction(o, name(n)), none, nullptr);
        };

        ScriptObject &defaults = *world.Load(u"Core.Default__Parent"), &child = *world.Load(u"Core.Default__Child");
        Expect(shown(defaults, u"Size") == u"2.500000" && shown(defaults, u"Shared") == u"4" && shown(defaults, u"bOn") == u"True" && shown(defaults, u"Colour") == u"Green" && shown(defaults, u"Number") == u"200", "numbers, switches and lists of names from settings");
        Expect(shown(defaults, u"Tag") == u"Door_2" && shown(defaults, u"Text") == u"one, \"two\"" && shown(defaults, u"Private") == u"0", "names and texts; other variables stay");
        Expect(shown(defaults, u"Thing") == u"Plain'Core.Default__Plain'" && shown(defaults, u"Kind") == u"Class'Core.Plain'", "objects and classes");
        Expect(shown(defaults, u"List") == u"(3,1,2)" && shown(defaults, u"Block") == u"(Amount=1,Note=\"a\\nb\",Tag=\"Lamp\",Rows=(0,0,5))" && shown(defaults, u"Blocks") == u"((Amount=9,Note=\"x\",Tag=,Rows=),(Amount=-3,Note=,Tag=,Rows=))",
               "lists and structures, whose new elements start as the structure says");
        Expect(shown(child, u"bOn") == u"False" && shown(child, u"Size") == u"2.500000" && shown(child, u"Shared") == u"4", "a class below reads its own section");

        ScriptObject& o = *world.Create(program.Find(u"Core.Child"), u"Test");
        Expect(read(o, u"Colour", u"1") && shown(o, u"Colour") == u"Green" && read(o, u"Colour", u"2") && shown(o, u"Colour") == u"(INVALID)" && !read(o, u"Colour", u"Blue") && read(o, u"Number", u"7") && !read(o, u"Number", u"x"), "bytes");
        Expect(read(o, u"bOn", u"YES") && shown(o, u"bOn") == u"True" && read(o, u"bOn", u"0") && !read(o, u"bOn", u"maybe") && !read(o, u"bOn", u"\"open"), "switches");
        Expect(read(o, u"Size", u"-1.5f") && shown(o, u"Size") == u"-1.500000" && read(o, u"Size", u"none") && shown(o, u"Size") == u"-1.500000", "fractions");
        Expect(read(o, u"Thing", u"None") && shown(o, u"Thing") == u"None" && read(o, u"Thing", u"Default__Plain") && !read(o, u"Thing", u"Core.Nothing") && !read(o, u"Thing", u"Plain'Core.Default__Parent") && !read(o, u"Thing", u"Unknown'Core.Default__Plain'") &&
                   !read(o, u"Kind", u"Plain'Core.Plain'") && !read(o, u"Kind", u"Core.Default__Plain"),
               "objects that are there, and those that are not");

        // Only what is not as usual
        const auto unusual = [&](const char16_t* n) { return ValueText(machine, variable(o, n), o.data + variable(o, n).offset, false, defaults.data + variable(defaults, n).offset); };
        read(o, u"Block", u"(Amount=1,Note=\"other\",Tag=Lamp)"), read(o, u"Blocks", u"((Note=\"x\"),(Amount=4),(Amount=9))");
        Expect(unusual(u"Block") == u"(Note=\"other\")" && unusual(u"Blocks") == u"(,(Amount=4),)" && unusual(u"List") == u"(3,1,2)", "structures as text, without what is as usual");

        // Saving: the child's own section, and the shared variable in the parent's.
        read(o, u"Shared", u"6"), read(o, u"List", u"(8,9)"), read(o, u"Text", u"new");
        call(o, u"SaveConfig");
        const SettingsSection &saved = *files.Find(file, u"Core.Child"), &above = *files.Find(file, u"Core.Parent");
        Expect(saved.List(u"List").size() == 2 && *saved.Find(u"List") == u"9" && *saved.Find(u"Text") == u"new" && *saved.Find(u"Size") == u"-1.500000" && !saved.Find(u"Shared") && *above.Find(u"Shared") == u"6" && *above.Find(u"Text") == u"one, \"two\"",
               "settings are saved where they belong");
        Expect(shown(defaults, u"Shared") == u"6" && shown(child, u"Shared") == u"6" && shown(child, u"List") == u"(8,9)" && shown(defaults, u"List") == u"(3,1,2)", "and the default objects have them");
        read(child, u"Text", u"by the class");
        call(o, u"StaticSaveConfig");
        Expect(*saved.Find(u"Text") == u"by the class" && shown(o, u"Text") == u"new", "a class saves its default object");
        const size_t changes = files.Changes();
        call(*world.Create(program.Find(u"Core.Plain"), u"None_1"), u"SaveConfig");
        Expect(files.Changes() == changes, "a class without settings saves nothing");
        bool refused = false;
        try
        {
            call(*world.Create(program.Find(u"Core.Single"), u"Single_1"), u"SaveConfig");
        }
        catch (const NotWritten&)
        {
            refused = true;
        }
        Expect(refused, "objects with sections of their own are not passed over in silence");

        ScriptObject &of_class = *world.Load(u"Core.Default__Holder"), &own = *world.Load(u"Core.Held");
        const auto component_of = [&](ScriptObject& of) { return *reinterpret_cast<ScriptObject**>(of.data + variable(of, u"Part").offset); };
        const auto part_at = [&](ScriptObject& of, int32_t i) { return reinterpret_cast<ScriptObject**>(reinterpret_cast<const ScriptArray*>(of.data + variable(of, u"Parts").offset)->data)[i]; };
        Expect(component_of(of_class)->path == u"Core.Default__Holder.First" && part_at(of_class, 0)->path == u"Core.Default__Holder.Second", "a default object keeps its components");
        Expect(component_of(own)->path == u"Core.Held.Mine" && part_at(own, 1) == component_of(own) && part_at(own, 0) != part_at(of_class, 0) && part_at(own, 0)->object_template == part_at(of_class, 0) && part_at(own, 0)->path.starts_with(u"Core.Held."),
               "another object has its own: the stored one, and one made for what is not stored");
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
