// Headless video kernel calls (Vd*) and a minimal "null GPU" so graphics setup can finish
// without a renderer (Phase 1). Nothing is drawn. The null GPU:
// - walks the ring buffer and its indirect buffers (PM4 packets) and executes only the
//   packets that have CPU-visible effects: register writes, memory writes, shadowed event
//   writes (fences) and interrupts; draw/state packets are skipped and counted;
// - reports progress through the read-pointer write-back word;
// - delivers a 60 Hz vblank interrupt.
//
// Facts used, and where they were checked:
// - Ring write pointer: the title stores it to guest 0x7FC80714 (register 0x1C5, CP_RB_WPTR
//   in Xenia's register table): `stw r4,1812(r11)` with r11 = 0x7FC80000 (ppc_recomp.202.cpp).
// - VdInitializeRingBuffer(r3 = physical base from MmGetPhysicalAddress, r4 = log2 of the
//   size in 8-byte units): sub_826CD088 passes log2(bytes) - 3 (boot log: 12 for 0x8000).
// - VdEnableRingBufferRPtrWriteBack(r3 = physical address, r4 = block size log2); the title
//   computes r3 = phys(device[10384] + 60) inline at 0x826CD2A4.
// - Packet format, checked against the title's own ring contents: type-3 header
//   0xC0114800 = ME_INIT with 18 data dwords, 0xC0013F00 = INDIRECT_BUFFER (address, size
//   in dwords), type-0 register writes, 0xC0043C00 = WAIT_REG_MEM (5 dwords), 0xC0025800 =
//   EVENT_WRITE_SHD (initiator, address | endian, value). The fences written this way land
//   at physical 0x9000 = guest 0xE0008000, which is the word the title polls
//   (device[10384]) while waiting for the GPU.
// - Address low 2 bits = endian swap mode; mode 2 (8-in-32) is used for the fences above,
//   whose values are guest pointers/counters read with lwz, so mode 2 stores big-endian.
// - The interrupt callback sub_826CB210 is called as callback(source, user_data):
//   source 1 = command-processor interrupt, 0 = vblank; for a vblank it only proceeds when
//   bit 0 of the register at guest 0x7FC86544 is set.
// - The GPU hang check sub_826DEB98 fails after 2000 ms without read-pointer progress.

#include "kernel_video.h"
#include "guest_memory.h"
#include "imports.h"
#include "kernel_objects.h"
#include "log.h"

#include <ppc_context.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_set>
#include <vector>

namespace
{
    std::atomic<bool> g_profile_gpu_thread{false};
    std::atomic<bool> g_register_census{false}; // --census-registers
    // The display controller's gamma ramp (GetGammaRamp).
    constexpr uint32_t kRegDcLutRwIndex = 0x1922, kRegDcLutPwlData = 0x1924, kRegDcLut30Color = 0x1925;
    std::mutex g_ramp_mutex;
    uint32_t g_ramp[256] = {};    // under g_ramp_mutex
    uint32_t g_ramp_version = 0; // under g_ramp_mutex; 0: never written
    std::atomic<bool> g_ramp_pwl_logged{false};
    // Nanoseconds of the command-processor thread, since the last profile line.
    std::atomic<uint64_t> g_wait_reg_mem_ns{0};
    // The renderer's time (CommandSink::ExecutePacket) on draws and on other packets, and draws.
    std::atomic<uint64_t> g_sink_draw_ns{0}, g_sink_other_ns{0}, g_sink_draws{0};
    // The title's ring-buffer write pointer moved (NotifyRingWritten): wakes the idle
    // command-processor thread.
    std::mutex g_ring_mutex;
    std::condition_variable g_ring_cv;
    uint64_t g_ring_writes = 0; // under g_ring_mutex

    using Video::kRegisterBase;  // guest GPU register block
    using Video::kRegisterCount;
    constexpr uint32_t kRegCpRbWptr = kRegisterBase + 0x1C5 * 4;
    constexpr uint32_t kRegVblankStatus = 0x7FC86544;    // tested by the vblank path of the callback
    // Display timing registers read by the GPU callback sub_826CA318: it computes
    // (reg 0x194C * 100) / (reg 0x1961 & 0xFFF) and traps (twllei) on a zero divisor, i.e. the
    // current scanline as a percentage of the visible height. Names per Xenia's register
    // table: D1MODE_V_COUNTER (0x194C) and D1MODE_VIEWPORT_SIZE (0x1961, width << 16 | height).
    // The title runs at 1280x720 (VdQueryVideoFlags caller passes r4 = 0x500, r5 = 0x2D0).
    constexpr uint32_t kRegD1ModeVCounter = kRegisterBase + 0x194C * 4;
    constexpr uint32_t kRegD1ModeViewportSize = kRegisterBase + 0x1961 * 4;
    constexpr uint32_t kDisplayWidth = 1280, kDisplayHeight = 720;
    constexpr auto kVblankPeriod = std::chrono::microseconds(16667);

    // PM4 type-3 opcodes handled here (values as seen in the title's ring, see above).
    // Scratch registers with memory write-back. The title programs SCRATCH_ADDR = 0xA000 (the
    // physical address of its interrupt mailbox, device[10388] = guest 0xE0009000) and
    // SCRATCH_UMSK = 0x20033 in its first indirect buffer, then posts GPU callbacks by writing
    // scratch 4/5 (function, argument) and scratch 0 (CPU mask) before a PM4 INTERRUPT; its
    // interrupt handler sub_826CB210 reads them back from mailbox +16/+20/+0. Register
    // numbers as in Xenia's register table (SCRATCH_REG0..7 = 0x578..0x57F, UMSK 0x1DC,
    // ADDR 0x1DD), matching those buffer contents.
    constexpr uint32_t kRegScratchUmsk = 0x1DC;
    constexpr uint32_t kRegScratchAddr = 0x1DD;
    constexpr uint32_t kRegScratch0 = 0x578;
    constexpr uint32_t kRegCoherStatusHost = 0xA31; // name per Xenia's register table

    constexpr uint32_t PM4_NOP = 0x10;
    // Predicated tiling. The title's D3D replays one command buffer per screen tile: before
    // each pass it sets the bin select (0x51), and draws/fences/callbacks are tagged with
    // a mask (0x50) and the predicate bit (bit 0 of the type-3 header). A predicated packet
    // runs only if (mask & select) != 0, so per-frame side effects (e.g. the movie player's
    // frame-release callback in its draw buffer) happen once per frame, not once per tile.
    // Opcodes and the predicate rule as in Xenia's command processor; operands (high word
    // first) as in the title's buffers: mask 0x3 / 0xC / 0xF / 0x80000000, select 0x8 /
    // 0x80000002 / all ones.
    constexpr uint32_t PM4_SET_BIN_MASK = 0x50;
    constexpr uint32_t PM4_SET_BIN_SELECT = 0x51;
    constexpr uint32_t PM4_ME_INIT = 0x48;
    constexpr uint32_t PM4_INDIRECT_BUFFER = 0x3F;
    constexpr uint32_t PM4_IM_LOAD = 0x27; // as in runtime/gpu/command_processor.cpp
    constexpr uint32_t PM4_WAIT_REG_MEM = 0x3C;
    constexpr uint32_t PM4_EVENT_WRITE_SHD = 0x58;
    constexpr uint32_t PM4_MEM_WRITE = 0x3D;
    constexpr uint32_t PM4_INTERRUPT = 0x54;
    constexpr uint32_t PM4_COND_WRITE = 0x45;
    constexpr uint32_t PM4_REG_RMW = 0x21;
    constexpr uint32_t PM4_REG_TO_MEM = 0x3E;
    constexpr uint32_t PM4_EVENT_WRITE = 0x46;
    constexpr uint32_t PM4_EVENT_WRITE_EXT = 0x5A;
    constexpr uint32_t PM4_EVENT_WRITE_ZPD = 0x5B;
    constexpr uint32_t kRegRbSampleCountAddr = 0x2325; // Xenia register_table.inc; see EVENT_WRITE_ZPD
    constexpr uint32_t PM4_SET_BIN_MASK_LO = 0x60;
    constexpr uint32_t PM4_SET_BIN_MASK_HI = 0x61;
    constexpr uint32_t PM4_SET_BIN_SELECT_LO = 0x62;
    constexpr uint32_t PM4_SET_BIN_SELECT_HI = 0x63;
    constexpr uint32_t kRegVgtEventInitiator = 0x21F9; // Xenia register_table.inc
    // Runtime-private type-3 opcode for the swap packet that VdSwap writes (not a hardware
    // opcode; Xenia uses the same value, PM4_XE_SWAP, for the same purpose). Its first data
    // dword is kSwapMagic, so a stray 0x64 packet is not mistaken for a swap.
    constexpr uint32_t PM4_RUNTIME_SWAP = 0x64;
    constexpr uint32_t kSwapMagic = 0x53574150; // 'SWAP'

    std::mutex g_mutex;
    uint32_t g_callback = 0, g_callback_user = 0;
    uint32_t g_ring_phys = 0, g_ring_size_log2 = 0;
    uint32_t g_writeback_phys = 0;
    std::atomic<bool> g_gpu_running{false};
    std::atomic<uint64_t> g_vblanks{0};
    std::atomic<uint64_t> g_fences{0};
    Video::SwapHandler g_swap_handler; // set before the title starts, read-only afterwards
    Video::IdleHandler g_idle_handler; // the same
    thread_local bool t_command_processor = false; // NullGpuThread: the thread g_idle_handler runs on
    Video::CommandSink* g_sink = nullptr; // likewise
    std::atomic<uint64_t> g_swaps_issued{0}; // VdSwap calls
    // Command processor state for the watchdog report (Video::LogGpuState).
    std::atomic<uint32_t> g_cp_rptr{0};
    std::atomic<uint32_t> g_cp_wait_info{0}, g_cp_wait_address{0}, g_cp_wait_reference{0}, g_cp_wait_mask{0};
    std::atomic<bool> g_cp_waiting{false};
    std::array<std::array<std::atomic<uint32_t>, 4>, 16> g_cp_recent{}; // last packets (header, d0, d1, d2), oldest first after rotation
    std::atomic<uint32_t> g_cp_recent_next{0};
    uint32_t g_shader_constants_version[2] = {1, 1}; // Video::ShaderConstantsVersion
    void NoteConstantWrite(uint32_t first, uint32_t count)
    {
        if (first < 0x4400 && first + count > 0x4000)
            g_shader_constants_version[0]++;
        if (first < 0x4800 && first + count > 0x4400)
            g_shader_constants_version[1]++;
    }
    Video::SwapIssuedHandler g_swap_issued_handler;

    // Scene cameras of the last frames, by frame number (slot = frame % size). The game thread
    // sets the frame it builds while the GPU thread may still be on earlier ones.
    struct SceneCameraSlot
    {
        uint64_t frame = 0;
        Video::SceneCamera camera;
    };
    std::mutex g_scene_camera_mutex;
    std::array<SceneCameraSlot, 8> g_scene_cameras;

    struct SceneLightSlot
    {
        uint64_t frame = 0;
        std::vector<Video::SceneLight> lights;
    };
    std::mutex g_scene_light_mutex;
    std::array<SceneLightSlot, 8> g_scene_lights;

    struct NullGpu
    {
        PPCContext* ctx = nullptr;
        uint8_t* base = nullptr;
        uint32_t stack_top = 0;
        uint32_t callback = 0, callback_user = 0;
        std::map<uint32_t, uint64_t> skipped; // opcode -> count (logged once per opcode)
        uint64_t indirect_buffers = 0;
        uint64_t bin_mask = ~0ull, bin_select = ~0ull;
        std::vector<uint32_t> sink_data; // packet data handed to the command sink
        // Last packets seen, logged when a WAIT_REG_MEM stalls for long (diagnosis aid).
        struct Recent { uint32_t header, d0, d1, d2; };
        std::array<Recent, 48> recent{};
        uint32_t recent_next = 0;

        void CallInterrupt(uint32_t source)
        {
            if (callback == 0)
                return;
            // One graphics interrupt at a time, as on the console: the vblank thread and the
            // command processor (PM4_INTERRUPT) each call the handler on their own host thread,
            // and two handlers running at once can lose an acknowledgement (suspected in Sneak
            // King's intermittent start-up stall, docs/phase2-first-frame.md).
            static std::mutex interrupt_mutex;
            std::lock_guard interrupt_lock(interrupt_mutex);
            ctx->r1.u64 = stack_top;
            ctx->r3.u64 = source;
            ctx->r4.u64 = callback_user;
            ctx->ctr.u64 = callback; // as a bctrl would leave it (--trace-lr relies on ctr)
            PPCFunc* fn = PPC_LOOKUP_FUNC(base, callback);
            fn(*ctx, base);
        }

        void WriteRegister(uint32_t index, uint32_t value)
        {
            if (index >= kRegisterCount)
                return;
            // Coherency requests complete at once: the null GPU has no caches. The title polls
            // bit 31 of this register (WAIT_REG_MEM 0xA31, mask 0x80000000, == 0) after each request.
            if (index == kRegCoherStatusHost)
                value &= ~0x80000000u;
            GuestMemory::Write32(kRegisterBase + index * 4, value);
            if (index >= 0x2000) // state and constants: none of the registers below
            {
                NoteConstantWrite(index, 1);
                return;
            }
            if (index == kRegDcLut30Color)
            {
                // The title's D3D library writes each entry (R << 20 | G << 10 | B) and then the next
                // index with a COND_WRITE: sub_825A20A8 `stwu r8,4(r10)` ... `stwu r3,4(r10)`, r3 = 6434.
                std::lock_guard lock(g_ramp_mutex);
                g_ramp[GuestMemory::Read32(kRegisterBase + kRegDcLutRwIndex * 4) & 255] = value;
                g_ramp_version++;
            }
            else if (index == kRegDcLutPwlData && !g_ramp_pwl_logged.exchange(true))
                LOG_GPU(WARN, "The title set a piecewise gamma ramp (10-bit front buffer): not applied");
            if (g_register_census && (index == 0x1925 || index == 0x1924)) // DC_LUT_30_COLOR, DC_LUT_PWL_DATA
            {
                const uint32_t entry = GuestMemory::Read32(kRegisterBase + 0x1922 * 4); // DC_LUT_RW_INDEX
                if (index == 0x1924)
                    LOG_GPU(INFO, "census: gamma ramp, piecewise entry %u = %08X", entry, value);
                else if ((entry & 31) == 0)
                    LOG_GPU(INFO, "census: gamma ramp entry %u = %u %u %u of 1023", entry, (value >> 20) & 1023, (value >> 10) & 1023, value & 1023);
            }
            if (index >= kRegScratch0 && index < kRegScratch0 + 8)
            {
                const uint32_t n = index - kRegScratch0;
                if ((GuestMemory::Read32(kRegisterBase + kRegScratchUmsk * 4) & (1u << n)) != 0)
                {
                    const uint32_t phys = GuestMemory::Read32(kRegisterBase + kRegScratchAddr * 4) + n * 4;
                    if (const uint32_t guest = GuestMemory::PhysicalToGuest(phys); guest != 0)
                        GuestMemory::Write32(guest, value); // big-endian, read by the CPU with lwz
                    else
                        LOG_GPU(WARN, "null GPU: scratch %u write-back to unallocated physical 0x%08X", n, phys);
                }
            }
        }

        // --census-registers: each distinct value of the fields that scale or convert colours, once
        // (a colour target's format and exponent bias, a resolve's source, format and bias, a
        // texture's format, signs and exponent adjust), with the draw it was first seen at. Field
        // positions as Xenia's registers.h (RB_COLOR_INFO color_format 16-19, color_exp_bias 20-25;
        // RB_COPY_DEST_INFO format 7-12, exp_bias 16-21) and xenos.h (texture fetch constant).
        template <typename Reader>
        void CensusPacket(Reader rd, uint32_t op, uint32_t at, uint32_t n)
        {
            constexpr uint32_t kSetConstant = 0x2D, kDrawIndx = 0x22, kDrawIndx2 = 0x36;
            const auto reg = [](uint32_t index) { return GuestMemory::Read32(kRegisterBase + index * 4); };
            const auto signed6 = [](uint32_t v) { return int32_t(v << 26) >> 26; };
            if (op == kSetConstant && n >= 2 && g_sink == nullptr)
            {
                // The null GPU has no use for constants, the census has: as CommandProcessor::SetConstant.
                constexpr uint32_t kBases[5] = {0x4000, 0x4800, 0x4900, 0x4908, 0x2000};
                const uint32_t info = rd(at + 1), type = (info >> 16) & 0xFF;
                if (type < 5)
                    for (uint32_t k = 1; k < n; k++)
                        WriteRegister(kBases[type] + (info & 0x7FF) + k - 1, rd(at + 1 + k));
                return;
            }
            if (op != kDrawIndx && op != kDrawIndx2)
                return;
            static std::set<uint64_t> seen;
            static uint64_t draws = 0;
            draws++;
            const unsigned long long draw = draws;
            const uint32_t mode = reg(0x2208) & 7;
            if (mode == 6)
            {
                const uint32_t control = reg(0x2318), info = reg(0x231B), color = reg((control & 7) == 0 || (control & 7) > 3 ? 0x2001 : 0x2002 + (control & 7)); // RB_COLOR1_INFO 0x2003
                if (seen.insert((1ull << 60) | (uint64_t(control & 0x700007) << 32) | (info & 0x013FFFFF)).second)
                    LOG_GPU(INFO, "census: resolve source %u command %u -> format %u number %u exp bias %d swap %u, colour info %08X, pitch %08X, draw %llu", control & 7,
                            (control >> 20) & 3, (info >> 7) & 0x3F, (info >> 13) & 7, signed6(info >> 16), (info >> 24) & 1, color, reg(0x231A), draw);
                return;
            }
            const uint32_t color = reg(0x2001);
            if (seen.insert((2ull << 60) | (uint64_t(mode) << 32) | (color & 0x03FF0000)).second)
                LOG_GPU(INFO, "census: mode %u colour format %u exp bias %d (RB_COLOR_INFO %08X, surface %08X, mask %08X), draw %llu", mode, (color >> 16) & 0xF,
                        signed6(color >> 20), color, reg(0x2000), reg(0x2104), draw);
            for (uint32_t t = 0; t < 32; t++)
            {
                const uint32_t base = 0x4800 + t * 6, d0 = reg(base), d1 = reg(base + 1), d3 = reg(base + 3);
                if ((d0 & 3) != 2)
                    continue;
                if (seen.insert((3ull << 60) | (uint64_t((d0 >> 2) & 0xFF) << 32) | (uint64_t(d1 & 0x3F) << 24) | (d3 & 0x7FFFF)).second)
                    LOG_GPU(INFO, "census: texture %u format %u signs %02X number %u swizzle %03X exp adjust %d at %08X, draw %llu", t, d1 & 0x3F, (d0 >> 2) & 0xFF, d3 & 1,
                            (d3 >> 1) & 0xFFF, signed6(d3 >> 13), d1 & 0xFFFFF000, draw);
            }
        }

        uint32_t zpass_samples = 0; // EVENT_WRITE_ZPD

        void WriteMemory(uint32_t address_and_endian, uint32_t value)
        {
            const uint32_t endian = address_and_endian & 3;
            const uint32_t guest = GuestMemory::PhysicalToGuest(address_and_endian & ~3u);
            if (guest == 0)
            {
                {
                    // Seen when the title frees a page of occlusion query counters with their last queries still
                    // to come: one line per page.
                    static std::unordered_set<uint32_t> logged;
                    if (logged.insert(address_and_endian >> 12).second)
                        LOG_GPU(WARN, "GPU write to unallocated physical 0x%08X ignored (logged once per page)", address_and_endian & ~3u);
                }
                return;
            }
            uint32_t v = value;
            switch (endian)
            {
            case 0: v = _byteswap_ulong(value); break;                                   // no swap: little-endian in memory
            case 1: v = ((value & 0x00FF00FF) << 8) | ((value >> 8) & 0x00FF00FF); v = _byteswap_ulong(v); break; // 8-in-16
            case 2: v = value; break;                                                    // 8-in-32: big-endian
            case 3: v = _byteswap_ulong((value << 16) | (value >> 16)); break;           // 16-in-32
            }
            GuestMemory::Write32(guest, v);
        }

        uint32_t ReadMemory(uint32_t address_and_endian)
        {
            const uint32_t guest = GuestMemory::PhysicalToGuest(address_and_endian & ~3u);
            if (guest == 0)
                return 0;
            const uint32_t v = GuestMemory::Read32(guest);
            switch (address_and_endian & 3)
            {
            case 0: return _byteswap_ulong(v);
            case 1: { const uint32_t s = _byteswap_ulong(v); return ((s & 0x00FF00FF) << 8) | ((s >> 8) & 0x00FF00FF); }
            case 3: { const uint32_t s = _byteswap_ulong(v); return (s << 16) | (s >> 16); }
            default: return v;
            }
        }

        uint32_t ReadRegister(uint32_t index) const
        {
            return index < kRegisterCount ? GuestMemory::Read32(kRegisterBase + index * 4) : 0;
        }

        // The polled value of WAIT_REG_MEM / COND_WRITE: wait_info bit 4 selects memory
        // (address | endian) instead of a register index.
        uint32_t PollValue(uint32_t wait_info, uint32_t address)
        {
            return (wait_info & 0x10) != 0 ? ReadMemory(address) : ReadRegister(address & 0x7FFF);
        }

        // Comparison codes as in Xenia: 0 never, 1 <, 2 <=, 3 ==, 4 !=, 5 >=, 6 >, 7 always.
        static bool Compare(uint32_t wait_info, uint32_t value, uint32_t reference)
        {
            switch (wait_info & 7)
            {
            case 1: return value < reference;
            case 2: return value <= reference;
            case 3: return value == reference;
            case 4: return value != reference;
            case 5: return value >= reference;
            case 6: return value > reference;
            case 7: return true;
            default: return false;
            }
        }

        // WAIT_REG_MEM (wait_info, address, reference, mask, interval): stall the command
        // stream until (value & mask) <op> reference. wait_info bit 4 selects memory (address |
        // endian) instead of a register index; the low 3 bits select the comparison (title
        // data: 3 = equal, used to wait for the CPU to acknowledge an interrupt through the
        // mailbox, and for the presentation-interval flag the vblank handler clears).
        // Comparison codes as in Xenia: 0 never, 1 <, 2 <=, 3 ==, 4 !=, 5 >=, 6 >, 7 always.
        void WaitRegMem(uint32_t wait_info, uint32_t address, uint32_t reference, uint32_t mask)
        {
            const auto start = std::chrono::steady_clock::now();
            struct Account // the stall's time for the profile, however the loop ends
            {
                std::chrono::steady_clock::time_point start;
                ~Account()
                {
                    if (g_profile_gpu_thread.load(std::memory_order_relaxed))
                        g_wait_reg_mem_ns += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                          std::chrono::steady_clock::now() - start)
                                                          .count());
                }
            } account{start};
            g_cp_wait_info = wait_info, g_cp_wait_address = address, g_cp_wait_reference = reference, g_cp_wait_mask = mask;
            g_cp_waiting = true;
            struct Done { ~Done() { g_cp_waiting = false; } } done;
            bool warned = false;
            while (g_gpu_running.load())
            {
                const uint32_t value = PollValue(wait_info, address) & mask;
                if (Compare(wait_info, value, reference))
                    return;
                if (!warned && std::chrono::steady_clock::now() - start > std::chrono::seconds(5))
                {
                    warned = true;
                    LOG_GPU(WARN, "null GPU: WAIT_REG_MEM %08X on %s 0x%08X (ref %08X mask %08X, now %08X) still waiting after 5 s",
                            wait_info, (wait_info & 0x10) != 0 ? "memory" : "register", address, reference, mask, value);
                    LOG_GPU(WARN, "  SCRATCH_UMSK %08X SCRATCH_ADDR %08X scratch0 %08X scratch4 %08X",
                            GuestMemory::Read32(kRegisterBase + kRegScratchUmsk * 4), GuestMemory::Read32(kRegisterBase + kRegScratchAddr * 4),
                            GuestMemory::Read32(kRegisterBase + kRegScratch0 * 4), GuestMemory::Read32(kRegisterBase + (kRegScratch0 + 4) * 4));
                    for (uint32_t k = 0; k < recent.size(); k++)
                    {
                        const Recent& r = recent[(recent_next + k) % recent.size()];
                        LOG_GPU(WARN, "  earlier packet: %08X %08X %08X %08X", r.header, r.d0, r.d1, r.d2);
                    }
                }
                if (t_command_processor && g_idle_handler)
                    g_idle_handler();
                std::this_thread::sleep_for(std::chrono::microseconds(100));
            }
        }

        // The shaders a buffer loads, for CommandSink::PrefetchShader: packet headers only, the
        // same walk as ExecutePacket.
        void ScanForShaders(uint32_t guest, uint32_t count, int depth)
        {
            for (uint32_t i = 0; i < count;)
            {
                const uint32_t h = GuestMemory::Read32(guest + 4 * i);
                if ((h >> 30) == 0)
                {
                    i += 2 + ((h >> 16) & 0x3FFF);
                    continue;
                }
                if ((h >> 30) != 3)
                {
                    i += (h >> 30) == 1 ? 3 : 1;
                    continue;
                }
                const uint32_t op = (h >> 8) & 0x7F, n = ((h >> 16) & 0x3FFF) + 1;
                if (i + n >= count)
                    break;
                if (op == PM4_IM_LOAD && n >= 2)
                {
                    const uint32_t d0 = GuestMemory::Read32(guest + 4 * (i + 1)), d1 = GuestMemory::Read32(guest + 4 * (i + 2));
                    if (const uint32_t shader = GuestMemory::PhysicalToGuest((d0 & ~3u) & 0x1FFFFFFF); shader != 0)
                        g_sink->PrefetchShader((d0 & 3) == 1, shader, d1 & 0xFFFF);
                }
                else if (op == PM4_INDIRECT_BUFFER && depth < 4)
                {
                    if (const uint32_t ib = GuestMemory::PhysicalToGuest(GuestMemory::Read32(guest + 4 * (i + 1))); ib != 0)
                        ScanForShaders(ib, GuestMemory::Read32(guest + 4 * (i + 2)), depth + 1);
                }
                i += 1 + n;
            }
        }

        // Execute packets in [start, start + count) dwords of a linear buffer at `guest`.
        void ExecuteBuffer(uint32_t guest, uint32_t count, int depth)
        {
            uint32_t i = 0;
            while (i < count)
                i += ExecutePacket([&](uint32_t k) { return GuestMemory::Read32(guest + 4 * k); }, i, depth);
        }

        // Returns the packet size in dwords. `rd(k)` reads dword k of the current buffer.
        template <typename Reader>
        uint32_t ExecutePacket(Reader rd, uint32_t at, int depth)
        {
            const uint32_t h = rd(at);
            recent[recent_next++ % recent.size()] = {h, rd(at + 1), rd(at + 2), rd(at + 3)};
            if ((h >> 30) == 3 || depth == 0)
            {
                // Only for the report of a stuck command processor: written without a lock.
                const uint32_t next = g_cp_recent_next.load(std::memory_order_relaxed);
                auto& r = g_cp_recent[next % g_cp_recent.size()];
                r[0].store(h, std::memory_order_relaxed);
                for (uint32_t k = 1; k < 4; k++)
                    r[k].store(rd(at + k), std::memory_order_relaxed);
                g_cp_recent_next.store(next + 1, std::memory_order_relaxed);
            }
            switch (h >> 30)
            {
            case 0:
            {
                const uint32_t n = ((h >> 16) & 0x3FFF) + 1;
                const uint32_t reg = h & 0x7FFF;
                const bool one_reg = (h & 0x8000) != 0;
                for (uint32_t k = 0; k < n; k++)
                    WriteRegister(one_reg ? reg : reg + k, rd(at + 1 + k));
                return 1 + n;
            }
            case 1:
                WriteRegister(h & 0x7FF, rd(at + 1));
                WriteRegister((h >> 11) & 0x7FF, rd(at + 2));
                return 3;
            case 2:
                return 1;
            default:
                break;
            }
            const uint32_t op = (h >> 8) & 0x7F;
            const uint32_t n = ((h >> 16) & 0x3FFF) + 1;
            LOG_GPU(TRACE, "PM4 type3 op 0x%02X n %u%s: %08X %08X %08X %08X", op, n, (h & 1) ? " (predicated)" : "", rd(at + 1),
                    n > 1 ? rd(at + 2) : 0, n > 2 ? rd(at + 3) : 0, n > 3 ? rd(at + 4) : 0);
            if ((h & 1) != 0 && (bin_mask & bin_select) == 0)
                return 1 + n; // predicated off for the current tile
            if (g_register_census)
                CensusPacket(rd, op, at, n);
            switch (op)
            {
            case PM4_INDIRECT_BUFFER:
            {
                const uint32_t phys = rd(at + 1), size = rd(at + 2);
                const uint32_t guest = GuestMemory::PhysicalToGuest(phys);
                if (guest == 0 || depth > 4)
                    LOG_GPU(WARN, "null GPU: indirect buffer at physical 0x%08X (%u dwords) skipped", phys, size);
                else
                {
                    if (++indirect_buffers <= 32)
                        LOG_GPU(INFO, "GPU: indirect buffer #%llu physical 0x%08X (guest 0x%08X), %u dwords, depth %d",
                                static_cast<unsigned long long>(indirect_buffers), phys, guest, size, depth);
                    if (depth == 0 && g_sink != nullptr)
                        ScanForShaders(guest, size, 0);
                    ExecuteBuffer(guest, size, depth + 1);
                }
                break;
            }
            case PM4_SET_BIN_MASK:
                bin_mask = (uint64_t(rd(at + 1)) << 32) | rd(at + 2);
                break;
            case PM4_SET_BIN_SELECT:
                bin_select = (uint64_t(rd(at + 1)) << 32) | rd(at + 2);
                break;
            // The 32-bit halves, as Xenia. Condemned 2's D3D library uses these (not the 64-bit
            // forms); skipping them left the predication state stale for every tile pass.
            case PM4_SET_BIN_MASK_LO:
                bin_mask = (bin_mask & 0xFFFFFFFF00000000ull) | rd(at + 1);
                break;
            case PM4_SET_BIN_MASK_HI:
                bin_mask = (bin_mask & 0xFFFFFFFFull) | (uint64_t(rd(at + 1)) << 32);
                break;
            case PM4_SET_BIN_SELECT_LO:
                bin_select = (bin_select & 0xFFFFFFFF00000000ull) | rd(at + 1);
                break;
            case PM4_SET_BIN_SELECT_HI:
                bin_select = (bin_select & 0xFFFFFFFFull) | (uint64_t(rd(at + 1)) << 32);
                break;
            case PM4_EVENT_WRITE:
                // (initiator[, ...]): Xenia writes the initiator back and nothing else.
                WriteRegister(kRegVgtEventInitiator, rd(at + 1) & 0x3F);
                break;
            case PM4_EVENT_WRITE_EXT:
            {
                // (initiator, address | endian): the screen extents of the previous draws, which
                // D3D's predicated tiling reads to decide which tiles they touch. As Xenia, report
                // the whole 8192x8192 surface: u16 { min x, max x, min y, max y } in units of 8
                // pixels, then min z 0, max z 1, stored 8-in-16 (big-endian halves).
                WriteRegister(kRegVgtEventInitiator, rd(at + 1) & 0x3F);
                const uint32_t address = rd(at + 2);
                const uint32_t guest = GuestMemory::PhysicalToGuest(address & ~3u);
                if (guest == 0)
                {
                    LOG_GPU(WARN, "null GPU: EVENT_WRITE_EXT to unallocated physical 0x%08X ignored", address & ~3u);
                    break;
                }
                constexpr uint16_t kExtents[] = {0, 8192 >> 3, 0, 8192 >> 3, 0, 1};
                for (uint32_t k = 0; k < 6; k++)
                    GuestMemory::Write16(guest + 2 * k, kExtents[k]);
                break;
            }
            case PM4_MEM_WRITE:
                for (uint32_t k = 1; k < n; k++)
                    WriteMemory(rd(at + 1) + 4 * (k - 1), rd(at + 1 + k));
                break;
            case PM4_EVENT_WRITE_ZPD:
            {
                // Occlusion query sample. sub_82D2B370 sets register 0x2325 to the physical address
                // of a 32-byte counter block and sends (0xC0005B00, 21): block + 32 at the start of
                // a query, block + 0 at its end, where D3D first stores 0xFFFFFEED at +16 and +20.
                // sub_82D14A40 polls until those change (82D14B70 cmpwi cr6,r10,-275), then takes
                // (+16) + (+20) - (+48) - (+52), little-endian. Samples are not counted yet: the
                // counter only rises by a fixed step, so every query reports "visible".
                WriteRegister(kRegVgtEventInitiator, rd(at + 1) & 0x3F);
                const uint32_t block = ReadRegister(kRegRbSampleCountAddr) & ~3u;
                zpass_samples += 1000;
                // total A/B, z fail A/B, z pass A/B, stencil fail A/B
                const uint32_t counts[8] = {zpass_samples, 0, 0, 0, zpass_samples, 0, 0, 0};
                for (uint32_t k = 0; k < 8; k++)
                    WriteMemory(block + 4 * k, counts[k]);
                break;
            }
            case PM4_EVENT_WRITE_SHD:
                WriteMemory(rd(at + 2), rd(at + 3));
                g_fences.fetch_add(1);
                break;
            case PM4_INTERRUPT:
            {
                // Data dword = mask of CPUs (hardware threads) to interrupt; the handler runs once
                // per CPU and uses its PCR processor number to acknowledge (see kernel_objects.cpp).
                const uint32_t cpu_mask = rd(at + 1);
                for (uint8_t cpu = 0; cpu < 6; cpu++)
                {
                    if ((cpu_mask & (1u << cpu)) == 0)
                        continue;
                    Kernel::SetCurrentProcessor(cpu);
                    CallInterrupt(1);
                }
                Kernel::SetCurrentProcessor(0);
                break;
            }
            case PM4_WAIT_REG_MEM:
                WaitRegMem(rd(at + 1), rd(at + 2), rd(at + 3), rd(at + 4));
                break;
            case PM4_COND_WRITE:
            {
                // (wait_info, poll address, reference, mask, write address, data), as Xenia's
                // ExecutePacketType3_COND_WRITE: no stall; if (poll & mask) <op> reference, write
                // data to memory (wait_info bit 8, address | endian) or to a register. Condemned
                // 2's D3D library emits (7, reg 0x1925, ref, FFFFFFFF, reg 0x1922, n) with n
                // counting up; skipping it left that progress register at 0, after which the
                // tile-fixup worker (sub_82670AB8) was handed an unfilled table and wrote
                // 0x80000000 | mask across the heap (docs/phase1-boot.md).
                const uint32_t wait_info = rd(at + 1), poll = rd(at + 2), reference = rd(at + 3), mask = rd(at + 4);
                const uint32_t write_address = rd(at + 5), data = rd(at + 6);
                if (Compare(wait_info, PollValue(wait_info, poll) & mask, reference))
                {
                    if ((wait_info & 0x100) != 0)
                        WriteMemory(write_address, data);
                    else
                        WriteRegister(write_address & 0x7FFF, data);
                }
                break;
            }
            case PM4_REG_RMW:
            {
                // (rmw_info, and, or), as Xenia: reg = (reg & and) | or, where bit 31 / bit 30 of
                // rmw_info take the AND / OR operand from the register they name.
                const uint32_t info = rd(at + 1), and_mask = rd(at + 2), or_mask = rd(at + 3);
                uint32_t value = ReadRegister(info & 0x1FFF);
                value &= (info & 0x80000000u) != 0 ? ReadRegister(and_mask & 0x1FFF) : and_mask;
                value |= (info & 0x40000000u) != 0 ? ReadRegister(or_mask & 0x1FFF) : or_mask;
                WriteRegister(info & 0x1FFF, value);
                break;
            }
            case PM4_REG_TO_MEM:
                // (register, address | endian), as Xenia.
                WriteMemory(rd(at + 2), ReadRegister(rd(at + 1) & 0x7FFF));
                break;
            case PM4_RUNTIME_SWAP:
                if (rd(at + 1) == kSwapMagic && g_swap_handler)
                {
                    Video::SwapInfo info;
                    info.index = rd(at + 2);
                    if (n >= 4)
                    {
                        info.frontbuffer_physical = rd(at + 3);
                        info.width = rd(at + 4) >> 16;
                        info.height = rd(at + 4) & 0xFFFF;
                    }
                    g_swap_handler(info);
                }
                break;
            case PM4_ME_INIT:
            case PM4_NOP:
                break;
            default:
                if (g_sink != nullptr)
                {
                    sink_data.resize(n);
                    for (uint32_t k = 0; k < n; k++)
                        sink_data[k] = rd(at + 1 + k);
                    if (g_profile_gpu_thread.load(std::memory_order_relaxed))
                    {
                        const auto t0 = std::chrono::steady_clock::now();
                        g_sink->ExecutePacket(op, sink_data.data(), n);
                        const uint64_t ns = uint64_t(
                            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
                        const bool draw = op == 0x22 || op == 0x36; // DRAW_INDX, DRAW_INDX_2
                        (draw ? g_sink_draw_ns : g_sink_other_ns) += ns;
                        if (draw)
                            g_sink_draws++;
                    }
                    else
                        g_sink->ExecutePacket(op, sink_data.data(), n);
                }
                else if (skipped[op]++ == 0)
                    LOG_GPU(INFO, "null GPU: skipping PM4 opcode 0x%02X (first seen, %u dwords)", op, n);
                break;
            }
            return 1 + n;
        }
    };

    void NullGpuThread(PPCContext& ctx, uint8_t* base)
    {
        NullGpu gpu;
        gpu.ctx = &ctx;
        gpu.base = base;
        gpu.stack_top = ctx.r1.u32;
        t_command_processor = true;
        uint32_t rptr = 0;
        using Clock = std::chrono::steady_clock;
        auto profile_start = Clock::now();
        uint64_t busy_ns = 0, idle_ns = 0, idle_sleeps = 0;
        auto last_packet = Clock::now() - std::chrono::seconds(1); // when the ring last had packets (polling window)
        while (g_gpu_running.load())
        {
            uint32_t ring_phys, ring_log2, writeback_phys;
            {
                std::lock_guard lock(g_mutex);
                gpu.callback = g_callback;
                gpu.callback_user = g_callback_user;
                ring_phys = g_ring_phys;
                ring_log2 = g_ring_size_log2;
                writeback_phys = g_writeback_phys;
            }
            const uint32_t ring = ring_log2 != 0 ? GuestMemory::PhysicalToGuest(ring_phys) : 0;
            const uint32_t writeback = writeback_phys != 0 ? GuestMemory::PhysicalToGuest(writeback_phys) : 0;
            const uint32_t ring_mask = ring != 0 ? (1u << (ring_log2 + 1)) - 1 : 0;
            if (ring != 0)
            {
                const uint32_t ring_dwords = ring_mask + 1;
                uint32_t wptr;
                const auto busy0 = Clock::now();
                bool any = false;
                while ((wptr = GuestMemory::Read32(kRegCpRbWptr) & (ring_dwords - 1)) != rptr && g_gpu_running.load())
                {
                    any = true;
                    const uint32_t size = gpu.ExecutePacket(
                        [&](uint32_t k) { return GuestMemory::Read32(ring + 4 * (k & (ring_dwords - 1))); }, rptr, 0);
                    rptr = (rptr + size) & (ring_dwords - 1);
                    g_cp_rptr.store(rptr, std::memory_order_relaxed);
                    if (writeback != 0)
                        GuestMemory::Write32(writeback, rptr);
                }
                if (any)
                {
                    busy_ns += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - busy0).count());
                    last_packet = Clock::now();
                }
            }
            // Ring empty: watch the title's write pointer. The DOWNPOUR titles store CP_RB_WPTR with a
            // plain stw (no kick-off hook calls Video::NotifyRingWritten), so a timed wait alone
            // noticed new packets only when its 1 ms ran out, and the title spun in its GPU fence
            // wait meanwhile: Big Bumpin' held ~33 fps with its limiter off (Phase 4 round 41;
            // polling the pointer gave 84-110 fps). Poll it, yielding, for up to 2 ms after the
            // last packets, then fall back to the 1 ms timed wait (NotifyRingWritten still wakes
            // it) so an idle title costs no core.
            const auto idle0 = Clock::now();
            bool written = false;
            auto ring_moved = [&] { return ring != 0 && (GuestMemory::Read32(kRegCpRbWptr) & ring_mask) != rptr; };
            if (ring != 0 && idle0 - last_packet < std::chrono::milliseconds(2))
                while (Clock::now() - idle0 < std::chrono::microseconds(1000) && g_gpu_running.load())
                {
                    if (ring_moved())
                    {
                        written = true;
                        break;
                    }
                    std::this_thread::yield();
                }
            if (!written)
            {
                std::unique_lock lock(g_ring_mutex);
                const uint64_t seen = g_ring_writes;
                g_ring_cv.wait_for(lock, std::chrono::milliseconds(1), [&] {
                    return g_ring_writes != seen || !g_gpu_running.load() || ring_moved();
                });
            }
            idle_ns += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - idle0).count());
            idle_sleeps++;
            if (g_idle_handler)
                g_idle_handler();
            if (g_profile_gpu_thread.load(std::memory_order_relaxed) && Clock::now() - profile_start >= std::chrono::seconds(10))
            {
                const double total = double(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - profile_start).count());
                const uint64_t stalled = g_wait_reg_mem_ns.exchange(0);
                const uint64_t draw_ns = g_sink_draw_ns.exchange(0), other_ns = g_sink_other_ns.exchange(0), draws = g_sink_draws.exchange(0);
                LOG_GPU(INFO, "GPU thread profile (10 s): executing %.1f%% (WAIT_REG_MEM %.1f%%, draws %.1f%%: %llu at %.1f us, other "
                              "renderer packets %.1f%%), idle %.1f%% in %llu waits (%.2f ms each)",
                        100.0 * double(busy_ns) / total, 100.0 * double(stalled) / total, 100.0 * double(draw_ns) / total,
                        static_cast<unsigned long long>(draws), draws != 0 ? double(draw_ns) / 1e3 / double(draws) : 0.0,
                        100.0 * double(other_ns) / total, 100.0 * double(idle_ns) / total,
                        static_cast<unsigned long long>(idle_sleeps), idle_sleeps != 0 ? double(idle_ns) / 1e6 / double(idle_sleeps) : 0.0);
                profile_start = Clock::now();
                busy_ns = idle_ns = idle_sleeps = 0;
            }
        }
    }

    // 60 Hz vblank on its own guest context, so that it keeps running while the command
    // stream is stalled in a WAIT_REG_MEM (the title waits for the vblank handler there).
    void VblankThread(PPCContext& ctx, uint8_t* base)
    {
        NullGpu sink;
        sink.ctx = &ctx;
        sink.base = base;
        sink.stack_top = ctx.r1.u32;
        GuestMemory::Write32(kRegD1ModeViewportSize, (kDisplayWidth << 16) | kDisplayHeight);
        auto next_vblank = std::chrono::steady_clock::now() + kVblankPeriod;
        while (g_gpu_running.load())
        {
            const auto now = std::chrono::steady_clock::now();
            {
                // Scanline estimate: position within the current 60 Hz frame.
                const auto into_frame = kVblankPeriod - std::chrono::duration_cast<std::chrono::microseconds>(next_vblank - now);
                const auto line = into_frame.count() <= 0 ? 0 : into_frame.count() * kDisplayHeight / kVblankPeriod.count();
                GuestMemory::Write32(kRegD1ModeVCounter, static_cast<uint32_t>(line < kDisplayHeight ? line : kDisplayHeight - 1));
            }
            if (now >= next_vblank)
            {
                next_vblank += kVblankPeriod;
                {
                    std::lock_guard lock(g_mutex);
                    sink.callback = g_callback;
                    sink.callback_user = g_callback_user;
                }
                if (sink.callback != 0)
                {
                    GuestMemory::Write32(kRegVblankStatus, GuestMemory::Read32(kRegVblankStatus) | 1);
                    sink.CallInterrupt(0);
                    const uint64_t n = g_vblanks.fetch_add(1) + 1;
                    if (n == 1 || n % 600 == 0)
                        LOG_GPU(INFO, "vblank #%llu, %llu fences written so far", static_cast<unsigned long long>(n),
                                static_cast<unsigned long long>(g_fences.load()));
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    void StartNullGpu()
    {
        bool expected = false;
        if (g_gpu_running.compare_exchange_strong(expected, true))
        {
            // The same PM4 front end serves both runners: with a command sink (the windowed
            // runner's renderer) the drawing packets go to it; without one (headless) only
            // their CPU-visible side effects run.
            const bool rendering = g_sink != nullptr;
            Kernel::StartRuntimeThread(rendering ? "GPU command processor (PM4)" : "null GPU command processor (PM4 side effects)",
                                       NullGpuThread);
            Kernel::StartRuntimeThread("GPU 60 Hz vblank", VblankThread);
            if (rendering)
                LOG_GPU(INFO, "GPU command processor started: drawing packets go to the renderer");
            else
                LOG_GPU(WARN, "Null GPU started: nothing is rendered in the headless runner");
        }
    }
}

// VdInitializeEngines(u32 unknown, u32 callback, ...) -> 1  (boot log: r3 = 0x08330006,
// r4 = 0x826D98A8, r5..r7 = 0)
// The caller (sub_826D98C0) ignores the result.
PPC_FUNC(__imp__VdInitializeEngines)
{
    (void)base;
    IMPORT_ENTER(VdInitializeEngines);
    LOG_GPU(INFO, "VdInitializeEngines(%08X, callback %08X) (lr=%08X)", ctx.r3.u32, ctx.r4.u32, uint32_t(ctx.lr));
    ctx.r3.u64 = 1;
}

// VdShutdownEngines()
PPC_FUNC(__imp__VdShutdownEngines)
{
    (void)base;
    IMPORT_ENTER(VdShutdownEngines);
    LOG_GPU(INFO, "VdShutdownEngines (lr=%08X)", uint32_t(ctx.lr));
}

// VdSetGraphicsInterruptCallback(u32 callback, u32 user_data)
PPC_FUNC(__imp__VdSetGraphicsInterruptCallback)
{
    (void)base;
    IMPORT_ENTER(VdSetGraphicsInterruptCallback);
    {
        std::lock_guard lock(g_mutex);
        g_callback = ctx.r3.u32;
        g_callback_user = ctx.r4.u32;
    }
    LOG_GPU(INFO, "VdSetGraphicsInterruptCallback(0x%08X, user 0x%08X) (lr=%08X)", ctx.r3.u32, ctx.r4.u32,
            uint32_t(ctx.lr));
    if (ctx.r3.u32 != 0)
        StartNullGpu();
}

// VdSetSystemCommandBufferGpuIdentifierAddress(u32 address)
// VERIFIED_NOOP: the address is where a real command processor would write its GPU
// identifier; the null GPU executes no commands, so it is only recorded in the log.
PPC_FUNC(__imp__VdSetSystemCommandBufferGpuIdentifierAddress)
{
    (void)base;
    IMPORT_ENTER(VdSetSystemCommandBufferGpuIdentifierAddress);
    LOG_GPU(TRACE, "VdSetSystemCommandBufferGpuIdentifierAddress(0x%08X)", ctx.r3.u32);
}

// VdInitializeRingBuffer(u32 physical_base, u32 size_log2)
PPC_FUNC(__imp__VdInitializeRingBuffer)
{
    (void)base;
    IMPORT_ENTER(VdInitializeRingBuffer);
    std::lock_guard lock(g_mutex);
    g_ring_phys = ctx.r3.u32;
    g_ring_size_log2 = ctx.r4.u32;
    LOG_GPU(INFO, "VdInitializeRingBuffer(phys 0x%08X, size log2 %u) (lr=%08X)", g_ring_phys, g_ring_size_log2,
            uint32_t(ctx.lr));
}

// VdEnableRingBufferRPtrWriteBack(u32 physical_address, u32 block_size_log2)
PPC_FUNC(__imp__VdEnableRingBufferRPtrWriteBack)
{
    (void)base;
    IMPORT_ENTER(VdEnableRingBufferRPtrWriteBack);
    std::lock_guard lock(g_mutex);
    g_writeback_phys = ctx.r3.u32;
    LOG_GPU(INFO, "VdEnableRingBufferRPtrWriteBack(phys 0x%08X -> guest 0x%08X, block log2 %u) (lr=%08X)",
            g_writeback_phys, GuestMemory::PhysicalToGuest(g_writeback_phys), ctx.r4.u32, uint32_t(ctx.lr));
}

// VdIsHSIOTrainingSucceeded() -> 1. Checked in sub_826D9F20 (at 0x826DA0F8): the title stores
// (result == 0) to the global at 0x831E28E0; when that global is set, every D3D kick
// (sub_826CCA88) waits for the GPU to go idle and then sets bit 0x04 of device byte 10433,
// which makes the ring submit (sub_826CBA08) drop all later indirect buffers. With the old
// logging stub returning 0, kicks stopped after boot and frame fences never retired. There is
// no HSIO link to train on the PC, so report success.
PPC_FUNC(__imp__VdIsHSIOTrainingSucceeded)
{
    (void)base;
    IMPORT_ENTER(VdIsHSIOTrainingSucceeded);
    LOG_GPU(INFO, "VdIsHSIOTrainingSucceeded -> 1 (lr=%08X)", uint32_t(ctx.lr));
    ctx.r3.u64 = 1;
}

// VdSwap(r3 = command-buffer space, ...) -> 0. The caller (sub_826CA558) reserves 64 dwords
// with sub_826CCD10 (which returns the cursor = last written dword), passes cursor + 4 as r3
// and afterwards moves the cursor to cursor + 256. Command writes are pre-incremented
// (stwu rX,4(cursor), e.g. 0x826CD444), so the cursor is the last written dword and the
// kernel owns the 64 dwords cursor + 4 ... cursor + 256 that the GPU will execute. The real
// kernel writes its swap packet there. This runtime writes its own swap packet
// (PM4_RUNTIME_SWAP: magic, swap number), which the command processor turns into a
// Video::SwapHandler call in GPU order, and fills the rest with type-2 (one-dword) NOPs. All
// 64 dwords must be written: boot 20 executed a stale 64th dword (0x10000042) as a
// 4097-register type-0 write that overwrote SCRATCH_UMSK/ADDR and stalled the GPU callback
// handshake.
PPC_FUNC(__imp__VdSwap)
{
    (void)base;
    IMPORT_ENTER(VdSwap);
    constexpr uint32_t kSwapDwords = 64;
    constexpr uint32_t kType2Nop = 0x80000000;
    const uint32_t buffer = ctx.r3.u32;
    const uint64_t n = g_swaps_issued.fetch_add(1) + 1;
    // r4: the front buffer's D3D texture header fetch constant (6 dwords), as Xenia's VdSwap
    // reads it: dword 1 bits 12-31 = the base in one of the CPU's views of physical memory,
    // dword 2 = size_2d (width - 1 in bits 0-12, height - 1 in bits 13-25); dword 0 bits 0-1 =
    // 2 for a texture fetch. The whole guest address space is mapped, so the read is safe for
    // any r4; a header that is not a texture fetch in a physical view gives 0 (the command
    // processor then shows the frame's last resolve).
    uint32_t front_physical = 0, front_width = 0, front_height = 0;
    if (ctx.r4.u32 != 0)
    {
        const uint32_t d0 = GuestMemory::Read32(ctx.r4.u32), d1 = GuestMemory::Read32(ctx.r4.u32 + 4),
                       d2 = GuestMemory::Read32(ctx.r4.u32 + 8);
        const uint32_t virtual_base = d1 & 0xFFFFF000u;
        if ((d0 & 3) == 2 && virtual_base >= 0xA0000000u)
        {
            const uint32_t phys = GuestMemory::GuestToPhysical(virtual_base);
            if (GuestMemory::PhysicalToGuest(phys) != 0)
            {
                front_physical = phys;
                front_width = (d2 & 0x1FFF) + 1;
                front_height = ((d2 >> 13) & 0x1FFF) + 1;
            }
        }
        if (n <= 4)
            LOG_GPU(INFO, "VdSwap #%llu: front buffer fetch %08X %08X %08X -> physical 0x%08X, %ux%u",
                    static_cast<unsigned long long>(n), d0, d1, d2, front_physical, front_width, front_height);
    }
    // Type-3 header: count field = data dwords - 1, so 4 data dwords -> 3.
    GuestMemory::Write32(buffer, 0xC0000000u | (3u << 16) | (PM4_RUNTIME_SWAP << 8));
    GuestMemory::Write32(buffer + 4, kSwapMagic);
    GuestMemory::Write32(buffer + 8, uint32_t(n));
    GuestMemory::Write32(buffer + 12, front_physical);
    GuestMemory::Write32(buffer + 16, (front_width << 16) | (front_height & 0xFFFF));
    for (uint32_t i = 5; i < kSwapDwords; i++)
        GuestMemory::Write32(buffer + 4 * i, kType2Nop);
    if (n <= 4 || n % 600 == 0)
        LOG_GPU(INFO, "VdSwap #%llu: buffer 0x%08X, r4=%08X r5=%08X r6=%08X r7=%08X r8=%08X (lr=%08X)",
                static_cast<unsigned long long>(n), buffer, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32,
                uint32_t(ctx.lr));
    Kernel::NoteSwap(n);
    if (g_swap_issued_handler)
        g_swap_issued_handler(n);
    ctx.r3.u64 = 0;
}

void Video::LogGpuState()
{
    uint32_t ring_phys, ring_log2;
    {
        std::lock_guard lock(g_mutex);
        ring_phys = g_ring_phys;
        ring_log2 = g_ring_size_log2;
    }
    const uint32_t ring_dwords = ring_log2 != 0 ? 1u << (ring_log2 + 1) : 0;
    LOG_GPU(ERROR, "GPU state: ring physical 0x%08X (%u dwords), read pointer %u, write pointer %u, %llu fences, %llu vblanks, %llu swaps issued",
            ring_phys, ring_dwords, g_cp_rptr.load(), ring_dwords != 0 ? GuestMemory::Read32(kRegCpRbWptr) & (ring_dwords - 1) : 0,
            static_cast<unsigned long long>(g_fences.load()), static_cast<unsigned long long>(g_vblanks.load()),
            static_cast<unsigned long long>(g_swaps_issued.load()));
    if (g_cp_waiting.load())
        LOG_GPU(ERROR, "  in WAIT_REG_MEM %08X on %s 0x%08X (ref %08X mask %08X)", g_cp_wait_info.load(),
                (g_cp_wait_info.load() & 0x10) != 0 ? "memory" : "register", g_cp_wait_address.load(), g_cp_wait_reference.load(),
                g_cp_wait_mask.load());
    for (uint32_t k = 0; k < g_cp_recent.size(); k++)
    {
        const auto& r = g_cp_recent[(g_cp_recent_next + k) % g_cp_recent.size()];
        if (r[0] != 0)
            LOG_GPU(ERROR, "  recent packet: %08X %08X %08X %08X", r[0].load(), r[1].load(), r[2].load(), r[3].load());
    }
}

void Video::SetSwapHandler(SwapHandler handler)
{
    g_swap_handler = std::move(handler);
}

void Video::SetIdleHandler(IdleHandler handler)
{
    g_idle_handler = std::move(handler);
}

void Video::SetSwapIssuedHandler(SwapIssuedHandler handler)
{
    g_swap_issued_handler = std::move(handler);
}

void Video::SetCommandSink(CommandSink* sink)
{
    g_sink = sink;
}

uint64_t Video::SwapsIssued()
{
    return g_swaps_issued.load();
}

void Video::SetSceneCamera(uint64_t frame, const SceneCamera& camera)
{
    std::lock_guard lock(g_scene_camera_mutex);
    auto& slot = g_scene_cameras[frame % g_scene_cameras.size()];
    slot.frame = frame;
    slot.camera = camera;
}

bool Video::GetSceneCamera(uint64_t frame, SceneCamera& out)
{
    std::lock_guard lock(g_scene_camera_mutex);
    const auto& slot = g_scene_cameras[frame % g_scene_cameras.size()];
    if (frame == 0 || slot.frame != frame)
        return false;
    out = slot.camera;
    return true;
}

void Video::AddSceneLight(uint64_t frame, const SceneLight& light)
{
    std::lock_guard lock(g_scene_light_mutex);
    auto& slot = g_scene_lights[frame % g_scene_lights.size()];
    if (slot.frame != frame)
    {
        slot.frame = frame;
        slot.lights.clear();
    }
    if (slot.lights.size() < kMaxSceneLights)
        slot.lights.push_back(light);
}

namespace
{
    std::vector<Video::LightRegisterLayout> g_light_layouts;
    std::vector<Video::LightRegisterLayout> g_light_layouts_set;
    std::atomic<bool> g_light_layouts_changed{false};
    std::mutex g_light_layout_mutex;
    std::vector<Video::EmissiveSource> g_emissive, g_emissive_set;
    std::atomic<bool> g_emissive_changed{false};
}

void Video::SetEmissiveSources(const std::vector<EmissiveSource>& sources)
{
    std::lock_guard lock(g_light_layout_mutex);
    g_emissive_set = sources;
    g_emissive_changed = true;
}

const std::vector<Video::EmissiveSource>& Video::EmissiveSources()
{
    if (g_emissive_changed.exchange(false))
    {
        std::lock_guard lock(g_light_layout_mutex);
        g_emissive = g_emissive_set;
    }
    return g_emissive;
}

namespace
{
std::atomic<float> g_sun_share_default{0.0f};
}

void Video::SetSunShareDefault(float share)
{
    g_sun_share_default.store(share, std::memory_order_relaxed);
}

float Video::SunShareDefault()
{
    return g_sun_share_default.load(std::memory_order_relaxed);
}

namespace
{
std::vector<Video::ShadowMaterial> g_shadow_materials;
float g_shadow_reflections = 0.0f;
std::atomic<bool> g_shadow_materials_set{false};
}

void Video::SetShadowMaterials(const std::vector<ShadowMaterial>& materials, float reflections)
{
    if (g_shadow_materials_set.load(std::memory_order_acquire))
        return;
    g_shadow_materials = materials;
    g_shadow_reflections = reflections;
    g_shadow_materials_set.store(true, std::memory_order_release);
}

const std::vector<Video::ShadowMaterial>& Video::ShadowMaterials()
{
    static const std::vector<ShadowMaterial> none;
    return g_shadow_materials_set.load(std::memory_order_acquire) ? g_shadow_materials : none;
}

float Video::ShadowMaterialReflections()
{
    return g_shadow_materials_set.load(std::memory_order_acquire) ? g_shadow_reflections : 0.0f;
}

void Video::SetLightRegisterLayouts(const std::vector<LightRegisterLayout>& layouts)
{
    std::lock_guard lock(g_light_layout_mutex);
    g_light_layouts_set = layouts;
    g_light_layouts_changed = true;
}

const std::vector<Video::LightRegisterLayout>& Video::LightRegisterLayouts()
{
    if (g_light_layouts_changed.exchange(false))
    {
        std::lock_guard lock(g_light_layout_mutex);
        g_light_layouts = g_light_layouts_set;
    }
    return g_light_layouts;
}

void Video::GetSceneLights(uint64_t frame, std::vector<SceneLight>& out)
{
    std::lock_guard lock(g_scene_light_mutex);
    const auto& slot = g_scene_lights[frame % g_scene_lights.size()];
    if (frame != 0 && slot.frame == frame)
        out = slot.lights;
    else
        out.clear();
}

uint32_t Video::ReadRegister(uint32_t index)
{
    return index < kRegisterCount ? GuestMemory::Read32(kRegisterBase + index * 4) : 0;
}

void Video::ReadRegisters(uint32_t first, uint32_t count, uint32_t* out)
{
    const uint32_t inside = first >= kRegisterCount ? 0 : std::min(count, kRegisterCount - first);
    if (inside != 0)
        GuestMemory::Read32Array(kRegisterBase + first * 4, inside, out);
    for (uint32_t i = inside; i < count; i++)
        out[i] = 0;
}

void Video::WriteRegister(uint32_t index, uint32_t value)
{
    if (index >= kRegisterCount)
        return;
    GuestMemory::Write32(kRegisterBase + index * 4, value);
    NoteConstantWrite(index, 1);
}

void Video::WriteRegisters(uint32_t first, uint32_t count, const uint32_t* values)
{
    if (first >= kRegisterCount)
        return;
    count = std::min(count, kRegisterCount - first);
    uint8_t* p = GuestMemory::Base() + kRegisterBase + size_t(first) * 4;
    for (uint32_t i = 0; i < count; i++)
    {
        const uint32_t v = __builtin_bswap32(values[i]);
        std::memcpy(p + 4 * size_t(i), &v, 4);
    }
    NoteConstantWrite(first, count);
}

uint32_t Video::ShaderConstantsVersion(uint32_t pixel)
{
    return g_shader_constants_version[pixel & 1];
}

namespace Video
{
    void SetRegisterCensus(bool on) { g_register_census = on; }

    bool GetGammaRamp(uint32_t& version, uint32_t (&entries)[256])
    {
        std::lock_guard lock(g_ramp_mutex);
        if (version == g_ramp_version)
            return false;
        version = g_ramp_version;
        std::copy(std::begin(g_ramp), std::end(g_ramp), entries);
        return true;
    }

    void SetGpuThreadProfiling(bool on)
    {
        g_profile_gpu_thread = on;
    }

    void NotifyRingWritten()
    {
        {
            std::lock_guard lock(g_ring_mutex);
            g_ring_writes++;
        }
        g_ring_cv.notify_one();
    }
}
