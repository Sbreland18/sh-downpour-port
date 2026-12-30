#pragma once
// What is in a Flash movie, as the game's interface has them (SWF 8 to 10 with ActionScript 2, exported by Scaleform's tool: "GFX"). The file format is
// Adobe's published "SWF File Format Specification"; the few tags of the exporter (1000 and up) are read as this game's files have them.

#include "scalar_math.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace Native::Flash
{
    constexpr float kTwips = 20.0f; // to a pixel; everything in a file is measured in them

    struct Point
    {
        float x = 0, y = 0;
        bool operator==(const Point&) const = default;
    };
    struct Box
    {
        float left = 0, top = 0, right = 0, bottom = 0;
        bool operator==(const Box&) const = default;
    };
    // x' = a x + c y + tx, y' = b x + d y + ty
    struct Placing
    {
        float a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
        // Rounded where the original rounds: 82E7F9A8 and 82E7FB20
        Point operator()(Point p) const { return { MulAdd(c, p.y, a * p.x) + tx, MulAdd(b, p.x, d * p.y) + ty }; }
        // First `other`, then this one
        Placing operator*(const Placing& o) const
        {
            return { MulAdd(o.b, c, o.a * a), MulAdd(o.b, d, o.a * b), MulAdd(c, o.d, a * o.c), MulAdd(d, o.d, b * o.c), MulAdd(c, o.ty, a * o.tx) + tx, MulAdd(d, o.ty, b * o.tx) + ty };
        }
        bool operator==(const Placing&) const = default;
    };
    struct Color
    {
        uint8_t r = 0, g = 0, b = 0, a = 255;
        bool operator==(const Color&) const = default;
    };
    struct Tint // red, green, blue, alpha: times `by`, and then `plus` (of 255)
    {
        std::array<float, 4> by{ 1, 1, 1, 1 }, plus{};
        bool operator==(const Tint&) const = default;
    };

    // ---- Shapes ----

    struct GradientStop
    {
        uint8_t at = 0;
        Color color;
    };
    struct Fill
    {
        enum Kind : uint8_t { Solid = 0x00, Linear = 0x10, Radial = 0x12, Focal = 0x13, Tiled = 0x40, Clipped = 0x41, TiledHard = 0x42, ClippedHard = 0x43 };
        Kind kind = Solid;
        Color color;
        Placing placing;                 // of a gradient or a picture
        std::vector<GradientStop> stops;
        uint8_t spread = 0, blend = 0;
        float focus = 0;
        uint16_t picture = 0;
    };
    struct Line
    {
        uint16_t width = 0;
        Color color;
        std::optional<Fill> fill;
        uint8_t start = 0, end = 0, join = 0; // round, none, square; round, bevel, miter
        float miter = 3;
        bool keeps_width_x = false, keeps_width_y = false, open = false;
    };
    struct Edge
    {
        Point from, by, to; // `by` steers a curve; the middle of a straight one
        bool curved = false;
        int32_t left = 0, right = 0, line = 0; // styles, from 1; 0 is none. `left` is the file's fill 0
    };
    struct Outline
    {
        std::vector<Fill> fills;
        std::vector<Line> lines;
        std::vector<Edge> edges;
        std::vector<size_t> layers; // the first edge of each that lies over what is before it
    };
    struct Shape
    {
        Box bounds;
        Outline outline;
        bool by_winding = false;
    };
    struct Morph // one shape that becomes another
    {
        Box from_bounds, to_bounds;
        Outline from, to; // with the same edges
    };

    // ---- Letters ----

    struct Font
    {
        std::u16string name;
        bool bold = false, italic = false, has_layout = false;
        float units = 1024 * kTwips; // to an em
        float ascent = 0, descent = 0, leading = 0;
        std::vector<Outline> glyphs;
        std::vector<char16_t> codes;
        std::vector<float> advances;
        std::map<std::pair<char16_t, char16_t>, float> kerning;
        int32_t GlyphOf(char16_t code) const; // or -1
    };
    struct FixedText
    {
        struct Letter
        {
            uint32_t glyph;
            float advance;
        };
        struct Run
        {
            uint16_t font = 0;
            Color color;
            float height = 0, x = 0, y = 0;
            std::vector<Letter> letters;
        };
        Box bounds;
        Placing placing;
        std::vector<Run> runs;
    };
    struct FieldText // text that scripts may change
    {
        Box bounds;
        bool wraps = false, multiline = false, password = false, read_only = false, auto_size = false, selectable = true, border = false, html = false, outlines = false;
        uint16_t font = 0;
        std::u16string font_class, variable, text;
        float height = 240;
        Color color;
        int32_t most = 0; // letters; 0 is no limit
        uint8_t align = 0; // left, right, center, justify
        float left = 0, right = 0, indent = 0, leading = 0;
        bool spaced = false; // it says how far its lines are apart; else its letters do
    };

    // ---- Pictures ----

    struct Picture // a texture of its own
    {
        std::u16string name, file;
        uint16_t format = 0, width = 0, height = 0;
    };
    struct PictureCrop // a part of one
    {
        uint16_t picture = 0; // of `Movie::sheets`
        Box part;
    };

    // ---- What happens in a frame ----

    using Code = std::span<const uint8_t>; // of the file, which the movie keeps

    struct KeyCode
    {
        uint32_t events = 0; // the file's bits, see ClipEvent
        uint8_t key = 0;
        Code code;
    };
    struct Filter
    {
        uint8_t kind = 0; // shadow, blur, glow, bevel, gradient glow, convolution, colors, gradient bevel
        Color color;
        float blur_x = 0, blur_y = 0, angle = 0, distance = 0, strength = 0;
        uint8_t flags = 0;
        std::array<float, 20> colors{};
    };
    struct Place
    {
        uint16_t depth = 0;
        bool moves = false; // what is there already
        std::optional<uint16_t> character, ratio, clip_depth;
        std::optional<Placing> placing;
        std::optional<Tint> tint;
        std::optional<std::u16string> name;
        std::optional<std::vector<Filter>> filters;
        std::optional<uint8_t> blend;
        std::vector<KeyCode> events;
    };
    struct Remove
    {
        uint16_t depth = 0;
    };
    struct Script
    {
        Code code;
    };
    struct BeginScript // runs once, before the frame that it is in
    {
        uint16_t sprite = 0;
        Code code;
    };
    using Step = std::variant<Place, Remove, Script, BeginScript>;
    struct Timeline
    {
        std::vector<std::vector<Step>> frames;
        std::map<std::u16string, uint16_t> labels; // the number of the frame, from 0
    };
    struct Sprite
    {
        Timeline timeline;
        std::optional<Box> grid; // what grows when it is stretched, in nine parts
    };

    using Character = std::variant<Shape, Morph, Font, FixedText, FieldText, Picture, PictureCrop, Sprite>;

    struct Import
    {
        std::u16string file, name;
        uint16_t as = 0;
    };

    struct Movie
    {
        std::vector<uint8_t> bytes; // which all `Code` is in
        uint8_t version = 8;
        Box bounds;
        float rate = 30;
        Color back{ 255, 255, 255, 255 };
        std::u16string name;
        std::map<uint16_t, Character> characters;
        std::map<uint16_t, Box> grids; // also of what is no sprite
        std::map<std::u16string, uint16_t> exports;
        std::vector<Import> imports;
        std::vector<Picture> gradients;
        std::map<uint16_t, Picture> sheets; // pictures that `PictureCrop`s are cut from. Their numbers are their own
        Timeline timeline;

        const Character* Find(uint16_t id) const;
        template <typename T>
        const T* As(uint16_t id) const
        {
            const Character* const one = Find(id);
            return one ? std::get_if<T>(one) : nullptr;
        }
    };

    // The bytes begin with "GFX" or "FWS". Throws FormatError.
    std::shared_ptr<const Movie> ReadMovie(std::span<const uint8_t> bytes);
}
