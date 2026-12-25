// button_glyphs.h: the PlayStation and keyboard prompts drawn (no game data, no GPU). Each stays clear of
// the picture's border, and no two are alike. The ones with letters need a font of the system; without one
// they must come back empty. With DOWNPOUR_GLYPH_PREVIEW=<file.ppm> set, it also writes them side by side.
// Exit code 0 on success.

#include "button_glyphs.h"

#include <cstdio>
#include <cstdlib>
#include <set>
#include <vector>

int main()
{
    int failures = 0;
    const auto expect = [&](bool ok, const char* what, const char* set, const char* name) {
        std::printf("%s: %s %s %s\n", ok ? "ok  " : "FAIL", set, name, what);
        failures += ok ? 0 : 1;
    };
    using Kind = ButtonGlyphs::Kind;
    using Set = ButtonGlyphs::Set;
    constexpr uint32_t n = ButtonGlyphs::kSize;
    const ButtonGlyphs::Labels labels = {
        {"A", "E"}, {"B", "Q"}, {"X", "Mouse Left"}, {"Y", "Space"}, {"LB", "C"}, {"RB", "Left Shift"}, {"LeftTrigger", "Mouse Right"},
        {"RightTrigger", "Mouse Middle"}, {"Back", "Tab"}, {"Start", "Escape"}, {"DpadUp", "Up"}, {"DpadDown", "Down"}, {"DpadLeft", "Left"},
        {"DpadRight", "Right"}, {"MoveForward", "W"}, {"MoveBack", "S"}, {"MoveLeft", "A"}, {"MoveRight", "D"}};
    constexpr size_t kinds = size_t(Kind::Count);
    std::vector<uint8_t> sheet(size_t(n) * n * kinds * 2 * 3, 90);
    const bool letters = !ButtonGlyphs::Draw(Set::Keyboard, Kind::A, labels).empty();
    std::printf("a system font: %s\n", letters ? "found" : "none");
    for (const Set set : {Set::PlayStation, Set::Keyboard})
    {
        std::set<std::vector<uint8_t>> all;
        for (size_t k = 0; k < kinds; k++)
        {
            const Kind kind = Kind(k);
            const bool symbol = kind <= Kind::Y;
            const bool wanted = set == Set::Keyboard ? letters : symbol || (letters && kind <= Kind::Start);
            const std::vector<uint8_t> rgba = ButtonGlyphs::Draw(set, kind, labels);
            const char* const s = ButtonGlyphs::Name(set);
            if (rgba.empty())
            {
                expect(!wanted, "keeps the title's picture", s, ButtonGlyphs::Name(kind));
                continue;
            }
            size_t lit = 0, border = 0;
            for (uint32_t y = 0; y < n; y++)
                for (uint32_t x = 0; x < n; x++)
                {
                    const uint8_t* p = &rgba[(size_t(y) * n + x) * 4];
                    lit += p[3] > 127;
                    border += p[3] != 0 && (x == 0 || y == 0 || x == n - 1 || y == n - 1);
                    uint8_t* out = &sheet[((size_t(y) + (set == Set::Keyboard ? n : 0)) * n * kinds + k * n + x) * 3];
                    for (int c = 0; c < 3; c++)
                        out[c] = uint8_t((p[c] * p[3] + out[c] * (255 - p[3])) / 255);
                }
            const double share = double(lit) / double(n * n);
            expect(share > 0.1 && share < 0.9, "has a shape", s, ButtonGlyphs::Name(kind));
            expect(border == 0, "stays inside the picture", s, ButtonGlyphs::Name(kind));
            expect(all.insert(rgba).second, "is like no other", s, ButtonGlyphs::Name(kind));
        }
    }
    expect(ButtonGlyphs::Draw(Set::Keyboard, Kind::A, {}).empty(), "unbound keeps the title's picture", "keyboard", "A");
    expect(ButtonGlyphs::Draw(Set::Xbox, Kind::A, labels).empty(), "is the title's own", "Xbox", "A");
    Kind kind = Kind::A;
    expect(ButtonGlyphs::Match(0xD87564C3BE0CC959ull, kind) && kind == Kind::B, "is known", "the title's", "B");
    expect(!ButtonGlyphs::Match(0, kind), "is no prompt", "another", "picture");
    if (const char* out = std::getenv("DOWNPOUR_GLYPH_PREVIEW"))
        if (FILE* f = std::fopen(out, "wb"))
        {
            std::fprintf(f, "P6 %u %u 255\n", unsigned(n * kinds), n * 2);
            std::fwrite(sheet.data(), 1, sheet.size(), f);
            std::fclose(f);
        }
    std::puts(failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
