// Unit test for the dynamic-range presets (dynamic_range.h): pass-through, compression of loud
// and lift of quiet material, the LFE cut, the peak ceiling, and the master gain ramp.

#include "dynamic_range.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace
{
    constexpr uint32_t kChannels = 6;
    constexpr uint32_t kFrames = 256;
    constexpr int kLfe = 3;
    int g_failures = 0;

    void Check(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    // `blocks` frames of a 1 kHz sine at `amplitude` on every channel; returns the output peak
    // of the last block on channel 0 and on the LFE channel.
    struct Peaks
    {
        float main = 0, lfe = 0;
    };
    Peaks Run(Audio::DynamicRangeProcessor& p, float amplitude, int blocks, float gain = 1.0f)
    {
        std::vector<float> buffer(size_t(kFrames) * kChannels);
        Peaks peaks;
        uint64_t n = 0;
        for (int b = 0; b < blocks; b++)
        {
            for (uint32_t f = 0; f < kFrames; f++, n++)
                for (uint32_t c = 0; c < kChannels; c++)
                    buffer[size_t(f) * kChannels + c] = amplitude * std::sin(6.2831853f * 1000.0f * float(n) / 48000.0f);
            p.Process(buffer.data(), kFrames, kChannels, kLfe, gain);
            peaks = {};
            for (uint32_t f = 0; f < kFrames; f++)
            {
                peaks.main = std::max(peaks.main, std::fabs(buffer[size_t(f) * kChannels]));
                peaks.lfe = std::max(peaks.lfe, std::fabs(buffer[size_t(f) * kChannels + kLfe]));
            }
        }
        return peaks;
    }

    bool Near(float a, float b, float tolerance)
    {
        return std::fabs(a - b) <= tolerance;
    }
}

int main()
{
    using Audio::DynamicRange;
    {
        Audio::DynamicRangeProcessor p(DynamicRange::HomeTheater);
        const Peaks loud = Run(p, 0.9f, 20);
        Check(Near(loud.main, 0.9f, 0.01f) && Near(loud.lfe, 0.9f, 0.01f), "home_theater passes the mix unchanged");
        const Peaks half = Run(p, 0.9f, 2, 0.5f);
        Check(Near(half.main, 0.45f, 0.01f), "home_theater applies the master gain");
    }
    {
        Audio::DynamicRangeProcessor loud_p(DynamicRange::Night), quiet_p(DynamicRange::Night);
        const Peaks loud = Run(loud_p, 0.9f, 200);  // about -1 dBFS
        const Peaks quiet = Run(quiet_p, 0.01f, 200); // -40 dBFS, below the threshold
        Check(loud.main < 0.5f, "night compresses loud material");
        Check(quiet.main > 0.025f, "night lifts quiet material (+10 dB make-up)");
        Check(loud.main / quiet.main < 0.9f / 0.01f / 4.0f, "night narrows the loud/quiet ratio at least 4x");
        Check(Near(quiet.lfe, quiet.main * 0.5f, quiet.main * 0.05f), "night halves the LFE channel");
    }
    {
        Audio::DynamicRangeProcessor p(DynamicRange::Headphones);
        const Peaks quiet = Run(p, 0.05f, 200); // -26 dBFS: below the -20 dBFS threshold
        Check(Near(quiet.main, 0.05f * 1.585f, 0.005f), "headphones applies +4 dB make-up below the threshold");
        float worst = 0;
        Audio::DynamicRangeProcessor transient(DynamicRange::Headphones);
        Run(transient, 0.001f, 100);                           // settle on near-silence
        worst = Run(transient, 1.0f, 1).main;                  // then a full-scale step
        Check(worst <= 0.9801f, "peak limiter holds the ceiling on a sudden full-scale step");
    }
    {
        Audio::DynamicRangeProcessor p(DynamicRange::HomeTheater);
        std::vector<float> buffer(size_t(kFrames) * kChannels, 1.0f);
        p.Process(buffer.data(), kFrames, kChannels, kLfe, 1.0f);
        std::fill(buffer.begin(), buffer.end(), 1.0f);
        p.Process(buffer.data(), kFrames, kChannels, kLfe, 0.0f); // mute: ramps down over the block
        Check(buffer[0] > 0.99f && buffer[size_t(kFrames - 1) * kChannels] == 0.0f &&
                  buffer[size_t(kFrames / 2) * kChannels] > 0.4f && buffer[size_t(kFrames / 2) * kChannels] < 0.6f,
              "gain changes ramp over one block");
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
