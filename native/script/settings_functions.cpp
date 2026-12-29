// Saving an object's settings: UObject::SaveConfig, 8236EFF8. The settings files in memory change, and then the classes' default
// objects take their values from them again. On the console the files themselves are never written.

#include "byte_reader.h"
#include "machine.h"
#include "text.h"
#include "value_text.h"

#include <cstddef>
#include <cstdio>
#include <new>
#include <vector>

namespace Native
{
    namespace
    {
        constexpr uint32_t kHasSettings = 0x4, kSectionPerObject = 0x400;   // of a class
        constexpr uint64_t kSetting = 0x4000, kSettingOfOwner = 0x40000;    // of a variable
        constexpr uint32_t kStrictConfig = 0x40, kAtomic = 0x10;            // of a structure

        template <typename T> const T& As(const std::byte* value) { return *std::launder(reinterpret_cast<const T*>(value)); }

        const ClassDefinition& ClassAt(ScriptMachine& m, DefinitionId cls) { return std::get<ClassDefinition>(m.Program().Get(cls).what); }
    }

    std::u16string ValueText(ScriptMachine& m, const ObjectVariable& v, const std::byte* value, bool inside, const std::byte* usual)
    {
        // 82357C30: line ends and tabs as \n, \r and \t; quotes stay as they are.
        const auto quoted = [&](const std::u16string& text) {
            std::u16string out = u"\"";
            for (const char16_t c : text)
                if (c == u'\n' || c == u'\r' || c == u'\t')
                    out += u'\\', out += c == u'\n' ? u'n' : c == u'\r' ? u'r' : u't';
                else
                    out += c;
            return out + u'"';
        };
        switch (v.type)
        {
        case VariableType::Int: return WideText(std::to_string(As<int32_t>(value))); // 8237BAD8
        case VariableType::Bool: return As<bool>(value) ? u"True" : u"False";        // 8237C960
        case VariableType::Float: return WideText(DecimalText(double(As<float>(value)), 6)); // 8237D060: %f
        case VariableType::Byte: // 8237B670; the last name of an enum only counts the others
        {
            const uint8_t number = As<uint8_t>(value);
            if (!v.names)
                return WideText(std::to_string(number));
            if (size_t(number) + 1 >= v.names->names.size())
                return u"(INVALID)";
            return m.World().Names().Text(m.World().Name(v.names_package, v.names->names[number]));
        }
        case VariableType::Name: // 8237FC28
        {
            const std::u16string text = m.World().Names().Text(As<ScriptName>(value));
            return !inside ? text : As<ScriptName>(value) == ScriptName{} ? u"" : u'"' + text + u'"';
        }
        case VariableType::String: return inside && !As<std::u16string>(value).empty() ? quoted(As<std::u16string>(value)) : As<std::u16string>(value); // 82380080
        case VariableType::Object:
        case VariableType::Class: // 8237DF88
        {
            const ScriptObject* o = As<ScriptObject*>(value);
            if (!o)
                return u"None";
            const DefinitionId cls = o->type ? o->type->id : o->stored ? m.Program().ClassOf(o->stored) : DefinitionId{};
            if (!cls && !m.Program().IsClass(o->stored))
                throw NotWritten("the class of an object without variables");
            return (cls ? m.Program().Name(cls) : u"Class") + u"'" + PathOf(m, o) + u"'";
        }
        case VariableType::Structure: // 82382128: its own members first, then the parents'
        {
            std::u16string text;
            const std::byte* const other = v.structure->flags & kAtomic ? nullptr : usual;
            for (const ObjectType* t = v.structure; t; t = t->parent)
                for (const ObjectVariable& member : t->variables)
                    if (!(v.structure->flags & kStrictConfig) || (member.flags & kSetting))
                        for (uint32_t i = 0; i < member.count; i++)
                        {
                            const size_t at = member.offset + size_t(i) * member.element_size;
                            if (other && EqualValues(member, value + at, other + at)) // 8237AC08
                                continue;
                            const std::u16string name = m.World().Names().Text(member.name);
                            text += text.empty() ? u'(' : u',';
                            text += (member.count == 1 ? name : ValueReader::IndexedName(name, i)) + u'=' +
                                    ValueText(m, member, value + at, true, other ? other + at : nullptr);
                        }
            return text.empty() ? text : text + u')';
        }
        case VariableType::Array: // 82380908
        {
            std::u16string text;
            const auto& list = As<ScriptArray>(value);
            const ObjectVariable& element = *v.element;
            // What a new one would be, for those that the usual list has no equal of
            std::vector<std::max_align_t> room(usual && element.structure ? element.element_size / sizeof(std::max_align_t) + 1 : 0);
            const std::byte* fresh = room.empty() ? nullptr : m.World().Defaults(*element.structure);
            std::byte* const empty = !room.empty() && !fresh ? reinterpret_cast<std::byte*>(room.data()) : nullptr;
            if (empty)
                ConstructValue(element, empty), fresh = empty;
            for (int32_t i = 0; i < list.count; i++)
            {
                const std::byte* const other = usual && i < As<ScriptArray>(usual).count ? As<ScriptArray>(usual).data + size_t(i) * element.element_size : fresh;
                text += text.empty() ? u'(' : u',';
                text += ValueText(m, element, list.data + size_t(i) * element.element_size, true, other);
            }
            if (empty)
                DestroyValue(element, empty);
            return text.empty() ? text : text + u')';
        }
        default: throw NotWritten("the text of a component, interface, delegate or map");
        }
    }

    void SaveSettings(ScriptMachine& m, ScriptObject& object)
    {
        ScriptProgram& program = m.Program();
        ObjectWorld& world = m.World();
        const DefinitionId cls = object.type->id;
        if (!(ClassAt(m, cls).flags & kHasSettings))
            return;
        if ((ClassAt(m, cls).flags & kSectionPerObject) && !object.is_template)
            throw NotWritten("settings of single objects");
        SettingsFiles* settings = world.Settings();
        if (!settings)
            throw NotWritten("saving without settings files");

        const std::u16string own_file = world.SettingsFileOf(cls);
        bool all_classes = false, from_parents = false;
        for (const ObjectType* t = object.type; t; t = t->parent)
            for (const ObjectVariable& v : t->variables)
            {
                if (!(v.flags & kSetting))
                    continue;
                const bool of_owner = (v.flags & kSettingOfOwner) != 0;
                if (of_owner)
                {
                    all_classes = true;
                    from_parents |= t != object.type;
                }
                SettingsSection* section = settings->Change(of_owner ? world.SettingsFileOf(t->id) : own_file, program.Path(of_owner ? t->id : cls));
                if (!section)
                    continue;
                const std::u16string name = world.Names().Text(v.name);
                const std::byte* value = object.data + v.offset;
                if (v.type == VariableType::Array)
                {
                    section->Remove(name);
                    const auto& list = As<ScriptArray>(value);
                    for (int32_t i = 0; i < list.count; i++)
                        section->Add(name, ValueText(m, *v.element, list.data + size_t(i) * v.element->element_size, false));
                    continue;
                }
                for (uint32_t i = 0; i < v.count; i++)
                    section->Set(v.count == 1 ? name : ValueReader::IndexedName(name, i), ValueText(m, v, value + size_t(i) * v.element_size, false));
            }

        // 8236F6C4: the class's default object reads all of its variables from the class's own file; or, when others share one of the
        // variables, the default objects of all classes below the one that they come from read theirs.
        const auto read_again = [&](ScriptObject* o, const std::u16string* file) { world.ReadSettings(*m.Use(o), file); };
        if (!all_classes)
            return read_again(m.DefaultObject(world.Refer(cls.package, cls.object)), &own_file);
        DefinitionId top = cls;
        if (from_parents)
            for (;;)
            {
                const DefinitionId parent = program.Resolve(top.package, program.Get(top).parent);
                if (!parent || !(ClassAt(m, parent).flags & kHasSettings))
                    break;
                top = parent;
            }
        std::vector<ScriptObject*> defaults;
        for (const ScriptObject& o : world.Objects())
            if (o.type && o.loaded && o.stored && world.IsClassDefault(o) && program.IsA(o.type->id, top))
                defaults.push_back(const_cast<ScriptObject*>(&o));
        for (ScriptObject* o : defaults)
            read_again(o, nullptr);
    }

    void RegisterSettingsFunctions(ScriptMachine& machine)
    {
        machine.Register(u"Core.Object.SaveConfig", [](NativeCall& call) { SaveSettings(call.machine, *call.self); }); // 8233DD40
        machine.Register(u"Core.Object.StaticSaveConfig", [](NativeCall& call) { // 8233DD50
            const DefinitionId cls = call.self->type->id;
            SaveSettings(call.machine, *call.machine.Use(call.machine.DefaultObject(call.machine.World().Refer(cls.package, cls.object))));
        });
    }
}
