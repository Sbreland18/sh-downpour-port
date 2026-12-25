// xboxkrnl Rtl/Ex/Xex helpers that used to be logging stubs returning 0 without filling their
// outputs (docs/phase3-playable.md, "Stub audit"). Behaviour, constants and layouts follow
// Xenia (xboxkrnl_error.cc, xboxkrnl_rtl.cc, xboxkrnl_xconfig.cc, xboxkrnl_modules.cc); the
// title's call sites that depend on them are named at each function.

#include "guest_memory.h"
#include "imports.h"
#include "log.h"
#include "port_config.h"

#include <ppc_context.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <set>
#include <string>

namespace
{
    constexpr uint32_t X_STATUS_SUCCESS = 0x00000000;
    constexpr uint32_t X_STATUS_BUFFER_TOO_SMALL = 0xC0000023;
    constexpr uint32_t X_STATUS_INVALID_PARAMETER_1 = 0xC00000EF;
    constexpr uint32_t X_STATUS_INVALID_PARAMETER_2 = 0xC00000F0;
    constexpr uint32_t X_STATUS_INVALID_PARAMETER_3 = 0xC00000F1;

    // RtlNtStatusToDosError entries of Xenia's error_tables[] (xboxkrnl_error.cc), limited to
    // the statuses this runtime returns or the title is likely to see (file system, memory,
    // parameters, timeouts). Values read from the table, not inferred.
    struct StatusMapping
    {
        uint32_t status;
        uint32_t error;
    };
    constexpr StatusMapping kStatusToError[] = {
        {0x00000103, 997},  // STATUS_PENDING -> ERROR_IO_PENDING
        {0x80000005, 234},  // STATUS_BUFFER_OVERFLOW -> ERROR_MORE_DATA
        {0x80000006, 18},   // STATUS_NO_MORE_FILES -> ERROR_NO_MORE_FILES
        {0x8000001A, 259},  // STATUS_NO_MORE_ENTRIES -> ERROR_NO_MORE_ITEMS
        {0xC0000001, 31},   // STATUS_UNSUCCESSFUL -> ERROR_GEN_FAILURE
        {0xC0000002, 1},    // STATUS_NOT_IMPLEMENTED -> ERROR_INVALID_FUNCTION
        {0xC0000005, 998},  // STATUS_ACCESS_VIOLATION -> ERROR_NOACCESS
        {0xC0000008, 6},    // STATUS_INVALID_HANDLE -> ERROR_INVALID_HANDLE
        {0xC000000D, 87},   // STATUS_INVALID_PARAMETER -> ERROR_INVALID_PARAMETER
        {0xC000000E, 2},    // STATUS_NO_SUCH_DEVICE -> ERROR_FILE_NOT_FOUND
        {0xC000000F, 2},    // STATUS_NO_SUCH_FILE -> ERROR_FILE_NOT_FOUND
        {0xC0000010, 1},    // STATUS_INVALID_DEVICE_REQUEST -> ERROR_INVALID_FUNCTION
        {0xC0000011, 38},   // STATUS_END_OF_FILE -> ERROR_HANDLE_EOF
        {0xC0000017, 8},    // STATUS_NO_MEMORY -> ERROR_NOT_ENOUGH_MEMORY
        {0xC0000022, 5},    // STATUS_ACCESS_DENIED -> ERROR_ACCESS_DENIED
        {0xC0000023, 122},  // STATUS_BUFFER_TOO_SMALL -> ERROR_INSUFFICIENT_BUFFER
        {0xC0000024, 6},    // STATUS_OBJECT_TYPE_MISMATCH -> ERROR_INVALID_HANDLE
        {0xC0000033, 123},  // STATUS_OBJECT_NAME_INVALID -> ERROR_INVALID_NAME
        {0xC0000034, 2},    // STATUS_OBJECT_NAME_NOT_FOUND -> ERROR_FILE_NOT_FOUND
        {0xC0000035, 183},  // STATUS_OBJECT_NAME_COLLISION -> ERROR_ALREADY_EXISTS
        {0xC0000039, 161},  // STATUS_OBJECT_PATH_INVALID -> ERROR_BAD_PATHNAME
        {0xC000003A, 3},    // STATUS_OBJECT_PATH_NOT_FOUND -> ERROR_PATH_NOT_FOUND
        {0xC000003B, 161},  // STATUS_OBJECT_PATH_SYNTAX_BAD -> ERROR_BAD_PATHNAME
        {0xC0000043, 32},   // STATUS_SHARING_VIOLATION -> ERROR_SHARING_VIOLATION
        {0xC0000054, 33},   // STATUS_FILE_LOCK_CONFLICT -> ERROR_LOCK_VIOLATION
        {0xC000007F, 112},  // STATUS_DISK_FULL -> ERROR_DISK_FULL
        {0xC000009A, 1450}, // STATUS_INSUFFICIENT_RESOURCES -> ERROR_NO_SYSTEM_RESOURCES
        {0xC00000BA, 5},    // STATUS_FILE_IS_A_DIRECTORY -> ERROR_ACCESS_DENIED
        {0xC00000BB, 50},   // STATUS_NOT_SUPPORTED -> ERROR_NOT_SUPPORTED
        {0xC00000E8, 1784}, // STATUS_INVALID_USER_BUFFER -> ERROR_INVALID_USER_BUFFER
        {0xC00000EF, 87},   // STATUS_INVALID_PARAMETER_1..4 -> ERROR_INVALID_PARAMETER
        {0xC00000F0, 87},
        {0xC00000F1, 87},
        {0xC00000F2, 87},
        {0xC0000101, 145},  // STATUS_DIRECTORY_NOT_EMPTY -> ERROR_DIR_NOT_EMPTY
        {0xC0000103, 267},  // STATUS_NOT_A_DIRECTORY -> ERROR_DIRECTORY
        {0xC0000120, 995},  // STATUS_CANCELLED -> ERROR_OPERATION_ABORTED
        {0xC000014B, 109},  // STATUS_PIPE_BROKEN -> ERROR_BROKEN_PIPE
        {0xC0000184, 22},   // STATUS_INVALID_DEVICE_STATE -> ERROR_BAD_COMMAND
    };
    constexpr uint32_t ERROR_MR_MID_NOT_FOUND = 317; // Xenia's (and Windows') default

    // FILETIME (100 ns units since 1601-01-01) <-> calendar, proleptic Gregorian.
    constexpr int64_t kTicksPerMs = 10000;
    constexpr int64_t kMsPerDay = 86400000;
    // Days from 1601-01-01 to 1970-01-01.
    constexpr int64_t kDays1601To1970 = 134774;

    // Howard Hinnant's civil-from-days / days-from-civil (days relative to 1970-01-01).
    void CivilFromDays(int64_t z, int64_t& y, unsigned& m, unsigned& d)
    {
        z += 719468;
        const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
        const unsigned doe = static_cast<unsigned>(z - era * 146097);
        const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
        y = static_cast<int64_t>(yoe) + era * 400;
        const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
        const unsigned mp = (5 * doy + 2) / 153;
        d = doy - (153 * mp + 2) / 5 + 1;
        m = mp < 10 ? mp + 3 : mp - 9;
        y += m <= 2;
    }

    int64_t DaysFromCivil(int64_t y, unsigned m, unsigned d)
    {
        y -= m <= 2;
        const int64_t era = (y >= 0 ? y : y - 399) / 400;
        const unsigned yoe = static_cast<unsigned>(y - era * 400);
        const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
        const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return era * 146097 + static_cast<int64_t>(doe) - 719468;
    }

    bool IsLeap(int64_t y)
    {
        return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    }
}

// u32 RtlNtStatusToDosError(NTSTATUS status). Xenia's rules: 0 and statuses with the customer
// bit (0x20000000) pass through; HRESULT_FROM_WIN32 (0x8007xxxx) and 0xC001xxxx give their low
// word; otherwise the table; unknown -> ERROR_MR_MID_NOT_FOUND (logged once per status).
// The title's SetLastError helper sub_82179598 (0x821795A8) stores the result as the thread's
// last error; with the old stub every failure (e.g. 0xC0000034 for a missing file) read back
// as ERROR_SUCCESS.
PPC_FUNC(__imp__RtlNtStatusToDosError)
{
    (void)base;
    IMPORT_ENTER(RtlNtStatusToDosError);
    uint32_t status = ctx.r3.u32;
    uint32_t result = ERROR_MR_MID_NOT_FOUND;
    if (status == 0 || (status & 0x20000000) != 0)
        result = status;
    else if ((status >> 16) == 0x8007)
        result = status & 0xFFFF;
    else
    {
        if ((status & 0xF0000000) == 0xD0000000)
            status &= ~0x30000000u;
        bool found = false;
        for (const StatusMapping& m : kStatusToError)
        {
            if (m.status == status)
            {
                result = m.error;
                found = true;
                break;
            }
        }
        if (!found && (status >> 16) == 0xC001)
        {
            result = status & 0xFFFF;
            found = true;
        }
        if (!found)
        {
            static std::mutex mutex;
            static std::set<uint32_t> logged;
            std::lock_guard lock(mutex);
            if (logged.insert(status).second)
                LOG_KERNEL(WARN, "RtlNtStatusToDosError: no mapping for %08X -> %u (lr=%08X)", status, result,
                           uint32_t(ctx.lr));
        }
    }
    ctx.r3.u64 = result;
}

// void RtlTimeToTimeFields(const u64* time, TIME_FIELDS* fields). TIME_FIELDS: eight BE u16
// year, month, day, hour, minute, second, milliseconds, weekday (0 = Sunday) (Xenia
// X_TIME_FIELDS). The title's caller sub_826BCDC0 (0x826BCDF4) copies the fields into a
// SYSTEMTIME without checking anything, so the old stub handed it uninitialised stack.
PPC_FUNC(__imp__RtlTimeToTimeFields)
{
    (void)base;
    IMPORT_ENTER(RtlTimeToTimeFields);
    const uint32_t time_ptr = ctx.r3.u32, fields = ctx.r4.u32;
    const int64_t ms_total = static_cast<int64_t>(GuestMemory::Read64(time_ptr)) / kTicksPerMs;
    const int64_t days = ms_total / kMsPerDay;
    const int64_t ms_of_day = ms_total % kMsPerDay;
    int64_t year = 0;
    unsigned month = 0, day = 0;
    CivilFromDays(days - kDays1601To1970, year, month, day);
    const uint16_t values[8] = {
        static_cast<uint16_t>(year),
        static_cast<uint16_t>(month),
        static_cast<uint16_t>(day),
        static_cast<uint16_t>(ms_of_day / 3600000),
        static_cast<uint16_t>(ms_of_day / 60000 % 60),
        static_cast<uint16_t>(ms_of_day / 1000 % 60),
        static_cast<uint16_t>(ms_of_day % 1000),
        static_cast<uint16_t>((days + 1) % 7), // 1601-01-01 was a Monday
    };
    for (int i = 0; i < 8; i++)
        GuestMemory::Write16(fields + 2 * i, values[i]);
}

// BOOLEAN RtlTimeFieldsToTime(const TIME_FIELDS* fields, u64* time). Returns 0 for an invalid
// date or time (year < 1601, month 1-12, day within the month, hour < 24, minute and second
// < 60, milliseconds < 1000; weekday ignored), as Xenia; otherwise writes the time, returns 1.
PPC_FUNC(__imp__RtlTimeFieldsToTime)
{
    (void)base;
    IMPORT_ENTER(RtlTimeFieldsToTime);
    const uint32_t fields = ctx.r3.u32, time_ptr = ctx.r4.u32;
    uint16_t f[7];
    for (int i = 0; i < 7; i++)
        f[i] = GuestMemory::Read16(fields + 2 * i);
    static constexpr uint8_t kDaysInMonth[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool valid = f[0] >= 1601 && f[1] >= 1 && f[1] <= 12 && f[2] >= 1 &&
                       f[2] <= kDaysInMonth[f[1] - 1] + ((f[1] == 2 && IsLeap(f[0])) ? 1 : 0) && f[3] < 24 &&
                       f[4] < 60 && f[5] < 60 && f[6] < 1000;
    if (!valid)
    {
        ctx.r3.u64 = 0;
        return;
    }
    const int64_t days = DaysFromCivil(f[0], f[1], f[2]) + kDays1601To1970;
    const int64_t ms = days * kMsPerDay + int64_t(f[3]) * 3600000 + int64_t(f[4]) * 60000 + int64_t(f[5]) * 1000 + f[6];
    GuestMemory::Write64(time_ptr, static_cast<uint64_t>(ms * kTicksPerMs));
    ctx.r3.u64 = 1;
}

// void RtlFillMemoryUlong(void* dest, u32 length, u32 pattern): length / 4 big-endian copies
// of pattern; trailing bytes untouched (Xenia). The title fills its scaler command buffer with
// type-2 NOPs this way (sub_826DE3B8, 0x826DE4D8: 800 bytes of 0x80000000).
PPC_FUNC(__imp__RtlFillMemoryUlong)
{
    (void)base;
    IMPORT_ENTER(RtlFillMemoryUlong);
    const uint32_t dest = ctx.r3.u32, count = ctx.r4.u32 >> 2, pattern = ctx.r5.u32;
    for (uint32_t i = 0; i < count; i++)
        GuestMemory::Write32(dest + 4 * i, pattern);
}

// u32 RtlCompareMemory(const void* a, const void* b, u32 length) -> number of leading equal bytes.
PPC_FUNC(__imp__RtlCompareMemory)
{
    IMPORT_ENTER(RtlCompareMemory);
    const uint32_t a = ctx.r3.u32, b = ctx.r4.u32, length = ctx.r5.u32;
    uint32_t n = 0;
    while (n < length && base[a + n] == base[b + n])
        n++;
    ctx.r3.u64 = n;
}

// u32 RtlCompareMemoryUlong(const void* src, u32 length, u32 pattern) -> number of bytes in
// the leading run of dwords equal to pattern; 0 if src or length is not 4-byte aligned (Xenia
// returns 0 there too).
PPC_FUNC(__imp__RtlCompareMemoryUlong)
{
    (void)base;
    IMPORT_ENTER(RtlCompareMemoryUlong);
    const uint32_t src = ctx.r3.u32, length = ctx.r4.u32, pattern = ctx.r5.u32;
    uint32_t n = 0;
    if ((src & 3) == 0 && (length & 3) == 0)
        while (n < length && GuestMemory::Read32(src + n) == pattern)
            n += 4;
    ctx.r3.u64 = n;
}

// NTSTATUS ExGetXConfigSetting(u16 category, u16 setting, void* buffer, u16 buffer_size,
//                              u16* required_size)
// Xenia's table (xboxkrnl_xconfig.cc): SECURED (2) / AV_REGION (2) = 0x00001000 (NTSC-U);
// USER (3) / 1-7 time zone = 0, 9 LANGUAGE = 1 (English; here graphics.ini Language, see
// below), 0xA VIDEO_FLAGS = 0x00040000,
// 0xC RETAIL_FLAGS = 0, 0xE COUNTRY = 103 (US, one byte). Unknown category or setting ->
// INVALID_PARAMETER_1 / _2; buffer too small -> BUFFER_TOO_SMALL; null buffer with a size ->
// INVALID_PARAMETER_3. *required_size gets the setting's size either way.
// Title callers: sub_826BE248 reads USER 1 and 2 (time zone bias and standard name) and fails
// on a negative status; sub_82173F18 reads SECURED 2 when XexCheckExecutablePrivilege(10);
// sub_8283CEA8 reads USER 9 (`li r4,9 / li r3,3`), and sub_826F9660 maps it to the string table
// sub_826F9700 opens (1 English, 3 German = database_string\Yeti.strdb, 4 French, 5 Spanish,
// 6 Italian; others none).
PPC_FUNC(__imp__ExGetXConfigSetting)
{
    IMPORT_ENTER(ExGetXConfigSetting);
    const uint16_t category = ctx.r3.u16, setting = ctx.r4.u16, buffer_size = ctx.r6.u16;
    const uint32_t buffer = ctx.r5.u32, required = ctx.r7.u32;
    uint8_t value[4] = {};
    uint32_t size = 0, status = X_STATUS_SUCCESS;
    auto set32 = [&](uint32_t v) {
        value[0] = uint8_t(v >> 24), value[1] = uint8_t(v >> 16), value[2] = uint8_t(v >> 8), value[3] = uint8_t(v);
        size = 4;
    };
    if (category == 2)
    {
        if (setting == 2)
            set32(0x00001000);
        else
            status = X_STATUS_INVALID_PARAMETER_2;
    }
    else if (category == 3)
    {
        if (setting >= 1 && setting <= 7)
            set32(0);
        else if (setting == 9)
            set32(Port::Config::Get().language);
        else if (setting == 0xA)
            set32(0x00040000);
        else if (setting == 0xC)
            set32(0);
        else if (setting == 0xE)
        {
            value[0] = 103;
            size = 1;
        }
        else
            status = X_STATUS_INVALID_PARAMETER_2;
    }
    else
        status = X_STATUS_INVALID_PARAMETER_1;

    if (status == X_STATUS_SUCCESS)
    {
        if (buffer != 0)
        {
            if (buffer_size < size)
                status = X_STATUS_BUFFER_TOO_SMALL;
            else
                memcpy(base + buffer, value, size);
        }
        else if (buffer_size != 0)
            status = X_STATUS_INVALID_PARAMETER_3;
    }
    else
        LOG_KERNEL(WARN, "ExGetXConfigSetting(%u, %u): unknown setting -> %08X (lr=%08X)", category, setting, status,
                   uint32_t(ctx.lr));
    if (required != 0)
        GuestMemory::Write16(required, static_cast<uint16_t>(size));
    ctx.r3.u64 = status;
}

// BOOL XexCheckExecutablePrivilege(u32 privilege) -> bit `privilege` of the XEX system flags
// (XEX_HEADER_SYSTEM_FLAGS), as Xenia. sub_82173F18 asks for privilege 10 and reads the AV
// region only when it is set.
PPC_FUNC(__imp__XexCheckExecutablePrivilege)
{
    (void)base;
    IMPORT_ENTER(XexCheckExecutablePrivilege);
    const uint32_t privilege = ctx.r3.u32;
    ctx.r3.u64 = privilege < 32 && (GuestMemory::XexSystemFlags() >> privilege & 1) != 0 ? 1 : 0;
}

// VERIFIED_NOOP: void KeEnableFpuExceptions(u32 enable). Host floating point never traps, and
// the recompiled code does not model FPSCR exception enables; Xenia is a no-op as well.
PPC_FUNC(__imp__KeEnableFpuExceptions)
{
    (void)base;
    IMPORT_ENTER(KeEnableFpuExceptions);
}

// VERIFIED_NOOP: KiApcNormalRoutineNop is the kernel's empty APC normal routine (by name and in
// Xenia); the title calls it once from 0x826CD400.
PPC_FUNC(__imp__KiApcNormalRoutineNop)
{
    (void)base;
    IMPORT_ENTER(KiApcNormalRoutineNop);
}

// NTSTATUS XexGetModuleHandle(const char* name, HANDLE* out): for a named module -> *out = 0 and
// STATUS_DLL_NOT_FOUND. No guest module objects exist (xam and xboxkrnl are host code). In
// Condemned 2 (not yet re-verified for the DOWNPOUR titles) its callers sub_82686D50 and sub_82686F90 ask only for "xam.xex" (0x82053914), and only when
// XamGetSystemVersion >= 0x200A3200: `bl XexGetModuleHandle / cmpwi r3,0 / blt`, then
// XexGetProcedureAddress(handle, 36 or 80) (a stub failing STATUS_NOT_IMPLEMENTED). On either
// failure they keep their function pointer at 0 and skip the call. (Xenia returns
// X_ERROR_NOT_FOUND, 0x490, for an unknown module; these callers test the sign, so the NTSTATUS
// form makes them take the failure path at the first call.)
//
// A null name means the title's own module (Xenia: GetExecutableModule). That gets a guest
// X_LDR_DATA_TABLE_ENTRY (0x64 bytes, Xenia xmodule.h) holding image_base +0x1C, image_size
// +0x20, full_image_size +0x38, entry_point +0x3C and a marker in checksum +0x48 (Xenia keeps
// its kernel handle there); dll_base +0x18 stays 0 as in Xenia. In the first boot logs Big
// Bumpin' and Sneak King got STATUS_DLL_NOT_FOUND here, then called XexGetModuleSection(0, "sig")
// (lr 0x820AB3E8 / 0x82096698) and quit to the dashboard; which name they pass is still to be
// confirmed from the next log.
namespace
{
    constexpr uint32_t kTitleModuleMarker = 0x584D4F44; // "XMOD"
    std::once_flag g_title_module_once;
    uint32_t g_title_module = 0;

    uint32_t TitleModuleHandle()
    {
        std::call_once(g_title_module_once, [] {
            const GuestMemory::XexImage& image = GuestMemory::XexImageInfo();
            g_title_module = GuestMemory::Alloc(0x64, 16);
            if (g_title_module == 0)
                return;
            GuestMemory::Write32(g_title_module + 0x1C, image.base);
            GuestMemory::Write32(g_title_module + 0x20, image.size);
            GuestMemory::Write32(g_title_module + 0x38, image.size);
            GuestMemory::Write32(g_title_module + 0x3C, image.entry);
            GuestMemory::Write32(g_title_module + 0x48, kTitleModuleMarker);
        });
        return g_title_module;
    }
}

PPC_FUNC(__imp__XexGetModuleHandle)
{
    (void)base;
    IMPORT_ENTER(XexGetModuleHandle);
    const uint32_t name = ctx.r3.u32;
    const uint32_t out = ctx.r4.u32;
    const uint32_t handle = name == 0 ? TitleModuleHandle() : 0;
    if (out != 0)
        GuestMemory::Write32(out, handle);
    ctx.r3.u64 = handle != 0 ? 0 : 0xC0000135; // STATUS_DLL_NOT_FOUND for any named module
}

// NTSTATUS XexLoadImage(const char* name, u32 flags, u32 min version, HANDLE* module): no other
// module can be loaded -> *module = 0 and STATUS_DLL_NOT_FOUND, as XexGetModuleHandle. The title asks
// for "xam.xex" (sub_8303F0E0, optional functions by ordinal): 8303F114 cmplwi r3,0 / 8303F118 beq
// skips them all when there is no module; sub_82D30078 and sub_82D30608 only do so to leave 3D output.
PPC_FUNC(__imp__XexLoadImage)
{
    (void)base;
    IMPORT_ENTER(XexLoadImage);
    std::string name;
    for (uint32_t a = ctx.r3.u32; a != 0 && name.size() < 64 && GuestMemory::Base()[a] != 0; a++)
        name += char(GuestMemory::Base()[a]);
    LOG_KERNEL(INFO, "XexLoadImage \"%s\": not available (lr=%08X)", name.c_str(), uint32_t(ctx.lr));
    if (ctx.r6.u32 != 0)
        GuestMemory::Write32(ctx.r6.u32, 0);
    ctx.r3.u64 = 0xC0000135;
}

// NTSTATUS XexGetModuleSection(HANDLE module, const char* name, void** data, u32* size), after
// Xenia (UserModule::GetSection): the title module's XEX_HEADER_RESOURCE_INFO entry whose
// 8-character name matches -> *data = its guest address, *size = its size, STATUS_SUCCESS;
// no such resource -> STATUS_NOT_FOUND; any other handle (including 0) ->
// STATUS_INVALID_HANDLE, as Xenia's object lookup fails.
PPC_FUNC(__imp__XexGetModuleSection)
{
    (void)base;
    IMPORT_ENTER(XexGetModuleSection);
    const uint32_t module = ctx.r3.u32;
    const uint32_t name_ptr = ctx.r4.u32;
    const uint32_t data_ptr = ctx.r5.u32;
    const uint32_t size_ptr = ctx.r6.u32;
    if (module == 0 || module != g_title_module)
    {
        LOG_KERNEL(WARN, "XexGetModuleSection: unknown module handle %08X (lr=%08X)", module, uint32_t(ctx.lr));
        ctx.r3.u64 = 0xC0000008; // STATUS_INVALID_HANDLE
        return;
    }
    std::string name;
    for (uint32_t i = 0; name_ptr != 0 && i < 8; i++)
    {
        const char c = char(GuestMemory::Base()[name_ptr + i]);
        if (c == 0)
            break;
        name += c;
    }
    uint32_t address = 0, size = 0;
    if (!GuestMemory::FindXexResource(name, address, size))
    {
        LOG_KERNEL(WARN, "XexGetModuleSection: no \"%s\" resource (lr=%08X)", name.c_str(), uint32_t(ctx.lr));
        ctx.r3.u64 = 0xC0000225; // STATUS_NOT_FOUND
        return;
    }
    if (data_ptr != 0)
        GuestMemory::Write32(data_ptr, address);
    if (size_ptr != 0)
        GuestMemory::Write32(size_ptr, size);
    ctx.r3.u64 = 0;
}
