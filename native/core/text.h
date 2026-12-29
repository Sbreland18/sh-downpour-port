#pragma once
// The C runtime's functions for the engine's 16-bit text.

#include <cstddef>
#include <string>

namespace Native
{
    size_t TextLength(const char16_t* text);
    // The first place `wanted` appears in `text`, or null. An empty `wanted` is found at the start.
    const char16_t* FindText(const char16_t* text, const char16_t* wanted);
    // With A to Z as small letters; the engine compares names and most texts that way.
    std::u16string Folded(std::u16string text);
    // A number with so many digits behind the point, as the original's printf writes it: it knows 17 digits, and the half is rounded up.
    std::string DecimalText(double value, int digits);
}
