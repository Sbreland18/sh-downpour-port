// lzx_decoder.h (no game data needed). The test writes its own small LZX streams with a minimal encoder
// and reads them back: the E8 header bit, a verbatim block whose trees are sent through the pretree,
// literals, a match with extra bits, a repeated-offset match after the offsets moved, uncompressed blocks
// (1-16 bits of alignment, the repeated offsets, an odd size with no pad byte), a fresh stream after a
// reset, bytes after the last frame, and bad input failing cleanly. Exit code 0 on success.

#include "lzx_decoder.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    // Bits most significant first, into 16-bit little-endian words.
    class BitWriter
    {
    public:
        void Put(uint32_t value, int n)
        {
            for (int i = n - 1; i >= 0; --i)
            {
                m_word = uint16_t(m_word << 1 | ((value >> i) & 1));
                if (++m_count == 16)
                    FlushWord();
            }
        }
        // Pad to the next 16-bit boundary with zeros; a whole word when already on one (the
        // uncompressed block's 1-16 bits).
        void AlignForBytes()
        {
            Put(0, 16 - m_count);
        }
        void Finish()
        {
            if (m_count != 0)
                Put(0, 16 - m_count);
        }
        std::vector<uint8_t> bytes;

    private:
        void FlushWord()
        {
            bytes.push_back(uint8_t(m_word));
            bytes.push_back(uint8_t(m_word >> 8));
            m_word = 0;
            m_count = 0;
        }
        uint16_t m_word = 0;
        int m_count = 0;
    };

    void PutLe32(std::vector<uint8_t>& out, uint32_t v)
    {
        for (int i = 0; i < 4; ++i)
            out.push_back(uint8_t(v >> (8 * i)));
    }
    void PutBe16(std::vector<uint8_t>& out, uint32_t v)
    {
        out.push_back(uint8_t(v >> 8));
        out.push_back(uint8_t(v));
    }
    // Tree lengths through a pretree whose 20 codes are all 5 bits (code = symbol): each length
    // is sent as z = (previous - length) mod 17, previous being 0 in a fresh stream.
    void PutLengths(BitWriter& w, const std::vector<int>& lengths)
    {
        for (int i = 0; i < 20; ++i)
            w.Put(5, 4);
        for (int len : lengths)
            w.Put(uint32_t((17 - len) % 17), 5);
    }

    // "ababababab": literals 'a' 'b', a match at slot 4 (offset 2 + 1 extra bit = 2, length 3),
    // then slot 0 (the repeated offset, now 2) for 5 bytes. Main codes: 2 bits each for 'a',
    // 'b', 259 (slot 0, length 5) and 289 (slot 4, length 3), canonical order 00 01 10 11.
    std::vector<uint8_t> VerbatimFrame()
    {
        BitWriter w;
        w.Put(0, 1);  // no E8 translation
        w.Put(1, 3);  // verbatim block
        w.Put(10, 24);
        std::vector<int> main(256 + 34 * 8, 0);
        main['a'] = main['b'] = main[259] = main[289] = 2;
        PutLengths(w, std::vector<int>(main.begin(), main.begin() + 256));
        PutLengths(w, std::vector<int>(main.begin() + 256, main.end()));
        PutLengths(w, std::vector<int>(249, 0)); // no length tree
        w.Put(0, 2);                              // 'a'
        w.Put(1, 2);                              // 'b'
        w.Put(3, 2);                              // 289: slot 4, length 3
        w.Put(0, 1);                              //   extra bit 0: offset 4 - 2 + 0 = 2
        w.Put(2, 2);                              // 259: slot 0 (R0 = 2), length 5
        w.Finish();
        return w.bytes;
    }

    // Two uncompressed blocks: "Hello" (odd, no pad byte follows) and "!!".
    std::vector<uint8_t> UncompressedFrame()
    {
        BitWriter w;
        w.Put(0, 1);
        w.Put(3, 3);
        w.Put(5, 24);
        w.AlignForBytes();
        std::vector<uint8_t> out = w.bytes;
        PutLe32(out, 1);
        PutLe32(out, 1);
        PutLe32(out, 1);
        for (char c : std::string("Hello"))
            out.push_back(uint8_t(c));
        BitWriter w2;
        w2.Put(3, 3);
        w2.Put(2, 24);
        w2.AlignForBytes();
        out.insert(out.end(), w2.bytes.begin(), w2.bytes.end());
        PutLe32(out, 7);
        PutLe32(out, 8);
        PutLe32(out, 9);
        out.push_back('!');
        out.push_back('!');
        return out;
    }

    // One XMemDecompress call's bytes: a frame with the 0xFF header (output size given).
    std::vector<uint8_t> Call(const std::vector<uint8_t>& frame, uint32_t out_size)
    {
        std::vector<uint8_t> out{0xFF};
        PutBe16(out, out_size);
        PutBe16(out, uint32_t(frame.size()));
        out.insert(out.end(), frame.begin(), frame.end());
        return out;
    }
}

int main()
{
    std::string error;
    Lzx::Decoder decoder(17);
    const auto check = [&](std::vector<uint8_t> in, const std::string& text, const char* what)
    {
        std::vector<uint8_t> out;
        decoder.Reset();
        const bool ok = Lzx::DecompressCall(decoder, in.data(), in.size(), out, text.size(), error);
        Expect(ok && std::string(out.begin(), out.end()) == text, what);
        if (!ok)
            std::printf("      %s\n", error.c_str());
    };
    const auto fails = [&](const std::vector<uint8_t>& in, size_t size, const char* what)
    {
        std::vector<uint8_t> out;
        decoder.Reset();
        Expect(!Lzx::DecompressCall(decoder, in.data(), in.size(), out, size, error), what);
    };
    const std::vector<uint8_t> verbatim = Call(VerbatimFrame(), 10), stored = Call(UncompressedFrame(), 7);
    check(verbatim, "ababababab", "verbatim block: literals, extra-bit match, repeated offset");
    check(stored, "Hello!!", "uncompressed blocks: alignment, offsets, odd size without a pad byte; a fresh stream");
    std::vector<uint8_t> padded = verbatim;
    padded.resize(padded.size() + 6, 0);
    check(padded, "ababababab", "zeros after the last frame are left alone");

    fails(verbatim, 11, "a block that ends early fails");
    fails(verbatim, 9, "frames past the block's size fail");
    fails(std::vector<uint8_t>(verbatim.begin(), verbatim.begin() + 12), 10, "a truncated frame fails");
    fails(std::vector<uint8_t>(verbatim.begin(), verbatim.begin() + 3), 10, "a truncated frame header fails");
    fails({}, 10, "no input fails");
    fails(Call(std::vector<uint8_t>(64, 0xA5), 32768), 32768, "a garbage frame fails");

    std::printf("%s\n", g_failures == 0 ? "PASS" : "FAILED");
    return g_failures == 0 ? 0 : 1;
}
