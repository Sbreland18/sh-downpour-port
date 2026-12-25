// Phase 1 import stubs: one __imp__<Name> per xboxkrnl/xam function import of the xex
// (generated list: import_table.inc) that has no real implementation yet. Every stub logs
// lib!Name, ordinal, r3..r8 and ctx.lr (CLAUDE.md §2: no silent stubs) and returns 0 in r3,
// or the failure listed in kStubResults.
// Imports with a real implementation (kernel_*.cpp) are emitted as DOWNPOUR_IMPORT_IMPL
// by tools/gen_import_stubs.py and skipped here.

#include "imports.h"
#include "guest_memory.h"
#include "kernel_objects.h"
#include "log.h"

#include <ppc_context.h>

#include <atomic>
#include <cstring>

namespace
{
    constexpr uint32_t kLogFirstCalls = 8;    // full log line for the first N calls of each import
    constexpr uint32_t kLogEveryNth = 10000;  // then one line every Nth call

    std::atomic<uint32_t> g_unique_imports_hit{0};
    thread_local const char* g_last_import = nullptr;
    thread_local uint32_t g_last_import_lr = 0;

    // Debug watch (--watch ADDR): a guest u32 checked at every import call; a change is
    // logged with the import that observed it, which brackets the code that wrote it.
    uint32_t g_watch_addr = 0;
    uint32_t g_watch_value = 0;

    void CheckWatch(const char* name, uint32_t lr)
    {
        if (g_watch_addr == 0)
            return;
        const uint32_t v = GuestMemory::Read32(g_watch_addr);
        if (v != g_watch_value)
        {
            LOG_KERNEL(WARN, "WATCH 0x%08X: %08X -> %08X (seen on thread %u at %s, lr=%08X; previous import: %s lr=%08X)",
                       g_watch_addr, g_watch_value, v, Kernel::CurrentThreadId(), name, lr, g_last_import ? g_last_import : "(none)",
                       g_last_import_lr);
            g_watch_value = v;
        }
    }

    void LogStubCall(std::atomic<uint32_t>& counter, const char* lib, uint32_t ordinal, const char* name,
                     const PPCContext& ctx, uint32_t result)
    {
        CheckWatch(name, uint32_t(ctx.lr));
        g_last_import = name;
        g_last_import_lr = uint32_t(ctx.lr);
        const uint32_t n = counter.fetch_add(1) + 1;
        if (n == 1)
            g_unique_imports_hit.fetch_add(1);
        if (n <= kLogFirstCalls || n % kLogEveryNth == 0)
        {
            LOG_KERNEL(WARN, "STUB %s!%s (ord 0x%03X) #%u r3=%08X r4=%08X r5=%08X r6=%08X r7=%08X r8=%08X lr=%08X -> %08X",
                       lib, name, ordinal, n, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32,
                       uint32_t(ctx.lr), result);
            if (n == kLogFirstCalls)
                LOG_KERNEL(WARN, "STUB %s!%s: further calls logged every %u", lib, name, kLogEveryNth);
        }
    }
}

namespace
{
    // Results of the remaining stubs (stub audit, docs/phase3-playable.md). None of these
    // imports has been reached in play. Those that report success through 0 and have outputs
    // fail instead, in their own API's terms, so a future caller takes its error path rather
    // than reading untouched outputs; each family's callers were checked to test the result.
    constexpr uint32_t X_ERROR_FUNCTION_FAILED = 0x65B;
    constexpr uint32_t X_ERROR_INVALID_PARAMETER = 0x57;
    constexpr uint32_t X_E_FAIL = 0x80004005;
    constexpr uint32_t STATUS_UNSUCCESSFUL = 0xC0000001;
    constexpr uint32_t STATUS_NOT_IMPLEMENTED = 0xC0000002;
    constexpr uint32_t STATUS_INVALID_HANDLE = 0xC0000008;
    constexpr uint32_t STATUS_NOT_FOUND = 0xC0000225;
    constexpr uint32_t SOCKET_ERROR = 0xFFFFFFFF; // also INVALID_SOCKET, WSA_WAIT_FAILED
    constexpr uint32_t WSAENETDOWN = 10050;

    struct StubResult
    {
        const char* name;
        uint32_t result;
    };
    constexpr StubResult kStubResults[] = {
        // XAM UI: no system UI exists. A failure (not X_ERROR_IO_PENDING) means the overlapped
        // is never completed, so no caller waits on it. Callers are the XAPI wrappers
        // sub_82B5AB80..sub_82B5AC28, which return the result to the title;
        // XamShowMessageBoxUIEx's caller sub_82173E50 tests for 997 (pending).
        {"XamShowFriendRequestUI", X_ERROR_FUNCTION_FAILED},
        {"XamShowFriendsUI", X_ERROR_FUNCTION_FAILED},
        {"XamShowGameInviteUI", X_ERROR_FUNCTION_FAILED},
        {"XamShowGamerCardUIForXUID", X_ERROR_FUNCTION_FAILED},
        {"XamShowMarketplaceUI", X_ERROR_FUNCTION_FAILED},
        {"XamShowMessageBoxUI", X_ERROR_FUNCTION_FAILED},
        {"XamShowMessageBoxUIEx", X_ERROR_FUNCTION_FAILED},
        {"XamShowMessageComposeUI", X_ERROR_FUNCTION_FAILED},
        {"XamShowMessagesUI", X_ERROR_FUNCTION_FAILED},
        {"XamShowPlayerReviewUI", X_ERROR_FUNCTION_FAILED},
        {"XamShowPlayersUI", X_ERROR_FUNCTION_FAILED},
        {"XamShowQuickChatUI", X_ERROR_FUNCTION_FAILED},
        {"XamShowSigninUIp", X_ERROR_FUNCTION_FAILED},
        {"XamShowVoiceMailUI", X_ERROR_FUNCTION_FAILED},
        // XAM user / content / tiles with handle or buffer outputs.
        {"XamUserCreateStatsEnumerator", X_ERROR_FUNCTION_FAILED},
        {"XamUserCreatePlayerEnumerator", X_ERROR_FUNCTION_FAILED},
        {"XamUserAreUsersFriends", X_ERROR_FUNCTION_FAILED},
        {"XamContentInstall", X_ERROR_FUNCTION_FAILED},
        {"XamReadTileToTexture", X_ERROR_FUNCTION_FAILED},
        {"XamParseGamerTileKey", X_ERROR_FUNCTION_FAILED},   // sub_82B5A9E0 tests r3 != 0
        {"XamWriteGamerTile", X_ERROR_FUNCTION_FAILED},
        {"XamCreateEnumeratorHandle", X_ERROR_INVALID_PARAMETER}, // Xenia's value; callers test > 0
        {"XamGetPrivateEnumStructureFromHandle", STATUS_INVALID_HANDLE},
        {"XMsgSystemProcessCall", X_E_FAIL},                  // as an unhandled XMsg message
        {"XamContentLaunchImage", STATUS_UNSUCCESSFUL},
        // Imports first seen in the Burger King titles (2006 XDK). Failures until Phase 1/3 give
        // each a real implementation; none of them may report success without its outputs.
        // IoDismount*/Stfs*/XeKeysConsole* have no Xenia implementation: fail them.
        {"IoDismountVolumeByFileHandle", STATUS_UNSUCCESSFUL},
        {"NtDeviceIoControlFile", STATUS_UNSUCCESSFUL},
        {"StfsControlDevice", STATUS_UNSUCCESSFUL},
        {"StfsCreateDevice", STATUS_UNSUCCESSFUL},
        {"XamTaskSchedule", STATUS_UNSUCCESSFUL},             // Xenia starts a thread here
        {"XamTaskCloseHandle", STATUS_UNSUCCESSFUL},
        {"XamTaskShouldExit", 0},                             // Xenia: always 0 (keep running)
        {"XeKeysConsolePrivateKeySign", 0},                   // FALSE: not signed
        {"XeKeysConsoleSignatureVerification", 0},            // FALSE: signature not verified
       // sub_826BB9C8 tests < 0
        // Kernel objects and modules: callers test the NTSTATUS (sub_82174EB8, sub_82174F78,
        // sub_82174FC8, sub_821745D0, sub_82174330, sub_82174C78, sub_826BBD08/40/C8/88,
        // sub_82CB6478, sub_82CC5720).
        {"NtCreateIoCompletion", STATUS_NOT_IMPLEMENTED},
        {"NtSetIoCompletion", STATUS_NOT_IMPLEMENTED},
        {"NtRemoveIoCompletion", STATUS_NOT_IMPLEMENTED},
        {"ObOpenObjectByPointer", STATUS_NOT_IMPLEMENTED},
        {"NtQueryVolumeInformationFile", STATUS_NOT_IMPLEMENTED},
        {"XexLoadImage", STATUS_NOT_IMPLEMENTED},
        {"XexUnloadImage", STATUS_NOT_IMPLEMENTED},
        {"XexGetProcedureAddress", STATUS_NOT_IMPLEMENTED},
        {"XeKeysGetKey", STATUS_UNSUCCESSFUL},
        // No symbolic links in the VFS: the one creator, sub_82670460, tests `cmpwi r3,0 / bge`
        // and logs through sub_82669C40 on failure; its counterpart sub_8266F718 deletes it.
        {"ObCreateSymbolicLink", STATUS_NOT_IMPLEMENTED},
        {"ObDeleteSymbolicLink", STATUS_NOT_IMPLEMENTED},
        {"NtReadFileScatter", STATUS_NOT_IMPLEMENTED},        // no call site in the title
        // VERIFIED_NOOP results of 0 (each one Xenia's value, with no output left unwritten):
        // RtlImageXexHeaderField returns the field or 0 when absent; its one caller
        // (sub_82179900) asks for 0x00020401 (default heap size), which this xex's header does
        // not carry, and only when XexExecutableModuleHandle is set. DbgBreakPoint: no
        // debugger.
        {"RtlImageXexHeaderField", 0},
        {"DbgBreakPoint", 0},
        // Winsock: no network. Calls returning a socket or SOCKET_ERROR fail; the BOOL and
        // event-handle calls return FALSE / WSA_INVALID_EVENT (0, the default).
        {"NetDll_getsockopt", SOCKET_ERROR},
        {"NetDll_getpeername", SOCKET_ERROR},
        {"NetDll_shutdown", SOCKET_ERROR},
        {"NetDll_WSASend", SOCKET_ERROR},
        {"NetDll_WSASendTo", SOCKET_ERROR},
        {"NetDll_WSARecv", SOCKET_ERROR},
        {"NetDll_WSARecvFrom", SOCKET_ERROR},
        {"NetDll_WSAEventSelect", SOCKET_ERROR},
        {"NetDll_WSAWaitForMultipleEvents", SOCKET_ERROR},
        {"NetDll_WSACancelOverlappedIO", SOCKET_ERROR},
        // XNet calls that return an error code (0 = success) with outputs.
        {"NetDll_XNetCreateKey", WSAENETDOWN},
        {"NetDll_XNetUnregisterKey", WSAENETDOWN},
        {"NetDll_XNetServerToInAddr", WSAENETDOWN},
        {"NetDll_XNetTsAddrToInAddr", WSAENETDOWN},
        {"NetDll_XNetInAddrToXnAddr", WSAENETDOWN},
        {"NetDll_XNetInAddrToServer", WSAENETDOWN},
        {"NetDll_XNetUnregisterInAddr", WSAENETDOWN},
        {"NetDll_XNetXnAddrToMachineId", WSAENETDOWN},
        {"NetDll_XNetConnect", WSAENETDOWN},
        {"NetDll_XNetDnsLookup", WSAENETDOWN},
        {"NetDll_XNetQosLookup", WSAENETDOWN},
        {"NetDll_XNetQosServiceLookup", WSAENETDOWN},
        {"NetDll_XNetQosGetListenStats", WSAENETDOWN},
        {"NetDll_XNetGetOpt", WSAENETDOWN},
        {"NetDll_XNetSetOpt", WSAENETDOWN},
        // System-side XNet (Xnp*): only the network stack's own internals call them.
        {"NetDll_XnpLoadConfigParams", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpSaveConfigParams", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpConfigUPnP", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpConfig", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpGetConfigStatus", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpLoadMachineAccount", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpSaveMachineAccount", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpCapture", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpEthernetInterceptSetCallbacks", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpEthernetInterceptXmit", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpEthernetInterceptRecv", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpLogonGetStatus", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpLogonGetQFlags", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpLogonSetQFlags", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpLogonSetQEvent", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpLogonClearQEvent", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpLogonGetQVals", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpLogonSetQVals", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpLogonSetPState", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpGetVlanXboxName", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpSetVlanXboxName", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpGetActiveSocketList", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpNoteSystemTime", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpRegisterKeyForCallerType", STATUS_UNSUCCESSFUL},
        {"NetDll_XnpUnregisterKeyForCallerType", STATUS_UNSUCCESSFUL},
    };

    uint32_t StubReturnValue(const char* name)
    {
        for (const StubResult& r : kStubResults)
            if (strcmp(r.name, name) == 0)
                return r.result;
        return 0;
    }
}

#define DOWNPOUR_IMPORT_FUNC(lib, ordinal, Name, thunk)                         \
    namespace { std::atomic<uint32_t> g_calls_##Name{0}; }                       \
    PPC_FUNC(__imp__##Name)                                                      \
    {                                                                            \
        (void)base;                                                              \
        static const uint32_t result = StubReturnValue(#Name);                   \
        LogStubCall(g_calls_##Name, #lib, ordinal, #Name, ctx, result);          \
        ctx.r3.u64 = result;                                                     \
    }
#define DOWNPOUR_IMPORT_VAR(lib, ordinal, Name, record)
#define DOWNPOUR_IMPORT_IMPL(lib, ordinal, Name, thunk) // defined in kernel_*.cpp
#include DOWNPOUR_IMPORT_TABLE
#undef DOWNPOUR_IMPORT_FUNC
#undef DOWNPOUR_IMPORT_VAR
#undef DOWNPOUR_IMPORT_IMPL

namespace Imports
{
    void InstallVariableImports()
    {
        // A variable import's record slot receives the guest address of the exported
        // variable. The real kernel objects are not modelled yet: each gets a zeroed
        // placeholder block so reads are well-defined and show up as 0 in traces.
        constexpr uint32_t kPlaceholderSize = 0x100;
#define DOWNPOUR_IMPORT_FUNC(lib, ordinal, Name, thunk)
#define DOWNPOUR_IMPORT_IMPL(lib, ordinal, Name, thunk)
#define DOWNPOUR_IMPORT_VAR(lib, ordinal, Name, record)                                              \
        {                                                                                             \
            const uint32_t block = GuestMemory::Alloc(kPlaceholderSize, 16);                          \
            GuestMemory::Write32(record, block);                                                      \
            LOG_KERNEL(WARN, "VAR  %s!%s (ord 0x%03X): record 0x%08X -> zeroed placeholder 0x%08X",    \
                       #lib, #Name, ordinal, uint32_t(record), block);                                \
            if (strcmp(#Name, "KeTimeStampBundle") == 0)                                              \
                Kernel::StartTimeStampBundle(block);                                                  \
            if (strcmp(#Name, "XboxKrnlVersion") == 0)                                                \
            {                                                                                         \
                /* Xenia's values: 2.0xFFFF.0xFFFF, qfe 0x80 (titles only compare >=) */               \
                GuestMemory::Write16(block + 0, 2);                                                   \
                GuestMemory::Write16(block + 2, 0xFFFF);                                              \
                GuestMemory::Write16(block + 4, 0xFFFF);                                              \
                GuestMemory::Base()[block + 6] = 0x80;                                                \
            }                                                                                         \
        }
#include DOWNPOUR_IMPORT_TABLE
#undef DOWNPOUR_IMPORT_FUNC
#undef DOWNPOUR_IMPORT_VAR
#undef DOWNPOUR_IMPORT_IMPL
    }

    void NoteCall(const char* name, uint32_t lr)
    {
        CheckWatch(name, lr);
        g_last_import = name;
        g_last_import_lr = lr;
    }

    void SetWatch(uint32_t guest_addr)
    {
        g_watch_addr = guest_addr;
        g_watch_value = guest_addr != 0 ? GuestMemory::Read32(guest_addr) : 0;
        LOG_KERNEL(INFO, "WATCH 0x%08X = %08X", guest_addr, g_watch_value);
    }

    const char* LastImport(uint32_t* lr)
    {
        if (lr != nullptr)
            *lr = g_last_import_lr;
        return g_last_import;
    }

    uint32_t UniqueImportsHit()
    {
        return g_unique_imports_hit.load();
    }
}
