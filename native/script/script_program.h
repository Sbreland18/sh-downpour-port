#pragma once
// All the script packages together: finds definitions by name across packages, and works out where each variable sits in
// the objects, structures and parameter blocks (the original's UStruct::Link, sub_8231AE78, and each property's own Link).

#include "definitions.h"
#include "package.h"
#include "text.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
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
        ScriptProgram() = default;
        ScriptProgram(ScriptProgram&&) = default;
        ScriptProgram& operator=(ScriptProgram&&) = default;
        ScriptProgram(const ScriptProgram&) = delete; // m_quick points into m_definitions
        ScriptProgram& operator=(const ScriptProgram&) = delete;

        // Reads all definitions of the package, named as other packages call it ("Core"). False with a message in `error`.
        bool Add(std::u16string name, Package package, std::string& error);

        // The definition at a path ("Core.Object.Vector"); none for objects that are not definitions.
        DefinitionId Find(const KnownWord& path) const;
        // Any object of the packages, definition or not.
        DefinitionId FindObject(const KnownWord& path) const;
        // The one of this class, as another can have the same path: a material and its picture.
        DefinitionId FindObject(const std::u16string& path, const std::u16string& kind) const;
        // All objects with this name, in any package and place.
        std::vector<DefinitionId> Named(const std::u16string& name) const;
        bool IsClass(DefinitionId id) const;
        // The class of any object of the packages; none if no package declares it.
        DefinitionId ClassOf(DefinitionId object) const;
        // The class, structure or function that a definition is in.
        DefinitionId OwnerOf(DefinitionId definition) const { return { definition.package, std::max(Export(definition).outer, 0) }; }
        // Whether two objects of one package have this path, such as a sound cue and its wave.
        bool IsShared(const std::u16string& path) const;
        uint32_t PackageCount() const { return uint32_t(m_packages.size()); }
        const Package& PackageAt(uint32_t index) const { return m_packages[index]; }
        // A type's own variables, in declared order.
        std::vector<DefinitionId> Variables(DefinitionId type) const;
        // Whether a class is another or comes from it.
        bool IsA(DefinitionId type, DefinitionId parent) const;
        // Whether a class or one of its parents declares an interface, or an interface that comes from it.
        bool Implements(DefinitionId type, DefinitionId interface_class) const;
        // What a reference in one of the packages means; none for 0 and for objects that no package declares.
        DefinitionId Resolve(uint32_t package, ObjectReference reference) const;
        const Definition& Get(DefinitionId id) const { return *m_quick.at(id); }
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
        DefinitionId ParentOf(DefinitionId type) const;

        struct HashOfId
        {
            size_t operator()(DefinitionId id) const { return size_t((uint64_t(id.package) << 32 | uint32_t(id.object)) * 0x9E3779B97F4A7C15ull >> 17); }
        };
        std::map<DefinitionId, Definition> m_definitions;
        std::unordered_map<DefinitionId, const Definition*, HashOfId> m_quick; // the same
        mutable std::unordered_map<DefinitionId, DefinitionId, HashOfId> m_parents; // as far as they were asked for
        struct HashOfIds { size_t operator()(const std::pair<DefinitionId, DefinitionId>& ids) const { return HashOfId{}(ids.first) * 31 + HashOfId{}(ids.second); } };
        mutable std::unordered_map<std::pair<DefinitionId, DefinitionId>, bool, HashOfIds> m_is_a; // as far as it was asked for
        std::unordered_map<std::u16string, DefinitionId, FoldedHash, FoldedEqual> m_by_path;
        std::map<std::pair<std::u16string, std::u16string>, DefinitionId> m_namesakes; // path and class of those that are not in m_by_path
        std::set<std::u16string> m_shared;
        std::multimap<std::u16string, DefinitionId> m_by_name;
        std::map<DefinitionId, TypeLayout> m_layouts;
        std::vector<DefinitionId> m_in_progress;
    };
}
