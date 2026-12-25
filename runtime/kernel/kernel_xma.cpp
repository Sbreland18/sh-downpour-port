// XMA decoder hardware (xboxkrnl XMA* imports). The title's audio engine drives XMA contexts
// through the kernel's XMA API: it points a context at one or two input buffers of 2 KB XMA
// packets and at an output ring of 256-byte blocks, then enables it; the hardware decodes
// frames into the ring as long as the ring has room and the input buffers are valid, and the
// title consumes the ring and moves its read offset.
//
// Semantics follow Xenia (src/xenia/apu/xma_context.h, xma_context_new.cc, xma_decoder.cc,
// kernel/xboxkrnl/xboxkrnl_audio_xma.cc):
// - XMA_CONTEXT_DATA is 64 bytes, 16 big-endian dwords (field layout at ContextData below).
//   Buffer pointers in it are physical addresses.
// - XMACreateContext(u32* context_out) -> status: one of 320 contexts in physical memory.
// - XMAInitializeContext(context, XMA_CONTEXT_INIT*) fills the context, then clears it as a
//   write of the clear register does (input/output valid flags off, read offset 32).
// - XMAEnableContext kicks the context; XMADisableContext(context, wait) stops it and waits
//   for a decode in progress (XMABlockWhileInUse waits only).
// - The other imports get or set single fields.
// - Titles built with the XAudio2-era XDK (Condemned 2) import only XMACreateContext /
//   XMAReleaseContext and drive the decoder through its registers instead (Xenia
//   xma_decoder.cc, xma_register_table.inc): word registers at 0x7FEA0000 + 4 * index, read
//   and written byte-reversed (lwbrx / stwbrx). 0x600 holds the context array's physical
//   address; 0x650-0x659 kick (enable), 0x690-0x699 lock (disable) and 0x6A0-0x6A9 clear
//   contexts, bit b of register base + n standing for context 32 * n + b. The writes reach
//   this file through DOWNPOURApuStore (patches/downpour/xma_apu.cpp says how they are caught).
// Decoding runs on one host worker thread, as in Xenia, over every enabled context.
// Frames are split out of the packets here (15-bit length, "more frames" trailing bit,
// frames and their length headers may span packets and input buffers) and decoded one at a
// time by FFmpeg (runtime/audio/xma_codec.h). One frame is 512 samples per
// channel, written as big-endian int16 (channels interleaved): 4 blocks mono, 8 stereo.

#include "guest_memory.h"
#include "imports.h"
#include "log.h"
#include "xma_apu.h"
#include "xma_codec.h"

#include <ppc_context.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>

namespace
{
    constexpr uint32_t STATUS_SUCCESS = 0;
    constexpr uint32_t STATUS_NO_MEMORY = 0xC0000017;

    constexpr uint32_t kContextCount = 320;      // Xenia xma_decoder.h kContextCount
    constexpr uint32_t kContextSize = 64;        // sizeof(XMA_CONTEXT_DATA)
    constexpr uint32_t kBytesPerPacket = 2048;
    constexpr uint32_t kBitsPerPacket = kBytesPerPacket * 8;
    constexpr uint32_t kBitsPerHeader = 32;
    constexpr uint32_t kBytesPerBlock = 256;     // output ring block
    constexpr uint32_t kSubframesPerFrame = 4;   // 128-sample subframes
    constexpr uint32_t kMaxFramesPerPass = 64;   // bound on one Work() pass
    constexpr uint32_t kSampleRates[4] = {24000, 32000, 44100, 48000};

    // XMA_CONTEXT_DATA bit fields: dword index, first bit (from the LSB), width.
    struct Field { uint32_t dword, shift, bits; };
    constexpr Field kIb0PacketCount{0, 0, 12}, kLoopCount{0, 12, 8}, kIb0Valid{0, 20, 1}, kIb1Valid{0, 21, 1},
        kOutBlockCount{0, 22, 5}, kOutWriteOffset{0, 27, 5};
    constexpr Field kIb1PacketCount{1, 0, 12}, kLoopSubframeEnd{1, 14, 3}, kLoopSubframeSkip{1, 17, 3},
        kSubframeDecodeCount{1, 20, 4}, kOutPadding{1, 24, 3}, kSampleRate{1, 27, 2}, kIsStereo{1, 29, 1},
        kOutValid{1, 31, 1};
    constexpr Field kReadOffset{2, 0, 26}, kErrorStatus{2, 26, 5};
    constexpr Field kLoopStart{3, 0, 26};
    constexpr Field kLoopEnd{4, 0, 26}, kCurrentBuffer{4, 31, 1};
    constexpr uint32_t kIb0Ptr = 5, kIb1Ptr = 6, kOutPtr = 7, kWorkPtr = 8;
    constexpr Field kOutReadOffset{9, 0, 5};

    struct ContextData
    {
        uint32_t d[16]; // XMA_CONTEXT_DATA's 16 dwords, host order (guest memory is big-endian)
        uint32_t Get(Field f) const { return (d[f.dword] >> f.shift) & ((1u << f.bits) - 1); }
        void Set(Field f, uint32_t v)
        {
            const uint32_t mask = ((1u << f.bits) - 1) << f.shift;
            d[f.dword] = (d[f.dword] & ~mask) | ((v << f.shift) & mask);
        }
    };

    struct HostContext
    {
        bool allocated = false;
        bool enabled = false;
        Audio::XmaFrameDecoder decoder;
        // Decoded blocks not yet written to the ring.
        std::array<uint8_t, Audio::kXmaSamplesPerFrame * 2 * 2> pending{};
        uint32_t pending_first = 0, pending_count = 0; // in blocks
        uint32_t last_read_offset = 0;
        uint32_t skip_subframes = 0;                   // loop_subframe_skip for the next frame
        uint64_t frames = 0;
        bool logged_oversize = false, logged_first = false, logged_error = false;
    };

    static_assert(sizeof(ContextData) == kContextSize, "XMA_CONTEXT_DATA is 64 bytes (Xenia xma_context.h)");

    std::mutex g_mutex; // all context state; held by the worker for a whole Work() pass
    std::condition_variable g_wake;
    uint32_t g_context_base = 0;
    std::array<std::unique_ptr<HostContext>, kContextCount> g_contexts;
    bool g_kicked = false;
    std::chrono::steady_clock::time_point g_kick_time{}; // first kick not yet served

    ContextData Load(uint32_t addr)
    {
        ContextData c;
        for (uint32_t i = 0; i < 16; ++i)
            c.d[i] = GuestMemory::Read32(addr + i * 4);
        return c;
    }

    void Store(uint32_t addr, const ContextData& c)
    {
        for (uint32_t i = 0; i < 16; ++i)
            GuestMemory::Write32(addr + i * 4, c.d[i]);
    }

    // Context index of a guest context address, or -1.
    int IndexOf(uint32_t addr)
    {
        if (g_context_base == 0 || addr < g_context_base || (addr - g_context_base) % kContextSize != 0)
            return -1;
        const uint32_t index = (addr - g_context_base) / kContextSize;
        return index < kContextCount && g_contexts[index] && g_contexts[index]->allocated ? int(index) : -1;
    }

    // Clear register write (Xenia XmaContext::Clear).
    void ClearContext(ContextData& c)
    {
        c.Set(kIb0Valid, 0);
        c.Set(kIb1Valid, 0);
        c.Set(kOutValid, 0);
        c.Set(kReadOffset, kBitsPerHeader);
        c.Set(kOutWriteOffset, 0);
        c.Set(kOutReadOffset, 0);
    }

    // ---- input: the packet stream of the current buffer, then the other one ----------------

    struct Input
    {
        const uint8_t* data[2] = {};
        uint32_t packets[2] = {};
        bool valid[2] = {};
    };

    Input ReadInput(const ContextData& c)
    {
        Input in;
        const uint32_t ptrs[2] = {c.d[kIb0Ptr], c.d[kIb1Ptr]};
        const uint32_t counts[2] = {c.Get(kIb0PacketCount), c.Get(kIb1PacketCount)};
        const bool valid[2] = {c.Get(kIb0Valid) != 0, c.Get(kIb1Valid) != 0};
        for (int i = 0; i < 2; ++i)
        {
            const uint32_t guest = valid[i] && counts[i] != 0 ? GuestMemory::PhysicalToGuest(ptrs[i]) : 0;
            in.data[i] = GuestMemory::GuestToHost<const uint8_t>(guest);
            in.packets[i] = counts[i];
            in.valid[i] = in.data[i] != nullptr;
        }
        return in;
    }

    // A bit position in the stream: buffer, packet, bit within the packet (32..16384).
    struct Cursor { uint32_t buffer, packet, bit; };

    uint32_t PacketSkip(const uint8_t* packet) { return packet[3]; }
    uint32_t FirstFrameOffset(const uint8_t* packet)
    {
        return ((uint32_t(packet[0] & 3) << 13) | (uint32_t(packet[1]) << 5) | (packet[2] >> 3)) + kBitsPerHeader;
    }

    // Next packet of this stream after `packet` (Xenia: packet index + skip + 1).
    uint32_t NextPacket(const Input& in, uint32_t buffer, uint32_t packet)
    {
        const uint32_t skip = PacketSkip(in.data[buffer] + packet * kBytesPerPacket);
        return packet + 1 + (skip == 0xFF ? 0 : skip);
    }

    // Moves a cursor at the end of a packet's payload to the next packet's payload start,
    // crossing into the other buffer (`current` is the context's current buffer). False if
    // the stream runs out of valid input.
    bool Advance(const Input& in, uint32_t current, Cursor& cur)
    {
        while (cur.bit >= kBitsPerPacket)
        {
            cur.packet = NextPacket(in, cur.buffer, cur.packet);
            cur.bit = kBitsPerHeader;
            if (cur.packet >= in.packets[cur.buffer])
            {
                const uint32_t other = cur.buffer ^ 1;
                if (cur.buffer != current || !in.valid[other])
                    return false;
                cur.buffer = other;
                cur.packet = 0;
            }
        }
        return true;
    }

    // Copies `count` stream bits from `cur` into dst (zeroed, MSB first), advancing cur.
    bool Gather(const Input& in, uint32_t current, Cursor& cur, uint32_t count, uint8_t* dst, uint32_t dst_bit)
    {
        while (count > 0)
        {
            if (!Advance(in, current, cur))
                return false;
            const uint8_t* packet = in.data[cur.buffer] + cur.packet * kBytesPerPacket;
            const uint32_t n = std::min(count, kBitsPerPacket - cur.bit);
            for (uint32_t i = 0; i < n; ++i)
            {
                const uint32_t s = cur.bit + i, d = dst_bit + i;
                if ((packet[s >> 3] >> (7 - (s & 7))) & 1)
                    dst[d >> 3] |= uint8_t(0x80 >> (d & 7));
            }
            cur.bit += n;
            dst_bit += n;
            count -= n;
        }
        return true;
    }

    // Input buffer done: invalidate it, continue in the other one (Xenia SwapInputBuffer).
    void SwapInputBuffer(ContextData& c)
    {
        c.Set(c.Get(kCurrentBuffer) == 0 ? kIb0Valid : kIb1Valid, 0);
        c.Set(kCurrentBuffer, c.Get(kCurrentBuffer) ^ 1);
        c.Set(kReadOffset, kBitsPerHeader);
    }

    enum class DecodeResult { Frame, Again, NoInput };

    // Decodes the frame at the read offset into h.pending.
    DecodeResult DecodeFrame(ContextData& c, HostContext& h)
    {
        Input in = ReadInput(c);
        if (!in.valid[0] && !in.valid[1])
            return DecodeResult::NoInput;
        uint32_t current = c.Get(kCurrentBuffer);
        if (!in.valid[current])
        {
            c.Set(kCurrentBuffer, current ^ 1);
            c.Set(kReadOffset, kBitsPerHeader);
            current ^= 1;
        }
        const uint32_t read_offset = c.Get(kReadOffset);
        Cursor start{current, read_offset / kBitsPerPacket, read_offset % kBitsPerPacket};
        if (start.packet >= in.packets[current])
        {
            SwapInputBuffer(c);
            return DecodeResult::Again;
        }
        if (start.bit < kBitsPerHeader)
            start.bit = FirstFrameOffset(in.data[current] + start.packet * kBytesPerPacket);

        // 15-bit frame length (the length counts every bit of the frame, itself included).
        uint8_t length_bits[2] = {};
        Cursor cur = start;
        if (!Gather(in, current, cur, 15, length_bits, 0))
        {
            if (cur.buffer == current && !in.valid[current ^ 1] && cur.packet < in.packets[current])
                return DecodeResult::NoInput; // the frame continues in a buffer not yet valid
            SwapInputBuffer(c);
            return DecodeResult::Again;
        }
        const uint32_t frame_bits = (uint32_t(length_bits[0]) << 7) | (length_bits[1] >> 1);
        const uint32_t start_offset = start.packet * kBitsPerPacket + start.bit;
        if (frame_bits == 0x7FFF || frame_bits < 16)
        {
            // Padding: no more frames in this packet.
            if (frame_bits != 0x7FFF)
                c.Set(kErrorStatus, 4);
            const uint32_t next = NextPacket(in, current, start.packet);
            if (next >= in.packets[current])
                SwapInputBuffer(c);
            else
                c.Set(kReadOffset, next * kBitsPerPacket +
                                       FirstFrameOffset(in.data[current] + next * kBytesPerPacket));
            return DecodeResult::Again;
        }

        std::array<uint8_t, kBytesPerPacket * 2> frame{};
        cur = start;
        if (frame_bits > frame.size() * 8 || !Gather(in, current, cur, frame_bits, frame.data(), 0))
        {
            if (frame_bits <= frame.size() * 8 && !in.valid[current ^ 1])
                return DecodeResult::NoInput; // wait for the next buffer
            SwapInputBuffer(c);
            return DecodeResult::Again;
        }
        const bool more_frames = (frame[(frame_bits - 1) >> 3] >> (7 - ((frame_bits - 1) & 7))) & 1;

        // Decode.
        const uint32_t stereo = c.Get(kIsStereo);
        const uint32_t channels = stereo + 1;
        const uint32_t block_count = kSubframesPerFrame << stereo;
        h.pending.fill(0);
        if (h.decoder.Prepare(kSampleRates[c.Get(kSampleRate)], channels))
        {
            if (frame_bits > kBitsPerPacket - kBitsPerHeader)
            {
                if (!h.logged_oversize)
                    LOG_AUDIO(WARN, "XMA: frame of %u bits does not fit one packet: written as silence", frame_bits);
                h.logged_oversize = true;
            }
            else if (!h.decoder.Decode(frame.data(), 0, frame_bits, h.pending.data()))
            {
                c.Set(kErrorStatus, 1);
                if (!h.logged_error)
                    LOG_AUDIO(WARN, "XMA: frame %llu (%u bits) did not decode: written as silence",
                              static_cast<unsigned long long>(h.frames), frame_bits);
                h.logged_error = true;
            }
        }
        ++h.frames;

        // Output subframes: skip after a loop jump, stop at the loop end's last subframe.
        const uint32_t blocks_per_subframe = 1u << stereo;
        uint32_t first = std::min(h.skip_subframes, kSubframesPerFrame - 1) * blocks_per_subframe;
        uint32_t end = block_count;
        h.skip_subframes = 0;

        // Next read position.
        Cursor next = cur;
        const uint32_t loop_count = c.Get(kLoopCount);
        const uint32_t loop_end = c.Get(kLoopEnd);
        const uint32_t end_offset = next.buffer == current ? next.packet * kBitsPerPacket + next.bit : 0xFFFFFFFF;
        if (loop_count > 0 && start_offset <= loop_end && loop_end < end_offset)
        {
            end = std::min(end, (c.Get(kLoopSubframeEnd) + 1) * blocks_per_subframe);
            c.Set(kReadOffset, std::max(kBitsPerHeader, c.Get(kLoopStart)));
            if (loop_count != 255)
                c.Set(kLoopCount, loop_count - 1);
            h.skip_subframes = c.Get(kLoopSubframeSkip);
        }
        else
        {
            // The next frame follows this one. A frame whose "more frames" bit is clear is the
            // last to start in its packet: the next frame starts at the first-frame offset of
            // the following packet (just past this frame's tail when the frame spanned into it).
            const bool spanned = next.buffer != start.buffer || next.packet != start.packet;
            if (!more_frames && !spanned)
                next.bit = kBitsPerPacket;
            if (!Advance(in, current, next))
                SwapInputBuffer(c); // ran off the current buffer; the other is not valid
            else
            {
                if (!more_frames)
                    next.bit = FirstFrameOffset(in.data[next.buffer] + next.packet * kBytesPerPacket);
                if (next.buffer != current)
                    SwapInputBuffer(c);
                c.Set(kReadOffset, next.packet * kBitsPerPacket + next.bit);
            }
        }
        h.pending_first = first;
        h.pending_count = end > first ? end - first : 0;
        return DecodeResult::Frame;
    }

    // One pass over a context (Xenia XmaContextNew::Work): decode while the ring has room.
    bool Work(uint32_t index)
    {
        HostContext& h = *g_contexts[index];
        if (!h.enabled)
            return false;
        const uint32_t addr = g_context_base + index * kContextSize;
        ContextData c = Load(addr);
        const ContextData before = c;
        if (!c.Get(kOutValid))
            return false;
        if (c.Get(kReadOffset) != h.last_read_offset)
            h.pending_count = 0; // the title moved the read offset

        const uint32_t ring_blocks = c.Get(kOutBlockCount);
        uint8_t* ring = GuestMemory::GuestToHost<uint8_t>(GuestMemory::PhysicalToGuest(c.d[kOutPtr]));
        if (ring_blocks == 0 || ring == nullptr)
            return false;
        uint32_t write = c.Get(kOutWriteOffset) % ring_blocks;
        const uint32_t read = c.Get(kOutReadOffset) % ring_blocks;
        uint32_t space = write == read ? ring_blocks : (read + ring_blocks - write) % ring_blocks;
        const uint32_t needed = std::max<uint32_t>(1, c.Get(kSubframeDecodeCount)) + c.Get(kOutPadding);

        bool did_work = false, no_input = false;
        for (uint32_t pass = 0; pass < kMaxFramesPerPass && space > 0; ++pass)
        {
            if (h.pending_count == 0)
            {
                if (space < needed)
                    break;
                const DecodeResult r = DecodeFrame(c, h);
                if (r == DecodeResult::NoInput)
                {
                    no_input = true;
                    break;
                }
                did_work = true;
                if (r == DecodeResult::Again)
                    continue;
                if (!h.logged_first)
                {
                    LOG_AUDIO(INFO, "XMA context %u: first frame decoded (%u Hz, %s)", index,
                              kSampleRates[c.Get(kSampleRate)], c.Get(kIsStereo) ? "stereo" : "mono");
                    h.logged_first = true;
                }
            }
            const uint32_t n = std::min(h.pending_count, space);
            for (uint32_t i = 0; i < n; ++i)
            {
                std::memcpy(ring + write * kBytesPerBlock, h.pending.data() + (h.pending_first + i) * kBytesPerBlock,
                            kBytesPerBlock);
                write = (write + 1) % ring_blocks;
            }
            h.pending_first += n;
            h.pending_count -= n;
            space -= n;
            did_work = did_work || n > 0;
        }
        c.Set(kOutWriteOffset, write);
        if (space == 0)
            c.Set(kOutValid, 0); // ring full: the title consumes it and sets it valid again
        else if (no_input && h.pending_count == 0 && write != read)
            c.Set(kOutValid, 0); // input ran dry: hand over what was decoded (Xenia)
        h.last_read_offset = c.Get(kReadOffset);

        // Merge: write back only the fields the decoder owns (the title may have changed the
        // others through the API meanwhile; they are under g_mutex, so `before` is current).
        ContextData now = Load(addr);
        for (uint32_t i = 0; i < 16; ++i)
            now.d[i] = (now.d[i] & ~(before.d[i] ^ c.d[i])) | (c.d[i] & (before.d[i] ^ c.d[i]));
        Store(addr, now);
        return did_work;
    }

    void WorkerMain()
    {
        using Clock = std::chrono::steady_clock;
        using Ms = std::chrono::duration<double, std::milli>;
        std::unique_lock lock(g_mutex);
        double longest_pass = 0, longest_wait = 0; // for the log line every 10 s
        auto logged = Clock::now();
        for (;;)
        {
            const auto pass_start = Clock::now();
            if (g_kick_time != Clock::time_point{})
            {
                longest_wait = std::max(longest_wait, Ms(pass_start - g_kick_time).count());
                g_kick_time = {};
            }
            bool did_work = false;
            for (uint32_t i = 0; i < kContextCount; ++i)
                if (g_contexts[i] && g_contexts[i]->allocated)
                    did_work = Work(i) || did_work;
            const auto pass_end = Clock::now();
            longest_pass = std::max(longest_pass, Ms(pass_end - pass_start).count());
            if (pass_end - logged > std::chrono::seconds(10))
            {
                LOG_AUDIO(INFO, "XMA decoder, last 10 s: longest pass %.1f ms, longest wait after a kick %.1f ms",
                          longest_pass, longest_wait);
                longest_pass = longest_wait = 0;
                logged = pass_end;
            }
            if (!did_work)
            {
                // The title frees ring space without telling the hardware; poll it.
                g_wake.wait_for(lock, std::chrono::milliseconds(2), [] { return g_kicked; });
                g_kicked = false;
            }
        }
    }

    void Kick()
    {
        g_kicked = true;
        if (g_kick_time == std::chrono::steady_clock::time_point{})
            g_kick_time = std::chrono::steady_clock::now();
        g_wake.notify_one();
    }

    constexpr uint32_t kApuRegisterBase = 0x7FEA0000; // Xenia XmaDecoder::Setup, AddVirtualMappedRange
    constexpr uint32_t kRegContextArrayAddress = 0x600, kRegContext0Kick = 0x650, kRegContext0Lock = 0x690,
                       kRegContext0Clear = 0x6A0, kRegGroupCount = 10; // xma_register_table.inc

    // The 320 contexts (Xenia: SystemHeapAlloc(kContextCount * 64, 256, physical)), and the
    // ContextArrayAddress register the title reads them back from (physical, as Xenia).
    // Under g_mutex.
    void EnsureContextArray()
    {
        if (g_context_base != 0)
            return;
        g_context_base = GuestMemory::PhysicalAlloc(0xA0000000, 0x10000, 0x10000, 0, GuestMemory::kPhysicalSize - 1);
        if (g_context_base == 0)
        {
            LOG_AUDIO(ERROR, "XMA: no physical memory for the %u contexts", kContextCount);
            return;
        }
        std::thread(WorkerMain).detach(); // runs for the life of the process
        // Registers are read with lwbrx: the guest word holds the value byte-reversed, i.e. in
        // host (little-endian) order.
        *GuestMemory::GuestToHost<uint32_t>(kApuRegisterBase + kRegContextArrayAddress * 4) =
            GuestMemory::GuestToPhysical(g_context_base);
        LOG_AUDIO(INFO, "XMA: %u contexts at %08X (physical %08X, in register 0x%03X)", kContextCount, g_context_base,
                  GuestMemory::GuestToPhysical(g_context_base), kRegContextArrayAddress);
    }

    void LogContextOnce(uint32_t index, const ContextData& c)
    {
        static bool logged = false;
        if (logged)
            return;
        logged = true;
        LOG_AUDIO(INFO, "XMA context %u at kick: %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X "
                  "%08X %08X", index, c.d[0], c.d[1], c.d[2], c.d[3], c.d[4], c.d[5], c.d[6], c.d[7], c.d[8], c.d[9],
                  c.d[10], c.d[11], c.d[12], c.d[13], c.d[14], c.d[15]);
        LOG_AUDIO(INFO, "XMA context %u fields: ib0 %08X x%u valid %u, ib1 %08X x%u valid %u, read offset %u bits, out %08X "
                  "x%u blocks (write %u, read %u, valid %u), %u Hz %s, subframes %u, loop %u-%u x%u",
                  index, c.d[kIb0Ptr], c.Get(kIb0PacketCount), c.Get(kIb0Valid), c.d[kIb1Ptr], c.Get(kIb1PacketCount),
                  c.Get(kIb1Valid), c.Get(kReadOffset), c.d[kOutPtr], c.Get(kOutBlockCount), c.Get(kOutWriteOffset),
                  c.Get(kOutReadOffset), c.Get(kOutValid), kSampleRates[c.Get(kSampleRate)],
                  c.Get(kIsStereo) ? "stereo" : "mono", c.Get(kSubframeDecodeCount), c.Get(kLoopStart),
                  c.Get(kLoopEnd), c.Get(kLoopCount));
    }

    // Field access under the lock for the simple getters/setters.
    template <typename Fn>
    uint32_t WithContext(const char* api, PPCContext& ctx, Fn&& fn)
    {
        std::lock_guard lock(g_mutex);
        const int index = IndexOf(ctx.r3.u32);
        if (index < 0)
        {
            LOG_AUDIO(WARN, "%s(%08X): not an XMA context (lr=%08X)", api, ctx.r3.u32, uint32_t(ctx.lr));
            return 0;
        }
        const uint32_t addr = ctx.r3.u32;
        ContextData c = Load(addr);
        const uint32_t result = fn(c, *g_contexts[index]);
        Store(addr, c);
        return result;
    }
}

uint32_t Kernel::XmaContextArrayPhysical()
{
    std::lock_guard lock(g_mutex);
    EnsureContextArray();
    return g_context_base != 0 ? GuestMemory::GuestToPhysical(g_context_base) : 0;
}

uint32_t Kernel::XmaRegisterAddress(uint32_t reg)
{
    return kApuRegisterBase + reg * 4;
}

// A write of `mask` to a kick, lock or clear register (Xenia XmaDecoder::WriteRegister): bit b
// of register group n is context 32 * n + b. Kick enables the context and wakes the worker
// (XmaContext::Enable), lock disables it (Disable; the worker holds g_mutex for a whole pass,
// so a decode in progress has ended when this returns), clear resets its buffers and offsets
// (Clear).
void Kernel::XmaRegisterWrite(uint32_t reg, uint32_t mask)
{
    enum class Op { Kick, Lock, Clear } op;
    uint32_t group;
    if (reg >= kRegContext0Kick && reg < kRegContext0Kick + kRegGroupCount)
        op = Op::Kick, group = reg - kRegContext0Kick;
    else if (reg >= kRegContext0Lock && reg < kRegContext0Lock + kRegGroupCount)
        op = Op::Lock, group = reg - kRegContext0Lock;
    else if (reg >= kRegContext0Clear && reg < kRegContext0Clear + kRegGroupCount)
        op = Op::Clear, group = reg - kRegContext0Clear;
    else
    {
        LOG_AUDIO(WARN, "XMA: write %08X to register 0x%03X is not handled", mask, reg);
        return;
    }
    std::lock_guard lock(g_mutex);
    for (uint32_t bit = 0; mask != 0 && bit < 32; ++bit, mask >>= 1)
    {
        if ((mask & 1) == 0)
            continue;
        const uint32_t index = group * 32 + bit;
        if (g_context_base == 0 || !g_contexts[index] || !g_contexts[index]->allocated)
        {
            LOG_AUDIO(WARN, "XMA: register 0x%03X names context %u, which is not allocated", reg, index);
            continue;
        }
        HostContext& h = *g_contexts[index];
        const uint32_t addr = g_context_base + index * kContextSize;
        switch (op)
        {
        case Op::Kick:
            LogContextOnce(index, Load(addr));
            h.enabled = true;
            Kick();
            break;
        case Op::Lock:
            h.enabled = false;
            break;
        case Op::Clear:
        {
            ContextData c = Load(addr);
            ClearContext(c);
            Store(addr, c);
            h.pending_count = 0;
            h.skip_subframes = 0;
            h.last_read_offset = c.Get(kReadOffset);
            h.decoder.Reset();
            break;
        }
        }
    }
}

// recomp/indirect_call.h. The decoder's registers are byte-reversed (stwbrx).
extern "C" void DOWNPOURApuStore(uint32_t address, uint32_t value)
{
    const uint32_t reg = (address - kApuRegisterBase) / 4;
    if (reg == 0x601)
        return; // VERIFIED_NOOP: Xenia's WriteRegister leaves it unhandled (written around locking every voice)
    Kernel::XmaRegisterWrite(reg, __builtin_bswap32(value));
}

PPC_FUNC(__imp__XMACreateContext)
{
    (void)base;
    IMPORT_ENTER(XMACreateContext);
    const uint32_t out = ctx.r3.u32;
    std::lock_guard lock(g_mutex);
    EnsureContextArray();
    uint32_t index = 0;
    while (g_context_base != 0 && index < kContextCount && g_contexts[index] && g_contexts[index]->allocated)
        ++index;
    if (g_context_base == 0 || index == kContextCount || out == 0)
    {
        LOG_AUDIO(ERROR, "XMACreateContext(%08X): no context available (lr=%08X)", out, uint32_t(ctx.lr));
        if (out != 0)
            GuestMemory::Write32(out, 0);
        ctx.r3.u64 = STATUS_NO_MEMORY;
        return;
    }
    if (!g_contexts[index])
        g_contexts[index] = std::make_unique<HostContext>();
    HostContext& h = *g_contexts[index];
    h.allocated = true;
    h.enabled = false;
    h.pending_count = 0;
    h.decoder.Reset();
    const uint32_t addr = g_context_base + index * kContextSize;
    std::memset(GuestMemory::GuestToHost<uint8_t>(addr), 0, kContextSize);
    GuestMemory::Write32(out, addr);
    LOG_AUDIO(INFO, "XMACreateContext -> context %u at %08X (lr=%08X)", index, addr, uint32_t(ctx.lr));
    ctx.r3.u64 = STATUS_SUCCESS;
}

PPC_FUNC(__imp__XMAReleaseContext)
{
    (void)base;
    IMPORT_ENTER(XMAReleaseContext);
    std::lock_guard lock(g_mutex);
    const int index = IndexOf(ctx.r3.u32);
    if (index < 0)
        LOG_AUDIO(WARN, "XMAReleaseContext(%08X): not an XMA context (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
    else
    {
        g_contexts[index]->allocated = false;
        g_contexts[index]->enabled = false;
        std::memset(GuestMemory::GuestToHost<uint8_t>(ctx.r3.u32), 0, kContextSize);
    }
    ctx.r3.u64 = 0;
}

// XMA_CONTEXT_INIT (56 bytes, big-endian): input_buffer_0_ptr, _0_packet_count,
// input_buffer_1_ptr, _1_packet_count, input_buffer_read_offset, output_buffer_ptr,
// output_buffer_block_count, work_buffer, subframe_decode_count, channel_count, sample_rate,
// then XMA_LOOP_DATA (loop_start, loop_end, u8 loop_count, u8 loop_subframe_end,
// u8 loop_subframe_skip).
PPC_FUNC(__imp__XMAInitializeContext)
{
    (void)base;
    IMPORT_ENTER(XMAInitializeContext);
    const uint32_t init = ctx.r4.u32;
    if (init == 0)
    {
        LOG_AUDIO(WARN, "XMAInitializeContext(%08X, 0) (lr=%08X)", ctx.r3.u32, uint32_t(ctx.lr));
        ctx.r3.u64 = 0;
        return;
    }
    auto rd = [&](uint32_t off) { return GuestMemory::Read32(init + off); };
    auto rd8 = [&](uint32_t off) { return uint32_t(GuestMemory::GuestToHost<uint8_t>(init)[off]); };
    WithContext("XMAInitializeContext", ctx, [&](ContextData& c, HostContext& h) {
        std::memset(c.d, 0, sizeof(c.d));
        c.d[kIb0Ptr] = GuestMemory::GuestToPhysical(rd(0));
        c.Set(kIb0PacketCount, rd(4));
        c.d[kIb1Ptr] = GuestMemory::GuestToPhysical(rd(8));
        c.Set(kIb1PacketCount, rd(12));
        c.Set(kReadOffset, rd(16));
        c.d[kOutPtr] = GuestMemory::GuestToPhysical(rd(20));
        c.Set(kOutBlockCount, rd(24));
        c.d[kWorkPtr] = rd(28);
        c.Set(kSubframeDecodeCount, rd(32));
        c.Set(kIsStereo, rd(36) >= 1 ? 1 : 0); // channel_count: 0 mono, 1 stereo
        c.Set(kSampleRate, rd(40));
        c.Set(kLoopStart, rd(44));
        c.Set(kLoopEnd, rd(48));
        c.Set(kLoopCount, rd8(52));
        c.Set(kLoopSubframeEnd, rd8(53));
        c.Set(kLoopSubframeSkip, rd8(54));
        ClearContext(c);
        h.enabled = false;
        h.pending_count = 0;
        h.skip_subframes = 0;
        h.last_read_offset = c.Get(kReadOffset);
        h.decoder.Reset();
        LOG_AUDIO(TRACE, "XMAInitializeContext(%08X): ib0 %08X x%u ib1 %08X x%u out %08X x%u blocks, %s, rate %u, "
                  "loop %u-%u x%u", ctx.r3.u32, c.d[kIb0Ptr], c.Get(kIb0PacketCount), c.d[kIb1Ptr],
                  c.Get(kIb1PacketCount), c.d[kOutPtr], c.Get(kOutBlockCount), c.Get(kIsStereo) ? "stereo" : "mono",
                  c.Get(kSampleRate), c.Get(kLoopStart), c.Get(kLoopEnd), c.Get(kLoopCount));
        return 0u;
    });
    ctx.r3.u64 = 0;
}

PPC_FUNC(__imp__XMAEnableContext)
{
    (void)base;
    IMPORT_ENTER(XMAEnableContext);
    WithContext("XMAEnableContext", ctx, [](ContextData&, HostContext& h) {
        h.enabled = true;
        Kick();
        return 0u;
    });
    ctx.r3.u64 = 0;
}

// XMADisableContext(context, wait). The decode pass holds the lock, so once the lock is
// taken no decode is in progress, which is all `wait` asks for.
PPC_FUNC(__imp__XMADisableContext)
{
    (void)base;
    IMPORT_ENTER(XMADisableContext);
    WithContext("XMADisableContext", ctx, [](ContextData&, HostContext& h) {
        h.enabled = false;
        return 0u;
    });
    ctx.r3.u64 = 0;
}

PPC_FUNC(__imp__XMABlockWhileInUse)
{
    (void)base;
    IMPORT_ENTER(XMABlockWhileInUse);
    // VERIFIED_NOOP: taking the lock waits for a decode pass in progress (Xenia BlockOnContext).
    WithContext("XMABlockWhileInUse", ctx, [](ContextData&, HostContext&) { return 0u; });
    ctx.r3.u64 = 0;
}

#define XMA_GETTER(Name, expr)                                                                      \
    PPC_FUNC(__imp__##Name)                                                                         \
    {                                                                                               \
        (void)base;                                                                                 \
        IMPORT_ENTER(Name);                                                                         \
        ctx.r3.u64 = WithContext(#Name, ctx, [](ContextData& c, HostContext&) { return uint32_t(expr); }); \
    }

#define XMA_SETTER(Name, body)                                                                      \
    PPC_FUNC(__imp__##Name)                                                                         \
    {                                                                                               \
        (void)base;                                                                                 \
        IMPORT_ENTER(Name);                                                                         \
        const uint32_t value = ctx.r4.u32;                                                          \
        const uint32_t value2 = ctx.r5.u32;                                                         \
        (void)value;                                                                                \
        (void)value2;                                                                               \
        WithContext(#Name, ctx, [&](ContextData& c, HostContext&) { body; Kick(); return 0u; });    \
        ctx.r3.u64 = 0;                                                                             \
    }

XMA_GETTER(XMAIsInputBuffer0Valid, c.Get(kIb0Valid))
XMA_GETTER(XMAIsInputBuffer1Valid, c.Get(kIb1Valid))
XMA_GETTER(XMAIsOutputBufferValid, c.Get(kOutValid))
XMA_GETTER(XMAGetOutputBufferWriteOffset, c.Get(kOutWriteOffset))
XMA_GETTER(XMAGetOutputBufferReadOffset, c.Get(kOutReadOffset))

XMA_SETTER(XMASetInputBuffer0Valid, c.Set(kIb0Valid, 1))
XMA_SETTER(XMASetInputBuffer1Valid, c.Set(kIb1Valid, 1))
XMA_SETTER(XMASetOutputBufferValid, c.Set(kOutValid, 1))
XMA_SETTER(XMASetOutputBufferReadOffset, c.Set(kOutReadOffset, value))
XMA_SETTER(XMASetInputBufferReadOffset, c.Set(kReadOffset, value))
// XMASetInputBufferN(context, buffer, packet_count)
XMA_SETTER(XMASetInputBuffer0, (c.d[kIb0Ptr] = GuestMemory::GuestToPhysical(value), c.Set(kIb0PacketCount, value2)))
XMA_SETTER(XMASetInputBuffer1, (c.d[kIb1Ptr] = GuestMemory::GuestToPhysical(value), c.Set(kIb1PacketCount, value2)))
// XMASetLoopData(context, XMA_LOOP_DATA*)
PPC_FUNC(__imp__XMASetLoopData)
{
    (void)base;
    IMPORT_ENTER(XMASetLoopData);
    const uint32_t loop = ctx.r4.u32;
    WithContext("XMASetLoopData", ctx, [loop](ContextData& c, HostContext&) {
        if (loop != 0)
        {
            const uint8_t* bytes = GuestMemory::GuestToHost<uint8_t>(loop);
            c.Set(kLoopStart, GuestMemory::Read32(loop));
            c.Set(kLoopEnd, GuestMemory::Read32(loop + 4));
            c.Set(kLoopCount, bytes[8]);
            c.Set(kLoopSubframeEnd, bytes[9]);
            c.Set(kLoopSubframeSkip, bytes[10]);
        }
        return 0u;
    });
    ctx.r3.u64 = 0;
}
