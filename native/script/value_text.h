#pragma once
// Values of variables as text, the way the settings files have them: 1.5, True, "a text", (X=1,Y=2), (A,B,C).

#include "objects.h"

namespace Native
{
    class ValueReader
    {
    public:
        ValueReader(ScriptProgram& program, ObjectWorld& world, const ScriptObject* owner) : m_program(program), m_world(world), m_owner(owner) {}

        // How the value sits: by itself, or in a structure or a list, where a text ends at a comma or bracket unless it is quoted.
        enum class Place : uint8_t { Alone, Inside };
        // Reads one value at `text` and returns the text after it; null if it is no such value, when part of a structure or list may have
        // been set already, as in the original.
        const char16_t* Read(const ObjectVariable& variable, const char16_t* text, std::byte* to, Place place = Place::Alone);
        // The original's name for a variable or an element of it: "Name", "Name[2]".
        static std::u16string IndexedName(const std::u16string& name, size_t index);

        // Objects by the names in settings that could not be told apart or found.
        size_t objects_not_found = 0;

    private:
        const char16_t* ReadStructure(const ObjectType& type, const char16_t* text, std::byte* to);
        const char16_t* ReadList(const ObjectVariable& element, const char16_t* text, ScriptArray& to);
        const char16_t* ReadObject(const ObjectVariable& variable, const char16_t* text, ScriptObject*& to);
        void AddElements(const ObjectVariable& element, ScriptArray& to, int32_t count);

        ScriptProgram& m_program;
        ObjectWorld& m_world;
        const ScriptObject* m_owner;
    };

    // 8237A550: a quoted text with its escapes, or letters, digits, _ and -, with `dots` also . and :. Null if a quote is not closed.
    const char16_t* ReadWord(const char16_t* text, std::u16string& word, bool dots);
}
