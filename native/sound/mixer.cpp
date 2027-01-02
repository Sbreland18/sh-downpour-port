// See mixer.h.

#include "mixer.h"

#include "script.h"
#include "value_lines.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    SoundData StoredSound(const ScriptProgram& program, const ScriptObject& wave)
    {
        if (!wave.stored)
            throw FormatError("it is in no package");
        const Package& package = program.PackageAt(wave.stored.package);
        return ReadSound(package, package.Exports()[size_t(wave.stored.object) - 1]);
    }

    Mixer::Mixer(std::function<SoundData(const ScriptObject&)> read, std::function<std::unique_ptr<FrameReader>(uint32_t, uint32_t)> reader, std::function<void(const std::string&)> said) :
        m_read(std::move(read)), m_reader(std::move(reader)), m_said(std::move(said))
    {
        m_bands.Set({ 0, { 2000, 1, 1000, 1, 1, 600, 1 } }); // Engine.SoundMode's
    }

    Mixer::Voice& Mixer::At(size_t voice)
    {
        if (voice >= m_voices.size())
            m_voices.resize(voice + 1);
        return m_voices[voice];
    }

    bool Mixer::Take(size_t voice, const HeardWave& wave, const VoiceSound& sound)
    {
        const auto [it, is_new] = m_files.try_emplace(wave.wave);
        if (is_new)
            try
            {
                it->second = std::make_shared<SoundData>(m_read(*wave.wave));
            }
            catch (const FormatError& e)
            {
                m_said(PlainText(wave.wave->path) + ": " + e.what());
            }
        if (!it->second)
            return false;
        Voice one;
        one.file = it->second;
        one.rounds = wave.rounds != HeardWave::Rounds::One;
        one.next = one.file->begin;
        if (m_reader)
            one.reader = m_reader(one.file->rate, one.file->channels);
        one.now = one.aimed = sound;
        one.part = 2; // the third and the fourth moment come first
        const std::lock_guard lock(m_busy);
        At(voice) = std::move(one);
        return true;
    }

    void Mixer::Change(size_t voice, const VoiceSound& sound)
    {
        const std::lock_guard lock(m_busy);
        At(voice).aimed = sound;
    }

    void Mixer::Play(size_t voice)
    {
        const std::lock_guard lock(m_busy);
        At(voice).plays = true;
    }

    void Mixer::Pause(size_t voice)
    {
        const std::lock_guard lock(m_busy);
        At(voice).plays = false;
    }

    void Mixer::Stop(size_t voice)
    {
        const std::lock_guard lock(m_busy);
        At(voice) = {};
    }

    Voices::Now Mixer::How(size_t voice)
    {
        const std::lock_guard lock(m_busy);
        Voice& one = At(voice);
        if (!one.file || one.over)
            return Now::Ended;
        return std::exchange(one.came_round, false) ? Now::CameRound : Now::Plays;
    }

    void Mixer::LastRound(size_t voice)
    {
        const std::lock_guard lock(m_busy);
        At(voice).rounds = false;
    }

    float Mixer::Seconds(size_t voice)
    {
        const std::lock_guard lock(m_busy);
        const Voice& one = At(voice);
        return one.file ? float(double(one.passed) / one.file->rate) : 0.0f;
    }

    void Mixer::Tune(const Echo& echo, const Equaliser& equaliser)
    {
        const std::lock_guard lock(m_busy);
        m_room.Set(echo), m_bands.Set(equaliser);
    }

    void Mixer::Forget(const std::unordered_set<const ScriptObject*>& gone)
    {
        std::erase_if(m_files, [&](const auto& one) { return gone.contains(one.first); }); // a voice keeps the one that it plays
    }

    void Mixer::Voice::Next()
    {
        for (auto& channel : around)
            channel[0] = channel[1], channel[1] = channel[2], channel[2] = channel[3], channel[3] = 0;
        if (rounds && next >= file->round_end)
            next = file->round_begin, came_round = true;
        if (next >= file->end && !(rounds && next < file->round_end))
        {
            after++, over = after > 2;
            return;
        }
        if (reader)
        {
            const size_t wanted = next / SoundData::kFrame;
            if (wanted != frame)
            {
                frame = wanted;
                SoundData::FrameBits bits;
                file->Copy(file->frames[wanted], bits);
                read.resize(size_t(SoundData::kFrame) * file->channels);
                reader->Read(bits, file->frames[wanted].size, read);
            }
            for (uint32_t c = 0; c < file->channels; c++)
                around[c][3] = read[size_t(next % SoundData::kFrame) * file->channels + c];
        }
        next++, passed++;
    }

    void Mixer::Add(Voice& voice)
    {
        const uint32_t channels = voice.file->channels;
        std::array<float, kBlock * kSpeakers>& dry = voice.aimed.equalised ? m_equalised : m_dry;
        const double from = double(voice.now.pitch) * voice.file->rate / kHeardRate, to = double(voice.aimed.pitch) * voice.file->rate / kHeardRate;
        const bool filtered = voice.aimed.cutoff < 1;
        using S = VoiceSound;
        for (size_t i = 0; i < kBlock && !voice.over; i++)
        {
            const float by = float(i + 1) / kBlock;
            const auto volume = [&](S::Speaker speaker) { return voice.now.volumes[speaker] + (voice.aimed.volumes[speaker] - voice.now.volumes[speaker]) * by; };
            for (; voice.part >= 1 && !voice.over; voice.part -= 1)
                voice.Next();
            std::array<float, 2> heard{};
            const float t = float(voice.part);
            for (uint32_t c = 0; c < channels; c++)
            {
                const auto& a = voice.around[c]; // a curve through the two in the middle
                const float one = 0.5f * (a[2] - a[0]), two = a[0] - 2.5f * a[1] + 2 * a[2] - 0.5f * a[3], three = 0.5f * (a[3] - a[0]) + 1.5f * (a[1] - a[2]);
                heard[c] = ((three * t + two) * t + one) * t + a[1];
                if (filtered)
                    heard[c] = voice.low[c].Next(heard[c], voice.aimed.cutoff, voice.aimed.resonance);
            }
            voice.part += from + (to - from) * by;
            float* const out = dry.data() + i * kSpeakers;
            if (channels == 1) // 829FB510
                for (size_t speaker = 0; speaker < kSpeakers; speaker++)
                    out[speaker] += heard[0] * volume(S::Speaker(speaker));
            else
            {
                out[0] += heard[0] * volume(S::FrontLeft), out[1] += heard[1] * volume(S::FrontRight);
                out[3] += (heard[0] + heard[1]) * volume(S::Bass);
                out[4] += heard[0] * volume(S::BackLeft), out[5] += heard[1] * volume(S::BackRight);
            }
            if (voice.aimed.echoes) // 829FB828
                m_to_room[i * 2] += heard[0] * volume(S::ToEcho), m_to_room[i * 2 + 1] += heard[channels - 1] * volume(S::ToEcho);
            // No sound class of the game has anything for the radio (829FB930), which would bend it and let only tones around 2,000 through.
        }
        voice.now = voice.aimed;
    }

    void Mixer::Beside(std::function<void(std::span<float>)> adds)
    {
        const std::lock_guard lock(m_busy);
        m_beside = std::move(adds);
    }

    void Mixer::Render(float* moments, size_t count)
    {
        for (; count >= kBlock; count -= kBlock, moments += kBlock * kSpeakers)
        {
            m_dry.fill(0), m_equalised.fill(0), m_to_room.fill(0);
            const std::lock_guard lock(m_busy);
            for (Voice& voice : m_voices)
                if (voice.file && voice.plays && !voice.over)
                    Add(voice);
            m_bands.Change(m_equalised.data(), kBlock);
            m_room.Next(m_to_room.data(), m_from_room.data(), kBlock);
            for (size_t i = 0; i < kBlock; i++)
            {
                float* const out = moments + i * kSpeakers;
                for (size_t speaker = 0; speaker < kSpeakers; speaker++)
                    out[speaker] = m_dry[i * kSpeakers + speaker] + m_equalised[i * kSpeakers + speaker];
                const float left = m_from_room[i * 2], right = m_from_room[i * 2 + 1]; // 829FA058
                out[0] += left, out[1] += right, out[2] += 0.7f * (left + right), out[4] += left, out[5] += right;
            }
            if (m_beside)
                m_beside({ moments, kBlock * kSpeakers });
        }
    }
}
