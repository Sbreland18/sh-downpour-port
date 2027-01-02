// See sound_output.h.

#include "sound_output.h"

#include "host_audio.h"
#include "xma_codec.h"

#include <algorithm>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

namespace Native
{
    namespace
    {
        class XmaReader final : public FrameReader
        {
        public:
            explicit XmaReader(uint32_t channels) : m_numbers(size_t(SoundData::kFrame) * channels * 2) {}
            bool Prepare(uint32_t rate, uint32_t channels) { return m_decoder.Prepare(rate, channels); }
            void Read(const SoundData::FrameBits& frame, uint32_t bits, std::span<float> to) override
            {
                m_decoder.Decode(frame.data(), 0, bits, m_numbers.data()); // silence if it can't
                for (size_t i = 0; i < to.size(); i++)
                    to[i] = float(int16_t(uint16_t(m_numbers[i * 2] << 8 | m_numbers[i * 2 + 1]))) / 32768.0f;
            }

        private:
            Audio::XmaFrameDecoder m_decoder;
            std::vector<uint8_t> m_numbers;
        };
        static_assert(SoundData::kFrame == Audio::kXmaSamplesPerFrame);
        static_assert(Mixer::kSpeakers == Kernel::kAudioFrameChannels && Mixer::kBlock == Kernel::kAudioFrameSamples && kHeardRate == Kernel::kAudioSampleRate);
    }

    std::unique_ptr<FrameReader> MakeFrameReader(uint32_t rate, uint32_t channels)
    {
        // The console's decoder knows four rates, and a file counts as one of the next higher. 82D4F520: cmplwi cr6,r11,24000 / cmplwi cr6,r11,32000 / 44100
        rate = rate <= 24000 ? 24000 : rate <= 32000 ? 32000 : rate <= 44100 ? 44100 : 48000;
        auto reader = std::make_unique<XmaReader>(channels);
        return reader->Prepare(rate, channels) ? std::move(reader) : nullptr;
    }

    struct SoundOutput::Parts
    {
        Audio::HostAudio out;
        bool works = false;
        std::atomic<bool> ends{ false }, rests{ false };
        std::thread fetches;
    };

    SoundOutput::SoundOutput(Mixer& from, const std::filesystem::path& settings, bool muted) : m_parts(std::make_unique<Parts>())
    {
        const std::string path = settings.string();
        Parts& p = *m_parts;
        p.works = p.out.Init(Audio::LoadSettings(path), muted, path);
        if (!p.works)
            return;
        p.fetches = std::thread([&p, &from] {
            constexpr uint32_t kWaiting = 4; // blocks, 21 ms
            std::vector<float> block(Mixer::kBlock * Mixer::kSpeakers);
            while (!p.ends)
                if (p.out.WaitForSpace(kWaiting, 50) < kWaiting)
                {
                    if (p.rests)
                        std::fill(block.begin(), block.end(), 0.0f);
                    else
                        from.Render(block.data(), Mixer::kBlock);
                    p.out.Submit(block.data());
                }
        });
    }

    SoundOutput::~SoundOutput()
    {
        m_parts->ends = true;
        if (m_parts->fetches.joinable())
            m_parts->fetches.join();
    }

    void SoundOutput::Rest(bool rests) { m_parts->rests = rests; }
    Port::SettingsOwner& SoundOutput::Settings() { return m_parts->out; }
    bool SoundOutput::Works() const { return m_parts->works; }
    void SoundOutput::SetFocused(bool focused) { m_parts->out.SetFocused(focused); }
}
