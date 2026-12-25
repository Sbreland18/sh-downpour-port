#include "button_glyphs.h"

#include "log.h"

#include <algorithm>
#include <cmath>

namespace
{
    using Kind = ButtonGlyphs::Kind;

    struct Known
    {
        uint64_t identity;
        Kind kind;
    };
    constexpr Known kKnown[] = {
        {0x1F52E3B20B929472ull, Kind::Cross},    // A
        {0xACB2EA95946B80E3ull, Kind::Circle},   // B
        {0xAA4BFCB35A8CD970ull, Kind::Square},   // X
        {0x93459C4658F18FB6ull, Kind::Triangle}, // Y
        {0xA9FAA64C2ABE0749ull, Kind::L1},       // LB
        {0xD0BCC333DC36130Aull, Kind::R1},       // RB
        {0xEF1C08711AB386E6ull, Kind::L2},       // LT
        {0x0328969FBE715604ull, Kind::R2},       // RT
        {0xE1E7F58B3FF6882Full, Kind::L2},       // GT, LT in French
        {0x17B09435FCB09245ull, Kind::R2},       // DT, RT in French
    };

    // Shapes: the distance from a point to a line, in the texels of the title's 32 x 32 pictures.
    struct V2
    {
        float x, y;
    };
    float Segment(V2 p, V2 a, V2 b)
    {
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
        return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy);
    }
    // The lines through `points`, and back to the first.
    template <size_t N>
    float Outline(V2 p, const V2 (&points)[N])
    {
        float d = Segment(p, points[N - 1], points[0]);
        for (size_t i = 1; i < N; i++)
            d = std::min(d, Segment(p, points[i - 1], points[i]));
        return d;
    }
    // The right half of a circle.
    float RightHalf(V2 p, V2 c, float r)
    {
        return p.x >= c.x ? std::fabs(std::hypot(p.x - c.x, p.y - c.y) - r)
                          : std::hypot(p.x - c.x, std::fabs(p.y - c.y) - r);
    }

    constexpr float kLetterHeight = 8.0f;
    // L, R, 1 or 2 with its top left corner at `o`, 4 texels wide.
    float Letter(char letter, V2 p, V2 o)
    {
        const float w = 4.0f, h = kLetterHeight;
        const auto at = [&](float x, float y) { return V2{o.x + x, o.y + y}; };
        switch (letter)
        {
        case 'L': return std::min(Segment(p, at(0, 0), at(0, h)), Segment(p, at(0, h), at(w, h)));
        case 'R':
            return std::min({Segment(p, at(0, h), at(0, 0)), Segment(p, at(0, 0), at(w - 2, 0)), RightHalf(p, at(w - 2, 2), 2.0f),
                             Segment(p, at(w - 2, 4), at(0, 4)), Segment(p, at(1.7f, 4), at(w, h))});
        case '1': return std::min(Segment(p, at(2.2f, 0), at(2.2f, h)), Segment(p, at(2.2f, 0), at(0.4f, 1.6f)));
        default: // 2
            return std::min({Segment(p, at(0, 0), at(w - 2, 0)), RightHalf(p, at(w - 2, 2), 2.0f), Segment(p, at(w - 2, 4), at(1.6f, 4)),
                             Segment(p, at(1.6f, 4), at(0, 5.4f)), Segment(p, at(0, 5.4f), at(0, h)), Segment(p, at(0, h), at(w, h))});
        }
    }

    // Distance to the nearest line of a prompt, less half the line's width.
    float Lines(Kind kind, V2 p)
    {
        constexpr V2 c{16.0f, 16.0f};
        constexpr float kFrame = 1.0f, kSymbol = 1.15f;
        const float ring = std::fabs(std::hypot(p.x - c.x, p.y - c.y) - 10.0f) - kFrame;
        switch (kind)
        {
        case Kind::Cross:
            return std::min(ring, std::min(Segment(p, {12.4f, 12.4f}, {19.6f, 19.6f}), Segment(p, {12.4f, 19.6f}, {19.6f, 12.4f})) - kSymbol);
        case Kind::Circle: return std::min(ring, std::fabs(std::hypot(p.x - c.x, p.y - c.y) - 4.5f) - kSymbol);
        case Kind::Square: return std::min(ring, Outline(p, {{12.2f, 12.2f}, {19.8f, 12.2f}, {19.8f, 19.8f}, {12.2f, 19.8f}}) - kSymbol);
        case Kind::Triangle: return std::min(ring, Outline(p, {{16.0f, 10.8f}, {20.8f, 18.9f}, {11.2f, 18.9f}}) - kSymbol);
        default: break;
        }
        // Bumpers and triggers: the shape for the left side; the right side is its mirror image.
        const bool right = kind == Kind::R1 || kind == Kind::R2, trigger = kind == Kind::L2 || kind == Kind::R2;
        const V2 q{right ? 32.0f - p.x : p.x, p.y};
        const float frame = trigger ? Outline(q, {{9.5f, 5.5f}, {24.0f, 5.5f}, {25.5f, 7.0f}, {25.5f, 23.0f}, {22.5f, 26.5f},
                                                  {8.0f, 26.5f}, {10.3f, 21.0f}, {11.0f, 15.0f}, {10.6f, 9.5f}})
                                    : Outline(q, {{11.5f, 8.0f}, {26.5f, 8.0f}, {28.0f, 9.5f}, {28.0f, 22.5f}, {26.5f, 24.0f},
                                                  {5.5f, 24.0f}, {4.0f, 22.5f}, {4.3f, 17.0f}, {7.0f, 11.0f}});
        const V2 o = trigger ? V2{right ? 9.6f : 13.9f, 10.5f} : V2{11.0f, 12.0f};
        const float scale = trigger ? 0.85f : 1.0f;
        const V2 t{(p.x - o.x) / scale, (p.y - o.y) / scale};
        const float text = scale * std::min(Letter(right ? 'R' : 'L', t, {0, 0}), Letter(trigger ? '2' : '1', t, {6.0f, 0}));
        return std::min(frame - kFrame, text - 0.9f);
    }
}

bool ButtonGlyphs::Match(uint64_t identity, Kind& kind)
{
    for (const Known& k : kKnown)
        if (k.identity == identity)
        {
            kind = k.kind;
            return true;
        }
    return false;
}

std::vector<uint8_t> ButtonGlyphs::Draw(Kind kind)
{
    constexpr float kTexel = 32.0f / float(kSize); // of the title's, per pixel drawn
    std::vector<uint8_t> alpha(size_t(kSize) * kSize);
    for (uint32_t y = 0; y < kSize; y++)
        for (uint32_t x = 0; x < kSize; x++)
        {
            // The edge of a line is one of the title's texels wide, as soft as in its pictures.
            const float d = Lines(kind, {(float(x) + 0.5f) * kTexel, (float(y) + 0.5f) * kTexel});
            alpha[size_t(y) * kSize + x] = uint8_t(std::lround(255.0f * std::clamp(0.5f - d, 0.0f, 1.0f)));
        }
    return alpha;
}

const MaterialOverrides::Image& ButtonGlyphs::PlayStation(Kind kind)
{
    auto it = m_made.find(kind);
    if (it == m_made.end())
    {
        const std::vector<uint8_t> alpha = Draw(kind);
        MaterialOverrides::Image image;
        image.format = Rhi::Format::R8G8B8A8_UNORM;
        image.width = image.height = kSize;
        image.row_pitch = kSize * 4;
        image.data.assign(alpha.size() * 4, 255);
        for (size_t i = 0; i < alpha.size(); i++)
            image.data[i * 4 + 3] = alpha[i];
        it = m_made.emplace(kind, std::move(image)).first;
        LOG_GPU(INFO, "Button prompts: PlayStation %s drawn", Name(kind));
    }
    return it->second;
}

const char* ButtonGlyphs::Name(Kind kind)
{
    switch (kind)
    {
    case Kind::Cross: return "cross (A)";
    case Kind::Circle: return "circle (B)";
    case Kind::Square: return "square (X)";
    case Kind::Triangle: return "triangle (Y)";
    case Kind::L1: return "L1 (LB)";
    case Kind::R1: return "R1 (RB)";
    case Kind::L2: return "L2 (LT)";
    default: return "R2 (RT)";
    }
}
