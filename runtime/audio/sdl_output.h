#pragma once
// SDL3 audio output for the XAudio render driver (Kernel::AudioSink), used where XAudio2 is
// not available (Linux, Steam Deck). One 6-channel float stream at 48 kHz (FL, FR, FC, LFE,
// BL, BR, which is SDL's 5.1 order); SDL converts it to the device's layout and rate.

#include "audio_sink.h"

#include <cstdint>

struct SDL_AudioStream;

namespace Audio
{
    class SdlOutput final : public Kernel::AudioSink
    {
    public:
        SdlOutput() = default;
        ~SdlOutput() override;
        SdlOutput(const SdlOutput&) = delete;
        SdlOutput& operator=(const SdlOutput&) = delete;

        // False (logged) if SDL has no audio device.
        bool Init();

        uint32_t WaitForSpace(uint32_t max_queued, uint32_t timeout_ms) override;
        void Submit(const float* interleaved) override;

    private:
        uint32_t Queued() const; // whole render-driver frames still waiting to play
        SDL_AudioStream* m_stream = nullptr;
        bool m_subsystem = false;
        uint64_t m_submitted = 0, m_dropped = 0;
    };
}
