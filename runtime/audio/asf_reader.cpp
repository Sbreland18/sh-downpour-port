#include "asf_reader.h"

#include <algorithm>
#include <cstring>
#include <utility>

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
        constexpr Guid kVideoMedia = {0xC0, 0xEF, 0x19, 0xBC, 0x4D, 0x5B, 0xCF, 0x11, 0xA8, 0xFD, 0x00, 0x80, 0x5F, 0x5C, 0x44, 0x2B};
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

        // Audio spread error correction: a media object of span x packet bytes was written in
        // chunks taken column by column from a span-row table; put them back in row order.
        void Unspread(std::vector<uint8_t>& object, const AsfParser::Spread& s)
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

    uint64_t AsfParser::HeaderSize(const uint8_t* start)
    {
        if (!Is(start, kHeaderObject))
            return 0;
        const uint64_t size = Le64(start + 16);
        return size < 30 || size > kLargestHeader ? 0 : size + kDataStart;
    }

    bool AsfParser::ReadHeader(const uint8_t* d, size_t size, std::string& error)
    {
        *this = {};
        const uint64_t whole = size >= 30 ? HeaderSize(d) : 0;
        if (whole == 0)
        {
            error = "not an ASF file";
            return false;
        }
        const uint64_t header_size = whole - kDataStart;
        if (header_size > size)
        {
            error = "bad header object size";
            return false;
        }
        for (uint64_t pos = 30; pos + 24 <= header_size;)
        {
            const uint8_t* o = d + pos;
            const uint64_t object = Le64(o + 16);
            if (object < 24 || object > header_size - pos)
                break;
            if (Is(o, kFileProperties) && object >= 104)
            {
                const uint32_t min_packet = Le32(o + 92), max_packet = Le32(o + 96);
                if (min_packet == max_packet)
                    m_packet_size = min_packet;
                m_preroll = uint32_t(Le64(o + 80));
            }
            else if (Is(o, kStreamProperties) && object >= 78)
            {
                const uint32_t type_len = Le32(o + 64), ec_len = Le32(o + 68);
                const uint8_t number = uint8_t(Le16(o + 72) & 0x7F);
                const uint8_t* const w = o + 78;
                const bool fits = 78 + uint64_t(type_len) + ec_len <= object;
                if (fits && Is(o + 24, kAudioMedia) && !m_has_audio && type_len >= 18)
                {
                    m_audio.format_tag = Le16(w);
                    m_audio.channels = Le16(w + 2);
                    m_audio.sample_rate = Le32(w + 4);
                    m_audio.bytes_per_second = Le32(w + 8);
                    m_audio.block_align = Le16(w + 12);
                    m_audio.bits_per_sample = Le16(w + 14);
                    const uint32_t extra = std::min<uint32_t>(Le16(w + 16), type_len - 18);
                    m_audio.extradata.assign(w + 18, w + 18 + extra);
                    m_audio.stream_number = number;
                    if (Is(o + 40, kAudioSpread) && ec_len >= 5)
                    {
                        const uint8_t* e = w + type_len;
                        m_spread.span = e[0];
                        m_spread.packet = Le16(e + 1);
                        m_spread.chunk = Le16(e + 3);
                    }
                    m_has_audio = true;
                }
                // The window's size (8), a byte, the format's size (2), and a BITMAPINFOHEADER with the codec's data after it
                else if (fits && Is(o + 24, kVideoMedia) && !m_has_video && type_len >= 51)
                {
                    const uint32_t format = std::min<uint32_t>(Le16(w + 9), type_len - 11);
                    m_video.stream_number = number;
                    m_video.width = Le32(w + 15);
                    m_video.height = Le32(w + 19);
                    m_video.codec = Le32(w + 27);
                    if (format > 40)
                        m_video.extradata.assign(w + 51, w + 11 + format);
                    m_has_video = true;
                }
            }
            pos += object;
        }
        if (!m_has_audio && !m_has_video)
        {
            error = "no stream";
            return false;
        }
        if (m_packet_size == 0 || m_packet_size > kLargestObject)
        {
            error = "data packets are not of one size, or too large";
            return false;
        }
        if (whole > size || !Is(d + header_size, kDataObject))
        {
            error = "no data object after the header";
            return false;
        }
        m_data_size = Le64(d + header_size + 16);
        m_data_size = m_data_size >= kDataStart ? m_data_size - kDataStart : UINT64_MAX; // not said
        return true;
    }

    void AsfParser::Done(Assembly& one, uint8_t stream, std::vector<AsfObject>& out)
    {
        if (m_has_audio && stream == m_audio.stream_number)
            Unspread(one.object.data, m_spread);
        one.object.stream = stream;
        out.push_back(std::exchange(one.object, {}));
        one.goes_on = false;
    }

    void AsfParser::Finish(std::vector<AsfObject>& out)
    {
        for (auto& [stream, one] : m_open)
            if (one.goes_on && !one.object.data.empty())
                Done(one, stream, out);
    }

    void AsfParser::ReadPacket(const uint8_t* packet, std::vector<AsfObject>& out)
    {
        Cursor c(packet, m_packet_size);
        uint32_t flags = 0;
        if (!c.Le(1, flags))
            return;
        if (flags & 0x80) // error correction data (its length in the low four bits)
        {
            if (!c.Skip(flags & 0x0F) || !c.Le(1, flags))
                return;
        }
        uint32_t property = 0, packet_length = 0, sequence = 0, padding = 0, ignored = 0;
        if (!c.Le(1, property) || !c.Sized(flags >> 5, packet_length) || !c.Sized(flags >> 1, sequence) ||
            !c.Sized(flags >> 3, padding) || !c.Le(4, ignored) || !c.Le(2, ignored)) // send time, duration
            return;
        if (((flags >> 5) & 3) == 0)
            packet_length = m_packet_size;
        packet_length = std::min(packet_length, m_packet_size);
        const bool multiple = (flags & 1) != 0;
        uint32_t count = 1, length_type = 2;
        if (multiple)
        {
            uint32_t pf = 0;
            if (!c.Le(1, pf))
                return;
            count = pf & 0x3F;
            length_type = pf >> 6;
        }
        for (uint32_t p = 0; p < count; p++)
        {
            uint32_t which = 0, object_number = 0, offset = 0, replicated = 0, length = 0;
            if (!c.Le(1, which) || !c.Sized(property >> 4, object_number) || !c.Sized(property >> 2, offset) ||
                !c.Sized(property, replicated))
                return;
            const uint8_t* rep = c.Here();
            if (!c.Skip(replicated))
                return;
            if (multiple)
            {
                if (!c.Sized(length_type, length))
                    return;
            }
            else
            {
                const size_t end = packet_length > padding ? packet_length - padding : 0;
                length = end > c.Pos() ? uint32_t(end - c.Pos()) : 0;
            }
            const uint8_t* payload = c.Here();
            if (!c.Skip(length))
                return;
            const uint8_t stream = which & 0x7F;
            if (!(m_has_audio && stream == m_audio.stream_number) && !(m_has_video && stream == m_video.stream_number))
                continue;
            Assembly& one = m_open[stream];
            const auto since_start = [this](uint32_t time) { return time > m_preroll ? time - m_preroll : 0; };
            if (replicated == 1)
            {
                // Compressed payload: sub-payloads, each a whole media object led by its size. The offset is the
                // first one's time, and the byte in front the time from one to the next.
                for (uint32_t i = 0, time = offset; i < length; time += rep[0])
                {
                    const uint32_t n = payload[i++];
                    if (i + n > length)
                        break;
                    one.object.data.assign(payload + i, payload + i + n);
                    one.object.time = since_start(time), one.object.key = (which & 0x80) != 0;
                    Done(one, stream, out);
                    i += n;
                }
                continue;
            }
            if (offset == 0)
            {
                if (one.goes_on && !one.object.data.empty())
                    Done(one, stream, out); // the previous object was cut short
                one.size = replicated >= 8 ? Le32(rep) : length;
                one.object.data.clear();
                one.object.data.reserve(std::min(one.size, kLargestObject));
                one.object.time = replicated >= 8 ? since_start(Le32(rep + 4)) : 0;
                one.object.key = (which & 0x80) != 0;
                one.goes_on = true;
            }
            if (!one.goes_on || offset != one.object.data.size())
            {
                one.goes_on = false; // a lost fragment: skip to the next object's start
                one.object.data.clear();
                continue;
            }
            one.object.data.insert(one.object.data.end(), payload, payload + length);
            if (one.object.data.size() >= one.size)
                Done(one, stream, out);
        }
    }

    bool ReadAsfAudio(const std::vector<uint8_t>& file, AsfAudioStream& out, std::string& error)
    {
        out = {};
        AsfParser parser;
        if (!parser.ReadHeader(file.data(), file.size(), error))
            return false;
        if (parser.Audio() == nullptr)
        {
            error = "no audio stream";
            return false;
        }
        out = *parser.Audio();
        const size_t start = size_t(AsfParser::HeaderSize(file.data())), packet = parser.PacketSize();
        const uint64_t end = start + std::min<uint64_t>(file.size() - start, parser.DataSize());
        std::vector<AsfObject> objects;
        for (size_t at = start; at + packet <= end; at += packet)
            parser.ReadPacket(file.data() + at, objects);
        parser.Finish(objects);
        for (AsfObject& one : objects)
            if (one.stream == out.stream_number)
                out.objects.push_back(std::move(one.data));
        if (out.objects.empty())
        {
            error = "no audio payloads";
            return false;
        }
        return true;
    }

    bool AsfFile::Open(const std::filesystem::path& path, std::string& error)
    {
        *this = {};
        m_file.open(path, std::ios::binary);
        std::vector<uint8_t> header(30);
        const auto read = [&](size_t from) { return bool(m_file.read(reinterpret_cast<char*>(header.data() + from), std::streamsize(header.size() - from))); };
        if (!read(0))
        {
            error = "the file cannot be read";
            return false;
        }
        if (const uint64_t size = AsfParser::HeaderSize(header.data()))
        {
            header.resize(size_t(size));
            if (!read(30))
            {
                error = "the file ends in its header";
                return false;
            }
        }
        if (!m_parser.ReadHeader(header.data(), header.size(), error))
            return false;
        m_left = m_parser.DataSize();
        m_packet.resize(m_parser.PacketSize());
        return true;
    }

    bool AsfFile::Next(AsfObject& out)
    {
        while (m_next == m_ready.size())
        {
            m_ready.clear(), m_next = 0;
            if (m_ended)
                return false;
            if (m_left >= m_packet.size() && m_file.read(reinterpret_cast<char*>(m_packet.data()), std::streamsize(m_packet.size())))
                m_left -= m_packet.size(), m_parser.ReadPacket(m_packet.data(), m_ready);
            else
                m_ended = true, m_parser.Finish(m_ready);
        }
        out = std::move(m_ready[m_next++]);
        return true;
    }
}
