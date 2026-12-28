// Runs the title's own functions (the recompiled reference) and their native replacements on the same inputs and
// compares every bit of the results. Needs the local game data; exit code 77 (skipped) without it.
//
// Usage: NativeParityTest <default_unpacked.xex> [rounds]. The inputs come from a fixed seed.

#include "array_growth.h"
#include "guest_memory.h"
#include "scalar_math.h"
#include "text.h"
#include "vector_math.h"

#include <ppc_recomp_shared.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <vector>

#define REFERENCE(address) extern "C" void __imp__sub_##address(PPCContext& ctx, uint8_t* base)
REFERENCE(823013D8);
REFERENCE(82343A08);
REFERENCE(82343A70);
REFERENCE(82FE49E8);
REFERENCE(82FE4AC8);
REFERENCE(82FE4C88);
REFERENCE(82FE5098);
REFERENCE(82FE5408);
REFERENCE(82FE5960);
REFERENCE(82FE62E8);
REFERENCE(82FE63C8);
REFERENCE(82FE65A0);
REFERENCE(82FE6670);
REFERENCE(82FE6668);
REFERENCE(82FE6748);
REFERENCE(82FE97A0);
REFERENCE(82FE9CD0);
REFERENCE(832C0050);

namespace
{
    constexpr uint32_t kStackTop = 0x40100000, kScratch = 0x40200000; // plain guest memory; nothing else runs here
    constexpr uint32_t kSineTable = 0x837ACCC8;                       // where sub_832C0050 puts it

    std::mt19937_64 g_random(20120313);
    uint8_t* g_base = nullptr;
    std::unique_ptr<PPCContext> g_ctx;
    int g_failures = 0;

    uint32_t Pick(uint32_t below)
    {
        return uint32_t(g_random() % below);
    }
    float AnyFloat(float size)
    {
        return std::uniform_real_distribution<float>(-size, size)(g_random);
    }
    // A double with a random exponent, so that tiny and large values are as likely as ordinary ones.
    double AnyDouble(int low_exponent, int high_exponent)
    {
        const double m = std::uniform_real_distribution<double>(1.0, 2.0)(g_random);
        const double x = std::ldexp(m, low_exponent + int(Pick(uint32_t(high_exponent - low_exponent + 1))));
        return Pick(2) ? x : -x;
    }

    void Store(uint32_t address, uint32_t value)
    {
        value = __builtin_bswap32(value);
        std::memcpy(g_base + address, &value, 4);
    }
    void Store(uint32_t address, float value)
    {
        Store(address, std::bit_cast<uint32_t>(value));
    }
    uint32_t Load(uint32_t address)
    {
        uint32_t value;
        std::memcpy(&value, g_base + address, 4);
        return __builtin_bswap32(value);
    }
    void StoreText(uint32_t address, const std::u16string& text)
    {
        for (size_t i = 0; i <= text.size(); i++)
        {
            const uint16_t c = __builtin_bswap16(uint16_t(text.c_str()[i]));
            std::memcpy(g_base + address + i * 2, &c, 2);
        }
    }

    // Calls a reference function with up to three whole-number arguments.
    uint32_t Call(PPCFunc* function, uint32_t a = 0, uint32_t b = 0, uint32_t c = 0)
    {
        g_ctx->r1.u64 = kStackTop;
        g_ctx->r3.s64 = int32_t(a);
        g_ctx->r4.s64 = int32_t(b);
        g_ctx->r5.s64 = int32_t(c);
        function(*g_ctx, g_base);
        return g_ctx->r3.u32;
    }
    double CallMath(PPCFunc* function, double x)
    {
        g_ctx->r1.u64 = kStackTop;
        g_ctx->f1.f64 = x;
        function(*g_ctx, g_base);
        return g_ctx->f1.f64;
    }

    bool Same(double a, double b)
    {
        return (std::isnan(a) && std::isnan(b)) || std::bit_cast<uint64_t>(a) == std::bit_cast<uint64_t>(b);
    }

    template <typename Round>
    void Compare(const char* name, uint32_t rounds, Round&& round)
    {
        uint32_t different = 0;
        for (uint32_t i = 0; i < rounds; i++)
            different += round(i) ? 0 : 1;
        std::printf("%s: %-34s %9u cases, %u different\n", different ? "FAIL" : "ok  ", name, rounds, different);
        g_failures += different ? 1 : 0;
    }

    void CompareMath(const char* name, uint32_t rounds, PPCFunc* reference, double (*native)(double), int low, int high)
    {
        const double edges[] = { 0.0, -0.0, 0.5, -0.5, 1.0, -1.0, 1e18, -1e18, 2.2e8, -2.2e8, 709.782712893385, -708.396418532265, INFINITY, -INFINITY, NAN };
        Compare(name, rounds, [&](uint32_t i)
        {
            const double x = i < std::size(edges) ? edges[i] : AnyDouble(low, high);
            const double expected = CallMath(reference, x), result = native(x);
            if (Same(expected, result))
                return true;
            static int shown = 0;
            if (shown++ < 10)
                std::printf("  %s(%a): reference %a, native %a\n", name, x, expected, result);
            return false;
        });
    }
}

int main(int argc, char** argv)
{
    if (argc < 2 || !std::filesystem::is_regular_file(argv[1]))
    {
        std::printf("skipped: no default_unpacked.xex\n");
        return 77;
    }
    const uint32_t rounds = argc > 2 ? uint32_t(std::strtoul(argv[2], nullptr, 10)) : 200000;
    if (!GuestMemory::Init() || !GuestMemory::LoadXex(argv[1]))
        return 1;
    g_base = GuestMemory::Base();
    g_ctx = std::make_unique<PPCContext>();
    g_ctx->fpscr.loadFromHost();

    Compare("ArrayCapacityFor", rounds, [](uint32_t i)
    {
        const uint32_t limit = i % 4 == 0 ? 0xFFFFFFFFu : i % 4 == 1 ? 100000u : 200u;
        const uint32_t count = Pick(limit), capacity = Pick(limit), size = Pick(300);
        return Call(__imp__sub_823013D8, count, capacity, size) == uint32_t(Native::ArrayCapacityFor(int32_t(count), int32_t(capacity), int32_t(size)));
    });

    // The runtime's memory functions are replaced by the C++ library's; this shows that they do the same.
    std::vector<uint8_t> mirror(0x3000);
    const auto fill = [&]
    {
        for (size_t i = 0; i < mirror.size(); i += 8)
        {
            const uint64_t v = g_random();
            std::memcpy(mirror.data() + i, &v, 8);
        }
        std::memcpy(g_base + kScratch, mirror.data(), mirror.size());
    };
    Compare("memcpy", rounds / 10, [&](uint32_t i)
    {
        fill();
        const uint32_t size = Pick(i % 2 ? 0xF00 : 40), from = Pick(64), to = 0x1000 + Pick(200);
        const uint32_t result = Call(__imp__sub_82FE97A0, kScratch + to, kScratch + from, size);
        std::memcpy(mirror.data() + to, mirror.data() + from, size);
        return result == kScratch + to && std::memcmp(g_base + kScratch, mirror.data(), mirror.size()) == 0;
    });
    Compare("memset", rounds / 10, [&](uint32_t i)
    {
        fill();
        const uint32_t size = Pick(i % 2 ? 0xF00 : 40), to = 0x1000 + Pick(200), value = Pick(256);
        const uint32_t result = Call(__imp__sub_82FE9CD0, kScratch + to, value, size);
        std::memset(mirror.data() + to, int(value), size);
        return result == kScratch + to && std::memcmp(g_base + kScratch, mirror.data(), mirror.size()) == 0;
    });

    const auto any_text = [](uint32_t length)
    {
        std::u16string t(length, u'a');
        for (char16_t& c : t)
            c = char16_t(Pick(20) ? u'a' + Pick(2) : 1 + Pick(0xFFFF));
        return t;
    };
    Compare("TextLength", rounds / 10, [&](uint32_t)
    {
        const std::u16string t = any_text(Pick(300));
        StoreText(kScratch, t);
        return Call(__imp__sub_82FE5098, kScratch) == Native::TextLength(t.c_str());
    });
    Compare("FindText", rounds, [&](uint32_t)
    {
        const std::u16string t = any_text(Pick(24)), wanted = any_text(Pick(5));
        StoreText(kScratch, t);
        StoreText(kScratch + 0x1000, wanted);
        const char16_t* found = Native::FindText(t.c_str(), wanted.c_str());
        return Call(__imp__sub_82FE5408, kScratch, kScratch + 0x1000) == (found ? kScratch + uint32_t(found - t.c_str()) * 2 : 0);
    });

    CompareMath("Sin", rounds * 5, __imp__sub_82FE62E8, Native::Sin, -40, 28);
    CompareMath("Cos", rounds * 5, __imp__sub_82FE63C8, Native::Cos, -40, 28);
    CompareMath("Exp", rounds * 5, __imp__sub_82FE49E8, Native::Exp, -40, 10);
    CompareMath("Log", rounds * 5, __imp__sub_82FE4AC8, Native::Log, -40, 40);
    CompareMath("Tan", rounds * 5, __imp__sub_82FE6670, Native::Tan, -40, 29);
    CompareMath("Asin", rounds * 5, __imp__sub_82FE65A0, Native::Asin, -40, 1);
    CompareMath("Acos", rounds * 5, __imp__sub_82FE6668, Native::Acos, -40, 1);
    Compare("Atan2", rounds * 5, [](uint32_t i)
    {
        const double edges[] = { 0.0, -0.0, 1.0, -1.0, 1e-300, 1e300, INFINITY, -INFINITY, NAN };
        constexpr uint32_t n = std::size(edges);
        const double y = i < n * n ? edges[i / n] : AnyDouble(-20, 20), x = i < n * n ? edges[i % n] : AnyDouble(-20, 20);
        g_ctx->f2.f64 = x;
        const double expected = CallMath(__imp__sub_82FE5960, y), result = Native::Atan2(y, x);
        if (Same(expected, result))
            return true;
        static int shown = 0;
        if (shown++ < 10)
            std::printf("  Atan2(%a, %a): reference %a, native %a\n", y, x, expected, result);
        return false;
    });
    CompareMath("Floor", rounds, __imp__sub_82FE4C88, Native::Floor, -20, 62);
    CompareMath("Ceil", rounds, __imp__sub_82FE6748, Native::Ceil, -20, 62);

    Compare("Vector::Normalize", rounds, [](uint32_t i)
    {
        const float size = std::ldexp(1.0f, int(Pick(60)) - 30);
        Native::Vector v{ AnyFloat(size), AnyFloat(size), AnyFloat(size) };
        if (i % 50 == 0)
            v = {};
        const float tolerance = i % 2 ? 1.0e-8f : 1.0e-4f;
        Store(kScratch, v.x);
        Store(kScratch + 4, v.y);
        Store(kScratch + 8, v.z);
        g_ctx->f1.f64 = tolerance;
        const uint32_t done = Call(__imp__sub_82343A08, kScratch);
        const bool native_done = v.Normalize(tolerance);
        return done == uint32_t(native_done) && Load(kScratch) == std::bit_cast<uint32_t>(v.x) && Load(kScratch + 4) == std::bit_cast<uint32_t>(v.y) &&
               Load(kScratch + 8) == std::bit_cast<uint32_t>(v.z);
    });

    Call(__imp__sub_832C0050); // the title's own setup of its sine table
    Compare("sine table", 16384, [](uint32_t i)
    {
        return Load(kSineTable + i * 4) == std::bit_cast<uint32_t>(Native::SinOfAngle(int32_t(i * 4)));
    });
    Compare("Matrix::FromRotationAndOrigin", rounds, [](uint32_t)
    {
        const Native::Rotator r{ int32_t(uint32_t(g_random())), int32_t(uint32_t(g_random())), int32_t(uint32_t(g_random())) };
        const Native::Vector o{ AnyFloat(1e5f), AnyFloat(1e5f), AnyFloat(1e5f) };
        const uint32_t rotation = kScratch + 0x100, origin = kScratch + 0x120;
        Store(rotation, uint32_t(r.pitch));
        Store(rotation + 4, uint32_t(r.yaw));
        Store(rotation + 8, uint32_t(r.roll));
        Store(origin, o.x);
        Store(origin + 4, o.y);
        Store(origin + 8, o.z);
        Call(__imp__sub_82343A70, kScratch, rotation, origin);
        const Native::Matrix m = Native::Matrix::FromRotationAndOrigin(r, o);
        for (uint32_t k = 0; k < 16; k++)
            if (Load(kScratch + k * 4) != std::bit_cast<uint32_t>(m.m[k / 4][k % 4]))
                return false;
        return true;
    });

    std::printf("%d function(s) differ\n", g_failures);
    return g_failures ? 1 : 0;
}
