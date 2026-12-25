#include "value_text.h"

#include "byte_reader.h"
#include "text.h"

#include <algorithm>
#include <cstdlib>
#include <new>

namespace Native
{
    namespace
    {
        constexpr uint64_t kConfig = 0x4000;   // a variable that settings files may set
        constexpr uint32_t kStrictConfig = 0x40; // a structure of which they may set only such members

        template <typename T> T& As(std::byte* value) { return *std::launder(reinterpret_cast<T*>(value)); }

        bool IsDigit(char16_t c) { return c >= u'0' && c <= u'9'; }
        bool IsBlank(char16_t c) { return c == u' ' || c == u'\t'; }
        const char16_t* SkipBlanks(const char16_t* text)
        {
            while (IsBlank(*text))
                text++;
            return text;
        }
        // 82368F80
        bool IsLetterOrDigit(char16_t c)
        {
            return (c >= u'A' && c <= u'Z') || (c >= 0xC0 && c <= 0xFF) || (c >= u'a' && c <= u'z') || c == 0x9F || c == 0x8C || c == 0x9C || IsDigit(c);
        }
        uint32_t HexDigit(char16_t c) // 0 for anything else, as the original
        {
            return IsDigit(c) ? c - u'0' : c >= u'a' && c <= u'f' ? c - u'a' + 10u : c >= u'A' && c <= u'F' ? c - u'A' + 10u : 0;
        }

        // 82FE6A28: the C library's wcstoul with base 0.
        uint32_t ReadUnsigned(const char16_t* text, uint32_t base)
        {
            const bool negative = *text == u'-';
            if (negative || *text == u'+')
                text++;
            if (base == 0)
            {
                base = 10;
                if (text[0] == u'0')
                {
                    base = 8;
                    if (text[1] == u'x' || text[1] == u'X')
                    {
                        base = 16;
                        text += 2;
                    }
                }
            }
            uint64_t value = 0;
            for (;; text++)
            {
                const bool digit = IsDigit(*text) || (base == 16 && ((*text >= u'a' && *text <= u'f') || (*text >= u'A' && *text <= u'F')));
                const uint32_t d = HexDigit(*text);
                if (!digit || d >= base)
                    break;
                value = std::min<uint64_t>(value * base + d, uint64_t(1) << 32);
            }
            if (value > 0xFFFFFFFF)
                return 0xFFFFFFFF;
            return negative ? 0u - uint32_t(value) : uint32_t(value);
        }

        bool Is(const std::u16string& word, const char16_t* other) { return Folded(word) == other; }
    }

    const char16_t* ReadWord(const char16_t* text, std::u16string& word, bool dots)
    {
        if (*text == u'"')
        {
            for (text++; *text != 0 && *text != u'"' && *text != u'\n' && *text != u'\r';)
            {
                if (*text != u'\\')
                {
                    word += *text++;
                    continue;
                }
                const char16_t c = *++text;
                if (c == u'\\' || c == u'"')
                    word += c, text++;
                else if (c == u'n')
                    word += u'\n', text++;
                else if (c == u'r')
                    word += u'\r', text++;
                else // two hexadecimal digits
                {
                    if (c == 0 || text[1] == 0) // the original reads on after the end
                        return nullptr;
                    word += char16_t(HexDigit(c) * 16 + HexDigit(text[1]));
                    text += 2;
                }
            }
            return *text == u'"' ? text + 1 : nullptr;
        }
        if (!IsLetterOrDigit(*text)) // the character is taken, but the text does not move on: 8237A798
        {
            if (*text != 0)
                word += *text;
            return text;
        }
        for (; IsLetterOrDigit(*text) || *text == u'_' || *text == u'-' || (dots && (*text == u'.' || *text == u':')); text++)
            word += *text;
        return text;
    }

    std::u16string ValueReader::IndexedName(const std::u16string& name, size_t index)
    {
        std::u16string text = name + u'[';
        for (const char c : std::to_string(index))
            text += char16_t(c);
        return text + u']';
    }

    // New elements are zero, or for structures what the structure says its members start with.
    void ValueReader::AddElements(const ObjectVariable& element, ScriptArray& to, int32_t count)
    {
        for (; count > 0; count--)
        {
            InsertInArray(element, to, to.count, 1);
            if (element.type == VariableType::Structure)
                if (const std::byte* defaults = m_world.Defaults(*element.structure))
                    CopyValues(*element.structure, to.data + size_t(to.count - 1) * element.element_size, defaults);
        }
    }

    const char16_t* ValueReader::Read(const ObjectVariable& v, const char16_t* text, std::byte* to, Place place)
    {
        switch (v.type)
        {
        case VariableType::Int: // 8237BB30
        {
            const char16_t* end = text;
            if (text[0] == u'0' && (text[1] == u'x' || text[1] == u'X'))
            {
                // The original steps over four bytes, the two characters.
                for (end += 2; HexDigit(*end) != 0 || *end == u'0';)
                    end++;
            }
            else
            {
                while (*end == u'-' || *end == u'+')
                    end++;
                while (IsDigit(*end))
                    end++;
            }
            if (end == text)
                return nullptr;
            As<int32_t>(to) = int32_t(ReadUnsigned(text, 0));
            return end;
        }
        case VariableType::Float: // 8237D0C0
        {
            const auto belongs = [](char16_t c) { return c == u'+' || c == u'-' || c == u'.' || IsDigit(c); };
            if (!belongs(*text))
                return text; // no number: nothing is set, and that is no mistake
            std::string number;
            for (const char16_t* c = text; belongs(*c) || *c == u'e' || *c == u'E'; c++)
                number += char(*c);
            As<float>(to) = float(std::strtod(number.c_str(), nullptr));
            while (belongs(*text))
                text++;
            return *text == u'f' || *text == u'F' ? text + 1 : text;
        }
        case VariableType::Bool: // 8237CA08
        {
            std::u16string word;
            text = ReadWord(text, word, false);
            if (!text)
                return nullptr;
            if (Is(word, u"1") || Is(word, u"true") || Is(word, u"yes"))
                As<bool>(to) = true;
            else if (Is(word, u"0") || Is(word, u"false") || Is(word, u"no"))
                As<bool>(to) = false;
            else
                return nullptr;
            return text;
        }
        case VariableType::Byte: // 8237B7A8
        {
            if (v.names)
            {
                std::u16string word;
                if (const char16_t* end = ReadWord(text, word, false))
                    for (size_t i = 0; i < v.names->names.size(); i++)
                        if (const std::u16string name = m_world.Names().Text(m_world.Name(v.names_package, v.names->names[i])); name != u"None" && Folded(name) == Folded(word))
                        {
                            As<uint8_t>(to) = uint8_t(i);
                            return end;
                        }
            }
            if (!IsDigit(*text))
                return nullptr;
            As<uint8_t>(to) = uint8_t(ReadUnsigned(text, 10));
            while (IsDigit(*text))
                text++;
            return text;
        }
        case VariableType::Name: // 8237FD18
        {
            std::u16string word;
            text = ReadWord(text, word, false);
            if (text)
                As<ScriptName>(to) = m_world.Names().Split(word);
            return text;
        }
        case VariableType::String: // 82380168
        {
            std::u16string word;
            if (place == Place::Alone)
            {
                word = text;
                text += word.size();
            }
            else
                text = ReadWord(text, word, false);
            if (text)
                As<std::u16string>(to) = std::move(word);
            return text;
        }
        case VariableType::Structure: return ReadStructure(*v.structure, text, to);
        case VariableType::Array: return ReadList(*v.element, text, As<ScriptArray>(to));
        case VariableType::Object:
        case VariableType::Component:
        case VariableType::Class: return ReadObject(v, text, As<ScriptObject*>(to));
        default: throw FormatError("a variable of a kind that is not read from settings yet");
        }
    }

    // 82380A50
    const char16_t* ValueReader::ReadList(const ObjectVariable& element, const char16_t* text, ScriptArray& to)
    {
        if (*text != u'(')
            return nullptr;
        ResizeArray(element, to, 0);
        text = SkipBlanks(text + 1);
        for (int32_t i = 0; *text != u')';)
        {
            if (*text == u',') // an element left out
            {
                text++;
                if (i >= to.count)
                    AddElements(element, to, 1);
                i++;
                continue;
            }
            if (i >= to.count)
                AddElements(element, to, 1);
            text = Read(element, text, to.data + size_t(i) * element.element_size, Place::Inside);
            i++;
            if (!text)
                return nullptr;
            text = SkipBlanks(text);
            if (*text == u',')
                text = SkipBlanks(text + 1);
            else if (*text != u')')
                return nullptr;
        }
        return text + 1;
    }

    // 82382A90
    const char16_t* ValueReader::ReadStructure(const ObjectType& type, const char16_t* text, std::byte* to)
    {
        if (*text++ != u'(')
            return nullptr;
        while (*text != u')')
        {
            text = SkipBlanks(text);
            std::u16string name;
            while (*text != 0 && *text != u'=' && *text != u'[' && *text != u'(' && !IsBlank(*text))
                name += *text++;
            text = SkipBlanks(text);
            int64_t index = -1;
            if (*text == u'[') // 823824F8
            {
                text++;
                if (!IsDigit(*text))
                    throw FormatError("a place in a list that is not a number, in the settings");
                index = ReadUnsigned(text, 10);
                while (IsDigit(*text))
                    text++;
                if (*text++ != u']')
                    return nullptr;
                text = SkipBlanks(text);
            }
            if (*text++ != u'=')
                return nullptr;

            const auto it = type.by_name.find(m_world.Names().Split(name));
            const ObjectVariable* v = it == type.by_name.end() || ((type.flags & kStrictConfig) && !(it->second->flags & kConfig)) ? nullptr : it->second;
            if (!v)
            {
                // The structure has no such member: on to the comma or bracket after the value.
                for (int depth = 0; *text != 0 && *text != u'\r' && *text != u'\n' && (depth > 0 || (*text != u')' && *text != u',')); text++)
                {
                    if (*text == u'"')
                    {
                        do
                            text++;
                        while (*text != 0 && *text != u'"' && *text != u'\n' && *text != u'\r');
                        if (*text != u'"')
                            return nullptr;
                    }
                    else if (*text == u'(')
                        depth++;
                    else if (*text == u')')
                        depth--;
                }
            }
            else
            {
                if (index >= int64_t(v->count) && v->type != VariableType::Array)
                    return nullptr;
                text = SkipBlanks(text);
                if (*text != 0 && *text != u',' && *text != u')')
                {
                    std::byte* at = to + v->offset;
                    if (v->type == VariableType::Array && index >= 0)
                    {
                        ScriptArray& list = As<ScriptArray>(at);
                        if (index > 0xFFFF)
                            throw FormatError("a place far outside a list, in the settings");
                        AddElements(*v->element, list, int32_t(index) + 1 - list.count);
                        text = Read(*v->element, text, list.data + size_t(index) * v->element->element_size, Place::Inside);
                    }
                    else
                        text = Read(*v, text, at + size_t(std::max<int64_t>(index, 0)) * v->element_size, Place::Inside);
                    if (!text)
                        return nullptr;
                }
            }
            text = SkipBlanks(text);
            if (*text == u',')
                text++;
            else if (*text != u')')
                return nullptr;
            text = SkipBlanks(text);
        }
        return text + 1;
    }

    // 8237E178, 8237EAE8
    const char16_t* ValueReader::ReadObject(const ObjectVariable& v, const char16_t* text, ScriptObject*& to)
    {
        std::u16string word;
        text = ReadWord(text, word, true);
        if (!text)
            return nullptr;
        if (Is(word, u"none"))
        {
            to = nullptr;
            return text;
        }
        const auto& definition = std::get<VariableDefinition>(m_program.Get(v.id).what);
        const bool wants_class = v.type == VariableType::Class; // the class Class itself is in no package
        const DefinitionId wanted = m_program.Resolve(v.id.package, definition.detail);
        text = SkipBlanks(text);
        if (*text == u'\'') // Texture2D'Package.Name'
        {
            std::u16string path;
            text = ReadWord(text + 1, path, true);
            if (!text || *text++ != u'\'')
                return nullptr;
            DefinitionId named;
            for (const DefinitionId id : m_program.Named(word))
                if (m_program.IsClass(id))
                    named = id;
            if (wants_class ? !Is(word, u"class") : !named || !m_program.IsA(named, wanted))
                return nullptr;
            word = std::move(path);
        }

        const auto fits = [&](const ScriptObject& o) {
            if (wants_class)
                return m_program.IsClass(o.stored);
            const DefinitionId cls = o.type ? o.type->id : m_program.ClassOf(o.stored);
            return cls && wanted && m_program.IsA(cls, wanted);
        };
        ScriptObject* found = nullptr;
        for (std::u16string outer = m_owner->path; !found;)
        {
            found = m_world.Find(outer + u"." + word);
            if (found && !fits(*found))
                found = nullptr;
            const size_t dot = outer.find_last_of(u'.');
            if (found || dot == std::u16string::npos)
                break;
            outer.resize(dot);
        }
        if (!found)
            found = m_world.Find(word);
        if (!found && word.find(u'.') == std::u16string::npos)
            for (const DefinitionId id : m_program.Named(word)) // the original looks through all packages in memory
                if (ScriptObject* o = m_world.Find(m_program.Path(id)); o && !found && fits(*o))
                    found = o;
        if (!found || !fits(*found))
        {
            objects_not_found++;
            to = nullptr;
            return nullptr;
        }
        if (wants_class)
            if (const DefinitionId of = m_program.Resolve(v.id.package, definition.second_detail); of && !m_program.IsA(found->stored, of))
                found = nullptr; // 8237EBD0: li r3,0 / stw r3,0(r29); returned as a mistake
        to = found;
        return found ? text : nullptr;
    }
}
