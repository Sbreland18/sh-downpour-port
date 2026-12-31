#pragma once
// The values of an object as lines of text, for comparing them with those in the original's memory (tools/live_objects.py writes the same)

#include "objects.h"

#include <cstdio>
#include <functional>
#include <string>

namespace Native
{
    inline std::string PlainText(std::u16string_view text)
    {
        std::string plain;
        for (const char16_t c : text)
            plain += c >= 32 && c < 127 ? char(c) : '?';
        return plain;
    }

    // One line for each value that is not zero, empty or none: "name value", with members as a.b and elements as a[1].
    inline void TellValue(const NameTable& names, const std::string& at, const ObjectVariable& v, const std::byte* p, const std::function<void(const std::string&)>& say);

    inline void TellValues(const NameTable& names, const std::string& at, const ObjectType& type, const std::byte* p, const std::function<void(const std::string&)>& say)
    {
        for (const ObjectType* t = &type; t; t = t->parent)
            for (const auto& v : t->variables)
                for (uint32_t i = 0; i < v.count; i++)
                    TellValue(names, at + PlainText(names.Text(v.name)) + (v.count > 1 ? "[" + std::to_string(i) + "]" : ""), v, p + v.offset + size_t(i) * v.element_size, say);
    }

    inline void TellValue(const NameTable& names, const std::string& at, const ObjectVariable& v, const std::byte* p, const std::function<void(const std::string&)>& say)
    {
        const auto get = [&]<typename T>(const T*) -> const T& { return *reinterpret_cast<const T*>(p); };
        std::string value;
        switch (v.type)
        {
        case VariableType::Byte: value = std::to_string(get(static_cast<uint8_t*>(nullptr))); break;
        case VariableType::Int: value = std::to_string(get(static_cast<int32_t*>(nullptr))); break;
        case VariableType::Bool: value = get(static_cast<bool*>(nullptr)) ? "1" : "0"; break;
        case VariableType::Float:
        {
            char text[16];
            std::snprintf(text, sizeof(text), "%08x", get(static_cast<uint32_t*>(nullptr)));
            value = text;
            break;
        }
        case VariableType::Name: value = PlainText(names.Text(get(static_cast<ScriptName*>(nullptr)))); break;
        case VariableType::String: value = '"' + PlainText(get(static_cast<std::u16string*>(nullptr))) + '"'; break;
        case VariableType::Delegate:
        {
            const auto& d = get(static_cast<ScriptDelegate*>(nullptr));
            value = (d.object ? PlainText(d.object->path) : "None") + ":" + PlainText(names.Text(d.function));
            break;
        }
        case VariableType::Structure: TellValues(names, at + ".", *v.structure, p, say); return;
        case VariableType::Array:
        {
            const auto& a = get(static_cast<ScriptArray*>(nullptr));
            if (a.count)
                say(at + "# " + std::to_string(a.count));
            for (int32_t i = 0; i < a.count; i++)
                TellValue(names, at + "[" + std::to_string(i) + "]", *v.element, a.data + size_t(i) * v.element->element_size, say);
            return;
        }
        case VariableType::Map: return;
        default:
        {
            const ScriptObject* o = get(static_cast<ScriptObject**>(nullptr));
            value = o ? PlainText(o->path) : "None";
        }
        }
        if (value != "0" && value != "00000000" && value != "None" && value != "\"\"" && value != "None:None")
            say(at + " " + value);
    }
}
