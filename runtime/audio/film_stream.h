#pragma once
// Decodes a film (.wmv: Windows Media Video 9 and WMA) with FFmpeg, as fast as it is asked for it: the
// pictures in the order they are shown, and the sound beside them.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace Audio
{
    struct FilmPicture
    {
        uint32_t width = 0, height = 0;    // the two planes of color have half as many each way, rounded up
        const uint8_t* planes[3] = {};     // brightness, blue, red; from 16 to 235 and from 16 to 240
        uint32_t strides[3] = {};
        double seconds = 0;                // when it is shown
    };

    class FilmStream
    {
    public:
        FilmStream();
        ~FilmStream();
        FilmStream(const FilmStream&) = delete;
        FilmStream& operator=(const FilmStream&) = delete;

        // False with `error` if the file has no pictures, or none that there is a decoder for. Sound that cannot be decoded is left out.
        bool Open(const std::filesystem::path& path, std::string& error);
        uint32_t SampleRate() const; // 0 without sound
        uint32_t Channels() const;

        // False after the last one. The picture stands until the next is asked for.
        bool NextPicture(FilmPicture& out);
        // Appends some samples, one of each channel after the other. False at the end.
        bool NextSound(std::vector<float>& out);

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
