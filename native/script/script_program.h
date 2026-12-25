#pragma once
// All the script packages together: finds definitions by name across packages, and works out where each variable sits in
// the objects, structures and parameter blocks (the original's UStruct::Link, sub_8231AE78, and each property's own Link).

#include "definitions.h"
#include "package.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace Native
{
    // A definition in one of the program's packages.
    struct DefinitionId
    {
        uint32_t package = 0;
        ObjectReference object = 0; // 0: none

        explicit operator bool() const { return object != 0; }
        auto operator<=>(const DefinitionId&) const = default;
    };

    struct VariablePlace
    {
        DefinitionId variable;
        uint32_t offset = 0;
        uint32_t element_size = 0;
        uint32_t count = 1;
        uint32_t bit = 0; // for Bool: neighbours share a 32-bit word, from the highest bit down
    };

    struct TypeLayout
    {
        uint32_t size = 0;      // not rounded up to the alignment
        uint32_t alignment = 1;
        std::vector<VariablePlace> variables; // its own, without those of its parent
    };

    class ScriptProgram
    {
    public:
        // Reads all definitions of the package, named as other packages call it ("Core"). False with a message in `error`.
        bool Add(std::u16string name, Package package, std::string& error);

        // "Core.Object.Vector".
        DefinitionId Find(const std::u16string& path) const;
        // What a reference in one of the packages means; none for 0 and for objects that no package declares.
        DefinitionId Resolve(uint32_t package, ObjectReference reference) const;
        const Definition& Get(DefinitionId id) const { return m_definitions.at(id); }
        std::u16string Path(DefinitionId id) const;
        std::u16string Name(DefinitionId id) const;
        std::u16string Kind(DefinitionId id) const; // "Class", "IntProperty" ...
        const std::map<DefinitionId, Definition>& All() const { return m_definitions; }

        // For a class, structure, function or state. Throws FormatError when its parents or structures go in circles or
        // are missing.
        const TypeLayout& Layout(DefinitionId type);

    private:
        const PackageExport& Export(DefinitionId id) const { return m_packages[id.package].Exports()[size_t(id.object) - 1]; }

        std::vector<std::u16string> m_names;
        std::vector<Package> m_packages;
        std::map<DefinitionId, Definition> m_definitions;
        std::map<std::u16string, DefinitionId> m_by_path;
        std::map<DefinitionId, TypeLayout> m_layouts;
        std::vector<DefinitionId> m_in_progress;
    };
}
