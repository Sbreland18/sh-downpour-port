#include "loading_picture.h"

#include "drawn_films.h"

#include <array>
#include <chrono>
#include <variant>

namespace Native::Show
{
    LoadingPicture::LoadingPicture(Rhi::Device& device, FullScreenFilms& films, const std::function<FilmRenderer::Found(const std::u16string& path)>& find)
        : m_device(device), m_films(films), m_renderer(device, [this](const Flash::Movie& movie, const Flash::Picture& picture) {
              const auto known = m_found.find({ &movie, picture.file });
              return known == m_found.end() ? FilmRenderer::Found{} : known->second;
          })
    {
        for (const FullScreenFilms::Known& one : films.Movies())
        {
            const auto keep = [&](const Flash::Picture& picture) {
                if (!picture.file.empty())
                    if (const auto [it, is_new] = m_found.try_emplace({ one.movie.get(), picture.file }); is_new)
                        it->second = find(Scene::PathOfFilmPicture(one.path, picture.file));
            };
            for (const auto& [id, character] : one.movie->characters)
                if (const auto* const picture = std::get_if<Flash::Picture>(&character))
                    keep(*picture);
            for (const auto& [id, sheet] : one.movie->sheets)
                keep(sheet);
        }
    }

    Rhi::Texture* LoadingPicture::Draw(uint32_t width, uint32_t height)
    {
        m_error.clear();
        if (!m_films.Shows())
            return nullptr;
        std::array<float, 2> size{};
        const std::vector<Flash::Command> commands = m_films.Picture(size);
        if (!m_picture || m_picture->Width() != width || m_picture->Height() != height)
        {
            Rhi::TextureDesc desc;
            desc.width = width, desc.height = height, desc.render_target = true, desc.format = Rhi::Format::R8G8B8A8_UNORM, desc.name = "Picture while loading";
            if (!(m_picture = m_device.CreateTexture(desc)))
                return m_error = "no memory for a picture", nullptr;
        }
        constexpr float kBlack[4] = { 0, 0, 0, 1 };
        m_device.ClearTexture(*m_picture, kBlack);
        if (size[0] > 0 && size[1] > 0 && !m_renderer.Draw(*m_picture, { 0, 0, int32_t(width), int32_t(height) }, commands, size[0], size[1], true))
            return m_error = m_renderer.Error(), nullptr;
        return m_picture.get();
    }

    Helper::Helper() : m_thread([this] { Work(); }) {}
    Helper::~Helper()
    {
        {
            const std::lock_guard lock(m_lock);
            m_over = true;
        }
        m_change.notify_all();
        m_thread.join();
    }

    void Helper::Begin(std::function<void()> what)
    {
        {
            const std::lock_guard lock(m_lock);
            m_what = std::move(what), m_busy = true;
        }
        m_change.notify_all();
    }

    bool Helper::Done(float seconds)
    {
        std::exception_ptr trouble;
        {
            std::unique_lock lock(m_lock);
            if (!m_change.wait_for(lock, std::chrono::duration<float>(seconds), [this] { return !m_busy; }))
                return false;
            trouble = std::exchange(m_trouble, nullptr);
        }
        if (trouble)
            std::rethrow_exception(trouble);
        return true;
    }

    void Helper::Work()
    {
        for (;;)
        {
            std::function<void()> what;
            {
                std::unique_lock lock(m_lock);
                m_change.wait(lock, [this] { return m_what || m_over; });
                if (!m_what)
                    return;
                what = std::exchange(m_what, nullptr);
            }
            std::exception_ptr trouble;
            try
            {
                what();
            }
            catch (...)
            {
                trouble = std::current_exception();
            }
            {
                const std::lock_guard lock(m_lock);
                m_trouble = trouble, m_busy = false;
            }
            m_change.notify_all();
        }
    }
}
