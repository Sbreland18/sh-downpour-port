#pragma once
// Port interface sounds (CLAUDE.md §3 /runtime/audio/ "UI/achievement notification cues"),
// mixed into the game's output by the audio sink (host_audio.cpp) after the dynamic-range
// preset, at the master gain (so Volume, --mute and the focus mute apply). Synthesised here,
// not taken from the game.
//
// Achievement: a soft two-note bell (E5 then B5, inharmonic partials, about 0.9 s decay)
// over a low, slowly swelling E3 with left and right a few cents apart, and two quiet echoes.
// About 2.2 s, peak -12 dBFS, front left and right only.

#include <cstdint>

namespace Audio::UiSound
{
    enum class Cue
    {
        Achievement,
    };

    // Any thread: start the cue (from its beginning if it is already playing).
    void Play(Cue cue);

    // The audio render thread: add the playing cue to one frame of `samples` interleaved
    // samples of `channels` channels (front left 0, front right 1), times `gain`.
    void MixInto(float* frame, uint32_t samples, uint32_t channels, float gain);

    // The cue's samples, interleaved stereo at 48 kHz (for tests).
    const float* CueSamples(Cue cue, uint32_t& frames);
}
