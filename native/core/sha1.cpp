#include "sha1.h"

#include <bit>
#include <cstdint>

namespace Native
{
    std::array<std::byte, 20> Sha1(std::span<const std::byte> data)
    {
        std::array<uint32_t, 5> hash{ 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
        const uint64_t bits = uint64_t(data.size()) * 8;
        const size_t whole = (data.size() + 9 + 63) / 64 * 64; // with the mark of the end and the length
        const auto at = [&](size_t i) -> uint32_t {
            if (i < data.size())
                return uint32_t(data[i]);
            if (i == data.size())
                return 0x80;
            return i >= whole - 8 ? uint32_t(bits >> (8 * (whole - 1 - i))) & 255 : 0;
        };
        for (size_t block = 0; block < whole; block += 64)
        {
            std::array<uint32_t, 80> w{};
            for (size_t i = 0; i < 16; i++)
                w[i] = at(block + 4 * i) << 24 | at(block + 4 * i + 1) << 16 | at(block + 4 * i + 2) << 8 | at(block + 4 * i + 3);
            for (size_t i = 16; i < 80; i++)
                w[i] = std::rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
            auto [a, b, c, d, e] = hash;
            for (size_t i = 0; i < 80; i++)
            {
                const uint32_t mixed = i < 20 ? ((b & c) | (~b & d)) + 0x5A827999 : i < 40 ? (b ^ c ^ d) + 0x6ED9EBA1 : i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8F1BBCDC : (b ^ c ^ d) + 0xCA62C1D6;
                const uint32_t next = std::rotl(a, 5) + mixed + e + w[i];
                e = d, d = c, c = std::rotl(b, 30), b = a, a = next;
            }
            hash = { hash[0] + a, hash[1] + b, hash[2] + c, hash[3] + d, hash[4] + e };
        }
        std::array<std::byte, 20> all;
        for (size_t i = 0; i < 20; i++)
            all[i] = std::byte(hash[i / 4] >> (24 - 8 * (i % 4)));
        return all;
    }
}
