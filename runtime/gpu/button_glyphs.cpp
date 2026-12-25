#include "button_glyphs.h"

#include "log.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>

#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#endif
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <imstb_truetype.h>
#ifdef __clang__
#pragma clang diagnostic pop
#endif

namespace
{
    using Kind = ButtonGlyphs::Kind;

    struct Known
    {
        uint64_t identity;
        Kind kind;
    };
    // The names are the title's: InputIconResources_Xenon.Bitmaps.x360_button_a, and so on.
    constexpr Known kKnown[] = {
        {0x59C2DB3F74A25602ull, Kind::A},          {0x7DB4E919E5473187ull, Kind::A}, // the second is x360_button_a, not in Bitmaps
        {0xD87564C3BE0CC959ull, Kind::B},          {0x4CE56F13EEB8DAE5ull, Kind::B},
        {0x52D7E6ADA50D94D8ull, Kind::X},          {0xDDEB2DB4FC519A2Cull, Kind::X},
        {0xBD33B3AE8EC816FCull, Kind::Y},          {0x961E49423F16363Full, Kind::Y},
        {0x48DABD53E41BF812ull, Kind::LB},         {0x029302983597627Bull, Kind::RB},
        {0xC85A509F0D821208ull, Kind::LT},         {0xF3903C5A0FECAE0Cull, Kind::RT},
        {0xA6A53BEA0BA21D38ull, Kind::Back},       {0x9F3B567C985E8213ull, Kind::Start},
        {0x7218B9AC901B658Full, Kind::DpadUp},     {0x3B237B3C1595B2F5ull, Kind::DpadDown},
        {0x249F687E68F132FAull, Kind::DpadLeft},   {0xA9C044F91977AA80ull, Kind::DpadRight},
        {0x0A5A454395392CA7ull, Kind::LeftStick},  {0x81A3ED44A4F5F39Eull, Kind::LeftUp},
        {0x55C17B56120596EDull, Kind::LeftDown},   {0xF5EC3F166A612F6Aull, Kind::LeftLeft},
        {0x45B198F80D8BFBFBull, Kind::LeftRight},  {0xAD422BE3822A9DDFull, Kind::LeftUpDown},
        {0x02A894C50CF9B434ull, Kind::LeftShake},  {0x05A596110EDD1157ull, Kind::RightStick},
        {0x7262A71748AF7D39ull, Kind::RightUp},    {0x0710049882266045ull, Kind::RightDown},
        {0xEB68B341A9A84F3Aull, Kind::RightLeft},  {0x89B83BC8790CE475ull, Kind::RightRight},
        {0x897FBC582138366Cull, Kind::RightUpDown}, {0x955A7F80651C840Dull, Kind::RightShake},
    };

    struct V2
    {
        float x, y;
    };
    struct Colour
    {
        float r, g, b; // 0..1
    };
    constexpr float kUnits = 64.0f; // shapes are in the texels of the title's 64 x 64 pictures

    // Signed distances: below 0 inside.
    float Box(V2 p, V2 centre, V2 half, float round)
    {
        const float x = std::fabs(p.x - centre.x) - half.x + round, y = std::fabs(p.y - centre.y) - half.y + round;
        return std::hypot(std::max(x, 0.0f), std::max(y, 0.0f)) + std::min(std::max(x, y), 0.0f) - round;
    }
    float Disc(V2 p, V2 centre, float radius)
    {
        return std::hypot(p.x - centre.x, p.y - centre.y) - radius;
    }
    float Segment(V2 p, V2 a, V2 b)
    {
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
        return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy);
    }
    // A triangle that points along (dx, dy), `size` from its centre to its tip.
    float Arrow(V2 p, V2 c, float dx, float dy, float size)
    {
        const float along = (p.x - c.x) * dx + (p.y - c.y) * dy, across = std::fabs((p.y - c.y) * dx - (p.x - c.x) * dy);
        return std::max(-along - size * 0.6f, (along + across * 1.1f - size) * 0.67f);
    }

    // Wear, like the title's own pictures: smooth noise in -1..1.
    float Noise(float x, float y)
    {
        const auto at = [](int i, int j) {
            uint32_t h = uint32_t(i) * 0x9E3779B1u ^ uint32_t(j) * 0x85EBCA77u;
            h = (h ^ h >> 15) * 0xC2B2AE3Du;
            return float((h ^ h >> 13) & 0xFFFF) / 32767.5f - 1.0f;
        };
        const float fx = std::floor(x), fy = std::floor(y), tx = x - fx, ty = y - fy;
        const int i = int(fx), j = int(fy);
        return (at(i, j) * (1 - tx) + at(i + 1, j) * tx) * (1 - ty) + (at(i, j + 1) * (1 - tx) + at(i + 1, j + 1) * tx) * ty;
    }

    class Canvas
    {
    public:
        Canvas() : m_rgba(size_t(kPixels) * kPixels * 4) {}
        // Paints `colour` where `distance` is below 0, its edge a texel wide; `wear` darkens it in patches.
        void Fill(const std::function<float(V2)>& distance, Colour colour, float wear = 0.0f, float light = 0.0f)
        {
            for (int y = 0; y < kPixels; y++)
                for (int x = 0; x < kPixels; x++)
                {
                    const V2 p{(float(x) + 0.5f) * kStep, (float(y) + 0.5f) * kStep};
                    const float cover = std::clamp(0.5f - distance(p), 0.0f, 1.0f);
                    if (cover <= 0)
                        continue;
                    const float rough = 0.6f * Noise(p.x * 0.23f, p.y * 0.23f) + 0.4f * Noise(p.x * 0.8f + 50, p.y * 0.8f);
                    const float shade = 1.0f + wear * rough + light * (0.5f - p.y / kUnits);
                    Blend(x, y, {colour.r * shade, colour.g * shade, colour.b * shade}, cover);
                }
        }
        void Blend(int x, int y, Colour c, float cover)
        {
            if (x < 0 || y < 0 || x >= kPixels || y >= kPixels)
                return;
            float* d = &m_rgba[(size_t(y) * kPixels + size_t(x)) * 4];
            const float a = cover + d[3] * (1 - cover);
            if (a <= 0)
                return;
            const float src[3] = {c.r, c.g, c.b};
            for (int k = 0; k < 3; k++)
                d[k] = (std::clamp(src[k], 0.0f, 1.0f) * cover + d[k] * d[3] * (1 - cover)) / a;
            d[3] = a;
        }
        std::vector<uint8_t> Texels() const
        {
            std::vector<uint8_t> out(m_rgba.size());
            for (size_t i = 0; i < out.size(); i++)
                out[i] = uint8_t(std::lround(255.0f * m_rgba[i]));
            return out;
        }
        static constexpr int kPixels = int(ButtonGlyphs::kSize);
        static constexpr float kStep = kUnits / float(kPixels);

    private:
        std::vector<float> m_rgba;
    };

    // A bold face of the system's.
    const stbtt_fontinfo* Font()
    {
        static std::vector<uint8_t> file;
        static stbtt_fontinfo info;
        static const bool ok = [] {
            for (const char* path : {"C:\\Windows\\Fonts\\arialbd.ttf", "C:\\Windows\\Fonts\\segoeuib.ttf",
                                     "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
                                     "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
                                     "/usr/share/fonts/liberation/LiberationSans-Bold.ttf", "/usr/share/fonts/noto/NotoSans-Bold.ttf"})
            {
                FILE* f = std::fopen(path, "rb");
                if (f == nullptr)
                    continue;
                file.clear();
                uint8_t block[65536];
                for (size_t n; (n = std::fread(block, 1, sizeof(block), f)) > 0;)
                    file.insert(file.end(), block, block + n);
                std::fclose(f);
                if (const int offset = stbtt_GetFontOffsetForIndex(file.data(), 0); offset >= 0 && stbtt_InitFont(&info, file.data(), offset) != 0)
                    return true;
            }
            return false;
        }();
        return ok ? &info : nullptr;
    }

    // `text` centred on `c`, its capitals `height` tall or less, so that it is no wider than `width`.
    bool Text(Canvas& canvas, const std::string& text, V2 c, float height, float width, Colour colour)
    {
        const stbtt_fontinfo* font = Font();
        if (font == nullptr || text.empty())
            return false;
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetCodepointBox(font, 'H', &x0, &y0, &x1, &y1);
        const float capital = float(std::max(1, y1));
        const auto advance = [&](size_t i) {
            int wide = 0, bearing = 0;
            stbtt_GetCodepointHMetrics(font, uint8_t(text[i]), &wide, &bearing);
            return float(wide + (i + 1 < text.size() ? stbtt_GetCodepointKernAdvance(font, uint8_t(text[i]), uint8_t(text[i + 1])) : 0));
        };
        float total = 0;
        for (size_t i = 0; i < text.size(); i++)
            total += advance(i);
        const float unit = std::min(height / capital, width / std::max(1.0f, total)); // texels per font unit
        const float scale = unit / Canvas::kStep;
        float x = (c.x - total * unit / 2) / Canvas::kStep;
        const float base = (c.y + capital * unit / 2) / Canvas::kStep;
        for (size_t i = 0; i < text.size(); i++)
        {
            int w = 0, h = 0, left = 0, top = 0;
            const float shift = x - std::floor(x);
            if (uint8_t* bits = stbtt_GetCodepointBitmapSubpixel(font, scale, scale, shift, 0, uint8_t(text[i]), &w, &h, &left, &top))
            {
                for (int v = 0; v < h; v++)
                    for (int u = 0; u < w; u++)
                        if (bits[v * w + u] != 0)
                            canvas.Blend(int(std::floor(x)) + left + u, int(std::lround(base)) + top + v, colour, float(bits[v * w + u]) / 255.0f);
                stbtt_FreeBitmap(bits, nullptr);
            }
            x += advance(i) * scale;
        }
        return true;
    }

    constexpr Colour kMetal{0.74f, 0.75f, 0.74f}, kInk{0.09f, 0.09f, 0.10f}, kRim{0.06f, 0.06f, 0.07f};

    // A metal plate with a dark edge.
    void Plate(Canvas& canvas, V2 c, V2 half, float round, Colour colour = kMetal)
    {
        canvas.Fill([&](V2 p) { return Box(p, c, {half.x + 1.6f, half.y + 1.6f}, round + 1.6f); }, kRim);
        canvas.Fill([&](V2 p) { return Box(p, c, half, round); }, colour, 0.16f, 0.35f);
        canvas.Fill([&](V2 p) { return std::fabs(Box(p, c, {half.x - 1.2f, half.y - 1.2f}, round)) - 0.5f; }, {0.90f, 0.91f, 0.90f}, 0.2f);
    }

    std::string Short(const std::string& input)
    {
        static const std::map<std::string, std::string> names = {
            {"Left Shift", "SHIFT"}, {"Right Shift", "SHIFT"}, {"Left Ctrl", "CTRL"}, {"Right Ctrl", "CTRL"}, {"Left Alt", "ALT"},
            {"Right Alt", "ALT"}, {"Return", "ENTER"}, {"Escape", "ESC"}, {"Backspace", "BKSP"}, {"PageUp", "PGUP"}, {"PageDown", "PGDN"},
            {"Delete", "DEL"}, {"Insert", "INS"}, {"CapsLock", "CAPS"}, {"Keypad Enter", "ENTER"}};
        if (const auto it = names.find(input); it != names.end())
            return it->second;
        std::string out;
        for (const char ch : input)
            out += char(std::toupper(uint8_t(ch)));
        return out.starts_with("KEYPAD ") ? "NUM" + out.substr(6) : out;
    }

    // A mouse; `button` 1 left, 2 middle, 3 right is marked, 0 none.
    void Mouse(Canvas& canvas, V2 c, float size, int button)
    {
        const V2 half{size * 0.62f, size};
        const float round = half.x * 0.95f, split = c.y - size * 0.12f;
        const auto body = [&](V2 p) { return Box(p, c, half, round); };
        canvas.Fill([&](V2 p) { return body(p) - 1.8f; }, kRim);
        canvas.Fill(body, kMetal, 0.12f, 0.35f);
        constexpr Colour kMark{0.62f, 0.10f, 0.08f};
        if (button == 1 || button == 3)
            canvas.Fill([&](V2 p) { return std::max({body(p), p.y - split, button == 1 ? p.x - c.x : c.x - p.x}); }, kMark, 0.1f, 0.2f);
        canvas.Fill([&](V2 p) { return std::max(body(p), std::min(std::max(std::fabs(p.x - c.x), p.y - split), std::fabs(p.y - split)) - 0.8f); }, kRim);
        const auto wheel = [&](V2 p) { return Box(p, {c.x, c.y - size * 0.5f}, {size * 0.13f, size * 0.24f}, size * 0.13f); };
        canvas.Fill([&](V2 p) { return wheel(p) - 1.0f; }, kRim);
        canvas.Fill(wheel, button == 2 ? kMark : Colour{0.45f, 0.45f, 0.45f});
    }

    // One input, in a square of 2 x `half` about `c`; false if it cannot be drawn.
    bool Input(Canvas& canvas, const std::string& input, V2 c, float half)
    {
        if (input.empty())
            return false;
        if (input.starts_with("Mouse "))
        {
            const std::string which = input.substr(6);
            Mouse(canvas, c, half, which == "Left" ? 1 : which == "Middle" ? 2 : which == "Right" ? 3 : 0);
            return which[0] != 'X' || Text(canvas, which, {c.x, c.y + half * 0.4f}, half * 0.4f, half, kInk);
        }
        const std::string text = Short(input);
        const int arrow = input == "Up" ? 1 : input == "Down" ? 2 : input == "Left" ? 3 : input == "Right" ? 4 : 0;
        const bool wide = arrow == 0 && text.size() > 2;
        Plate(canvas, c, {half - 1.6f, wide ? half * 0.62f : half - 1.6f}, half * 0.2f);
        if (arrow != 0)
        {
            const float dx = arrow == 3 ? -1.0f : arrow == 4 ? 1.0f : 0.0f, dy = arrow == 1 ? -1.0f : arrow == 2 ? 1.0f : 0.0f;
            canvas.Fill([&](V2 p) { return Arrow(p, c, dx, dy, half * 0.4f); }, kInk);
            return true;
        }
        return Text(canvas, text, c, half * (wide ? 0.6f : 0.95f), half * 1.55f, kInk);
    }

    bool Keyboard(Canvas& canvas, Kind kind, const ButtonGlyphs::Labels& labels)
    {
        const auto label = [&](const char* control) {
            const auto it = labels.find(control);
            return it == labels.end() ? std::string() : it->second;
        };
        const auto one = [&](const char* control) { return Input(canvas, label(control), {32, 32}, 27); };
        const auto two = [&](const char* a, const char* b, V2 ca, V2 cb) {
            const std::string la = label(a), lb = label(b);
            return !la.empty() && !lb.empty() && Input(canvas, la, ca, 14.5f) && Input(canvas, lb, cb, 14.5f);
        };
        switch (kind)
        {
        case Kind::A: return one("A");
        case Kind::B: return one("B");
        case Kind::X: return one("X");
        case Kind::Y: return one("Y");
        case Kind::LB: return one("LB");
        case Kind::RB: return one("RB");
        case Kind::LT: return one("LeftTrigger");
        case Kind::RT: return one("RightTrigger");
        case Kind::Back: return one("Back");
        case Kind::Start: return one("Start");
        case Kind::DpadUp: return one("DpadUp");
        case Kind::DpadDown: return one("DpadDown");
        case Kind::DpadLeft: return one("DpadLeft");
        case Kind::DpadRight: return one("DpadRight");
        case Kind::LeftUp: return one("MoveForward");
        case Kind::LeftDown: return one("MoveBack");
        case Kind::LeftLeft: return one("MoveLeft");
        case Kind::LeftRight: return one("MoveRight");
        case Kind::LeftUpDown: return two("MoveForward", "MoveBack", {32, 16.5f}, {32, 47.5f});
        case Kind::LeftShake: return two("MoveLeft", "MoveRight", {16.5f, 32}, {47.5f, 32});
        case Kind::LeftStick:
        {
            const struct
            {
                const char* control;
                V2 at;
            } keys[] = {{"MoveForward", {32, 21.5f}}, {"MoveLeft", {12, 42.5f}}, {"MoveBack", {32, 42.5f}}, {"MoveRight", {52, 42.5f}}};
            for (const auto& key : keys)
                if (!Input(canvas, label(key.control), key.at, 10.0f))
                    return false;
            return true;
        }
        default: break;
        }
        // The right stick is the mouse.
        const bool up = kind == Kind::RightUp || kind == Kind::RightUpDown, down = kind == Kind::RightDown || kind == Kind::RightUpDown;
        const bool left = kind == Kind::RightLeft || kind == Kind::RightShake, right = kind == Kind::RightRight || kind == Kind::RightShake;
        Mouse(canvas, {32, 32}, up || down || left || right ? 17.0f : 26.0f, 0);
        const auto arrow = [&](V2 at, float dx, float dy) {
            canvas.Fill([&](V2 p) { return Arrow(p, at, dx, dy, 6.5f) - 1.4f; }, kRim);
            canvas.Fill([&](V2 p) { return Arrow(p, at, dx, dy, 6.5f); }, {0.93f, 0.93f, 0.90f});
        };
        if (up)
            arrow({32, 9.5f}, 0, -1);
        if (down)
            arrow({32, 54.5f}, 0, 1);
        if (left)
            arrow({10, 32}, -1, 0);
        if (right)
            arrow({54, 32}, 1, 0);
        return true;
    }

    bool PlayStation(Canvas& canvas, Kind kind)
    {
        const auto plate = [&](const char* first, const char* second, V2 half) {
            Plate(canvas, {32, 32}, half, 2.5f);
            return second == nullptr ? Text(canvas, first, {32, 32}, 15, half.x * 1.7f, kInk)
                                     : Text(canvas, first, {32, 21}, 14, half.x * 1.6f, kInk) && Text(canvas, second, {32, 43}, 14, half.x * 1.6f, kInk);
        };
        switch (kind)
        {
        case Kind::LB: return plate("L1", nullptr, {26, 14});
        case Kind::RB: return plate("R1", nullptr, {26, 14});
        case Kind::LT: return plate("L", "2", {12.5f, 25.5f});
        case Kind::RT: return plate("R", "2", {12.5f, 25.5f});
        case Kind::Back: return plate("SELECT", nullptr, {27.5f, 11});
        case Kind::Start: return plate("START", nullptr, {27.5f, 11});
        case Kind::A:
        case Kind::B:
        case Kind::X:
        case Kind::Y: break;
        default: return false; // the sticks and the D-pad are alike on both controllers
        }
        constexpr V2 c{32, 32};
        canvas.Fill([&](V2 p) { return Disc(p, c, 26.5f); }, kRim);
        canvas.Fill([&](V2 p) { return Disc(p, c, 24.8f); }, {0.20f, 0.20f, 0.22f}, 0.35f, 0.7f);
        constexpr float kLine = 2.3f;
        std::function<float(V2)> symbol;
        Colour colour{};
        switch (kind)
        {
        case Kind::A: // cross
            symbol = [](V2 p) { return std::min(Segment(p, {22, 22}, {42, 42}), Segment(p, {22, 42}, {42, 22})) - kLine; };
            colour = {0.52f, 0.66f, 0.88f};
            break;
        case Kind::B: // circle
            symbol = [c](V2 p) { return std::fabs(Disc(p, c, 12.5f)) - kLine; };
            colour = {0.86f, 0.33f, 0.33f};
            break;
        case Kind::X: // square
            symbol = [c](V2 p) { return std::fabs(Box(p, c, {11, 11}, 0.5f)) - kLine; };
            colour = {0.83f, 0.52f, 0.76f};
            break;
        default: // triangle
            symbol = [](V2 p) {
                constexpr V2 a{32, 17}, b{46, 40.5f}, d{18, 40.5f};
                return std::min({Segment(p, a, b), Segment(p, b, d), Segment(p, d, a)}) - kLine;
            };
            colour = {0.32f, 0.74f, 0.60f};
            break;
        }
        canvas.Fill([&](V2 p) { return symbol(p) - 1.2f; }, {0.05f, 0.05f, 0.06f});
        canvas.Fill(symbol, colour, 0.18f, 0.25f);
        return true;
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

std::vector<uint8_t> ButtonGlyphs::Draw(Set set, Kind kind, const Labels& labels)
{
    Canvas canvas;
    const bool drawn = set == Set::Keyboard ? Keyboard(canvas, kind, labels) : set == Set::PlayStation && PlayStation(canvas, kind);
    return drawn ? canvas.Texels() : std::vector<uint8_t>();
}

void ButtonGlyphs::SetLabels(Labels labels)
{
    m_labels = std::move(labels);
    std::erase_if(m_made, [](const auto& made) { return made.first.first == Set::Keyboard; });
}

const MaterialOverrides::Image* ButtonGlyphs::Get(Set set, Kind kind)
{
    if (set == Set::Xbox)
        return nullptr;
    const auto [it, added] = m_made.try_emplace({set, kind});
    if (added)
    {
        MaterialOverrides::Image& image = it->second;
        image.format = Rhi::Format::R8G8B8A8_UNORM;
        image.width = image.height = kSize;
        image.row_pitch = kSize * 4;
        image.data = Draw(set, kind, m_labels);
        LOG_GPU(INFO, "Button prompts: %s for %s %s", Name(set), Name(kind), image.data.empty() ? "not drawn, the game's own stays" : "drawn");
    }
    return it->second.data.empty() ? nullptr : &it->second;
}

const char* ButtonGlyphs::Name(Set set)
{
    return set == Set::PlayStation ? "PlayStation" : set == Set::Keyboard ? "keyboard" : "Xbox";
}

const char* ButtonGlyphs::Name(Kind kind)
{
    static constexpr const char* kNames[] = {
        "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "Back", "Start", "D-pad up", "D-pad down", "D-pad left", "D-pad right",
        "left stick", "left stick up", "left stick down", "left stick left", "left stick right", "left stick up and down", "left stick shake",
        "right stick", "right stick up", "right stick down", "right stick left", "right stick right", "right stick up and down",
        "right stick shake"};
    static_assert(std::size(kNames) == size_t(Kind::Count));
    return kNames[size_t(kind)];
}
