#pragma once
// The keys that an Engine.AnimSequence stores for each of its tracks.

#include "engine.h"

#include <span>

namespace Native
{
    class AnimationKeys
    {
    public:
        AnimationKeys(ScriptMachine& m, ScriptObject& sequence);

        // Where a track's bone is at a moment, as the one that carries it sees it. 8238D240
        // When the animation `loops`, its last key leads on to the first.
        Quaternion Turn(int32_t track, float seconds, bool loops) const;
        Vector Place(int32_t track, float seconds, bool loops) const;
        BoneAtom At(int32_t track, float seconds, bool loops) const { return { Turn(track, seconds, loops), Place(track, seconds, loops), 1.0f }; }

    private:
        struct Between // two keys, and how far it is from the first to the second
        {
            int32_t first = 0, second = 0;
            float part = 0;
        };
        // `times` is where the numbers of the keys' frames begin, for a track with keys at uneven times.
        Between Find(int32_t keys, size_t times, float seconds, bool loops) const;
        uint32_t Word(size_t at) const;
        uint32_t Half(size_t at) const;
        float Number(size_t at) const;

        std::span<const uint8_t> m_keys;
        std::span<const int32_t> m_tracks; // where each track's places begin and how many there are, and the same for its turns
        float m_length;
        int32_t m_frames;
        uint8_t m_turns; // how turns are stored
        bool m_uneven;   // the keys have times of their own
    };
}
