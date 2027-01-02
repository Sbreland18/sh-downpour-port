#pragma once
// Reads big-endian values from a file in memory. Throws FormatError instead of reading past the end.

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>

namespace Native
{
    struct FormatError : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    class ByteReader
    {
    public:
        explicit ByteReader(std::span<const uint8_t> bytes, size_t at = 0) : m_bytes(bytes), m_at(at) {}

        size_t At() const { return m_at; }
        size_t Left() const { return m_at < m_bytes.size() ? m_bytes.size() - m_at : 0; }
        void MoveTo(size_t at) { m_at = at; }
        void Skip(size_t count) { Take(count); }

        std::span<const uint8_t> Take(size_t count)
        {
            if (count > Left())
                throw FormatError("the data ends early at " + std::to_string(m_at));
            m_at += count;
            return m_bytes.subspan(m_at - count, count);
        }
        uint16_t U16()
        {
            const auto b = Take(2);
            return uint16_t(b[0] << 8 | b[1]);
        }
        uint32_t U32()
        {
            const auto b = Take(4);
            return uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3];
        }
        int32_t I32() { return int32_t(U32()); }
        uint64_t U64()
        {
            const uint64_t high = U32();
            return high << 32 | U32();
        }
        // The count of a table whose entries take at least `entry_size` bytes, so a bad count cannot ask for much memory.
        uint32_t Count(size_t entry_size)
        {
            const uint32_t count = U32();
            if (count > Left() / entry_size)
                throw FormatError("a count is too large at " + std::to_string(m_at - 4));
            return count;
        }
        // i32 length with the closing zero; negative for 16-bit characters.
        std::u16string Text()
        {
            const int64_t length = I32();
            std::u16string text;
            if (length >= 0)
            {
                for (const uint8_t c : Take(size_t(length)))
                    text.push_back(c);
            }
            else
            {
                const auto b = Take(size_t(-length) * 2);
                for (size_t i = 0; i < b.size(); i += 2)
                    text.push_back(char16_t(b[i] | b[i + 1] << 8)); // the lower byte first, unlike all else: 82357FC8 turns them
            }
            while (!text.empty() && text.back() == 0)
                text.pop_back();
            return text;
        }

    private:
        std::span<const uint8_t> m_bytes;
        size_t m_at;
    };
}
