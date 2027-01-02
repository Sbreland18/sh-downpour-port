#pragma once
// The mixer (sound/mixer.h) with the decoder for the game's sound files, and the way from there to the speakers through the port's own output (runtime/audio).

#include "mixer.h"
#include "port_config.h"

#include <filesystem>
#include <memory>

namespace Native
{
    std::unique_ptr<FrameReader> MakeFrameReader(uint32_t rate, uint32_t channels); // none if there is no decoder for it

    // Fetches what the mixer has as fast as the speakers need it, on a thread of its own.
    class SoundOutput
    {
    public:
        // `settings`: audio.ini. Without speakers nothing is fetched, and Works() is false.
        SoundOutput(Mixer& from, const std::filesystem::path& settings, bool muted);
        ~SoundOutput();
        bool Works() const;
        void SetFocused(bool focused);
        Port::SettingsOwner& Settings(); // of audio.ini
        void Rest(bool rests); // silence, and nothing goes on

    private:
        struct Parts;
        std::unique_ptr<Parts> m_parts;
    };
}
