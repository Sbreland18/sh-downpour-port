// See sound_effects.h.

#include "sound_effects.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Native
{
    void ToneBand::Set(float tone, float gain, float octaves)
    {
        tone = std::clamp(tone, 20.0f, 20000.0f), gain = std::clamp(gain, 0.126f, 7.94f), octaves = std::clamp(octaves, 0.1f, 2.0f);
        const double w = 2 * std::numbers::pi * tone / kHeardRate, a = std::sqrt(double(gain));
        const double wide = std::sin(w) * std::sinh(std::numbers::ln2 / 2 * octaves * w / std::sin(w)), all = 1 + wide / a;
        m_in0 = float((1 + wide * a) / all), m_in1 = m_out1 = float(-2 * std::cos(w) / all), m_in2 = float((1 - wide * a) / all), m_out2 = float((1 - wide / a) / all);
    }

    float ToneBand::Next(float in, size_t speaker)
    {
        Past& p = m_past[speaker];
        const float out = m_in0 * in + p.one;
        p.one = m_in1 * in - m_out1 * out + p.two;
        p.two = m_in2 * in - m_out2 * out;
        return out;
    }

    void ToneBands::Set(const Equaliser& equaliser)
    {
        const std::array<float, 7>& s = equaliser.settings;
        if (s == m_set)
            return;
        m_set = s;
        m_bands[0].Set(s[5], s[6], 1.0f);
        m_bands[1].Set(s[2], s[4], s[3]);
        m_bands[2].Set(s[0], s[1], 1.0f);
    }

    void ToneBands::Change(float* moments, size_t count)
    {
        for (size_t i = 0; i < count; i++)
            for (size_t speaker = 0; speaker < 6; speaker++)
                for (ToneBand& band : m_bands)
                {
                    float& one = moments[i * 6 + speaker];
                    one = band.Next(one, speaker);
                }
    }

    namespace
    {
        // Lengths without a common divisor, so that the echoes never fall together
        constexpr std::array<size_t, 8> kLengths{ 1433, 1601, 1867, 2053, 2251, 2399, 2617, 2833 };
        constexpr std::array<std::array<size_t, 3>, 2> kSpread{ { { 142, 107, 379 }, { 151, 113, 397 } } };
        constexpr size_t kCame = 1u << 15;
        struct Wall
        {
            float when, left, right; // a part of the time until the late echo; how loud
        };
        constexpr std::array<Wall, 6> kWalls{ { { 0.0f, 0.55f, 0.25f }, { 0.17f, 0.2f, 0.5f }, { 0.34f, 0.45f, 0.3f }, { 0.52f, 0.25f, 0.42f }, { 0.73f, 0.36f, 0.2f }, { 0.94f, 0.18f, 0.33f } } };
        constexpr float kHighTone = 2000.0f; // from which on a tone is a high one; 829FA4F8 tells it to XAudio2

        // For `y = (1 - p) * x + p * y`, which leaves `gain` of the high tones
        float DarkeningOf(float gain)
        {
            gain = std::clamp(gain, 0.001f, 1.0f);
            if (gain > 0.9999f)
                return 0;
            const double g = double(gain) * gain, c = std::cos(2 * std::numbers::pi * kHighTone / kHeardRate), b = (1 - g * c) / (1 - g);
            return float(b - std::sqrt(b * b - 1));
        }
    }

    Room::Room()
    {
        for (size_t side = 0; side < 2; side++)
        {
            m_came[side].resize(kCame);
            for (size_t i = 0; i < 3; i++)
                m_spread[side][i].held.resize(kSpread[side][i]);
        }
        for (size_t i = 0; i < kLines; i++)
            m_lines[i].held.resize(kLengths[i]);
        m_set.time = -1;
    }

    void Room::Set(const Echo& echo)
    {
        if (echo.settings == m_set.settings && m_set.time >= 0)
            return;
        const bool first = m_set.time < 0;
        m_set.settings = echo.settings, m_set.time = 0;
        const auto& s = echo.settings;
        m_room = std::clamp(s[Echo::Volume] * s[Echo::Gain], 0.0f, 1.0f);
        m_room_dark = DarkeningOf(std::min(s[Echo::TrebleGain], 0.9495f)); // -0.45 dB
        m_diffusion = std::clamp(s[Echo::Diffusion], 0.0f, 1.0f) * 0.7f;
        const float seconds = std::clamp(s[Echo::Seconds], 0.1f, 20.0f), high = std::clamp(seconds * s[Echo::TrebleSeconds], 0.1f, 20.0f);
        double energy = 0;
        for (size_t i = 0; i < kLines; i++)
        {
            const float way = float(kLengths[i]) / kHeardRate;
            m_keeps[i] = std::pow(10.0f, -3 * way / seconds);
            m_dark[i] = DarkeningOf(std::min(1.0f, std::pow(10.0f, -3 * way / high) / m_keeps[i]));
            energy += double(m_keeps[i]) * m_keeps[i] / kLines;
        }
        // So that all of the echo together is as loud as is asked for, however long it takes
        m_late = std::clamp(s[Echo::LateGain], 0.0f, 10.0f) * float(std::sqrt((1 - energy) * 2));
        m_first = std::clamp(s[Echo::FirstGain], 0.0f, 3.1623f);
        m_first_to = std::clamp(s[Echo::FirstDelay], 0.0f, 0.3f) * kHeardRate;
        m_late_to = std::clamp(s[Echo::LateDelay], 0.0f, 0.1f) * kHeardRate;
        if (first)
            m_first_at = m_first_to, m_late_at = m_late_to;
    }

    float Room::From(size_t side, double ago) const
    {
        const size_t whole = size_t(ago);
        const float part = float(ago - double(whole)), one = m_came[side][(m_now - whole) & (kCame - 1)], two = m_came[side][(m_now - whole - 1) & (kCame - 1)];
        return one + (two - one) * part;
    }

    void Room::Next(const float* in, float* out, size_t count)
    {
        for (size_t i = 0; i < count; i++, in += 2, out += 2)
        {
            const bool silent = in[0] == 0 && in[1] == 0;
            if (silent && m_quiet > kCame + size_t(kHeardRate) / 2)
            {
                out[0] = out[1] = 0;
                continue;
            }
            m_now++;
            for (size_t side = 0; side < 2; side++)
            {
                m_soft[side] = in[side] * m_room + (m_soft[side] - in[side] * m_room) * m_room_dark;
                m_came[side][m_now & (kCame - 1)] = m_soft[side];
            }
            // The distance to the walls changes slowly, or it would crackle
            m_first_at += std::clamp(m_first_to - m_first_at, -0.05, 0.05), m_late_at += std::clamp(m_late_to - m_late_at, -0.05, 0.05);
            std::array<float, 2> heard{}, late{};
            for (const Wall& wall : kWalls)
            {
                const double ago = m_first_at + wall.when * m_late_at;
                heard[0] += From(0, ago) * wall.left + From(1, ago) * wall.right * 0.5f;
                heard[1] += From(1, ago) * wall.left + From(0, ago) * wall.right * 0.5f;
            }
            for (size_t side = 0; side < 2; side++)
            {
                heard[side] *= m_first;
                float one = From(side, m_first_at + m_late_at);
                for (Line& piece : m_spread[side])
                {
                    const float old = piece.Oldest(), now = one - m_diffusion * old;
                    piece.Put(now), one = old + m_diffusion * now;
                }
                late[side] = one;
            }
            std::array<float, kLines> back;
            for (size_t k = 0; k < kLines; k++)
            {
                const float old = m_lines[k].Oldest() * m_keeps[k];
                back[k] = m_lasts[k] = old + (m_lasts[k] - old) * m_dark[k];
            }
            for (size_t k = 0; k < kLines; k += 2)
                heard[0] += back[k] * (k & 2 ? -0.5f : 0.5f) * m_late, heard[1] += back[k + 1] * (k & 2 ? -0.5f : 0.5f) * m_late;
            // Every line goes into all others, and nothing is lost by it
            for (size_t step = 1; step < kLines; step *= 2)
                for (size_t k = 0; k < kLines; k++)
                    if (!(k & step))
                    {
                        const float a = back[k], b = back[k + step];
                        back[k] = (a + b) * 0.70710678f, back[k + step] = (a - b) * 0.70710678f;
                    }
            for (size_t k = 0; k < kLines; k++)
                m_lines[k].Put(back[k] + late[k & 1] * (k & 2 ? -0.5f : 0.5f));
            out[0] = heard[0], out[1] = heard[1];
            const bool loud = !silent || std::abs(heard[0]) + std::abs(heard[1]) > 1e-6f;
            m_quiet = loud ? 0 : m_quiet + 1;
            if (m_quiet == kCame + size_t(kHeardRate) / 2 + 1) // what is left would only cost time
            {
                for (Line& line : m_lines)
                    std::ranges::fill(line.held, 0.0f);
                m_lasts = {};
            }
        }
    }
}
