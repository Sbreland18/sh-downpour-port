#pragma once
// Plays a video file for the films over the whole screen (full_screen_films.h), with its sound in the mixer.

#include "full_screen_films.h"
#include "mixer.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace Native
{
    // What VideoPlayer plays: something that gives pictures and sound, as fast as it is asked. All of a picture stands until the next is asked for.
    class VideoSource
    {
    public:
        struct Picture
        {
            FilmVideo::Picture data; // without its number and time
            double seconds = 0;      // when it is shown
        };
        virtual ~VideoSource() = default;
        virtual bool NextPicture(Picture& out) = 0;          // false at the end
        virtual bool NextSound(std::vector<float>& out) = 0; // appends; false at the end
        virtual uint32_t Rate() const = 0;                   // 0 without sound
        virtual uint32_t Channels() const = 0;
    };

    // What is heard leads the pictures, if somebody listens. `mixer` may be null, and has to outlive the video.
    std::unique_ptr<FilmVideo> PlayVideo(std::unique_ptr<VideoSource> source, Mixer* mixer);

    // `packages`: the folder with the game's packages; `file`: named from the folder above, as in SHGame\Movies\X360\start_trailer.wmv. Null, and `why`, if it can't be played
    std::unique_ptr<FilmVideo> OpenVideo(const std::filesystem::path& packages, const std::u16string& file, Mixer* mixer, std::string& why);
    std::filesystem::path StoredFile(std::filesystem::path folder, const std::filesystem::path& below); // whatever the upper and lower case of its name, as on the console
}
