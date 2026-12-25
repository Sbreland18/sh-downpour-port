// button_glyphs.h: the PlayStation prompts drawn (no game data, no GPU). Each is a line drawing that
// stays clear of the picture's border, and no two are alike. With DOWNPOUR_GLYPH_PREVIEW=<file.pgm> set, it
// also writes them side by side, to look at. Exit code 0 on success.

#include "button_glyphs.h"

#include <cstdio>
#include <cstdlib>
#include <set>
#include <vector>

int main()
{
    int failures = 0;
    const auto expect = [&](bool ok, const char* what, const char* name) {
        std::printf("%s: %s %s\n", ok ? "ok  " : "FAIL", name, what);
        failures += ok ? 0 : 1;
    };
    using Kind = ButtonGlyphs::Kind;
    constexpr uint32_t n = ButtonGlyphs::kSize;
    const Kind kinds[] = {Kind::Cross, Kind::Circle, Kind::Square, Kind::Triangle, Kind::L1, Kind::R1, Kind::L2, Kind::R2};
    std::set<std::vector<uint8_t>> all;
    std::vector<uint8_t> sheet(size_t(n) * n * std::size(kinds));
    for (size_t k = 0; k < std::size(kinds); k++)
    {
        const std::vector<uint8_t> alpha = ButtonGlyphs::Draw(kinds[k]);
        size_t lit = 0, border = 0;
        for (uint32_t y = 0; y < n; y++)
            for (uint32_t x = 0; x < n; x++)
            {
                const uint8_t a = alpha[size_t(y) * n + x];
                lit += a > 127;
                border += a != 0 && (x == 0 || y == 0 || x == n - 1 || y == n - 1);
                sheet[size_t(y) * n * std::size(kinds) + k * n + x] = a;
            }
        const double share = double(lit) / double(alpha.size());
        expect(share > 0.05 && share < 0.4, "is a line drawing", ButtonGlyphs::Name(kinds[k]));
        expect(border == 0, "stays inside the picture", ButtonGlyphs::Name(kinds[k]));
        expect(all.insert(alpha).second, "is like no other", ButtonGlyphs::Name(kinds[k]));
    }
    Kind kind = Kind::Cross;
    expect(ButtonGlyphs::Match(0xACB2EA95946B80E3ull, kind) && kind == Kind::Circle, "is the title's B", "circle");
    expect(!ButtonGlyphs::Match(0, kind), "is no prompt", "another picture");
    if (const char* out = std::getenv("DOWNPOUR_GLYPH_PREVIEW"))
        if (FILE* f = std::fopen(out, "wb"))
        {
            std::fprintf(f, "P5 %u %u 255\n", unsigned(n * std::size(kinds)), n);
            std::fwrite(sheet.data(), 1, sheet.size(), f);
            std::fclose(f);
        }
    std::puts(failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
