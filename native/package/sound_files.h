#pragma once
// The sound files (Engine.SoundNodeWave) of the game's packages.
//
// Object: u32, the stored values with their names up to "None", then kept bytes for each system (as in pictures.h), the third for the console:
//   u32 size of the format, u32 size of a table, u32 size of the sound; the format, the table, the sound
// The format is an XMA2WAVEFORMATEX of 52 bytes, and the sound is in packets of 2 KB. A packet has a header of 32 bits (6: how many frames
// begin in it, 15: where the first of them does, 3: always 1, 8: packets of other streams that follow) and then frames, which may go on in the next.
// A frame tells its length in bits in its first 15, and in its last bit whether another one begins in the same packet. It holds 512 moments.

#include "package.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace Native
{
    struct SoundData
    {
        static constexpr uint32_t kFrame = 512;      // moments that a frame holds
        static constexpr uint32_t kPacket = 2048;    // bytes
        uint32_t channels = 0, rate = 0;             // moments in a second
        uint32_t begin = 0, end = 0;                 // the moments that are to be heard
        uint32_t round_begin = 0, round_end = 0;     // and those that are heard again and again in a sound that comes round
        std::vector<uint8_t> packets;
        struct Frame
        {
            uint32_t at, size; // bits; counted without the headers of the packets
        };
        std::vector<Frame> frames;
        using FrameBits = std::array<uint8_t, kPacket>;
        void Copy(const Frame& frame, FrameBits& to) const; // what is behind it becomes 0
    };
    // Throws FormatError.
    SoundData ReadSound(const Package& package, const PackageExport& object);
    std::vector<SoundData::Frame> FramesOf(std::span<const uint8_t> packets);
}
