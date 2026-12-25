// Structured exceptions (stub audit, docs/phase3-playable.md milestone 6).
//
// The recompiled title runs as host functions, so a guest exception cannot be dispatched or
// unwound: there is no guest exception dispatcher, and RtlUnwind cannot pop host frames of
// recompiled code. Returning from these imports as if they had worked would let the title run
// on past a throw with whatever state it left, so each one that has no defined "carry on"
// meaning ends the program with a report instead (exit code 5, like KeBugCheck). None of them
// has been reached in play (boot through the first levels and the Multiplayer menu).
//
// Callers in Condemned 2:
// - RtlRaiseException: sub_82652088 (the CRT's RaiseException wrapper; it builds the record at
//   r1+80: code, flags & 1, record 0, address 0x82652088, parameter count <= 15, parameters).
//   The wrapper's callers are sub_8256FD78 (_CxxThrowException: copies a template record and,
//   for a pure throw, stores `lis r11,409 / ori r11,r11,16384` = 0x01994000) and sub_8256DDD8
//   (the CRT's floating-point exceptions, `lis r27,-16384 / ori r27,r27,142..147` =
//   0xC000008E..0xC0000093). Direct callers: sub_8217B7D0 and sub_8217C3A0 (game code).
// - RtlCaptureContext, RtlUnwind: sub_828217B0 (captures its context, then unwinds to it), and
//   RtlUnwind also from sub_8256DA20 and sub_8281F920 (CRT unwind helpers).
// - __C_specific_handler: no direct call; only an exception dispatcher would run it.
//
// The one exception with a defined meaning is 0x406D1388, the debugger's thread-naming
// convention (parameters: 0x1000, name, thread id, flags): Xenia names the thread and returns.

#include "guest_memory.h"
#include "imports.h"
#include "log.h"
#include "process_exit.h"

#include <ppc_context.h>

#include <cstring>
#include <string>

namespace
{
    constexpr uint32_t kSetThreadNameException = 0x406D1388;

    [[noreturn]] void FatalException(const char* what, const PPCContext& ctx)
    {
        LOG_KERNEL(ERROR, "FATAL: %s (r3=%08X r4=%08X r5=%08X r6=%08X lr=%08X): guest exceptions cannot be "
                   "dispatched or unwound in recompiled code", what, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32,
                   uint32_t(ctx.lr));
        Kernel::EndProcess(5);
    }

    std::string GuestString(uint32_t addr, size_t max_len)
    {
        std::string s;
        for (size_t i = 0; addr != 0 && i < max_len; i++)
        {
            const char c = char(GuestMemory::Base()[addr + i]);
            if (c == 0)
                break;
            s.push_back(c);
        }
        return s;
    }
}

// RtlRaiseException(EXCEPTION_RECORD* record): record = { code, flags, record, address,
// parameter count, parameters[15] } (32-bit fields, as sub_82652088 builds it).
PPC_FUNC(__imp__RtlRaiseException)
{
    (void)base;
    IMPORT_ENTER(RtlRaiseException);
    const uint32_t record = ctx.r3.u32;
    if (record == 0)
        FatalException("RtlRaiseException(NULL)", ctx);
    const uint32_t code = GuestMemory::Read32(record + 0);
    const uint32_t count = GuestMemory::Read32(record + 16);
    if (code == kSetThreadNameException && count >= 2 && GuestMemory::Read32(record + 20) == 0x1000)
    {
        const uint32_t name = GuestMemory::Read32(record + 24);
        const uint32_t thread = count >= 3 ? GuestMemory::Read32(record + 28) : 0xFFFFFFFF;
        LOG_KERNEL(INFO, "Thread %08X named \"%s\" (RtlRaiseException 0x406D1388, lr=%08X)", thread,
                   GuestString(name, 64).c_str(), uint32_t(ctx.lr));
        return; // VERIFIED_NOOP: the debugger convention; with no debugger it continues.
    }
    LOG_KERNEL(ERROR, "RtlRaiseException code=%08X flags=%08X address=%08X parameters=%u", code,
               GuestMemory::Read32(record + 4), GuestMemory::Read32(record + 12), count);
    FatalException("RtlRaiseException", ctx);
}

// RtlUnwind(target frame, target ip, record, return value).
PPC_FUNC(__imp__RtlUnwind)
{
    (void)base;
    IMPORT_ENTER(RtlUnwind);
    FatalException("RtlUnwind", ctx);
}

// RtlCaptureContext(CONTEXT* out): its only caller (sub_828217B0) captures the context to
// unwind to it at once, which cannot work here (see above); ending at the capture reports the
// caller's lr before anything is half done.
PPC_FUNC(__imp__RtlCaptureContext)
{
    (void)base;
    IMPORT_ENTER(RtlCaptureContext);
    FatalException("RtlCaptureContext", ctx);
}

// __C_specific_handler: the language handler a dispatcher calls for __try scopes.
PPC_FUNC(__imp____C_specific_handler)
{
    (void)base;
    IMPORT_ENTER(__C_specific_handler);
    FatalException("__C_specific_handler", ctx);
}
