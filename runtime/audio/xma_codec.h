#pragma once
// One XMA frame at a time through FFmpeg's WMA Pro decoder (libavcodec/wmaprodec.c).
//
// The XMA hardware (kernel/kernel_xma.cpp) splits the guest's 2 KB packets into frames itself,
// as Xenia's XmaContextNew does. Xenia hands each frame to a decoder of its FFmpeg fork
// (AV_CODEC_ID_XMAFRAMES). Upstream FFmpeg's XMA1/XMA2 decoders take whole packets and hold
// 4096 samples back in a FIFO, which would cut the last frames of every sound; an XMA frame
// is a WMA Pro frame with fixed decode flags (0x10D6), so each frame is wrapped in a WMA Pro
// packet of its own and given to the WMA Pro decoder, which returns it at once.

#include <cstdint>
#include <memory>

namespace Audio
{
    constexpr uint32_t kXmaSamplesPerFrame = 512;

    class XmaFrameDecoder
    {
    public:
        XmaFrameDecoder();
        ~XmaFrameDecoder();
        XmaFrameDecoder(const XmaFrameDecoder&) = delete;
        XmaFrameDecoder& operator=(const XmaFrameDecoder&) = delete;

        // (Re)opens the decoder when the rate or channel count changed, or after Reset().
        bool Prepare(uint32_t sample_rate, uint32_t channels);
        // Forget decoder state (overlap, first-frame skip): the next frame starts a stream.
        void Reset();

        // Decodes one frame: `bit_count` bits (15-bit length header through the trailing
        // "more frames" bit) starting `bit_offset` bits into `src`, MSB first. Writes
        // 512 * channels big-endian int16 samples, channels interleaved, to `out_be`.
        // Returns false if FFmpeg rejected the frame (out_be is then silence).
        // The decoder's first frame after a (re)open yields no samples (WMA Pro overlap);
        // that frame is written as silence and still returns true. All 512 samples of a
        // frame are written, as the hardware does, even where the frame header asks a
        // player to trim encoder delay or end padding.
        bool Decode(const uint8_t* src, uint32_t bit_offset, uint32_t bit_count, uint8_t* out_be);

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
