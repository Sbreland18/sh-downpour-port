#include "text.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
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

    std::string DecimalText(double value, int digits)
    {
        char text[400];
        if (!std::isfinite(value))
        {
            std::snprintf(text, sizeof(text), "%.*f", digits, value);
            return text;
        }
        constexpr int kKnown = 17;
        std::snprintf(text, sizeof(text), "%.*e", kKnown - 1, std::fabs(value)); // d.dddde+xx
        std::string known(1, text[0]);
        known.append(text + 2, kKnown - 1);
        const int whole = std::atoi(text + kKnown + 2) + 1; // how many digits are in front of the point
        const int keep = whole + digits;
        std::string all = whole > 0 ? std::string() : std::string(size_t(1 - whole), '0'); // one in front of the point at least
        all += known + std::string(size_t(std::max(keep - kKnown, 0)), '0');
        const size_t length = size_t(std::max(whole, 1) + digits);
        const bool up = length < all.size() && all[length] >= '5';
        all.resize(length, '0');
        for (size_t i = length; up && i-- > 0;)
        {
            if (all[i] != '9')
            {
                all[i]++;
                break;
            }
            all[i] = '0';
            if (i == 0)
                all.insert(all.begin(), '1');
        }
        all.insert(all.end() - digits, '.');
        return (std::signbit(value) ? "-" : "") + all;
    }
}
