#include "wma_stream.h"

#include "log.h"

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mem.h>
}

#include <cstring>

namespace Audio
{
    struct WmaStreamDecoder::State
    {
        AsfAudioStream stream;
        AVCodecContext* ctx = nullptr;
        AVPacket* packet = nullptr;
        AVFrame* frame = nullptr;
        size_t object = 0, offset = 0; // the next block: stream.objects[object] from offset
        bool flushed = false, warned = false, grows = false;
        std::vector<uint8_t> block;

        ~State()
        {
            avcodec_free_context(&ctx);
            av_packet_free(&packet);
            av_frame_free(&frame);
        }

        // Received frames to interleaved float.
        void Drain(std::vector<float>& out)
        {
            while (avcodec_receive_frame(ctx, frame) == 0)
            {
                const int channels = frame->ch_layout.nb_channels;
                const int n = frame->nb_samples;
                const size_t base = out.size();
                out.resize(base + size_t(n) * channels);
                float* dst = out.data() + base;
                for (int c = 0; c < channels; c++)
                    for (int s = 0; s < n; s++)
                    {
                        float v = 0;
                        switch (frame->format)
                        {
                        case AV_SAMPLE_FMT_FLTP: v = reinterpret_cast<const float*>(frame->extended_data[c])[s]; break;
                        case AV_SAMPLE_FMT_FLT: v = reinterpret_cast<const float*>(frame->extended_data[0])[s * channels + c]; break;
                        case AV_SAMPLE_FMT_S16P: v = reinterpret_cast<const int16_t*>(frame->extended_data[c])[s] / 32768.0f; break;
                        case AV_SAMPLE_FMT_S16: v = reinterpret_cast<const int16_t*>(frame->extended_data[0])[s * channels + c] / 32768.0f; break;
                        default: break;
                        }
                        dst[size_t(s) * channels + c] = v;
                    }
                av_frame_unref(frame);
            }
        }
    };

    WmaStreamDecoder::WmaStreamDecoder() : m_state(std::make_unique<State>()) {}
    WmaStreamDecoder::~WmaStreamDecoder() = default;

    uint32_t WmaStreamDecoder::SampleRate() const { return m_state->stream.sample_rate; }
    uint32_t WmaStreamDecoder::Channels() const { return m_state->stream.channels; }

    bool WmaStreamDecoder::Open(AsfAudioStream stream, std::string& error)
    {
        State& s = *m_state;
        avcodec_free_context(&s.ctx);
        s.stream = std::move(stream);
        s.object = s.offset = 0;
        s.flushed = s.grows = false;
        AVCodecID id = AV_CODEC_ID_NONE;
        if (s.stream.format_tag == 0x0161)
            id = AV_CODEC_ID_WMAV2;
        else if (s.stream.format_tag == 0x0162)
            id = AV_CODEC_ID_WMAPRO;
        const AVCodec* codec = id != AV_CODEC_ID_NONE ? avcodec_find_decoder(id) : nullptr;
        if (codec == nullptr)
        {
            char text[64];
            snprintf(text, sizeof(text), "no decoder for format tag 0x%04X", s.stream.format_tag);
            error = text;
            return false;
        }
        if (s.stream.block_align == 0 || s.stream.channels == 0 || s.stream.sample_rate == 0)
        {
            error = "the stream has no block size, channels or rate";
            return false;
        }
        s.ctx = avcodec_alloc_context3(codec);
        if (s.packet == nullptr)
            s.packet = av_packet_alloc();
        if (s.frame == nullptr)
            s.frame = av_frame_alloc();
        if (s.ctx == nullptr || s.packet == nullptr || s.frame == nullptr)
        {
            error = "out of memory";
            return false;
        }
        s.ctx->sample_rate = int(s.stream.sample_rate);
        av_channel_layout_default(&s.ctx->ch_layout, s.stream.channels);
        s.ctx->bit_rate = int64_t(s.stream.bytes_per_second) * 8;
        s.ctx->block_align = s.stream.block_align;
        s.ctx->bits_per_coded_sample = s.stream.bits_per_sample;
        if (!s.stream.extradata.empty())
        {
            s.ctx->extradata = static_cast<uint8_t*>(av_mallocz(s.stream.extradata.size() + AV_INPUT_BUFFER_PADDING_SIZE));
            if (s.ctx->extradata == nullptr)
            {
                error = "out of memory";
                return false;
            }
            std::memcpy(s.ctx->extradata, s.stream.extradata.data(), s.stream.extradata.size());
            s.ctx->extradata_size = int(s.stream.extradata.size());
        }
        if (const int r = avcodec_open2(s.ctx, codec, nullptr); r < 0)
        {
            char text[64];
            snprintf(text, sizeof(text), "avcodec_open2 failed (%d)", r);
            error = text;
            return false;
        }
        s.block.assign(size_t(s.stream.block_align) + AV_INPUT_BUFFER_PADDING_SIZE, 0);
        return true;
    }

    void WmaStreamDecoder::Add(std::vector<uint8_t> object)
    {
        State& s = *m_state;
        s.stream.objects.erase(s.stream.objects.begin(), s.stream.objects.begin() + std::ptrdiff_t(s.object));
        s.object = 0;
        s.stream.objects.push_back(std::move(object));
        s.grows = true;
    }

    bool WmaStreamDecoder::DecodeNext(std::vector<float>& out)
    {
        State& s = *m_state;
        if (s.ctx == nullptr)
            return false;
        const size_t align = s.stream.block_align;
        while (s.object < s.stream.objects.size())
        {
            const std::vector<uint8_t>& o = s.stream.objects[s.object];
            if (s.offset + align > o.size())
            {
                s.object++, s.offset = 0; // a partial block at an object's end is padding
                continue;
            }
            std::memcpy(s.block.data(), o.data() + s.offset, align);
            std::memset(s.block.data() + align, 0, AV_INPUT_BUFFER_PADDING_SIZE);
            s.offset += align;
            av_packet_unref(s.packet);
            s.packet->data = s.block.data();
            s.packet->size = int(align);
            if (const int r = avcodec_send_packet(s.ctx, s.packet); r < 0 && r != AVERROR(EAGAIN) && !s.warned)
            {
                s.warned = true;
                LOG_AUDIO(WARN, "WMA: the decoder rejected a packet (%d); skipped", r);
            }
            s.Drain(out);
            return true;
        }
        if (!s.flushed && !s.grows)
        {
            s.flushed = true;
            avcodec_send_packet(s.ctx, nullptr);
            s.Drain(out);
            return true;
        }
        return false;
    }
}
