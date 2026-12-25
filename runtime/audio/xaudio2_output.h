#pragma once
// XAudio2 output for the XAudio render driver (Kernel::AudioSink): one 6-channel float
// source voice at 48 kHz (FL, FR, FC, LFE, BL, BR); XAudio2's mastering voice mixes it down
// or up to the device's speaker layout.

#include "audio_sink.h"

#include <memory>

namespace Audio
{
    class XAudio2Output final : public Kernel::AudioSink
    {
    public:
        XAudio2Output();
        ~XAudio2Output() override;
        XAudio2Output(const XAudio2Output&) = delete;
        XAudio2Output& operator=(const XAudio2Output&) = delete;

        // False (logged) if no audio device or XAudio2 is unavailable.
        bool Init();
        // 0.0 - 1.0 master volume (e.g. muted while the window is unfocused).
        void SetVolume(float volume);

        uint32_t WaitForSpace(uint32_t max_queued, uint32_t timeout_ms) override;
        void Submit(const float* interleaved) override;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
