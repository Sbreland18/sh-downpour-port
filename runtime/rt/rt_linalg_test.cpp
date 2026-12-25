// Unit test for the SM 6.10 LinAlg check's reference layer (rt_linalg.h): its weights encode
// as the IEEE halves expected and the layer's float result is right. No GPU needed (the GPU
// side runs in the game, where the GPU has LinAlg).
#include "rt_linalg.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace
{
    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        if (!ok)
        {
            printf("FAILED: %s\n", what);
            g_failures++;
        }
    }
    float FromHalf(uint16_t h)
    {
        const int exponent = (h >> 10) & 31, mantissa = h & 1023;
        const float v = exponent == 0 ? std::ldexp(float(mantissa), -24) : std::ldexp(float(mantissa | 1024), exponent - 25);
        return (h & 0x8000) != 0 ? -v : v;
    }
}

int main()
{
    uint16_t halves[16 * 16 + 16];
    LinAlgCheck::Weights(halves);
    // W[0][0] = -5/16, W[0][1] = -2/16, W[1][0] = 2/16; b[0] = -2/8, b[2] = 0.
    Expect(halves[0] == 0xB500, "W[0][0] = -0.3125 as half");
    Expect(FromHalf(halves[1]) == -0.125f, "W[0][1] = -0.125");
    Expect(FromHalf(halves[16]) == 0.125f, "W[1][0] = 0.125");
    Expect(FromHalf(halves[256]) == -0.25f && halves[258] == 0, "bias");
    bool exact = true;
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 16; c++)
            exact = exact && FromHalf(halves[r * 16 + c]) == float((r * 7 + c * 3) % 11 - 5) / 16.0f;
    Expect(exact, "all weights exact in half");
    float y[16];
    LinAlgCheck::Reference(y);
    // Row 0: -0.25 + sum_c W[0][c] (c+1)/16, computed directly.
    float row0 = -0.25f;
    for (int c = 0; c < 16; c++)
        row0 += float((c * 3) % 11 - 5) / 16.0f * float(c + 1) / 16.0f;
    Expect(std::fabs(y[0] - std::fmax(row0, 0.0f)) < 1e-6f, "row 0");
    int positive = 0;
    for (float v : y)
        positive += v > 0.0f ? 1 : 0;
    Expect(positive > 0 && positive < 16, "ReLU leaves some outputs and clears others (a meaningful test)");
    if (g_failures != 0)
        return EXIT_FAILURE;
    printf("rt_linalg: all checks passed (%d of 16 outputs positive)\n", positive);
    return EXIT_SUCCESS;
}
