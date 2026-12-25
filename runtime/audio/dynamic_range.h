#pragma once
// Dynamic-range presets for the title's mixed output (CLAUDE.md §5.2): a feed-forward
// compressor over the 6-channel render-driver frames, linked across channels so the image
// does not shift, with make-up gain and a final peak limiter. Runs on the render-driver
// thread, before the frame is handed to the output backend.
//
// Presets (values are this port's choice, not the title's):
//   home_theater: no processing (the full range of the original mix).
//   headphones:   threshold -20 dBFS, ratio 2:1, +4 dB make-up, attack 10 ms, release 200 ms.
//   night:        threshold -30 dBFS, ratio 4:1, +10 dB make-up, attack 5 ms, release 300 ms,
//                 LFE at half level.

#include <cstdint>

namespace Audio
{
    enum class DynamicRange : uint8_t
    {
        HomeTheater,
        Headphones,
        Night,
    };

    const char* DynamicRangeName(DynamicRange preset);

    class DynamicRangeProcessor
    {
    public:
        explicit DynamicRangeProcessor(DynamicRange preset = DynamicRange::HomeTheater);
        void SetPreset(DynamicRange preset);
        DynamicRange Preset() const
        {
            return m_preset;
        }

        // Processes `frames` interleaved frames of `channels` floats in place. `lfe_channel` is
        // the index of the LFE channel (scaled by the preset), or -1. `gain` is applied after the
        // dynamics (master volume) and ramps from the previous call's value over this block.
        void Process(float* samples, uint32_t frames, uint32_t channels, int lfe_channel, float gain);

    private:
        DynamicRange m_preset;
        float m_threshold_db = 0, m_ratio = 1, m_makeup_db = 0, m_lfe_gain = 1;
        float m_attack_coef = 0, m_release_coef = 0;
        float m_envelope = 0;   // linear peak envelope
        float m_last_gain = -1; // master gain at the end of the previous block (-1: none yet)
    };
}
