#pragma once
// Reads an object's part of a package's file, with the names and objects that it refers to.

#include "byte_reader.h"
#include "fields.h"

#include <algorithm>
#include <bit>
#include <span>
#include <string>
#include <vector>

namespace Native
{
    class FileReader : public ByteReader
    {
    public:
        FileReader(ScriptMachine& m, uint32_t package, std::span<const uint8_t> bytes, size_t at) : ByteReader(bytes, at), m_machine(m), m_package(package) {}

        float Real() { return std::bit_cast<float>(U32()); }
        Vector Place()
        {
            const float x = Real(), y = Real(), z = Real();
            return { x, y, z };
        }
        Quaternion Turn() // 82356748
        {
            const float x = Real(), y = Real(), z = Real(), w = Real();
            return { x, y, z, w };
        }
        ScriptObject* Object() { return m_machine.World().Refer(m_package, I32()); }
        std::u16string Word()
        {
            const uint32_t index = U32(), number = U32();
            return m_machine.Program().PackageAt(m_package).Text({ index, number });
        }
        ScriptName Name()
        {
            const uint32_t index = U32(), number = U32();
            return m_machine.World().Name(m_package, { index, number });
        }
        // 82750EE8 and others: values as they are in memory, with the size of one in front
        ByteReader Values(uint32_t size, uint32_t& count)
        {
            if (U32() != size)
                throw FormatError("values of another size than the game's own");
            count = Count(size);
            return ByteReader(Take(size_t(count) * size));
        }
        void SkipValues()
        {
            const uint32_t size = U32();
            Skip(size_t(Count(std::max(size, 1u))) * size);
        }
        std::vector<uint8_t> Bytes() // 82311C70
        {
            const auto bytes = Take(Count(1));
            return { bytes.begin(), bytes.end() };
        }
        void SkipList(size_t size) { Skip(size_t(Count(size)) * size); }
        void SkipBulk() // 82319BF8: what may be in another file, or packed: its kind, how much, how many bytes that is here, and where
        {
            const uint32_t kind = U32();
            Skip(4);
            const uint32_t size = U32();
            Skip(4);
            if ((kind & 1) == 0)
                Skip(size);
        }

    private:
        ScriptMachine& m_machine;
        uint32_t m_package;
    };
}
