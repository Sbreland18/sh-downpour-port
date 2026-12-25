// XAudio render-driver imports (xboxkrnl): the title's own audio engine mixes in guest code and
// hands the kernel one frame at a time; the kernel calls the engine back whenever the output
// can take another frame. Semantics follow Xenia (xboxkrnl_audio.cc, apu/audio_system.cc,
// apu/xaudio2/xaudio2_audio_driver.cc):
//
// XAudioRegisterRenderDriverClient(u32 callback_ptr[2], u32* driver_out) -> status.
//   callback_ptr[0] is the guest callback, callback_ptr[1] its argument (the title builds this
//   pair on the stack in sub_82C381D8 and keeps the handle at this+16). The handle written is
//   0x41550000 | client index ('AU'). The callback is called with r3 = the guest address of a
//   u32 holding the argument (Xenia's wrapped_callback_arg).
// XAudioUnregisterRenderDriverClient(handle) -> status.
// XAudioSubmitRenderDriverFrame(handle, samples) -> status. `samples` is 256 big-endian floats
//   per channel, six channel planes one after another (FL, FR, FC, LFE, BL, BR).
// XAudioGetVoiceCategoryVolumeChangeMask(handle, u32* mask): 0 (no category volume changed).
// XAudioGetVoiceCategoryVolume(category, float* volume): 1.0.
//
// Flow control: each client has one runtime thread that calls the callback whenever the sink
// has room (a few frames queued, ~5.3 ms each), so the title's audio clock (movie playback
// included) runs at the output's real rate. Without a sink the thread paces itself at the
// hardware rate (48000 / 256 callbacks a second) and the frames are dropped. While the game is
// paused (game_pause.h) the thread makes no callbacks.

#include "audio_sink.h"
#include "xmp_music.h"
#include "game_pause.h"
#include "guest_memory.h"
#include "imports.h"
#include "kernel_objects.h"
#include "log.h"
#include "process_exit.h"

#include <ppc_context.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace
{
    constexpr uint32_t STATUS_SUCCESS = 0;
    constexpr uint32_t STATUS_INVALID_PARAMETER = 0xC000000D;
    constexpr uint32_t STATUS_NO_MEMORY = 0xC0000017;
    constexpr uint32_t kHandleTag = 0x41550000; // 'AU' << 16, Xenia xboxkrnl_audio.cc
    constexpr uint32_t kMaxClients = 8;          // Xenia audio_system.h kMaximumClientCount
    // Frames kept queued at the sink: ~32 ms of latency. A host choice; Xenia lets up to 64
    // frames (341 ms) queue.
    constexpr uint32_t kQueuedFrames = 6;

    std::atomic<Kernel::AudioSink*> g_sink{nullptr};

    struct Client
    {
        std::atomic<bool> active{false};
        uint32_t callback = 0;
        uint32_t wrapped_arg = 0; // guest u32 holding the callback argument
        uint32_t thread_id = 0;
        std::atomic<uint64_t> callbacks{0}, frames{0};
        bool heard = false; // a non-silent frame was submitted (logged once)
    };
    std::array<Client, kMaxClients> g_clients;
    std::mutex g_mutex; // registration

    void DriverThread(uint32_t index, PPCContext& ctx, uint8_t* base)
    {
        Client& client = g_clients[index];
        const uint32_t stack_top = ctx.r1.u32;
        constexpr auto kFramePeriod = std::chrono::nanoseconds(1'000'000'000ull * Kernel::kAudioFrameSamples / Kernel::kAudioSampleRate);
        auto next = std::chrono::steady_clock::now();
        bool logged_no_sink = false;
        // Health of the output, logged with the callback count: how often the sink had played
        // everything queued (a gap in the sound), and the slowest callback (a frame lasts 5.3 ms).
        uint64_t drained = 0, slow = 0;
        double slowest_ms = 0;
        while (client.active.load())
        {
            if (Kernel::GamePaused())
            {
                // Paused (game_pause.h): the title's voices stop where they are.
                Kernel::WaitWhileGamePaused();
                next = std::chrono::steady_clock::now();
            }
            if (Kernel::ClocksStopped())
            {
                // Photo Mode (game_pause.h): the world is frozen, so its sound is too. No
                // callbacks: the title's voices hold where they are and the output plays
                // silence until Photo Mode closes. Only this thread waits; the game keeps drawing.
                const auto held_from = std::chrono::steady_clock::now();
                LOG_AUDIO(INFO, "Photo Mode: render-driver client %u holds at callback #%llu", index,
                          static_cast<unsigned long long>(client.callbacks.load()));
                while (client.active.load() && Kernel::ClocksStopped() && !Kernel::GamePaused())
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                next = std::chrono::steady_clock::now();
                LOG_AUDIO(INFO, "Photo Mode: render-driver client %u resumes at callback #%llu after %.1f s", index,
                          static_cast<unsigned long long>(client.callbacks.load()),
                          std::chrono::duration<double>(next - held_from).count());
                continue;
            }
            Kernel::AudioSink* sink = g_sink.load();
            if (sink != nullptr)
            {
                const uint32_t queued = sink->WaitForSpace(kQueuedFrames, 100);
                if (queued >= kQueuedFrames)
                    continue;
                if (queued == 0 && client.callbacks.load() > kQueuedFrames)
                    ++drained;
            }
            else
            {
                if (!logged_no_sink)
                {
                    LOG_AUDIO(WARN, "No audio output: render-driver client %u is paced by a timer and its frames dropped", index);
                    logged_no_sink = true;
                }
                next += kFramePeriod;
                const auto now = std::chrono::steady_clock::now();
                if (next < now - std::chrono::milliseconds(100))
                    next = now; // fell far behind (debugger, stall): do not burst
                std::this_thread::sleep_until(next);
            }
            if (!client.active.load())
                break;
            ctx.r1.u64 = stack_top;
            ctx.r3.u64 = client.wrapped_arg;
            ctx.ctr.u64 = client.callback; // as a bctrl would leave it (--trace-lr relies on ctr)
            PPCFunc* fn = PPC_LOOKUP_FUNC(base, client.callback);
            const auto called = std::chrono::steady_clock::now();
            fn(ctx, base);
            const auto took = std::chrono::steady_clock::now() - called;
            slowest_ms = std::max(slowest_ms, std::chrono::duration<double, std::milli>(took).count());
            slow += took > kFramePeriod;
            const uint64_t n = client.callbacks.fetch_add(1) + 1;
            if (n == 1 || n % 1875 == 0) // first call, then every ~10 s
            {
                LOG_AUDIO(INFO, "Render-driver client %u: callback #%llu, %llu frames submitted; since the last line: "
                          "output ran dry %llu times, %llu callbacks over 5.3 ms, slowest %.1f ms", index,
                          static_cast<unsigned long long>(n), static_cast<unsigned long long>(client.frames.load()),
                          static_cast<unsigned long long>(drained), static_cast<unsigned long long>(slow), slowest_ms);
                drained = slow = 0;
                slowest_ms = 0;
            }
        }
        LOG_AUDIO(INFO, "Render-driver client %u thread exits", index);
    }

    Client* ClientFromHandle(uint32_t handle, uint32_t* index_out)
    {
        const uint32_t index = handle & 0xFFFF;
        if ((handle & 0xFFFF0000) != kHandleTag || index >= kMaxClients || !g_clients[index].active.load())
            return nullptr;
        if (index_out != nullptr)
            *index_out = index;
        return &g_clients[index];
    }

    // Planar big-endian 6 x 256 floats -> interleaved host floats (Xenia conversion.h
    // sequential_6_BE_to_interleaved_6_LE: plane c goes to slot c).
    void Deinterleave(const uint8_t* src, float* dst)
    {
        for (uint32_t c = 0; c < Kernel::kAudioFrameChannels; ++c)
        {
            const uint8_t* plane = src + c * Kernel::kAudioFrameSamples * 4;
            for (uint32_t s = 0; s < Kernel::kAudioFrameSamples; ++s)
            {
                uint32_t bits;
                std::memcpy(&bits, plane + s * 4, 4);
                bits = (bits >> 24) | ((bits >> 8) & 0xFF00) | ((bits << 8) & 0xFF0000) | (bits << 24);
                std::memcpy(&dst[s * Kernel::kAudioFrameChannels + c], &bits, 4);
            }
        }
    }
}

namespace
{
    // --check-audio: the render-driver output over a window of process time (debug aid, and
    // the level_audio_plays test). A frame is "heard" when its peak is above -60 dBFS.
    struct AudioCheck
    {
        double start_s = 0, end_s = 0;
        std::string wav_path;
        std::ofstream wav;
        uint64_t frames = 0, heard_frames = 0, samples = 0;
        double sum_squares = 0, peak = 0;
        bool done = false;
    };
    std::mutex g_check_mutex;
    std::unique_ptr<AudioCheck> g_check;
    const auto g_process_start = std::chrono::steady_clock::now();

    constexpr double kHeardPeak = 0.001;       // -60 dBFS
    constexpr double kMinHeardFraction = 0.25; // of the window's frames
    constexpr double kMinRmsDb = -50.0;

    void WriteWavHeader(std::ofstream& f, uint64_t samples)
    {
        const uint32_t channels = Kernel::kAudioFrameChannels, rate = Kernel::kAudioSampleRate, bytes = 4;
        const uint32_t data = uint32_t(samples * channels * bytes);
        auto u32 = [&f](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
        auto u16 = [&f](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
        f.seekp(0);
        f.write("RIFF", 4), u32(36 + data), f.write("WAVEfmt ", 8), u32(16), u16(3 /* IEEE float */),
            u16(uint16_t(channels)), u32(rate), u32(rate * channels * bytes), u16(uint16_t(channels * bytes)),
            u16(uint16_t(bytes * 8)), f.write("data", 4), u32(data);
    }

    void AudioCheckFrame(const float* frame)
    {
        std::lock_guard lock(g_check_mutex);
        AudioCheck* c = g_check.get();
        if (c == nullptr || c->done)
            return;
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_process_start).count();
        if (now < c->start_s)
            return;
        if (now < c->end_s)
        {
            if (c->frames == 0)
            {
                LOG_AUDIO(INFO, "Audio check: measuring from %.1f s", now);
                if (!c->wav_path.empty())
                {
                    c->wav.open(c->wav_path, std::ios::binary);
                    if (c->wav)
                        WriteWavHeader(c->wav, 0);
                }
            }
            double frame_peak = 0;
            for (uint32_t i = 0; i < Kernel::kAudioFrameChannels * Kernel::kAudioFrameSamples; ++i)
            {
                const double v = frame[i];
                c->sum_squares += v * v;
                frame_peak = std::max(frame_peak, std::fabs(v));
            }
            c->peak = std::max(c->peak, frame_peak);
            c->frames++;
            c->heard_frames += frame_peak > kHeardPeak ? 1 : 0;
            c->samples += Kernel::kAudioFrameSamples;
            if (c->wav.is_open())
                c->wav.write(reinterpret_cast<const char*>(frame),
                             sizeof(float) * Kernel::kAudioFrameChannels * Kernel::kAudioFrameSamples);
            return;
        }
        c->done = true;
        if (c->wav.is_open())
        {
            WriteWavHeader(c->wav, c->samples);
            c->wav.close();
        }
        const double values = double(c->samples) * Kernel::kAudioFrameChannels;
        const double rms = values > 0 ? std::sqrt(c->sum_squares / values) : 0.0;
        const double rms_db = rms > 0 ? 20.0 * std::log10(rms) : -200.0;
        const double heard = c->frames > 0 ? double(c->heard_frames) / double(c->frames) : 0.0;
        const bool pass = heard >= kMinHeardFraction && rms_db >= kMinRmsDb;
        LOG_AUDIO(INFO, "Audio check: %llu frames (%.1f s), RMS %.1f dBFS (need %.0f), peak %.3f, %.1f%% of frames heard "
                  "(need %.0f%%)%s%s: %s", static_cast<unsigned long long>(c->frames),
                  double(c->samples) / Kernel::kAudioSampleRate, rms_db, kMinRmsDb, c->peak, heard * 100.0,
                  kMinHeardFraction * 100.0, c->wav_path.empty() ? "" : "; written to ", c->wav_path.c_str(),
                  pass ? "pass" : "FAIL");
        Kernel::EndProcess(pass ? 0 : 7);
    }
}

namespace Kernel
{
    bool SetAudioCheck(const char* spec)
    {
        auto check = std::make_unique<AudioCheck>();
        char* end = nullptr;
        check->start_s = strtod(spec, &end);
        if (end == spec || *end != ':')
        {
            LOG_AUDIO(ERROR, "--check-audio %s: expected START:SECONDS[:WAV]", spec);
            return false;
        }
        const char* seconds = end + 1;
        check->end_s = check->start_s + strtod(seconds, &end);
        if (end == seconds || check->end_s <= check->start_s)
        {
            LOG_AUDIO(ERROR, "--check-audio %s: expected START:SECONDS[:WAV]", spec);
            return false;
        }
        if (*end == ':')
            check->wav_path = end + 1;
        std::lock_guard lock(g_check_mutex);
        g_check = std::move(check);
        return true;
    }

    void SetAudioSink(AudioSink* sink)
    {
        g_sink.store(sink);
    }
}

PPC_FUNC(__imp__XAudioRegisterRenderDriverClient)
{
    (void)base;
    IMPORT_ENTER(XAudioRegisterRenderDriverClient);
    const uint32_t callback_ptr = ctx.r3.u32, driver_out = ctx.r4.u32;
    if (callback_ptr == 0 || driver_out == 0)
    {
        LOG_AUDIO(WARN, "XAudioRegisterRenderDriverClient(%08X, %08X): null pointer (lr=%08X)", callback_ptr, driver_out, uint32_t(ctx.lr));
        ctx.r3.u64 = STATUS_INVALID_PARAMETER;
        return;
    }
    const uint32_t callback = GuestMemory::Read32(callback_ptr);
    const uint32_t arg = GuestMemory::Read32(callback_ptr + 4);
    std::lock_guard lock(g_mutex);
    uint32_t index = 0;
    while (index < kMaxClients && g_clients[index].active.load())
        ++index;
    const uint32_t wrapped = index < kMaxClients ? GuestMemory::Alloc(4, 4) : 0;
    if (index == kMaxClients || wrapped == 0 || callback == 0)
    {
        LOG_AUDIO(ERROR, "XAudioRegisterRenderDriverClient: cannot register callback %08X (client %u, lr=%08X)", callback, index, uint32_t(ctx.lr));
        if (wrapped != 0)
            GuestMemory::Free(wrapped);
        ctx.r3.u64 = STATUS_NO_MEMORY;
        return;
    }
    GuestMemory::Write32(wrapped, arg);
    Client& client = g_clients[index];
    client.callback = callback;
    client.wrapped_arg = wrapped;
    client.callbacks = 0;
    client.frames = 0;
    client.active = true;
    GuestMemory::Write32(driver_out, kHandleTag | index);
    const std::string name = "XAudio render driver " + std::to_string(index);
    client.thread_id = Kernel::StartRuntimeThread(name.c_str(), [index](PPCContext& c, uint8_t* b) { DriverThread(index, c, b); });
    LOG_AUDIO(INFO, "XAudioRegisterRenderDriverClient: callback %08X arg %08X (wrapped at %08X) -> handle %08X (lr=%08X)",
              callback, arg, wrapped, kHandleTag | index, uint32_t(ctx.lr));
    ctx.r3.u64 = STATUS_SUCCESS;
}

PPC_FUNC(__imp__XAudioUnregisterRenderDriverClient)
{
    (void)base;
    IMPORT_ENTER(XAudioUnregisterRenderDriverClient);
    uint32_t index = 0;
    Client* client = ClientFromHandle(ctx.r3.u32, &index);
    if (client == nullptr)
    {
        LOG_AUDIO(WARN, "XAudioUnregisterRenderDriverClient(%08X): not a driver handle (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
        ctx.r3.u64 = STATUS_INVALID_PARAMETER;
        return;
    }
    // The client's thread sees `active` clear and exits after its current callback; the
    // wrapped argument is left allocated (4 bytes) since that callback may still read it.
    client->active = false;
    LOG_AUDIO(INFO, "XAudioUnregisterRenderDriverClient: client %u after %llu frames (lr=%08X)", index,
              static_cast<unsigned long long>(client->frames.load()), uint32_t(ctx.lr));
    ctx.r3.u64 = STATUS_SUCCESS;
}

PPC_FUNC(__imp__XAudioSubmitRenderDriverFrame)
{
    IMPORT_ENTER(XAudioSubmitRenderDriverFrame);
    Client* client = ClientFromHandle(ctx.r3.u32, nullptr);
    const uint32_t samples = ctx.r4.u32;
    if (client == nullptr || samples == 0)
    {
        LOG_AUDIO(WARN, "XAudioSubmitRenderDriverFrame(%08X, %08X): bad handle or samples (lr=%08X)", ctx.r3.u32, samples, uint32_t(ctx.lr));
        ctx.r3.u64 = STATUS_INVALID_PARAMETER;
        return;
    }
    const uint64_t frame_number = client->frames.fetch_add(1) + 1;
    if (!client->heard)
    {
        for (uint32_t i = 0; i < Kernel::kAudioFrameChannels * Kernel::kAudioFrameSamples && !client->heard; ++i)
            client->heard = GuestMemory::Read32(samples + i * 4) != 0;
        if (client->heard)
            LOG_AUDIO(INFO, "Render-driver frame #%llu is the first that is not silent", static_cast<unsigned long long>(frame_number));
    }
    Kernel::AudioSink* sink = g_sink.load();
    if (sink != nullptr || g_check)
    {
        std::array<float, Kernel::kAudioFrameChannels * Kernel::kAudioFrameSamples> frame;
        Deinterleave(base + samples, frame.data());
        Kernel::XmpMusic::MixInto(frame.data()); // the dashboard music player, over the title's audio
        if (g_check)
            AudioCheckFrame(frame.data());
        if (sink != nullptr)
            sink->Submit(frame.data());
    }
    ctx.r3.u64 = STATUS_SUCCESS;
}

PPC_FUNC(__imp__XAudioGetVoiceCategoryVolumeChangeMask)
{
    (void)base;
    IMPORT_ENTER(XAudioGetVoiceCategoryVolumeChangeMask);
    // As Xenia: no category volume ever changes (the system volume settings are not modelled).
    if (ctx.r4.u32 != 0)
        GuestMemory::Write32(ctx.r4.u32, 0);
    ctx.r3.u64 = STATUS_SUCCESS;
}

PPC_FUNC(__imp__XAudioGetVoiceCategoryVolume)
{
    (void)base;
    IMPORT_ENTER(XAudioGetVoiceCategoryVolume);
    // As Xenia: every voice category plays at full volume (1.0f).
    if (ctx.r4.u32 != 0)
        GuestMemory::Write32(ctx.r4.u32, std::bit_cast<uint32_t>(1.0f));
    ctx.r3.u64 = STATUS_SUCCESS;
}

// NTSTATUS XAudioGetSpeakerConfig(u32* config) -> 0x00010001, as Xenia (5.1). sub_82D742C0 tests
// only bit 31 of it (82D7430C rlwinm r11,r11,0,0,0) to pick the driver's channel format.
PPC_FUNC(__imp__XAudioGetSpeakerConfig)
{
    (void)base;
    IMPORT_ENTER(XAudioGetSpeakerConfig);
    if (ctx.r3.u32 != 0)
        GuestMemory::Write32(ctx.r3.u32, 0x00010001);
    ctx.r3.u64 = STATUS_SUCCESS;
}

// VERIFIED_NOOP: XAudioEnableDucker(enable) lowers the game's sound under voice chat, which the
// port does not have. The caller (0x83046274) does not read a result.
PPC_FUNC(__imp__XAudioEnableDucker)
{
    (void)base;
    IMPORT_ENTER(XAudioEnableDucker);
    ctx.r3.u64 = STATUS_SUCCESS;
}
