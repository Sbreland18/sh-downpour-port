#pragma once
// The dashboard music player's playback (XMP 0xFA, kernel_xam_misc.cpp): the songs of a title
// playlist are decoded on a thread of their own (WMA / WMA Pro, audio/wma_stream.h), resampled
// to the render driver's 48 kHz and mixed into the front left / right channels of every
// render-driver frame (kernel_audio.cpp), as the console mixes its music player over the
// title's audio. Pocketbike Racer plays its soundtrack this way (GAME:\Music\360\*.wma).
//
// Xenia keeps XMP's state but plays nothing; its playback and repeat modes are not decoded
// (xmp_app.h), so the playlist plays in order and repeats.

#include <string>
#include <vector>

namespace Kernel::XmpMusic
{
    // Plays `songs` (guest paths) from `first`; replaces what was playing.
    void Play(std::vector<std::string> songs, size_t first);
    void Stop();
    void SetPaused(bool paused);
    void Skip(int delta); // XMPNext (+1) / XMPPrevious (-1)
    void SetVolume(float volume);

    // Render-driver thread: adds the music to one frame (kAudioFrameSamples x
    // kAudioFrameChannels interleaved floats).
    void MixInto(float* frame);
}
