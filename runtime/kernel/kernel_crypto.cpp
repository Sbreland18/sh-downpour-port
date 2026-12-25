// XeCrypt hashing, RC4 and random numbers, and the XNet helpers with outputs (stub audit,
// second batch: none of these has been reached in play; they are implemented so that a later
// caller gets correct outputs instead of untouched buffers).
//
// - XeCryptSha(in1, len1, in2, len2, in3, len3, out, out_len): SHA-1 of the three inputs in
//   order, first min(out_len, 20) digest bytes. XeCryptShaInit/Update/Final work on an
//   XECRYPT_SHA_STATE of 0x58 bytes: be32 byte count, 5 be32 chaining words, 64-byte block
//   buffer. The state is only ever handed back to these functions, so its layout is ours
//   to keep consistent; it fits the title's 0x58-byte state.
// - XeCryptRc4Key(state, key, key_len) / XeCryptRc4Ecb(state, data, len): RC4 with a 258-byte
//   state (S[256], i, j); the title copies exactly 258 bytes of it (sub_82868390, li r5,258).
// - XeCryptRandom(buffer, len) and NetDll_XNetRandom(caller, buffer, len): random bytes.

#include "guest_memory.h"
#include "imports.h"
#include "log.h"

#include <ppc_context.h>

#include <array>
#include <cstring>
#include <mutex>
#include <random>

namespace
{
    // ---- SHA-1 (FIPS 180-4) ----
    struct Sha1
    {
        uint64_t count = 0; // bytes
        std::array<uint32_t, 5> h = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
        std::array<uint8_t, 64> block{};

        static uint32_t Rol(uint32_t v, int n)
        {
            return (v << n) | (v >> (32 - n));
        }

        void Compress(const uint8_t* p)
        {
            uint32_t w[80];
            for (int i = 0; i < 16; i++)
                w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
            for (int i = 16; i < 80; i++)
                w[i] = Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
            uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
            for (int i = 0; i < 80; i++)
            {
                uint32_t f, k;
                if (i < 20) f = (b & c) | (~b & d), k = 0x5A827999;
                else if (i < 40) f = b ^ c ^ d, k = 0x6ED9EBA1;
                else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
                else f = b ^ c ^ d, k = 0xCA62C1D6;
                const uint32_t t = Rol(a, 5) + f + e + k + w[i];
                e = d, d = c, c = Rol(b, 30), b = a, a = t;
            }
            h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
        }

        void Update(const uint8_t* p, size_t n)
        {
            while (n > 0)
            {
                const size_t used = count % 64, take = std::min(n, 64 - used);
                memcpy(block.data() + used, p, take);
                count += take, p += take, n -= take;
                if (count % 64 == 0)
                    Compress(block.data());
            }
        }

        std::array<uint8_t, 20> Final()
        {
            const uint64_t bits = count * 8;
            const uint8_t pad = 0x80, zero = 0;
            Update(&pad, 1);
            while (count % 64 != 56)
                Update(&zero, 1);
            uint8_t len[8];
            for (int i = 0; i < 8; i++)
                len[i] = uint8_t(bits >> (56 - 8 * i));
            Update(len, 8);
            std::array<uint8_t, 20> out;
            for (int i = 0; i < 5; i++)
                for (int j = 0; j < 4; j++)
                    out[4 * i + j] = uint8_t(h[i] >> (24 - 8 * j));
            return out;
        }

        // Guest XECRYPT_SHA_STATE (see the file comment). The byte count is kept to 32 bits.
        void Load(uint32_t state)
        {
            count = GuestMemory::Read32(state);
            for (int i = 0; i < 5; i++)
                h[i] = GuestMemory::Read32(state + 4 + 4 * i);
            memcpy(block.data(), GuestMemory::Base() + state + 0x18, 64);
        }

        void Store(uint32_t state) const
        {
            GuestMemory::Write32(state, uint32_t(count));
            for (int i = 0; i < 5; i++)
                GuestMemory::Write32(state + 4 + 4 * i, h[i]);
            memcpy(GuestMemory::Base() + state + 0x18, block.data(), 64);
        }
    };

    void WriteDigest(const std::array<uint8_t, 20>& digest, uint32_t out, uint32_t out_len)
    {
        if (out != 0)
            memcpy(GuestMemory::Base() + out, digest.data(), std::min<uint32_t>(out_len, 20));
    }

    void FillRandom(uint32_t buffer, uint32_t length)
    {
        static std::mutex mutex;
        static std::mt19937_64 rng{std::random_device{}()};
        std::lock_guard lock(mutex);
        for (uint32_t i = 0; i < length; i++)
            GuestMemory::Write8(buffer + i, uint8_t(rng()));
    }
}

PPC_FUNC(__imp__XeCryptSha)
{
    IMPORT_ENTER(XeCryptSha);
    Sha1 sha;
    const uint32_t in[3][2] = {{ctx.r3.u32, ctx.r4.u32}, {ctx.r5.u32, ctx.r6.u32}, {ctx.r7.u32, ctx.r8.u32}};
    for (const auto& part : in)
        if (part[0] != 0 && part[1] != 0)
            sha.Update(base + part[0], part[1]);
    WriteDigest(sha.Final(), ctx.r9.u32, ctx.r10.u32);
}

PPC_FUNC(__imp__XeCryptShaInit)
{
    (void)base;
    IMPORT_ENTER(XeCryptShaInit);
    Sha1().Store(ctx.r3.u32);
}

PPC_FUNC(__imp__XeCryptShaUpdate)
{
    IMPORT_ENTER(XeCryptShaUpdate);
    Sha1 sha;
    sha.Load(ctx.r3.u32);
    if (ctx.r4.u32 != 0)
        sha.Update(base + ctx.r4.u32, ctx.r5.u32);
    sha.Store(ctx.r3.u32);
}

PPC_FUNC(__imp__XeCryptShaFinal)
{
    (void)base;
    IMPORT_ENTER(XeCryptShaFinal);
    Sha1 sha;
    sha.Load(ctx.r3.u32);
    WriteDigest(sha.Final(), ctx.r4.u32, ctx.r5.u32);
    sha.Store(ctx.r3.u32);
}

PPC_FUNC(__imp__XeCryptRc4Key)
{
    IMPORT_ENTER(XeCryptRc4Key);
    const uint32_t state = ctx.r3.u32, key = ctx.r4.u32, key_len = ctx.r5.u32;
    uint8_t* s = base + state;
    for (int i = 0; i < 256; i++)
        s[i] = uint8_t(i);
    uint8_t j = 0;
    for (int i = 0; i < 256 && key_len != 0; i++)
    {
        j = uint8_t(j + s[i] + base[key + i % key_len]);
        std::swap(s[i], s[j]);
    }
    s[256] = 0;
    s[257] = 0;
}

PPC_FUNC(__imp__XeCryptRc4Ecb)
{
    IMPORT_ENTER(XeCryptRc4Ecb);
    const uint32_t state = ctx.r3.u32, data = ctx.r4.u32, length = ctx.r5.u32;
    uint8_t* s = base + state;
    uint8_t i = s[256], j = s[257];
    for (uint32_t n = 0; n < length; n++)
    {
        i = uint8_t(i + 1);
        j = uint8_t(j + s[i]);
        std::swap(s[i], s[j]);
        base[data + n] ^= s[uint8_t(s[i] + s[j])];
    }
    s[256] = i;
    s[257] = j;
}

PPC_FUNC(__imp__XeCryptRandom)
{
    (void)base;
    IMPORT_ENTER(XeCryptRandom);
    FillRandom(ctx.r3.u32, ctx.r4.u32);
}

// int NetDll_XNetRandom(caller, buffer, length) -> 0 (Xenia).
PPC_FUNC(__imp__NetDll_XNetRandom)
{
    (void)base;
    IMPORT_ENTER(NetDll_XNetRandom);
    if (ctx.r4.u32 != 0)
        FillRandom(ctx.r4.u32, ctx.r5.u32);
    ctx.r3.u64 = 0;
}
