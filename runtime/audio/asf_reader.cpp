#include "asf_reader.h"

#include <algorithm>
#include <cstring>

namespace Audio
{
    namespace
    {
        // GUIDs as stored in the file (the first three fields little-endian).
        using Guid = uint8_t[16];
        constexpr Guid kHeaderObject = {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
        constexpr Guid kDataObject = {0x36, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
        constexpr Guid kFileProperties = {0xA1, 0xDC, 0xAB, 0x8C, 0x47, 0xA9, 0xCF, 0x11, 0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65};
        constexpr Guid kStreamProperties = {0x91, 0x07, 0xDC, 0xB7, 0xB7, 0xA9, 0xCF, 0x11, 0x8E, 0xE6, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65};
        constexpr Guid kAudioMedia = {0x40, 0x9E, 0x69, 0xF8, 0x4D, 0x5B, 0xCF, 0x11, 0xA8, 0xFD, 0x00, 0x80, 0x5F, 0x5C, 0x44, 0x2B};
        constexpr Guid kAudioSpread = {0x50, 0xCD, 0xC3, 0xBF, 0x8F, 0x61, 0xCF, 0x11, 0x8B, 0xB2, 0x00, 0xAA, 0x00, 0xB4, 0xE2, 0x20};

        class Cursor
        {
        public:
            Cursor(const uint8_t* data, size_t size) : m_data(data), m_size(size) {}
            bool Has(size_t n) const { return m_pos + n <= m_size; }
            size_t Pos() const { return m_pos; }
            void Seek(size_t pos) { m_pos = std::min(pos, m_size); }
            bool Skip(size_t n)
            {
                if (!Has(n))
                    return false;
                m_pos += n;
                return true;
            }
            const uint8_t* Here() const { return m_data + m_pos; }
            // A little-endian value of 0, 1, 2 or 4 bytes (the ASF "length type" fields 0-3).
            bool Sized(uint32_t type, uint32_t& v)
            {
                static constexpr uint8_t kBytes[4] = {0, 1, 2, 4};
                return Le(kBytes[type & 3], v);
            }
            bool Le(uint32_t bytes, uint32_t& v)
            {
                v = 0;
                if (!Has(bytes))
                    return false;
                for (uint32_t i = 0; i < bytes; i++)
                    v |= uint32_t(m_data[m_pos + i]) << (8 * i);
                m_pos += bytes;
                return true;
            }

        private:
            const uint8_t* m_data;
            size_t m_size;
            size_t m_pos = 0;
        };

        uint64_t Le64(const uint8_t* p)
        {
            uint64_t v = 0;
            for (int i = 7; i >= 0; i--)
                v = (v << 8) | p[i];
            return v;
        }
        uint32_t Le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
        uint16_t Le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
        bool Is(const uint8_t* p, const Guid& g) { return std::memcmp(p, g, 16) == 0; }

        struct Spread
        {
            uint32_t span = 1, packet = 0, chunk = 0;
        };

        // Audio spread error correction: a media object of span x packet bytes was written in
        // chunks taken column by column from a span-row table; put them back in row order.
        void Unspread(std::vector<uint8_t>& object, const Spread& s)
        {
            if (s.span <= 1 || s.chunk == 0 || s.packet == 0 || s.packet % s.chunk != 0 || object.size() % s.chunk != 0)
                return;
            const size_t chunks = object.size() / s.chunk, per_packet = s.packet / s.chunk;
            if (chunks != size_t(s.span) * per_packet)
                return; // a short final object is left as written
            std::vector<uint8_t> out(object.size());
            for (size_t n = 0; n < chunks; n++)
            {
                const size_t row = n / s.span, col = n % s.span;
                const size_t from = row + col * per_packet;
                std::memcpy(out.data() + n * s.chunk, object.data() + from * s.chunk, s.chunk);
            }
            object.swap(out);
        }
    }

    bool ReadAsfAudio(const std::vector<uint8_t>& file, AsfAudioStream& out, std::string& error)
    {
        out = {};
        const uint8_t* d = file.data();
        if (file.size() < 30 || !Is(d, kHeaderObject))
        {
            error = "not an ASF file";
            return false;
        }
        const uint64_t header_size = Le64(d + 16);
        if (header_size < 30 || header_size > file.size())
        {
            error = "bad header object size";
            return false;
        }
        uint32_t packet_size = 0;
        Spread spread;
        bool have_stream = false;
        for (uint64_t pos = 30; pos + 24 <= header_size;)
        {
            const uint8_t* o = d + pos;
            const uint64_t size = Le64(o + 16);
            if (size < 24 || pos + size > header_size)
                break;
            if (Is(o, kFileProperties) && size >= 104)
            {
                const uint32_t min_packet = Le32(o + 92), max_packet = Le32(o + 96);
                if (min_packet == max_packet)
                    packet_size = min_packet;
            }
            else if (Is(o, kStreamProperties) && size >= 78 && Is(o + 24, kAudioMedia) && !have_stream)
            {
                const uint32_t type_len = Le32(o + 64), ec_len = Le32(o + 68);
                if (78 + uint64_t(type_len) + ec_len <= size && type_len >= 18)
                {
                    const uint8_t* w = o + 78;
                    out.format_tag = Le16(w);
                    out.channels = Le16(w + 2);
                    out.sample_rate = Le32(w + 4);
                    out.bytes_per_second = Le32(w + 8);
                    out.block_align = Le16(w + 12);
                    out.bits_per_sample = Le16(w + 14);
                    const uint32_t extra = std::min<uint32_t>(Le16(w + 16), type_len - 18);
                    out.extradata.assign(w + 18, w + 18 + extra);
                    out.stream_number = uint8_t(Le16(o + 72) & 0x7F);
                    if (Is(o + 40, kAudioSpread) && ec_len >= 5)
                    {
                        const uint8_t* e = w + type_len;
                        spread.span = e[0];
                        spread.packet = Le16(e + 1);
                        spread.chunk = Le16(e + 3);
                    }
                    have_stream = true;
                }
            }
            pos += size;
        }
        if (!have_stream)
        {
            error = "no audio stream";
            return false;
        }
        if (packet_size == 0)
        {
            error = "data packets are not of one size";
            return false;
        }
        if (header_size + 50 > file.size() || !Is(d + header_size, kDataObject))
        {
            error = "no data object after the header";
            return false;
        }
        const uint64_t data_size = Le64(d + header_size + 16);
        const uint64_t data_end = std::min<uint64_t>(file.size(), data_size >= 50 ? header_size + data_size : file.size());

        std::vector<uint8_t> object;
        uint32_t object_size = 0;
        bool assembling = false;
        auto finish = [&]() {
            Unspread(object, spread);
            out.objects.push_back(std::move(object));
            object.clear();
            assembling = false;
        };
        for (uint64_t at = header_size + 50; at + packet_size <= data_end; at += packet_size)
        {
            Cursor c(d + at, packet_size);
            uint32_t flags = 0;
            if (!c.Le(1, flags))
                continue;
            if (flags & 0x80) // error correction data (its length in the low four bits)
            {
                if (!c.Skip(flags & 0x0F) || !c.Le(1, flags))
                    continue;
            }
            uint32_t property = 0, packet_length = 0, sequence = 0, padding = 0, ignored = 0;
            if (!c.Le(1, property) || !c.Sized(flags >> 5, packet_length) || !c.Sized(flags >> 1, sequence) ||
                !c.Sized(flags >> 3, padding) || !c.Le(4, ignored) || !c.Le(2, ignored)) // send time, duration
                continue;
            if (((flags >> 5) & 3) == 0)
                packet_length = packet_size;
            packet_length = std::min(packet_length, packet_size);
            const bool multiple = (flags & 1) != 0;
            uint32_t count = 1, length_type = 2;
            if (multiple)
            {
                uint32_t pf = 0;
                if (!c.Le(1, pf))
                    continue;
                count = pf & 0x3F;
                length_type = pf >> 6;
            }
            for (uint32_t p = 0; p < count; p++)
            {
                uint32_t stream = 0, object_number = 0, offset = 0, replicated = 0, length = 0;
                if (!c.Le(1, stream) || !c.Sized(property >> 4, object_number) || !c.Sized(property >> 2, offset) ||
                    !c.Sized(property, replicated))
                    break;
                const uint8_t* rep = c.Here();
                if (!c.Skip(replicated))
                    break;
                if (multiple)
                {
                    if (!c.Sized(length_type, length))
                        break;
                }
                else
                {
                    const size_t end = packet_length > padding ? packet_length - padding : 0;
                    length = end > c.Pos() ? uint32_t(end - c.Pos()) : 0;
                }
                const uint8_t* payload = c.Here();
                if (!c.Skip(length))
                    break;
                if ((stream & 0x7F) != out.stream_number)
                    continue;
                if (replicated == 1)
                {
                    // Compressed payload: sub-payloads, each a whole media object led by its size.
                    for (uint32_t i = 0; i < length;)
                    {
                        const uint32_t n = payload[i++];
                        if (i + n > length)
                            break;
                        object.assign(payload + i, payload + i + n);
                        finish();
                        i += n;
                    }
                    continue;
                }
                if (offset == 0)
                {
                    if (assembling && !object.empty())
                        finish(); // the previous object was cut short
                    object_size = replicated >= 8 ? Le32(rep) : length;
                    object.clear();
                    object.reserve(object_size);
                    assembling = true;
                }
                if (!assembling || offset != object.size())
                {
                    assembling = false; // a lost fragment: skip to the next object's start
                    object.clear();
                    continue;
                }
                object.insert(object.end(), payload, payload + length);
                if (object.size() >= object_size)
                    finish();
            }
        }
        if (assembling && !object.empty())
            finish();
        if (out.objects.empty())
        {
            error = "no audio payloads";
            return false;
        }
        return true;
    }
}
