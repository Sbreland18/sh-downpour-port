#pragma once
// Script objects as the native game holds them: ordinary host memory, laid out for this machine (pointers of 8 bytes, a
// bool for each Bool), described by the types that script_program.h reads. Objects are filled from the packages the way the
// original fills them: a copy of the object's template, then the values that are stored because they differ.

#include "byte_reader.h"
#include "script_program.h"
#include "settings_files.h"
#include "text.h"

#include <cstddef>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Native
{
    class ScriptObject;
    struct ObjectType;

    // A name in the program's own table, where capitals do not matter; `number` tells copies apart ("Actor_2" is 3).
    struct ScriptName
    {
        uint32_t index = 0; // 0: None
        uint32_t number = 0;
        auto operator<=>(const ScriptName&) const = default;
    };

    struct HashOfName
    {
        size_t operator()(ScriptName name) const { return size_t((uint64_t(name.number) << 32 | name.index) * 0x9E3779B97F4A7C15ull >> 20); }
    };

    class NameTable
    {
    public:
        // "None" is number 0. Then the one class that the engine's own code spells in another way than its package ("BRUSH"): the first
        // spelling stays.
        NameTable()
        {
            for (const char16_t* text : { u"None", u"Brush", u"Default__Brush" })
                Index(text);
        }
        uint32_t Index(const KnownWord& word) // added if new
        {
            const auto known = m_index.find(word);
            return known != m_index.end() ? known->second : Add(word.text);
        }
        const std::u16string& Text(uint32_t index) const { return m_texts[index]; }
        std::u16string Text(ScriptName name) const;
        ScriptName Split(const std::u16string& text); // "Door_2" is Door with the number 3; added if new

    private:
        uint32_t Add(std::u16string_view text);
        std::unordered_map<std::u16string, uint32_t, FoldedHash, FoldedEqual> m_index;
        std::deque<std::u16string> m_texts;
    };

    // What the variables of each type are in memory:
    //   Byte uint8_t, Int int32_t, Bool bool, Float float, Name ScriptName, String std::u16string, Array ScriptArray,
    //   Object, Component, Class and Interface ScriptObject*, Delegate ScriptDelegate, Structure its members.
    // The scripts' maps are only used by the engine's own code; the variable is an empty place.
    struct ScriptArray
    {
        std::byte* data = nullptr;
        int32_t count = 0, capacity = 0;
    };

    struct ScriptDelegate
    {
        ScriptObject* object = nullptr;
        ScriptName function;
    };

    struct ObjectVariable
    {
        DefinitionId id;
        ScriptName name;
        VariableType type = VariableType::Int;
        uint64_t flags = 0;
        uint32_t count = 1, offset = 0, element_size = 0, alignment = 1;
        const ObjectType* structure = nullptr;          // Structure
        std::unique_ptr<const ObjectVariable> element;  // Array
        const EnumDefinition* names = nullptr;          // Byte with an enum
        uint32_t names_package = 0;                     // the package whose names the enum uses
    };

    ObjectVariable PlainVariable(VariableType type); // a variable that no package declares; not a structure or a list

    struct ObjectType
    {
        static constexpr uint32_t kImmutable = 0x20, kImmutableWhenCooked = 0x80;

        DefinitionId id;
        const ObjectType* parent = nullptr;
        uint32_t size = 0, alignment = 1;
        uint32_t flags = 0; // of a structure
        std::vector<ObjectVariable> variables; // its own; the parent's sit before them at the same offsets
        std::unordered_map<ScriptName, const ObjectVariable*, HashOfName> by_name; // the parents' too

        // Structures that are stored as their bare members, without names.
        bool StoredBare() const { return (flags & (kImmutable | kImmutableWhenCooked)) != 0; }
    };

    struct ScriptState;

    // Which state an object is in and where that state's code is (the original's FStateFrame at object + 24).
    struct StateFrame
    {
        struct Stored // as a package has it; the machine looks it up when the object is first used
        {
            ObjectReference code = 0, state = 0;
            uint32_t offset = ~0u;
        };
        static constexpr size_t kNoCode = ~size_t(0);

        struct Waiting // a state under the present one
        {
            const ScriptState* state = nullptr;
            const ScriptState* code = nullptr;
            size_t next = kNoCode;
        };

        const ScriptState* state = nullptr; // the class itself when in no state
        const ScriptState* code = nullptr;  // whose code runs: the state or one of its parents
        size_t next = kNoCode;              // statement
        uint32_t probe_mask = 0;            // which of the engine's events the object gets
        uint16_t latent_action = 0;         // the engine function that the code waits for
        bool continued = false;
        std::vector<Waiting> stack;

        bool is_stored = false;
        Stored stored;
        std::vector<Stored> stored_stack;
    };

    class ScriptObject
    {
    public:
        // Where the object is stored; `object` is 0 for one that no loaded package has, which is known by its path only.
        DefinitionId stored;
        std::u16string path;
        const ObjectType* type = nullptr;          // null for the few classes that exist only in the engine
        const ScriptObject* object_template = nullptr; // what it was copied from
        std::byte* data = nullptr;
        bool loaded = false;
        size_t engine_data = 0; // bytes after the variables, which the class's own code reads
        size_t early_data = 0;  // where a few classes' own code reads something before the variables
        bool singular = false;       // a singular function runs, and others on this object do nothing meanwhile
        bool pending_kill = false;
        bool is_template = false;    // a class's default object, or one that others are copied from
        std::unique_ptr<StateFrame> state; // none for objects that never got one, such as default objects
    };

    class ObjectWorld
    {
    public:
        static constexpr uint64_t kTemplate = 0x600; // among an object's flags: a default object, or an archetype
        explicit ObjectWorld(ScriptProgram& program) : m_program(program) {}
        ~ObjectWorld();
        ObjectWorld(const ObjectWorld&) = delete;
        ObjectWorld& operator=(const ObjectWorld&) = delete;

        NameTable& Names() { return m_names; }
        const ObjectType& Type(DefinitionId type);

        // The object at a path ("Engine.Default__Actor"), with its variables loaded. Throws FormatError.
        ScriptObject* Load(const std::u16string& path);
        void Load(ScriptObject& object);
        // A new object in memory: a copy of the template, which is the class's default object if none is given.
        ScriptObject* Create(DefinitionId cls, std::u16string path, const ScriptObject* object_template = nullptr);
        // The same, as the running game makes objects: with an owner, a name (none: one is made up from the class's), and what
        // each object knows about itself. The object can be found by its path.
        ScriptObject* New(DefinitionId cls, ScriptObject* outer, ScriptName name, uint64_t flags, const ScriptObject* object_template = nullptr);
        // The number of the last made-up name of a class, as the class keeps it: the first gets 1, which is written _0.
        ScriptName FreeName(DefinitionId cls, const ScriptObject* outer, const std::u16string& text); // that text with the next number for the class that nothing there has
        int32_t& LastNumber(DefinitionId cls) { return m_last_number.try_emplace(cls, 0).first->second; }
        // The classes for which names were made up since it was last asked.
        std::vector<DefinitionId> TakeNamed() { return std::exchange(m_named, {}); }
        // The objects of New, in order, and their end. Nothing may refer to them any more then.
        const std::deque<ScriptObject>& Made() const { return m_made; }
        void ForgetMade();
        // Objects that nobody knows any more end. What a package has is as if it had never been loaded, and a new object may get the place of a made one.
        void Unload(const std::vector<ScriptObject*>& objects);
        // Gives up the made-up names of parts that loading an object made and that are not in use after all.
        void FreeNames(const std::function<bool(const ScriptObject&)>& in_use);
        // The object at a path that is in memory or in a package; null if there is none. Its variables may not be loaded yet.
        ScriptObject* Find(const std::u16string& path);
        ScriptObject* Find(const std::u16string& path, const std::u16string& kind); // the one of this class, if others are called the same
        // Whether an object of a package counts as being in memory, for a game that has only some of its packages there.
        std::function<bool(const ScriptObject&)> is_there;
        // The title's settings files, which set variables of the classes' default objects when these are loaded.
        void UseSettings(SettingsFiles* settings) { m_settings = settings; }
        SettingsFiles* Settings() const { return m_settings; }
        std::u16string SettingsFileOf(DefinitionId cls);
        bool IsClassDefault(const ScriptObject& object) const;
        // 8236D1C8: sets the variables that a class may take from its settings file, or all of them from the given one.
        void ReadSettings(ScriptObject& object, const std::u16string* file = nullptr);
        size_t SettingsNotRead() const { return m_settings_not_read; } // values that are no value of their variable's type
        // Loads everything that loaded objects refer to and that a loaded package has.
        void LoadAll();
        const std::deque<ScriptObject>& Objects() const { return m_objects; }

        // The object that a reference in a package means; not loaded yet. Null for 0.
        ScriptObject* Refer(uint32_t package, ObjectReference reference);
        // 8234C640: whether an object of a package comes into the running game: a few are marked as not for the player's
        // computer, and what is inside such an object does not come either.
        bool Comes(DefinitionId stored) const;
        ScriptObject* Refer(DefinitionId stored, std::u16string path);
        ScriptObject* Refer(DefinitionId stored, std::u16string path, const std::u16string& kind);
        std::u16string Key(const std::u16string& path, const std::u16string& kind) const;
        void HasCome(DefinitionId stored); // a package has it that was not there when something referred to it before
        ScriptName Name(uint32_t package, PackageName name);
        // What a new value of the structure starts with; null if that is all zero.
        const std::byte* Defaults(const ObjectType& structure);

    private:
        ScriptObject* Make(std::deque<ScriptObject>& where, DefinitionId cls, ScriptObject* outer, ScriptName name, uint64_t flags, const ScriptObject* object_template);
        void UseOwnComponents(ScriptObject& object);
        ScriptObject* OwnOfOuter(const ScriptObject& object, ScriptObject& of_template);
        bool IsInDefaults(uint32_t package, ObjectReference object) const;
        static void Free(ScriptObject& object);
        uint64_t FlagsOf(const ScriptObject& object);
        const ScriptObject* TemplateFor(DefinitionId cls, const ScriptObject* given);
        void Construct(ScriptObject& object, const ObjectType& type, const ScriptObject* from);
        void SetVariable(ObjectVariable& variable, uint32_t package, const VariableDefinition& definition);

        void ReadValues(ByteReader& in, uint32_t package, const ObjectType& type, std::byte* to, int depth);
        void ReadBare(ByteReader& in, uint32_t package, const ObjectType& type, std::byte* to, int depth);
        void ReadValue(ByteReader& in, uint32_t package, const ObjectVariable& variable, std::byte* to, int depth);

        ScriptProgram& m_program;
        NameTable m_names;
        std::map<DefinitionId, std::unique_ptr<ObjectType>> m_types;
        std::deque<ScriptObject> m_objects, m_made;
        std::vector<ScriptObject*> m_free; // places in m_made
        std::unordered_map<std::u16string, ScriptObject*> m_by_path;
        std::vector<std::vector<uint32_t>> m_package_names; // each package's names in our table
        std::map<uint32_t, std::multimap<ObjectReference, ObjectReference>> m_components; // of each package: by the object that they are in
        std::vector<ScriptObject*> m_loading;
        std::map<DefinitionId, int32_t> m_last_number;
        std::vector<DefinitionId> m_named;
        std::map<const ObjectType*, std::byte*> m_defaults;
        SettingsFiles* m_settings = nullptr;
        size_t m_settings_not_read = 0;
    };

    // Values of any type. Construct makes the zero value.
    void ConstructValue(const ObjectVariable& variable, std::byte* value);
    void DestroyValue(const ObjectVariable& variable, std::byte* value);
    void CopyValue(const ObjectVariable& variable, std::byte* to, const std::byte* from);
    void ConstructValues(const ObjectType& type, std::byte* values);
    void DestroyValues(const ObjectType& type, std::byte* values);
    void CopyValues(const ObjectType& type, std::byte* to, const std::byte* from);
    // Leaves `from` a value that may only be destroyed or assigned to.
    void MoveValue(const ObjectVariable& variable, std::byte* to, std::byte* from);
    // As the scripts' == compares: text without regard to capitals, structures and lists member by member.
    bool EqualValues(const ObjectVariable& variable, const std::byte* a, const std::byte* b);
    bool EqualStructures(const ObjectType& type, const std::byte* a, const std::byte* b);
    void ResizeArray(const ObjectVariable& element, ScriptArray& array, int32_t count);
    // Grows like the original, with room to spare.
    void InsertInArray(const ObjectVariable& element, ScriptArray& array, int32_t at, int32_t count);
    void RemoveFromArray(const ObjectVariable& element, ScriptArray& array, int32_t at, int32_t count);
    // All `count` values of a variable.
    void CopyWhole(const ObjectVariable& variable, std::byte* to, const std::byte* from);
}
