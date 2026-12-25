#include "definitions.h"

#include "byte_reader.h"

#include <array>
#include <string_view>

namespace Native
{
    namespace
    {
        struct TypeName
        {
            std::u16string_view name;
            VariableType type;
            int details; // object references after the common part
        };
        constexpr std::array kTypes{
            TypeName{ u"ByteProperty", VariableType::Byte, 1 },           TypeName{ u"IntProperty", VariableType::Int, 0 },
            TypeName{ u"BoolProperty", VariableType::Bool, 0 },           TypeName{ u"FloatProperty", VariableType::Float, 0 },
            TypeName{ u"ObjectProperty", VariableType::Object, 1 },       TypeName{ u"ComponentProperty", VariableType::Component, 1 },
            TypeName{ u"ClassProperty", VariableType::Class, 2 },         TypeName{ u"InterfaceProperty", VariableType::Interface, 1 },
            TypeName{ u"NameProperty", VariableType::Name, 0 },           TypeName{ u"StrProperty", VariableType::String, 0 },
            TypeName{ u"ArrayProperty", VariableType::Array, 1 },         TypeName{ u"MapProperty", VariableType::Map, 2 },
            TypeName{ u"StructProperty", VariableType::Structure, 1 },    TypeName{ u"DelegateProperty", VariableType::Delegate, 2 },
        };

        const TypeName* FindType(std::u16string_view name)
        {
            for (const TypeName& t : kTypes)
                if (t.name == name)
                    return &t;
            return nullptr;
        }

        class DefinitionReader
        {
        public:
            DefinitionReader(const Package& package, const PackageExport& object)
                : m_package(package), m_object(object), m_class(package.ClassName(object)), m_in(package.Data(object))
            {
            }

            Definition ReadAll()
            {
                Definition d;
                m_in.U32(); // index for network play
                if (m_class != u"Class" && !IsNone(Name()))
                    throw FormatError("values where none were expected");
                d.next = Object();
                if (const TypeName* type = FindType(m_class))
                    d.what = Variable(*type);
                else if (m_class == u"Enum")
                    d.what = Enum();
                else if (m_class == u"Const")
                    d.what = ConstantDefinition{ m_in.Text() };
                else
                {
                    d.parent = Object();
                    d.first_child = Object();
                    m_in.U32(); // the code's size in memory (script_code.h)
                    m_in.Skip(m_in.U32());
                    if (m_class == u"Function")
                        d.what = Function();
                    else if (m_class == u"ScriptStruct")
                    {
                        StructureDefinition s;
                        s.flags = m_in.U32();
                        s.defaults_offset = m_object.offset + uint32_t(m_in.At());
                        s.defaults = Values();
                        d.what = std::move(s);
                    }
                    else if (m_class == u"State")
                        d.what = State();
                    else if (m_class == u"Class")
                        d.what = Class();
                    else
                        throw FormatError("not a definition");
                }
                if (m_in.Left())
                    throw FormatError(std::to_string(m_in.Left()) + " bytes are left over");
                return d;
            }

        private:
            ObjectReference Object()
            {
                const ObjectReference r = m_in.I32();
                if (r > 0 ? size_t(r) > m_package.Exports().size() : size_t(-int64_t(r)) > m_package.Imports().size())
                    throw FormatError("an object outside the tables");
                return r;
            }
            PackageName Name()
            {
                PackageName n;
                n.index = m_in.U32();
                n.number = m_in.U32();
                if (n.index >= m_package.Names().size())
                    throw FormatError("a name outside the table");
                return n;
            }
            bool IsNone(PackageName n) const { return m_package.Names()[n.index] == u"None"; }

            VariableDefinition Variable(const TypeName& type)
            {
                VariableDefinition v;
                v.type = type.type;
                v.count = m_in.I32();
                v.flags = m_in.U64();
                if (v.flags & VariableDefinition::kReplicated)
                    v.replication = Short();
                if (type.details > 0)
                    v.detail = Object();
                if (type.details > 1)
                    v.second_detail = Object();
                return v;
            }

            EnumDefinition Enum()
            {
                EnumDefinition e;
                e.names.resize(m_in.Count(8));
                for (PackageName& n : e.names)
                    n = Name();
                return e;
            }

            FunctionDefinition Function()
            {
                FunctionDefinition f;
                f.native_number = Short();
                f.operator_precedence = m_in.Take(1)[0];
                f.flags = m_in.U32();
                if (f.flags & FunctionDefinition::kReplicated)
                    f.replication = Short();
                return f;
            }

            StateDefinition State()
            {
                StateDefinition s;
                s.probe_mask = m_in.U32();
                s.label_table = Short();
                s.flags = m_in.U32();
                s.functions = NamedObjects();
                return s;
            }

            ClassDefinition Class()
            {
                ClassDefinition c;
                c.state = State();
                c.flags = m_in.U32();
                c.within = Object();
                c.config_name = Name();
                c.components = NamedObjects();
                c.interfaces.resize(m_in.Count(8));
                for (auto& [interface_class, variable] : c.interfaces)
                {
                    interface_class = Object();
                    variable = Object();
                }
                c.library = Name();
                c.default_object = Object();
                return c;
            }

            std::vector<std::pair<PackageName, ObjectReference>> NamedObjects()
            {
                std::vector<std::pair<PackageName, ObjectReference>> list(m_in.Count(12));
                for (auto& [name, object] : list)
                {
                    name = Name();
                    object = Object();
                }
                return list;
            }

            // Values up to the name None.
            std::vector<PropertyValue> Values()
            {
                std::vector<PropertyValue> values;
                for (;;)
                {
                    PropertyValue v;
                    v.name = Name();
                    if (IsNone(v.name))
                        return values;
                    v.type = Name();
                    const TypeName* type = FindType(m_package.Names()[v.type.index]);
                    if (!type)
                        throw FormatError("a value of an unknown type");
                    v.size = m_in.U32();
                    v.array_index = m_in.U32();
                    if (type->type == VariableType::Structure || type->type == VariableType::Byte)
                        v.detail = Name();
                    if (type->type == VariableType::Bool)
                        v.boolean = m_in.Take(1)[0] != 0;
                    v.offset = m_object.offset + uint32_t(m_in.At());
                    m_in.Skip(v.size);
                    values.push_back(v);
                }
            }

            uint16_t Short()
            {
                const auto b = m_in.Take(2);
                return uint16_t(b[0] << 8 | b[1]);
            }

            const Package& m_package;
            const PackageExport& m_object;
            std::u16string m_class;
            ByteReader m_in;
        };
    }

    std::optional<VariableType> VariableTypeFromName(std::u16string_view name)
    {
        const TypeName* t = FindType(name);
        return t ? std::optional(t->type) : std::nullopt;
    }

    bool IsDefinition(const Package& package, const PackageExport& object)
    {
        const std::u16string c = package.ClassName(object);
        return FindType(c) || c == u"Enum" || c == u"Const" || c == u"Function" || c == u"ScriptStruct" || c == u"State" || c == u"Class";
    }

    std::optional<Definition> ReadDefinition(const Package& package, const PackageExport& object, std::string& error)
    {
        try
        {
            return DefinitionReader(package, object).ReadAll();
        }
        catch (const FormatError& e)
        {
            error = e.what();
            return std::nullopt;
        }
    }
}
