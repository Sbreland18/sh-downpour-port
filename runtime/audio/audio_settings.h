#pragma once
// Audio options of the windowed runner, read from audio.ini next to the executable (written
// with the defaults when missing):
//   Output = auto | spatial | xaudio2
//     auto: Windows spatial audio (ISpatialAudioClient) when a spatial format (Windows Sonic,
//     Dolby Atmos, DTS:X) is turned on for the output device, XAudio2 otherwise.
//   DynamicRange = home_theater | headphones | night   (dynamic_range.h)
//   MuteOnFocusLoss = on | off
//   Volume = 0.0 - 1.0

#include "dynamic_range.h"

#include <string>

namespace Audio
{
    enum class OutputMode : uint8_t
    {
        Auto,
        Spatial,
        XAudio2,
    };

    struct Settings
    {
        OutputMode output = OutputMode::Auto;
        DynamicRange dynamic_range = DynamicRange::HomeTheater;
        bool mute_on_focus_loss = true;
        float volume = 1.0f;
    };

    // Defaults, then `path` over them; writes the defaults if `path` does not exist. Problems
    // are logged and the line skipped.
    Settings LoadSettings(const std::string& path);
}
