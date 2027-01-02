// Videos with their sound (video_player.h), with a made-up film instead of a file.

#include "video_player.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace
{
    using namespace Native;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        g_failures += !ok;
    }

    struct Made
    {
        int pictures = 20; // ten in a second
        uint32_t rate = 24000, channels = 2;
        int seconds = 2; // of sound
        int asked = 0;   // parts of sound, a tenth of a second each
    };
    class Source final : public VideoSource
    {
    public:
        explicit Source(Made& made) : m_made(made) {}
        bool NextPicture(Picture& out) override
        {
            std::ranges::fill(m_planes, uint8_t(0xEE)); // the one before is gone
            if (m_at >= m_made.pictures)
                return false;
            std::ranges::fill(m_planes, uint8_t(m_at + 1));
            out.data.width = 7, out.data.height = 5, out.data.strides = { 8, 4, 4 };
            out.data.planes = { m_planes.data(), m_planes.data() + 40, m_planes.data() + 52 };
            out.seconds = m_at++ * 0.1;
            return true;
        }
        bool NextSound(std::vector<float>& out) override
        {
            if (m_made.asked >= m_made.seconds * 10)
                return false;
            m_made.asked++;
            for (uint32_t i = 0; i < m_made.rate / 10; i++, m_moment++)
                for (uint32_t c = 0; c < m_made.channels; c++)
                    out.push_back(c ? -0.25f : float(m_moment) / float(m_made.rate)); // on the left it says where it is
            return true;
        }
        uint32_t Rate() const override { return m_made.rate; }
        uint32_t Channels() const override { return m_made.channels; }

    private:
        Made& m_made;
        int m_at = 0;
        uint64_t m_moment = 0;
        std::array<uint8_t, 64> m_planes{};
    };

    struct Listener
    {
        Mixer mixer{ [](const ScriptObject&) { return SoundData{}; }, [](uint32_t, uint32_t) { return std::unique_ptr<FrameReader>(); }, [](const std::string&) {} };
        std::vector<float> heard;
        void Hear(double seconds)
        {
            heard.assign(size_t(seconds * 48000 / Mixer::kBlock) * Mixer::kBlock * Mixer::kSpeakers, 9.0f);
            mixer.Render(heard.data(), heard.size() / Mixer::kSpeakers);
        }
        float At(size_t moment, size_t speaker) const { return heard.at(moment * Mixer::kSpeakers + speaker); }
    };
    bool Near(double a, double b, double by = 1e-3) { return std::abs(a - b) < by; }

    void Pictures()
    {
        Made made;
        made.pictures = 3, made.rate = 0;
        const auto video = PlayVideo(std::make_unique<Source>(made), nullptr);
        Expect(!video->Now() && !video->Over(), "before it goes there is no picture");
        video->Go(0.05f);
        const FilmVideo::Picture* now = video->Now();
        Expect(now && now->number == 1 && now->seconds == 0 && now->width == 7 && now->height == 5, "the first");
        Expect(now && now->planes[0][0] == 1 && now->planes[0][39] == 1 && now->planes[2][11] == 1, "all of it stands while the next one is read");
        video->Go(0.2f), now = video->Now();
        Expect(now && now->number == 3 && Near(now->seconds, 0.2) && now->planes[1][0] == 3, "late ones are passed over, and counted");
        video->Go(0.04f);
        const bool over = video->Over();
        video->Go(0.02f);
        Expect(!over && video->Over() && video->Now()->number == 3, "the last one stands as long as the others");

        made.pictures = 0;
        Expect(PlayVideo(std::make_unique<Source>(made), nullptr)->Over(), "a film without pictures is over at once");
    }

    void Sound()
    {
        Made made;
        Listener listener;
        auto video = PlayVideo(std::make_unique<Source>(made), &listener.mixer);
        Expect(made.asked >= 10 && made.asked <= 11, "a second of its sound is there from the beginning");
        listener.Hear(0.1);
        Expect(Near(listener.At(2400, 0), 0.05) && Near(listener.At(2400, 1), -0.25) && listener.At(2400, 2) == 0 && listener.At(2400, 4) == 0, "it is heard in front, at its own speed");
        Expect(Near(listener.At(2401, 0) - listener.At(2400, 0), 1 / 48000.0, 1e-6), "what lies between two moments is filled in");
        video->Go(0.1f);
        Expect(video->Now() && video->Now()->number == 1 + uint64_t(std::floor(0.1 * 48000 / Mixer::kBlock) * Mixer::kBlock / 4800 >= 1), "the pictures go with it");
        listener.Hear(0.5), video->Go(0.02f);
        Expect(video->Now()->number == 6, "far behind what is heard they jump there");
        video->Go(0.3f);
        const uint64_t alone = video->Now()->number;
        listener.Hear(0.3), video->Go(0.0f);
        Expect(alone == 9 && video->Now()->number == 9, "when nobody listens they go on by themselves");

        video->Halt(true), listener.Hear(0.1);
        Expect(std::ranges::all_of(listener.heard, [](float one) { return one == 0; }), "halted, it is silent");
        video->Halt(false), listener.Hear(0.1);
        Expect(Near(listener.At(100, 0), 0.9, 0.02), "and then goes on where it was");
        for (int i = 0; i < 30; i++)
            listener.Hear(0.05), video->Go(0.05f);
        Expect(made.asked == 20 && video->Over() && listener.At(0, 0) == 0, "its end");
        auto other = PlayVideo(std::make_unique<Source>(made), &listener.mixer);
        made.asked = 0, video.reset();
        other.reset(), listener.Hear(0.1);
        Expect(listener.At(1000, 0) == 0, "nothing is heard of a film that is gone");

        made = {}, made.channels = 1, made.rate = 48000;
        video = PlayVideo(std::make_unique<Source>(made), &listener.mixer), listener.Hear(0.1);
        Expect(Near(listener.At(4000, 0), 4001 / 48000.0, 1e-5) && listener.At(4000, 0) == listener.At(4000, 1), "one channel is heard on both sides");
    }

    void Files()
    {
        std::string why;
        for (const char16_t* const file : { u"", u"..\\secret.wmv", u"SHGame\\..\\..\\secret.wmv", u"C:\\secret.wmv", u"\\secret.wmv" })
            Expect(!OpenVideo("game/SHGame/CookedXenon", file, nullptr, why) && why == "the file is not one of the game's", "only files of the game are read");
        why.clear();
        Expect(!OpenVideo("game/SHGame/CookedXenon", u"SHGame\\Movies\\none.wmv", nullptr, why) && !why.empty(), "one that isn't there");
        std::printf("      it says: %s\n", why.c_str());
        const std::filesystem::path game = std::filesystem::temp_directory_path() / "downpour_video_names";
        std::filesystem::create_directories(game / "SHGame" / "CookedXenon"), std::filesystem::create_directories(game / "SHGame" / "Movies");
        std::ofstream(game / "SHGame" / "Movies" / "Talk.wmv") << "no video";
        const auto found = [&](const char* name) {
            std::string word;
            std::ifstream(StoredFile(game, std::filesystem::path(name))) >> word;
            return word;
        };
        Expect(found("SHGame/Movies/Talk.wmv") == "no" && found("shgame/MOVIES/talk.WMV") == "no", "upper and lower case don't matter");
        Expect(found("SHGame/Movies/Talks.wmv").empty() && StoredFile(game, "none/Talk.wmv") == game / "none" / "Talk.wmv", "what isn't there keeps its name");
        std::error_code trouble;
        std::filesystem::remove_all(game, trouble);
    }
}

int main()
{
    try
    {
        Pictures(), Sound(), Files();
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}
