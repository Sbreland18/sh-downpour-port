#pragma once
// Windows spatial audio output (ISpatialAudioClient) for the XAudio render driver
// (Kernel::AudioSink). The title mixes its 3D emitters into a 5.1 bed inside its own render
// driver, so what reaches the host is six channels, not per-emitter positions; each channel is
// sent as a static spatial audio object (FrontLeft, FrontRight, FrontCenter, LowFrequency,
// BackLeft, BackRight). The spatial renderer the user turned on for the device (Windows Sonic
// for Headphones, Dolby Atmos, DTS:X) then places those six speakers in 3D: binaurally on
// headphones, or on height/surround speakers through an Atmos/DTS:X receiver.
//
// A render thread wakes on the stream's event and copies from a sample ring that Submit fills;
// an underrun plays silence. If the stream is invalidated (device change, format turned off)
// it is reopened on the current default device.

#include "audio_sink.h"

#include <memory>

namespace Audio
{
    class SpatialOutput final : public Kernel::AudioSink
    {
    public:
        SpatialOutput();
        ~SpatialOutput() override;
        SpatialOutput(const SpatialOutput&) = delete;
        SpatialOutput& operator=(const SpatialOutput&) = delete;

        // `require_spatial_format`: fail unless a spatial format is on for the default render
        // device (GetMaxDynamicObjectCount() > 0); the "auto" output mode then uses XAudio2.
        // False (logged) when spatial audio is unavailable.
        bool Init(bool require_spatial_format);

        uint32_t WaitForSpace(uint32_t max_queued, uint32_t timeout_ms) override;
        void Submit(const float* interleaved) override;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
