#include "objects.h"

#include "array_growth.h"
#include "byte_reader.h"
#include "text.h"
#include "value_text.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <new>
#include <unordered_set>

namespace Native
{
    namespace
    {
        constexpr int kMaximumDepth = 64; // of structures and arrays in each other

        // sub_82323CA0: members of a bare structure that are not stored. Transient ones are, in cooked packages.
        constexpr uint64_t kNativeOnly = 0x1000;

        uint32_t RoundUp(uint32_t value, uint32_t alignment) { return (value + alignment - 1) & ~(alignment - 1); }

        template <typename T> T& As(std::byte* value) { return *std::launder(reinterpret_cast<T*>(value)); }
        template <typename T> const T& As(const std::byte* value) { return *std::launder(reinterpret_cast<const T*>(value)); }

        // Calls `use` with a null pointer of the type that holds the value; not for Structure.
        template <typename Use> auto WithType(VariableType type, Use use)
        {
            switch (type)
            {
            case VariableType::Byte: return use(static_cast<uint8_t*>(nullptr));
            case VariableType::Int: return use(static_cast<int32_t*>(nullptr));
            case VariableType::Bool: return use(static_cast<bool*>(nullptr));
            case VariableType::Float: return use(static_cast<float*>(nullptr));
            case VariableType::Name: return use(static_cast<ScriptName*>(nullptr));
            case VariableType::String: return use(static_cast<std::u16string*>(nullptr));
            case VariableType::Array: return use(static_cast<ScriptArray*>(nullptr));
            case VariableType::Delegate: return use(static_cast<ScriptDelegate*>(nullptr));
            case VariableType::Map: return use(static_cast<std::byte*>(nullptr));
            default: return use(static_cast<ScriptObject**>(nullptr));
            }
        }

        std::byte* Allocate(size_t size, size_t alignment) { return static_cast<std::byte*>(::operator new(size, std::align_val_t(alignment))); }
        void Release(std::byte* memory, size_t alignment) { ::operator delete(memory, std::align_val_t(alignment)); }

        // Values of class and component variables are stored as plain objects.
        VariableType StoredType(VariableType type)
        {
            return type == VariableType::Class || type == VariableType::Component ? VariableType::Object : type;
        }

        struct DepthError : FormatError
        {
            DepthError() : FormatError("values too deep in each other") {}
        };
    }

    uint32_t NameTable::Index(const std::u16string& text)
    {
        const auto [it, added] = m_index.try_emplace(Folded(text), uint32_t(m_texts.size()));
        if (added)
            m_texts.push_back(text);
        return it->second;
    }

    std::u16string NameTable::Text(ScriptName name) const
    {
        std::u16string text = m_texts[name.index];
        if (name.number != 0)
        {
            text += u'_';
            for (const char c : std::to_string(name.number - 1))
                text += char16_t(c);
        }
        return text;
    }

    ScriptName NameTable::Split(const std::u16string& text)
    {
        const size_t dash = text.find_last_of(u'_');
        const size_t digits = dash == std::u16string::npos ? 0 : text.size() - dash - 1;
        if (dash != 0 && digits > 0 && digits < 10 && (digits == 1 || text[dash + 1] != u'0') &&
            std::all_of(text.begin() + ptrdiff_t(dash) + 1, text.end(), [](char16_t c) { return c >= u'0' && c <= u'9'; }))
        {
            uint32_t number = 0;
            for (size_t i = dash + 1; i < text.size(); i++)
                number = number * 10 + (text[i] - u'0');
            return { Index(text.substr(0, dash)), number + 1 };
        }
        return { text.empty() ? 0 : Index(text), 0 };
    }

    void ConstructValue(const ObjectVariable& v, std::byte* value)
    {
        if (v.type == VariableType::Structure)
            ConstructValues(*v.structure, value);
        else
            WithType(v.type, [&]<typename T>(T*) { ::new (value) T(); });
    }

    void DestroyValue(const ObjectVariable& v, std::byte* value)
    {
        if (v.type == VariableType::Structure)
            DestroyValues(*v.structure, value);
        else if (v.type == VariableType::Array)
        {
            ResizeArray(*v.element, As<ScriptArray>(value), 0);
            if (As<ScriptArray>(value).data)
                Release(As<ScriptArray>(value).data, v.element->alignment);
        }
        else
            WithType(v.type, [&]<typename T>(T*) { std::destroy_at(&As<T>(value)); });
    }

    void CopyValue(const ObjectVariable& v, std::byte* to, const std::byte* from)
    {
        if (v.type == VariableType::Structure)
            CopyValues(*v.structure, to, from);
        else if (v.type == VariableType::Array)
        {
            const ScriptArray& source = As<ScriptArray>(from);
            ScriptArray& target = As<ScriptArray>(to);
            ResizeArray(*v.element, target, source.count);
            for (int32_t i = 0; i < source.count; i++)
                CopyValue(*v.element, target.data + size_t(i) * v.element->element_size, source.data + size_t(i) * v.element->element_size);
        }
        else
            WithType(v.type, [&]<typename T>(T*) { As<T>(to) = As<T>(from); });
    }

    namespace
    {
        template <typename Use> void EachValue(const ObjectType& type, Use use)
        {
            for (const ObjectType* t = &type; t; t = t->parent)
                for (const ObjectVariable& v : t->variables)
                    for (uint32_t i = 0; i < v.count; i++)
                        use(v, size_t(v.offset) + size_t(i) * v.element_size);
        }
    }

    void ConstructValues(const ObjectType& type, std::byte* values)
    {
        EachValue(type, [&](const ObjectVariable& v, size_t at) { ConstructValue(v, values + at); });
    }
    void DestroyValues(const ObjectType& type, std::byte* values)
    {
        EachValue(type, [&](const ObjectVariable& v, size_t at) { DestroyValue(v, values + at); });
    }
    void CopyValues(const ObjectType& type, std::byte* to, const std::byte* from)
    {
        EachValue(type, [&](const ObjectVariable& v, size_t at) { CopyValue(v, to + at, from + at); });
    }

    void CopyWhole(const ObjectVariable& v, std::byte* to, const std::byte* from)
    {
        for (uint32_t i = 0; i < v.count; i++)
            CopyValue(v, to + size_t(i) * v.element_size, from + size_t(i) * v.element_size);
    }

    void MoveValue(const ObjectVariable& v, std::byte* to, std::byte* from)
    {
        if (v.type == VariableType::Structure)
            EachValue(*v.structure, [&](const ObjectVariable& member, size_t at) { MoveValue(member, to + at, from + at); });
        else if (v.type == VariableType::Array)
            std::swap(As<ScriptArray>(to), As<ScriptArray>(from));
        else
            WithType(v.type, [&]<typename T>(T*) { As<T>(to) = std::move(As<T>(from)); });
    }

    bool EqualValues(const ObjectVariable& v, const std::byte* a, const std::byte* b)
    {
        switch (v.type)
        {
        case VariableType::Byte: return As<uint8_t>(a) == As<uint8_t>(b);
        case VariableType::Int: return As<int32_t>(a) == As<int32_t>(b);
        case VariableType::Bool: return As<bool>(a) == As<bool>(b);
        case VariableType::Float: return As<float>(a) == As<float>(b);
        case VariableType::Name: return As<ScriptName>(a) == As<ScriptName>(b);
        case VariableType::String: return Folded(As<std::u16string>(a)) == Folded(As<std::u16string>(b));
        case VariableType::Delegate:
            return As<ScriptDelegate>(a).object == As<ScriptDelegate>(b).object && As<ScriptDelegate>(a).function == As<ScriptDelegate>(b).function;
        case VariableType::Array:
        {
            const ScriptArray &x = As<ScriptArray>(a), &y = As<ScriptArray>(b);
            bool same = x.count == y.count;
            for (int32_t i = 0; same && i < x.count; i++)
                same = EqualValues(*v.element, x.data + size_t(i) * v.element->element_size, y.data + size_t(i) * v.element->element_size);
            return same;
        }
        case VariableType::Structure: return EqualStructures(*v.structure, a, b);
        case VariableType::Map: return true;
        default: return As<ScriptObject*>(a) == As<ScriptObject*>(b);
        }
    }

    bool EqualStructures(const ObjectType& type, const std::byte* a, const std::byte* b)
    {
        bool same = true;
        EachValue(type, [&](const ObjectVariable& v, size_t at) { same = same && EqualValues(v, a + at, b + at); });
        return same;
    }

    namespace
    {
        void Reserve(const ObjectVariable& element, ScriptArray& array, int32_t capacity)
        {
            const size_t size = element.element_size;
            std::byte* data = Allocate(size_t(capacity) * size, element.alignment);
            for (int32_t i = 0; i < array.count; i++)
            {
                ConstructValue(element, data + size_t(i) * size);
                MoveValue(element, data + size_t(i) * size, array.data + size_t(i) * size);
                DestroyValue(element, array.data + size_t(i) * size);
            }
            if (array.data)
                Release(array.data, element.alignment);
            array.data = data;
            array.capacity = capacity;
        }
    }

    void ResizeArray(const ObjectVariable& element, ScriptArray& array, int32_t count)
    {
        const size_t size = element.element_size;
        while (array.count > count)
            DestroyValue(element, array.data + size_t(--array.count) * size);
        if (count > array.capacity)
            Reserve(element, array, count);
        for (; array.count < count; array.count++)
            ConstructValue(element, array.data + size_t(array.count) * size);
    }

    void InsertInArray(const ObjectVariable& element, ScriptArray& array, int32_t at, int32_t count)
    {
        const size_t size = element.element_size;
        const int32_t before = array.count;
        if (count > INT32_MAX - before)
            throw FormatError("a list of an impossible length");
        if (before + count > array.capacity)
            Reserve(element, array, std::max(before + count, ArrayCapacityFor(before + count, array.capacity, int32_t(size))));
        ResizeArray(element, array, before + count);
        for (int32_t i = before - 1; i >= at; i--)
        {
            std::byte* from = array.data + size_t(i) * size;
            MoveValue(element, from + size_t(count) * size, from);
            DestroyValue(element, from);
            ConstructValue(element, from);
        }
    }

    void RemoveFromArray(const ObjectVariable& element, ScriptArray& array, int32_t at, int32_t count)
    {
        const size_t size = element.element_size;
        for (int32_t i = at; i + count < array.count; i++)
            MoveValue(element, array.data + size_t(i) * size, array.data + size_t(i + count) * size);
        ResizeArray(element, array, array.count - count);
    }

    ObjectWorld::~ObjectWorld()
    {
        for (const auto& [type, values] : m_defaults)
            if (values)
            {
                DestroyValues(*type, values);
                Release(values, type->alignment);
            }
        for (ScriptObject& o : m_objects)
            Free(o);
        ForgetMade();
    }

    void ObjectWorld::Free(ScriptObject& object)
    {
        if (!object.data)
            return;
        DestroyValues(*object.type, object.data);
        Release(object.data, object.type->alignment);
        object.data = nullptr;
    }

    void ObjectWorld::SetVariable(ObjectVariable& v, uint32_t package, const VariableDefinition& d)
    {
        v.type = d.type;
        v.flags = d.flags;
        if (d.count < 0 || d.count > 0x10000)
            throw FormatError("a fixed array of an impossible size");
        v.count = uint32_t(d.count);
        if (d.type == VariableType::Structure)
        {
            const DefinitionId s = m_program.Resolve(package, d.detail);
            if (!s)
                throw FormatError("a structure that no package declares");
            v.structure = &Type(s);
            v.alignment = v.structure->alignment;
            v.element_size = RoundUp(v.structure->size, v.structure->alignment);
        }
        else
            WithType(d.type, [&]<typename T>(T*) {
                v.element_size = sizeof(T);
                v.alignment = alignof(T);
            });
        if (d.type == VariableType::Array)
        {
            const DefinitionId e = m_program.Resolve(package, d.detail);
            const auto* inner = e ? std::get_if<VariableDefinition>(&m_program.Get(e).what) : nullptr;
            if (!inner || inner->type == VariableType::Array)
                throw FormatError("a list without a type for its elements");
            auto element = std::make_unique<ObjectVariable>();
            element->id = e;
            SetVariable(*element, e.package, *inner);
            element->count = 1;
            v.element = std::move(element);
        }
        if (d.type == VariableType::Byte && d.detail != 0)
            if (const DefinitionId e = m_program.Resolve(package, d.detail))
            {
                v.names = std::get_if<EnumDefinition>(&m_program.Get(e).what);
                v.names_package = e.package;
            }
    }

    ObjectVariable PlainVariable(VariableType type)
    {
        ObjectVariable v;
        v.type = type;
        WithType(type, [&]<typename T>(T*) {
            v.element_size = sizeof(T);
            v.alignment = alignof(T);
        });
        return v;
    }

    const std::byte* ObjectWorld::Defaults(const ObjectType& structure)
    {
        if (const auto it = m_defaults.find(&structure); it != m_defaults.end())
            return it->second;
        const auto& d = std::get<StructureDefinition>(m_program.Get(structure.id).what);
        if (d.defaults.empty())
            return m_defaults[&structure] = nullptr;
        std::byte* values = Allocate(std::max<size_t>(structure.size, 1), structure.alignment);
        ConstructValues(structure, values);
        m_defaults[&structure] = values;
        ByteReader in(m_program.PackageAt(structure.id.package).Bytes());
        in.Skip(d.defaults_offset);
        ReadValues(in, structure.id.package, structure, values, 0);
        return values;
    }

    const ObjectType& ObjectWorld::Type(DefinitionId id)
    {
        if (const auto it = m_types.find(id); it != m_types.end())
        {
            if (!it->second)
                throw FormatError("a type that contains itself");
            return *it->second;
        }
        m_types.emplace(id, nullptr);
        auto type = std::make_unique<ObjectType>();
        type->id = id;
        const Definition& d = m_program.Get(id);
        if (const auto* s = std::get_if<StructureDefinition>(&d.what))
            type->flags = s->flags;
        if (d.parent != 0 && !std::holds_alternative<FunctionDefinition>(d.what))
        {
            const DefinitionId parent = m_program.Resolve(id.package, d.parent);
            if (!parent)
                throw FormatError("a parent that no package declares");
            type->parent = &Type(parent);
            type->size = type->parent->size;
            type->alignment = type->parent->alignment;
            type->by_name = type->parent->by_name;
        }
        for (const DefinitionId member : m_program.Variables(id))
        {
            ObjectVariable v;
            v.id = member;
            v.name = Name(member.package, m_program.PackageAt(member.package).Exports()[size_t(member.object) - 1].name);
            SetVariable(v, id.package, std::get<VariableDefinition>(m_program.Get(member).what));
            v.offset = RoundUp(type->size, v.alignment);
            const uint64_t end = v.offset + uint64_t(v.element_size) * v.count;
            if (end > 0x10000000)
                throw FormatError("a type of an impossible size");
            type->size = uint32_t(end);
            type->alignment = std::max(type->alignment, v.alignment);
            type->variables.push_back(std::move(v));
        }
        for (const ObjectVariable& v : type->variables)
            type->by_name[v.name] = &v;
        return *(m_types[id] = std::move(type));
    }

    ScriptName ObjectWorld::Name(uint32_t package, PackageName name)
    {
        if (m_package_names.size() <= package)
            m_package_names.resize(package + 1);
        const auto& texts = m_program.PackageAt(package).Names();
        auto& known = m_package_names[package];
        if (known.empty())
            known.resize(texts.size(), ~0u);
        if (name.index >= known.size())
            throw FormatError("a name outside the table");
        if (known[name.index] == ~0u)
            known[name.index] = m_names.Index(texts[name.index]);
        return { known[name.index], name.number };
    }

    // Under what an object is known. The first one with a path has it for itself, those of other classes with their class.
    std::u16string ObjectWorld::Key(const std::u16string& path, const std::u16string& kind) const
    {
        const DefinitionId first = m_program.FindObject(path);
        return first && Folded(m_program.Kind(first)) != Folded(kind) ? Folded(path + u"\n" + kind) : Folded(path);
    }

    ScriptObject* ObjectWorld::Refer(DefinitionId stored, std::u16string path)
    {
        const DefinitionId one = stored ? stored : m_program.FindObject(path);
        return Refer(stored, std::move(path), one ? m_program.Kind(one) : std::u16string());
    }

    ScriptObject* ObjectWorld::Refer(DefinitionId stored, std::u16string path, const std::u16string& kind)
    {
        ScriptObject*& known = m_by_path[Key(path, kind)];
        if (!known)
        {
            known = &m_objects.emplace_back();
            known->stored = stored;
            known->path = std::move(path);
        }
        return known;
    }

    void ObjectWorld::HasCome(DefinitionId stored)
    {
        if (const auto known = m_by_path.find(Key(m_program.Path(stored), m_program.Kind(stored))); known != m_by_path.end() && known->second && !known->second->loaded && !known->second->data)
            known->second->stored = stored;
    }

    bool ObjectWorld::Comes(DefinitionId stored) const
    {
        constexpr uint64_t kForThePlayer = uint64_t(1) << 48; // all that the loader asks for: +324 of a LinkerLoad
        const std::vector<PackageExport>& all = m_program.PackageAt(stored.package).Exports();
        size_t steps = 0;
        for (ObjectReference at = stored.object; at > 0; at = all[size_t(at) - 1].outer)
            if (size_t(at) > all.size() || steps++ > all.size())
                throw FormatError("an object outside the tables");
            else if (!(all[size_t(at) - 1].object_flags & kForThePlayer))
                return false;
        return true;
    }

    ScriptObject* ObjectWorld::Refer(uint32_t package, ObjectReference reference)
    {
        if (reference == 0)
            return nullptr;
        const Package& p = m_program.PackageAt(package);
        if (reference > 0 ? size_t(reference) > p.Exports().size() : size_t(-int64_t(reference)) > p.Imports().size())
            throw FormatError("an object outside the tables");
        if (reference > 0)
        {
            const DefinitionId id{ package, reference };
            return Comes(id) ? Refer(id, m_program.Path(id)) : nullptr;
        }
        std::u16string path = p.Path(reference);
        const std::u16string kind = p.Text(p.Imports()[size_t(-int64_t(reference)) - 1].class_name);
        const DefinitionId id = m_program.FindObject(path, kind);
        return Refer(id, std::move(path), kind);
    }

    ScriptObject* ObjectWorld::Load(const std::u16string& path)
    {
        const DefinitionId id = m_program.FindObject(path);
        if (!id)
            throw FormatError("no such object");
        ScriptObject* object = Refer(id, m_program.Path(id));
        Load(*object);
        return object;
    }

    ScriptObject* ObjectWorld::Find(const std::u16string& path)
    {
        ScriptObject* object = nullptr;
        if (const auto it = m_by_path.find(Folded(path)); it != m_by_path.end())
            object = it->second;
        else if (const DefinitionId id = m_program.FindObject(path))
            object = Refer(id, m_program.Path(id));
        return object && (!is_there || is_there(*object)) ? object : nullptr;
    }

    ScriptObject* ObjectWorld::Find(const std::u16string& path, const std::u16string& kind)
    {
        const DefinitionId id = m_program.FindObject(path, kind);
        ScriptObject* const object = id ? Refer(id, m_program.Path(id), kind) : nullptr;
        return object && (!is_there || is_there(*object)) ? object : nullptr;
    }

    void ObjectWorld::LoadAll()
    {
        for (size_t i = 0; i < m_objects.size(); i++) // grows while it runs
            Load(m_objects[i]);
    }

    void ObjectWorld::Construct(ScriptObject& object, const ObjectType& type, const ScriptObject* from)
    {
        object.type = &type;
        object.object_template = from;
        if (!object.data) // else in the place of one that ended
            object.data = Allocate(std::max<size_t>(type.size, 1), type.alignment);
        ConstructValues(type, object.data);
        if (from && from->data)
            for (const ObjectType* t = from->type; t; t = t->parent)
                if (m_program.IsA(type.id, t->id))
                {
                    CopyValues(*t, object.data, from->data);
                    break;
                }
        // 8236FD58 copies the bytes of such a list; the engine's own constructor then makes it empty.
        constexpr uint64_t kCopied = 0x400000;
        EachValue(type, [&](const ObjectVariable& v, size_t at) {
            if (v.type == VariableType::Array && (v.flags & (kNativeOnly | kCopied)) == kNativeOnly)
                ResizeArray(*v.element, As<ScriptArray>(object.data + at), 0);
        });
    }

    const ScriptObject* ObjectWorld::TemplateFor(DefinitionId cls, const ScriptObject* given)
    {
        if (!given)
            if (const auto& c = std::get<ClassDefinition>(m_program.Get(cls).what); c.default_object != 0)
            {
                ScriptObject* t = Refer(cls.package, c.default_object);
                Load(*t);
                return t;
            }
        return given;
    }

    ScriptObject* ObjectWorld::Create(DefinitionId cls, std::u16string path, const ScriptObject* object_template)
    {
        ScriptObject& object = m_objects.emplace_back();
        object.path = std::move(path);
        object.loaded = true;
        m_by_path.try_emplace(Folded(object.path), &object);
        Construct(object, Type(cls), TemplateFor(cls, object_template));
        return &object;
    }

    uint64_t ObjectWorld::FlagsOf(const ScriptObject& object)
    {
        const auto v = object.type->by_name.find({ m_names.Index(u"ObjectFlags"), 0 });
        uint32_t words[2]{}; // the high one first
        if (v != object.type->by_name.end() && v->second->element_size == sizeof(words))
            std::memcpy(words, object.data + v->second->offset, sizeof(words));
        return uint64_t(words[0]) << 32 | words[1];
    }

    // 82374580, 8236FD58
    ScriptObject* ObjectWorld::New(DefinitionId cls, ScriptObject* outer, ScriptName name, uint64_t flags, const ScriptObject* object_template)
    {
        return Make(m_made, cls, outer, name, flags, object_template);
    }

    ScriptName ObjectWorld::FreeName(DefinitionId cls, const ScriptObject* outer, const std::u16string& text) // 823742B0
    {
        ScriptName name{ m_names.Index(text), 0 };
        m_named.push_back(cls);
        do
            name.number = uint32_t(++LastNumber(cls));
        while (m_by_path.contains(Folded((outer ? outer->path + u"." : std::u16string()) + m_names.Text(name))));
        return name;
    }

    ScriptObject* ObjectWorld::Make(std::deque<ScriptObject>& where, DefinitionId cls, ScriptObject* outer, ScriptName name, uint64_t flags, const ScriptObject* object_template)
    {
        const auto& definition = std::get<ClassDefinition>(m_program.Get(cls).what);
        const auto path_of = [&](ScriptName n) { return (outer ? outer->path + u"." : std::u16string()) + m_names.Text(n); };
        if (name == ScriptName{})
            name = FreeName(cls, outer, m_program.Name(cls));
        const ObjectType& type = Type(cls);
        const ScriptObject* from = TemplateFor(cls, object_template);
        const auto there = m_by_path.find(Folded(path_of(name)));
        const bool again = there != m_by_path.end();
        // One of the same class with this name ends, and the new one is made where it was: whoever still refers to it has the new one then.
        if (again && (!there->second || there->second->type != &type || !there->second->data || there->second == from))
            throw FormatError("a new object in the place of another");
        const bool in_place = !again && &where == &m_made && !m_free.empty(); // of one that nobody knew any more
        ScriptObject& object = again ? *there->second : in_place ? *m_free.back() : where.emplace_back();
        if (in_place)
            m_free.pop_back();
        if (again)
        {
            constexpr uint64_t kStay = 0x0C00018000086000; // 82374F9C: of its flags
            flags |= FlagsOf(object) & kStay;
            DestroyValues(type, object.data), std::memset(object.data, 0, type.size);
            object.state.reset(), object.singular = object.pending_kill = false;
        }
        else
            m_by_path[Folded(path_of(name))] = &object, object.path = path_of(name);
        object.loaded = true;
        Construct(object, type, from);
        object.is_template = (flags & kTemplate) != 0;

        constexpr uint32_t kTransientClass = 0x8;
        constexpr uint64_t kTransient = uint64_t(1) << 46, kInitialized = 0x100000;
        flags |= kInitialized | (definition.flags & kTransientClass ? kTransient : 0);
        const uint32_t words[2] = { uint32_t(flags >> 32), uint32_t(flags) };
        const ObjectType* root = object.type;
        while (root->parent)
            root = root->parent;
        // Of what every object knows about itself nothing is copied from the template.
        for (const ObjectVariable& v : root->variables)
        {
            const std::u16string& n = m_names.Text(v.name.index);
            std::byte* at = object.data + v.offset;
            if (n == u"Outer")
                As<ScriptObject*>(at) = outer;
            else if (n == u"Class")
                As<ScriptObject*>(at) = Refer(cls.package, cls.object);
            else if (n == u"Name")
                As<ScriptName>(at) = name;
            else if (n == u"ObjectArchetype")
                As<ScriptObject*>(at) = const_cast<ScriptObject*>(object.object_template);
            else if (n == u"NetIndex")
                As<int32_t>(at) = -1;
            else if (n == u"ObjectFlags" && v.element_size == sizeof(words))
                std::memcpy(at, words, sizeof(words));
            else
            {
                DestroyValue(v, at);
                std::memset(at, 0, v.element_size);
                ConstructValue(v, at);
            }
        }
        return &object;
    }

    void ObjectWorld::ForgetMade()
    {
        for (ScriptObject& o : m_made)
        {
            m_by_path.erase(Folded(o.path));
            Free(o);
        }
        m_made.clear(), m_free.clear();
    }

    void ObjectWorld::Unload(const std::vector<ScriptObject*>& objects)
    {
        const std::unordered_set<const ScriptObject*> made = [&] {
            std::unordered_set<const ScriptObject*> all;
            for (const ScriptObject& o : m_made)
                all.insert(&o);
            return all;
        }();
        for (ScriptObject* const o : objects)
        {
            if (!o->data)
                continue;
            Free(*o);
            if (!o->stored) // it was made by Create or New
                if (const auto it = m_by_path.find(Folded(o->path)); it != m_by_path.end() && it->second == o)
                    m_by_path.erase(it);
            DefinitionId stored = o->stored;
            std::u16string path = stored ? std::move(o->path) : std::u16string();
            *o = ScriptObject();
            o->stored = stored, o->path = std::move(path);
            if (made.contains(o))
                m_free.push_back(o);
        }
    }

    void ObjectWorld::FreeNames(const std::function<bool(const ScriptObject&)>& in_use)
    {
        std::erase_if(m_by_path, [&](const auto& named) { return named.second && !named.second->stored && !in_use(*named.second); });
    }

    void ObjectWorld::Load(ScriptObject& object)
    {
        if (object.loaded || !object.stored)
            return;
        if (std::find(m_loading.begin(), m_loading.end(), &object) != m_loading.end())
            throw FormatError("an object that is its own template");
        if (object.data)
            throw FormatError("an object that could not be loaded before");
        m_loading.push_back(&object);
        struct Leave
        {
            std::vector<ScriptObject*>& stack;
            ~Leave() { stack.pop_back(); }
        } leave{ m_loading };

        const uint32_t package = object.stored.package;
        const Package& p = m_program.PackageAt(package);
        const PackageExport& e = p.Exports()[size_t(object.stored.object) - 1];
        const DefinitionId cls = e.object_class == 0 ? DefinitionId{} : m_program.Resolve(package, e.object_class);
        if (!cls)
        {
            object.loaded = true; // a class, function or variable itself, or of a class without script
            return;
        }
        const ObjectType& type = Type(cls);

        // The template: the archetype if there is one; a class's default object starts from its parent class's.
        const ScriptObject* from = nullptr;
        constexpr uint64_t kClassDefault = 0x200;
        if (e.archetype != 0)
        {
            ScriptObject* t = Refer(package, e.archetype);
            Load(*t);
            from = t;
        }
        else if (const DefinitionId parent = (e.object_flags & kClassDefault) ? (type.parent ? type.parent->id : DefinitionId{}) : cls)
        {
            const auto& c = std::get<ClassDefinition>(m_program.Get(parent).what);
            if (c.default_object != 0)
            {
                ScriptObject* t = Refer(parent.package, c.default_object);
                Load(*t);
                from = t;
            }
        }
        Construct(object, type, from);
        object.is_template = (e.object_flags & kTemplate) != 0;

        // What every object knows about itself, which is not stored with it.
        const auto set = [&]<typename T>(const char16_t* name, T value) {
            const auto it = type.by_name.find({ m_names.Index(name), 0 });
            if (it != type.by_name.end() && it->second->element_size == sizeof(T))
                As<T>(object.data + it->second->offset) = value;
        };
        const auto dot = object.path.find_last_of(u'.');
        set(u"Outer", e.outer != 0 ? Refer(package, e.outer) : dot == std::u16string::npos ? nullptr : Refer(DefinitionId{}, object.path.substr(0, dot)));
        set(u"Class", Refer(package, e.object_class));
        set(u"Name", Name(package, e.name));
        set(u"ObjectArchetype", const_cast<ScriptObject*>(from));

        ByteReader in(p.Data(e));
        // 8236BB7C: first of all the state that the object is in.
        if (constexpr uint64_t kHasStates = uint64_t(1) << 57; e.object_flags & kHasStates)
        {
            if (p.Version() < 691)
                throw FormatError("a state stored in an old way");
            auto state = std::make_unique<StateFrame>();
            state->is_stored = true;
            state->stored.code = in.I32();
            state->stored.state = in.I32();
            state->probe_mask = in.U32();
            state->latent_action = in.U16();
            state->stored_stack.resize(in.Count(12));
            for (StateFrame::Stored& s : state->stored_stack) // 8236B880
            {
                s.state = in.I32();
                s.code = in.I32();
                s.offset = in.U32();
            }
            if (state->stored.code != 0)
                state->stored.offset = in.U32();
            object.state = std::move(state);
        }
        // 823BA220, 82482A28: these two store a list of 16-bit numbers (their shadow map) before all else. Of a class's
        // default object only the variables are stored.
        if (!(e.object_flags & kClassDefault))
            for (const char16_t* dominant : { u"Engine.DominantDirectionalLightComponent", u"Engine.DominantSpotLightComponent" })
                if (const DefinitionId light = m_program.Find(dominant); light && m_program.IsA(cls, light))
                {
                    object.early_data = in.At();
                    in.Skip(size_t(in.Count(2)) * 2);
                }
        // A component that is not itself a default object says first which class's default object it belongs to, and inside
        // default objects also under which name.
        if (!(e.object_flags & kClassDefault) && m_program.IsA(cls, m_program.Find(u"Core.Component")))
        {
            Refer(package, in.I32());
            if (IsInDefaults(package, e.outer))
                in.Skip(8);
        }
        in.U32(); // index for network play
        ReadValues(in, package, type, object.data, 0);
        object.engine_data = in.Left();
        object.loaded = true;
        if (e.object_flags & kClassDefault) // 8234C5B4: only then, each class with its own section; the parents' values came with the copy
            ReadSettings(object);
        else
            UseOwnComponents(object);
    }

    // An object's copy of its template still names the template's components; its own ones, which were made from those, take their places.
    // One that is not stored, because it is the same as in the template, is made now.
    void ObjectWorld::UseOwnComponents(ScriptObject& object)
    {
        const uint32_t package = object.stored.package;
        const Package& p = m_program.PackageAt(package);
        auto& components = m_components[package];
        if (components.empty())
        {
            const DefinitionId component = m_program.Find(u"Core.Component");
            for (size_t i = 0; i < p.Exports().size(); i++)
                if (const PackageExport& e = p.Exports()[i]; e.outer > 0 && e.archetype != 0 && e.object_class != 0)
                    if (const DefinitionId cls = m_program.Resolve(package, e.object_class); cls && m_program.IsA(cls, component))
                        components.emplace(e.outer, ObjectReference(i + 1));
            components.emplace(0, 0); // looked through
        }
        std::map<const ScriptObject*, ScriptObject*> own;
        for (auto [it, end] = components.equal_range(object.stored.object); it != end; ++it)
            own.emplace(Refer(package, p.Exports()[size_t(it->second) - 1].archetype), Refer(package, it->second));
        std::vector<ScriptObject*> made;
        const auto own_for = [&](ScriptObject* of_template) -> ScriptObject* {
            const auto [it, added] = own.try_emplace(of_template);
            if (!added)
                return it->second;
            it->second = OwnOfOuter(object, *of_template);
            if (object.object_template && of_template->path.starts_with(object.object_template->path + u".") && of_template->stored && of_template->stored.package < m_program.PackageCount())
            {
                Load(*of_template);
                if (of_template->type)
                    made.push_back(it->second = Make(m_objects, of_template->type->id, &object, {}, 0, of_template));
            }
            return it->second;
        };
        const auto replace = [&](const auto& self, const ObjectVariable& v, std::byte* at) -> void {
            if (v.type == VariableType::Component)
            {
                if (ScriptObject*& c = As<ScriptObject*>(at))
                    c = own_for(c);
            }
            else if (v.type == VariableType::Structure)
                EachValue(*v.structure, [&](const ObjectVariable& member, size_t offset) { self(self, member, at + offset); });
            else if (v.type == VariableType::Array && (v.element->type == VariableType::Component || v.element->type == VariableType::Structure))
                for (int32_t i = 0; i < As<ScriptArray>(at).count; i++)
                    self(self, *v.element, As<ScriptArray>(at).data + size_t(i) * v.element->element_size);
        };
        EachValue(*object.type, [&](const ObjectVariable& v, size_t offset) { replace(replace, v, object.data + offset); });
        for (size_t i = 0; i < made.size(); i++) // which can know of each other, and of the stored ones
            EachValue(*made[i]->type, [&](const ObjectVariable& v, size_t offset) { replace(replace, v, made[i]->data + offset); });
    }

    // A component can know of another one of the same actor, such as the light around it: it then has the one that the actor has in the place of the
    // template's. This gives `of_template` itself if there is none.
    ScriptObject* ObjectWorld::OwnOfOuter(const ScriptObject& object, ScriptObject& of_template)
    {
        const uint32_t package = object.stored.package;
        const Package& p = m_program.PackageAt(package);
        for (ObjectReference outer = p.Exports()[size_t(object.stored.object) - 1].outer; outer > 0; outer = p.Exports()[size_t(outer) - 1].outer)
        {
            ScriptObject& around = *Refer(package, outer);
            if (std::find(m_loading.begin(), m_loading.end(), &around) != m_loading.end())
                return &of_template;
            Load(around);
            if (!around.type || !around.object_template || !of_template.path.starts_with(around.object_template->path + u"."))
                continue;
            ScriptObject* found = nullptr;
            const auto look = [&](const auto& self, const ObjectVariable& v, std::byte* at) -> void {
                if (v.type == VariableType::Component)
                {
                    ScriptObject* const c = As<ScriptObject*>(at);
                    if (!found && c && c != &of_template)
                        if (const ScriptObject* const like = c->stored ? c->stored.package == package ? Refer(package, p.Exports()[size_t(c->stored.object) - 1].archetype) : nullptr : c->object_template; like == &of_template)
                            found = c;
                }
                else if (v.type == VariableType::Structure)
                    EachValue(*v.structure, [&](const ObjectVariable& member, size_t offset) { self(self, member, at + offset); });
                else if (v.type == VariableType::Array && (v.element->type == VariableType::Component || v.element->type == VariableType::Structure))
                    for (int32_t i = 0; i < As<ScriptArray>(at).count; i++)
                        self(self, *v.element, As<ScriptArray>(at).data + size_t(i) * v.element->element_size);
            };
            EachValue(*around.type, [&](const ObjectVariable& v, size_t offset) { look(look, v, around.data + offset); });
            if (found)
                return found;
        }
        return &of_template;
    }

    std::u16string ObjectWorld::SettingsFileOf(DefinitionId cls)
    {
        return SettingsFiles::FileFor(m_names.Text(Name(cls.package, std::get<ClassDefinition>(m_program.Get(cls).what).config_name)));
    }

    bool ObjectWorld::IsClassDefault(const ScriptObject& object) const
    {
        return object.stored && (m_program.PackageAt(object.stored.package).Exports()[size_t(object.stored.object) - 1].object_flags & 0x200) != 0;
    }

    void ObjectWorld::ReadSettings(ScriptObject& object, const std::u16string* file)
    {
        constexpr uint32_t kHasSettings = 0x4, kSectionPerObject = 0x400;               // of a class
        constexpr uint64_t kSetting = 0x4000, kSettingOfOwner = 0x40000, kNever = uint64_t(0x18) << 32; // of a variable
        const auto& definition = std::get<ClassDefinition>(m_program.Get(object.type->id).what);
        if (!m_settings || !(definition.flags & kHasSettings))
            return;
        // Such objects have a section of their own; only the engine's own code makes them.
        if ((definition.flags & kSectionPerObject) && !object.is_template)
            throw FormatError("an object with its own settings");

        const auto section_of = [&](DefinitionId cls) { return m_settings->Find(file ? *file : SettingsFileOf(cls), m_program.Path(cls)); };
        const SettingsSection* own = section_of(object.type->id);
        ValueReader reader(m_program, *this, &object);
        for (const ObjectType* t = object.type; t; t = t->parent)
            for (const ObjectVariable& v : t->variables)
            {
                if (!(v.flags & kSetting) || (v.flags & kNever))
                    continue;
                const SettingsSection* section = v.flags & kSettingOfOwner ? section_of(t->id) : own;
                if (!section)
                    continue;
                const std::u16string name = m_names.Text(v.name);
                const auto read = [&](const ObjectVariable& variable, const std::u16string& text, std::byte* to) {
                    m_settings_not_read += reader.Read(variable, text.c_str(), to) == nullptr;
                };
                if (v.type != VariableType::Array)
                {
                    for (uint32_t i = 0; i < v.count; i++)
                        if (const std::u16string* text = section->Find(v.count == 1 ? name : ValueReader::IndexedName(name, i)))
                            read(v, *text, object.data + v.offset + size_t(i) * v.element_size);
                    continue;
                }
                ScriptArray& list = As<ScriptArray>(object.data + v.offset);
                const auto element = [&](int32_t i) { return list.data + size_t(i) * v.element->element_size; };
                const auto add = [&](int32_t count) {
                    while (list.count < count)
                    {
                        InsertInArray(*v.element, list, list.count, 1);
                        if (v.element->type == VariableType::Structure)
                            if (const std::byte* defaults = Defaults(*v.element->structure))
                                CopyValues(*v.element->structure, element(list.count - 1), defaults);
                    }
                };
                if (const auto values = section->List(name); !values.empty()) // the whole list, one entry for each element
                {
                    ResizeArray(*v.element, list, 0);
                    add(int32_t(values.size()));
                    for (size_t i = 0; i < values.size(); i++)
                        read(*v.element, *values[i], element(int32_t(i)));
                }
                else // single elements: "Name[2]"
                    for (int32_t i = 0;; i++)
                    {
                        const std::u16string* text = section->Find(ValueReader::IndexedName(name, size_t(i)));
                        if (text)
                        {
                            add(i + 1);
                            read(*v.element, *text, element(i));
                        }
                        else if (i >= list.count)
                            break;
                    }
            }
    }

    // Whether an object is a class's default object or inside one.
    bool ObjectWorld::IsInDefaults(uint32_t package, ObjectReference object) const
    {
        const auto& exports = m_program.PackageAt(package).Exports();
        for (size_t steps = 0; object > 0 && steps <= exports.size(); steps++)
        {
            const PackageExport& e = exports[size_t(object) - 1];
            if (e.object_flags & 0x200)
                return true;
            object = e.outer;
        }
        return false;
    }

    // Named values up to the name None. A value that no variable fits any more is passed over, as the original does.
    void ObjectWorld::ReadValues(ByteReader& in, uint32_t package, const ObjectType& type, std::byte* to, int depth)
    {
        if (depth > kMaximumDepth)
            throw DepthError();
        const auto name = [&] {
            const uint32_t index = in.U32();
            return Name(package, { index, in.U32() });
        };
        for (;;)
        {
            const ScriptName n = name();
            if (n == ScriptName{})
                return;
            const std::u16string type_name = m_names.Text(name());
            const uint32_t size = in.U32(), index = in.U32();
            ScriptName detail;
            const auto stored = VariableTypeFromName(type_name);
            if (!stored)
                throw FormatError("a value of an unknown type");
            if (*stored == VariableType::Structure || *stored == VariableType::Byte)
                detail = name();
            bool flag = false;
            if (*stored == VariableType::Bool)
                flag = in.Take(1)[0] != 0;
            ByteReader value(in.Take(size));
            const auto found = type.by_name.find(n);
            if (found == type.by_name.end())
                continue;
            const ObjectVariable& v = *found->second;
            if (StoredType(v.type) != StoredType(*stored) || index >= v.count)
                continue;
            std::byte* place = to + v.offset + size_t(index) * v.element_size;
            if (v.type == VariableType::Bool)
                As<bool>(place) = flag;
            else if (v.type == VariableType::Byte && detail == ScriptName{})
                As<uint8_t>(place) = value.Take(1)[0];
            else
                ReadValue(value, package, v, place, depth + 1);
        }
    }

    // All members in the order of the original's list, which has a structure's own members before its parent's.
    void ObjectWorld::ReadBare(ByteReader& in, uint32_t package, const ObjectType& type, std::byte* to, int depth)
    {
        if (depth > kMaximumDepth)
            throw DepthError();
        for (const ObjectType* t = &type; t; t = t->parent)
            for (const ObjectVariable& v : t->variables)
                if (!(v.flags & kNativeOnly))
                    for (uint32_t i = 0; i < v.count; i++)
                        ReadValue(in, package, v, to + v.offset + size_t(i) * v.element_size, depth + 1);
    }

    void ObjectWorld::ReadValue(ByteReader& in, uint32_t package, const ObjectVariable& v, std::byte* to, int depth)
    {
        if (depth > kMaximumDepth)
            throw DepthError();
        switch (v.type)
        {
        case VariableType::Byte:
            if (v.names) // 8237B3E0: by name, and the last one (…_MAX) if the enum has no such name
            {
                const uint32_t index = in.U32();
                const ScriptName n = Name(package, { index, in.U32() });
                const auto& names = v.names->names;
                size_t i = 0;
                while (i < names.size() && !(Name(v.names_package, names[i]) == n))
                    i++;
                As<uint8_t>(to) = uint8_t(i < names.size() ? i : names.size() - 1);
            }
            else
                As<uint8_t>(to) = in.Take(1)[0];
            break;
        case VariableType::Int: As<int32_t>(to) = in.I32(); break;
        case VariableType::Float: As<float>(to) = std::bit_cast<float>(in.U32()); break;
        case VariableType::Bool: As<bool>(to) = in.Take(1)[0] != 0; break; // 8237CC58: one byte
        case VariableType::Name:
        {
            const uint32_t index = in.U32();
            As<ScriptName>(to) = Name(package, { index, in.U32() });
            break;
        }
        case VariableType::String: As<std::u16string>(to) = in.Text(); break;
        case VariableType::Delegate: // 82384B88: the object, then the function's name
        {
            ScriptDelegate& d = As<ScriptDelegate>(to);
            d.object = Refer(package, in.I32());
            const uint32_t index = in.U32();
            d.function = Name(package, { index, in.U32() });
            break;
        }
        case VariableType::Array:
        {
            ScriptArray& a = As<ScriptArray>(to);
            const uint32_t count = in.Count(1);
            ResizeArray(*v.element, a, 0);
            ResizeArray(*v.element, a, int32_t(count));
            for (uint32_t i = 0; i < count; i++)
                ReadValue(in, package, *v.element, a.data + size_t(i) * v.element->element_size, depth + 1);
            break;
        }
        case VariableType::Structure:
            if (v.structure->StoredBare())
                ReadBare(in, package, *v.structure, to, depth + 1);
            else
                ReadValues(in, package, *v.structure, to, depth + 1);
            break;
        case VariableType::Map: break; // 82A0BD40: nothing is stored
        default: As<ScriptObject*>(to) = Refer(package, in.I32()); break;
        }
    }
}
