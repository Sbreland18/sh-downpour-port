#include "text.h"

#include <string_view>

namespace Native
{
    size_t TextLength(const char16_t* text)
    {
        return std::u16string_view(text).size();
    }

    const char16_t* FindText(const char16_t* text, const char16_t* wanted)
    {
        const size_t at = std::u16string_view(text).find(wanted);
        return at == std::u16string_view::npos ? nullptr : text + at;
    }

    std::u16string Folded(std::u16string text)
    {
        for (char16_t& c : text)
            if (c >= u'A' && c <= u'Z')
                c = char16_t(c + 32);
        return text;
    }
}
