// See sound_record.h.

#include "sound_record.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <fstream>

namespace Native
{
    void SoundRecord::Go(float seconds)
    {
        std::array<float, Mixer::kBlock * Mixer::kSpeakers> block;
        for (m_due += double(seconds) * kHeardRate; m_due >= double(Mixer::kBlock); m_due -= double(Mixer::kBlock))
        {
            m_from.Render(block.data(), Mixer::kBlock);
            float most = 0;
            for (const float one : block)
                most = std::isfinite(one) ? std::max(most, std::abs(one)) : INFINITY;
            m_loudest = std::max(m_loudest, most), m_blocks++, m_heard += most > 1.0e-4f;
            if (m_keeps)
                m_all.insert(m_all.end(), block.begin(), block.end());
        }
    }

    bool SoundRecord::Write(const std::filesystem::path& wav) const
    {
        static_assert(std::endian::native == std::endian::little);
        std::ofstream to(wav, std::ios::binary);
        const auto whole = [&](uint32_t value, int bytes) { to.write(reinterpret_cast<const char*>(&value), bytes); };
        const uint32_t size = uint32_t(m_all.size() * sizeof(float)), step = uint32_t(Mixer::kSpeakers * sizeof(float));
        to.write("RIFF", 4), whole(36 + size, 4), to.write("WAVEfmt ", 8), whole(16, 4), whole(3, 2), whole(uint32_t(Mixer::kSpeakers), 2), whole(kHeardRate, 4), whole(kHeardRate * step, 4), whole(step, 2), whole(32, 2);
        to.write("data", 4), whole(size, 4), to.write(reinterpret_cast<const char*>(m_all.data()), std::streamsize(size));
        return bool(to.flush());
    }
}
