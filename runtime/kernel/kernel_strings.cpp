// xboxkrnl printf family: sprintf, _snprintf, vsprintf, _vsnprintf (narrow) and swprintf,
// _snwprintf, vswprintf, _vscwprintf (UTF-16). Calling conventions, return values and
// termination rules follow Xenia's xboxkrnl_strings.cc:
//   - register varargs: argument n is r(3+n) for n < 8, else the 8-byte stack slot at
//     r1 + 0x54 + 8*(n-8); a va_list is a guest pointer to consecutive 8-byte slots.
//     32-bit values are the low word of a slot; doubles are the slot's 64 bits.
//   - sprintf/vsprintf/swprintf/vswprintf: no size limit; write count units and a NUL.
//   - _snprintf/_snwprintf: copy min(count, size) units; NUL only if count < size;
//     on overflow return -1. _vsnprintf: same, but on overflow return the full count.
//   - _vscwprintf: count only. Null buffer/format (or size <= 0): return -1.
// The format grammar is the MSVC CRT's: flags [-+ 0#], width and precision (digits or *),
// size h l ll L w I I32 I64, types c C d i o u x X e E f g G a A n p s S and %%.
// %s takes the variant's own string width and %S the other one; l/w force wide, h narrow.
// Numbers are formatted with the host CRT, which uses the same conventions.

#include "guest_memory.h"
#include "imports.h"
#include "log.h"

#include <ppc_context.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

namespace
{
    // Next argument (64-bit slot) of the call being formatted.
    class Args
    {
    public:
        // Register varargs starting at argument index `first` (r3 = index 0).
        static Args Registers(const PPCContext& ctx, uint32_t first)
        {
            Args a;
            a.m_ctx = &ctx;
            a.m_index = first;
            return a;
        }
        static Args VaList(uint32_t va_list)
        {
            Args a;
            a.m_va = va_list;
            return a;
        }

        uint64_t Next64()
        {
            const uint32_t n = m_index++;
            if (m_ctx == nullptr)
                return GuestMemory::Read64(m_va + 8 * n);
            switch (n)
            {
            case 0: return m_ctx->r3.u64;
            case 1: return m_ctx->r4.u64;
            case 2: return m_ctx->r5.u64;
            case 3: return m_ctx->r6.u64;
            case 4: return m_ctx->r7.u64;
            case 5: return m_ctx->r8.u64;
            case 6: return m_ctx->r9.u64;
            case 7: return m_ctx->r10.u64;
            default: return GuestMemory::Read64(m_ctx->r1.u32 + 0x54 + 8 * (n - 8));
            }
        }
        uint32_t Next32() { return uint32_t(Next64()); }

    private:
        const PPCContext* m_ctx = nullptr;
        uint32_t m_va = 0;
        uint32_t m_index = 0;
    };

    uint8_t Byte(uint32_t a)
    {
        return *GuestMemory::GuestToHost<uint8_t>(a);
    }

    // Reads format character i (a byte or a big-endian UTF-16 unit).
    uint32_t FormatChar(uint32_t format, bool wide, uint32_t i)
    {
        return wide ? GuestMemory::Read16(format + 2 * i) : Byte(format + i);
    }

    void Warn(const char* what, uint32_t c)
    {
        static std::atomic<uint32_t> s_warned{0};
        if (s_warned++ < 16)
            LOG_KERNEL(WARN, "printf: %s '%c' (0x%X) printed as is", what, c >= 32 && c < 127 ? char(c) : '?', c);
    }

    // Formats like the CRT printf; returns the output as code units (bytes for a narrow
    // variant, UTF-16 for a wide one). Unknown conversions are copied as is (logged).
    std::u16string Format(uint32_t format, bool wide, Args args)
    {
        std::u16string out;
        auto put_ascii = [&](const char* s, size_t n) {
            for (size_t k = 0; k < n; k++)
                out.push_back(char16_t(uint8_t(s[k])));
        };
        for (uint32_t i = 0;;)
        {
            const uint32_t c = FormatChar(format, wide, i++);
            if (c == 0)
                break;
            if (c != '%')
            {
                out.push_back(char16_t(c));
                continue;
            }
            const uint32_t spec_start = i - 1;
            std::string flags;
            uint32_t f;
            while ((f = FormatChar(format, wide, i)) == '-' || f == '+' || f == ' ' || f == '0' || f == '#')
                flags += char(f), i++;
            int width = -1, precision = -1;
            if (FormatChar(format, wide, i) == '*')
            {
                width = int32_t(args.Next32());
                if (width < 0)
                    flags += '-', width = -width;
                i++;
            }
            else
                while ((f = FormatChar(format, wide, i)) >= '0' && f <= '9')
                    width = (width < 0 ? 0 : width * 10) + int(f - '0'), i++;
            if (FormatChar(format, wide, i) == '.')
            {
                i++;
                precision = 0;
                if (FormatChar(format, wide, i) == '*')
                {
                    precision = int32_t(args.Next32());
                    if (precision < 0)
                        precision = -1;
                    i++;
                }
                else
                    while ((f = FormatChar(format, wide, i)) >= '0' && f <= '9')
                        precision = precision * 10 + int(f - '0'), i++;
            }
            bool is_long_long = false, is_short = false, is_long = false, is_wide_flag = false;
            for (;;)
            {
                f = FormatChar(format, wide, i);
                if (f == 'l')
                {
                    i++;
                    if (FormatChar(format, wide, i) == 'l')
                        is_long_long = true, i++;
                    else
                        is_long = true;
                }
                else if (f == 'h')
                    is_short = true, i++;
                else if (f == 'w')
                    is_wide_flag = true, i++;
                else if (f == 'L')
                    i++;
                else if (f == 'I')
                {
                    i++;
                    if (FormatChar(format, wide, i) == '6' && FormatChar(format, wide, i + 1) == '4')
                        is_long_long = true, i += 2;
                    else if (FormatChar(format, wide, i) == '3' && FormatChar(format, wide, i + 1) == '2')
                        i += 2;
                }
                else
                    break;
            }
            const uint32_t type = FormatChar(format, wide, i++);
            // Host spec for the number conversions: flags, width, precision.
            std::string spec = "%" + flags;
            if (width >= 0)
                spec += std::to_string(width);
            if (precision >= 0)
                spec += "." + std::to_string(precision);
            char buf[512];
            auto pad = [&](size_t len, bool before) {
                const bool left = flags.find('-') != std::string::npos;
                if (width > 0 && size_t(width) > len && left != before)
                    out.append(size_t(width) - len, u' ');
            };
            switch (type)
            {
            case '%':
                out.push_back(u'%');
                break;
            case 'd':
            case 'i': {
                int64_t v;
                if (is_long_long)
                    v = int64_t(args.Next64());
                else if (is_short)
                    v = int16_t(args.Next32());
                else
                    v = int32_t(args.Next32());
                const int n = snprintf(buf, sizeof(buf), (spec + "lld").c_str(), (long long)v);
                put_ascii(buf, n > 0 ? size_t(n) : 0);
                break;
            }
            case 'o':
            case 'u':
            case 'x':
            case 'X': {
                uint64_t v;
                if (is_long_long)
                    v = args.Next64();
                else if (is_short)
                    v = uint16_t(args.Next32());
                else
                    v = args.Next32();
                const char t[2] = {char(type), 0};
                const int n = snprintf(buf, sizeof(buf), (spec + "ll" + t).c_str(), (unsigned long long)v);
                put_ascii(buf, n > 0 ? size_t(n) : 0);
                break;
            }
            case 'p': {
                const int n = snprintf(buf, sizeof(buf), "%08X", args.Next32());
                put_ascii(buf, n > 0 ? size_t(n) : 0);
                break;
            }
            case 'e':
            case 'E':
            case 'f':
            case 'g':
            case 'G':
            case 'a':
            case 'A': {
                const uint64_t bits = args.Next64();
                double v;
                std::memcpy(&v, &bits, sizeof(v));
                const char t[2] = {char(type), 0};
                const int n = snprintf(buf, sizeof(buf), (spec + t).c_str(), v);
                put_ascii(buf, n > 0 ? size_t(n) : 0);
                break;
            }
            case 'c':
            case 'C': {
                const uint32_t v = args.Next32();
                const bool arg_wide = is_long || is_wide_flag ? true : is_short ? false : (type == 'C') != wide;
                pad(1, true);
                out.push_back(char16_t(arg_wide ? (v & 0xFFFF) : (v & 0xFF)));
                pad(1, false);
                break;
            }
            case 's':
            case 'S': {
                const uint32_t p = args.Next32();
                const bool arg_wide = is_long || is_wide_flag ? true : is_short ? false : (type == 'S') != wide;
                std::u16string s;
                if (p == 0)
                    s = u"(null)";
                else
                    for (uint32_t k = 0; precision < 0 || k < uint32_t(precision); k++)
                    {
                        const uint32_t ch = arg_wide ? GuestMemory::Read16(p + 2 * k) : Byte(p + k);
                        if (ch == 0)
                            break;
                        s.push_back(char16_t(ch));
                    }
                if (p == 0 && precision >= 0 && s.size() > size_t(precision))
                    s.resize(size_t(precision));
                pad(s.size(), true);
                out += s;
                pad(s.size(), false);
                break;
            }
            case 'n': {
                const uint32_t p = args.Next32();
                if (p != 0)
                {
                    if (is_short)
                        GuestMemory::Write16(p, uint16_t(out.size()));
                    else
                        GuestMemory::Write32(p, uint32_t(out.size()));
                }
                break;
            }
            default:
                Warn("unsupported conversion", type);
                for (uint32_t k = spec_start; k < i; k++)
                    out.push_back(char16_t(FormatChar(format, wide, k)));
                if (type == 0)
                    return out; // the format ended inside the conversion
                break;
            }
        }
        return out;
    }

    // Narrow output takes the low byte of each unit (wide arguments outside Latin-1 are rare in
    // the title's narrow strings; the CRT would convert through the C locale).
    void Store(uint32_t buffer, bool wide, const std::u16string& s, size_t count)
    {
        for (size_t k = 0; k < count; k++)
        {
            if (wide)
                GuestMemory::Write16(buffer + uint32_t(2 * k), uint16_t(s[k]));
            else
                GuestMemory::Write8(buffer + uint32_t(k), uint8_t(s[k]));
        }
    }
    void Terminate(uint32_t buffer, bool wide, size_t at)
    {
        if (wide)
            GuestMemory::Write16(buffer + uint32_t(2 * at), 0);
        else
            GuestMemory::Write8(buffer + uint32_t(at), 0);
    }

    // sprintf / vsprintf / swprintf / vswprintf: unbounded.
    void Unbounded(PPCContext& ctx, uint32_t buffer, uint32_t format, bool wide, Args args)
    {
        if (buffer == 0 || format == 0)
        {
            ctx.r3.u64 = uint64_t(int64_t(-1));
            return;
        }
        const std::u16string s = Format(format, wide, args);
        Store(buffer, wide, s, s.size());
        Terminate(buffer, wide, s.size());
        ctx.r3.u64 = uint64_t(int64_t(int32_t(s.size())));
    }

    // _snprintf / _snwprintf (overflow_returns_count false) and _vsnprintf (true).
    void Bounded(PPCContext& ctx, uint32_t buffer, int32_t size, uint32_t format, bool wide, Args args,
                 bool overflow_returns_count)
    {
        if (buffer == 0 || size <= 0 || format == 0)
        {
            ctx.r3.u64 = uint64_t(int64_t(-1));
            return;
        }
        const std::u16string s = Format(format, wide, args);
        int32_t count = int32_t(s.size());
        if (s.size() <= size_t(size))
        {
            Store(buffer, wide, s, s.size());
            if (s.size() < size_t(size))
                Terminate(buffer, wide, s.size());
        }
        else
        {
            Store(buffer, wide, s, size_t(size));
            if (!overflow_returns_count)
                count = -1;
        }
        ctx.r3.u64 = uint64_t(int64_t(count));
    }
}

// int sprintf(char* buffer, const char* format, ...)
PPC_FUNC(__imp__sprintf)
{
    (void)base;
    IMPORT_ENTER(sprintf);
    Unbounded(ctx, ctx.r3.u32, ctx.r4.u32, false, Args::Registers(ctx, 2));
}

// int _snprintf(char* buffer, size_t count, const char* format, ...)
PPC_FUNC(__imp___snprintf)
{
    (void)base;
    IMPORT_ENTER(_snprintf);
    Bounded(ctx, ctx.r3.u32, int32_t(ctx.r4.u32), ctx.r5.u32, false, Args::Registers(ctx, 3), false);
}

// int vsprintf(char* buffer, const char* format, va_list args)
PPC_FUNC(__imp__vsprintf)
{
    (void)base;
    IMPORT_ENTER(vsprintf);
    Unbounded(ctx, ctx.r3.u32, ctx.r4.u32, false, Args::VaList(ctx.r5.u32));
}

// int _vsnprintf(char* buffer, size_t count, const char* format, va_list args)
PPC_FUNC(__imp___vsnprintf)
{
    (void)base;
    IMPORT_ENTER(_vsnprintf);
    Bounded(ctx, ctx.r3.u32, int32_t(ctx.r4.u32), ctx.r5.u32, false, Args::VaList(ctx.r6.u32), true);
}

// int swprintf(wchar_t* buffer, const wchar_t* format, ...) (the old two-argument form)
PPC_FUNC(__imp__swprintf)
{
    (void)base;
    IMPORT_ENTER(swprintf);
    Unbounded(ctx, ctx.r3.u32, ctx.r4.u32, true, Args::Registers(ctx, 2));
}

// int _snwprintf(wchar_t* buffer, size_t count, const wchar_t* format, ...)
PPC_FUNC(__imp___snwprintf)
{
    (void)base;
    IMPORT_ENTER(_snwprintf);
    Bounded(ctx, ctx.r3.u32, int32_t(ctx.r4.u32), ctx.r5.u32, true, Args::Registers(ctx, 3), false);
}

// int vswprintf(wchar_t* buffer, const wchar_t* format, va_list args)
PPC_FUNC(__imp__vswprintf)
{
    (void)base;
    IMPORT_ENTER(vswprintf);
    Unbounded(ctx, ctx.r3.u32, ctx.r4.u32, true, Args::VaList(ctx.r5.u32));
}

// int _vscwprintf(const wchar_t* format, va_list args): output length in characters.
PPC_FUNC(__imp___vscwprintf)
{
    (void)base;
    IMPORT_ENTER(_vscwprintf);
    if (ctx.r3.u32 == 0)
    {
        ctx.r3.u64 = uint64_t(int64_t(-1));
        return;
    }
    ctx.r3.u64 = Format(ctx.r3.u32, true, Args::VaList(ctx.r4.u32)).size();
}

// NTSTATUS RtlMultiByteToUnicodeN(WCHAR* unicode, ULONG max_unicode_bytes, ULONG* unicode_bytes,
//                                 const CHAR* multibyte, ULONG multibyte_bytes)
// Byte-to-UTF-16 widening (the console's code page for the title's strings is ASCII/Latin-1),
// as Xenia's xboxkrnl_rtl.cc: copies min(max_unicode_bytes / 2, multibyte_bytes) characters.
PPC_FUNC(__imp__RtlMultiByteToUnicodeN)
{
    (void)base;
    IMPORT_ENTER(RtlMultiByteToUnicodeN);
    const uint32_t dst = ctx.r3.u32, dst_bytes = ctx.r4.u32, out_bytes = ctx.r5.u32, src = ctx.r6.u32,
                   src_bytes = ctx.r7.u32;
    const uint32_t n = std::min(dst_bytes / 2, src_bytes);
    for (uint32_t k = 0; k < n; k++)
        GuestMemory::Write16(dst + 2 * k, Byte(src + k));
    if (out_bytes != 0)
        GuestMemory::Write32(out_bytes, n * 2);
    ctx.r3.u64 = 0; // STATUS_SUCCESS
}

// NTSTATUS RtlUnicodeToMultiByteN(CHAR* multibyte, ULONG max_multibyte_bytes, ULONG* multibyte_bytes,
//                                 const WCHAR* unicode, ULONG unicode_bytes)
// UTF-16 to bytes: characters above 0xFF become '?' (Xenia's xboxkrnl_rtl.cc).
PPC_FUNC(__imp__RtlUnicodeToMultiByteN)
{
    (void)base;
    IMPORT_ENTER(RtlUnicodeToMultiByteN);
    const uint32_t dst = ctx.r3.u32, dst_bytes = ctx.r4.u32, out_bytes = ctx.r5.u32, src = ctx.r6.u32,
                   src_bytes = ctx.r7.u32;
    const uint32_t n = std::min(dst_bytes, src_bytes / 2);
    for (uint32_t k = 0; k < n; k++)
    {
        const uint16_t c = GuestMemory::Read16(src + 2 * k);
        GuestMemory::Write8(dst + k, c < 0x100 ? uint8_t(c) : uint8_t('?'));
    }
    if (out_bytes != 0)
        GuestMemory::Write32(out_bytes, n);
    ctx.r3.u64 = 0; // STATUS_SUCCESS
}
