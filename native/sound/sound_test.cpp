// The sound files of packages made here (no game data), the mixer with a reader that needs no decoder, the filters, and the echo.

#include "byte_reader.h"
#include "machine.h"
#include "mixer.h"
#include "sound_record.h"
#include "test_types.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <numeric>
#include <thread>

using namespace Native;

namespace
{
    int g_failures = 0;
    void Expect(bool good, const char* what)
    {
        if (!good)
            g_failures++, std::printf("not so: %s\n", what);
    }
    bool Near(float a, float b, float within = 1e-3f) { return std::abs(a - b) <= within; }
    bool Refused(const std::function<void()>& what, const char* text)
    {
        try
        {
            what();
        }
        catch (const FormatError& e)
        {
            return std::string(e.what()).find(text) != std::string::npos;
        }
        return false;
    }

    // Packets of 2 KB with frames one after the other. A size of 0: the packet ends there
    struct Packets
    {
        std::vector<uint8_t> data;
        uint64_t at = 0; // bits without headers
        void Put(uint32_t value, uint32_t count)
        {
            for (; count-- > 0; at++)
            {
                const size_t place = size_t(at / kHeld * SoundData::kPacket * 8 + 32 + at % kHeld);
                if (place / 8 >= data.size())
                    First(place / 8 / SoundData::kPacket, 0x7fff); // none begins there so far
                data[place / 8] |= uint8_t((value >> count & 1) << (7 - place % 8));
            }
        }
        void Frame(uint32_t size, uint32_t content, bool more)
        {
            const uint64_t packet = at / kHeld;
            if (packet >= begun)
                First(packet, uint32_t(at % kHeld)), begun = packet + 1;
            Put(size, 15), Put(content, 16);
            for (uint32_t left = size - 32; left > 0; left--)
                Put(0, 1);
            Put(more, 1);
        }
        void First(uint64_t packet, uint32_t place)
        {
            const size_t h = size_t(packet) * SoundData::kPacket;
            data.resize(std::max(data.size(), h + SoundData::kPacket));
            data[h] = uint8_t(4 | place >> 13), data[h + 1] = uint8_t(place >> 5), data[h + 2] = uint8_t(place << 3);
        }
        uint64_t begun = 0;
        static constexpr uint32_t kHeld = SoundData::kPacket * 8 - 32;
    };
    Packets Usual(int frames = 5) // the third goes on in the second packet
    {
        Packets p;
        for (int i = 0; i < frames; i++)
            p.Frame(7000, uint32_t(i + 1), i != 2 && i + 1 != frames);
        return p;
    }

    struct File
    {
        uint32_t channels = 1, rate = 48000, begin = 0, length = 2000, round_begin = 0, round_length = 0, streams = 1, tag = 0x166, format = 52, flags = 0;
        bool kept = true;
        std::vector<uint8_t> packets = Usual().data;
    };
    std::vector<uint8_t> Make(const File& f)
    {
        TestPackage::Maker m;
        const int32_t object = m.Add("SoundNodeWave", "Bell", 0);
        TestPackage::Bytes& b = m.Data(object);
        const auto start = [&](const char* name, const char* type, uint32_t size) { m.PutName(b, name), m.PutName(b, type), b.U32(size), b.U32(0); };
        b.U32(0);
        start("Volume", "FloatProperty", 4), b.U32(0x3F800000);
        start("bLooping", "BoolProperty", 0), b.U8(1);
        start("Quality", "ByteProperty", 8), m.PutName(b, "EQuality"), m.PutName(b, "Good");
        start("Place", "StructProperty", 8), m.PutName(b, "Vector2D"), b.U32(1), b.U32(2);
        m.PutName(b, "None");
        for (int i = 0; i < 2; i++)
            b.U32(0x20), b.U32(0), b.U32(0), b.U32(0);
        TestPackage::Bytes kept;
        kept.U32(f.format), kept.U32(8), kept.U32(uint32_t(f.packets.size()));
        kept.U16(f.tag), kept.U16(f.channels), kept.U32(f.rate), kept.U32(0), kept.U16(0), kept.U16(16), kept.U16(34), kept.U16(f.streams), kept.U32(0), kept.U32(0), kept.U32(0);
        kept.U32(f.begin), kept.U32(f.length), kept.U32(f.round_begin), kept.U32(f.round_length), kept.U32(0);
        kept.U32(1), kept.U32(2);
        kept.data.insert(kept.data.end(), f.packets.begin(), f.packets.end());
        b.U32(f.flags), b.U32(0), b.U32(f.kept ? uint32_t(kept.data.size()) : 0), b.U32(0);
        if (f.kept)
            b.Add(kept);
        return m.Finish();
    }
    SoundData Read(const File& f)
    {
        std::string error;
        const std::optional<Package> package = Package::Parse(Make(f), error);
        if (!package)
            throw FormatError(error);
        return ReadSound(*package, package->Exports().at(0));
    }

    void Files()
    {
        File f;
        const SoundData bell = Read(f);
        Expect(bell.channels == 1 && bell.rate == 48000 && bell.begin == 0 && bell.end == 2000 && bell.round_begin == 0 && bell.round_end == 2000, "how long a sound is");
        Expect(bell.frames.size() == 5 && bell.packets.size() == f.packets.size() && bell.frames[2].at == 14000 && bell.frames[2].size == 7000, "its frames");
        SoundData::FrameBits bits;
        bell.Copy(bell.frames[2], bits);
        Expect((bits[0] << 7 | bits[1] >> 1) == 7000 && (uint32_t(bits[1] & 1) << 15 | bits[2] << 7 | bits[3] >> 1) == 3 && bits[2000] == 0, "one of them, which lies in two packets");
        f.length = 99999, f.begin = 100, f.round_begin = 512, f.round_length = 1024, f.channels = 2, f.rate = 22050;
        const SoundData round = Read(f);
        Expect(round.begin == 100 && round.end == 2560 && round.round_begin == 512 && round.round_end == 1536 && round.channels == 2 && round.rate == 22050, "one that comes round, and is not longer than what is there");
        const auto refused = [](auto change, const char* text) {
            File bad;
            change(bad);
            return Refused([&] { Read(bad); }, text);
        };
        Expect(refused([](File& b) { b.flags = 1; }, "packed") && refused([](File& b) { b.kept = false; }, "without data") && refused([](File& b) { b.tag = 1; }, "another format") && refused([](File& b) { b.streams = 2; }, "shape") && refused([](File& b) { b.length = 0; }, "no length"), "files that are not right");
        Expect(refused([](File& b) { b.packets.clear(); }, "no length"), "one without sound");
        Packets none;
        none.First(0, 0), none.Put(0x7fff, 15), none.data.resize(SoundData::kPacket);
        Expect(FramesOf(none.data).empty(), "a packet without frames");
        none.First(1, 0), none.at = Packets::kHeld, none.begun = 2, none.Frame(5000, 7, false);
        Expect(FramesOf(none.data).size() == 1 && FramesOf(none.data)[0].at == Packets::kHeld, "before another one");
        Packets wrong;
        wrong.First(0, 0), wrong.Put(3, 15);
        Expect(Refused([&] { FramesOf(wrong.data); }, "wrong length"), "a frame that is too short");
        Packets cut;
        for (int i = 0; i < 3; i++)
            cut.Frame(7000, 1, true);
        cut.data.resize(SoundData::kPacket);
        Expect(FramesOf(cut.data).size() == 2, "one whose end is missing");
    }

    void Filters()
    {
        const auto loudness = [](auto&& next, float tone) {
            float most = 0;
            for (int i = 0; i < 9600; i++)
                if (const float out = next(std::sin(6.2831853f * tone * float(i) / kHeardRate)); i > 4800)
                    most = std::max(most, std::abs(out));
            return most;
        };
        for (const auto& [tone, low, high] : { std::array{ 100.0f, 0.9f, 1.2f }, std::array{ 10000.0f, 0.0f, 0.05f } })
        {
            LowPass pass;
            const float loud = loudness([&](float in) { return pass.Next(in, 0.1f, 1); }, tone);
            Expect(loud >= low && loud <= high, "only low tones pass");
        }
        for (const auto& [tone, wanted] : { std::pair{ 1000.0f, 2.0f }, { 50.0f, 1.0f }, { 20000.0f, 1.0f } })
        {
            ToneBand band;
            band.Set(1000, 2, 1);
            Expect(Near(loudness([&](float in) { return band.Next(in, 0); }, tone), wanted, 0.05f), "one tone louder");
        }
    }

    void Echoes()
    {
        Room room;
        constexpr size_t kMany = 256;
        std::vector<float> in(kMany * 2), out(kMany * 2);
        in[0] = in[1] = 1;
        const auto next = [&] {
            room.Next(in.data(), out.data(), kMany), in.assign(in.size(), 0);
            return std::accumulate(out.begin(), out.end(), 0.0f, [](float sum, float one) { return sum + one * one; });
        };
        Echo echo;
        echo.settings = EchoOf(3), echo.settings[Echo::Volume] = 0, room.Set(echo);
        float silent = 0;
        for (int i = 0; i < 40; i++)
            silent += next();
        Expect(silent == 0, "no echo at no loudness");
        echo.settings[Echo::Volume] = 1, room.Set(echo), in[0] = in[1] = 1;
        float early = 0, late = 0, last = 0;
        for (int i = 0; i < 188 * 12; i++) // 12 seconds
        {
            const float now = next();
            (i < 188 ? early : i < 376 ? late : last) += i < 376 || i > 188 * 11 ? now : 0;
        }
        Expect(early > 0 && late > 0 && late < early && last < late * 1e-3f && std::isfinite(early), "an echo that dies away");
    }

    // Every moment of a file is its frame's number, or the other way round for the second channel
    struct Plain final : FrameReader
    {
        explicit Plain(uint32_t channels) : channels(channels) {}
        uint32_t channels;
        void Read(const SoundData::FrameBits& frame, uint32_t bits, std::span<float> to) override
        {
            Expect(bits == 7000 && to.size() == SoundData::kFrame * channels, "a frame as it is stored");
            const float value = float(uint32_t(frame[1] & 1) << 15 | uint32_t(frame[2]) << 7 | uint32_t(frame[3]) >> 1) * 0.125f;
            for (size_t i = 0; i < to.size(); i++)
                to[i] = i % channels ? -value : value;
        }
    };

    void Mixing()
    {
        // Three files of a program: one that is right, one with two sides, one that is torn
        std::string error;
        ScriptProgram program;
        {
            TestPackage::Maker m;
            TestPackage::Builder build{ m };
            const int32_t root = m.Add("Class", "Object", 0);
            TestPackage::Types t{ m, build, root };
            t.Class("Object", 0, {}, root), t.Class("SoundNodeWave", root, {});
            auto package = Package::Parse(m.Finish(), error);
            if (!package || !program.Add(u"Engine", std::move(*package), error))
                throw FormatError(error);
        }
        ObjectWorld world(program);
        ScriptObject &bell = *world.Create(program.Find(u"Engine.SoundNodeWave"), u"Bell"), &both = *world.Create(program.Find(u"Engine.SoundNodeWave"), u"Both"), &torn = *world.Create(program.Find(u"Engine.SoundNodeWave"), u"Torn");
        Expect(Refused([&] { StoredSound(program, bell); }, "no package"), "one that no package holds");
        int reads = 0;
        std::string said;
        const auto read = [&](const ScriptObject& o) {
            reads++;
            File f;
            f.begin = 512, f.length = 1024, f.channels = &o == &both ? 2 : 1;
            return &o == &torn ? throw FormatError("torn") : Read(f);
        };
        Mixer mixer(read, [](uint32_t rate, uint32_t channels) { Expect(rate == 48000, "how fast it is"); return std::make_unique<Plain>(channels); }, [&](const std::string& what) { said = what; });
        std::array<float, Mixer::kBlock * 6> out;
        const auto next = [&] { mixer.Render(out.data(), Mixer::kBlock); };
        const auto at = [&](size_t moment, size_t speaker) { return out[moment * 6 + speaker]; };
        HeardWave wave;
        wave.wave = &bell;
        VoiceSound sound;
        sound.cutoff = 1, sound.pitch = 1, sound.volumes[VoiceSound::FrontLeft] = 1, sound.volumes[VoiceSound::Bass] = 0.5f;
        using Now = Voices::Now;
        next(), Expect(out == std::array<float, Mixer::kBlock * 6>{}, "nothing is silent");
        Expect(mixer.Take(1, wave, sound) && mixer.How(1) == Now::Plays && mixer.Seconds(1) == 0, "a sound that is to come"), next();
        Expect(at(100, 0) == 0, "waits until it is told to play"), mixer.Play(1), next();
        Expect(at(100, 0) == 0.25f && at(100, 1) == 0 && at(100, 3) == 0.125f && Near(mixer.Seconds(1), 256 / 48000.0f, 1e-4f), "then it is heard where it is to be");
        sound.volumes[VoiceSound::FrontLeft] = 0, mixer.Change(1, sound), next();
        Expect(at(0, 0) > 0.24f && Near(at(127, 0), 0.125f) && at(255, 0) == 0, "a change takes a little while");
        mixer.Pause(1), next(), Expect(at(100, 3) == 0, "it can rest"), mixer.Play(1), next();
        Expect(at(100, 3) == 0.1875f, "and go on"), next(), next();
        Expect(mixer.How(1) == Now::Ended, "it ends"), mixer.Stop(1), Expect(mixer.How(1) == Now::Ended && mixer.Seconds(1) == 0, "and is gone");

        wave.rounds = HeardWave::Rounds::WhileTold;
        mixer.Take(0, wave, sound), mixer.Play(0);
        for (int i = 0; i < 3; i++)
            next(), Expect(mixer.How(0) == Now::Plays, "the first time");
        next(), next(), Expect(mixer.How(0) == Now::CameRound && mixer.How(0) == Now::Plays, "one that comes round says so once");
        mixer.LastRound(0);
        for (int i = 0; i < 5; i++)
            next();
        Expect(mixer.How(0) == Now::Ended && reads == 1, "until it was the last time"), mixer.Stop(0);

        // Two sides, faster, and with everything that changes a tone
        wave.rounds = HeardWave::Rounds::One, wave.wave = &both;
        VoiceSound wide;
        wide.cutoff = 1, wide.pitch = 2, wide.volumes = { 1, 1, 0, 1, 0.5f, 0.5f, 0, 0 };
        mixer.Take(0, wave, wide), mixer.Play(0), next();
        Expect(at(100, 0) == 0.25f && at(100, 1) == -0.25f && at(100, 2) == 0 && at(100, 3) == 0 && at(100, 4) == 0.125f && at(100, 5) == -0.125f, "a file with two sides");
        Expect(Near(mixer.Seconds(0), 512 / 48000.0f, 1e-4f), "twice as fast");
        wide.cutoff = 0.1f, wide.resonance = 1, wide.equalised = true, wide.echoes = true, wide.volumes[VoiceSound::ToEcho] = 1;
        Echo echo;
        echo.settings = EchoOf(3);
        Equaliser equal;
        equal.settings = { 2000, 1, 1000, 1, 1, 600, 1 };
        mixer.Tune(echo, equal), mixer.Change(0, wide), next();
        Expect(at(2, 0) < 0.1f && at(2, 0) > 0, "high tones come late");
        float after = 0;
        for (int i = 0; i < 40; i++)
        {
            next();
            for (const float one : out)
                after = std::max(after, mixer.How(0) == Now::Ended ? std::abs(one) : 0.0f);
        }
        Expect(after > 1e-4f && std::isfinite(after), "and the room answers when it has ended");

        wave.wave = &torn;
        Expect(!mixer.Take(2, wave, sound) && said.find("torn") != std::string::npos && !mixer.Take(2, wave, sound) && reads == 3, "one that cannot be read is said once");
        mixer.Forget({ &torn, &bell }), Expect(!mixer.Take(2, wave, sound) && reads == 4, "a file whose level is gone is read again");

        // While another thread fetches what the speakers get, as in the game (show/sound_output.cpp). With a thread sanitizer this says more
        {
            std::string unread;
            Mixer shared(read, [](uint32_t, uint32_t channels) { return std::make_unique<Plain>(channels); }, [&](const std::string& what) { unread = what; });
            std::atomic<bool> ends{ false }, right{ true };
            std::atomic<int> turns{ 0 }, blocks{ 0 }; // both threads begin each turn together: neither keeps the other out, and they meet often
            std::thread speakers([&] {
                std::array<float, Mixer::kBlock * 6> heard;
                while (!ends)
                {
                    if (turns.load(std::memory_order_relaxed) == blocks)
                    {
                        std::this_thread::yield();
                        continue;
                    }
                    shared.Render(heard.data(), Mixer::kBlock);
                    if (!std::ranges::all_of(heard, [](float one) { return std::isfinite(one); }))
                        right = false;
                    blocks++;
                }
            });
            HeardWave one;
            VoiceSound now = wide;
            for (int turn = 0; turn < 400; turn++)
            {
                turns.store(turn + 1, std::memory_order_relaxed);
                const size_t voice = size_t(turn) % 40; // more and more of them while the others play
                one.wave = turn % 3 ? &bell : &both, one.rounds = turn % 2 ? HeardWave::Rounds::WhileTold : HeardWave::Rounds::One;
                now.pitch = 0.5f + float(turn % 7) * 0.5f, now.equalised = turn % 4 == 0, now.echoes = turn % 5 == 0;
                right = shared.Take(voice, one, now) && right;
                shared.Play(voice), now.volumes[VoiceSound::FrontLeft] = float(turn % 10) * 0.1f, shared.Change(voice, now);
                const size_t other = size_t(turn) * 7 % 40;
                shared.How(other), right = shared.Seconds(other) >= 0 && right, shared.LastRound(other);
                if (turn % 6 == 0)
                    shared.Pause(other);
                if (turn % 11 == 0)
                    shared.Stop(other);
                echo.settings = EchoOf(uint8_t(turn / 50 % 8)), equal.settings[1] = 1 + float(turn % 3) * 0.2f, shared.Tune(echo, equal);
                if (turn % 20 == 0)
                    shared.Forget({ &bell, &both }); // those that play keep their files
                for (int call = turn; blocks <= turn; call++) // one thing after the other for as long as the speakers' block takes
                {
                    switch (call % 6)
                    {
                    case 0: shared.Change(voice, now); break;
                    case 1: shared.Pause(other); break;
                    case 2: shared.Play(other); break;
                    case 3: shared.LastRound(voice); break;
                    case 4: shared.How(voice); break;
                    default: shared.Seconds(voice); break;
                    }
                    std::this_thread::yield();
                }
            }
            ends = true, speakers.join();
            Expect(right && unread.empty(), "two threads at once");
        }

        // Without a decoder
        Mixer silent(read, nullptr, [](const std::string&) {});
        wave.wave = &bell, silent.Take(0, wave, sound), silent.Play(0), silent.Render(out.data(), Mixer::kBlock);
        Expect(out == std::array<float, Mixer::kBlock * 6>{} && silent.Seconds(0) > 0, "silent ones take their time");

        // What a turn sounds like
        Mixer again(read, [](uint32_t, uint32_t channels) { return std::make_unique<Plain>(channels); }, [](const std::string&) {});
        SoundRecord record(again, true);
        record.Go(0.011f);
        sound.volumes[VoiceSound::FrontLeft] = 1, again.Take(0, wave, sound), again.Play(0), record.Go(0.011f);
        Expect(Near(record.Loudest(), 0.25f, 0.02f) && record.PartHeard() == 0.5f, "half of the time something is heard");
        const std::filesystem::path file = std::filesystem::temp_directory_path() / "downpour_native_sound_test.wav";
        Expect(record.Write(file) && std::filesystem::file_size(file) == 44 + 4 * Mixer::kBlock * 6 * 4, "and it is written down");
        std::ifstream in(file, std::ios::binary);
        std::array<char, 44> head{};
        in.read(head.data(), 44), in.close();
        Expect(std::string(head.data(), 4) == "RIFF" && std::string(head.data() + 8, 8) == "WAVEfmt " && head[22] == 6 && head[34] == 32, "as others read it");
        std::error_code ignored;
        std::filesystem::remove(file, ignored);
        Expect(!record.Write(std::filesystem::temp_directory_path() / "no such folder of this test" / "a.wav"), "unless there is no place for it");
    }
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0); // a crash shows what came before it
    try
    {
        Files(), Filters(), Echoes(), Mixing();
    }
    catch (const std::exception& e)
    {
        std::printf("not so: %s\n", e.what());
        g_failures++;
    }
    std::printf("%s\n", g_failures ? "FAILED" : "passed");
    return g_failures ? 1 : 0;
}
