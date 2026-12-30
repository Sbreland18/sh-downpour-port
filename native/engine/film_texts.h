#pragma once
// How the game writes something for a film of the interface: names and values in one text, which the film takes apart again.

#include "script.h"

#include <string>

namespace Native
{
    // 82ADE288, 82ADD9E0
    inline void Say(std::u16string& to, const char16_t* name, const std::u16string& value) { to += std::u16string(name) + u"=" + value + u"|"; }
    inline void Say(std::u16string& to, const char16_t* name, bool value) { Say(to, name, std::u16string(value ? u"true" : u"false")); }
    inline std::u16string Number(int32_t v) { return Flash::Machine::NumberText(v); }

    inline std::u16string InSmallLetters(std::u16string text) // 82343400
    {
        for (char16_t& c : text)
            if (c >= u'A' && c <= u'Z')
                c = char16_t(c + 32);
        return text;
    }

    inline std::u16string Replaced(std::u16string text, const std::u16string& what, const std::u16string& by) // 82357758
    {
        for (size_t at = 0; (at = text.find(what, at)) != std::u16string::npos; at += by.size())
            text.replace(at, what.size(), by);
        return text;
    }
}
