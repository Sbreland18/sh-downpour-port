// xam user profile: one local profile signed in as user 0, as Xenia's user_profile.cc (XUID
// 0xB13EBABEBABEBABE, name "User", local + online type bits), with its profile settings.
// Title-specific settings (binary, ids with (id & 0x3F00) == 0x3F00) are kept in the portable
// save directory: <save dir>\profile\<title id>\<setting id>.bin.
//
// X_USER_PROFILE_SETTING (40 bytes, big-endian, Xenia user_profile.h): +0x00 from (0 unset,
// 1 profile, 2 title specific), +0x04 unknown, +0x08 user index (u32) or XUID (u64), +0x10
// setting id, +0x14 unknown, +0x18 data: +0x18 type (u8), +0x20 value (s32 / f32 / s64), or
// +0x20 size and +0x24 pointer for strings and binary data. Setting id bits: 0-13 id, 16-27
// maximum data size, 28-31 type (0 content, 1 s32, 2 s64, 3 double, 4 UTF-16 string, 5 float,
// 6 binary, 7 date-time).

#include "guest_memory.h"
#include "imports.h"
#include "log.h"
#include "vfs.h"
#include "xam_common.h"

#include <ppc_context.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    constexpr uint64_t kXuid = 0xB13EBABEBABEBABEull;
    constexpr const char* kName = "User";
    constexpr uint32_t kProfileType = 1 | 2;
    constexpr uint32_t kSettingSize = 40;

    struct DefaultSetting
    {
        uint32_t id;
        uint32_t value;           // s32, or float bits
        const char16_t* text;     // UTF-16 strings
    };
    // Xenia user_profile.cc UserProfile::UserProfile defaults.
    const DefaultSetting kDefaults[] = {
        {0x10040002, 0, nullptr},          // XPROFILE_GAMER_YAXIS_INVERSION
        {0x10040003, 3, nullptr},          // XPROFILE_OPTION_CONTROLLER_VIBRATION
        {0x10040004, 0, nullptr},          // XPROFILE_GAMERCARD_ZONE
        {0x10040005, 0, nullptr},          // XPROFILE_GAMERCARD_REGION
        {0x10040006, 0xFA, nullptr},       // XPROFILE_GAMERCARD_CRED
        {0x5004000B, 0, nullptr},          // XPROFILE_GAMERCARD_REP (float 0.0)
        {0x1004000C, 0, nullptr},          // XPROFILE_OPTION_VOICE_MUTED
        {0x1004000D, 0, nullptr},          // XPROFILE_OPTION_VOICE_THRU_SPEAKERS
        {0x1004000E, 0x64, nullptr},       // XPROFILE_OPTION_VOICE_VOLUME
        {0x402C0011, 0, u""},              // XPROFILE_GAMERCARD_MOTTO
        {0x10040012, 1, nullptr},          // XPROFILE_GAMERCARD_TITLES_PLAYED
        {0x10040013, 0, nullptr},          // XPROFILE_GAMERCARD_ACHIEVEMENTS_EARNED
        {0x10040015, 0, nullptr},          // XPROFILE_GAMER_DIFFICULTY
        {0x10040018, 0, nullptr},          // XPROFILE_GAMER_CONTROL_SENSITIVITY
        {0x1004001D, 0xFFFF0000u, nullptr}, // preferred color 1
        {0x1004001E, 0xFF00FF00u, nullptr}, // preferred color 2
        {0x10040022, 1, nullptr},          // XPROFILE_GAMER_ACTION_AUTO_AIM
        {0x10040023, 0, nullptr},          // XPROFILE_GAMER_ACTION_AUTO_CENTER
        {0x10040024, 0, nullptr},          // XPROFILE_GAMER_ACTION_MOVEMENT_CONTROL
        {0x10040026, 0, nullptr},          // XPROFILE_GAMER_RACE_TRANSMISSION
        {0x10040027, 0, nullptr},          // XPROFILE_GAMER_RACE_CAMERA_LOCATION
        {0x10040028, 0, nullptr},          // XPROFILE_GAMER_RACE_BRAKE_CONTROL
        {0x10040029, 0, nullptr},          // XPROFILE_GAMER_RACE_ACCELERATOR_CONTROL
        {0x10040038, 0, nullptr},          // XPROFILE_GAMERCARD_TITLE_CRED_EARNED
        {0x10040039, 0, nullptr},          // XPROFILE_GAMERCARD_TITLE_ACHIEVEMENTS_EARNED
        {0x4064000F, 0, u"gamercard_picture_key"}, // XPROFILE_GAMERCARD_PICTURE_KEY
    };

    bool IsTitleSpecific(uint32_t id)
    {
        return (id & 0x3F00) == 0x3F00;
    }

    fs::path SettingFile(uint32_t id)
    {
        char title[16], name[24];
        snprintf(title, sizeof(title), "%08X", GuestMemory::TitleId());
        snprintf(name, sizeof(name), "%08X.bin", id);
        return Vfs::SaveDirectory() / "profile" / title / name;
    }

    const DefaultSetting* FindDefault(uint32_t id)
    {
        for (const DefaultSetting& s : kDefaults)
            if (s.id == id)
                return &s;
        return nullptr;
    }

    bool KnownSetting(uint32_t id)
    {
        // The three title-specific binaries (XPROFILE_TITLE_SPECIFIC1-3) and the defaults.
        return FindDefault(id) != nullptr || id == 0x63E83FFF || id == 0x63E83FFE || id == 0x63E83FFD;
    }

    void Finish(PPCContext& ctx, uint32_t overlapped, uint32_t result)
    {
        if (overlapped != 0)
        {
            Xam::CompleteOverlappedImmediate(overlapped, result);
            ctx.r3.u64 = Xam::X_ERROR_IO_PENDING;
            return;
        }
        ctx.r3.u64 = result;
    }
}

// XamUserGetSigninState(user) -> 1 (signed in locally) for user 0, 0 otherwise.
PPC_FUNC(__imp__XamUserGetSigninState)
{
    (void)base;
    IMPORT_ENTER(XamUserGetSigninState);
    ctx.r3.u64 = ctx.r3.u32 == 0 ? 1 : 0;
}

// XamUserGetXUID(user, type_mask, u64* xuid) -> HRESULT
PPC_FUNC(__imp__XamUserGetXUID)
{
    (void)base;
    IMPORT_ENTER(XamUserGetXUID);
    const uint32_t user = ctx.r3.u32, mask = ctx.r4.u32, out = ctx.r5.u32;
    if (out == 0 || user >= 4)
    {
        ctx.r3.u64 = Xam::X_E_INVALIDARG;
        return;
    }
    const bool found = user == 0 && (kProfileType & mask) != 0;
    GuestMemory::Write64(out, found ? kXuid : 0);
    ctx.r3.u64 = found ? Xam::X_E_SUCCESS : Xam::X_E_NO_SUCH_USER;
}

// XamUserGetSigninInfo(user, flags, X_USER_SIGNIN_INFO* info) -> HRESULT, as Xenia: the
// 40-byte info (+0x00 XUID u64, +0x08 unknown, +0x0C signin state, +0x10/+0x14 unknown, +0x18
// name, 16 chars) is zeroed, then filled for user 0; other users X_E_NO_SUCH_USER. Condemned 2
// calls it for user 0 from 0x8283CE3C (lr 8283CE40) once the first level starts.
PPC_FUNC(__imp__XamUserGetSigninInfo)
{
    IMPORT_ENTER(XamUserGetSigninInfo);
    const uint32_t user = ctx.r3.u32, info = ctx.r5.u32;
    if (info == 0)
    {
        ctx.r3.u64 = Xam::X_E_INVALIDARG;
        return;
    }
    memset(base + info, 0, 40);
    if (user != 0)
    {
        ctx.r3.u64 = Xam::X_E_NO_SUCH_USER;
        return;
    }
    GuestMemory::Write64(info, kXuid);
    GuestMemory::Write32(info + 0x0C, 1); // signed in locally, as XamUserGetSigninState
    memcpy(base + info + 0x18, kName, std::min<size_t>(strlen(kName), 15));
    ctx.r3.u64 = Xam::X_E_SUCCESS;
}

// XamUserGetName(user, char* buffer, buffer_length) -> X_RESULT
PPC_FUNC(__imp__XamUserGetName)
{
    IMPORT_ENTER(XamUserGetName);
    const uint32_t user = ctx.r3.u32, buffer = ctx.r4.u32, length = ctx.r5.u32;
    if (user >= 4)
    {
        ctx.r3.u64 = Xam::X_E_INVALIDARG;
        return;
    }
    if (user != 0)
    {
        ctx.r3.u64 = Xam::X_E_NO_SUCH_USER;
        return;
    }
    const uint32_t n = std::min<uint32_t>(length, 16);
    if (buffer != 0 && n != 0)
    {
        memset(base + buffer, 0, n);
        memcpy(base + buffer, kName, std::min<size_t>(strlen(kName), n - 1));
    }
    ctx.r3.u64 = Xam::X_E_SUCCESS;
}

// XamShowKeyboardUI(user, flags, const char16* default_text, title, description, char16* buffer,
//                   buffer_length, overlapped) -> X_ERROR_IO_PENDING (overlapped) or X_ERROR_SUCCESS.
// There is no on-screen keyboard: as Xenia without a UI (xam_ui.cc, headless), the text is the
// default text, completed at once. A title that gives none gets the profile's name, so that
// what it names this way is never empty. Big Bumpin's CharacterTool asks here for the name of
// a saved character (default text null); with the earlier failure (X_ERROR_FUNCTION_FAILED) it
// went on to call a null callback (bctrl at 0x821378AC) after saving.
PPC_FUNC(__imp__XamShowKeyboardUI)
{
    (void)base;
    IMPORT_ENTER(XamShowKeyboardUI);
    const uint32_t default_text = ctx.r5.u32, buffer = ctx.r8.u32, length = ctx.r9.u32, overlapped = ctx.r10.u32;
    if (buffer == 0 || length == 0)
    {
        ctx.r3.u64 = Xam::X_ERROR_INVALID_PARAMETER;
        return;
    }
    std::u16string text;
    if (default_text != 0)
        for (uint32_t i = 0; i < 256; i++)
        {
            const uint16_t c = GuestMemory::Read16(default_text + 2 * i);
            if (c == 0)
                break;
            text.push_back(char16_t(c));
        }
    const bool from_profile = text.empty();
    if (from_profile)
        for (const char* p = kName; *p != 0; p++)
            text.push_back(char16_t(static_cast<unsigned char>(*p)));
    const uint32_t n = std::min<uint32_t>(uint32_t(text.size()), length - 1);
    for (uint32_t i = 0; i < n; i++)
        GuestMemory::Write16(buffer + 2 * i, uint16_t(text[i]));
    GuestMemory::Write16(buffer + 2 * n, 0);
    LOG_KERNEL(INFO, "XamShowKeyboardUI(user %u, flags %08X): no keyboard; %u characters of the %s (lr=%08X)", ctx.r3.u32,
               ctx.r4.u32, n, from_profile ? "profile name" : "default text", uint32_t(ctx.lr));
    if (overlapped != 0)
    {
        Xam::CompleteOverlappedImmediate(overlapped, Xam::X_ERROR_SUCCESS);
        ctx.r3.u64 = Xam::X_ERROR_IO_PENDING;
        return;
    }
    ctx.r3.u64 = Xam::X_ERROR_SUCCESS;
}

// XamUserCheckPrivilege(user, mask, u32* result): no privileges (Xenia's answer; no Live).
PPC_FUNC(__imp__XamUserCheckPrivilege)
{
    (void)base;
    IMPORT_ENTER(XamUserCheckPrivilege);
    const uint32_t user = ctx.r3.u32;
    if (user != 0xFF && user >= 4)
    {
        ctx.r3.u64 = Xam::X_ERROR_INVALID_PARAMETER;
        return;
    }
    if (user != 0xFF && user != 0)
    {
        ctx.r3.u64 = Xam::X_ERROR_NO_SUCH_USER;
        return;
    }
    if (ctx.r5.u32 != 0)
        GuestMemory::Write32(ctx.r5.u32, 0);
    ctx.r3.u64 = Xam::X_ERROR_SUCCESS;
}

// XamUserReadProfileSettings(title_id, user, xuid_count, xuids, setting_count, setting_ids,
//                            u32* buffer_size, buffer, overlapped (stack))
PPC_FUNC(__imp__XamUserReadProfileSettings)
{
    IMPORT_ENTER(XamUserReadProfileSettings);
    const uint32_t user = ctx.r4.u32, xuid_count = ctx.r5.u32, xuids = ctx.r6.u32;
    const uint32_t count = ctx.r7.u32, ids = ctx.r8.u32, size_ptr = ctx.r9.u32, buffer = ctx.r10.u32;
    const uint32_t overlapped = Xam::StackArg(ctx, 8);
    if (count < 1 || count > 32 || size_ptr == 0 || ids == 0)
    {
        ctx.r3.u64 = Xam::X_ERROR_INVALID_PARAMETER;
        return;
    }
    const uint32_t buffer_size = GuestMemory::Read32(size_ptr);
    if (buffer_size != 0 && buffer == 0)
    {
        ctx.r3.u64 = Xam::X_ERROR_INVALID_PARAMETER;
        return;
    }
    const uint32_t copies = xuid_count != 0 ? xuid_count : 1;
    uint32_t header = 0, data = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const uint32_t id = GuestMemory::Read32(ids + i * 4);
        header += kSettingSize;
        const uint32_t type = id >> 28;
        if (type == 4 || type == 6)
            data += (id >> 16) & 0xFFF;
    }
    const uint32_t needed = 8 + header * copies + data * copies;
    if (buffer == 0 || buffer_size < needed)
    {
        if (buffer_size == 0)
            GuestMemory::Write32(size_ptr, needed);
        ctx.r3.u64 = Xam::X_ERROR_INSUFFICIENT_BUFFER;
        return;
    }
    if (xuids == 0 && user != 0)
    {
        Finish(ctx, overlapped, Xam::X_ERROR_NO_SUCH_USER);
        return;
    }
    if (xuid_count > 1 || (xuid_count == 1 && GuestMemory::Read64(xuids) != kXuid))
        LOG_KERNEL(WARN, "XamUserReadProfileSettings: %u XUIDs (first %016llX); answering for the local profile", xuid_count,
                   xuid_count != 0 ? static_cast<unsigned long long>(GuestMemory::Read64(xuids)) : 0ull);
    for (uint32_t i = 0; i < count; ++i)
    {
        const uint32_t id = GuestMemory::Read32(ids + i * 4);
        if (!KnownSetting(id))
        {
            LOG_KERNEL(WARN, "XamUserReadProfileSettings: unknown setting %08X (lr=%08X)", id, uint32_t(ctx.lr));
            Finish(ctx, overlapped, Xam::X_ERROR_INVALID_PARAMETER);
            return;
        }
    }
    GuestMemory::Write32(buffer + 0, count);
    GuestMemory::Write32(buffer + 4, buffer + 8);
    uint32_t data_ptr = buffer + 8 + count * kSettingSize;
    for (uint32_t i = 0; i < count; ++i)
    {
        const uint32_t id = GuestMemory::Read32(ids + i * 4);
        const uint32_t out = buffer + 8 + i * kSettingSize;
        const uint32_t type = id >> 28;
        memset(base + out, 0, kSettingSize);
        if (xuids != 0)
            GuestMemory::Write64(out + 0x08, kXuid);
        else
            GuestMemory::Write32(out + 0x08, user);
        GuestMemory::Write32(out + 0x10, id);
        bool set = false;
        if (const DefaultSetting* d = FindDefault(id))
        {
            set = true;
            GuestMemory::Write8(out + 0x18, static_cast<uint8_t>(type));
            if (d->text != nullptr)
            {
                const std::u16string s = d->text;
                if (!s.empty())
                {
                    GuestMemory::Write32(out + 0x20, static_cast<uint32_t>(2 * (s.size() + 1)));
                    GuestMemory::Write32(out + 0x24, data_ptr);
                    for (size_t c = 0; c <= s.size(); ++c, data_ptr += 2)
                        GuestMemory::Write16(data_ptr, c < s.size() ? static_cast<uint16_t>(s[c]) : 0);
                }
            }
            else
                GuestMemory::Write32(out + 0x20, d->value);
        }
        else
        {
            std::ifstream f(SettingFile(id), std::ios::binary);
            std::vector<char> bytes(std::istreambuf_iterator<char>(f), {});
            const uint32_t max = (id >> 16) & 0xFFF;
            if (f.is_open() || !bytes.empty())
            {
                set = true;
                bytes.resize(std::min<size_t>(bytes.size(), max));
                GuestMemory::Write8(out + 0x18, static_cast<uint8_t>(type));
                GuestMemory::Write32(out + 0x20, static_cast<uint32_t>(bytes.size()));
                GuestMemory::Write32(out + 0x24, bytes.empty() ? 0 : data_ptr);
                memcpy(base + data_ptr, bytes.data(), bytes.size());
                data_ptr += static_cast<uint32_t>(bytes.size());
            }
        }
        GuestMemory::Write32(out + 0x00, !set ? 0 : IsTitleSpecific(id) ? 2 : 1);
    }
    Finish(ctx, overlapped, Xam::X_ERROR_SUCCESS);
}

// XamUserWriteProfileSettings(title_id, user, setting_count, settings, overlapped)
PPC_FUNC(__imp__XamUserWriteProfileSettings)
{
    IMPORT_ENTER(XamUserWriteProfileSettings);
    const uint32_t user = ctx.r4.u32, count = ctx.r5.u32, settings = ctx.r6.u32, overlapped = ctx.r7.u32;
    if (settings == 0 || count == 0)
    {
        ctx.r3.u64 = Xam::X_ERROR_INVALID_PARAMETER;
        return;
    }
    if (user != 0)
    {
        Finish(ctx, overlapped, Xam::X_ERROR_NO_SUCH_USER);
        return;
    }
    for (uint32_t i = 0; i < count; ++i)
    {
        const uint32_t s = settings + i * kSettingSize;
        const uint32_t id = GuestMemory::Read32(s + 0x10);
        const uint8_t type = base[s + 0x18];
        if (type == 0xFF)
            continue; // unset
        if (type == 0 || type == 6) // content / binary
        {
            const uint32_t size = GuestMemory::Read32(s + 0x20), ptr = GuestMemory::Read32(s + 0x24);
            std::vector<char> bytes(size, 0);
            if (ptr != 0)
                memcpy(bytes.data(), base + ptr, size);
            std::error_code ec;
            const fs::path file = SettingFile(id);
            fs::create_directories(file.parent_path(), ec);
            std::ofstream(file, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            LOG_KERNEL(INFO, "XamUserWriteProfileSettings: setting %08X, %u bytes -> %s", id, size, file.string().c_str());
        }
        else
            LOG_KERNEL(WARN, "XamUserWriteProfileSettings: setting %08X of type %u not stored (as Xenia: only binary settings are)",
                       id, type);
    }
    Finish(ctx, overlapped, Xam::X_ERROR_SUCCESS);
}
