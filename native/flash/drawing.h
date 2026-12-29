#pragma once
// What a movie looks like now: a list of triangles with what they are filled with, from back to front, for whatever draws them.

#include "playback.h"
#include "triangles.h"

#include <map>
#include <memory>
#include <vector>

namespace Native::Flash
{
    struct Paint
    {
        Fill::Kind kind = Fill::Solid;
        Color color;                              // of Solid
        bool letters = false;                     // Solid, of a text
        std::vector<GradientStop> stops;          // of a gradient
        uint8_t spread = 0;                       // what is beyond its ends: the last color, mirrored, again
        float focus = 0;                          // from -1 to 1, of Focal
        std::shared_ptr<const Movie> movie;       // of a picture
        const Picture* picture = nullptr;
        Box part;                                 // of the picture, from 0 to 1
        bool Repeats() const { return kind == Fill::Tiled || kind == Fill::TiledHard; }
    };
    struct Corner
    {
        float x, y; // in pixels of the view
        float u, v; // Linear: u from 0 to 1. Radial, Focal: from -1 to 1 both ways, 1 at the last color. A picture: from 0 to 1 over `part`
    };
    struct Command
    {
        // A mask: its triangles are between MaskBegins and MaskInside, and then up to MaskEnds only what is where they are is seen. A layer: what is in it is drawn
        // by itself, changed by the filters, and then put in its place
        enum Kind : uint8_t { Triangles, MaskBegins, MaskInside, MaskEnds, LayerBegins, LayerEnds };
        Kind kind = Triangles;
        std::vector<Corner> corners;
        std::vector<uint32_t> triangles;
        Paint paint;
        Tint tint;
        uint8_t blend = 0;           // 0 and 1: over what is there; 2 layer, 3 multiply, 4 screen, 5 lighten, 6 darken, 7 difference, 8 add, 9 subtract, 10 invert, 11 alpha, 12 erase, 13 overlay, 14 hard light
        std::vector<Filter> filters; // of a layer
        float scale = 1;             // pixels of the view to one of the filters
    };
    Tint Combined(const Tint& outer, const Tint& inner);

    class Drawer
    {
    public:
        std::vector<Command> Draw(Playback& play);

    private:
        struct Part
        {
            Mesh mesh;
            Paint paint;
            Placing paint_place; // from the shape to u and v
        };
        struct Key
        {
            const void* what;
            uint32_t which; // a glyph's number, or how far a shape has changed
            int32_t scale;  // a power of 2
            auto operator<=>(const Key&) const = default;
        };
        struct State
        {
            Placing place; // to the view
            Tint tint;
            uint8_t blend = 0;
            // Of a clip that is stretched in nine parts: what is right in it, before it is stretched, goes through these
            const Box* grid = nullptr;
            Box grid_bounds;
            float grid_x = 1, grid_y = 1; // how far it is stretched
            bool as_mask = false;
        };

        const std::vector<Part>& PartsOf(const Origin& origin, uint16_t ratio, float scale);
        std::vector<Part> Take(const Outline& outline, const std::shared_ptr<const Movie>& movie, float scale) const;
        Paint PaintOf(const Fill& fill, const std::shared_ptr<const Movie>& movie, Placing& place) const;
        void DrawItem(Item& item, const State& in);
        void DrawInside(Clip& clip, const State& in);
        void DrawParts(const std::vector<Part>& parts, const Placing& place, const State& in);
        void DrawFixed(const Origin& origin, const FixedText& text, const State& in);
        void DrawField(Field& field, const State& in);
        const Mesh& Glyph(const Font& font, int32_t glyph, float scale);
        void Add(const Mesh& mesh, const Paint& paint, const Placing& paint_place, const Placing& place, const State& in);
        void Tell(Command::Kind kind);

        Playback* m_play = nullptr;
        std::vector<Command> m_out;
        std::map<Key, std::vector<Part>> m_parts;
        std::map<Key, Mesh> m_glyphs;
    };
}
