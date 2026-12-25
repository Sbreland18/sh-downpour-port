// See xma_codec.h.

#include "xma_codec.h"
#include "log.h"

#include <algorithm>
#include <cstring>
#include <vector>

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
#include <libavutil/mem.h>
}

namespace Audio
{
    namespace
    {
        constexpr uint32_t kPacketBytes = 2048;     // XMA/WMA Pro packet (block_align)
        constexpr uint32_t kHeaderBits = 21;        // WMA Pro packet header (see Decode)
        constexpr uint32_t kMaxFrameBits = kPacketBytes * 8 - kHeaderBits;

        // Copies `count` bits from src (starting `src_bit` bits in, MSB first) to dst
        // starting at dst bit `dst_bit`. dst must be zeroed.
        void CopyBits(uint8_t* dst, uint32_t dst_bit, const uint8_t* src, uint32_t src_bit, uint32_t count)
        {
            for (uint32_t i = 0; i < count; ++i)
            {
                const uint32_t s = src_bit + i, d = dst_bit + i;
                if ((src[s >> 3] >> (7 - (s & 7))) & 1)
                    dst[d >> 3] |= uint8_t(0x80 >> (d & 7));
            }
        }
    }

    struct XmaFrameDecoder::State
    {
        AVCodecContext* ctx = nullptr;
        AVPacket* packet = nullptr;
        AVFrame* frame = nullptr;
        uint32_t rate = 0, channels = 0;
        uint32_t sequence = 0; // WMA Pro packet sequence number (4 bits)
        bool reset = true;
        std::vector<uint8_t> buffer = std::vector<uint8_t>(kPacketBytes + AV_INPUT_BUFFER_PADDING_SIZE);

        ~State()
        {
            avcodec_free_context(&ctx);
            av_packet_free(&packet);
            av_frame_free(&frame);
        }
    };

    XmaFrameDecoder::XmaFrameDecoder() : m_state(std::make_unique<State>())
    {
        m_state->packet = av_packet_alloc();
        m_state->frame = av_frame_alloc();
    }

    XmaFrameDecoder::~XmaFrameDecoder() = default;

    void XmaFrameDecoder::Reset()
    {
        m_state->reset = true;
    }

    bool XmaFrameDecoder::Prepare(uint32_t sample_rate, uint32_t channels)
    {
        State& s = *m_state;
        if (!s.reset && s.ctx != nullptr && s.rate == sample_rate && s.channels == channels)
            return true;
        avcodec_free_context(&s.ctx);
        s.reset = false;
        s.rate = sample_rate;
        s.channels = channels;
        s.sequence = 0;
        const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_WMAPRO);
        if (codec == nullptr)
        {
            LOG_AUDIO(ERROR, "XMA: FFmpeg has no WMA Pro decoder");
            return false;
        }
        s.ctx = avcodec_alloc_context3(codec);
        if (s.ctx == nullptr)
            return false;
        s.ctx->sample_rate = int(sample_rate);
        s.ctx->block_align = int(kPacketBytes); // log2_frame_size = log2(2048) + 4 = 15 bits
        av_channel_layout_default(&s.ctx->ch_layout, int(channels));
        // WMA Pro extradata (18 bytes): bits per sample (LE16 at 0) 16, channel mask (LE32 at
        // 2) 0 (channels from ch_layout), decode flags (LE16 at 14) 0x10D6: the flags
        // wmaprodec.c's XMA path fixes (512-sample frames, length-prefixed frames).
        s.ctx->extradata = static_cast<uint8_t*>(av_mallocz(18 + AV_INPUT_BUFFER_PADDING_SIZE));
        s.ctx->extradata_size = 18;
        s.ctx->extradata[0] = 16;
        s.ctx->extradata[14] = 0xD6;
        s.ctx->extradata[15] = 0x10;
        const int err = avcodec_open2(s.ctx, codec, nullptr);
        if (err < 0)
        {
            char msg[AV_ERROR_MAX_STRING_SIZE] = {};
            av_strerror(err, msg, sizeof(msg));
            LOG_AUDIO(ERROR, "XMA: avcodec_open2(%u Hz, %u ch) failed: %s", sample_rate, channels, msg);
            avcodec_free_context(&s.ctx);
            return false;
        }
        return true;
    }

    bool XmaFrameDecoder::Decode(const uint8_t* src, uint32_t bit_offset, uint32_t bit_count, uint8_t* out_be)
    {
        State& s = *m_state;
        const uint32_t out_bytes = kXmaSamplesPerFrame * s.channels * 2;
        std::memset(out_be, 0, out_bytes);
        if (s.ctx == nullptr || bit_count < 16 || bit_count > kMaxFrameBits)
            return false;

        // WMA Pro packet header: sequence number (4 bits, must count up), 2 unused bits,
        // bits of a previous frame (15 bits) = 0; the frame follows at bit 21.
        std::fill(s.buffer.begin(), s.buffer.end(), uint8_t(0));
        s.buffer[0] = uint8_t(s.sequence << 4);
        s.sequence = (s.sequence + 1) & 0xF;
        CopyBits(s.buffer.data(), kHeaderBits, src, bit_offset, bit_count);
        // Clear the frame's trailing "more frames" bit: this packet holds only this frame.
        const uint32_t last = kHeaderBits + bit_count - 1;
        s.buffer[last >> 3] &= uint8_t(~(0x80 >> (last & 7)));

        s.packet->data = s.buffer.data();
        s.packet->size = int(kPacketBytes);
        int err = avcodec_send_packet(s.ctx, s.packet);
        if (err == AVERROR(EAGAIN))
        {
            while (avcodec_receive_frame(s.ctx, s.frame) >= 0)
                av_frame_unref(s.frame);
            err = avcodec_send_packet(s.ctx, s.packet);
        }
        if (err < 0)
            return false;

        bool ok = true;
        for (;;)
        {
            err = avcodec_receive_frame(s.ctx, s.frame);
            if (err == AVERROR(EAGAIN) || err == AVERROR_EOF)
                break;
            if (err < 0)
            {
                ok = false; // the frame did not decode (wmaprodec sets packet_loss)
                break;
            }
            const AVFrame* f = s.frame;
            const uint32_t ch = std::min<uint32_t>(uint32_t(f->ch_layout.nb_channels), s.channels);
            for (uint32_t c = 0; c < ch && f->format == AV_SAMPLE_FMT_FLTP; ++c)
            {
                // The hardware writes all 512 samples of every frame. wmaprodec trims a
                // stream's encoder delay and end padding (frame header bits) by moving the
                // plane pointers and shrinking nb_samples; read the untrimmed plane from its
                // buffer instead.
                const AVBufferRef* buf = f->buf[c];
                if (buf == nullptr || buf->size < int(kXmaSamplesPerFrame * sizeof(float)))
                    continue;
                const float* in = reinterpret_cast<const float*>(buf->data);
                for (uint32_t i = 0; i < kXmaSamplesPerFrame; ++i)
                {
                    // Xenia ConvertFrame: scale by 32767, saturate, interleave, big-endian.
                    const float v = std::clamp(in[i] * 32767.0f, -32768.0f, 32767.0f);
                    const uint16_t u = uint16_t(int16_t(v));
                    uint8_t* o = out_be + (i * s.channels + c) * 2;
                    o[0] = uint8_t(u >> 8);
                    o[1] = uint8_t(u);
                }
            }
            av_frame_unref(s.frame);
        }
        // No frame back: the stream's first frame after open only primes the overlap
        // (wmaprodec skip_frame) -> silence, still a decoded frame.
        return ok;
    }
}
