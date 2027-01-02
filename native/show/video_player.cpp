#include "video_player.h"

#include "film_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <mutex>

namespace Native
{
    namespace
    {
        // The sound of a video: moments of two channels, taken by the thread of the speakers
        class Track
        {
        public:
            explicit Track(uint32_t rate) : m_step(double(rate) / kHeardRate) {}

            void Add(const std::vector<float>& samples, uint32_t channels)
            {
                const std::lock_guard lock(m_busy);
                for (size_t i = 0; i + channels <= samples.size(); i += channels)
                    m_waiting.push_back({ samples[i], samples[i + (channels > 1 ? 1 : 0)] });
            }
            void Give(std::span<float> moments)
            {
                const std::lock_guard lock(m_busy);
                for (size_t at = 0; !halted && at + Mixer::kSpeakers <= moments.size(); at += Mixer::kSpeakers)
                {
                    if (m_waiting.size() < 4)
                        return;
                    const float t = float(m_part);
                    for (size_t c = 0; c < 2; c++) // the front; a curve through the two in the middle
                    {
                        const float a = m_waiting[0][c], b = m_waiting[1][c], d = m_waiting[2][c], e = m_waiting[3][c];
                        const float one = 0.5f * (d - a), two = a - 2.5f * b + 2 * d - 0.5f * e, three = 0.5f * (e - a) + 1.5f * (b - d);
                        moments[at + c] += ((three * t + two) * t + one) * t + b;
                    }
                    for (m_part += m_step; m_part >= 1 && !m_waiting.empty(); m_part -= 1)
                        m_waiting.pop_front();
                    m_given++;
                }
            }
            double Heard() const // seconds
            {
                const std::lock_guard lock(m_busy);
                return double(m_given) / kHeardRate;
            }
            double Ahead() const
            {
                const std::lock_guard lock(m_busy);
                return double(m_waiting.size()) / (m_step * kHeardRate);
            }
            void Halt(bool halt)
            {
                const std::lock_guard lock(m_busy);
                halted = halt;
            }

        private:
            mutable std::mutex m_busy;
            std::deque<std::array<float, 2>> m_waiting;
            const double m_step;
            double m_part = 0;
            uint64_t m_given = 0;
            bool halted = false;
        };

        class Player final : public FilmVideo
        {
        public:
            Player(std::unique_ptr<VideoSource> source, Mixer* mixer) : m_source(std::move(source)), m_mixer(mixer), m_track(std::max(1u, m_source->Rate()))
            {
                m_sounds = m_mixer && m_source->Rate() > 0 && m_source->Channels() > 0;
                m_there = m_source->NextPicture(m_next);
                Listen();
                if (m_sounds)
                    m_mixer->Beside([this](std::span<float> moments) { m_track.Give(moments); });
            }
            ~Player() override
            {
                if (m_mixer)
                    m_mixer->Beside(nullptr);
            }
            void Go(float seconds) override
            {
                m_time += seconds;
                if (const double heard = m_track.Heard(); heard != m_heard) // somebody listens: the pictures go with the sound
                {
                    m_heard = heard;
                    const double wrong = heard - m_time;
                    m_time += std::abs(wrong) > kFarOff ? wrong : wrong * 0.1;
                }
                Listen();
                for (; m_there && m_next.seconds <= m_time; m_there = m_source->NextPicture(m_next))
                {
                    m_step = std::clamp(m_next.seconds - m_shown_at, 0.0, kLongest), m_shown_at = m_next.seconds;
                    m_shown = m_next.data, m_shown.number = ++m_number, m_shown.seconds = m_next.seconds;
                    for (size_t i = 0; i < m_planes.size(); i++) // what the source has is gone with the next one
                    {
                        const size_t size = size_t(m_shown.strides[i]) * (i == 0 ? m_shown.height : (m_shown.height + 1) / 2);
                        m_planes[i].assign(m_next.data.planes[i], m_next.data.planes[i] + size), m_shown.planes[i] = m_planes[i].data();
                    }
                }
            }
            void Halt(bool halted) override { m_track.Halt(halted); }
            bool Over() const override { return !m_there && m_time >= m_shown_at + m_step; }
            const Picture* Now() const override { return m_number ? &m_shown : nullptr; }

        private:
            static constexpr double kAhead = 1, kFarOff = 0.1, kLongest = 0.1; // seconds
            void Listen() // as much as is heard soon
            {
                while (m_sounds && m_track.Ahead() < kAhead)
                {
                    m_samples.clear();
                    m_sounds = m_source->NextSound(m_samples);
                    m_track.Add(m_samples, m_source->Channels());
                }
            }

            std::unique_ptr<VideoSource> m_source;
            Mixer* m_mixer;
            Track m_track;
            bool m_sounds = false, m_there = false;
            double m_time = 0, m_heard = 0, m_shown_at = 0, m_step = 0;
            VideoSource::Picture m_next;
            Picture m_shown;
            uint64_t m_number = 0;
            std::array<std::vector<uint8_t>, 3> m_planes;
            std::vector<float> m_samples;
        };

        class FileSource final : public VideoSource
        {
        public:
            bool Open(const std::filesystem::path& path, std::string& why) { return m_stream.Open(path, why); }
            bool NextPicture(Picture& out) override
            {
                Audio::FilmPicture one;
                if (!m_stream.NextPicture(one))
                    return false;
                out.data.width = one.width, out.data.height = one.height, out.seconds = one.seconds;
                std::ranges::copy(one.planes, out.data.planes.begin());
                std::ranges::copy(one.strides, out.data.strides.begin());
                return true;
            }
            bool NextSound(std::vector<float>& out) override { return m_stream.NextSound(out); }
            uint32_t Rate() const override { return m_stream.SampleRate(); }
            uint32_t Channels() const override { return m_stream.Channels(); }

        private:
            Audio::FilmStream m_stream;
        };
    }

    std::unique_ptr<FilmVideo> PlayVideo(std::unique_ptr<VideoSource> source, Mixer* mixer) { return std::make_unique<Player>(std::move(source), mixer); }

    namespace
    {
        // The console did not care for upper and lower case in the names of files
        std::filesystem::path InFolder(const std::filesystem::path& folder, const std::filesystem::path& name)
        {
            std::error_code trouble;
            if (std::filesystem::exists(folder / name, trouble))
                return folder / name;
            const auto small = [](std::u16string text) {
                for (char16_t& c : text)
                    c = c >= u'A' && c <= u'Z' ? char16_t(c + 32) : c;
                return text;
            };
            const std::u16string wanted = small(name.u16string());
            for (std::filesystem::directory_iterator one(folder, trouble), end; !trouble && one != end; one.increment(trouble))
                if (small(one->path().filename().u16string()) == wanted)
                    return one->path();
            return folder / name;
        }
    }

    std::filesystem::path StoredFile(std::filesystem::path folder, const std::filesystem::path& below)
    {
        for (const std::filesystem::path& part : below)
            folder = InFolder(folder, part);
        return folder;
    }

    std::unique_ptr<FilmVideo> OpenVideo(const std::filesystem::path& packages, const std::u16string& file, Mixer* mixer, std::string& why)
    {
        std::u16string name = file;
        std::ranges::replace(name, u'\\', u'/');
        const std::filesystem::path below(name);
        if (below.empty() || below.has_root_path() || name.find(u':') != name.npos || std::ranges::find(below, std::filesystem::path("..")) != below.end())
            return why = "the file is not one of the game's", nullptr;
        auto source = std::make_unique<FileSource>();
        if (!source->Open(StoredFile(std::filesystem::absolute(packages / "").parent_path().parent_path().parent_path(), below), why))
            return nullptr;
        return PlayVideo(std::move(source), mixer);
    }
}
