#pragma once
// LZX decoder for the title's XMemCompress data (the blocks of its packages, game_archive.h), written
// from the published LZX format description (Microsoft's LZX DELTA specification, [MS-PATCH],
// and the CAB LZX format it extends). No code from other decoders.
//
// Each block of a package is one XMemCompress call with the SDK's default 128 KB window, a stream of
// its own (up to 128 KB of output). Its bytes are LZX frames: 0xFF, big-endian u16 output size, big-
// endian u16 compressed size; or, without the 0xFF, the u16 compressed size alone for a full 32 KB
// frame. Each frame's bit stream starts on its own bytes, and zeros may follow the last frame.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Lzx
{
    class Decoder
    {
    public:
        // window_bits: 15..21 (17 for the title's 128 KB window).
        explicit Decoder(int window_bits = 17);
        ~Decoder();
        Decoder(const Decoder&) = delete;
        Decoder& operator=(const Decoder&) = delete;

        // Start a new stream: forget the window, the repeated offsets, the tree lengths and the
        // E8 header.
        void Reset();
        // Decode one frame's bit stream into exactly `out_size` bytes (at most 32768) appended to
        // `out`. False with a message in `error` on bad data.
        bool DecodeFrame(const uint8_t* in, size_t in_size, size_t out_size, std::vector<uint8_t>& out,
                         std::string& error);

    private:
        struct State;
        std::unique_ptr<State> m;
    };

    // One XMemDecompress call: the frames of `in` (see above), `size` bytes in all, appended to `out`.
    bool DecompressCall(Decoder& decoder, const uint8_t* in, size_t in_size, std::vector<uint8_t>& out,
                        size_t size, std::string& error);
}
