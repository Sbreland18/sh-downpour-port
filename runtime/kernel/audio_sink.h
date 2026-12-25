#pragma once
// Host audio output as the XAudio render-driver imports see it (kernel_audio.cpp). The
// windowed runner installs a sink (runtime/audio: spatial audio or XAudio2); without one (headless runner)
// frames are paced by a timer and dropped.
//
// A render-driver frame is 256 samples of 6 channels at 48 kHz (Xenia
// xaudio2_audio_driver.h: frame_channels_ 6, channel_samples_ 256, 48000 Hz), channel
// order FL, FR, FC, LFE, BL, BR (Xenia apu/conversion.h).

#include <cstdint>

namespace Kernel
{
    constexpr uint32_t kAudioFrameChannels = 6;
    constexpr uint32_t kAudioFrameSamples = 256;
    constexpr uint32_t kAudioSampleRate = 48000;

    class AudioSink
    {
    public:
        virtual ~AudioSink() = default;
        // Called on the render-driver thread. Blocks until fewer than `max_queued` frames
        // are queued (or `timeout_ms` passes); returns the number queued.
        virtual uint32_t WaitForSpace(uint32_t max_queued, uint32_t timeout_ms) = 0;
        // Queue one frame: kAudioFrameSamples interleaved samples of kAudioFrameChannels
        // floats in host byte order.
        virtual void Submit(const float* interleaved) = 0;
    };

    // --check-audio START:SECONDS[:WAV]: measure the render-driver output from START seconds
    // after process start for SECONDS (RMS, peak, the fraction of frames that are not silent),
    // log it, optionally write it to WAV (48 kHz, 6-channel float), and end the process: 0 if
    // the game was heard (see kernel_audio.cpp, AudioCheck), 7 if not. False if malformed.
    bool SetAudioCheck(const char* spec);

    // Install before the title starts; the sink must outlive the guest.
    void SetAudioSink(AudioSink* sink);
}
