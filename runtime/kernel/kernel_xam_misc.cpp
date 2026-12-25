// xam calls that used to be logging stubs returning 0 without filling their outputs
// (docs/phase3-playable.md, "Stub audit"): system info, notifications, XMsg app requests,
// sessions, achievements and Winsock startup. Behaviour and values follow Xenia (xam_info.cc,
// xam_video.cc, xam_notify.cc, xam_msg.cc, apps/*.cc, xam_user.cc, xam_net.cc); the title's
// call sites are named at each function.

#include "guest_memory.h"
#include "imports.h"
#include "kernel_objects.h"
#include "kernel_video.h"
#include "log.h"
#include "port_config.h"
#include "xam_common.h"
#include "xmp_music.h"
#include "achievements.h"
#include "achievement_list.h"

#include <ppc_context.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace
{
    constexpr uint32_t X_E_FAIL = 0x80004005;
    constexpr uint32_t X_STATUS_SUCCESS = 0;
    constexpr uint32_t X_STATUS_NOT_FOUND = 0xC0000225;

    // Xenia's XAM apps (app_manager.cc RegisterApps): XMP 0xFA, XGI 0xFB, XLiveBase 0xFC, XAM 0xFE.
    bool IsKnownApp(uint32_t app)
    {
        return app == 0xFA || app == 0xFB || app == 0xFC || app == 0xFE;
    }

    // Messages handled as Xenia's handlers (apps/xgi_app.cc, apps/xmp_app.cc, master):
    //   XGI 0xFB: 0xB0006 set context, 0xB0007 set property, 0xB0008 write achievements,
    //     0xB0010 session create, 0xB0011 session delete, 0xB0012 session join local,
    //     0xB0014 session start, 0xB0015 session end, 0xB0071 (unnamed): read only, success.
    //     0xB0041 get context: writes 0 to the context's value (+4) and fails (X_E_FAIL).
    //   XMP 0xFA: XmpMessage below.
    // Title senders: 0xB0006 sub_82B5A5B8 (0x82B5A600); 0xB0010 / 0xB0012 after
    // XamSessionRefObjByHandle (0x82CD1B80, 0x82CD1E44); 0xB0014 0x82CD2144, which retried it
    // thousands of times while it failed; 0x7001A sub_82CD61D0 (0x82CD6230) and 0x7001B
    // (0x82CD62B8), which turn a failure into an error code. Others return `handled` false.
    // UTF-8 (the SPA string tables) to UTF-16; malformed bytes become U+FFFD.
    std::u16string Utf8ToUtf16(const std::string& in)
    {
        std::u16string out;
        for (size_t i = 0; i < in.size();)
        {
            const unsigned char c = static_cast<unsigned char>(in[i]);
            const int extra = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
            uint32_t cp = extra == 0 ? c : extra == 1 ? (c & 0x1F) : extra == 2 ? (c & 0x0F) : (c & 0x07);
            bool ok = extra >= 0 && i + size_t(extra) < in.size() + (extra == 0 ? 1 : 0);
            for (int k = 1; ok && k <= extra; k++)
            {
                const unsigned char t = static_cast<unsigned char>(in[i + size_t(k)]);
                ok = (t & 0xC0) == 0x80;
                cp = cp << 6 | (t & 0x3F);
            }
            if (!ok)
            {
                out.push_back(u'\uFFFD');
                i++;
                continue;
            }
            i += size_t(extra) + 1;
            if (cp >= 0x10000)
            {
                cp -= 0x10000;
                out.push_back(char16_t(0xD800 + (cp >> 10)));
                out.push_back(char16_t(0xDC00 + (cp & 0x3FF)));
            }
            else
                out.push_back(char16_t(cp));
        }
        return out;
    }

    // XGI 0xB0008 (XUserWriteAchievements): buffer {u32 count, u32 pointer} (8 bytes), the
    // pointer to `count` entries of {u32 user index, u32 achievement id}. Layout from the
    // title's sender sub_82651860(count r3, entries r4, overlapped r5): stores r3 at r1+80 and
    // r4 at r1+84, then XMsgStartIORequest(251, 0xB0008 [lis r4,11; ori r4,r4,8], r1+80, 8
    // [li r7,8]). Its one caller, sub_82433B28 (a virtual of the achievement manager), passes
    // count 1 (li r3,1) and the entry at its object +40: +40 the user index (lwz r11,80(r31)),
    // +44 the id from sub_8240F7B8 (the game's own key, r27, mapped through the table at
    // [0x8293526C]).
    uint32_t WriteAchievements(uint32_t buffer, uint32_t length)
    {
        if (buffer == 0 || length < 8)
        {
            LOG_KERNEL(WARN, "XUserWriteAchievements (XGI 0xB0008): buffer %08X, %u bytes; expected 8", buffer, length);
            return Xam::X_E_INVALIDARG;
        }
        const uint32_t count = GuestMemory::Read32(buffer), entries = GuestMemory::Read32(buffer + 4);
        if (count > 0 && entries == 0)
            return Xam::X_E_INVALIDARG;
        for (uint32_t i = 0; i < std::min(count, 64u); i++)
        {
            const uint32_t user = GuestMemory::Read32(entries + i * 8), id = GuestMemory::Read32(entries + i * 8 + 4);
            if (user != 0)
                LOG_KERNEL(WARN, "XUserWriteAchievements: user %u (only user 0 is signed in); kept for this profile", user);
            if (id > 0xFFFF)
            {
                LOG_KERNEL(WARN, "XUserWriteAchievements: achievement id %u out of range", id);
                continue;
            }
            Achievements::Unlock(uint16_t(id));
        }
        return X_STATUS_SUCCESS;
    }

    void BroadcastNotification(uint32_t id, uint32_t param); // below, with the listeners

    // XMP 0xFA, the dashboard music player, after Xenia's XmpApp (apps/xmp_app.cc): its state
    // (idle 0, playing 1, paused 2), volume, playback controller and behaviour, and title
    // playlists, whose songs are played by xmp_music.h (Xenia plays none). Every buffer is big-endian
    // dwords whose first is the XMP client (2 for the title). Pocketbike Racer polls the state
    // (0x70009), stops (0x70004) and sets the volume (0x7000C) every frame while the music
    // player is idle; with every message failing it retried thousands of times per minute.
    struct XmpState
    {
        uint32_t state = 0, playback_client = 0, playback_mode = 0, repeat_mode = 0, flags = 0;
        float volume = 1.0f;
        uint32_t next_handle = 1, active_playlist = 0;
        std::unordered_map<uint32_t, std::vector<std::string>> playlists; // handle -> song paths
        std::unordered_map<uint32_t, std::vector<uint32_t>> song_handles; // handle -> its songs' handles
    };
    std::mutex g_xmp_mutex;
    XmpState g_xmp;

    std::string ReadGuestUtf16(uint32_t addr)
    {
        std::string out;
        for (uint32_t i = 0; addr != 0 && i < 260; i++)
        {
            const uint16_t c = GuestMemory::Read16(addr + 2 * i);
            if (c == 0)
                break;
            out.push_back(c < 0x80 ? char(c) : '?');
        }
        return out;
    }

    uint32_t XmpMessage(uint32_t message, uint32_t buffer, uint32_t length, bool& handled)
    {
        (void)length; // Xenia: 0 (XMsgInProcessCall) or the struct's size
        handled = true;
        auto arg = [&](uint32_t i) { return buffer != 0 ? GuestMemory::Read32(buffer + 4 * i) : 0u; };
        auto out = [](uint32_t ptr, uint32_t value) {
            if (ptr != 0)
                GuestMemory::Write32(ptr, value);
        };
        uint32_t notify = 0, notify_param = 0;
        uint32_t result = X_STATUS_SUCCESS;
        {
            std::lock_guard lock(g_xmp_mutex);
            switch (message)
            {
            case 0x00070002: // XMPPlayTitlePlaylist(client, u32* storage -> playlist handle, song)
            {
                const uint32_t storage = arg(1), handle = storage != 0 ? GuestMemory::Read32(storage) : 0;
                auto it = g_xmp.playlists.find(handle);
                if (it == g_xmp.playlists.end())
                {
                    result = 0x80070490; // X_E_NOTFOUND
                    break;
                }
                // The song to start with: one of the playlist's song handles (0: the first).
                size_t first = 0;
                const auto& handles = g_xmp.song_handles[handle];
                if (const auto at = std::find(handles.begin(), handles.end(), arg(2)); at != handles.end())
                    first = size_t(at - handles.begin());
                LOG_KERNEL(INFO, "XMP: play title playlist %08X (%zu songs) from song %zu%s%s", handle, it->second.size(), first,
                           it->second.empty() ? "" : ", first ", it->second.empty() ? "" : it->second[0].c_str());
                Kernel::XmpMusic::Play(it->second, first);
                g_xmp.active_playlist = handle;
                g_xmp.state = 1;
                notify = 0x0A000001, notify_param = 1;
                break;
            }
            case 0x00070003: // XMPContinue
                if (g_xmp.state == 2)
                    g_xmp.state = 1, Kernel::XmpMusic::SetPaused(false);
                notify = 0x0A000001, notify_param = g_xmp.state;
                break;
            case 0x00070004: // XMPStop(client, flags)
                Kernel::XmpMusic::Stop();
                g_xmp.active_playlist = 0;
                if (g_xmp.state != 0)
                    notify = 0x0A000001, notify_param = 0;
                g_xmp.state = 0;
                break;
            case 0x00070005: // XMPPause
                if (g_xmp.state == 1)
                    g_xmp.state = 2, Kernel::XmpMusic::SetPaused(true);
                notify = 0x0A000001, notify_param = g_xmp.state;
                break;
            case 0x00070006: // XMPNext
            case 0x00070007: // XMPPrevious
                if (g_xmp.active_playlist == 0)
                    result = 0x80070490;
                else
                {
                    Kernel::XmpMusic::Skip(message == 0x00070006 ? 1 : -1);
                    g_xmp.state = 1, notify = 0x0A000001, notify_param = 1;
                }
                break;
            case 0x00070008: // XMPSetPlaybackBehavior(client, mode, repeat, flags)
                g_xmp.playback_mode = arg(1), g_xmp.repeat_mode = arg(2), g_xmp.flags = arg(3);
                LOG_KERNEL(INFO, "XMP: playback mode %u, repeat mode %u, flags %08X (the playlist plays in order and repeats)",
                           g_xmp.playback_mode, g_xmp.repeat_mode, g_xmp.flags);
                notify = 0x0A000002;
                break;
            case 0x00070009: // XMPGetStatus(client, u32* state)
                out(arg(1), g_xmp.state);
                break;
            case 0x0007000B: // XMPGetVolume(client, float* volume)
            {
                uint32_t bits;
                memcpy(&bits, &g_xmp.volume, 4);
                out(arg(1), bits);
                break;
            }
            case 0x0007000C: // XMPSetVolume(client, float volume)
            {
                const uint32_t bits = arg(1);
                memcpy(&g_xmp.volume, &bits, 4);
                Kernel::XmpMusic::SetVolume(g_xmp.volume);
                break;
            }
            case 0x0007000D: // XMPCreateTitlePlaylist(client, storage, storage size, songs, count, name, flags, u32* song handles, u32* playlist handle)
            {
                const uint32_t storage = arg(1), songs = arg(3), count = std::min(arg(4), 1024u), song_handles = arg(7);
                const uint32_t playlist_out = arg(8);
                std::vector<std::string> paths;
                std::vector<uint32_t> handles;
                for (uint32_t i = 0; songs != 0 && i < count; i++)
                {
                    paths.push_back(ReadGuestUtf16(GuestMemory::Read32(songs + 36 * i)));
                    handles.push_back(++g_xmp.next_handle);
                    if (song_handles != 0)
                        GuestMemory::Write32(song_handles + 4 * i, handles.back());
                }
                // Xenia stores the storage pointer as the playlist handle the title passes back.
                const uint32_t handle = storage != 0 ? storage : ++g_xmp.next_handle;
                LOG_KERNEL(INFO, "XMP: title playlist %08X with %u songs%s%s", handle, count, paths.empty() ? "" : ", first ",
                           paths.empty() ? "" : paths[0].c_str());
                g_xmp.playlists[handle] = std::move(paths);
                g_xmp.song_handles[handle] = std::move(handles);
                if (storage != 0)
                    GuestMemory::Write32(storage, handle);
                out(playlist_out, handle);
                notify = 0x0A000001, notify_param = g_xmp.state;
                break;
            }
            case 0x0007000E: // XMPGetInfo: no song is ever playing here
                result = X_E_FAIL;
                break;
            case 0x00070013: // XMPDeleteTitlePlaylist(client, u32* storage)
            {
                const uint32_t storage = arg(1), handle = storage != 0 ? GuestMemory::Read32(storage) : 0;
                g_xmp.song_handles.erase(handle);
                if (g_xmp.playlists.erase(handle) == 0)
                    result = 0x80070490;
                else if (g_xmp.active_playlist == handle)
                    g_xmp.active_playlist = 0, g_xmp.state = 0, Kernel::XmpMusic::Stop();
                break;
            }
            case 0x0007001A: // XMPSetPlaybackController(client, controller, playback client)
                g_xmp.playback_client = arg(2);
                notify = 0x0A000003, notify_param = g_xmp.playback_client == 0 ? 1 : 0;
                break;
            case 0x0007001B: // XMPGetPlaybackController(client, u32* controller, u32* locked)
                out(arg(1), 0);
                out(arg(2), 0);
                break;
            case 0x00070029: // XMPGetPlaybackBehavior(client, u32* mode, u32* repeat, u32* flags)
                out(arg(1), g_xmp.playback_mode);
                out(arg(2), g_xmp.repeat_mode);
                out(arg(3), g_xmp.flags);
                break;
            case 0x0007002E: // storage size for a playlist of `count` songs (client, count, u32* size)
                out(arg(2), 4 + arg(1) * 128);
                break;
            default:
                handled = false;
                return X_E_FAIL;
            }
        }
        if (notify != 0)
            BroadcastNotification(notify, notify_param);
        return result;
    }

    uint32_t HandleMessage(uint32_t app, uint32_t message, uint32_t buffer, uint32_t length, bool& handled)
    {
        handled = true;
        if (app == 0xFB)
        {
            switch (message)
            {
            case 0x000B0008:
                return WriteAchievements(buffer, length);
            case 0x000B0006: case 0x000B0007: case 0x000B0010: case 0x000B0011:
            case 0x000B0012: case 0x000B0014: case 0x000B0015: case 0x000B0071:
                return X_STATUS_SUCCESS;
            case 0x000B0041:
                if (buffer != 0 && length >= 0x14)
                    if (const uint32_t context = GuestMemory::Read32(buffer + 0x10); context != 0)
                        GuestMemory::Write32(context + 4, 0);
                return X_E_FAIL;
            }
        }
        else if (app == 0xFA)
        {
            if (const uint32_t result = XmpMessage(message, buffer, length, handled); handled)
                return result;
        }
        else if (app == 0xFC)
        {
            // XLiveBase (Xenia apps/xlivebase_app.cc). 0x58004 XLiveBaseGetLogonId and 0x58006
            // XLiveBaseGetNatType each store 1 in a 4-byte buffer (NAT type 1 = XONLINE_NAT_OPEN)
            // and succeed. Both CharacterTools send 0x58006 at start-up (lr 0x822819FC).
            switch (message)
            {
            case 0x00058004:
            case 0x00058006:
                if (buffer != 0)
                    GuestMemory::Write32(buffer, 1);
                LOG_KERNEL(INFO, "XLiveBase message %08X (%s): wrote 1", message,
                           message == 0x00058004 ? "GetLogonId" : "GetNatType, open");
                return X_STATUS_SUCCESS;
            }
        }
        handled = false;
        return IsKnownApp(app) ? X_E_FAIL : Xam::X_E_INVALIDARG; // Xenia: unknown message / app
    }

    uint32_t StartIORequest(const char* api, const PPCContext& ctx)
    {
        const uint32_t app = ctx.r3.u32, message = ctx.r4.u32, overlapped = ctx.r5.u32, buffer = ctx.r6.u32,
                       length = ctx.r7.u32;
        bool handled = false;
        const uint32_t result = HandleMessage(app, message, buffer, length, handled);
        if (!handled)
            LOG_KERNEL(WARN, "%s(app %02X, message %08X, buffer %08X, %u bytes): not handled -> %08X (lr=%08X)", api, app,
                       message, buffer, length, result, uint32_t(ctx.lr));
        if (overlapped != 0)
        {
            Xam::CompleteOverlappedImmediate(overlapped, result);
            return Xam::X_ERROR_IO_PENDING;
        }
        return result;
    }
}

// u32 XGetAVPack() -> 6, Xenia's value (it notes titles treat anything but 3/4/6/8 as PAL).
// New in Condemned 2 (one call during boot).
PPC_FUNC(__imp__XGetAVPack)
{
    (void)base;
    IMPORT_ENTER(XGetAVPack);
    ctx.r3.u64 = 6;
}

// u32 XGetGameRegion() -> 0xFFFF (all regions), Xenia's value. New in Condemned 2.
PPC_FUNC(__imp__XGetGameRegion)
{
    (void)base;
    IMPORT_ENTER(XGetGameRegion);
    ctx.r3.u64 = 0xFFFF;
}

// u32 XMsgCancelIORequest(XOVERLAPPED* overlapped, u32 wait) -> 0, as Xenia. New in
// Condemned 2 (4 calls during boot). VERIFIED_NOOP: every XMsg request here completes before
// XMsgStartIORequest returns, so there is never a pending request to cancel or wait for.
PPC_FUNC(__imp__XMsgCancelIORequest)
{
    (void)base;
    IMPORT_ENTER(XMsgCancelIORequest);
    ctx.r3.u64 = 0;
}

// u32 XGetLanguage() -> graphics.ini Language (Xenia's XLanguage: 1 English, the default, as
// Xenia for an NTSC-U title; 4 French, 5 Spanish, 6 Italian). Condemned 2's only caller,
// sub_82179010 (0x821790C4), turns values of 10 and above into 1 and uses the result as a table
// index (0x82179198 rlwinm r31,r31,2,0,29); 0 is XLanguage "invalid". The string table itself
// follows ExGetXConfigSetting USER 9 (kernel_rtl.cpp), which reports the same language.
PPC_FUNC(__imp__XGetLanguage)
{
    (void)base;
    IMPORT_ENTER(XGetLanguage);
    ctx.r3.u64 = Port::Config::Get().language;
}

// void XGetVideoMode(X_VIDEO_MODE* mode): the same structure as VdQueryVideoMode (Xenia).
// Not imported by Condemned 2 (absent from import_table.inc); kept for the shared runtime.
PPC_FUNC(__imp__XGetVideoMode)
{
    (void)base;
    IMPORT_ENTER(XGetVideoMode);
    Video::WriteVideoModeForXam(ctx.r3.u32);
}

// u32 XamGetSystemVersion() -> 0. VERIFIED_NOOP: Xenia's value; every Condemned 2 caller takes
// its older-system branch with it. sub_82864308 (0x82864314) and sub_828643E0 (0x828643EC)
// compare (v & 0x00FFFF00) with 0x0008A100 and below it ask XMP through XMsgInProcessCall
// (0xFA, 0x0007001B), whose failure their caller sub_8268BA10 ignores; sub_82651998
// (0x826519B0) compares v with 0x20096B00; sub_82686D50 (0x82686D70) and sub_82686F90
// (0x82686FB4) compare it with 0x200A3200 and skip a call below it.
PPC_FUNC(__imp__XamGetSystemVersion)
{
    (void)base;
    IMPORT_ENTER(XamGetSystemVersion);
    ctx.r3.u64 = 0;
}

// NTSTATUS XamGetExecutionId(u32* info): *info = guest pointer to the XEX execution info
// header (0x18 bytes: media id, version, base version, title id +0xC, ...), as Xenia.
// Condemned 2's caller sub_82653F60 (0x82653F88) dereferences it and compares the title id's
// high half (lhz +12) with its argument >> 16, returning 1627 on a mismatch or a failure.
PPC_FUNC(__imp__XamGetExecutionId)
{
    (void)base;
    IMPORT_ENTER(XamGetExecutionId);
    static std::once_flag once;
    static uint32_t guest_info = 0;
    std::call_once(once, [] {
        const std::vector<uint8_t>& info = GuestMemory::XexExecutionInfo();
        if (info.empty())
            return;
        guest_info = GuestMemory::Alloc(static_cast<uint32_t>(info.size()), 16);
        if (guest_info != 0)
            for (size_t i = 0; i < info.size(); i++)
                GuestMemory::Write8(guest_info + static_cast<uint32_t>(i), info[i]);
    });
    if (guest_info == 0)
    {
        LOG_KERNEL(WARN, "XamGetExecutionId: no execution info header (lr=%08X)", uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_NOT_FOUND;
        return;
    }
    GuestMemory::Write32(ctx.r3.u32, guest_info);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

namespace
{
    // XAM notification listeners, as Xenia's XNotifyListener (xnotifylistener.cc) and
    // KernelState::RegisterNotifyListener (kernel_state.cc). The listener's handle is a
    // manual-reset kernel event, set while notifications are queued, so titles can wait on it.
    // A notification id is local id (bits 0-15), version (16-24) and mask index (25-30).
    struct NotifyListener
    {
        uint64_t mask = 0;
        uint32_t max_version = 0;
        std::deque<std::pair<uint32_t, uint32_t>> queue; // id, param
    };

    std::mutex g_notify_mutex;
    std::unordered_map<uint32_t, NotifyListener> g_listeners; // handle -> listener
    bool g_notified_startup = false;

    // Caller holds g_notify_mutex.
    void EnqueueNotification(uint32_t handle, NotifyListener& l, uint32_t id, uint32_t param)
    {
        const uint32_t mask_index = (id >> 25) & 0x3F;
        const uint32_t version = (id >> 16) & 0x1FF;
        if ((l.mask & (1ULL << mask_index)) == 0 || version > l.max_version)
            return;
        l.queue.emplace_back(id, param);
        Kernel::SetEventHandle(handle);
    }

    // Every listener whose mask takes the notification (Xenia KernelState::BroadcastNotification).
    void BroadcastNotification(uint32_t id, uint32_t param)
    {
        std::lock_guard lock(g_notify_mutex);
        for (auto& [handle, l] : g_listeners)
            EnqueueNotification(handle, l, id, param);
    }
}

// u32 XamNotifyCreateListener(u64 mask, u32 max_version) -> listener handle (0 on failure),
// as Xenia: max_version is capped at 10, and the first listener whose mask has the system bit
// (1) receives Xenia's startup notifications: XN_SYS_UI 1 then 0, XN_SYS_SIGNINCHANGED 1 twice,
// XN_SYS_INPUTDEVICESCHANGED 0 twice, XN_SYS_INPUTDEVICECONFIGCHANGED 0 twice.
// Condemned 2's online service (sub_82866D78, call at 0x82866EB8, mask 5, version 3) stores the
// handle at +1312 and fails its initialisation with E_FAIL when it is 0; the caller then starts
// its "OnlineService" worker (sub_82696F58) anyway, which called through the object left null
// (sub_8269B950, 0x8269BA08). The old stub's 0 caused exactly that crash.
PPC_FUNC(__imp__XamNotifyCreateListener)
{
    (void)base;
    IMPORT_ENTER(XamNotifyCreateListener);
    const uint64_t mask = ctx.r3.u64;
    const uint32_t max_version = std::min<uint32_t>(ctx.r4.u32, 10);
    const uint32_t handle = Kernel::CreateEventHandle(true, false);
    if (handle == 0)
    {
        LOG_KERNEL(ERROR, "XamNotifyCreateListener: no guest memory for the wait event (lr=%08X)", uint32_t(ctx.lr));
        ctx.r3.u64 = 0;
        return;
    }
    std::lock_guard lock(g_notify_mutex);
    NotifyListener& l = g_listeners[handle];
    l.mask = mask;
    l.max_version = max_version;
    if (!g_notified_startup && (mask & 1) != 0)
    {
        g_notified_startup = true;
        static constexpr uint32_t kStartup[][2] = {{0x09, 1}, {0x09, 0}, {0x0A, 1}, {0x0A, 1},
                                                   {0x12, 0}, {0x12, 0}, {0x13, 0}, {0x13, 0}};
        for (const auto& n : kStartup)
            EnqueueNotification(handle, l, n[0], n[1]);
    }
    LOG_KERNEL(INFO, "XamNotifyCreateListener(mask %016llX, version %u) -> %08X, %zu queued (lr=%08X)",
               static_cast<unsigned long long>(mask), max_version, handle, l.queue.size(), uint32_t(ctx.lr));
    ctx.r3.u64 = handle;
}

// u32 XamShowSigninUI(users_needed, flags) -> X_ERROR_SUCCESS, as Xenia (xam_user.cc): no UI;
// XN_SYS_SIGNINCHANGED (0x0A) 1 and XN_SYS_UI (0x09) 0 are broadcast, since titles wait for the
// UI to close. The profile stays as it is (signed in locally, not to Xbox LIVE). Pocketbike
// Racer calls it (lr 0x820E2CB0, flags 0 from XBOX LIVE, 2 from LEADERBOARDS); with the stub's
// failure it called again every frame and the menu did not move on.
PPC_FUNC(__imp__XamShowSigninUI)
{
    (void)base;
    IMPORT_ENTER(XamShowSigninUI);
    LOG_KERNEL(INFO, "XamShowSigninUI(users %u, flags %08X): no UI; sign-in and UI-closed notifications sent (lr=%08X)",
               ctx.r3.u32, ctx.r4.u32, uint32_t(ctx.lr));
    BroadcastNotification(0x0A, 1);
    BroadcastNotification(0x09, 0);
    ctx.r3.u64 = 0;
}

// u32 XamShowAchievementsUI(user_index, title_id), as Xenia (xam_ui.cc): X_ERROR_NO_SUCH_USER
// for a user that is not signed in (only user 0 is) or a title without achievements here,
// X_ERROR_ACCESS_DENIED while a system UI is open (here: the achievement list), otherwise
// XN_SYS_UI (0x09) 1, the dialog, and X_ERROR_SUCCESS; X_ERROR_FUNCTION_FAILED with XN_SYS_UI 0
// when the dialog cannot open. Xenia's dialog is our achievement list (F4,
// runtime/kernel/achievement_list.h); when it closes, XN_SYS_UI 0 follows after Xenia's
// kUIDelayMillis (200 ms). Big Bumpin' (lr 0x8247188C) and Pocketbike Racer (lr 0x820B3F44)
// call it from their main menus' ACHIEVEMENTS rows with user 0 and title 0.
PPC_FUNC(__imp__XamShowAchievementsUI)
{
    (void)base;
    IMPORT_ENTER(XamShowAchievementsUI);
    const uint32_t user = ctx.r3.u32, title_id = ctx.r4.u32;
    if ((user != 0 && user != 0xFF) || (title_id != 0 && title_id != GuestMemory::TitleId()))
    {
        LOG_KERNEL(WARN, "XamShowAchievementsUI(user %u, title %08X): no such user / title (lr=%08X)", user, title_id,
                   uint32_t(ctx.lr));
        ctx.r3.u64 = Xam::X_ERROR_NO_SUCH_USER;
        return;
    }
    if (Port::AchievementList::IsOpen())
    {
        ctx.r3.u64 = Xam::X_ERROR_ACCESS_DENIED;
        return;
    }
    BroadcastNotification(0x09, 1);
    const bool shown = Port::AchievementList::OpenForTitle([] {
        std::thread([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            BroadcastNotification(0x09, 0);
        }).detach();
    });
    LOG_KERNEL(INFO, "XamShowAchievementsUI(user %u, title %08X): %s (lr=%08X)", user, title_id,
               shown ? "achievement list open" : "list not available (Photo Mode); failed", uint32_t(ctx.lr));
    if (!shown)
    {
        BroadcastNotification(0x09, 0);
        ctx.r3.u64 = Xam::X_ERROR_FUNCTION_FAILED;
        return;
    }
    ctx.r3.u64 = Xam::X_ERROR_SUCCESS;
}

// BOOL XNotifyGetNext(handle, match_id, u32* id, u32* param), as Xenia: *param = 0 and
// *id = 0 first (param may be null); with match_id the first queued notification with that id
// is taken, otherwise the oldest. Writes the id and param taken and returns 1, or returns 0
// when none is queued or the handle is not a listener. The wait event is reset once the queue
// is empty.
PPC_FUNC(__imp__XNotifyGetNext)
{
    (void)base;
    IMPORT_ENTER(XNotifyGetNext);
    const uint32_t handle = ctx.r3.u32, match_id = ctx.r4.u32, id_ptr = ctx.r5.u32, param_ptr = ctx.r6.u32;
    if (param_ptr != 0)
        GuestMemory::Write32(param_ptr, 0);
    ctx.r3.u64 = 0;
    if (id_ptr == 0)
        return;
    GuestMemory::Write32(id_ptr, 0);
    std::lock_guard lock(g_notify_mutex);
    auto it = g_listeners.find(handle);
    if (it == g_listeners.end())
        return;
    auto& q = it->second.queue;
    auto n = match_id != 0 ? std::find_if(q.begin(), q.end(), [&](const auto& e) { return e.first == match_id; })
                           : q.begin();
    if (n == q.end())
        return;
    const auto [id, param] = *n;
    q.erase(n);
    if (q.empty())
        Kernel::ResetEventHandle(handle);
    GuestMemory::Write32(id_ptr, id);
    if (param_ptr != 0)
        GuestMemory::Write32(param_ptr, param);
    LOG_KERNEL(TRACE, "XNotifyGetNext(%08X) -> id %08X param %u (lr=%08X)", handle, id, param, uint32_t(ctx.lr));
    ctx.r3.u64 = 1;
}

// u32 XMsgStartIORequest(app, message, XOVERLAPPED*, buffer, length) and
// XMsgStartIORequestEx(..., u32* unknown): see HandleMessage. Anything else fails the way
// Xenia's handlers do (unknown app X_E_INVALIDARG, unknown message X_E_FAIL), logged.
PPC_FUNC(__imp__XMsgStartIORequest)
{
    (void)base;
    IMPORT_ENTER(XMsgStartIORequest);
    ctx.r3.u64 = StartIORequest("XMsgStartIORequest", ctx);
}

PPC_FUNC(__imp__XMsgStartIORequestEx)
{
    (void)base;
    IMPORT_ENTER(XMsgStartIORequestEx);
    ctx.r3.u64 = StartIORequest("XMsgStartIORequestEx", ctx);
}

// u32 XMsgInProcessCall(app, message, arg1, arg2): Xenia dispatches it synchronously to the
// same app handlers with buffer = arg1, length = arg2. The title's one sender is
// sub_82864260 (`li r3,250 / lis r4,7 / ori r4,r4,27 / addi r5,r1,80 / li r6,0`): XMP
// 0x7001B, get playback controller, with its 12-byte argument block at r1+80 and length 0;
// with both outputs 0 the title keeps control of the music. Unhandled messages fail as Xenia
// (X_E_FAIL, or not found for an unknown app), logged.
PPC_FUNC(__imp__XMsgInProcessCall)
{
    (void)base;
    IMPORT_ENTER(XMsgInProcessCall);
    const uint32_t app = ctx.r3.u32, message = ctx.r4.u32;
    bool handled = false;
    uint32_t result = HandleMessage(app, message, ctx.r5.u32, ctx.r6.u32, handled);
    if (!handled)
    {
        result = IsKnownApp(app) ? X_E_FAIL : Xam::HresultFromWin32(0x490);
        LOG_KERNEL(WARN, "XMsgInProcessCall(app %02X, message %08X): not handled -> %08X (lr=%08X)", app, message,
                   result, uint32_t(ctx.lr));
    }
    ctx.r3.u64 = result;
}

// u32 XamSessionCreateHandle(u32* handle) -> 0, *handle = 0xCAFEDEAD, and
// u32 XamSessionRefObjByHandle(handle, u32* object) -> 0, *object = 0xDEADF00D: Xenia's
// placeholders. The title (sub_82CD1A98, 0x82CD1B64 / 0x82CD1B80) creates a session handle,
// takes its object and passes it to the XGI session messages above; with the old stubs it
// asked for the object of handle 0xFFFFFFFF and passed 0.
PPC_FUNC(__imp__XamSessionCreateHandle)
{
    (void)base;
    IMPORT_ENTER(XamSessionCreateHandle);
    if (ctx.r3.u32 != 0)
        GuestMemory::Write32(ctx.r3.u32, 0xCAFEDEAD);
    ctx.r3.u64 = Xam::X_ERROR_SUCCESS;
}

PPC_FUNC(__imp__XamSessionRefObjByHandle)
{
    (void)base;
    IMPORT_ENTER(XamSessionRefObjByHandle);
    const uint32_t handle = ctx.r3.u32, object = ctx.r4.u32;
    if (handle != 0xCAFEDEAD)
    {
        LOG_KERNEL(WARN, "XamSessionRefObjByHandle(%08X): not a session handle (lr=%08X)", handle, uint32_t(ctx.lr));
        ctx.r3.u64 = Xam::X_ERROR_INVALID_HANDLE;
        return;
    }
    if (object != 0)
        GuestMemory::Write32(object, 0xDEADF00D);
    ctx.r3.u64 = Xam::X_ERROR_SUCCESS;
}

// u32 XamUserCreateAchievementEnumerator(title_id, user_index, xuid, flags, offset, count,
//                                        u32* buffer_size, u32* handle)
// Xenia: X_ERROR_INVALID_PARAMETER for count 0, null outputs or user >= 4; otherwise
// *buffer_size = count * (36 + (flags & 7 ? 464 : 0)) and *handle = an enumerator over the
// title's achievements (achievements.h). Condemned 2's wrapper sub_82651AE8 passes its
// arguments through unchanged (after sub_82653F60 checks the title id, see
// XamGetExecutionId); its caller is sub_82433C70. Boot logs: 38 achievements from offset 0,
// 50 per call, detail flags -1.
//
// X_ACHIEVEMENT_DETAILS (36 bytes, big-endian, Xenia xam_user.cc): +0 id, +4 label, +8
// description, +12 unachieved description (guest pointers to UTF-16BE strings, 0 if not
// asked for), +16 image id, +20 Gamerscore, +24 unlock time (FILETIME, high word first),
// +32 flags. The items are packed at the start of the buffer and the strings follow them.
PPC_FUNC(__imp__XamUserCreateAchievementEnumerator)
{
    (void)base;
    IMPORT_ENTER(XamUserCreateAchievementEnumerator);
    const uint32_t title_id = ctx.r3.u32, user_index = ctx.r4.u32, flags = ctx.r6.u32, offset = ctx.r7.u32,
                   count = ctx.r8.u32, buffer_size = ctx.r9.u32, handle = ctx.r10.u32;
    if (count == 0 || buffer_size == 0 || handle == 0 || user_index >= 4)
    {
        ctx.r3.u64 = Xam::X_ERROR_INVALID_PARAMETER;
        return;
    }
    if (title_id != 0 && title_id != GuestMemory::TitleId())
        LOG_KERNEL(WARN, "XamUserCreateAchievementEnumerator: title %08X (not this title); listing this title's", title_id);
    constexpr uint32_t kItem = 36, kStrings = 464;
    const bool details = (flags & 7) != 0;
    GuestMemory::Write32(buffer_size, (kItem + (details ? kStrings : 0)) * count);

    std::vector<Achievements::Info> list = Achievements::List();
    list.erase(list.begin(), list.begin() + std::min<size_t>(offset, list.size()));
    const uint32_t total = uint32_t(list.size());
    auto writer = [list = std::move(list), flags](uint32_t buffer, uint32_t first, uint32_t n) {
        uint32_t strings = buffer + n * kItem;
        auto put = [&](bool wanted, const std::string& utf8) -> uint32_t {
            if (!wanted)
                return 0;
            const uint32_t at = strings;
            for (const char16_t c : Utf8ToUtf16(utf8))
                GuestMemory::Write16(strings, uint16_t(c)), strings += 2;
            GuestMemory::Write16(strings, 0), strings += 2;
            return at;
        };
        for (uint32_t i = 0; i < n; i++)
        {
            const Achievements::Info& a = list[first + i];
            const uint32_t item = buffer + i * kItem;
            const uint64_t time = Achievements::UnlockTime(a.id);
            GuestMemory::Write32(item + 0, a.id);
            GuestMemory::Write32(item + 4, put((flags & 1) != 0, a.name));
            GuestMemory::Write32(item + 8, put((flags & 2) != 0, a.unlocked_desc));
            GuestMemory::Write32(item + 12, put((flags & 4) != 0, a.locked_desc));
            GuestMemory::Write32(item + 16, a.image_id);
            GuestMemory::Write32(item + 20, a.gamerscore);
            GuestMemory::Write32(item + 24, uint32_t(time >> 32));
            GuestMemory::Write32(item + 28, uint32_t(time));
            GuestMemory::Write32(item + 32, time != 0 ? (a.flags | Achievements::kFlagEarned) : a.flags);
        }
    };
    GuestMemory::Write32(handle, Xam::CreateEnumerator(kItem, count, std::vector<uint8_t>(size_t(total) * kItem),
                                                       std::move(writer)));
    LOG_KERNEL(INFO, "XamUserCreateAchievementEnumerator: %u achievements from %u, %u per call, detail flags %X", total,
               offset, count, flags);
    ctx.r3.u64 = Xam::X_ERROR_SUCCESS;
}

// int NetDll_WSAStartup(caller, u16 version, X_WSADATA* data) -> 0. Xenia's non-Windows path:
// wVersion and wHighVersion = the requested version, empty description and status strings,
// iMaxSockets 100 (+0x186), iMaxUdpDg 1024 (+0x188). The title's network library (sub_82741098,
// called from 0x82CD1458) continues its setup on 0; no socket calls follow in play so far.
PPC_FUNC(__imp__NetDll_WSAStartup)
{
    (void)base;
    IMPORT_ENTER(NetDll_WSAStartup);
    const uint16_t version = ctx.r4.u16;
    const uint32_t data = ctx.r5.u32;
    if (data != 0)
    {
        GuestMemory::Write16(data + 0x00, version);
        GuestMemory::Write16(data + 0x02, version);
        GuestMemory::Write8(data + 0x04, 0);
        GuestMemory::Write8(data + 0x105, 0);
        GuestMemory::Write16(data + 0x186, 100);
        GuestMemory::Write16(data + 0x188, 1024);
    }
    ctx.r3.u64 = 0;
}

// ---- Not reached in play so far (stub audit, second batch) ----

// void XamShowDirtyDiscErrorUI(user): the console shows "the disc is unreadable" and the title
// cannot continue; Xenia exits as well. Reached only after a failed read (sub_82B5AC30 then
// launches the dashboard).
PPC_FUNC(__imp__XamShowDirtyDiscErrorUI)
{
    (void)base;
    IMPORT_ENTER(XamShowDirtyDiscErrorUI);
    LOG_KERNEL(ERROR, "XamShowDirtyDiscErrorUI: the title hit an unreadable file and cannot continue (lr=%08X)",
               uint32_t(ctx.lr));
    std::exit(1);
}

// Networking: XNetStartup / XNetCleanup and inet_addr here; the link, the address and the
// sockets are in kernel_net.cpp (SystemLinkOffline).
// int XNetStartup(caller, params) / XNetCleanup(caller) -> 0.
PPC_FUNC(__imp__NetDll_XNetStartup)
{
    (void)base;
    IMPORT_ENTER(NetDll_XNetStartup);
    ctx.r3.u64 = 0;
}

PPC_FUNC(__imp__NetDll_XNetCleanup)
{
    (void)base;
    IMPORT_ENTER(NetDll_XNetCleanup);
    ctx.r3.u64 = 0;
}

// u32 inet_addr(const char* text): dotted-quad parse to a network-order address (the value
// the guest stores, big-endian like the console); INADDR_NONE (0xFFFFFFFF) if malformed, 0
// for an empty string (Xenia).
PPC_FUNC(__imp__NetDll_inet_addr)
{
    IMPORT_ENTER(NetDll_inet_addr);
    const uint32_t text = ctx.r3.u32;
    if (text == 0)
    {
        ctx.r3.u64 = 0xFFFFFFFF;
        return;
    }
    const char* p = reinterpret_cast<const char*>(base + text);
    if (*p == 0)
    {
        ctx.r3.u64 = 0;
        return;
    }
    uint32_t result = 0;
    for (int part = 0; part < 4; part++)
    {
        uint32_t v = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9' && digits < 4)
            v = v * 10 + uint32_t(*p++ - '0'), digits++;
        if (digits == 0 || v > 255 || (part < 3 ? *p++ != '.' : *p != 0))
        {
            ctx.r3.u64 = 0xFFFFFFFF;
            return;
        }
        result = result << 8 | v;
    }
    ctx.r3.u64 = result;
}

// u32 XamAlloc(u32 flags, u32 size, u32* out) -> X_ERROR_SUCCESS with *out = a zeroed guest
// block, or X_ERROR_NOT_ENOUGH_MEMORY (8); void XamFree(void*) (Xenia: system heap). The
// caller sub_82CD1818 asks for 1088 bytes with flags 0, tests the result (< 0) and frees the
// block with XamFree.
PPC_FUNC(__imp__XamAlloc)
{
    (void)base;
    IMPORT_ENTER(XamAlloc);
    const uint32_t size = ctx.r4.u32, out = ctx.r5.u32;
    const uint32_t block = GuestMemory::Alloc(size == 0 ? 1 : size, 16);
    if (out != 0)
        GuestMemory::Write32(out, block);
    ctx.r3.u64 = block != 0 ? Xam::X_ERROR_SUCCESS : 8;
}

PPC_FUNC(__imp__XamFree)
{
    (void)base;
    IMPORT_ENTER(XamFree);
    if (ctx.r3.u32 != 0 && GuestMemory::Free(ctx.r3.u32) == 0)
        LOG_KERNEL(WARN, "XamFree: 0x%08X is not an XamAlloc block (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
}

// HRESULT XamVoiceCreate(u32 user, u32 flags, void** out) -> *out = 0 and E_ACCESSDENIED (no
// headset or voice chat). Xenia writes 0 and returns X_ERROR_ACCESS_DENIED (5); the HRESULT
// form 0x80070005 says the same, and is what the caller can see: sub_82869A40
// (`li r4,15 / addi r5,r31,8 / bl XamVoiceCreate / mr. r29,r3 / blt`) tests the sign and, on
// failure, closes the handle at +8 only when it is not 0.
PPC_FUNC(__imp__XamVoiceCreate)
{
    (void)base;
    IMPORT_ENTER(XamVoiceCreate);
    if (ctx.r5.u32 != 0)
        GuestMemory::Write32(ctx.r5.u32, 0);
    ctx.r3.u64 = 0x80070005;
}

// BOOL XamVoiceHeadsetPresent(voice) -> 0: no headset (Xenia). In a System Link match
// sub_82868D28 (0x82868D48) asks every frame for each player slot.
PPC_FUNC(__imp__XamVoiceHeadsetPresent)
{
    (void)base;
    IMPORT_ENTER(XamVoiceHeadsetPresent);
    ctx.r3.u64 = 0;
}

// u32 XamVoiceClose(voice) -> 0 and u32 XamVoiceSubmitPacket(voice, size, buffer) -> 0
// (Xenia's values). VERIFIED_NOOP: no voice object exists (XamVoiceCreate fails), and neither
// has outputs.
PPC_FUNC(__imp__XamVoiceClose)
{
    (void)base;
    IMPORT_ENTER(XamVoiceClose);
    ctx.r3.u64 = 0;
}

PPC_FUNC(__imp__XamVoiceSubmitPacket)
{
    (void)base;
    IMPORT_ENTER(XamVoiceSubmitPacket);
    ctx.r3.u64 = 0;
}

// HRESULT XamUserGetDeviceContext(u32 user, u32 device type, u32* context), as Xenia: the context
// is 0, with success for user 0 and "not connected" for the others. sub_83043A20 asks for the
// voice device (type 1) of each user and takes a failure as 0.
PPC_FUNC(__imp__XamUserGetDeviceContext)
{
    (void)base;
    IMPORT_ENTER(XamUserGetDeviceContext);
    if (ctx.r5.u32 != 0)
        GuestMemory::Write32(ctx.r5.u32, 0);
    const uint32_t user = ctx.r3.u32;
    ctx.r3.u64 = user == 0 || (user & 0xFF) == 0xFF ? 0 : 0x8007048F;
}

// BOOL XamVoiceIsActiveProcess() -> 0: this title does not own a voice device (Xenia); see
// XamVoiceCreate.
PPC_FUNC(__imp__XamVoiceIsActiveProcess)
{
    (void)base;
    IMPORT_ENTER(XamVoiceIsActiveProcess);
    ctx.r3.u64 = 0;
}

// VERIFIED_NOOP: XNotifyPositionUI(position) places the console's own pop-ups, which do not exist
// here. The caller (0x829E6340) does not read a result.
PPC_FUNC(__imp__XNotifyPositionUI)
{
    (void)base;
    IMPORT_ENTER(XNotifyPositionUI);
}

// u32 XGetVideoCapabilities() -> 0: no stereoscopic 3D output. sub_829CB288 tests bit 0
// (829CB36C clrlwi r7,r3,31) and bit 4 (829CB390 rlwinm r11,r3,0,27,27) for its 3D modes.
PPC_FUNC(__imp__XGetVideoCapabilities)
{
    (void)base;
    IMPORT_ENTER(XGetVideoCapabilities);
    ctx.r3.u64 = 0;
}
