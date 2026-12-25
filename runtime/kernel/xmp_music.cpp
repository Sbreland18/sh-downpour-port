#include "xmp_music.h"

#include "asf_reader.h"
#include "audio_sink.h"
#include "log.h"
#include "vfs.h"
#include "wma_stream.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

namespace Kernel::XmpMusic
{
    namespace
    {
        constexpr size_t kQueueFrames = Kernel::kAudioSampleRate / 2; // half a second of stereo frames

        struct State
        {
            std::mutex mutex;
            std::condition_variable wake;
            std::vector<std::string> songs;
            size_t current = 0;
            uint64_t generation = 0; // bumped by Play / Stop / Skip: the decoder drops its song
            bool playing = false, paused = false, thread_started = false;
            float volume = 1.0f;
            std::deque<float> queue; // 48 kHz stereo, interleaved
            std::set<std::string> failed; // songs that could not be decoded (logged once)
        };

        std::shared_ptr<State> GetState()
        {
            static const std::shared_ptr<State> state = std::make_shared<State>();
            return state;
        }

        bool LoadSong(const std::string& guest, Audio::WmaStreamDecoder& decoder, std::string& error)
        {
            std::filesystem::path host;
            if (!Vfs::Resolve(guest, host))
            {
                error = "the path does not resolve";
                return false;
            }
            std::ifstream in(host, std::ios::binary);
            if (!in)
            {
                error = "the file does not open";
                return false;
            }
            std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            Audio::AsfAudioStream stream;
            if (!Audio::ReadAsfAudio(file, stream, error))
                return false;
            LOG_AUDIO(INFO, "XMP music: %s: format 0x%04X, %u Hz, %u channels, %u bytes/s, %zu media objects", guest.c_str(),
                      stream.format_tag, stream.sample_rate, stream.channels, stream.bytes_per_second, stream.objects.size());
            return decoder.Open(std::move(stream), error);
        }

        void DecoderThread(std::shared_ptr<State> s)
        {
            std::vector<float> decoded;
            for (;;)
            {
                std::string song;
                uint64_t generation = 0;
                {
                    std::unique_lock lock(s->mutex);
                    s->wake.wait(lock, [&] { return s->playing && !s->songs.empty(); });
                    song = s->songs[s->current % s->songs.size()];
                    generation = s->generation;
                    if (s->failed.size() >= s->songs.size())
                    {
                        s->playing = false; // nothing in the playlist decodes
                        continue;
                    }
                    if (s->failed.count(song) != 0)
                    {
                        s->current = (s->current + 1) % s->songs.size();
                        continue;
                    }
                }
                Audio::WmaStreamDecoder decoder;
                std::string error;
                if (!LoadSong(song, decoder, error))
                {
                    LOG_AUDIO(WARN, "XMP music: %s is not played: %s", song.c_str(), error.c_str());
                    std::lock_guard lock(s->mutex);
                    s->failed.insert(song);
                    if (s->generation == generation)
                        s->current = (s->current + 1) % s->songs.size();
                    continue;
                }
                const double step = double(decoder.SampleRate()) / double(Kernel::kAudioSampleRate);
                const uint32_t channels = decoder.Channels();
                double position = 0; // in source frames, into `decoded`
                bool cancelled = false;
                while (!cancelled)
                {
                    decoded.erase(decoded.begin(), decoded.begin() + std::min(decoded.size(), size_t(position) * channels));
                    position -= std::floor(position);
                    if (!decoder.DecodeNext(decoded))
                        break;
                    const size_t frames = decoded.size() / channels;
                    std::vector<float> out;
                    for (; position + 1 < double(frames); position += step)
                    {
                        const size_t i = size_t(position);
                        const float t = float(position - double(i));
                        const float* a = decoded.data() + i * channels;
                        const float* b = a + channels;
                        const float l = a[0] + (b[0] - a[0]) * t;
                        const float r = channels > 1 ? a[1] + (b[1] - a[1]) * t : l;
                        out.push_back(l);
                        out.push_back(r);
                    }
                    std::unique_lock lock(s->mutex);
                    s->wake.wait(lock, [&] { return s->generation != generation || s->queue.size() < kQueueFrames * 2; });
                    if (s->generation != generation)
                    {
                        cancelled = true;
                        break;
                    }
                    s->queue.insert(s->queue.end(), out.begin(), out.end());
                }
                std::lock_guard lock(s->mutex);
                if (!cancelled && s->generation == generation)
                    s->current = (s->current + 1) % s->songs.size(); // the playlist repeats
                decoded.clear();
            }
        }

        // Callers hold the mutex.
        void Restart(State& s)
        {
            s.generation++;
            s.queue.clear();
            if (!s.thread_started)
            {
                s.thread_started = true;
                std::thread(DecoderThread, GetState()).detach(); // lives with the process
            }
            s.wake.notify_all();
        }
    }

    void Play(std::vector<std::string> songs, size_t first)
    {
        auto s = GetState();
        std::lock_guard lock(s->mutex);
        s->songs = std::move(songs);
        s->current = s->songs.empty() ? 0 : first % s->songs.size();
        s->playing = !s->songs.empty();
        s->paused = false;
        s->failed.clear();
        Restart(*s);
    }

    void Stop()
    {
        auto s = GetState();
        std::lock_guard lock(s->mutex);
        if (!s->playing)
            return;
        s->playing = false;
        Restart(*s);
    }

    void SetPaused(bool paused)
    {
        auto s = GetState();
        std::lock_guard lock(s->mutex);
        s->paused = paused;
    }

    void Skip(int delta)
    {
        auto s = GetState();
        std::lock_guard lock(s->mutex);
        if (!s->playing || s->songs.empty())
            return;
        const size_t n = s->songs.size();
        s->current = (s->current + n + size_t((delta % int(n) + int(n)) % int(n))) % n;
        s->paused = false;
        Restart(*s);
    }

    void SetVolume(float volume)
    {
        auto s = GetState();
        std::lock_guard lock(s->mutex);
        s->volume = std::clamp(volume, 0.0f, 1.0f);
    }

    void MixInto(float* frame)
    {
        auto s = GetState();
        std::lock_guard lock(s->mutex);
        if (!s->playing || s->paused || s->queue.empty())
            return;
        const size_t frames = std::min<size_t>(Kernel::kAudioFrameSamples, s->queue.size() / 2);
        for (size_t i = 0; i < frames; i++)
        {
            frame[i * Kernel::kAudioFrameChannels + 0] += s->queue[2 * i] * s->volume;
            frame[i * Kernel::kAudioFrameChannels + 1] += s->queue[2 * i + 1] * s->volume;
        }
        s->queue.erase(s->queue.begin(), s->queue.begin() + ptrdiff_t(frames * 2));
        s->wake.notify_all();
    }
}
