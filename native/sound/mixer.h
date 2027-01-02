#pragma once
// Mixes the sounds that are heard for six speakers. The game's turns say what the voices play, and another thread may fetch what the speakers get.

#include "heard_sounds.h"
#include "sound_effects.h"
#include "sound_files.h"

#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Native
{
    // Turns the frames of one sound file into numbers, one after the other
    class FrameReader
    {
    public:
        virtual ~FrameReader() = default;
        // SoundData::kFrame moments of all channels, from -1 to 1. A frame also needs what the one before has left
        virtual void Read(const SoundData::FrameBits& frame, uint32_t bits, std::span<float> to) = 0;
    };

    SoundData StoredSound(const ScriptProgram& program, const ScriptObject& wave); // of an Engine.SoundNodeWave. Throws FormatError

    class Mixer final : public Voices
    {
    public:
        static constexpr size_t kSpeakers = 6; // in front to the left, to the right, in the middle; bass; behind to the left, to the right
        static constexpr size_t kBlock = 256;  // moments over which a change is spread
        // `read` finds the sound file of an Engine.SoundNodeWave and throws FormatError. Without `reader`, all files are silent, but take their time
        Mixer(std::function<SoundData(const ScriptObject&)> read, std::function<std::unique_ptr<FrameReader>(uint32_t rate, uint32_t channels)> reader, std::function<void(const std::string&)> said);

        bool Take(size_t voice, const HeardWave& wave, const VoiceSound& sound) override;
        void Change(size_t voice, const VoiceSound& sound) override;
        void Play(size_t voice) override;
        void Pause(size_t voice) override;
        void Stop(size_t voice) override;
        Now How(size_t voice) override;
        void LastRound(size_t voice) override;
        float Seconds(size_t voice) override;
        void Tune(const Echo& echo, const Equaliser& equaliser) override;

        void Forget(const std::unordered_set<const ScriptObject*>& gone) override;

        // Something that is heard beside the voices: `adds` gets the moments of a block for all speakers, and adds its own. Null: no more
        void Beside(std::function<void(std::span<float> moments)> adds);
        // The next moments for the speakers, at 48,000 in a second; a multiple of kBlock
        void Render(float* moments, size_t count);

    private:
        struct Voice
        {
            std::shared_ptr<const SoundData> file;
            std::unique_ptr<FrameReader> reader;
            bool plays = false, rounds = false, came_round = false, over = false;
            uint32_t next = 0;      // the next moment of the file
            uint64_t passed = 0;    // how many were taken
            size_t frame = ~size_t(0); // the one that was read last
            std::vector<float> read;   // its moments
            int after = 0;          // how many moments of silence came after the end
            double part = 0;        // from the second of the four moments to the third
            std::array<std::array<float, 4>, 2> around{};
            std::array<LowPass, 2> low;
            VoiceSound now, aimed;
            void Next();
        };
        void Add(Voice& voice);
        Voice& At(size_t voice);

        std::function<SoundData(const ScriptObject&)> m_read;
        std::function<std::unique_ptr<FrameReader>(uint32_t, uint32_t)> m_reader;
        std::function<void(const std::string&)> m_said;
        std::unordered_map<const ScriptObject*, std::shared_ptr<const SoundData>> m_files; // empty: it cannot be read
        std::mutex m_busy;
        std::vector<Voice> m_voices;
        std::function<void(std::span<float>)> m_beside;
        ToneBands m_bands;
        Room m_room;
        std::array<float, kBlock * kSpeakers> m_dry{}, m_equalised{};
        std::array<float, kBlock * 2> m_to_room{}, m_from_room{};
    };
}
