// Port interface sounds (see ui_sound.h).
#include "ui_sound.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>

namespace
{
    constexpr double kRate = 48000.0;
    constexpr double kPi = 3.14159265358979323846;

    std::vector<float> MakeAchievementChime()
    {
        const size_t frames = size_t(2.2 * kRate);
        std::vector<double> left(frames), right(frames);
        // A bell note: partials (ratio, level), 4 ms attack, exponential decay.
        auto bell = [&](double start, double freq, double level, double pan) {
            static constexpr double kPartials[][2] = {{1.0, 1.0}, {2.0, 0.35}, {3.01, 0.12}, {4.2, 0.06}};
            const size_t first = size_t(start * kRate);
            for (size_t i = first; i < frames; i++)
            {
                const double t = double(i - first) / kRate;
                const double envelope = std::min(1.0, t / 0.004) * std::exp(-t / 0.9);
                double v = 0;
                for (const auto& p : kPartials)
                    v += p[1] * std::sin(2 * kPi * freq * p[0] * t) * std::exp(-t * (p[0] - 1) * 1.5);
                v *= level * envelope;
                left[i] += v * (1 - pan);
                right[i] += v * pan;
            }
        };
        bell(0.00, 659.25, 1.0, 0.45); // E5
        bell(0.14, 987.77, 0.7, 0.55); // B5
        // Low swell: E3, left and right 3 cents apart, 250 ms rise, 1.2 s decay.
        for (size_t i = 0; i < frames; i++)
        {
            const double t = double(i) / kRate;
            const double envelope = (1 - std::exp(-t / 0.25)) * std::exp(-t / 1.2);
            left[i] += 0.25 * envelope * std::sin(2 * kPi * 164.81 * t);
            right[i] += 0.25 * envelope * std::sin(2 * kPi * 165.10 * t);
        }
        // Two quiet echoes (110 ms on the right, 150 ms on the left, -12 dB).
        std::vector<double> l = left, r = right;
        const size_t d1 = size_t(0.110 * kRate), d2 = size_t(0.150 * kRate);
        for (size_t i = 0; i < frames; i++)
        {
            if (i >= d1)
                right[i] += 0.25 * l[i - d1];
            if (i >= d2)
                left[i] += 0.25 * r[i - d2];
        }
        // Peak -12 dBFS, with a 50 ms fade at the end.
        double peak = 1e-9;
        for (size_t i = 0; i < frames; i++)
            peak = std::max({peak, std::abs(left[i]), std::abs(right[i])});
        const double scale = 0.2512 / peak;
        const size_t fade = size_t(0.05 * kRate);
        std::vector<float> out(frames * 2);
        for (size_t i = 0; i < frames; i++)
        {
            const double tail = i + fade > frames ? double(frames - i) / double(fade) : 1.0;
            out[i * 2] = float(left[i] * scale * tail);
            out[i * 2 + 1] = float(right[i] * scale * tail);
        }
        return out;
    }

    const std::vector<float>& Chime()
    {
        static const std::vector<float> chime = MakeAchievementChime();
        return chime;
    }

    // The next frame of the cue to play; frames past its end mean nothing is playing.
    std::atomic<uint32_t> g_position{UINT32_MAX};
}

namespace Audio::UiSound
{
    const float* CueSamples(Cue cue, uint32_t& frames)
    {
        (void)cue;
        frames = uint32_t(Chime().size() / 2);
        return Chime().data();
    }

    void Play(Cue cue)
    {
        (void)cue;
        (void)Chime(); // made before the render thread needs it
        g_position = 0;
    }

    void MixInto(float* frame, uint32_t samples, uint32_t channels, float gain)
    {
        uint32_t position = g_position.load();
        const std::vector<float>& cue = Chime();
        const uint32_t length = uint32_t(cue.size() / 2);
        if (position >= length || channels < 2)
            return;
        const uint32_t n = std::min(samples, length - position);
        for (uint32_t i = 0; i < n; i++)
        {
            frame[i * channels + 0] += cue[(position + i) * 2] * gain;
            frame[i * channels + 1] += cue[(position + i) * 2 + 1] * gain;
        }
        // A Play since the load restarts the cue rather than being overwritten.
        g_position.compare_exchange_strong(position, position + n);
    }
}
