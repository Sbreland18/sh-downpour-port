#include "film_stream.h"

#include "asf_reader.h"
#include "log.h"
#include "wma_stream.h"

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavutil/mem.h>
}

#include <cstring>
#include <deque>
#include <utility>

namespace Audio
{
    namespace
    {
        constexpr uint32_t kWmv3 = 0x33564D57; // "WMV3"
    }

    struct FilmStream::State
    {
        AsfFile file;
        uint8_t pictures_from = 0, sound_from = 0; // the streams' numbers
        bool has_sound = false, sound_begun = false, file_ended = false, pictures_ended = false, warned = false;
        std::deque<AsfObject> pictures; // that nobody has asked for yet
        std::deque<std::vector<uint8_t>> sounds;
        WmaStreamDecoder sound;
        AVCodecContext* ctx = nullptr;
        AVPacket* packet = nullptr;
        AVFrame* frame = nullptr;

        ~State()
        {
            avcodec_free_context(&ctx);
            av_packet_free(&packet);
            av_frame_free(&frame);
        }

        bool ReadOn()
        {
            AsfObject one;
            if (file_ended || !file.Next(one))
                return file_ended = true, false;
            if (one.stream == pictures_from)
                pictures.push_back(std::move(one));
            else if (has_sound && one.stream == sound_from)
                sounds.push_back(std::move(one.data));
            return true;
        }

        void Send()
        {
            while (pictures.empty() && ReadOn()) {}
            if (pictures.empty())
            {
                pictures_ended = true;
                avcodec_send_packet(ctx, nullptr); // gives what it has held back
                return;
            }
            const AsfObject one = std::move(pictures.front());
            pictures.pop_front();
            if (one.data.empty())
                return; // the one before stays
            if (av_new_packet(packet, int(one.data.size())) < 0)
                return;
            std::memcpy(packet->data, one.data.data(), one.data.size());
            packet->pts = one.time;
            packet->flags = one.key ? AV_PKT_FLAG_KEY : 0;
            if (const int r = avcodec_send_packet(ctx, packet); r < 0 && !std::exchange(warned, true))
                LOG_AUDIO(WARN, "film: the decoder rejected a picture (%d); skipped", r);
            av_packet_unref(packet);
        }
    };

    FilmStream::FilmStream() = default;
    FilmStream::~FilmStream() = default;

    uint32_t FilmStream::SampleRate() const { return m_state && m_state->has_sound ? m_state->sound.SampleRate() : 0; }
    uint32_t FilmStream::Channels() const { return m_state && m_state->has_sound ? m_state->sound.Channels() : 0; }

    bool FilmStream::Open(const std::filesystem::path& path, std::string& error)
    {
        m_state = nullptr;
        auto state = std::make_unique<State>();
        State& s = *state;
        if (!s.file.Open(path, error))
            return false;
        const AsfVideoStream* const video = s.file.Video();
        const AVCodec* const codec = video != nullptr && video->codec == kWmv3 ? avcodec_find_decoder(AV_CODEC_ID_WMV3) : nullptr;
        if (codec == nullptr)
        {
            error = video != nullptr ? "no decoder for its pictures" : "no pictures";
            return false;
        }
        s.pictures_from = video->stream_number;
        s.ctx = avcodec_alloc_context3(codec);
        s.packet = av_packet_alloc();
        s.frame = av_frame_alloc();
        if (s.ctx == nullptr || s.packet == nullptr || s.frame == nullptr)
        {
            error = "out of memory";
            return false;
        }
        s.ctx->width = s.ctx->coded_width = int(video->width);
        s.ctx->height = s.ctx->coded_height = int(video->height);
        s.ctx->codec_tag = video->codec;
        s.ctx->pkt_timebase = { 1, 1000 };
        s.ctx->extradata = static_cast<uint8_t*>(av_mallocz(video->extradata.size() + AV_INPUT_BUFFER_PADDING_SIZE));
        if (s.ctx->extradata == nullptr)
        {
            error = "out of memory";
            return false;
        }
        if (!video->extradata.empty())
            std::memcpy(s.ctx->extradata, video->extradata.data(), video->extradata.size());
        s.ctx->extradata_size = int(video->extradata.size());
        if (avcodec_open2(s.ctx, codec, nullptr) < 0)
        {
            error = "the decoder does not take its pictures";
            return false;
        }
        if (const AsfAudioStream* const audio = s.file.Audio())
        {
            std::string why;
            s.sound_from = audio->stream_number;
            s.has_sound = s.sound.Open(*audio, why);
            if (!s.has_sound)
                LOG_AUDIO(WARN, "film: without sound: %s", why.c_str());
        }
        m_state = std::move(state);
        return true;
    }

    bool FilmStream::NextPicture(FilmPicture& out)
    {
        if (!m_state)
            return false;
        State& s = *m_state;
        for (;;)
        {
            const int r = avcodec_receive_frame(s.ctx, s.frame); // lets go of the one before
            if (r == 0 && s.frame->format == AV_PIX_FMT_YUV420P)
                break;
            if (r != 0 && s.pictures_ended)
                return false;
            if (r != 0)
                s.Send();
        }
        out.width = uint32_t(s.frame->width), out.height = uint32_t(s.frame->height);
        for (int i = 0; i < 3; i++)
            out.planes[i] = s.frame->data[i], out.strides[i] = uint32_t(s.frame->linesize[i]);
        out.seconds = double(s.frame->best_effort_timestamp) / 1000;
        return true;
    }

    bool FilmStream::NextSound(std::vector<float>& out)
    {
        if (!m_state || !m_state->has_sound)
            return false;
        State& s = *m_state;
        while (!s.sound_begun || !s.sound.DecodeNext(out))
        {
            while (s.sounds.empty() && s.ReadOn()) {}
            if (s.sounds.empty())
                return false;
            s.sound.Add(std::move(s.sounds.front()));
            s.sounds.pop_front();
            s.sound_begun = true;
        }
        return true;
    }
}
