#include "script_program.h"

#include "byte_reader.h"
#include "text.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace Native
{
    namespace
    {
        uint32_t RoundUp(uint32_t value, uint32_t alignment)
        {
            return (value + alignment - 1) & ~(alignment - 1);
        }

        // The engine's names do not tell capitals from small letters: "Brush" and "BRUSH" are one name.
        // The cooker also put copies of what a package needs from others into it. Their outermost object stands for the
        // package they come from and is marked with the export flag 1.
        std::u16string FullPath(const std::u16string& name, const Package& package, ObjectReference object)
        {
            const auto& exports = package.Exports();
            ObjectReference root = object;
            for (size_t steps = 0; steps < exports.size() && exports[size_t(root) - 1].outer > 0; steps++)
                root = exports[size_t(root) - 1].outer;
            const std::u16string path = package.Path(object);
            return exports[size_t(root) - 1].export_flags & 1 ? path : name + u"." + path;
        }

        // Sizes the properties' Link functions store at +68; the alignments are their function 93. A structure's come from
        // the structure itself.
        uint32_t ElementSize(VariableType type)
        {
            switch (type)
            {
            case VariableType::Byte: return 1;       // 8237B2E8: li r10,1 / stw r10,68(r3)
            case VariableType::Name:                 // 8237FA50: li r10,8
            case VariableType::Interface: return 8;  // 8237F640: li r10,8
            case VariableType::Array:                // 823803F0: li r7,12
            case VariableType::String:               // 8237FEF0: li r10,12
            case VariableType::Delegate: return 12;  // 8237BD38: li r10,12
            case VariableType::Map: return 60;       // 823814B8: li r10,60
            default: return 4;                       // 8237CEE8, 8237C7C8, 8237D2A8: li r10,4
            }
        }
    }

    bool ScriptProgram::Add(std::u16string name, Package package, std::string& error)
    {
        const uint32_t index = uint32_t(m_packages.size());
        std::map<DefinitionId, Definition> definitions;
        for (size_t i = 0; i < package.Exports().size(); i++)
        {
            if (!IsDefinition(package, package.Exports()[i]))
                continue;
            auto d = ReadDefinition(package, package.Exports()[i], error);
            if (!d)
                return false;
            definitions.emplace(DefinitionId{ index, ObjectReference(i + 1) }, std::move(*d));
        }
        for (size_t i = 0; i < package.Exports().size(); i++)
        {
            const DefinitionId id{ index, ObjectReference(i + 1) };
            const auto [known, added] = m_by_path.emplace(FullPath(name, package, id.object), id);
            if (!added && known->second.package == index)
                m_shared.insert(Folded(known->first));
            const auto kind = [&](DefinitionId one) { return Folded(one.package == index ? package.ClassName(package.Exports()[size_t(one.object) - 1]) : Kind(one)); };
            if (!added && kind(id) != kind(known->second))
                m_namesakes.emplace(std::pair(Folded(known->first), kind(id)), id);
            m_by_name.emplace(Folded(package.Text(package.Exports()[i].name)), DefinitionId{ index, ObjectReference(i + 1) });
        }
        for (const auto& [id, definition] : definitions)
            m_quick.emplace(id, &definition);
        m_definitions.merge(definitions); // they stay where they are
        m_names.push_back(std::move(name));
        m_packages.push_back(std::move(package));
        return true;
    }

    DefinitionId ScriptProgram::Find(const KnownWord& path) const
    {
        const DefinitionId id = FindObject(path);
        return m_quick.contains(id) ? id : DefinitionId{};
    }

    std::vector<DefinitionId> ScriptProgram::Variables(DefinitionId type) const
    {
        std::vector<DefinitionId> variables;
        size_t steps = 0;
        for (ObjectReference child = Get(type).first_child; child != 0;)
        {
            const DefinitionId id = Resolve(type.package, child);
            if (!id || id.package != type.package || Export(id).outer != type.object || steps++ > m_definitions.size())
                break; // 8231AF50: cmplw cr6,r9,r20 (the member's owner), else the list has left this type
            const Definition& member = Get(id);
            child = member.next;
            if (std::holds_alternative<VariableDefinition>(member.what))
                variables.push_back(id);
        }
        return variables;
    }

    bool ScriptProgram::IsA(DefinitionId type, DefinitionId parent) const
    {
        if (type == parent)
            return bool(type);
        const std::pair<DefinitionId, DefinitionId> asked{ type, parent };
        if (const auto known = m_is_a.find(asked); known != m_is_a.end())
            return known->second;
        for (size_t steps = 0; type && steps <= m_definitions.size(); steps++)
        {
            if (type == parent)
                return m_is_a.emplace(asked, true), true;
            const DefinitionId next = ParentOf(type);
            if (!next && Get(type).parent == 0) // else its package may still come
                m_is_a.emplace(asked, false);
            type = next;
        }
        return false;
    }

    DefinitionId ScriptProgram::ParentOf(DefinitionId type) const
    {
        if (const auto known = m_parents.find(type); known != m_parents.end())
            return known->second;
        const DefinitionId parent = Resolve(type.package, Get(type).parent);
        if (parent) // else its package may still come
            m_parents.emplace(type, parent);
        return parent;
    }

    bool ScriptProgram::Implements(DefinitionId type, DefinitionId interface_class) const // 82343F70
    {
        for (size_t steps = 0; type && steps <= m_definitions.size(); steps++)
        {
            for (const auto& [declared, variable] : std::get<ClassDefinition>(Get(type).what).interfaces)
                if (IsA(Resolve(type.package, declared), interface_class))
                    return true;
            type = ParentOf(type);
        }
        return false;
    }

    DefinitionId ScriptProgram::FindObject(const KnownWord& path) const
    {
        const auto it = m_by_path.find(path);
        return it == m_by_path.end() ? DefinitionId{} : it->second;
    }

    DefinitionId ScriptProgram::FindObject(const std::u16string& path, const std::u16string& kind) const
    {
        const DefinitionId first = FindObject(path);
        if (!first || Folded(Kind(first)) == Folded(kind))
            return first;
        const auto it = m_namesakes.find({ Folded(path), Folded(kind) });
        return it == m_namesakes.end() ? DefinitionId{} : it->second;
    }

    std::vector<DefinitionId> ScriptProgram::Named(const std::u16string& name) const
    {
        std::vector<DefinitionId> all;
        const auto [first, last] = m_by_name.equal_range(Folded(name));
        for (auto it = first; it != last; ++it)
            all.push_back(it->second);
        return all;
    }

    bool ScriptProgram::IsClass(DefinitionId id) const
    {
        const auto it = m_quick.find(id);
        return it != m_quick.end() && std::holds_alternative<ClassDefinition>(it->second->what);
    }

    DefinitionId ScriptProgram::ClassOf(DefinitionId object) const
    {
        if (!object)
            return {};
        const ObjectReference cls = Export(object).object_class;
        return cls == 0 ? Find(u"Core.Class") : Resolve(object.package, cls);
    }

    bool ScriptProgram::IsShared(const std::u16string& path) const { return m_shared.contains(Folded(path)); }

    DefinitionId ScriptProgram::Resolve(uint32_t package, ObjectReference reference) const
    {
        if (reference < 0)
            return Find(m_packages[package].Path(reference));
        const DefinitionId id{ package, reference };
        return m_quick.contains(id) ? id : DefinitionId{};
    }

    std::u16string ScriptProgram::Path(DefinitionId id) const { return FullPath(m_names[id.package], m_packages[id.package], id.object); }
    std::u16string ScriptProgram::Name(DefinitionId id) const { return m_packages[id.package].Text(Export(id).name); }
    std::u16string ScriptProgram::Kind(DefinitionId id) const { return m_packages[id.package].ClassName(Export(id)); }

    const TypeLayout& ScriptProgram::Layout(DefinitionId type)
    {
        if (const auto done = m_layouts.find(type); done != m_layouts.end())
            return done->second;
        if (std::find(m_in_progress.begin(), m_in_progress.end(), type) != m_in_progress.end())
            throw FormatError("a type that contains itself");
        m_in_progress.push_back(type);
        struct Leave
        {
            std::vector<DefinitionId>& stack;
            ~Leave() { stack.pop_back(); }
        } leave{ m_in_progress };

        const Definition& d = Get(type);
        const std::u16string kind = Kind(type);
        TypeLayout out;
        // 8231AF1C: a type starts where its parent ends, rounded up to the parent's alignment.
        // Not a function: the one it overrides has the same parameters, not the first of them (its function 74 returns 0).
        if (d.parent != 0 && kind != u"Function")
        {
            const DefinitionId parent = Resolve(type.package, d.parent);
            if (!parent)
                throw FormatError("a parent that no package declares");
            const TypeLayout& p = Layout(parent);
            out.alignment = p.alignment;
            out.size = RoundUp(p.size, p.alignment);
        }

        const VariablePlace* previous_bool = nullptr;
        for (const DefinitionId id : Variables(type))
        {
            const auto* v = &std::get<VariableDefinition>(Get(id).what);
            VariablePlace place;
            place.variable = id;
            place.count = uint32_t(v->count);
            place.element_size = ElementSize(v->type);
            uint32_t alignment = v->type == VariableType::Byte ? 1 : 4;
            if (v->type == VariableType::Structure)
            {
                const DefinitionId structure = Resolve(type.package, v->detail);
                if (!structure)
                    throw FormatError("a structure that no package declares");
                const TypeLayout& s = Layout(structure);
                alignment = s.alignment;
                place.element_size = RoundUp(s.size, s.alignment); // 82381640
            }
            place.offset = RoundUp(out.size, alignment);
            if (v->type == VariableType::Bool)
            {
                // 8237C7C8: the next bit of the word that the Bool before it uses, if there is one left. A function's
                // Bools have a word each (the owner's function 72 says so, which 8237C7C8 asks first).
                place.bit = 0x80000000u;
                if (previous_bool && previous_bool->bit > 1 && kind != u"Function")
                {
                    place.offset = previous_bool->offset;
                    place.bit = previous_bool->bit >> 1;
                }
            }
            out.size = place.offset + place.element_size * place.count;
            out.alignment = std::max(out.alignment, alignment);
            out.variables.push_back(place);
            previous_bool = v->type == VariableType::Bool ? &out.variables.back() : nullptr;
        }

        out.alignment = std::max(out.alignment, 4u); // 8231B234: lwz r11,88(r20) / cmpwi cr6,r11,4 / bge
        if (kind == u"ScriptStruct")
        {
            // 8231B07C and on: these are for the vector unit, whatever they hold.
            const std::u16string name = Folded(Name(type));
            constexpr std::array<std::u16string_view, 5> kVectorTypes{ u"matrix", u"plane", u"shvector", u"vector4", u"quat" };
            if (std::find(kVectorTypes.begin(), kVectorTypes.end(), name) != kVectorTypes.end())
                out.alignment = 16;
            // 8231B750: a colour is one 32-bit word, alpha highest, so on this console its bytes run the other way.
            if (name == u"color" && out.variables.size() == 4)
            {
                std::swap(out.variables[0].offset, out.variables[3].offset);
                std::swap(out.variables[1].offset, out.variables[2].offset);
            }
        }
        return m_layouts.emplace(type, std::move(out)).first->second;
    }
}
