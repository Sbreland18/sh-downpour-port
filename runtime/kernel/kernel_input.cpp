// xam controller input. Pads, keystrokes and vibration come from the installed input provider
// (input_provider.h; the windowed runner's SDL3 input, runtime/input); without one (headless
// runner) every pad reads as connected and idle. The debug input script is added to user 0, or
// to the player a press names (below).
//
// Argument handling as Xenia's xam_input.cc: a flags low byte without XINPUT_FLAG_GAMEPAD (1)
// asks for another device type (not connected); user 0xFF or flag 1 << 30 means any user,
// taken as user 0. XINPUT_CAPABILITIES (20 bytes): +0 type (u8), +1 sub type (u8), +2 flags
// (u16), +4 XINPUT_GAMEPAD (12 bytes), +16 XINPUT_VIBRATION (two u16 motor speeds).
//
// Debug input script (--press, runner.cpp): timed button presses on user 0, so a debug run
// can get past the front end before real input exists, stick pushes (LSLEFT, RSRIGHT, ...:
// the stick held fully that way), so a test can move or turn the camera, and trigger pulls
// (LT, RT: held fully, 255). Scripted mouse motion (--mouse DX,DY@s[:over_s], in mouse counts)
// joins the direct-aim look delta (TakeLookDelta) as a mouse at sensitivity 1 would: 0.066
// degrees a count, spread evenly over `over_s` seconds (all at once without it), so a test can
// check the camera turns by a known angle. A press may name a player ("2:START@30": player 2,
// user 1; default player 1). Players 2-4 get a scripted pad of their own, connected for the
// whole run only while no real device is on that user: a real pad there is never changed and
// the presses for it are dropped (logged). That is how a test starts split-screen without a
// second controller.
//
// Input recording (--record-input FILE): a text file, one line per change of user 0's pad as the
// title reads it (the provider's pad plus the script), and one per direct-aim look turn:
//     P <seconds> <buttons hex> <left trigger> <right trigger> <LX> <LY> <RX> <RY>
//     M <seconds> <yaw degrees> <pitch degrees>
// Seconds count from process start; lines starting with # are comments. Flushed every line, so a
// recording survives the game being closed. Replay (--replay-input FILE) reads the same format:
// from each P line's time user 0's pad is that state (replacing the provider's and the script's;
// before the first line they apply as usual), and each M line's turn joins the look delta at its
// time. It is a debugging aid
// only: it is off unless given on the command line, and every scripted press is logged.
//
// XamInputGetState(user_index, flags, XINPUT_STATE* state) -> Win32 error code. XINPUT_STATE
// (big-endian, 16 bytes, Xenia xam_input.cc / the XInput SDK): +0 packet number (u32),
// +4 buttons (u16), +6 left trigger (u8), +7 right trigger (u8), +8 thumb LX, LY, RX, RY
// (s16 each). The title polls users 0-3 with consecutive 16-byte states (boot log:
// r5 = 4016D6C8, 4016D6D8, ...).
//
// XamInputGetKeystrokeEx(u32* user_index, flags, XINPUT_KEYSTROKE* keystroke) -> Win32 error
// (Xenia xam_input.cc). *user_index is in/out (0xFF = any user). XINPUT_KEYSTROKE
// (big-endian, 8 bytes): +0 virtual key (u16, VK_PAD_*), +2 unicode (u16), +4 flags (u16:
// 1 key down, 2 key up, 4 repeat), +6 user index (u8), +7 HID code (u8). With nothing queued
// it returns ERROR_EMPTY.

#include "guest_memory.h"
#include "imports.h"
#include "input_provider.h"
#include "kernel_objects.h"
#include "log.h"

#include <ppc_context.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <mutex>
#include <string>
#include <vector>

namespace
{
    constexpr uint32_t ERROR_SUCCESS = 0;
    constexpr uint32_t ERROR_BAD_ARGUMENTS = 0xA0;
    constexpr uint32_t ERROR_EMPTY = 0x10D2;
    constexpr uint32_t ERROR_DEVICE_NOT_CONNECTED = 0x48F;
    constexpr uint32_t XINPUT_FLAG_GAMEPAD = 1, XINPUT_FLAG_ANY_USER = 1u << 30;

    std::atomic<Kernel::InputProvider*> g_provider{nullptr};

    bool OtherDeviceType(uint32_t flags)
    {
        return (flags & 0xFF) != 0 && (flags & XINPUT_FLAG_GAMEPAD) == 0;
    }

    uint32_t PinUser(uint32_t user, uint32_t flags)
    {
        return (user & 0xFF) == 0xFF || (flags & XINPUT_FLAG_ANY_USER) != 0 ? 0 : user;
    }

    // XInput button bits (XINPUT_GAMEPAD_*).
    struct ButtonName
    {
        const char* name;
        uint16_t bit;
        uint16_t virtual_key; // VK_PAD_* (XInput.h)
    };
    constexpr ButtonName kButtons[] = {
        {"UP", 0x0001, 0x5810},   {"DOWN", 0x0002, 0x5811}, {"LEFT", 0x0004, 0x5812}, {"RIGHT", 0x0008, 0x5813},
        {"START", 0x0010, 0x5814}, {"BACK", 0x0020, 0x5815}, {"LS", 0x0040, 0x5816},   {"RS", 0x0080, 0x5817},
        {"LB", 0x0100, 0x5805},   {"RB", 0x0200, 0x5804},   {"A", 0x1000, 0x5800},    {"B", 0x2000, 0x5801},
        {"X", 0x4000, 0x5802},    {"Y", 0x8000, 0x5803},
    };

    // Stick pushes: a stick (axis 0 LX, 1 LY, 2 RX, 3 RY, as XINPUT_GAMEPAD's thumbs) held fully one way.
    struct StickName
    {
        const char* name;
        int axis;
        int16_t value;
    };
    constexpr StickName kSticks[] = {
        {"LSLEFT", 0, -32767}, {"LSRIGHT", 0, 32767}, {"LSDOWN", 1, -32767}, {"LSUP", 1, 32767},
        {"RSLEFT", 2, -32767}, {"RSRIGHT", 2, 32767}, {"RSDOWN", 3, -32767}, {"RSUP", 3, 32767},
    };

    // Trigger pulls: XINPUT_GAMEPAD's bLeftTrigger / bRightTrigger held fully.
    struct TriggerName
    {
        const char* name;
        int trigger; // 0 left, 1 right
    };
    constexpr TriggerName kTriggers[] = {{"LT", 0}, {"RT", 1}};

    struct Press
    {
        std::string spec;
        uint32_t user = 0; // 0-3 (player 1-4)
        uint16_t buttons = 0;
        bool trigger_set[2] = {};
        int16_t axes[4] = {};
        bool axis_set[4] = {};
        double start_s = 0, end_s = 0;
        bool logged_down = false, logged_up = false;
        uint16_t keys_down = 0, keys_up = 0; // buttons already reported as keystrokes
    };

    // Scripted mouse motion (--mouse).
    struct MouseMove
    {
        std::string spec;
        float dx = 0, dy = 0;          // counts; dy > 0 moves the mouse down (SDL's yrel)
        double start_s = 0, end_s = 0; // end_s == start_s: all at once
        double done = 0;               // fraction already handed out
    };
    constexpr float kScriptDegreesPerCount = 0.066f; // as runtime/input's direct aim at sensitivity 1

    std::mutex g_mutex;
    std::vector<Press> g_script;
    std::vector<MouseMove> g_mouse_script;

    // Recording and replay (--record-input / --replay-input), under g_mutex.
    std::ofstream g_record;
    bool g_record_pad_valid = false;
    Kernel::PadState g_record_pad;
    struct ReplayPad
    {
        double t;
        Kernel::PadState pad;
    };
    struct ReplayTurn
    {
        double t;
        float yaw, pitch;
    };
    std::vector<ReplayPad> g_replay_pads;   // by time
    std::vector<ReplayTurn> g_replay_turns; // by time
    size_t g_replay_turn_next = 0;
    bool g_replay = false;
    const auto g_start = std::chrono::steady_clock::now();

    double Seconds()
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count();
    }

    // Buttons the script holds now on `user` (logs each press and release once), and into
    // `pad`, if given, the sticks it pushes now.
    uint16_t ScriptedButtons(uint32_t user, Kernel::PadState* pad = nullptr)
    {
        std::lock_guard lock(g_mutex);
        const double now = Seconds();
        uint16_t buttons = 0;
        for (Press& p : g_script)
        {
            if (p.user != user)
                continue;
            if (now >= p.start_s && now < p.end_s)
            {
                buttons |= p.buttons;
                if (pad != nullptr)
                {
                    int16_t* const thumbs[4] = {&pad->thumb_lx, &pad->thumb_ly, &pad->thumb_rx, &pad->thumb_ry};
                    for (int a = 0; a < 4; a++)
                        if (p.axis_set[a])
                            *thumbs[a] = p.axes[a];
                    if (p.trigger_set[0])
                        pad->left_trigger = 255;
                    if (p.trigger_set[1])
                        pad->right_trigger = 255;
                }
                if (!p.logged_down)
                {
                    LOG_KERNEL(INFO, "INPUT SCRIPT: press %s at %.2f s (user %u)", p.spec.c_str(), now, p.user);
                    p.logged_down = true;
                }
            }
            else if (now >= p.end_s && p.logged_down && !p.logged_up)
            {
                LOG_KERNEL(INFO, "INPUT SCRIPT: release %s at %.2f s", p.spec.c_str(), now);
                p.logged_up = true;
            }
        }
        return buttons;
    }

    // The script has presses for `user`.
    bool ScriptUses(uint32_t user)
    {
        std::lock_guard lock(g_mutex);
        for (const Press& p : g_script)
            if (p.user == user)
                return true;
        return false;
    }
}

namespace Kernel
{
    // "BUTTON[+BUTTON...]@seconds[:hold_seconds]", e.g. START@12, A@15.5:0.3, DOWN+A@20.
    // Seconds count from process start. Returns false (logged) for a malformed spec.
    bool SetInputRecording(const char* path)
    {
        std::lock_guard lock(g_mutex);
        g_record.open(path, std::ios::out | std::ios::trunc);
        if (!g_record)
        {
            LOG_KERNEL(ERROR, "--record-input %s: cannot write the file", path);
            return false;
        }
        g_record << "# " DOWNPOUR_GAME_TITLE " input recording: user 0's pad (P) and direct-aim look turns (M)\n"
                    "# P seconds buttons_hex left_trigger right_trigger LX LY RX RY\n"
                    "# M seconds yaw_degrees pitch_degrees\n";
        g_record.flush();
        LOG_KERNEL(INFO, "Input recording to %s", path);
        return true;
    }

    bool SetInputReplay(const char* path)
    {
        std::ifstream in(path);
        if (!in)
        {
            LOG_KERNEL(ERROR, "--replay-input %s: cannot read the file", path);
            return false;
        }
        std::vector<ReplayPad> pads;
        std::vector<ReplayTurn> turns;
        std::string line;
        for (int number = 1; std::getline(in, line); number++)
        {
            if (line.empty() || line[0] == '#')
                continue;
            std::istringstream ls(line);
            char kind = 0;
            double t = 0;
            ls >> kind >> t;
            if (kind == 'P')
            {
                ReplayPad r{t, {}};
                unsigned buttons = 0, lt = 0, rt = 0;
                int lx = 0, ly = 0, rx = 0, ry = 0;
                ls >> std::hex >> buttons >> std::dec >> lt >> rt >> lx >> ly >> rx >> ry;
                if (!ls)
                {
                    LOG_KERNEL(ERROR, "--replay-input %s:%d: malformed P line", path, number);
                    return false;
                }
                r.pad.buttons = uint16_t(buttons);
                r.pad.left_trigger = uint8_t(lt), r.pad.right_trigger = uint8_t(rt);
                r.pad.thumb_lx = int16_t(lx), r.pad.thumb_ly = int16_t(ly), r.pad.thumb_rx = int16_t(rx), r.pad.thumb_ry = int16_t(ry);
                pads.push_back(r);
            }
            else if (kind == 'M')
            {
                ReplayTurn r{t, 0, 0};
                ls >> r.yaw >> r.pitch;
                if (!ls)
                {
                    LOG_KERNEL(ERROR, "--replay-input %s:%d: malformed M line", path, number);
                    return false;
                }
                turns.push_back(r);
            }
            else
            {
                LOG_KERNEL(ERROR, "--replay-input %s:%d: expected a P or M line", path, number);
                return false;
            }
        }
        std::stable_sort(pads.begin(), pads.end(), [](const ReplayPad& a, const ReplayPad& b) { return a.t < b.t; });
        std::stable_sort(turns.begin(), turns.end(), [](const ReplayTurn& a, const ReplayTurn& b) { return a.t < b.t; });
        LOG_KERNEL(INFO, "Input replay from %s: %zu pad states, %zu look turns (debug aid, user 0)", path, pads.size(), turns.size());
        std::lock_guard lock(g_mutex);
        g_replay_pads = std::move(pads);
        g_replay_turns = std::move(turns);
        g_replay_turn_next = 0;
        g_replay = true;
        return true;
    }

    bool AddInputScriptMouse(const char* spec)
    {
        MouseMove m;
        m.spec = spec;
        char* end = nullptr;
        m.dx = strtof(spec, &end);
        if (end == spec || *end != ',')
        {
            LOG_KERNEL(ERROR, "--mouse %s: expected DX,DY@seconds[:over]", spec);
            return false;
        }
        const char* p = end + 1;
        m.dy = strtof(p, &end);
        if (end == p || *end != '@')
        {
            LOG_KERNEL(ERROR, "--mouse %s: expected DX,DY@seconds[:over]", spec);
            return false;
        }
        p = end + 1;
        m.start_s = strtod(p, &end);
        const double over = *end == ':' ? strtod(end + 1, nullptr) : 0;
        m.end_s = m.start_s + (over > 0 ? over : 0);
        LOG_KERNEL(INFO, "INPUT SCRIPT: mouse %+.0f,%+.0f counts from %.2f s to %.2f s (debug aid)", m.dx, m.dy, m.start_s, m.end_s);
        std::lock_guard lock(g_mutex);
        g_mouse_script.push_back(m);
        return true;
    }

    bool AddInputScriptPress(const char* spec)
    {
        Press p;
        p.spec = spec;
        if (spec[0] >= '1' && spec[0] <= '4' && spec[1] == ':') // a player number
        {
            p.user = uint32_t(spec[0] - '1');
            spec += 2;
        }
        const char* at = strchr(spec, '@');
        if (at == nullptr)
        {
            LOG_KERNEL(ERROR, "--press %s: expected BUTTON@seconds", spec);
            return false;
        }
        std::string names(spec, at);
        size_t pos = 0;
        while (pos <= names.size())
        {
            const size_t plus = names.find('+', pos);
            const std::string name = names.substr(pos, plus == std::string::npos ? std::string::npos : plus - pos);
            bool found = false;
            for (const auto& b : kButtons)
                if (_stricmp(name.c_str(), b.name) == 0)
                    p.buttons |= b.bit, found = true;
            for (const auto& s : kSticks)
                if (_stricmp(name.c_str(), s.name) == 0)
                    p.axes[s.axis] = s.value, p.axis_set[s.axis] = true, found = true;
            for (const auto& t : kTriggers)
                if (_stricmp(name.c_str(), t.name) == 0)
                    p.trigger_set[t.trigger] = true, found = true;
            if (!found)
            {
                LOG_KERNEL(ERROR, "--press %s: unknown button \"%s\"", spec, name.c_str());
                return false;
            }
            if (plus == std::string::npos)
                break;
            pos = plus + 1;
        }
        char* end = nullptr;
        p.start_s = strtod(at + 1, &end);
        const double hold = *end == ':' ? strtod(end + 1, nullptr) : 0.2;
        p.end_s = p.start_s + (hold > 0 ? hold : 0.2);
        LOG_KERNEL(INFO, "INPUT SCRIPT: %s -> buttons %04X from %.2f s to %.2f s (debug aid, user %u)", p.spec.c_str(), p.buttons,
                   p.start_s, p.end_s, p.user);
        std::lock_guard lock(g_mutex);
        g_script.push_back(p);
        return true;
    }
}

void Kernel::SetInputProvider(InputProvider* provider)
{
    g_provider = provider;
}

bool Kernel::TakeLookDelta(float& yaw_degrees, float& pitch_degrees)
{
    InputProvider* provider = g_provider.load();
    bool direct = provider != nullptr && provider->TakeLookDelta(yaw_degrees, pitch_degrees);
    if (!direct)
        yaw_degrees = pitch_degrees = 0;
    std::lock_guard lock(g_mutex);
    const double now = Seconds();
    for (MouseMove& m : g_mouse_script)
    {
        if (now < m.start_s || m.done >= 1)
            continue;
        const double reached = m.end_s > m.start_s ? std::min(1.0, (now - m.start_s) / (m.end_s - m.start_s)) : 1.0;
        const double part = reached - m.done;
        if (m.done == 0)
            LOG_KERNEL(INFO, "INPUT SCRIPT: mouse %s starts at %.2f s", m.spec.c_str(), now);
        m.done = reached;
        yaw_degrees += float(m.dx * part) * kScriptDegreesPerCount;
        pitch_degrees -= float(m.dy * part) * kScriptDegreesPerCount; // mouse up (dy < 0) looks up
        direct = true;
    }
    while (g_replay_turn_next < g_replay_turns.size() && g_replay_turns[g_replay_turn_next].t <= now)
    {
        yaw_degrees += g_replay_turns[g_replay_turn_next].yaw;
        pitch_degrees += g_replay_turns[g_replay_turn_next].pitch;
        g_replay_turn_next++;
        direct = true;
    }
    if (g_record.is_open() && (yaw_degrees != 0 || pitch_degrees != 0))
    {
        char text[96];
        snprintf(text, sizeof(text), "M %.4f %.4f %.4f\n", now, yaw_degrees, pitch_degrees);
        g_record << text;
        g_record.flush();
    }
    return direct;
}

namespace
{
    std::atomic<int64_t> g_direct_look_ns{0}; // steady_clock time of the last free-camera look update
}

void Kernel::NoteDirectLook(bool camera_free)
{
    g_direct_look_ns = camera_free ? std::chrono::steady_clock::now().time_since_epoch().count() : 0;
}

bool Kernel::DirectLookLive()
{
    const int64_t t = g_direct_look_ns.load();
    return t != 0 && std::chrono::steady_clock::now().time_since_epoch().count() - t <
                         std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::milliseconds(250)).count();
}

namespace
{

    // The pad of `user` (0-3) as the title sees it: the provider's, plus the script on user 0;
    // on users 1-3 the script's own pad where no real device is (the top of the file).
    // False if no device is connected for the user.
    bool ReadPadAsPressed(uint32_t user, Kernel::PadState& pad)
    {
        pad = {};
        Kernel::InputProvider* provider = g_provider.load();
        if (user != 0)
        {
            if (provider == nullptr || provider->GetPad(user, pad))
            {
                static std::atomic<bool> warned[4] = {};
                if (ScriptUses(user) && !warned[user].exchange(true))
                    LOG_KERNEL(WARN, "INPUT SCRIPT: user %u has a device; its scripted presses are dropped", user);
                return true;
            }
            if (!ScriptUses(user))
                return false;
            pad = {};
            pad.buttons = ScriptedButtons(user, &pad);
            return true;
        }
        if (provider != nullptr && !provider->GetPad(user, pad))
            return false;
        pad.buttons |= ScriptedButtons(0, &pad);
        std::lock_guard lock(g_mutex);
        const double now = Seconds();
        if (g_replay)
        {
            // The last recorded state at or before now; before the first, the pad as it is (the
            // provider and --press), so a recording can start part-way through a run.
            // One second after its last state the script is over and user 0 is the player's
            // again (keyboard, mouse and gamepads), so a scripted run can be taken over.
            auto it = std::upper_bound(g_replay_pads.begin(), g_replay_pads.end(), now,
                                       [](double t, const ReplayPad& r) { return t < r.t; });
            if (!g_replay_pads.empty() && now > g_replay_pads.back().t + 1.0)
            {
                g_replay = false;
                LOG_KERNEL(INFO, "Input replay finished at %.1f s: user 0 is the keyboard, mouse and gamepads again", now);
            }
            else if (it != g_replay_pads.begin())
                pad = std::prev(it)->pad;
        }
        if (g_record.is_open() && (!g_record_pad_valid || !(pad == g_record_pad)))
        {
            g_record_pad_valid = true;
            g_record_pad = pad;
            char text[128];
            snprintf(text, sizeof(text), "P %.4f %04X %u %u %d %d %d %d\n", now, pad.buttons, pad.left_trigger, pad.right_trigger,
                     pad.thumb_lx, pad.thumb_ly, pad.thumb_rx, pad.thumb_ry);
            g_record << text;
            g_record.flush();
        }
        return true;
    }

    // Kernel::TakeNextAccept.
    std::atomic<void (*)()> g_accepted{nullptr};
    std::atomic<double> g_accept_until{0};
    std::atomic<bool> g_a_down[4], g_a_withheld[4];

    bool ReadPad(uint32_t user, Kernel::PadState& pad)
    {
        if (!ReadPadAsPressed(user, pad))
            return false;
        constexpr uint16_t kA = 0x1000;
        const bool down = (pad.buttons & kA) != 0, pressed = down && !g_a_down[user].exchange(down);
        if (!down)
            g_a_down[user] = g_a_withheld[user] = false;
        else if (pressed && Seconds() < g_accept_until)
        {
            g_a_withheld[user] = true;
            g_accepted.load()();
        }
        if (g_a_withheld[user]) // until it is let go
            pad.buttons &= uint16_t(~kA);
        return true;
    }

    // Packet numbers per user: incremented when the state changes (Xenia sdl_input_driver).
    std::mutex g_packet_mutex;
    Kernel::PadState g_last_pad[4];
    uint32_t g_packet_number[4] = {};
}

void Kernel::TakeNextAccept(void (*accepted)())
{
    g_accepted = accepted;
    g_accept_until = Seconds() + 0.25;
}

PPC_FUNC(__imp__XamInputGetState)
{
    (void)base;
    IMPORT_ENTER(XamInputGetState);
    const uint32_t flags = ctx.r4.u32, state = ctx.r5.u32;
    const uint32_t user = PinUser(ctx.r3.u32, flags);
    if (OtherDeviceType(flags))
    {
        ctx.r3.u64 = ERROR_DEVICE_NOT_CONNECTED;
        return;
    }
    if (user > 3)
    {
        ctx.r3.u64 = ERROR_BAD_ARGUMENTS;
        return;
    }
    Kernel::PadState pad;
    if (!ReadPad(user, pad))
    {
        ctx.r3.u64 = ERROR_DEVICE_NOT_CONNECTED;
        return;
    }
    uint32_t packet;
    {
        std::lock_guard lock(g_packet_mutex);
        if (!(pad == g_last_pad[user]))
            g_packet_number[user]++, g_last_pad[user] = pad;
        packet = g_packet_number[user];
    }
    if (state != 0) // a null state is a connection query
    {
        GuestMemory::Write32(state + 0, packet);
        GuestMemory::Write16(state + 4, pad.buttons);
        GuestMemory::Write8(state + 6, pad.left_trigger);
        GuestMemory::Write8(state + 7, pad.right_trigger);
        GuestMemory::Write16(state + 8, uint16_t(pad.thumb_lx));
        GuestMemory::Write16(state + 10, uint16_t(pad.thumb_ly));
        GuestMemory::Write16(state + 12, uint16_t(pad.thumb_rx));
        GuestMemory::Write16(state + 14, uint16_t(pad.thumb_ry));
    }
    ctx.r3.u64 = ERROR_SUCCESS;
}

PPC_FUNC(__imp__XamInputGetCapabilities)
{
    (void)base;
    IMPORT_ENTER(XamInputGetCapabilities);
    const uint32_t flags = ctx.r4.u32, caps = ctx.r5.u32;
    const uint32_t user = PinUser(ctx.r3.u32, flags);
    if (caps == 0 || user > 3)
    {
        ctx.r3.u64 = ERROR_BAD_ARGUMENTS;
        return;
    }
    Kernel::PadState pad;
    if (OtherDeviceType(flags) || !ReadPad(user, pad))
    {
        ctx.r3.u64 = ERROR_DEVICE_NOT_CONNECTED;
        return;
    }
    // A standard wired gamepad with every control (Xenia sdl_input_driver UpdateXCapabilities).
    GuestMemory::Write8(caps + 0, 1);  // XINPUT_DEVTYPE_GAMEPAD
    GuestMemory::Write8(caps + 1, 1);  // XINPUT_DEVSUBTYPE_GAMEPAD
    GuestMemory::Write16(caps + 2, 0); // flags
    GuestMemory::Write16(caps + 4, 0xF3FF);
    GuestMemory::Write8(caps + 6, 0xFF);
    GuestMemory::Write8(caps + 7, 0xFF);
    for (uint32_t i = 0; i < 4; i++)
        GuestMemory::Write16(caps + 8 + 2 * i, 0xFFFF);
    GuestMemory::Write16(caps + 16, 0xFFFF);
    GuestMemory::Write16(caps + 18, 0xFFFF);
    ctx.r3.u64 = ERROR_SUCCESS;
}

// XamInputSetState(user_index, unknown, XINPUT_VIBRATION* vibration).
PPC_FUNC(__imp__XamInputSetState)
{
    (void)base;
    IMPORT_ENTER(XamInputSetState);
    const uint32_t vibration = ctx.r5.u32;
    const uint32_t user = PinUser(ctx.r3.u32, 0);
    if (vibration == 0 || user > 3)
    {
        ctx.r3.u64 = ERROR_BAD_ARGUMENTS;
        return;
    }
    Kernel::InputProvider* provider = g_provider.load();
    if (provider != nullptr &&
        !provider->SetVibration(user, GuestMemory::Read16(vibration + 0), GuestMemory::Read16(vibration + 2)))
    {
        ctx.r3.u64 = ERROR_DEVICE_NOT_CONNECTED;
        return;
    }
    ctx.r3.u64 = ERROR_SUCCESS; // VERIFIED_NOOP without a provider: headless, nothing to vibrate.
}

PPC_FUNC(__imp__XamInputGetKeystrokeEx)
{
    (void)base;
    IMPORT_ENTER(XamInputGetKeystrokeEx);
    const uint32_t user_ptr = ctx.r3.u32, flags = ctx.r4.u32, keystroke = ctx.r5.u32;
    if (user_ptr == 0 || keystroke == 0)
    {
        ctx.r3.u64 = ERROR_BAD_ARGUMENTS;
        return;
    }
    if (OtherDeviceType(flags))
    {
        ctx.r3.u64 = ERROR_DEVICE_NOT_CONNECTED;
        return;
    }
    const uint32_t requested = GuestMemory::Read32(user_ptr);
    const bool any = (requested & 0xFF) == 0xFF || (flags & XINPUT_FLAG_ANY_USER) != 0;
    auto write = [&](uint16_t virtual_key, uint16_t key_flags, uint8_t user) {
        GuestMemory::Write16(keystroke + 0, virtual_key);
        GuestMemory::Write16(keystroke + 2, 0);
        GuestMemory::Write16(keystroke + 4, key_flags);
        GuestMemory::Write8(keystroke + 6, user);
        GuestMemory::Write8(keystroke + 7, 0); // HID code
        GuestMemory::Write32(user_ptr, user);
        ctx.r3.u64 = ERROR_SUCCESS;
    };
    // Scripted presses first: user 0's, and those of a player whose scripted pad is in use
    // (no real device on that user; ReadPad).
    {
        bool scripted[4] = {true, false, false, false};
        Kernel::InputProvider* provider = g_provider.load();
        for (uint32_t u = 1; u < 4; u++)
        {
            Kernel::PadState unused;
            scripted[u] = ScriptUses(u) && provider != nullptr && !provider->GetPad(u, unused);
        }
        for (uint32_t u = 0; u < 4; u++)
            if (scripted[u])
                ScriptedButtons(u); // logs presses and releases
        std::lock_guard lock(g_mutex);
        const double now = Seconds();
        for (Press& p : g_script)
            for (const auto& b : kButtons)
            {
                if (!scripted[p.user] || !(any || requested == p.user) || (p.buttons & b.bit) == 0)
                    continue;
                uint16_t key_flags = 0;
                if (now >= p.start_s && (p.keys_down & b.bit) == 0)
                    key_flags = 1, p.keys_down |= b.bit;
                else if (now >= p.end_s && (p.keys_up & b.bit) == 0)
                    key_flags = 2, p.keys_up |= b.bit;
                if (key_flags == 0)
                    continue;
                LOG_KERNEL(INFO, "INPUT SCRIPT: keystroke %s %s (user %u)", b.name, key_flags == 1 ? "down" : "up", p.user);
                write(b.virtual_key, key_flags, uint8_t(p.user));
                return;
            }
    }
    Kernel::Keystroke k;
    if (Kernel::InputProvider* provider = g_provider.load();
        provider != nullptr && provider->PopKeystroke(any ? 0xFF : requested, k))
    {
        write(k.virtual_key, k.flags, k.user);
        return;
    }
    ctx.r3.u64 = ERROR_EMPTY;
}
