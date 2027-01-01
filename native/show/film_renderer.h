#pragma once
// Draws the triangles of a film (flash/drawing.h) over a picture with the port's graphics layer, on Direct3D 12 and Vulkan alike.

#include "drawing.h"
#include "rhi.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace Native::Show
{
    class FilmRenderer
    {
    public:
        struct Found
        {
            Rhi::Texture* texture = nullptr; // null when there is none; then nothing is drawn with it
            bool gamma = false;              // PictureData::gamma
        };
        // Asked every time that a picture is drawn
        using FindPicture = std::function<Found(const Flash::Movie&, const Flash::Picture&)>;

        FilmRenderer(Rhi::Device& device, FindPicture find);
        ~FilmRenderer();
        FilmRenderer(const FilmRenderer&) = delete;
        FilmRenderer& operator=(const FilmRenderer&) = delete;

        // Over what is in `place` of `target`, a render target. The commands are for a view of `width` x `height`, which is stretched over the place.
        // `loading`: as the original shows its loading films. They begin on black, all but plain shapes is drawn darker (to the power of 2.2), and the whole
        // picture is made linear once more as it goes to the window (to the power of 1 / 2.2). All other films are drawn as they are.
        // `samples`: this many to a pixel each way, which makes edges smooth. The alpha of the target stays what it was, unless `with_alpha`: what the film covers
        // becomes solid then, for a picture that something else shows. False: the reason is in Error()
        bool Draw(Rhi::Texture& target, const Rhi::Rect& place, const std::vector<Flash::Command>& commands, float width, float height, bool loading = false, uint32_t samples = 2, bool with_alpha = false);
        Found Find(const Flash::Movie& movie, const Flash::Picture& picture) const { return m_find(movie, picture); }
        const std::string& Error() const { return m_error; }

    private:
        enum class Shape : uint8_t { Triangles, Enlarge, Reduce, Blur, Shade, Lay };
        // What becomes of the stencil, which says where a mask is. In its low bits is how many masks a place is in; its high ones are for masks in what is a mask itself
        enum class Mask : uint8_t { None, Inside, Build, BuildBit, Drop };
        enum class Mix : uint8_t { Replace, ReplaceColor, Over, Add, Keep, Erase, Nothing };
        struct Surface
        {
            std::unique_ptr<Rhi::Texture> texture;
            bool used = false;
        };
        struct OpenMask
        {
            uint8_t bit = 0;     // of one that is in the shape of another; 0 for the others, which are counted
            bool inside = false; // its own shape is done
        };
        struct Layer // where is drawn now
        {
            Rhi::Texture* color = nullptr;
            Rhi::Texture* stencil = nullptr; // made when the first mask comes
            uint8_t masks = 0;               // that what is drawn is in, without those that have a bit
            std::vector<OpenMask> open;
            Rhi::Rect area;
            const Flash::Command* begin = nullptr;
        };
        struct How // of the stencil
        {
            Mask mask;
            uint8_t ref, read, write;
        };
        struct Constants;

        Rhi::Texture* Take(bool stencil);
        void Give(const Rhi::Texture* texture);
        Rhi::Pipeline* PipelineFor(Shape shape, const How& how, Mix mix, Rhi::Format format, bool stencil);
        bool Pass(Shape shape, Rhi::Texture& to, const Rhi::Rect& area, const Constants& constants, Mix mix, Rhi::Texture* stencil = nullptr, const How& how = {});
        void Set(const Constants& constants);
        Rhi::Rect AreaOf(const std::vector<Flash::Command>& commands, size_t begin) const;
        bool Triangles(const Flash::Command& command, Layer& layer);
        static How HowOf(const Layer& layer);
        bool EndLayer(Layer& done, Layer& under);
        bool Commands(const std::vector<Flash::Command>& commands, Rhi::Texture& work);

        Rhi::Device& m_device;
        FindPicture m_find;
        std::string m_error;
        std::map<Shape, std::pair<std::vector<uint8_t>, std::vector<uint8_t>>> m_shaders;
        std::map<std::tuple<Shape, Mask, uint8_t, uint8_t, Mix, Rhi::Format, bool>, std::unique_ptr<Rhi::Pipeline>> m_pipelines;
        std::vector<Surface> m_colors, m_stencils;
        uint32_t m_width = 0, m_height = 0; // of the surfaces
        bool m_loading = false;
        float m_scale_x = 1, m_scale_y = 1; // their pixels to one of the view
    };
}
