#include "sdl_output.h"

#include "log.h"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_timer.h>

#include <chrono>
#include <thread>

namespace Audio
{
    namespace
    {
        constexpr int kFrameBytes = int(Kernel::kAudioFrameChannels * Kernel::kAudioFrameSamples * sizeof(float));
        // At most as many frames queued as the XAudio2 output's ring holds.
        constexpr uint32_t kMaxQueuedFrames = 32;
    }

    SdlOutput::~SdlOutput()
    {
        if (m_stream != nullptr)
            SDL_DestroyAudioStream(m_stream);
        if (m_subsystem)
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        if (m_submitted != 0)
            LOG_AUDIO(INFO, "SDL audio output: %llu frames played, %llu dropped (queue full)",
                      static_cast<unsigned long long>(m_submitted), static_cast<unsigned long long>(m_dropped));
    }

    bool SdlOutput::Init()
    {
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        {
            LOG_AUDIO(ERROR, "SDL audio init failed (%s): no audio output", SDL_GetError());
            return false;
        }
        m_subsystem = true;
        SDL_AudioSpec spec{};
        spec.format = SDL_AUDIO_F32;
        spec.channels = int(Kernel::kAudioFrameChannels);
        spec.freq = int(Kernel::kAudioSampleRate);
        m_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (m_stream == nullptr)
        {
            LOG_AUDIO(ERROR, "SDL_OpenAudioDeviceStream failed (%s): no audio device?", SDL_GetError());
            return false;
        }
        SDL_ResumeAudioStreamDevice(m_stream);
        SDL_AudioSpec device{};
        int device_frames = 0;
        SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(m_stream), &device, &device_frames);
        LOG_AUDIO(INFO, "SDL audio output (%s): 5.1 float 48 kHz stream -> device %d channels at %d Hz",
                  SDL_GetCurrentAudioDriver(), device.channels, device.freq);
        return true;
    }

    uint32_t SdlOutput::Queued() const
    {
        const int bytes = SDL_GetAudioStreamQueued(m_stream);
        return bytes > 0 ? uint32_t((bytes + kFrameBytes - 1) / kFrameBytes) : 0;
    }

    uint32_t SdlOutput::WaitForSpace(uint32_t max_queued, uint32_t timeout_ms)
    {
        if (m_stream == nullptr)
            return 0;
        // SDL has no "buffer played" callback to wait on: poll at 1 ms (a frame is 5.3 ms).
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        uint32_t queued = Queued();
        while (queued >= max_queued && std::chrono::steady_clock::now() < deadline)
        {
            SDL_Delay(1);
            queued = Queued();
        }
        return queued;
    }

    void SdlOutput::Submit(const float* interleaved)
    {
        if (m_stream == nullptr)
            return;
        if (Queued() >= kMaxQueuedFrames)
        {
            ++m_dropped;
            return;
        }
        if (!SDL_PutAudioStreamData(m_stream, interleaved, kFrameBytes))
        {
            LOG_AUDIO(ERROR, "SDL_PutAudioStreamData failed (%s)", SDL_GetError());
            return;
        }
        ++m_submitted;
    }
}
