#include "lzx_decoder.h"

#include <algorithm>
#include <array>
#include <cstring>

// The LZX format, as the [MS-PATCH] LZX DELTA specification describes it (the parts that plain
// LZX uses; no reference data):
//   - Bits are read from 16-bit little-endian words, most significant bit first.
//   - A stream starts with one bit: E8 translation on; then 32 bits of translation size.
//   - Blocks: 3-bit type (1 verbatim, 2 aligned offset, 3 uncompressed), 24-bit output size.
//     Verbatim and aligned blocks carry their Huffman trees (aligned: 8 three-bit lengths of the
//     aligned-offset tree first), each as lengths coded by a 20-symbol pretree against the
//     previous block's lengths: the main tree in two parts (256 literals, then the match
//     symbols) and the length tree (249 symbols). An uncompressed block realigns to 16 bits,
//     stores the three repeated offsets (little-endian u32) and then its bytes, plus one pad
//     byte when its size is odd. (The encoder of the console SDK differs here: no pad byte, see below.)
//   - A main symbol below 256 is a literal; otherwise (symbol - 256) holds the length header
//     (low 3 bits; 7 means "add a length-tree symbol") and the position slot. Slots 0-2 reuse
//     the three most recent offsets; others carry extra bits (aligned blocks take the low 3 of
//     them from the aligned tree when there are at least 3). Matches are 2 to 257 bytes.
//   - Output frames are 32 KB; E8 translation (when on) is undone per frame, for the first
//     32768 frames, over all but the frame's last 10 bytes.

namespace Lzx
{
    namespace
    {
        constexpr int kPretreeSymbols = 20;
        constexpr int kLengthSymbols = 249;
        constexpr int kAlignedSymbols = 8;
        constexpr int kMaxCodeLength = 16;
        constexpr int kTableBits = 11;
        constexpr size_t kFrameSize = 32768;

        int PositionSlots(int window_bits)
        {
            switch (window_bits)
            {
            case 15: return 30;
            case 16: return 32;
            case 17: return 34;
            case 18: return 36;
            case 19: return 38;
            case 20: return 42;
            case 21: return 50;
            default: return 0;
            }
        }

        // 16-bit little-endian words, most significant bit first. Reading past the end gives
        // zeros; Overran() reports whether more bits were used than the input has.
        class BitReader
        {
        public:
            void Start(const uint8_t* data, size_t size, size_t byte_pos = 0)
            {
                m_data = data;
                m_size = size;
                m_pos = byte_pos;
                m_start = byte_pos;
                m_buffer = 0;
                m_count = 0;
            }
            void Fill()
            {
                while (m_count <= 16)
                {
                    uint32_t word = 0;
                    if (m_pos + 1 < m_size)
                        word = uint32_t(m_data[m_pos]) | uint32_t(m_data[m_pos + 1]) << 8;
                    else if (m_pos < m_size)
                        word = m_data[m_pos];
                    m_pos += 2;
                    m_buffer |= word << (16 - m_count);
                    m_count += 16;
                }
            }
            uint32_t Peek(int n) const { return n == 0 ? 0 : m_buffer >> (32 - n); }
            void Skip(int n)
            {
                m_buffer = n == 32 ? 0 : m_buffer << n;
                m_count -= n;
            }
            uint32_t Read(int n) // n <= 16
            {
                Fill();
                const uint32_t v = Peek(n);
                Skip(n);
                return v;
            }
            uint32_t ReadLong(int n) // n <= 32
            {
                if (n <= 16)
                    return Read(n);
                const uint32_t high = Read(n - 16);
                return high << 16 | Read(16);
            }
            // Bits used so far, counted from the start of the data.
            size_t Consumed() const { return m_pos * 8 - size_t(m_count); }
            bool Overran() const { return Consumed() > m_size * 8; }
            // Drop to the next 16-bit boundary; 16 bits when already on one (an uncompressed
            // block's padding is 1 to 16 bits, as the title's own decoder reads it: with 0 to 15
            // its output differs by two bytes). Returns the byte position that follows.
            size_t AlignForBytes()
            {
                // The 16-bit words run from where the reader started, which is an odd byte
                // after an odd-sized uncompressed block.
                size_t consumed = Consumed() - m_start * 8;
                consumed = (consumed / 16 + 1) * 16;
                return m_start + consumed / 8;
            }
            const uint8_t* Data() const { return m_data; }
            size_t Size() const { return m_size; }

        private:
            const uint8_t* m_data = nullptr;
            size_t m_size = 0, m_pos = 0, m_start = 0;
            uint32_t m_buffer = 0;
            int m_count = 0;
        };

        // A canonical Huffman code from code lengths (0: symbol unused), at most 16 bits.
        class Tree
        {
        public:
            explicit Tree(int symbols) : m_lengths(size_t(symbols), 0) {}
            std::vector<uint8_t>& Lengths() { return m_lengths; }

            bool Build()
            {
                std::array<int, kMaxCodeLength + 1> count{};
                for (uint8_t len : m_lengths)
                    count[len]++;
                count[0] = 0;
                m_empty = true;
                for (int len = 1; len <= kMaxCodeLength; ++len)
                    if (count[len] != 0)
                        m_empty = false;
                m_table.assign(size_t(1) << kTableBits, Entry{});
                if (m_empty)
                    return true;
                // First code and first sorted index of each length; reject over-subscription.
                uint32_t code = 0;
                int index = 0;
                for (int len = 1; len <= kMaxCodeLength; ++len)
                {
                    m_first_code[len] = code;
                    m_first_index[len] = index;
                    m_count[len] = count[len];
                    if (code + uint32_t(count[len]) > (1u << len))
                        return false;
                    index += count[len];
                    code = (code + uint32_t(count[len])) << 1;
                }
                m_sorted.assign(size_t(index), 0);
                std::array<int, kMaxCodeLength + 1> next = m_first_index;
                std::array<uint32_t, kMaxCodeLength + 1> next_code = m_first_code;
                for (size_t sym = 0; sym < m_lengths.size(); ++sym)
                {
                    const int len = m_lengths[sym];
                    if (len == 0)
                        continue;
                    m_sorted[size_t(next[len]++)] = uint16_t(sym);
                    const uint32_t c = next_code[len]++;
                    if (len <= kTableBits)
                    {
                        const uint32_t first = c << (kTableBits - len);
                        const uint32_t span = 1u << (kTableBits - len);
                        for (uint32_t i = 0; i < span; ++i)
                            m_table[first + i] = Entry{uint16_t(sym), uint8_t(len)};
                    }
                }
                return true;
            }

            // The next symbol, or -1 for a code the tree does not have.
            int Decode(BitReader& bits) const
            {
                if (m_empty)
                    return -1;
                bits.Fill();
                const Entry e = m_table[bits.Peek(kTableBits)];
                if (e.length != 0)
                {
                    bits.Skip(e.length);
                    return e.symbol;
                }
                for (int len = kTableBits + 1; len <= kMaxCodeLength; ++len)
                {
                    const uint32_t code = bits.Peek(len);
                    if (code >= m_first_code[len] && code - m_first_code[len] < uint32_t(m_count[len]))
                    {
                        bits.Skip(len);
                        return m_sorted[size_t(m_first_index[len]) + (code - m_first_code[len])];
                    }
                }
                return -1;
            }

        private:
            struct Entry
            {
                uint16_t symbol = 0;
                uint8_t length = 0;
            };
            std::vector<uint8_t> m_lengths;
            std::vector<Entry> m_table;
            std::vector<uint16_t> m_sorted;
            std::array<uint32_t, kMaxCodeLength + 1> m_first_code{};
            std::array<int, kMaxCodeLength + 1> m_first_index{};
            std::array<int, kMaxCodeLength + 1> m_count{};
            bool m_empty = true;
        };

        uint16_t Be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
        uint32_t Be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
        uint32_t Le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
    }

    struct Decoder::State
    {
        int window_bits = 17;
        size_t window_size = 0;
        int main_symbols = 0;
        std::vector<uint8_t> window;
        uint64_t total = 0;       // bytes decoded into the window since the reset
        uint64_t frame_start = 0; // where the next frame's output starts
        uint32_t frames = 0;
        std::array<uint32_t, 3> repeat{1, 1, 1};
        bool header_read = false;
        bool e8 = false;
        uint32_t e8_size = 0;
        int block_type = 0;
        uint32_t block_remaining = 0;
        std::array<uint32_t, 52> extra{};
        std::array<uint32_t, 52> base{};
        Tree pretree{kPretreeSymbols};
        Tree main{256 + 50 * 8};
        Tree length{kLengthSymbols};
        Tree aligned{kAlignedSymbols};
    };

    Decoder::Decoder(int window_bits) : m(std::make_unique<State>())
    {
        const int slots = PositionSlots(window_bits);
        m->window_bits = slots != 0 ? window_bits : 17;
        m->window_size = size_t(1) << m->window_bits;
        m->main_symbols = 256 + PositionSlots(m->window_bits) * 8;
        m->main = Tree(m->main_symbols);
        uint32_t base = 0;
        for (size_t i = 0; i < m->extra.size(); ++i)
        {
            m->extra[i] = i < 4 ? 0 : std::min<uint32_t>(uint32_t(i / 2 - 1), 17);
            m->base[i] = base;
            base += 1u << m->extra[i];
        }
        Reset();
    }

    Decoder::~Decoder() = default;

    void Decoder::Reset()
    {
        m->window.assign(m->window_size, 0);
        m->total = 0;
        m->frame_start = 0;
        m->frames = 0;
        m->repeat = {1, 1, 1};
        m->header_read = false;
        m->e8 = false;
        m->e8_size = 0;
        m->block_type = 0;
        m->block_remaining = 0;
        std::fill(m->main.Lengths().begin(), m->main.Lengths().end(), uint8_t(0));
        std::fill(m->length.Lengths().begin(), m->length.Lengths().end(), uint8_t(0));
    }

    namespace
    {
        // Pretree-coded lengths [first, last) of `lengths`, against their previous values.
        bool ReadLengths(BitReader& bits, Tree& pretree, std::vector<uint8_t>& lengths, size_t first, size_t last)
        {
            for (int i = 0; i < kPretreeSymbols; ++i)
                pretree.Lengths()[size_t(i)] = uint8_t(bits.Read(4));
            if (!pretree.Build())
                return false;
            size_t x = first;
            while (x < last)
            {
                const int z = pretree.Decode(bits);
                if (z < 0)
                    return false;
                if (z == 17 || z == 18)
                {
                    const size_t run = z == 17 ? 4 + bits.Read(4) : 20 + bits.Read(5);
                    if (x + run > last)
                        return false;
                    std::fill(lengths.begin() + ptrdiff_t(x), lengths.begin() + ptrdiff_t(x + run), uint8_t(0));
                    x += run;
                }
                else if (z == 19)
                {
                    const size_t run = 4 + bits.Read(1);
                    const int z2 = pretree.Decode(bits);
                    if (z2 < 0 || z2 > 16 || x + run > last)
                        return false;
                    const uint8_t value = uint8_t((lengths[x] + 17 - z2) % 17);
                    std::fill(lengths.begin() + ptrdiff_t(x), lengths.begin() + ptrdiff_t(x + run), value);
                    x += run;
                }
                else
                {
                    lengths[x] = uint8_t((lengths[x] + 17 - z) % 17);
                    ++x;
                }
            }
            return true;
        }
    }

    bool Decoder::DecodeFrame(const uint8_t* in, size_t in_size, size_t out_size, std::vector<uint8_t>& out,
                              std::string& error)
    {
        State& s = *m;
        if (out_size > kFrameSize)
        {
            error = "frame larger than 32 KB";
            return false;
        }
        BitReader bits;
        bits.Start(in, in_size);
        const size_t mask = s.window_size - 1;

        if (!s.header_read)
        {
            s.header_read = true;
            s.e8 = bits.Read(1) != 0;
            if (s.e8)
                s.e8_size = bits.ReadLong(32);
        }

        const uint64_t frame_end = s.frame_start + out_size;
        while (s.total < frame_end)
        {
            if (s.block_remaining == 0)
            {
                s.block_type = int(bits.Read(3));
                s.block_remaining = bits.ReadLong(24);
                if (s.block_remaining == 0)
                {
                    error = "empty block";
                    return false;
                }
                if (s.block_type == 2)
                {
                    for (int i = 0; i < kAlignedSymbols; ++i)
                        s.aligned.Lengths()[size_t(i)] = uint8_t(bits.Read(3));
                    if (!s.aligned.Build())
                    {
                        error = "bad aligned-offset tree";
                        return false;
                    }
                }
                if (s.block_type == 1 || s.block_type == 2)
                {
                    if (!ReadLengths(bits, s.pretree, s.main.Lengths(), 0, 256) ||
                        !ReadLengths(bits, s.pretree, s.main.Lengths(), 256, size_t(s.main_symbols)) ||
                        !s.main.Build() ||
                        !ReadLengths(bits, s.pretree, s.length.Lengths(), 0, kLengthSymbols) || !s.length.Build())
                    {
                        error = "bad Huffman tree";
                        return false;
                    }
                }
                else if (s.block_type == 3)
                {
                    size_t pos = bits.AlignForBytes();
                    if (pos + 12 > in_size)
                    {
                        error = "uncompressed block header past the input";
                        return false;
                    }
                    for (int i = 0; i < 3; ++i)
                        s.repeat[size_t(i)] = Le32(in + pos + size_t(i) * 4);
                    pos += 12;
                    bits.Start(in, in_size, pos);
                }
                else
                {
                    error = "bad block type " + std::to_string(s.block_type);
                    return false;
                }
            }

            if (s.block_type == 3)
            {
                // Raw bytes straight from the input, up to the frame's end or the block's.
                size_t pos = bits.Consumed() / 8; // Start() left the reader on a byte boundary
                const size_t n = size_t(std::min<uint64_t>(s.block_remaining, frame_end - s.total));
                if (pos + n > in_size)
                {
                    error = "uncompressed block past the input";
                    return false;
                }
                for (size_t i = 0; i < n; ++i)
                    s.window[size_t((s.total + i) & mask)] = in[pos + i];
                s.total += n;
                s.block_remaining -= uint32_t(n);
                pos += n;
                // No pad byte after an odd-sized block in this encoder's output: the next block
                // header starts on the byte after the last raw byte (measured on the title's
                // archives, where a pad byte misreads the next header).
                bits.Start(in, in_size, pos);
                continue;
            }

            // Verbatim or aligned: symbols until the frame is full (a match may run past it into
            // the next frame, but not past the block).
            while (s.block_remaining != 0 && s.total < frame_end)
            {
                const int sym = s.main.Decode(bits);
                if (sym < 0)
                {
                    error = "bad main-tree code";
                    return false;
                }
                if (sym < 256)
                {
                    s.window[size_t(s.total & mask)] = uint8_t(sym);
                    ++s.total;
                    --s.block_remaining;
                    continue;
                }
                const int m_sym = sym - 256;
                uint32_t match_length = uint32_t(m_sym & 7);
                if (match_length == 7)
                {
                    const int footer = s.length.Decode(bits);
                    if (footer < 0)
                    {
                        error = "bad length-tree code";
                        return false;
                    }
                    match_length += uint32_t(footer);
                }
                match_length += 2;
                const uint32_t slot = uint32_t(m_sym >> 3);
                uint32_t offset = 0;
                if (slot == 0)
                    offset = s.repeat[0];
                else if (slot == 1)
                {
                    offset = s.repeat[1];
                    s.repeat[1] = s.repeat[0];
                    s.repeat[0] = offset;
                }
                else if (slot == 2)
                {
                    offset = s.repeat[2];
                    s.repeat[2] = s.repeat[0];
                    s.repeat[0] = offset;
                }
                else
                {
                    const uint32_t extra = s.extra[slot];
                    offset = s.base[slot] - 2;
                    if (s.block_type == 2 && extra >= 3)
                    {
                        offset += bits.ReadLong(int(extra - 3)) << 3;
                        const int a = s.aligned.Decode(bits);
                        if (a < 0)
                        {
                            error = "bad aligned-offset code";
                            return false;
                        }
                        offset += uint32_t(a);
                    }
                    else
                        offset += bits.ReadLong(int(extra));
                    s.repeat[2] = s.repeat[1];
                    s.repeat[1] = s.repeat[0];
                    s.repeat[0] = offset;
                }
                if (offset == 0 || offset > s.window_size || match_length > s.block_remaining)
                {
                    error = "bad match (offset " + std::to_string(offset) + ", length " + std::to_string(match_length) + ")";
                    return false;
                }
                for (uint32_t i = 0; i < match_length; ++i)
                {
                    s.window[size_t(s.total & mask)] = s.window[size_t((s.total - offset) & mask)];
                    ++s.total;
                }
                s.block_remaining -= match_length;
            }
            if (bits.Overran())
            {
                error = "input overrun";
                return false;
            }
        }
        if (bits.Overran())
        {
            error = "input overrun";
            return false;
        }

        // The frame's output, with E8 translation undone.
        const size_t at = out.size();
        out.resize(at + out_size);
        for (size_t i = 0; i < out_size; ++i)
            out[at + i] = s.window[size_t((s.frame_start + i) & mask)];
        if (s.e8 && s.frames < 32768 && out_size > 10)
        {
            uint8_t* p = out.data() + at;
            const int32_t current0 = int32_t(s.frames * kFrameSize);
            for (size_t i = 0; i + 10 < out_size;)
            {
                if (p[i] != 0xE8)
                {
                    ++i;
                    continue;
                }
                const int32_t current = current0 + int32_t(i);
                const int32_t absolute = int32_t(Le32(p + i + 1));
                if (absolute >= -current && absolute < int32_t(s.e8_size))
                {
                    const int32_t relative = absolute >= 0 ? absolute - current : absolute + int32_t(s.e8_size);
                    const uint32_t v = uint32_t(relative);
                    p[i + 1] = uint8_t(v);
                    p[i + 2] = uint8_t(v >> 8);
                    p[i + 3] = uint8_t(v >> 16);
                    p[i + 4] = uint8_t(v >> 24);
                }
                i += 5;
            }
        }
        s.frame_start = frame_end;
        ++s.frames;
        return true;
    }

    bool DecompressCall(Decoder& decoder, const uint8_t* in, size_t in_size, std::vector<uint8_t>& out,
                        size_t size, std::string& error)
    {
        size_t p = 0;
        const size_t end = out.size() + size;
        while (out.size() < end)
        {
            size_t out_size = kFrameSize, comp = 0;
            if (p >= in_size)
            {
                error = "input ends before the block does";
                return false;
            }
            if (in[p] == 0xFF)
            {
                if (p + 5 > in_size)
                {
                    error = "truncated frame header";
                    return false;
                }
                out_size = Be16(in + p + 1);
                comp = Be16(in + p + 3);
                p += 5;
            }
            else
            {
                if (p + 2 > in_size)
                {
                    error = "truncated frame header";
                    return false;
                }
                comp = Be16(in + p);
                p += 2;
            }
            if (comp == 0 || p + comp > in_size)
            {
                error = "frame size past the input";
                return false;
            }
            if (!decoder.DecodeFrame(in + p, comp, out_size, out, error))
                return false;
            p += comp;
        }
        if (out.size() != end)
        {
            error = "frames hold more than the block's size";
            return false;
        }
        return true;
    }
}
