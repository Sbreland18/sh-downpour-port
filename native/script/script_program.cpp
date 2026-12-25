#include "script_program.h"

#include "byte_reader.h"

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
        std::u16string Folded(std::u16string text)
        {
            for (char16_t& c : text)
                if (c >= u'A' && c <= u'Z')
                    c = char16_t(c + 32);
            return text;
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
        for (const auto& [id, d] : definitions)
            m_by_path.emplace(Folded(name + u"." + package.Path(id.object)), id);
        m_definitions.merge(definitions);
        m_names.push_back(std::move(name));
        m_packages.push_back(std::move(package));
        return true;
    }

    DefinitionId ScriptProgram::Find(const std::u16string& path) const
    {
        const auto it = m_by_path.find(Folded(path));
        return it == m_by_path.end() ? DefinitionId{} : it->second;
    }

    DefinitionId ScriptProgram::Resolve(uint32_t package, ObjectReference reference) const
    {
        if (reference < 0)
            return Find(m_packages[package].Path(reference));
        const DefinitionId id{ package, reference };
        return m_definitions.contains(id) ? id : DefinitionId{};
    }

    std::u16string ScriptProgram::Path(DefinitionId id) const { return m_names[id.package] + u"." + m_packages[id.package].Path(id.object); }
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
        size_t steps = 0;
        for (ObjectReference child = d.first_child; child != 0;)
        {
            const DefinitionId id = Resolve(type.package, child);
            if (!id || id.package != type.package || Export(id).outer != type.object || steps++ > m_definitions.size())
                break; // 8231AF50: cmplw cr6,r9,r20 (the member's owner), else the list has left this type
            const Definition& member = Get(id);
            child = member.next;
            const auto* v = std::get_if<VariableDefinition>(&member.what);
            if (!v)
                continue;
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
