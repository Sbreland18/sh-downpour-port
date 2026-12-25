#include "dynamic_range.h"

#include <algorithm>
#include <cmath>

namespace Audio
{
    namespace
    {
        constexpr float kSampleRate = 48000.0f;
        constexpr float kLimit = 0.98f; // output peak ceiling after make-up gain

        float Coefficient(float time_ms)
        {
            return std::exp(-1.0f / (time_ms * 0.001f * kSampleRate));
        }
    }

    const char* DynamicRangeName(DynamicRange preset)
    {
        switch (preset)
        {
        case DynamicRange::HomeTheater: return "home_theater";
        case DynamicRange::Headphones: return "headphones";
        case DynamicRange::Night: return "night";
        }
        return "?";
    }

    DynamicRangeProcessor::DynamicRangeProcessor(DynamicRange preset)
    {
        SetPreset(preset);
    }

    void DynamicRangeProcessor::SetPreset(DynamicRange preset)
    {
        m_preset = preset;
        float attack_ms = 10, release_ms = 200;
        switch (preset)
        {
        case DynamicRange::HomeTheater:
            m_threshold_db = 0, m_ratio = 1, m_makeup_db = 0, m_lfe_gain = 1;
            break;
        case DynamicRange::Headphones:
            m_threshold_db = -20, m_ratio = 2, m_makeup_db = 4, m_lfe_gain = 1;
            break;
        case DynamicRange::Night:
            m_threshold_db = -30, m_ratio = 4, m_makeup_db = 10, m_lfe_gain = 0.5f;
            attack_ms = 5, release_ms = 300;
            break;
        }
        m_attack_coef = Coefficient(attack_ms);
        m_release_coef = Coefficient(release_ms);
    }

    void DynamicRangeProcessor::Process(float* samples, uint32_t frames, uint32_t channels, int lfe_channel, float gain)
    {
        const float start_gain = m_last_gain < 0 ? gain : m_last_gain;
        m_last_gain = gain;
        const bool dynamics = m_preset != DynamicRange::HomeTheater;
        const float makeup = std::pow(10.0f, m_makeup_db / 20.0f);
        for (uint32_t f = 0; f < frames; f++)
        {
            float* frame = samples + size_t(f) * channels;
            const float master = start_gain + (gain - start_gain) * float(f + 1) / float(frames);
            float g = master;
            if (dynamics)
            {
                if (lfe_channel >= 0)
                    frame[lfe_channel] *= m_lfe_gain;
                float peak = 0;
                for (uint32_t c = 0; c < channels; c++)
                    peak = std::max(peak, std::fabs(frame[c]));
                const float coef = peak > m_envelope ? m_attack_coef : m_release_coef;
                m_envelope = coef * m_envelope + (1.0f - coef) * peak;
                float reduction_db = 0;
                if (m_envelope > 1e-6f)
                {
                    const float level_db = 20.0f * std::log10(m_envelope);
                    if (level_db > m_threshold_db)
                        reduction_db = (m_threshold_db + (level_db - m_threshold_db) / m_ratio) - level_db;
                }
                g *= std::pow(10.0f, reduction_db / 20.0f) * makeup;
                // Peak limiter: never let the make-up gain push a sample past the ceiling.
                if (peak * g > kLimit)
                    g = kLimit / peak;
            }
            for (uint32_t c = 0; c < channels; c++)
                frame[c] *= g;
        }
    }
}
