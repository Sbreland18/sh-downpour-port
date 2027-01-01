// See sound_files.h.

#include "sound_files.h"

#include "byte_reader.h"

#include <algorithm>
#include <string>

namespace Native
{
    namespace
    {
        constexpr uint32_t kHeader = 32, kHeld = SoundData::kPacket * 8 - kHeader; // bits of a packet

        // `count` bits, at most 24, from `at` on, counted without headers
        uint32_t Bits(std::span<const uint8_t> packets, uint64_t at, uint32_t count)
        {
            uint32_t value = 0;
            while (count > 0)
            {
                const uint64_t in_packet = at % kHeld + kHeader;
                const uint8_t byte = packets[size_t(at / kHeld * SoundData::kPacket + in_packet / 8)];
                const uint32_t left = 8 - uint32_t(in_packet % 8), now = std::min(left, count);
                value = value << now | ((uint32_t(byte) >> (left - now)) & ((1u << now) - 1));
                at += now, count -= now;
            }
            return value;
        }
    }

    std::vector<SoundData::Frame> FramesOf(std::span<const uint8_t> packets)
    {
        std::vector<SoundData::Frame> frames;
        const uint64_t count = packets.size() / SoundData::kPacket, all = count * kHeld;
        if (all > 0xffffffffu)
            throw FormatError("a sound that is too long");
        const auto first_of = [&](uint64_t packet) -> uint64_t {
            const uint8_t* const h = packets.data() + packet * SoundData::kPacket;
            return packet * kHeld + ((uint32_t(h[0] & 3) << 13) | uint32_t(h[1]) << 5 | uint32_t(h[2]) >> 3);
        };
        for (uint64_t at = count ? first_of(0) : 0; at + 15 <= all;)
        {
            const uint64_t packet = at / kHeld;
            const uint32_t size = Bits(packets, at, 15);
            const bool none = size == 0x7fff;
            if (!none && (size < 16 || size > SoundData::kPacket * 8))
                throw FormatError("a frame of a sound with a wrong length");
            if (!none && at + size > all)
                break; // the rest of it is not there
            if (!none)
                frames.push_back({ uint32_t(at), size });
            if (!none && Bits(packets, at + size - 1, 1))
                at += size;
            else
            {
                // The next one is where the next packet says
                const uint64_t next = std::max(packet + 1, none ? 0 : (at + size - 1) / kHeld);
                if (next >= count)
                    break;
                const uint64_t from = first_of(next);
                if (from <= at)
                    throw FormatError("the frames of a sound go backwards");
                at = from;
            }
        }
        return frames;
    }

    void SoundData::Copy(const Frame& frame, FrameBits& to) const
    {
        to.fill(0);
        for (uint32_t done = 0; done < frame.size;)
        {
            const uint32_t now = std::min(8u, frame.size - done);
            to[done / 8] = uint8_t(Bits(packets, uint64_t(frame.at) + done, now) << (8 - now));
            done += now;
        }
    }

    SoundData ReadSound(const Package& package, const PackageExport& object)
    {
        ByteReader in(package.Data(object));
        in.U32();
        const auto name = [&] {
            PackageName n;
            n.index = in.U32(), n.number = in.U32();
            if (n.index >= package.Names().size())
                throw FormatError("a name that is not there");
            return package.Text(n);
        };
        while (name() != u"None")
        {
            const std::u16string type = name();
            const uint32_t size = in.U32();
            in.U32(); // its place in a list
            if (type == u"ByteProperty" || type == u"StructProperty")
                name(); // of what
            in.Skip(type == u"BoolProperty" ? 1 : size);
        }
        std::span<const uint8_t> kept;
        for (int system = 0; system < 3; system++)
        {
            const uint32_t flags = in.U32();
            in.U32();
            const uint32_t size = in.U32();
            in.U32();
            if (flags & ~0x20u)
                throw FormatError("a sound that is packed, or in another file");
            kept = flags ? std::span<const uint8_t>{} : in.Take(size);
        }
        if (kept.empty())
            throw FormatError("a sound without data for the console");

        ByteReader sound(kept);
        const uint32_t format_size = sound.U32(), table = sound.U32(), size = sound.U32();
        ByteReader format(sound.Take(format_size));
        if (format_size != 52 || format.U16() != 0x166)
            throw FormatError("a sound of another format");
        SoundData data;
        data.channels = format.U16(), data.rate = format.U32();
        format.Skip(10);                       // bytes in a second, of a block; bits of a number; how much follows
        const uint16_t streams = format.U16();
        format.Skip(12);                       // speakers, moments in all, bytes of a block
        data.begin = format.U32(), data.end = data.begin + format.U32();
        data.round_begin = format.U32(), data.round_end = data.round_begin + format.U32();
        if (streams != 1 || data.channels < 1 || data.channels > 2 || data.rate < 1000 || data.rate > 200000)
            throw FormatError("a sound of a shape that the game does not have");
        sound.Skip(table);
        const std::span<const uint8_t> packets = sound.Take(size);
        data.packets.assign(packets.begin(), packets.begin() + ptrdiff_t(size / SoundData::kPacket * SoundData::kPacket));
        data.frames = FramesOf(data.packets);
        const uint32_t there = uint32_t(data.frames.size()) * SoundData::kFrame;
        data.end = std::min(data.end, there);
        if (data.round_end <= data.round_begin || data.round_end > there)
            data.round_begin = data.begin, data.round_end = data.end;
        if (data.begin >= data.end)
            throw FormatError("a sound of no length");
        return data;
    }
}
