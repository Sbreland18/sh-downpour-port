#pragma once
// What the original leaves to XAudio2: the low pass of a voice, the equaliser, and the echo of a room. They are the port's own; the low pass and
// the equaliser follow the formulas that XAudio2's documentation gives, and the echo takes the same numbers (I3DL2) but is another algorithm.

#include "heard_sounds.h"
#include "sound_modes.h"

#include <array>
#include <cstddef>
#include <vector>

namespace Native
{
    constexpr float kHeardRate = 48000.0f; // moments in a second of what the speakers get

    // A low pass that can change while it runs: XAUDIO2_FILTER_PARAMETERS
    struct LowPass
    {
        float low = 0, band = 0;
        float Next(float in, float cutoff, float resonance)
        {
            low = cutoff * band + low;
            const float high = in - low - resonance * band;
            band = cutoff * high + band;
            return low;
        }
    };

    // A band around a tone, which becomes louder or quieter
    class ToneBand
    {
    public:
        void Set(float tone, float gain, float octaves);
        float Next(float in, size_t speaker);

    private:
        float m_in0 = 1, m_in1 = 0, m_in2 = 0, m_out1 = 0, m_out2 = 0;
        struct Past
        {
            float one = 0, two = 0;
        };
        std::array<Past, 6> m_past{};
    };

    // 829FA6A8: the original fills three of its four bands
    class ToneBands
    {
    public:
        void Set(const Equaliser& equaliser);
        void Change(float* moments, size_t count); // of six speakers

    private:
        std::array<ToneBand, 3> m_bands{};
        std::array<float, 7> m_set{};
    };

    // 829FA4F8
    class Room
    {
    public:
        Room();
        void Set(const Echo& echo);
        // What goes in, and what comes out: two numbers for each moment, left and right
        void Next(const float* in, float* out, size_t count);

    private:
        static constexpr size_t kLines = 8;
        struct Line
        {
            std::vector<float> held;
            size_t at = 0;
            float Oldest() const { return held[at]; }
            void Put(float value) { held[at] = value, at = at + 1 == held.size() ? 0 : at + 1; }
        };
        float From(size_t side, double moments_ago) const; // of what came in
        std::array<std::vector<float>, 2> m_came;
        size_t m_now = 0;
        std::array<std::array<Line, 3>, 2> m_spread; // the same sound in many small pieces
        std::array<Line, kLines> m_lines;
        std::array<float, kLines> m_keeps{}, m_dark{}, m_lasts{}; // how much is left after one way through a line, and of its high tones
        std::array<float, 2> m_soft{};                            // the last moment of what goes in, without its high tones
        float m_first = 0, m_late = 0, m_room = 0, m_room_dark = 0, m_diffusion = 0;
        double m_first_at = 0, m_late_at = 0, m_first_to = 0, m_late_to = 0; // moments until it comes
        size_t m_quiet = 1u << 30;                                          // for so many moments nothing was heard
        Echo m_set;
    };
}
