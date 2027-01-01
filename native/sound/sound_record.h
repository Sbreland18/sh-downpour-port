#pragma once
// What the mixer makes of a game that goes on by turns, without speakers.

#include "mixer.h"

#include <filesystem>
#include <vector>

namespace Native
{
    // Fetches as much as a turn is long, and measures it
    class SoundRecord
    {
    public:
        explicit SoundRecord(Mixer& from, bool keeps) : m_from(from), m_keeps(keeps) {}
        void Go(float seconds);
        bool Write(const std::filesystem::path& wav) const; // six channels of floats
        float Loudest() const { return m_loudest; }
        float PartHeard() const { return m_blocks ? float(m_heard) / float(m_blocks) : 0.0f; } // blocks that are not silent

    private:
        Mixer& m_from;
        bool m_keeps;
        double m_due = 0;
        float m_loudest = 0;
        size_t m_blocks = 0, m_heard = 0;
        std::vector<float> m_all;
    };
}
