#pragma once
// What a window shows while something is loaded: the film over the whole screen, on black. It needs nothing of the game while that is busy.

#include "film_renderer.h"
#include "full_screen_films.h"

#include <array>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace Native::Show
{
    class LoadingPicture
    {
    public:
        // `find`: a picture of the game by the path of its object. All are asked for now, as they stay in memory
        LoadingPicture(Rhi::Device& device, FullScreenFilms& films, const std::function<FilmRenderer::Found(const std::u16string& path)>& find);

        // The film as it is now; null if none is shown, or if it can't be drawn, when Error() says why
        Rhi::Texture* Draw(uint32_t width, uint32_t height);
        const std::string& Error() const { return m_error; }

    private:
        bool PrepareVideos();
        bool DrawVideo(const FilmVideo::Picture& picture, float power);

        Rhi::Device& m_device;
        FullScreenFilms& m_films;
        std::map<std::pair<const Flash::Movie*, std::u16string>, FilmRenderer::Found> m_found;
        FilmRenderer m_renderer;
        std::unique_ptr<Rhi::Texture> m_picture;
        std::vector<uint8_t> m_corners, m_pixels; // shaders for videos
        std::unique_ptr<Rhi::Pipeline> m_pipeline;
        std::array<std::unique_ptr<Rhi::Texture>, 3> m_planes;
        uint64_t m_number = 0; // of the picture that is in them
        std::string m_error;
    };

    // A thread that does one thing after another for the one that has it, which may do something else until it is done
    class Helper
    {
    public:
        Helper();
        ~Helper(); // waits
        Helper(const Helper&) = delete;
        Helper& operator=(const Helper&) = delete;

        void Begin(std::function<void()> what);
        // Whether it is done within that time; what was thrown there is thrown here then
        bool Done(float seconds);
        // Waits until nothing is at work, and forgets what was thrown there
        void Settle();

    private:
        void Work();

        std::mutex m_lock;
        std::condition_variable m_change;
        std::function<void()> m_what;
        std::exception_ptr m_trouble;
        bool m_busy = false, m_over = false;
        std::thread m_thread; // the last: it uses all of these
    };
}
