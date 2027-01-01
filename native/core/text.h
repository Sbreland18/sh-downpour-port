#pragma once
// The C runtime's functions for the engine's 16-bit text.

#include <algorithm>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <type_traits>

namespace Native
{
    size_t TextLength(const char16_t* text);
    // The first place `wanted` appears in `text`, or null. An empty `wanted` is found at the start.
    const char16_t* FindText(const char16_t* text, const char16_t* wanted);
    // With A to Z as small letters; the engine compares names and most texts that way.
    std::u16string Folded(std::u16string text);
    // To look texts up that way in an unordered map, also by a part of another text, without a copy of it.
    constexpr size_t HashFolded(std::u16string_view text) // by four letters at once
    {
        static_assert(std::endian::native == std::endian::little); // so that the compiler finds the same as the running program
        constexpr uint64_t kSmall = 0x0020002000200020ull; // makes small letters of capital ones, and of some other characters something that is the same for both
        uint64_t hash = text.size();
        for (; !text.empty(); text.remove_prefix(std::min<size_t>(text.size(), 4)))
        {
            uint64_t four = 0;
            if (std::is_constant_evaluated())
                for (size_t i = 0; i < std::min<size_t>(text.size(), 4); i++)
                    four |= uint64_t(text[i]) << i * 16;
            else if (text.size() >= 4)
                std::memcpy(&four, text.data(), sizeof(four));
            else
                std::memcpy(&four, text.data(), text.size() * sizeof(char16_t));
            hash = (hash ^ (four | kSmall)) * 0x9E3779B97F4A7C15ull;
            hash ^= hash >> 32;
        }
        return size_t(hash);
    }
    // A text that is looked up in this way. For one that stands in the code, the compiler works the number out
    struct KnownWord
    {
        std::u16string_view text;
        size_t hash;
        template <size_t N> consteval KnownWord(const char16_t (&literal)[N]) : text(literal, N - 1), hash(HashFolded(text)) {}
        template <typename P> requires std::same_as<P, const char16_t*> KnownWord(const P& pointer) : text(pointer), hash(HashFolded(text)) {}
        template <typename T> requires(std::same_as<T, std::u16string> || std::same_as<T, std::u16string_view>) KnownWord(const T& other) : text(other), hash(HashFolded(text)) {}
    };
    struct FoldedHash
    {
        using is_transparent = void;
        size_t operator()(const KnownWord& word) const { return word.hash; }
    };
    struct FoldedEqual
    {
        using is_transparent = void;
        bool operator()(const auto& a, const auto& b) const { return Same(TextOf(a), TextOf(b)); }

    private:
        static std::u16string_view TextOf(const KnownWord& word) { return word.text; }
        template <typename T> requires(!std::same_as<T, KnownWord>) static std::u16string_view TextOf(const T& text) { return text; }
        static bool Same(std::u16string_view a, std::u16string_view b);
    };
    // A number with so many digits behind the point, as the original's printf writes it: it knows 17 digits, and the half is rounded up.
    std::string DecimalText(double value, int digits);
}
