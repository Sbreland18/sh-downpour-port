// Checks of native/core that need no game data (Linux and host-only builds): known values and edge cases.

#include "array_growth.h"
#include "scalar_math.h"
#include "sha1.h"
#include "text.h"
#include "vector_math.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

namespace
{
    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
}

int main()
{
    using namespace Native;
    Expect(ArrayCapacityFor(0, 0, 4) == 0 && ArrayCapacityFor(1, 0, 4) == 17 && ArrayCapacityFor(8, 8, 4) == 27, "a list grows by 3/8 and 16");
    Expect(ArrayCapacityFor(10, 74, 4) == 74 && ArrayCapacityFor(10, 75, 4) == 10 && ArrayCapacityFor(0, 5, 4) == 0, "a list shrinks only with much unused");
    Expect(TextLength(u"") == 0 && TextLength(u"Murphy") == 6, "text length");
    const auto decimal = [](double value, int digits, const char* text) { return DecimalText(value, digits) == text; };
    Expect(decimal(0, 6, "0.000000") && decimal(-1.5, 6, "-1.500000") && decimal(123456.789, 2, "123456.79") && decimal(0.004, 2, "0.00") && decimal(1e20, 2, "100000000000000000000.00"), "numbers as text");
    Expect(decimal(0.125, 2, "0.13") && decimal(0.375, 2, "0.38") && decimal(0.0078125, 6, "0.007813") && decimal(0.00000049, 6, "0.000000"), "halves go up");
    Expect(decimal(9.996, 2, "10.00") && decimal(0.999, 2, "1.00"), "also through nines");
    Expect(decimal(1.0 / 3 * 1e18, 1, "333333333333333310.0"), "17 digits are known, and the others are zero");
    const char16_t* text = u"aabab";
    Expect(FindText(text, u"ab") == text + 1 && FindText(text, u"") == text && !FindText(text, u"bb"), "text search");

    // The examples of FIPS 180, and lengths around the end of a block
    const auto sum = [](const std::string& what) {
        std::string digits;
        for (const std::byte b : Sha1(std::as_bytes(std::span(what))))
            for (const int half : { int(b) >> 4, int(b) & 15 })
                digits += "0123456789abcdef"[half];
        return digits;
    };
    Expect(sum("") == "da39a3ee5e6b4b0d3255bfef95601890afd80709" && sum("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d" && sum("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "84983e441c3bd26ebaae4aa1f95129e5e54670f1", "SHA-1");
    Expect(sum(std::string(55, 'a')) == "c1c8bbdc22796e28c0e15163d20899b65621d65a" && sum(std::string(56, 'a')) == "c2db330f6083854c99d4b5bfb6e8f29f201be699" && sum(std::string(63, 'a')) == "03f09f5b158a7a8cdad920bddc29b81c18a551f5" && sum(std::string(64, 'a')) == "0098ba824b5c16427bd7a1122a5a442a25ec644d" && sum(std::string(119, 'a')) == "ee971065aaa017e0632a8ca6c77bb3bf8b1dfc56" && sum(std::string(120, 'a')) == "f34c1488385346a55709ba056ddd08280dd4c6d6" && sum(std::string(1000, 'a')) == "291e9a6c66994949b57ba5e650361e98fc36b1ba", "of any length");

    double worst = 0;
    for (int i = -4000; i <= 4000; i++)
    {
        const double x = i * 0.01;
        worst = std::fmax(worst, std::fabs(Sin(x) - std::sin(x)));
        worst = std::fmax(worst, std::fabs(Cos(x) - std::cos(x)));
        worst = std::fmax(worst, std::fabs(Exp(x) / std::exp(x) - 1.0));
    }
    Expect(worst < 1e-14, "sine, cosine and exponential near the C library's");
    Expect(std::isnan(Sin(2.2e8)) && std::isnan(Cos(-3e8)) && std::isinf(Exp(710)) && Exp(-709) == 0.0, "limits");
    Expect(!std::signbit(Ceil(-0.5)) && std::signbit(Ceil(-0.0)) && Floor(-0.5) == -1.0, "rounding and the sign of zero");
    Expect(std::signbit(LessMul(2.0f, 3.0f, 6.0f)) && LessMul(2.0f, 3.0f, 7.0f) == 1.0f && !std::signbit(MulSub(2.0f, 3.0f, 6.0f)), "nothing left after taking a product away is -0");

    Vector v{ 3, 0, 4 };
    Expect(v.Normalize() && std::fabs(v.x - 0.6f) < 1e-6f && std::fabs(v.z - 0.8f) < 1e-6f, "normalize");
    Vector none{ 0, 0, 0 };
    Vector bad{ std::numeric_limits<float>::quiet_NaN(), 0, 0 };
    Expect(!none.Normalize() && !bad.Normalize(), "normalize refuses zero and NaN");
    const Matrix quarter = Matrix::FromRotationAndOrigin({ 0, 16384, 0 }, { 1, 2, 3 });
    Expect(std::fabs(quarter.m[0][1] - 1.0f) < 1e-6f && std::fabs(quarter.m[1][0] + 1.0f) < 1e-6f && quarter.m[3][2] == 3.0f, "a quarter turn");
    Matrix same;
    for (size_t i = 0; i < 4; i++)
        same.m[i][i] = 1.0f;
    same = same.Inverse();
    const auto minus = [&](size_t r) { return int(std::signbit(same.m[r][0])) * 8 + int(std::signbit(same.m[r][1])) * 4 + int(std::signbit(same.m[r][2])) * 2 + int(std::signbit(same.m[r][3])); };
    Expect(same.m[0][0] == 1.0f && same.m[3][3] == 1.0f && minus(0) == 6 && minus(1) == 9, "zeros of an inverse have the original's signs");
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
