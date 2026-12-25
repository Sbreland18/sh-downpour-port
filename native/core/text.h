#pragma once
// The C runtime's functions for the engine's 16-bit text.

#include <cstddef>

namespace Native
{
    size_t TextLength(const char16_t* text);
    // The first place `wanted` appears in `text`, or null. An empty `wanted` is found at the start.
    const char16_t* FindText(const char16_t* text, const char16_t* wanted);
}
